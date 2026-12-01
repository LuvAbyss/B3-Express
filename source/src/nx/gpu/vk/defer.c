/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* Records the frame's command buffer on a thread of its own. The driver's share of a draw's recording (a quarter of it
   on NVIDIA) goes beside the rest: volk's vkCmd* pointers are replaced by functions that copy the arguments into a
   ring, which the thread plays back in order. Only the command buffer named by vk_defer_begin goes that way, any
   other is recorded at once. vk_cmd begins and vk_submit ends it, both under vk_lock, as every command in between.
   Commands that are rare wait for the thread and record directly. SNX_VK_DEFER=0 records everything directly */
#include <stdlib.h>
#include <string.h>
#if defined(__x86_64__)
#include <immintrin.h>
#define SPIN() _mm_pause()
#else
#define SPIN() plat_yield()
#endif
#include "nx/gpu/vk/vk.h"
#include "nx/runtime/platform/log.h"
#include "nx/runtime/platform/plat.h"

#define RING  (1u << 20)
#define BATCH 2048u /* bytes between two handings over */
#define SPINS 4000u /* about 0.1 ms, then the thread sleeps */

typedef void (*Run)(VkCommandBuffer cb, const void* args);
typedef struct {
    Run run; /* NULL: the rest of the ring is unused */
    u64 size;
} Head;

static _Alignas(16) u8 g_ring[RING];
static VkCommandBuffer g_cb;   /* the one recorded on the thread */
static _Alignas(64) u64 g_put; /* bytes written, the producer's */
static u64 g_shown;            /* of them, handed over */
static u64 g_got_seen;         /* the producer's last look at g_got */
static _Alignas(64) u64 g_out; /* atomic: bytes handed over */
static _Alignas(64) u64 g_got; /* atomic: bytes played back */
static int g_sleeping;         /* atomic */
static PMutex g_lk = PMUTEX_INIT;
static PCond g_cv;

static void show(void) {
    if (g_shown == g_put) return;
    g_shown = g_put;
    __atomic_store_n(&g_out, g_put, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(&g_sleeping, __ATOMIC_SEQ_CST)) {
        pm_lock(&g_lk);
        pc_signal(&g_cv);
        pm_unlock(&g_lk);
    }
}

static void room(u64 size) {
    while (g_put + size - g_got_seen > RING) {
        show();
        g_got_seen = __atomic_load_n(&g_got, __ATOMIC_ACQUIRE);
        if (g_put + size - g_got_seen > RING) SPIN();
    }
}

static void* put(Run run, size_t bytes) {
    u64 size = (sizeof(Head) + bytes + 15) & ~15ull, at = g_put % RING;
    Head* h;
    if (at + size > RING) {
        room(RING - at);
        ((Head*)&g_ring[at])->run = NULL;
        g_put += RING - at;
        at = 0;
    }
    room(size);
    h = (Head*)&g_ring[at];
    h->run = run;
    h->size = size;
    g_put += size;
    return h + 1;
}
/* the command put is complete */
static void done(void) {
    if (g_put - g_shown >= BATCH) show();
}

void vk_defer_flush(void) {
    u32 n = 0;
    show();
    while (__atomic_load_n(&g_got, __ATOMIC_ACQUIRE) != g_put)
        if (++n < SPINS)
            SPIN();
        else
            plat_yield();
    g_got_seen = g_put;
}

static void thread(void* arg) {
    u64 got = 0, out;
    (void)arg;
    for (;;) {
        u32 n = 0;
        while ((out = __atomic_load_n(&g_out, __ATOMIC_ACQUIRE)) == got) {
            if (++n < SPINS) {
                SPIN();
                continue;
            }
            pm_lock(&g_lk);
            __atomic_store_n(&g_sleeping, 1, __ATOMIC_SEQ_CST);
            while (__atomic_load_n(&g_out, __ATOMIC_SEQ_CST) == got) pc_wait(&g_cv, &g_lk, -1);
            __atomic_store_n(&g_sleeping, 0, __ATOMIC_SEQ_CST);
            pm_unlock(&g_lk);
        }
        while (got != out) {
            const Head* h = (const Head*)&g_ring[got % RING];
            if (h->run) {
                h->run(g_cb, h + 1);
                got += h->size;
            } else
                got += RING - got % RING;
            __atomic_store_n(&g_got, got, __ATOMIC_RELEASE);
        }
    }
}

