/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* NVIDIA DLSS in place of FSR 3.1's own passes (fsr3.c), after Witch Time's nvn_vk_dlss.c, through the
   display driver's NGX (ngx.h) and the player's own nvngx_dlss.dll. Whatever is missing or fails is logged once, and FSR 3.1 takes over on the same inputs */
#include "nx/gpu/vk/dlss.h"
#ifdef _WIN32
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "nx/gpu/vk/fsr3.h"
#include "nx/gpu/vk/ngx.h"
#include "nx/runtime/options.h"
#include "nx/runtime/platform/log.h"
#include "nx/runtime/platform/plat.h"

#define FEATURES     8
#define OUT_OF_RANGE 0xBAD00005u /* NGX's invalid parameter */
static struct {
    int ok;
    Param* par;
    struct {
        Feature* f;
        u32 w, h, uw, uh; /* what it was made for */
        u64 frame;        /* of its last use: frames that name it may still run */
    } feature[FEATURES];
    u64 runs;
} g;

int vk_dlss_wanted(void) { return g_opt_upscaler == 2 && vk_ngx_dll("nvngx_dlss.dll"); }
int vk_dlss_on(void) { return g.ok; }

static int off(const char* why, Result r) {
    g.ok = 0;
    WARN("vulkan: DLSS is off, FSR 3.1 takes its place: %s (%08x)\n", why, r);
    return 0;
}

int vk_dlss_start(int can) {
    Param* p = NULL;
    Result r;
    int have = 0, why = 0;
    if (!can) return off("it needs an RTX card and your own nvngx_dlss.dll beside Bayo3_120.exe", 0);
    if (!vk_ngx_start()) return off("NGX did not start", 0);
    if ((r = g_ngx.alloc(&g.par)) != 1 || !g.par) return off("NGX gave no parameters", r);
    if ((r = g_ngx.caps(&p)) != 1 || !p) return off("NGX gave no capabilities", r);
    get_i(p, "SuperSampling.Available", &have);
    get_i(p, "SuperSampling.FeatureInitResult", &why);
    g_ngx.destroy(p);
    if (!have) return off("not on this card, or the display driver is older than the DLL asks for", (Result)why);
    g.ok = 1;
    LOG("vulkan: DLSS ready\n");
    return 1;
}

/* a feature for scenes up to w x h: its place, or -1 */
static int make(VkCommandBuffer cb, const VkDlssFrame* s, u32 w, u32 h) {
    static const int quality[5] = {5, 2, 1, 0, 3}; /* by upscaler_mode: DLAA, quality, balanced, performance, ultra */
    u64 t0 = plat_ns();
    int at = -1;
    for (int i = 0; i < FEATURES; i++) /* a free place, else the one unused the longest */
        if (!g.feature[i].f || g.feature[i].frame + VK_FRAMES < vk_frame_id())
            if (at < 0 || !g.feature[i].f || (g.feature[at].f && g.feature[i].frame < g.feature[at].frame)) at = i;
    if (at < 0) {
        off("its size changes too often", 0);
        return -1;
    }
    if (g.feature[at].f) g_ngx.release(g.feature[at].f);
    g.feature[at].f = NULL;
    set_u(g.par, "CreationNodeMask", 1);
    set_u(g.par, "VisibilityNodeMask", 1);
    set_u(g.par, "Width", w);
    set_u(g.par, "Height", h);
    set_u(g.par, "OutWidth", s->out.w);
    set_u(g.par, "OutHeight", s->out.h);
    set_i(g.par, "PerfQualityValue", quality[g_opt_upscaler_mode]);
    set_i(g.par, "DLSS.Feature.Create.Flags", 1 | 2 | 64); /* HDR, vectors of the scene's size, its own exposure */
    set_i(g.par, "DLSS.Enable.Output.Subrects", 0);
    Result r = g_ngx.create(g_vk.dev, cb, 1, g.par, &g.feature[at].f);
    if (r != 1 || !g.feature[at].f) {
        g.feature[at].f = NULL;
        off("the DLSS feature was not made", r);
        return -1;
    }
    g.feature[at].w = w;
    g.feature[at].h = h;
    g.feature[at].uw = s->out.w;
    g.feature[at].uh = s->out.h;
    LOG("vulkan: DLSS made for up to %ux%u to %ux%u in %.0f ms\n", w, h, s->out.w, s->out.h,
        (double)(plat_ns() - t0) / 1e6);
    return at;
}

static Resource resource(const VkDlssImage* i, VkImageAspectFlags aspect, int storage) {
    return (Resource){.view = i->view,
                      .img = i->img,
                      .range = {aspect, 0, 1, 0, 1},
                      .f = i->f,
                      .w = i->w,
                      .h = i->h,
                      .storage = (u8)storage};
}
/* a whole image, so a depth one's stencil too */
static VkImageAspectFlags aspects(VkFormat f) {
    return f == VK_FORMAT_D24_UNORM_S8_UINT || f == VK_FORMAT_D32_SFLOAT_S8_UINT
               ? VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT
               : VK_IMAGE_ASPECT_DEPTH_BIT;
}

