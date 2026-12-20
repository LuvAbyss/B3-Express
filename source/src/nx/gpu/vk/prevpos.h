/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* A vertex stage that also gives the position it had a frame before (prevpos.c) */
#ifndef SNX_VK_PREVPOS_H
#define SNX_VK_PREVPOS_H
#include <stddef.h>
#include <stdint.h>
#define PREVPOS_LOCATION 15 /* the game's stages use 0 to 13 */
#define PREVPOS_SET      1  /* binding 0: the last frame's camera (constant buffer 3), 1: its bones (14) */
#define PREVPOS_CAMERA   3
#define PREVPOS_BONES    14
/* spv's copy that does, for the caller to free. NULL for a stage without bones, or one it doesn't understand */
uint32_t* prevpos_patch(const uint32_t* spv, size_t words, size_t* out_words);
#endif