#define UNPACK(...) __VA_ARGS__

/* commands whose arguments are all values */
/* clang-format off */
#define VALUES(N, FIELDS, PARAMS, ARGS, PLAYED)                                                                        \
    static PFN_vkCmd##N r_##N;                                                                                         \
    typedef struct { UNPACK FIELDS } A_##N;                                                                            \
    static void x_##N(VkCommandBuffer cb, const void* p) {                                                             \
        const A_##N* q = p;                                                                                            \
        r_##N(cb, UNPACK PLAYED);                                                                                      \
    }                                                                                                                  \
    static VKAPI_ATTR void VKAPI_CALL s_##N(VkCommandBuffer cb, UNPACK PARAMS) {                                       \
        if (cb != g_cb) {                                                                                              \
            r_##N(cb, UNPACK ARGS);                                                                                    \
            return;                                                                                                    \
        }                                                                                                              \
        *(A_##N*)put(x_##N, sizeof(A_##N)) = (A_##N){UNPACK ARGS};                                                     \
        done();                                                                                                        \
    }
#define V1(N, A)          VALUES(N, (A a;), (A a), (a), (q->a))
#define V2(N, A, B)       VALUES(N, (A a; B b;), (A a, B b), (a, b), (q->a, q->b))
#define V3(N, A, B, C)    VALUES(N, (A a; B b; C c;), (A a, B b, C c), (a, b, c), (q->a, q->b, q->c))
#define V4(N, A, B, C, D) VALUES(N, (A a; B b; C c; D d;), (A a, B b, C c, D d), (a, b, c, d), (q->a, q->b, q->c, q->d))
#define V5(N, A, B, C, D, E)                                                                                           \
    VALUES(N, (A a; B b; C c; D d; E e;), (A a, B b, C c, D d, E e), (a, b, c, d, e), (q->a, q->b, q->c, q->d, q->e))
#define V6(N, A, B, C, D, E, F)                                                                                        \
    VALUES(N, (A a; B b; C c; D d; E e; F f;), (A a, B b, C c, D d, E e, F f), (a, b, c, d, e, f),                     \
           (q->a, q->b, q->c, q->d, q->e, q->f))

V2(BindPipeline, VkPipelineBindPoint, VkPipeline)
V3(BindIndexBuffer, VkBuffer, VkDeviceSize, VkIndexType)
V1(SetCullMode, VkCullModeFlags)
V1(SetFrontFace, VkFrontFace)
V1(SetPrimitiveTopology, VkPrimitiveTopology)
V1(SetDepthTestEnable, VkBool32)
V1(SetDepthWriteEnable, VkBool32)
V1(SetDepthCompareOp, VkCompareOp)
V1(SetStencilTestEnable, VkBool32)
V1(SetDepthBoundsTestEnable, VkBool32)
V2(SetDepthBounds, float, float)
V1(SetDepthClampEnableEXT, VkBool32)
V5(SetStencilOp, VkStencilFaceFlags, VkStencilOp, VkStencilOp, VkStencilOp, VkCompareOp)
V2(SetStencilReference, VkStencilFaceFlags, u32)
V2(SetStencilCompareMask, VkStencilFaceFlags, u32)
V2(SetStencilWriteMask, VkStencilFaceFlags, u32)
V1(SetDepthBiasEnable, VkBool32)
V3(SetDepthBias, float, float, float)
V1(SetLineWidth, float)
V1(SetPrimitiveRestartEnable, VkBool32)
V1(SetRasterizerDiscardEnable, VkBool32)
V4(Draw, u32, u32, u32, u32)
V5(DrawIndexed, u32, u32, u32, i32, u32)
V4(DrawIndexedIndirect, VkBuffer, VkDeviceSize, u32, u32)
V6(DrawIndexedIndirectCount, VkBuffer, VkDeviceSize, VkBuffer, VkDeviceSize, u32, u32)
V3(Dispatch, u32, u32, u32)
V2(DispatchIndirect, VkBuffer, VkDeviceSize)
V3(WriteTimestamp2, VkPipelineStageFlags2, VkQueryPool, u32)
V4(WriteBufferMarkerAMD, VkPipelineStageFlagBits, VkBuffer, VkDeviceSize, u32)
V4(FillBuffer, VkBuffer, VkDeviceSize, VkDeviceSize, u32)

