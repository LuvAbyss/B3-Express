/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* NVIDIA DLSS Frame Generation, called as VODKA calls it (github.com/skuza-oss/vodka, crates/larp-gpu, GPL-3.0-or-later):
   through Streamline (sl.interposer.dll and its plugins), the player's own beside this program. Streamline stands between
   this program and the Vulkan loader: it adds what it needs to the device, makes a swapchain with more images, and at
   each present draws the frames between the last one and this one and shows them evenly spaced, on a thread of its own.

   For that it needs, for each frame: the scene's depth and motion vectors as the upscaler got them (fsr3.c), the picture
   before the interface went over it, so that stays sharp, the camera's constants, and Reflex's markers, by which it knows
   what frame a present is of. They are given while the frame is recorded, when the next one already draws to the same
   images, so Streamline takes copies in the frame's own commands (ONLY_NOW).

   A frame without a 3D scene (a menu, a load, a movie) has none of that, and is shown alone.

   NVIDIA gives this to the RTX 40 cards and newer. A player's own MFGUnlocker.dll beside this program, if there is one,
   is loaded before Streamline, which is how VODKA has it on older cards.

   No header or library of NVIDIA's is in this repository: the declarations are our own, from Streamline's public
   interface (MIT), version 2.14 */
#include "nx/gpu/vk/framegen.h"
#ifdef _WIN32
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "nx/gpu/vk/fsr3.h"
#include "nx/gpu/vk/ngx.h"
#include "nx/gpu/vk/reflex.h"
#include "nx/runtime/options.h"
#include "nx/runtime/platform/log.h"
#include "nx/runtime/platform/plat.h"

/* ---- Streamline's structures: each starts with its type and version */
typedef struct {
    void* next;
    u32 a;
    u16 b, c;
    u8 d[8];
    u64 version;
} Base;
typedef struct {
    Base base;
    u8 console;
    u32 log_level;
    const wchar_t* const* paths;
    u32 npaths;
    const wchar_t* logs;
    void *allocate, *release;
    void (*log)(u32 type, const char* text);
    u64 flags;
    const u32* features;
    u32 nfeatures, app, engine;
    const char *engine_version, *project;
    u32 api;
} Preferences;
typedef struct {
    Base base;
    u8* luid;
    u32 luid_size;
    VkPhysicalDevice phys;
} Adapter;
typedef struct {
    Base base;
    u32 value;
} Viewport;
typedef struct {
    Base base;
    u32 mode, limit_us;
    u8 markers;
    u16 key;
    u32 thread;
} ReflexOptions;
typedef struct {
    Base base;
    u8 type; /* 0: an image */
    VkImage img;
    VkDeviceMemory mem;
    VkImageView view;
    u32 layout, w, h, format, mips, layers;
    u64 address;
    u32 flags, usage;
    u16 internal, reserved;
} SlResource;
typedef struct {
    Base base;
    SlResource* r;
    u32 type, lifecycle;
    u32 top, left, w, h;
} Tag;
typedef struct {
    Base base;
    float view_to_clip[16], clip_to_view[16], clip_to_lens[16], clip_to_prev[16], prev_to_clip[16]; /* row vectors */
    float jitter[2], mv_scale[2], pinhole[2], pos[3], up[3], right[3], forward[3];
    float zn, zf, fov, aspect, mv_invalid;
    u8 depth_inverted, camera_motion, mv_3d, reset, orthographic, mv_dilated, mv_jittered;
    float separation;
} Constants;
typedef struct {
    Base base;
    u32 mode, generate, flags, dynamic_w, dynamic_h, back_buffers, mv_w, mv_h, color_w, color_h;
    u32 color_f, mv_f, depth_f, hudless_f, ui_f;
    void* on_error;
    u8 reserved15;
    u32 parallelism;
    u8 ui_recomposition;
    float target;
} Options;
typedef struct {
    Base base;
    u64 vram;
    u32 status, least_size, presented, most;
    u8 reserved4, vsync;
    void* fence;
    u64 fence_value;
    u8 dynamic;
} State;
_Static_assert(sizeof(Base) == 32 && sizeof(Preferences) == 144 && sizeof(SlResource) == 112 && sizeof(Tag) == 64 &&
                   sizeof(Constants) == 456 && sizeof(Options) == 120 && sizeof(State) == 88,
               "Streamline structures");
