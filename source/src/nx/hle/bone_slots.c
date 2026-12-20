/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* Bayonetta 3 v1.2.0's bone matrices, followed from frame to frame, for FSR 3.1 (upscaler=, gpu/vk/nvn_res.c).

   main+0xd17d44 (object x0, the frame's buffer table x1, mesh part x2) writes one mesh part's bones, 48 bytes each, for
   every instance. The object's entry (+0x88) in the table names a buffer, whose next slot they go to: base +0x30, slot
   size +0x38, slot number +0x68, or +0x6c once the frame has written the buffer (+0x18). A slot isn't written again for
   some frames, so the last one still holds the bones the object had in the frame before. Job threads call this, several
   at once.

   Hooked at its first instruction, it only notes which slot comes after which. The function and the buffer's fields are
   Witch Time's finding (github.com/Zexyen/Witch-Time, runtime/game_shim_eh.c h_palette_upload, GPL-3.0). The hook point
   is in launcher/code-insnhooks.txt: with a game module compiled without it the hook never runs, and objects have the
   camera's motion only */
#include "nx/hle/bone_slots.h"
#include "nx/memory/mem.h"
#include "nx/runtime/loader.h"
#include "nx/runtime/options.h"
#include "nx/runtime/rtapi.h"
#include "nx/runtime/platform/log.h"
#include "nx/runtime/platform/plat.h"

#include <string.h>

#define MAIN_FROM_LOW 0x5000 /* main loads right after rtld */
#define WRITE         0xd17d44
#define WORD_WRITE    0xa9be7bfdu /* stp x29, x30, [sp, #-0x20]! */
#define BONE          48
#define TABLE         65536u /* a power of two. One entry a hash: a clash loses a pair, and nothing else */

static struct {
    u64 obj, part, dst, bytes;
} g_last[TABLE]; /* what a mesh part wrote last */
static struct {
    u64 dst, prev, bytes, frame; /* frame: the one that first drew with these bones */
    int drawn;
} g_slot[TABLE];
static PMutex g_lk = PMUTEX_INIT;

static u32 hash(u64 a, u64 b) { return (u32)(((a >> 3) * 31 + (b >> 3)) * 0x9E3779B97F4A7C15ull >> 48) & (TABLE - 1); }
static u32 read32(u64 at) {
    u32 v;
    memcpy(&v, GP(at), sizeof v);
    return v;
}
static u64 read64(u64 at) {
    u64 v;
    memcpy(&v, GP(at), sizeof v);
    return v;
}

static void written(CPU* RESTRICT c, u64 pc) {
    u64 obj = c->x[0], part = c->x[2], buf = read64(c->x[1] + (u64)((i64)(i32)read32(obj + 0x88) * 0x18)), dst, base;
    i64 bytes = (i64)(i32)read32(part + 8) * (i32)read32(obj + 0x40) * BONE;
    u32 l, s;
    (void)pc;
    if (!buf || bytes <= 0 || !read32(buf + 0x60) || read64(buf + 0x40) < (u64)bytes) return; /* as the game does */
    base = read64(buf + 0x30);
    dst = base + read64(buf + 0x38) * (u64)(i64)(i32)read32(buf + (read32(buf + 0x18) ? 0x6c : 0x68));
    if (!dst) return;
    l = hash(obj, part);
    s = hash(dst, 0);
    pm_lock(&g_lk);
    if (g_last[l].obj != obj || g_last[l].part != part || g_last[l].dst != dst) { /* the same slot: the same frame */
        int known = g_last[l].obj == obj && g_last[l].part == part && g_last[l].bytes == (u64)bytes;
        g_slot[s].dst = dst;
        g_slot[s].prev = known ? g_last[l].dst : 0;
        g_slot[s].bytes = (u64)bytes;
        g_slot[s].drawn = 0;
        g_last[l].obj = obj;
        g_last[l].part = part;
        g_last[l].dst = dst;
        g_last[l].bytes = (u64)bytes;
    }
    pm_unlock(&g_lk);
}

u64 bone_slots_prev(u64 dst, u64 frame, u64* bytes) {
    u32 s = hash(dst, 0);
    u64 prev = 0;
    pm_lock(&g_lk);
    if (g_slot[s].dst == dst) {
        if (!g_slot[s].drawn) g_slot[s].drawn = 1, g_slot[s].frame = frame;
        if (g_slot[s].frame == frame) prev = g_slot[s].prev, *bytes = g_slot[s].bytes;
    }
    pm_unlock(&g_lk);
    return prev;
}

void bone_slots_init(void) {
    u64 at = g_code_lo + MAIN_FROM_LOW + WRITE;
    u32 word = 0;
    if (!g_opt_upscaler) return;
    if (at < g_code_hi) memcpy(&word, GP(at), sizeof word);
    if (word != WORD_WRITE || !rt_hook_set(at, written))
        LOG("bone_slots: this isn't the game it knows, objects have the camera's motion only\n");
}
