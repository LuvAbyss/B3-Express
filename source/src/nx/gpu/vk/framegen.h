/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* NVIDIA DLSS Frame Generation, through the player's own Streamline (framegen.c). Every call does nothing while it is
   off */
#ifndef SNX_VK_FRAMEGEN_H
#define SNX_VK_FRAMEGEN_H
#include "nx/gpu/vk/vk.h"
/* with frame_generation over 0, before the window and anything of Vulkan's: Streamline started. The Vulkan library to
   load in place of the system's, UTF-8, or NULL: none */
const char* vk_framegen_prepare(void);
int vk_framegen_on(void);
void vk_framegen_start(void); /* once the device is made */
/* Reflex, which is Streamline's here (reflex.c): the sleep before a frame starts, and its markers, VkLatencyMarkerNV */
void vk_framegen_sleep(u64 frame);
void vk_framegen_mark(u64 frame, u32 marker);
typedef struct {
    VkImage depth, mv; /* in GENERAL, w x h. mv: to the last position, in fractions of the picture */
    VkImageView depth_view, mv_view;
    VkFormat depth_f, mv_f;
    u32 w, h;
    const float* camera;       /* as VkFsr3Scene's */
    const float* clip_to_prev; /* row vectors, without the jitter. And back */
    const float* prev_to_clip;
    float jitter[2]; /* pixels, y down */
    float zn, zf;
    int reset;
} VkFramegenScene;
/* the scene of the frame recorded now. No rendering pass open, barriers are the caller's. The command buffer's bindings
   are lost. Under vk_lock, as the next two */
void vk_framegen_scene(VkCommandBuffer cb, const VkFramegenScene* s);
void vk_framegen_picture(VkImage img, u32 w, u32 h); /* its finished picture without the interface, in GENERAL */
/* the same for the window: placed by the blit of the whole frame. The last of cb but the window's own barrier */
void vk_framegen_hudless(VkCommandBuffer cb, u64 frame, const VkImageBlit* whole);
void vk_framegen_present(u64 frame);   /* just before a present, 0 for one that isn't the game's */
void vk_framegen_presented(u64 frame); /* and just after. Both under vk_queue_lock */
#endif
