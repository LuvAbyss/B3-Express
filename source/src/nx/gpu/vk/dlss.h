/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* NVIDIA DLSS on the inputs of FSR 3.1, with the player's own nvngx_dlss.dll (dlss.c) */
#ifndef SNX_VK_DLSS_H
#define SNX_VK_DLSS_H
#include "nx/gpu/vk/vk.h"
typedef struct {
    VkImage img; /* in GENERAL */
    VkImageView view;
    VkFormat f;
    u32 w, h;
} VkDlssImage;
typedef struct {
    VkDlssImage color, depth, mv, out; /* the first three one size. mv: to the last position, in fractions of it */
    float jitter[2];                   /* pixels, y down */
    int reset;
} VkDlssFrame;
/* before the device is made: upscaler=2 and the library is beside this program */
int vk_dlss_wanted(void);
int vk_dlss_start(int can); /* with upscaler=2, once the device is made. can: it has what NGX needs */
int vk_dlss_on(void);
/* records DLSS into cb, its output written. 0: it can't run here, and FSR 3.1 has to. No rendering pass open, the inputs
   written and barriers after are the caller's. The command buffer's bindings are lost. Under vk_lock */
int vk_dlss_run(VkCommandBuffer cb, const VkDlssFrame* s);
#endif