#define BASE(v, a, b, c, ...) {NULL, a, b, c, {__VA_ARGS__}, v}
static const Base k_tag = BASE(1, 0x4c6a5aad, 0xb445, 0x496c, 0x87, 0xff, 0x1a, 0xf3, 0x84, 0x5b, 0xe6, 0x53);
static const Base k_resource = BASE(1, 0x3a9d70cf, 0x2418, 0x4b72, 0x83, 0x91, 0x13, 0xf8, 0x72, 0x1c, 0x72, 0x61);
static const Base k_options = BASE(5, 0xfac5f1cb, 0x2dfd, 0x4f36, 0xa1, 0xe6, 0x3a, 0x9e, 0x86, 0x52, 0x56, 0xc5);
static const Base k_state = BASE(4, 0xcc8ac8e1, 0xa179, 0x44f5, 0x97, 0xfa, 0xe7, 0x41, 0x12, 0xf9, 0xbc, 0x61);
static const Viewport k_view = {BASE(1, 0x171b6435, 0x9b3c, 0x4fc8, 0x99, 0x94, 0xfb, 0xe5, 0x25, 0x69, 0xaa, 0xa4), 0};
enum { REFLEX = 3, PCL = 4, DLSS_G = 1000 };
enum { T_DEPTH, T_MV, T_HUDLESS };
#define ONLY_NOW 0
#define SDK      (2ull << 48 | 14ull << 32 | 16ull << 16 | 0xfedc)

typedef struct Token Token;
#define KEPT 8 /* frames from a frame's start to its present: 3 or 4. Streamline itself keeps 6 */
static struct {
    HMODULE lib;
    int ok;
    int (*init)(const Preferences*, u64);
    int (*supported)(u32, const Adapter*);
    int (*function)(u32, const char*, void**);
    int (*token)(Token**, const u32*);
    int (*constants)(const Constants*, const Token*, const Viewport*);
    int (*tag)(const Token*, const Viewport*, const Tag*, u32, VkCommandBuffer);
    int (*set_options)(const Viewport*, const Options*);
    int (*state)(const Viewport*, State*, const Options*);
    int (*reflex)(const ReflexOptions*);
    int (*sleep)(const Token*);
    int (*marker)(u32, const Token*);
    Token* kept[KEPT];
    u64 scene, picture; /* the frames they were last given for */
    u64 ready[KEPT];    /* the frames with all three tags. Under vk_queue_lock */
    VkImage post;       /* of vk_framegen_picture */
    u32 post_w, post_h;
    VkImage hudless;
    VmaAllocation mem;
    VkImageView view;
    VkFormat f;
    VkExtent2D size;
    u32 generate; /* as the card lets it */
    int running;
    u64 real, shown, errors;
} g;

static int off(const char* why, int r) {
    g.ok = 0;
    WARN("vulkan: frame generation is off: %s (%d)\n", why, r);
    return 0;
}
static void sl_log(u32 type, const char* text) {
    static int all = -1;
    if (all < 0) all = getenv("SNX_STREAMLINE_LOG") != NULL;
    if (all)
        LOG("streamline: %s", text);
    else if (type == 2)
        WARN_LIMIT(20, "streamline: %s", text);
}

/* Where the window goes to the display directly, Streamline leaves the spacing of more than one made frame to the card
   (flip metering, VK_NV_present_metering), and gives them all one output. The driver lists that for cards without the
   hardware too, and the unlocker refuses such a frame, then stays at 2x. So with the unlocker, Streamline's list of
   the card's extensions comes without it, and Streamline spaces the frames itself. It takes the Vulkan loader's
   functions by GetProcAddress, whose place among its imports gets ours */