/* commands that wait for the thread and record directly */
#define DIRECT(N, PARAMS, ARGS)                                                                                        \
    static PFN_vkCmd##N r_##N;                                                                                         \
    static VKAPI_ATTR void VKAPI_CALL s_##N(VkCommandBuffer cb, UNPACK PARAMS) {                                       \
        if (cb == g_cb) vk_defer_flush();                                                                              \
        r_##N(cb, UNPACK ARGS);                                                                                        \
    }
DIRECT(BeginQuery, (VkQueryPool a, u32 b, VkQueryControlFlags c), (a, b, c))
DIRECT(EndQuery, (VkQueryPool a, u32 b), (a, b))
DIRECT(ResetQueryPool, (VkQueryPool a, u32 b, u32 c), (a, b, c))
DIRECT(CopyQueryPoolResults,
       (VkQueryPool a, u32 b, u32 c, VkBuffer d, VkDeviceSize e, VkDeviceSize f, VkQueryResultFlags g),
       (a, b, c, d, e, f, g))
DIRECT(BindVertexBuffers, (u32 a, u32 b, const VkBuffer* c, const VkDeviceSize* d), (a, b, c, d))
DIRECT(BlitImage, (VkImage a, VkImageLayout b, VkImage c, VkImageLayout d, u32 e, const VkImageBlit* f, VkFilter g),
       (a, b, c, d, e, f, g))
DIRECT(ClearColorImage,
       (VkImage a, VkImageLayout b, const VkClearColorValue* c, u32 d, const VkImageSubresourceRange* e),
       (a, b, c, d, e))
DIRECT(ClearDepthStencilImage,
       (VkImage a, VkImageLayout b, const VkClearDepthStencilValue* c, u32 d, const VkImageSubresourceRange* e),
       (a, b, c, d, e))
DIRECT(CopyBufferToImage, (VkBuffer a, VkImage b, VkImageLayout c, u32 d, const VkBufferImageCopy* e), (a, b, c, d, e))
DIRECT(CopyImage, (VkImage a, VkImageLayout b, VkImage c, VkImageLayout d, u32 e, const VkImageCopy* f),
       (a, b, c, d, e, f))
DIRECT(CopyImageToBuffer, (VkImage a, VkImageLayout b, VkBuffer c, u32 d, const VkBufferImageCopy* e), (a, b, c, d, e))
DIRECT(PipelineBarrier,
       (VkPipelineStageFlags a, VkPipelineStageFlags b, VkDependencyFlags c, u32 d, const VkMemoryBarrier* e, u32 f,
        const VkBufferMemoryBarrier* g, u32 h, const VkImageMemoryBarrier* i),
       (a, b, c, d, e, f, g, h, i))
DIRECT(SetViewport, (u32 a, u32 b, const VkViewport* c), (a, b, c))
DIRECT(SetScissor, (u32 a, u32 b, const VkRect2D* c), (a, b, c))
/* clang-format on */

