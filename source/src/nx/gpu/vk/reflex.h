/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* NVIDIA Reflex through the display driver's own VK_NV_low_latency2 (reflex.c). Every call does nothing while it is off */
#ifndef SNX_VK_REFLEX_H
#define SNX_VK_REFLEX_H
#include "nx/gpu/vk/vk.h"
int vk_reflex_stats(void);      /* SNX_REFLEX_STATS=1: the times from a frame's start to the display are measured */
int vk_reflex_wanted(void);     /* before the device is made: reflex=1, with a window */
void vk_reflex_start(int can);  /* once the device is made. can: it has the extensions */
int vk_reflex_on(void);         /* the swapchain is to be made for it */
u64 vk_reflex_recording(void);  /* the number of the frame recorded now, 0 none. Under vk_lock */
void vk_reflex_swapchain(void); /* after each swapchain is made. Under vk_queue_lock */
u64 vk_reflex_frame_start(
    void); /* the game's thread, as a frame of it starts: waits while the driver says so. Its number */
/* a frame's number on its submits, NULL without one. Under vk_lock */
const void* vk_reflex_submit(void);
void vk_reflex_recorded(u64 frame);                      /* its last submit went. Under vk_lock */
void vk_reflex_present(u64 frame, VkPresentInfoKHR* pi); /* just before its present: the number goes on it */
void vk_reflex_presented(u64 frame);                     /* and just after. Both under vk_queue_lock */
#endif