static PFN_vkGetInstanceProcAddr g_instance_proc;
static PFN_vkEnumerateDeviceExtensionProperties g_extensions;
static VkResult VKAPI_CALL no_metering(VkPhysicalDevice d, const char* layer, u32* n, VkExtensionProperties* out) {
    u32 all = 0, kept = 0, room = *n;
    VkExtensionProperties* e;
    VkResult r = g_extensions(d, layer, &all, NULL);
    if (r != VK_SUCCESS) return r;
    e = calloc(all ? all : 1, sizeof *e);
    if (!e) return VK_ERROR_OUT_OF_HOST_MEMORY;
    r = g_extensions(d, layer, &all, e);
    for (u32 i = 0; i < all && r >= 0; i++)
        if (strcmp(e[i].extensionName, "VK_NV_present_metering")) {
            if (out && kept == room) {
                r = VK_INCOMPLETE;
                break;
            }
            if (out) out[kept] = e[i];
            kept++;
        }
    *n = kept;
    free(e);
    return r;
}
static PFN_vkVoidFunction VKAPI_CALL instance_proc(VkInstance i, const char* name) {
    PFN_vkVoidFunction f = g_instance_proc(i, name);
    if (!f || strcmp(name, "vkEnumerateDeviceExtensionProperties")) return f;
    g_extensions = (PFN_vkEnumerateDeviceExtensionProperties)f;
    return (PFN_vkVoidFunction)no_metering;
}
static FARPROC WINAPI loader_proc(HMODULE m, const char* name) {
    FARPROC f = GetProcAddress(m, name);
    if (!f || (uintptr_t)name < 65536 || m != GetModuleHandleW(L"vulkan-1.dll")) return f;
    if (!strcmp(name, "vkGetInstanceProcAddr")) {
        g_instance_proc = (PFN_vkGetInstanceProcAddr)f;
        return (FARPROC)instance_proc;
    }
    if (!strcmp(name, "vkEnumerateDeviceExtensionProperties")) {
        g_extensions = (PFN_vkEnumerateDeviceExtensionProperties)f;
        return (FARPROC)no_metering;
    }
    return f;
}
static void hide_metering(void) {
    u8* m = (u8*)g.lib;
    const IMAGE_NT_HEADERS* nt = (const IMAGE_NT_HEADERS*)(m + ((const IMAGE_DOS_HEADER*)m)->e_lfanew);
    const IMAGE_IMPORT_DESCRIPTOR* d =
        (const IMAGE_IMPORT_DESCRIPTOR*)(m +
                                         nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
    for (; d->Name; d++) {
        const IMAGE_THUNK_DATA* name = (const IMAGE_THUNK_DATA*)(m + d->OriginalFirstThunk);
        IMAGE_THUNK_DATA* at = (IMAGE_THUNK_DATA*)(m + d->FirstThunk);
        for (; name->u1.AddressOfData; name++, at++) {
            DWORD was;
            if (IMAGE_SNAP_BY_ORDINAL(name->u1.Ordinal) ||
                strcmp((const char*)((const IMAGE_IMPORT_BY_NAME*)(m + name->u1.AddressOfData))->Name,
                       "GetProcAddress"))
                continue;
            if (!VirtualProtect(at, sizeof *at, PAGE_READWRITE, &was)) return;
            at->u1.Function = (uintptr_t)loader_proc;
            VirtualProtect(at, sizeof *at, was, &was);
            return;
        }
    }
}

const char* vk_framegen_prepare(void) {
    static const char* const need[] = {"sl.interposer.dll", "sl.common.dll",      "sl.dlss_g.dll",  "sl.reflex.dll",
                                       "sl.pcl.dll",        "NvLowLatencyVk.dll", "nvngx_dlssg.dll"};
    static const u32 features[] = {DLSS_G, REFLEX, PCL};
    static wchar_t dir[MAX_PATH], path[MAX_PATH + 40];
    static char utf8[4 * MAX_PATH];
    const wchar_t* paths[] = {dir};
    Preferences p = {.base = BASE(1, 0x1ca10965, 0xbf8e, 0x432b, 0x8d, 0xa1, 0x67, 0x16, 0xd8, 0x79, 0xfb, 0x14),
                     .log_level = 1,
                     .paths = paths,
                     .npaths = 1,
                     .log = sl_log,
                     .flags = 1 | 128, /* the command buffer's state stays ours to restore; tags belong to a frame */
                     .features = features,
                     .nfeatures = 3,
                     .engine_version = "1.0",
                     .project = "6c1f2d0e-93b7-4a58-8e4d-b3e0a7d5c214", /* ngx.c's */
                     .api = 2};
    u64 t0 = plat_ns();
    DWORD n;
    int r, unlocked = 0;
    if (!g_opt_frame_generation || g_opt_headless) return NULL;
    if (!g_opt_upscaler) {
        off("it needs upscaler=1 or 2", 0);
        return NULL;
    }
    for (u32 i = 0; i < sizeof need / sizeof *need; i++)
        if (!vk_ngx_dll(need[i])) {
            WARN("vulkan: frame generation is off: no %s beside this program\n", need[i]);
            return NULL;
        }
    n = GetModuleFileNameW(NULL, dir, MAX_PATH);
    if (!n || n >= MAX_PATH) return NULL;
    *wcsrchr(dir, L'\\') = 0;
    if (vk_ngx_dll("MFGUnlocker.dll")) {
        swprintf(path, MAX_PATH + 40, L"%ls\\MFGUnlocker.dll", dir);
        unlocked = LoadLibraryW(path) != NULL;
        LOG("vulkan: MFGUnlocker.dll beside this program %s\n", unlocked ? "loaded" : "could not be loaded");
    }
    swprintf(path, MAX_PATH + 40, L"%ls\\sl.interposer.dll", dir);
    if (!(g.lib = LoadLibraryW(path))) {
        off("sl.interposer.dll could not be loaded", (int)GetLastError());
        return NULL;
    }
    if (unlocked) hide_metering();
    const struct {
        const char* name;
        void* at;
    } fn[] = {{"slInit", &g.init},
              {"slIsFeatureSupported", &g.supported},
              {"slGetFeatureFunction", &g.function},
              {"slGetNewFrameToken", &g.token},
              {"slSetConstants", &g.constants},
              {"slSetTagForFrame", &g.tag}};
    for (u32 i = 0; i < sizeof fn / sizeof *fn; i++) {
        FARPROC a = GetProcAddress(g.lib, fn[i].name);
        if (!a) {
            off("its Streamline is too old", 0);
            g.lib = NULL;
            return NULL;
        }
        memcpy(fn[i].at, &a, sizeof a);
    }
    if ((r = g.init(&p, SDK))) {
        off("Streamline did not start", r);
        g.lib = NULL;
        return NULL;
    }
    LOG("vulkan: Streamline started in %.1f s\n", (double)(plat_ns() - t0) / 1e9);
    if (!WideCharToMultiByte(CP_UTF8, 0, path, -1, utf8, sizeof utf8, NULL, NULL)) return NULL;
    return utf8;
}

void vk_framegen_start(void) {
    const Adapter a = {.base = BASE(1, 0x677315f, 0xa746, 0x4492, 0x9f, 0x42, 0xcb, 0x61, 0x42, 0xc9, 0xc3, 0xd4),
                       .phys = g_vk.phys};
    const ReflexOptions ro = {
        .base = BASE(1, 0xf03af81a, 0x6d0b, 0x4902, 0xa6, 0x51, 0xc4, 0x96, 0x5e, 0x21, 0x54, 0x34), .mode = 1};
    const struct {
        u32 feature;
        const char* name;
        void* at;
    } fn[] = {{DLSS_G, "slDLSSGSetOptions", &g.set_options},
              {DLSS_G, "slDLSSGGetState", &g.state},
              {REFLEX, "slReflexSetOptions", &g.reflex},
              {REFLEX, "slReflexSleep", &g.sleep},
              {PCL, "slPCLSetMarker", &g.marker}};
    int r;
    if (!g.lib) return;
    if ((r = g.supported(DLSS_G, &a)) || (r = g.supported(REFLEX, &a))) {
        off("not on this card, or the display driver is older than it asks for", r);
        return;
    }
    for (u32 i = 0; i < sizeof fn / sizeof *fn; i++) {
        void* f = NULL;
        if ((r = g.function(fn[i].feature, fn[i].name, &f)) || !f) {
            off("Streamline lacks a function", r);
            return;
        }
        memcpy(fn[i].at, &f, sizeof f);
    }
    if ((r = g.reflex(&ro))) {
        off("Reflex did not start, which it needs", r);
        return;
    }
    g.generate = (u32)g_opt_frame_generation;
    g_opt_reflex = 1; /* it runs in any case: the input is read for it, and the frames' holds go before that */
    g.ok = 1;
    LOG("vulkan: frame generation ready, %ux\n", g.generate + 1);
}
int vk_framegen_on(void) { return g.ok; }

/* the game's thread takes a frame's token at its start, all others find it there */
static Token* token(u64 frame) { return frame ? __atomic_load_n(&g.kept[frame % KEPT], __ATOMIC_ACQUIRE) : NULL; }
void vk_framegen_sleep(u64 frame) {
    u32 id = (u32)frame;
    Token* t = NULL;
    if (g.token(&t, &id)) t = NULL;
    __atomic_store_n(&g.kept[frame % KEPT], t, __ATOMIC_RELEASE);
    if (t) g.sleep(t);
}
void vk_framegen_mark(u64 frame, u32 marker) {
    const Token* t = token(frame);
    if (t) g.marker(marker, t);
}

static SlResource resource(VkImage i, VkImageView v, VkFormat f, u32 w, u32 h) {
    return (SlResource){.base = k_resource,
                        .img = i,
                        .view = v,
                        .layout = VK_IMAGE_LAYOUT_GENERAL,
                        .w = w,
                        .h = h,
                        .format = f,
                        .mips = 1,
                        .layers = 1,
                        .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                                 VK_IMAGE_USAGE_TRANSFER_DST_BIT};
}
static Tag tag(SlResource* r, u32 type) {
    return (Tag){.base = k_tag, .r = r, .type = type, .lifecycle = ONLY_NOW, .w = r->w, .h = r->h};
}

void vk_framegen_scene(VkCommandBuffer cb, const VkFramegenScene* s) {
    const u64 frame = vk_reflex_recording();
    const Token* t = token(frame);
    const float *v = s->camera, *p = v + 16;
    Constants c = {.base = BASE(2, 0xdcd35ad7, 0x4e4a, 0x4bad, 0xa9, 0x0c, 0xe0, 0xc4, 0x9e, 0xb2, 0x3a, 0xfe),
                   .clip_to_lens = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1},
                   .jitter = {s->jitter[0], s->jitter[1]},
                   .mv_scale = {1, 1},
                   .pos = {v[51], v[55], v[59]},
                   .up = {v[4], v[5], v[6]},
                   .right = {v[0], v[1], v[2]},
                   .forward = {-v[8], -v[9], -v[10]},
                   .zn = s->zn,
                   .zf = s->zf,
                   .fov = 2 * atanf(1 / p[5]),
                   .aspect = p[5] / p[0],
                   .mv_invalid = 3.0e38f,
                   .camera_motion = 1,
                   .reset = (u8)(s->reset || g.scene + 1 != frame),
                   .separation = 40};
    SlResource d = resource(s->depth, s->depth_view, s->depth_f, s->w, s->h),
               m = resource(s->mv, s->mv_view, s->mv_f, s->w, s->h);
    const Tag tags[2] = {tag(&d, T_DEPTH), tag(&m, T_MV)};
    int r;
    if (!g.ok || !t || g.scene == frame) return;
    c.view_to_clip[0] = p[0];
    c.view_to_clip[5] = p[5];
    c.view_to_clip[10] = p[10];
    c.view_to_clip[11] = -1;
    c.view_to_clip[14] = p[11];
    c.clip_to_view[0] = 1 / p[0];
    c.clip_to_view[5] = 1 / p[5];
    c.clip_to_view[11] = 1 / p[11];
    c.clip_to_view[14] = -1;
    c.clip_to_view[15] = p[10] / p[11];
    memcpy(c.clip_to_prev, s->clip_to_prev, sizeof c.clip_to_prev);
    memcpy(c.prev_to_clip, s->prev_to_clip, sizeof c.prev_to_clip);
    vk_defer_flush(); /* Streamline records into the command buffer itself */
    if ((r = g.tag(t, &k_view, tags, 2, cb)) || (r = g.constants(&c, t, &k_view))) {
        WARN_LIMIT(4, "vulkan: Streamline refused a frame's scene (%d)\n", r);
        return;
    }
    g.scene = frame;
}