/* commands with arguments by reference: a copy of what they point at follows the values */
static PFN_vkCmdSetBlendConstants r_SetBlendConstants;
static void x_SetBlendConstants(VkCommandBuffer cb, const void* p) { r_SetBlendConstants(cb, p); }
static VKAPI_ATTR void VKAPI_CALL s_SetBlendConstants(VkCommandBuffer cb, const float c[4]) {
    if (cb != g_cb) {
        r_SetBlendConstants(cb, c);
        return;
    }
    memcpy(put(x_SetBlendConstants, 4 * sizeof *c), c, 4 * sizeof *c);
    done();
}

#define COUNTED(N, T)                                                                                                  \
    static PFN_vkCmd##N r_##N;                                                                                         \
    static void x_##N(VkCommandBuffer cb, const void* p) {                                                             \
        u64 n;                                                                                                         \
        memcpy(&n, p, 8);                                                                                              \
        r_##N(cb, (u32)n, (const T*)(const void*)((const u8*)p + 8));                                                  \
    }                                                                                                                  \
    static VKAPI_ATTR void VKAPI_CALL s_##N(VkCommandBuffer cb, u32 count, const T* v) {                               \
        u64 n = count;                                                                                                 \
        u8* q;                                                                                                         \
        if (cb != g_cb) {                                                                                              \
            r_##N(cb, count, v);                                                                                       \
            return;                                                                                                    \
        }                                                                                                              \
        q = put(x_##N, 8 + n * sizeof *v);                                                                             \
        memcpy(q, &n, 8);                                                                                              \
        memcpy(q + 8, v, n * sizeof *v);                                                                               \
        done();                                                                                                        \
    }
COUNTED(SetViewportWithCount, VkViewport)
COUNTED(SetScissorWithCount, VkRect2D)

typedef struct {
    VkPipelineBindPoint point;
    VkPipelineLayout layout;
    u32 first, n;
    VkDescriptorSet set[];
} Sets;
static PFN_vkCmdBindDescriptorSets r_BindDescriptorSets;
static void x_BindDescriptorSets(VkCommandBuffer cb, const void* p) {
    const Sets* q = p;
    r_BindDescriptorSets(cb, q->point, q->layout, q->first, q->n, q->set, 0, NULL);
}
static VKAPI_ATTR void VKAPI_CALL s_BindDescriptorSets(VkCommandBuffer cb, VkPipelineBindPoint point,
                                                       VkPipelineLayout layout, u32 first, u32 n,
                                                       const VkDescriptorSet* set, u32 ndyn, const u32* dyn) {
    Sets* q;
    if (cb != g_cb || ndyn) {
        if (cb == g_cb) vk_defer_flush();
        r_BindDescriptorSets(cb, point, layout, first, n, set, ndyn, dyn);
        return;
    }
    q = put(x_BindDescriptorSets, sizeof *q + n * sizeof *set);
    q->point = point;
    q->layout = layout;
    q->first = first;
    q->n = n;
    memcpy(q->set, set, n * sizeof *set);
    done();
}

typedef struct {
    u32 first, n;
    u64 a[]; /* n buffers, n offsets, n strides */
} Vbufs;
static PFN_vkCmdBindVertexBuffers2 r_BindVertexBuffers2;
static void x_BindVertexBuffers2(VkCommandBuffer cb, const void* p) {
    const Vbufs* q = p;
    r_BindVertexBuffers2(cb, q->first, q->n, (const VkBuffer*)(const void*)q->a, (const VkDeviceSize*)&q->a[q->n], NULL,
                         (const VkDeviceSize*)&q->a[2 * q->n]);
}
static VKAPI_ATTR void VKAPI_CALL s_BindVertexBuffers2(VkCommandBuffer cb, u32 first, u32 n, const VkBuffer* b,
                                                       const VkDeviceSize* o, const VkDeviceSize* z,
                                                       const VkDeviceSize* s) {
    Vbufs* q;
    if (cb != g_cb || z || !s) {
        if (cb == g_cb) vk_defer_flush();
        r_BindVertexBuffers2(cb, first, n, b, o, z, s);
        return;
    }
    q = put(x_BindVertexBuffers2, sizeof *q + 24 * (size_t)n);
    q->first = first;
    q->n = n;
    memcpy(q->a, b, 8 * (size_t)n);
    memcpy(&q->a[n], o, 8 * (size_t)n);
    memcpy(&q->a[2 * n], s, 8 * (size_t)n);
    done();
}

