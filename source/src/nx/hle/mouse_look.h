/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* Bayonetta 3 v1.2.0's play camera turned by the mouse itself (mouse_look.c) */
#ifndef SNX_HLE_MOUSE_LOOK_H
#define SNX_HLE_MOUSE_LOOK_H

void mouse_look_init(void); /* after kernel_load_symbols, before the game runs */
/* for Frame Warp (gpu/vk/framewarp.c): the game gives the renderer a scene camera, view being its 16 floats, columns */
void mouse_look_seen(const float* view);
/* how far the mouse has turned the camera since the one whose view has these rows was made, in radians about the
   world's up and the view's x. 0: that camera isn't a recent one the mouse turns. Any thread */
int mouse_look_pending(const float* rows, float* yaw, float* pitch);

#endif