void vk_framegen_picture(VkImage img, u32 w, u32 h) {
    g.picture = vk_reflex_recording();
    g.post = img;
    g.post_w = w;
    g.post_h = h;
}

/* g.hudless as the window's images. Its size changes with the swapchain only, which waits for the device */
static int hudless(void) {
    VkImageCreateInfo ii = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                            .imageType = VK_IMAGE_TYPE_2D,
                            .format = g_vk.sc_format,
                            .extent = {g_vk.sc_extent.width, g_vk.sc_extent.height, 1},
                            .mipLevels = 1,
                            .arrayLayers = 1,
                            .samples = VK_SAMPLE_COUNT_1_BIT,
                            .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                                     VK_IMAGE_USAGE_TRANSFER_DST_BIT};
    VmaAllocationCreateInfo ai = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE};
    VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                                .viewType = VK_IMAGE_VIEW_TYPE_2D,
                                .format = g_vk.sc_format,
                                .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    if (g.hudless && g.f == ii.format && g.size.width == ii.extent.width && g.size.height == ii.extent.height) return 1;
    if (g.view) vkDestroyImageView(g_vk.dev, g.view, NULL);
    if (g.hudless) vmaDestroyImage(g_vk.vma, g.hudless, g.mem);
    g.view = VK_NULL_HANDLE;
    g.hudless = VK_NULL_HANDLE;
    if (!VK_OK(vmaCreateImage(g_vk.vma, &ii, &ai, &g.hudless, &g.mem, NULL))) {
        g.hudless = VK_NULL_HANDLE;
        return off("no memory for its picture", 0);
    }
    vi.image = g.hudless;
    if (!VK_OK(vkCreateImageView(g_vk.dev, &vi, NULL, &g.view))) return off("no view of its picture", 0);
    g.f = ii.format;
    g.size = g_vk.sc_extent;
    return 1;
}

