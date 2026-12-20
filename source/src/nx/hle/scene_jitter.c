/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* Bayonetta 3 v1.2.0's scene camera moved by a part of a pixel each frame, for FSR 3.1 and DLSS (upscaler=, gpu/vk/fsr3.c).

   main+0xcb9440 (record x0) uploads one camera's constants while the record's +0x3f0 says they changed: view +0x00,
   projection +0x40, view-projection +0x80, inverse view +0xc0, column major. With +0x400 set it then keeps copies of
   them from +0x170 for the next frame. Its one caller walks every camera each frame; the scene's passes take record
   [[main+0x249d0d8] + 0x16d0] of the pool [main+0x24ac350], records of 0x410.

   Hooked at its first instruction, that record gets its projection and view-projection moved by FSR's Halton(2, 3)
   step, 8 of them or more when the scene is upscaled, and is uploaded every frame. Hooked at its return, both and their copies (+0x1b0) are put back, so
   the game's own use of them (culling, aiming) never sees the step. Shadows, full-screen filters and the interface
   have other cameras. The renderer reads the step back from the constants it draws with, so the two never disagree
   on the frame.

   The function, the record and the method are Witch Time's (github.com/Zexyen/Witch-Time, runtime/game_shim_eh.c
   h_cam_upload, GPL-3.0, issue 118). The hook points are in launcher/code-insnhooks.txt: with a game module compiled
   without them the hooks never run, and FSR 3.1 works without jitter, which smooths less */
#include "nx/hle/scene_jitter.h"
#include "nx/hle/mouse_look.h"
#include "nx/memory/mem.h"
#include "nx/runtime/loader.h"
#include "nx/runtime/options.h"
#include "nx/runtime/rtapi.h"
#include "nx/runtime/platform/log.h"

#include <string.h>

#define MAIN_FROM_LOW 0x5000 /* main loads right after rtld */
#define UPLOAD        0xcb9440
#define UPLOAD_RET    0xcb991c
#define WORD_UPLOAD   0xa9bc7bfdu /* stp x29, x30, [sp, #-0x40]! */
#define WORD_RET      0xd65f03c0u
#define POOL          0x24ac350
#define SCENE         0x249d0d8
#define SCENE_INDEX   0x16d0
#define RECORD_SIZE   0x410
#define PROJECTION    0x40 /* and the view-projection right after it */
#define COPY          0x1b0
#define CHANGED       0x3f0
#define KEEPS_COPY    0x400

static u64 g_main;
static u64 g_size;       /* atomic: w << 32 | h */
static u32 g_phases = 8; /* atomic */
static u64 g_jittered;   /* the record last moved: uploaded once more without it when the jitter stops */
static u64 g_restore;    /* the record the upload under way has moved, 0 none */
static f32 g_kept[32];

void scene_jitter_size(u32 w, u32 h, u32 phases) {
    __atomic_store_n(&g_phases, phases ? phases : 1, __ATOMIC_RELAXED);
    __atomic_store_n(&g_size, (u64)w << 32 | h, __ATOMIC_RELAXED);
}

static u64 read64(u64 at) {
    u64 v;
    memcpy(&v, GP(at), sizeof v);
    return v;
}

static f32 halton(u32 i, u32 base) {
    f32 f = 1, r = 0;
    for (; i; i /= base) {
        f /= (f32)base;
        r += f * (f32)(i % base);
    }
    return r;
}

static void upload(CPU* RESTRICT c, u64 pc) {
    static const u32 one = 1;
    static u32 n;
    u64 size = __atomic_load_n(&g_size, __ATOMIC_RELAXED), rec = c->x[0], pool, scene;
    u32 index, k, i;
    f32 m[32], jx, jy;
    (void)pc;
    g_restore = 0;
    if (!size && rec != g_jittered) return;
    if (!(pool = read64(g_main + POOL)) || !(scene = read64(g_main + SCENE))) return;
    memcpy(&index, GP(scene + SCENE_INDEX), sizeof index);
    if (!size || rec != read64(pool) + (u64)index * RECORD_SIZE) {
        if (rec == g_jittered) {
            memcpy(GP(rec + CHANGED), &one, sizeof one);
            g_jittered = 0;
        }
        return;
    }
    mouse_look_seen((const f32*)GP(rec));
    k = n++ % __atomic_load_n(&g_phases, __ATOMIC_RELAXED) + 1;
    jx = 2.0f * (halton(k, 2) - 0.5f) / (f32)(u32)(size >> 32);
    jy = -2.0f * (halton(k, 3) - 0.5f) / (f32)(u32)size; /* NDC, y up */
    memcpy(g_kept, GP(rec + PROJECTION), sizeof g_kept);
    memcpy(m, g_kept, sizeof m);
    for (i = 0; i < 32; i += 4) { /* each column: x and y move by the step times w */
        m[i] += jx * m[i + 3];
        m[i + 1] += jy * m[i + 3];
    }
    memcpy(GP(rec + PROJECTION), m, sizeof m);
    memcpy(GP(rec + CHANGED), &one, sizeof one);
    g_jittered = g_restore = rec;
}

static void uploaded(CPU* RESTRICT c, u64 pc) {
    u32 copy;
    (void)c;
    (void)pc;
    if (!g_restore) return;
    memcpy(GP(g_restore + PROJECTION), g_kept, sizeof g_kept);
    memcpy(&copy, GP(g_restore + KEEPS_COPY), sizeof copy);
    if (copy) memcpy(GP(g_restore + COPY), g_kept, sizeof g_kept);
    g_restore = 0;
}

void scene_jitter_init(void) {
    u32 first = 0, last = 0;
    if (!g_opt_upscaler) return;
    g_main = g_code_lo + MAIN_FROM_LOW;
    if (g_main + UPLOAD_RET < g_code_hi) {
        memcpy(&first, GP(g_main + UPLOAD), sizeof first);
        memcpy(&last, GP(g_main + UPLOAD_RET), sizeof last);
    }
    if (first != WORD_UPLOAD || last != WORD_RET) {
        LOG("scene_jitter: this isn't the game it knows, no jitter for FSR 3.1\n");
        return;
    }
    /* the return first: without it nothing may be moved */
    if (!rt_hook_set(g_main + UPLOAD_RET, uploaded) || !rt_hook_set(g_main + UPLOAD, upload)) {
        LOG("scene_jitter: no room for its hooks, no jitter for FSR 3.1\n");
        return;
    }
    LOG("scene_jitter: the scene's camera moves with FSR 3.1\n");
}
