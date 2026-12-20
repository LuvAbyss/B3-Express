/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* The game's settings file, <Game>.ini (options.c): its sections, the command line's overrides, reloading it while the
   game runs and writing back what the game's menu changes; and the settings the runtime itself owns */
#ifndef SNX_OPTIONS_H
#define SNX_OPTIONS_H
#include <stddef.h>

#include "nx/runtime/startup.h"

extern int g_opt_fullscreen; /* fullscreen: the .ini's, or this run's from -f or --fullscreen=0|1 (startup.h) */

/* --key=value: k's value for this run, over the file's, which keeps its own. Before ini_open; v is kept, not copied */
void ini_override(const char* k, const char* v);
/* a value the game's menu set, already applied: written to the file at the next poll, even over an edit made meanwhile */
void ini_set(const char* k, const char* v);
/* every setting of the file's sections but the game's own (a control's place), a line each on stdout, nine fields
   between tabs: the section (with /page for a page of its own), the key, its default, int | float | text, the lowest
   and highest number, the help on one line, the menus' name, and the values as value=word between '|' (empty for a
   typed one). scarletnx --settings prints it for the launcher's Settings */
void ini_list(void);
/* 1 for a key of the file or an unattended-run option (platform/unattended.h): the driver passes only those on to a
   game (driver.h) */
int snx_setting_known(const char* key);
/* reads path, applies it with the overrides, writes it back with its help, and watches it: ini_poll reloads it when it
   changes and saves what the game's menu set */
void ini_open(const char* path);
/* about once a second, from the main loop. final: at exit, where an edit still being saved is left for the next start
   unless the menu's changes need writing, which is then done over the file as it is */
void ini_poll(int final);
extern int g_opt_docked, g_opt_lang;
/* fps_limit: 0 = no limit, SNX_FPS_GAME = the game's own pace (its swap interval), else frames a second (10 to 1000) */
#define SNX_FPS_GAME (-1)
extern int g_opt_fps;                              /* atomic: the game's threads read it */
void fps_limit_text(int fps, char* out, size_t n); /* g_opt_fps as fps_limit's value: "game", "0", "30"... */
extern int g_opt_diag, g_opt_shadows, g_opt_prof;
/* auto_stub_ipc: 1 = a service command the runtime doesn't declare answers success with no outputs, 0 = the
   console's UnknownCommandId (hle/kernel/ipc.c's stub_ok, sm's stand-in for a service there isn't) */
extern int g_opt_auto_stub_ipc;
extern int g_opt_network; /* network: 1 = the game is online through the host (hle/services/network) */
extern float g_opt_resf;  /* resolution: the scale of render targets */
extern int g_opt_upscaler, g_opt_upscaler_mode; /* 0 off, 1 FSR 3.1, 2 DLSS (gpu/vk/fsr3.c); 0 to 4 */
extern int g_opt_reflex;                        /* gpu/vk/reflex.c */
extern int g_opt_frame_warp;                    /* gpu/vk/framewarp.c */
extern int g_opt_frame_generation;              /* frames made for each of the game's: gpu/vk/framegen.c */
extern float g_opt_fsr, g_opt_fsr_sharpness;    /* fsr: scene smaller than resolution by this, 0 off; stops */
extern int g_opt_vsync;                         /* vsync: 0 = at once, 1 = mailbox, 2 = FIFO */
extern int g_opt_mute_unfocused; /* mute_unfocused: 1 = the sound stops while another window has the focus */
extern int g_opt_frame_rate;     /* frame_rate: 60, or 61 to 120 where hle/scene60.c knows the game */
extern int g_opt_cutscene_fps;   /* cutscene_fps: 30 as the game asks, 60 where hle/scene60.c knows the game */
extern int g_opt_dither;         /* dither: the game's screen-door fade, gpu/vk/dither.h's DITHER_* */
extern int g_opt_fast_renderer;  /* fast_renderer: 1 = SNX_NVN_FRONTEND=2 and RELEASE_ONLY=1 unless set (main.c) */
extern int g_opt_aniso;          /* anisotropy: 0 = the game's, else at least that much for mipmapped 2D textures */
extern float g_opt_lod_bias;
extern float g_opt_aspect;  /* aspect_ratio: the game's picture width / height, 0 its 16:9 (hle/aspect.c) */
extern int g_opt_hud_area;  /* hud_area: 0 the HUD at the screen's edges, 1 in the middle 16:9 (hle/aspect.c) */
extern int g_opt_model_lod; /* model_lod: 0 the game's, 1 every model at its finest (hle/model_lod.c) */
extern int g_opt_film_grain;
/* film_grain: 1 the game's, 0 its tonemap stages draw none (gpu/vk/nvn_res.c) */ /* texture_lod_bias: added to the mip level of the same samplers */

#endif