typedef struct {
    VkPipelineLayout layout;
    VkShaderStageFlags stages;
    u32 off, size;
    u8 data[];
} Push;
static PFN_vkCmdPushConstants r_PushConstants;
static void x_PushConstants(VkCommandBuffer cb, const void* p) {
    const Push* q = p;
    r_PushConstants(cb, q->layout, q->stages, q->off, q->size, q->data);
}
static VKAPI_ATTR void VKAPI_CALL s_PushConstants(VkCommandBuffer cb, VkPipelineLayout layout,
                                                  VkShaderStageFlags stages, u32 off, u32 size, const void* data) {
    Push* q;
    if (cb != g_cb) {
        r_PushConstants(cb, layout, stages, off, size, data);
        return;
    }
    q = put(x_PushConstants, sizeof *q + size);
    q->layout = layout;
    q->stages = stages;
    q->off = off;
    q->size = size;
    memcpy(q->data, data, size);
    done();
}

typedef struct {
    u32 n, nr;
    VkClearAttachment a[8];
    VkClearRect r[2];
} Clears;
static PFN_vkCmdClearAttachments r_ClearAttachments;
static void x_ClearAttachments(VkCommandBuffer cb, const void* p) {
    const Clears* q = p;
    r_ClearAttachments(cb, q->n, q->a, q->nr, q->r);
}
static VKAPI_ATTR void VKAPI_CALL s_ClearAttachments(VkCommandBuffer cb, u32 n, const VkClearAttachment* a, u32 nr,
                                                     const VkClearRect* r) {
    Clears* q;
    if (cb != g_cb || n > 8 || nr > 2) {
        if (cb == g_cb) vk_defer_flush();
        r_ClearAttachments(cb, n, a, nr, r);
        return;
    }
    q = put(x_ClearAttachments, sizeof *q);
    q->n = n;
    q->nr = nr;
    memcpy(q->a, a, n * sizeof *a);
    memcpy(q->r, r, nr * sizeof *r);
    done();
}

typedef struct {
    VkBuffer src, dst;
    u64 n;
    VkBufferCopy r[];
} Copies;
static PFN_vkCmdCopyBuffer r_CopyBuffer;
static void x_CopyBuffer(VkCommandBuffer cb, const void* p) {
    const Copies* q = p;
    r_CopyBuffer(cb, q->src, q->dst, (u32)q->n, q->r);
}
static VKAPI_ATTR void VKAPI_CALL s_CopyBuffer(VkCommandBuffer cb, VkBuffer src, VkBuffer dst, u32 n,
                                               const VkBufferCopy* r) {
    Copies* q;
    if (cb != g_cb || n > 1024) {
        if (cb == g_cb) vk_defer_flush();
        r_CopyBuffer(cb, src, dst, n, r);
        return;
    }
    q = put(x_CopyBuffer, sizeof *q + n * sizeof *r);
    q->src = src;
    q->dst = dst;
    q->n = n;
    memcpy(q->r, r, n * sizeof *r);
    done();
}