void vk_framegen_hudless(VkCommandBuffer cb, u64 frame, const VkImageBlit* whole) {
    static const VkClearColorValue black = {{0, 0, 0, 1}};
    static const VkImageSubresourceRange all = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    const Token* t = token(frame);
    VkImageBlit b = *whole;
    int r;
    if (!g.ok || !t || g.scene != frame || g.picture != frame || !hudless()) return;
    for (int i = 0; i < 2; i++) { /* the whole picture, turned as the frame is */
        b.srcOffsets[i].x = whole->srcOffsets[i].x > whole->srcOffsets[!i].x ? (i32)g.post_w : 0;
        b.srcOffsets[i].y = whole->srcOffsets[i].y > whole->srcOffsets[!i].y ? (i32)g.post_h : 0;
    }
    vk_barrier(cb, g.hudless, VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0,
               VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
               VK_IMAGE_LAYOUT_GENERAL);
    vkCmdClearColorImage(cb, g.hudless, VK_IMAGE_LAYOUT_GENERAL, &black, 1, &all);
    vk_barrier(cb, g.hudless, VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
               VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
               VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_GENERAL);
    vk_barrier(cb, g.post, VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
               VK_ACCESS_2_MEMORY_WRITE_BIT, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
               VK_ACCESS_2_TRANSFER_READ_BIT, VK_IMAGE_LAYOUT_GENERAL);
    vkCmdBlitImage(cb, g.post, VK_IMAGE_LAYOUT_GENERAL, g.hudless, VK_IMAGE_LAYOUT_GENERAL, 1, &b, VK_FILTER_LINEAR);
    vk_barrier(cb, g.hudless, VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
               VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
               VK_ACCESS_2_MEMORY_READ_BIT, VK_IMAGE_LAYOUT_GENERAL);
    SlResource h = resource(g.hudless, g.view, g.f, g.size.width, g.size.height);
    const Tag one = tag(&h, T_HUDLESS);
    vk_defer_flush();
    if ((r = g.tag(t, &k_view, &one, 1, cb))) {
        WARN_LIMIT(4, "vulkan: Streamline refused a frame's picture (%d)\n", r);
        return;
    }
    vk_queue_lock();
    g.ready[frame % KEPT] = frame;
    vk_queue_unlock();
}

