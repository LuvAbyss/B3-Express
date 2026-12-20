/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* The window backend's side of the runtime (backend/sdl3.c, windowed or headless): window, input, presenting, and
   the window half of the Vulkan renderer. */
#ifndef SNX_BACKEND_H
#define SNX_BACKEND_H
#include "common/cpu/aarch64/cpu.h"
#include "nx/runtime/ini.h"

void video_init(const char* title);
/* events and input, once per main loop pass (tick), and between two of them when the controls are read more often */
void video_poll(int tick);
void frontend_frame(void); /* screenshots and the unattended limits, after each pass */

/* the backend's .ini settings (the touch screen's mode) */
extern const IniOpt g_backend_ini[];
/* the keyboard and the mouse as player 1's controller: the mouse as the camera, and each control's keys */
extern const IniOpt g_kbm_ini[];
/* what the game's prompt for a control shows on the keyboard and mouse, from the control's first key (bit: its
   HidNpadButton bit): 0 no key, 1 a key cap with text (one to four of A-Z and 0-9), 2 the mouse's left button, 3 its
   right, 4 its wheel */
int backend_kbm_prompt(int bit, char text[5]);
/* 1 while mouse_camera is on: the right stick's prompts show the mouse */
int backend_kbm_mouse_camera(void);
/* the mouse camera's motion since the last call, in counts times mouse_sensitivity (y down, mouse_invert_y
   applied), for the game's own camera to turn by (hle/mouse_look.c), from any thread: 0 while the window doesn't
   hold the mouse. Each call marks the camera as taking the mouse, so for the next 100 ms the poll doesn't make the
   mouse's motion into the right stick */
int backend_mouse_look(float* dx, float* dy);
/* what the next call would give, without taking it */
int backend_mouse_look_ahead(float* dx, float* dy);
/* Offers a .ini or command line setting to the backend, the on-screen controls and the unattended options: 1 when
   one of them took it */
int backend_ini(const char* k, const char* v);
/* the touch screen's mode chosen in the game's menu, saved to the .ini: 0 off, 1 fingers, 2 fingers and the mouse */
void backend_touch_set(int mode);

/* The window in pixels, for the swapchain; 0 x 0 when headless */
void backend_window_size(int* w, int* h);
/* The part of the window not under system bars or a camera cutout, in pixels (the whole window when fullscreen) */
void backend_window_safe(int* x, int* y, int* w, int* h);
/* 0 while nothing presented can be seen: the window minimized or covered, or its surface taken away (Android in the
   background) */
int backend_window_shown(void);
/* changes whenever the surface comes back, so the renderer knows to make a new Vulkan surface */
u32 backend_window_generation(void);

/* fatal's message box. Called on every platform and from any thread; does nothing where there is no box */
void win_fatal_box(const char* msg);

/* Vulkan, unused when headless. The two handle types are declared here as vulkan_core.h declares them for 64-bit
   hosts (a repeated identical typedef is valid), so callers need no Vulkan header */
typedef struct VkInstance_T* VkInstance;
typedef struct VkSurfaceKHR_T* VkSurfaceKHR;
void* backend_vk_loader(void); /* the address of vkGetInstanceProcAddr */
const char* const* backend_vk_extensions(u32* n); /* the instance extensions the window needs */
int backend_vk_surface(VkInstance instance, VkSurfaceKHR* surface);

#endif