typedef struct {
    VkRenderingInfo i;
    VkRenderingAttachmentInfo a[10];
} Rendering;
static PFN_vkCmdBeginRendering r_BeginRendering;
static void x_BeginRendering(VkCommandBuffer cb, const void* p) { r_BeginRendering(cb, &((const Rendering*)p)->i); }
static VKAPI_ATTR void VKAPI_CALL s_BeginRendering(VkCommandBuffer cb, const VkRenderingInfo* i) {
    Rendering* q;
    u32 k, n = i->colorAttachmentCount;
    int plain = !i->pNext && n <= 8 && !(i->pDepthAttachment && i->pDepthAttachment->pNext) &&
                !(i->pStencilAttachment && i->pStencilAttachment->pNext);
    for (k = 0; plain && k < n; k++) plain = !i->pColorAttachments[k].pNext;
    if (cb != g_cb || !plain) {
        if (cb == g_cb) vk_defer_flush();
        r_BeginRendering(cb, i);
        return;
    }
    q = put(x_BeginRendering, sizeof *q);
    q->i = *i;
    if (n) memcpy(q->a, i->pColorAttachments, n * sizeof *q->a);
    q->i.pColorAttachments = q->a;
    if (i->pDepthAttachment) {
        q->a[8] = *i->pDepthAttachment;
        q->i.pDepthAttachment = &q->a[8];
    }
    if (i->pStencilAttachment) {
        q->a[9] = *i->pStencilAttachment;
        q->i.pStencilAttachment = &q->a[9];
    }
    done();
}
static PFN_vkCmdEndRendering r_EndRendering;
static void x_EndRendering(VkCommandBuffer cb, const void* p) {
    (void)p;
    r_EndRendering(cb);
}
static VKAPI_ATTR void VKAPI_CALL s_EndRendering(VkCommandBuffer cb) {
    if (cb != g_cb) {
        r_EndRendering(cb);
        return;
    }
    (void)put(x_EndRendering, 0);
    done();
}

typedef struct {
    VkDependencyInfo d;
    _Alignas(8) u8 a[];
} Barriers;
static PFN_vkCmdPipelineBarrier2 r_PipelineBarrier2;
static void x_PipelineBarrier2(VkCommandBuffer cb, const void* p) { r_PipelineBarrier2(cb, &((const Barriers*)p)->d); }
static VKAPI_ATTR void VKAPI_CALL s_PipelineBarrier2(VkCommandBuffer cb, const VkDependencyInfo* d) {
    size_t m = d->memoryBarrierCount * sizeof *d->pMemoryBarriers;
    size_t b = d->bufferMemoryBarrierCount * sizeof *d->pBufferMemoryBarriers;
    size_t i = d->imageMemoryBarrierCount * sizeof *d->pImageMemoryBarriers;
    int plain = !d->pNext && m + b + i <= 65536;
    u32 k;
    Barriers* q;
    for (k = 0; plain && k < d->memoryBarrierCount; k++) plain = !d->pMemoryBarriers[k].pNext;
    for (k = 0; plain && k < d->bufferMemoryBarrierCount; k++) plain = !d->pBufferMemoryBarriers[k].pNext;
    for (k = 0; plain && k < d->imageMemoryBarrierCount; k++) plain = !d->pImageMemoryBarriers[k].pNext;
    if (cb != g_cb || !plain) {
        if (cb == g_cb) vk_defer_flush();
        r_PipelineBarrier2(cb, d);
        return;
    }
    q = put(x_PipelineBarrier2, sizeof *q + m + b + i);
    q->d = *d;
    if (m) memcpy(q->a, d->pMemoryBarriers, m);
    if (b) memcpy(q->a + m, d->pBufferMemoryBarriers, b);
    if (i) memcpy(q->a + m + b, d->pImageMemoryBarriers, i);
    q->d.pMemoryBarriers = (const VkMemoryBarrier2*)(const void*)q->a;
    q->d.pBufferMemoryBarriers = (const VkBufferMemoryBarrier2*)(const void*)(q->a + m);
    q->d.pImageMemoryBarriers = (const VkImageMemoryBarrier2*)(const void*)(q->a + m + b);
    done();
}