int vk_dlss_run(VkCommandBuffer cb, const VkDlssFrame* s) {
    const VkDlssImage* in[3] = {&s->color, &s->depth, &s->mv};
    u32 w = s->color.w, h = s->color.h;
    /* the game changes the scene's size by its resolution steps. One feature, as large as the mode has the scene, takes
       most of them, and a size out of its range gets one of its own */
    float ratio = vk_fsr3_ratio();
    u32 mw = (u32)ceilf((float)s->out.w / ratio), mh = (u32)ceilf((float)s->out.h / ratio);
    int at = -1;
    static int last = -1;
    if (!g.ok) return 0;
    if (mw < w) mw = w;
    if (mh < h) mh = h;
    for (int i = 0; i < FEATURES; i++) {
        if (!g.feature[i].f || g.feature[i].uw != s->out.w || g.feature[i].uh != s->out.h) continue;
        if (g.feature[i].w == w && g.feature[i].h == h) {
            at = i;
            break;
        }
        if (g.feature[i].w == mw && g.feature[i].h == mh) at = i;
    }
    vk_defer_flush(); /* NGX records into the command buffer itself */
    if (at < 0 && (at = make(cb, s, mw, mh)) < 0) return 0;
    Resource c = resource(&s->color, VK_IMAGE_ASPECT_COLOR_BIT, 0),
             d = resource(&s->depth, VK_IMAGE_ASPECT_DEPTH_BIT, 0), v = resource(&s->mv, VK_IMAGE_ASPECT_COLOR_BIT, 0),
             o = resource(&s->out, VK_IMAGE_ASPECT_COLOR_BIT, 1);
    set_p(g.par, "Color", &c);
    set_p(g.par, "Depth", &d);
    set_p(g.par, "MotionVectors", &v);
    set_p(g.par, "Output", &o);
    set_f(g.par, "Jitter.Offset.X", s->jitter[0]);
    set_f(g.par, "Jitter.Offset.Y", s->jitter[1]);
    set_f(g.par, "MV.Scale.X", (float)w);
    set_f(g.par, "MV.Scale.Y", (float)h);
    set_u(g.par, "DLSS.Render.Subrect.Dimensions.Width", w);
    set_u(g.par, "DLSS.Render.Subrect.Dimensions.Height", h);
    set_f(g.par, "Sharpness", 0.0f);
    set_f(g.par, "DLSS.Pre.Exposure", 1.0f);
    set_f(g.par, "DLSS.Exposure.Scale", 1.0f);
    for (int i = 0; i < 3; i++) /* the layout NGX takes its inputs in */
        vk_barrier(cb, in[i]->img, i == 1 ? aspects(in[i]->f) : VK_IMAGE_ASPECT_COLOR_BIT,
                   VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT, VK_IMAGE_LAYOUT_GENERAL,
                   VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT,
                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    vk_defer_flush();
    set_i(g.par, "Reset", s->reset || at != last);
    Result r = g_ngx.evaluate(cb, g.feature[at].f, g.par, NULL);
    if (r == OUT_OF_RANGE && (g.feature[at].w != w || g.feature[at].h != h) && (at = make(cb, s, w, h)) >= 0) {
        set_i(g.par, "Reset", 1);
        r = g_ngx.evaluate(cb, g.feature[at].f, g.par, NULL);
    }
    if (at >= 0) g.feature[at].frame = vk_frame_id();
    last = at;
    for (int i = 0; i < 3; i++)
        vk_barrier(cb, in[i]->img, i == 1 ? aspects(in[i]->f) : VK_IMAGE_ASPECT_COLOR_BIT,
                   VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, 0, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT,
                   VK_IMAGE_LAYOUT_GENERAL);
    if (r != 1) return g.ok ? off("a DLSS frame failed", r) : 0;
    if (g.runs++ == 0 || g.runs % 3600 == 0)
        LOG("vulkan: DLSS ran %llu times, %ux%u to %ux%u, jitter %.3f %.3f px\n", (unsigned long long)g.runs, w, h,
            s->out.w, s->out.h, (double)s->jitter[0], (double)s->jitter[1]);
    return 1;
}
#else /* shortcut: Windows only; NVIDIA's Linux driver has the same runtime as libnvidia-ngx.so.1 */
int vk_dlss_wanted(void) { return 0; }
int vk_dlss_start(int can) { return 0 * can; }
int vk_dlss_on(void) { return 0; }
int vk_dlss_run(VkCommandBuffer cb, const VkDlssFrame* s) {
    (void)cb;
    (void)s;
    return 0;
}
#endif
