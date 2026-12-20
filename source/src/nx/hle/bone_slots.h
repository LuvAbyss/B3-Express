/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* Where the game put a mesh's bones the frame before, for FSR 3.1's motion vectors (bone_slots.c) */
#ifndef SNX_HLE_BONE_SLOTS_H
#define SNX_HLE_BONE_SLOTS_H
#include "common/cpu/aarch64/cpu.h"
void bone_slots_init(void); /* the game's code is loaded. Does nothing without upscaler= */
/* the CPU address of the bones that came before those at dst, 0 when the game wrote none at dst for this frame (the
   object stands still) or none before them. frame: presents so far. *bytes: how many both have */
u64 bone_slots_prev(u64 dst, u64 frame, u64* bytes);
#endif