/* a set just allocated, written before the commands that bind it are recorded */
typedef struct {
    VkDescriptorSet set;
    VkDescriptorUpdateTemplate tmpl;
    u8 data[];
} Write;
static void x_set(VkCommandBuffer cb, const void* p) {
    const Write* q = p;
    (void)cb;
    vkUpdateDescriptorSetWithTemplate(g_vk.dev, q->set, q->tmpl, q->data);
}
void vk_defer_set(VkDescriptorSet set, VkDescriptorUpdateTemplate tmpl, const void* data, size_t size) {
    Write* q;
    if (!g_cb) {
        vkUpdateDescriptorSetWithTemplate(g_vk.dev, set, tmpl, data);
        return;
    }
    q = put(x_set, sizeof *q + size);
    q->set = set;
    q->tmpl = tmpl;
    memcpy(q->data, data, size);
    done();
}

#define HOOK(N) (r_##N = vkCmd##N, vkCmd##N = s_##N)
static void hooks(void) {
    HOOK(BindPipeline), HOOK(BindIndexBuffer), HOOK(SetCullMode), HOOK(SetFrontFace), HOOK(SetPrimitiveTopology);
    HOOK(SetDepthTestEnable), HOOK(SetDepthWriteEnable), HOOK(SetDepthCompareOp), HOOK(SetStencilTestEnable);
    HOOK(SetDepthBoundsTestEnable), HOOK(SetDepthBounds), HOOK(SetDepthClampEnableEXT), HOOK(SetStencilOp);
    HOOK(SetStencilReference), HOOK(SetStencilCompareMask), HOOK(SetStencilWriteMask), HOOK(SetDepthBiasEnable);
    HOOK(SetDepthBias), HOOK(SetLineWidth), HOOK(SetPrimitiveRestartEnable), HOOK(SetRasterizerDiscardEnable);
    HOOK(Draw), HOOK(DrawIndexed), HOOK(DrawIndexedIndirect), HOOK(DrawIndexedIndirectCount), HOOK(Dispatch);
    HOOK(DispatchIndirect), HOOK(WriteTimestamp2), HOOK(WriteBufferMarkerAMD), HOOK(FillBuffer), HOOK(BeginQuery);
    HOOK(EndQuery), HOOK(ResetQueryPool), HOOK(CopyQueryPoolResults), HOOK(BindVertexBuffers), HOOK(BlitImage);
    HOOK(ClearColorImage), HOOK(ClearDepthStencilImage), HOOK(CopyBufferToImage), HOOK(CopyImage);
    HOOK(CopyImageToBuffer), HOOK(PipelineBarrier), HOOK(SetViewport), HOOK(SetScissor), HOOK(SetBlendConstants);
    HOOK(SetViewportWithCount), HOOK(SetScissorWithCount), HOOK(BindDescriptorSets), HOOK(BindVertexBuffers2);
    HOOK(PushConstants), HOOK(ClearAttachments), HOOK(CopyBuffer), HOOK(BeginRendering), HOOK(EndRendering);
    HOOK(PipelineBarrier2);
}

/* 6 threads or more: with fewer the game's, the GPU's and the render thread take them all */
static int cores(void) {
#if defined(_WIN32)
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    return (int)si.dwNumberOfProcessors;
#else
    return 0; /* shortcut: not tried outside Windows, SNX_VK_DEFER=1 turns it on */
#endif
}

void vk_defer_begin(VkCommandBuffer cb) {
    static int on = -1;
    if (on < 0) {
        const char* e = getenv("SNX_VK_DEFER");
        on = e && *e ? e[0] != '0' : cores() >= 6;
        if (on) {
            pc_init(&g_cv);
            on = !plat_thread(thread, NULL, (size_t)4 << 20);
        }
        if (on) {
            hooks();
            LOG("vulkan: commands are recorded on their own thread\n");
        }
    }
    g_cb = on ? cb : VK_NULL_HANDLE;
}
