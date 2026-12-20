/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* NVIDIA Reflex 2 Frame Warp: the finished scene turned by the mouse's last motion (framewarp.c) */
#ifndef SNX_VK_FRAMEWARP_H
#define SNX_VK_FRAMEWARP_H
#include "nx/gpu/vk/vk.h"
int vk_framewarp_wanted(void);    /* before the device is made: frame_warp=1, an upscaler, and the library is here */
void vk_framewarp_start(int can); /* with frame_warp=1, once the device is made. can: it has what NGX needs */
int vk_framewarp_on(void);
typedef struct {
    VkImage img; /* the scene, tone mapped, without the interface. In GENERAL */
    VkFormat f;  /* its own, or that without sRGB: one storage images can have */
    u32 w, h;
    const float* camera; /* as VkFsr3Scene's */
} VkWarpScene;
/* turns the picture in place to where the mouse has the camera now. 0: it stays as it is, as the mouse hasn't moved
   since this camera. No rendering pass open, barriers before and after are the caller's. The command buffer's bindings
   are lost. Under vk_lock */
int vk_framewarp_run(VkCommandBuffer cb, const VkWarpScene* s);
#endif
