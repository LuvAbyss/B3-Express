/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* NGX found and started once, for whichever of its features are on (ngx.h) */
#ifdef _WIN32
#include "nx/gpu/vk/ngx.h"
#include <string.h>
#include <wchar.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "nx/runtime/platform/log.h"
#include "nx/runtime/platform/plat.h"

typedef struct {
    const wchar_t* const* path; /* the folders the DLLs are looked for in */
    u32 n;
    void* internal;
    void* log_cb;
    int log_level;
    u8 log_only;
} Common;
_Static_assert(sizeof(Common) == 40, "NGX structures");
struct VkNgx g_ngx;

static const wchar_t* folder(void) { /* this program's, "" when it can't be told */
    static wchar_t dir[MAX_PATH];
    wchar_t* end;
    DWORD n;
    if (dir[0]) return dir;
    n = GetModuleFileNameW(NULL, dir, MAX_PATH);
    end = n && n < MAX_PATH ? wcsrchr(dir, L'\\') : NULL;
    if (end)
        *end = 0;
    else
        dir[0] = 0;
    return dir;
}
int vk_ngx_dll(const char* name) {
    wchar_t p[MAX_PATH + 40];
    swprintf(p, MAX_PATH + 40, L"%ls\\%hs", folder(), name);
    return folder()[0] && GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
}

/* the display driver's NGX runtime: in System32, else in the folder the driver names in the registry */
static HMODULE runtime(void) {
    static const wchar_t* const name[2] = {L"_nvngx.dll", L"nvngx.dll"};
    wchar_t d[MAX_PATH], p[MAX_PATH + 16];
    DWORD n = sizeof d;
    HMODULE m;
    for (int i = 0; i < 2; i++)
        if ((m = LoadLibraryExW(name[i], NULL, LOAD_LIBRARY_SEARCH_SYSTEM32))) return m;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"System\\CurrentControlSet\\Services\\nvlddmkm\\NGXCore", L"NGXPath",
                     RRF_RT_REG_SZ, NULL, d, &n) != ERROR_SUCCESS)
        return NULL;
    for (int i = 0; i < 2; i++) {
        swprintf(p, MAX_PATH + 16, L"%ls\\%ls", d, name[i]);
        if ((m = LoadLibraryExW(p, NULL, LOAD_WITH_ALTERED_SEARCH_PATH))) return m;
    }
    return NULL;
}

static int failed(const char* why, Result r) {
    WARN("vulkan: NVIDIA NGX did not start: %s (%08x)\n", why, r);
    return 0;
}
static int start(void) {
    /* NGX wants a project id, any GUID: this one is ours */
    static const char id[] = "6c1f2d0e-93b7-4a58-8e4d-b3e0a7d5c214";
    Result (*init)(const char*, int, const char*, const wchar_t*, VkInstance, VkPhysicalDevice, VkDevice, void*, void*,
                   int, const Common*);
    const struct {
        const char* name;
        void* at;
    } fn[] = {{"NVSDK_NGX_VULKAN_Init_ProjectID_Ext", &init},
              {"NVSDK_NGX_VULKAN_GetCapabilityParameters", &g_ngx.caps},
              {"NVSDK_NGX_VULKAN_AllocateParameters", &g_ngx.alloc},
              {"NVSDK_NGX_VULKAN_DestroyParameters", &g_ngx.destroy},
              {"NVSDK_NGX_VULKAN_CreateFeature1", &g_ngx.create},
              {"NVSDK_NGX_VULKAN_ReleaseFeature", &g_ngx.release},
              {"NVSDK_NGX_VULKAN_EvaluateFeature", &g_ngx.evaluate}};
    const wchar_t* path[1] = {folder()};
    Common common = {.path = path, .n = 1};
    Param* p = NULL;
    HMODULE m;
    Result r;
    u64 t0 = plat_ns();
    int i = 0;
    u32 u = 0;
    if (!(m = runtime())) return failed("the display driver has no NGX runtime", 0);
    for (u32 k = 0; k < sizeof fn / sizeof *fn; k++) {
        FARPROC a = GetProcAddress(m, fn[k].name);
        if (!a) return failed("the display driver's NGX runtime is too old", k);
        memcpy(fn[k].at, &a, sizeof a);
    }
    r = init(id, 0, "1.0", folder(), g_vk.instance, g_vk.phys, g_vk.dev, (void*)vkGetInstanceProcAddr,
             (void*)vkGetDeviceProcAddr, 0x15, &common);
    if (r != 1) return failed("it refused", r);
    if ((r = g_ngx.alloc(&p)) != 1 || !p) return failed("it gave no parameters", r);
    set_i(p, "SNX.I", -12345);
    set_u(p, "SNX.U", 4000000000u);
    if (get_i(p, "SNX.I", &i) != 1 || i != -12345 || get_u(p, "SNX.U", &u) != 1 || u != 4000000000u)
        return failed("its parameters are laid out in another way", 0);
    g_ngx.destroy(p);
    LOG("vulkan: NVIDIA NGX started in %.0f ms\n", (double)(plat_ns() - t0) / 1e6);
    return 1;
}
int vk_ngx_start(void) {
    static int ok = -1;
    if (ok < 0) ok = start();
    return ok;
}
#else
typedef int no_ngx_here;
#endif
