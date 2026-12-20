/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* Bayonetta 3 v1.2.0's scene camera moved by a part of a pixel each frame, for FSR 3.1 (scene_jitter.c) */
#ifndef SNX_HLE_SCENE_JITTER_H
#define SNX_HLE_SCENE_JITTER_H
#include "common/cpu/aarch64/cpu.h"

void scene_jitter_init(void); /* after kernel_load_symbols, before the game runs */
/* the scene image's size in pixels, 0 x 0 while nothing resolves the jitter, and the steps before it repeats. Any thread */
void scene_jitter_size(u32 w, u32 h, u32 phases);

#endif
