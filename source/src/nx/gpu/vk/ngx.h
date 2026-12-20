/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* NVIDIA's NGX, the runtime its display driver installs, for DLSS (dlss.c) and Frame Warp (framewarp.c). Nothing of
   NVIDIA's is in this repository or a release: no header, no library, no DLL. The runtime loads the player's own
   nvngx_*.dll from this program's folder. The declarations are our own, from the interface's public facts */
#ifndef SNX_VK_NGX_H
#define SNX_VK_NGX_H
#include "nx/gpu/vk/vk.h"
int vk_ngx_dll(const char* name); /* the library is beside this program. Any time */
/* once the device is made, with what NGX needs: its extensions and buffer addresses. 0, logged: it didn't start */
int vk_ngx_start(void);

typedef u32 Result; /* 1 = success */
typedef struct {
    void** vt;
} Param; /* a C++ interface, by its slots in MSVC's order: checked by a round trip before use */
enum { SET_P = 0, SET_I = 3, SET_U = 4, SET_F = 6, GET_I = 11, GET_U = 12 };
typedef struct Feature Feature;
typedef struct {
    VkImageView view;
    VkImage img;
    VkImageSubresourceRange range;
    VkFormat f;
    u32 w, h;
    u32 type; /* 0: an image view */
    u8 storage;
} Resource;
_Static_assert(sizeof(Resource) == 56, "NGX structures");

static inline void set_p(Param* p, const char* n, void* v) {
    ((void (*)(Param*, const char*, void*))p->vt[SET_P])(p, n, v);
}
static inline void set_i(Param* p, const char* n, int v) {
    ((void (*)(Param*, const char*, int))p->vt[SET_I])(p, n, v);
}
static inline void set_u(Param* p, const char* n, u32 v) {
    ((void (*)(Param*, const char*, u32))p->vt[SET_U])(p, n, v);
}
static inline void set_f(Param* p, const char* n, float v) {
    ((void (*)(Param*, const char*, float))p->vt[SET_F])(p, n, v);
}
static inline Result get_i(Param* p, const char* n, int* v) {
    return ((Result (*)(Param*, const char*, int*))p->vt[GET_I])(p, n, v);
}
static inline Result get_u(Param* p, const char* n, u32* v) {
    return ((Result (*)(Param*, const char*, u32*))p->vt[GET_U])(p, n, v);
}

/* filled by vk_ngx_start */
extern struct VkNgx {
    Result (*caps)(Param**);
    Result (*alloc)(Param**);
    Result (*destroy)(Param*);
    Result (*create)(VkDevice, VkCommandBuffer, int, Param*, Feature**);
    Result (*release)(Feature*);
    Result (*evaluate)(VkCommandBuffer, const Feature*, const Param*, void*);
} g_ngx;
#endif