void vk_framegen_present(u64 frame) {
    const int run = frame && g.ready[frame % KEPT] == frame;
    const float ratio = vk_fsr3_ratio();
    const Options o = {.base = k_options,
                       .mode = (u32)run,
                       .generate = g.generate,
                       .flags = 2 | 8, /* the scene's size changes, by the game's steps; its memory stays while off */
                       .dynamic_w = (u32)((float)g_vk.sc_extent.width / ratio),
                       .dynamic_h = (u32)((float)g_vk.sc_extent.height / ratio),
                       .reserved15 = 2};
    int r;
    if (!g.ok) return;
    if ((r = g.set_options(&k_view, &o))) WARN_LIMIT(4, "vulkan: Streamline refused the options (%d)\n", r);
    g.running = run && !r;
}

void vk_framegen_presented(u64 frame) {
    State s = {.base = k_state};
    if (!g.ok || !frame || g.state(&k_view, &s, NULL)) return;
    g.real++;
    g.shown += s.presented;
    if (g.running && s.status && g.errors++ % 600 == 0)
        WARN("vulkan: frame generation: Streamline's status is %x\n", s.status);
    if (g.running && s.most && s.most < g.generate) {
        LOG("vulkan: this card generates %u frames at most\n", s.most);
        g.generate = s.most;
    }
    if (g.real % 600) return;
    LOG("vulkan: frame generation: %llu frames of the game, %llu shown; %llu MB\n", (unsigned long long)g.real,
        (unsigned long long)g.shown, (unsigned long long)(s.vram >> 20));
    g.real = g.shown = 0;
}
#else /* shortcut: Windows only, as dlss.c */
const char* vk_framegen_prepare(void) { return NULL; }
int vk_framegen_on(void) { return 0; }
void vk_framegen_start(void) {}
void vk_framegen_sleep(u64 frame) { (void)frame; }
void vk_framegen_mark(u64 frame, u32 marker) { (void)frame, (void)marker; }
void vk_framegen_scene(VkCommandBuffer cb, const VkFramegenScene* s) { (void)cb, (void)s; }
void vk_framegen_picture(VkImage img, u32 w, u32 h) { (void)img, (void)w, (void)h; }
void vk_framegen_hudless(VkCommandBuffer cb, u64 frame, const VkImageBlit* whole) {
    (void)cb, (void)frame, (void)whole;
}
void vk_framegen_present(u64 frame) { (void)frame; }
void vk_framegen_presented(u64 frame) { (void)frame; }
#endif
