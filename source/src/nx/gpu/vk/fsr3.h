/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* AMD FSR 3.1 and NVIDIA DLSS: the scene's HDR colour resolved over frames, at the window's size (fsr3.c, dlss.c) */
#ifndef SNX_VK_FSR3_H
#define SNX_VK_FSR3_H
#include "nx/gpu/vk/vk.h"
typedef struct {
    VkImage color, depth, out; /* in GENERAL. color, w x h, is read, then replaced by the result made that small */
    VkFormat color_f, depth_f;
    u32 uw, uh; /* of out, which gets the result */
    VkImageView color_view, depth_view;
    u32 w, h;
    u64 frame;           /* presents so far: a gap starts the history again */
    float sharpness;     /* RCAS's, in stops: 0 the sharpest */
    const float* camera; /* 64 floats, rows: view, projection, view-projection (both with the jitter), inverse view */
    /* draws moving objects' vectors over the camera's, w x h of mv (R16G16F, in GENERAL). k: fsr3_object.frag's. Barriers
       before and after are its own */
    void (*movers)(VkImageView mv, const float* k);
} VkFsr3Scene;
/* records the passes and the copy back into color. 0 when nothing was recorded: the device lacks something, or this
   frame had its run. No rendering pass open, and a barrier before and after is the caller's. Under vk_lock */
int vk_fsr3_run(VkCommandBuffer cb, const VkFsr3Scene* s);
int vk_fsr3_on(void);                   /* upscaler=1 or 2, and the device can */
float vk_fsr3_ratio(void);              /* the output's size / the scene's, by upscaler_mode; 1 when off */
u32 vk_fsr3_phases(u32 w, u32 uw);      /* the jitter's steps for a scene w wide and an output uw wide */
VkShaderModule vk_fsr3_object_fs(void); /* the fragment stage those draws use */
#endif
