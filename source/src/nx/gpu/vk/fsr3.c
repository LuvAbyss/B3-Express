/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* AMD FSR 3.1.4's upscaler: temporal anti-aliasing of the scene's HDR colour, before bloom and tone mapping, with the
   output the window's size: as large as the scene (Native AA) or up to three times that. The game moves its camera by a part of a pixel each frame
   (hle/scene_jitter.c) and draws no motion vectors, so a first pass makes the camera's from the depth and two frames'
   matrices, and the objects that move by themselves are drawn over them (nvn_res.c rp_movers).

   The passes are AMD's (shaders/fsr3, MIT). This host follows AMD's ffx_fsr3upscaler.cpp through Witch Time's port of
   it (github.com/Zexyen/Witch-Time, runtime/nvn_vk_fsr.c, GPL-3.0-or-later): the images, constants, clears and order.
   One difference: the images keep the largest size the scene had and a smaller one uses a part of them, which AMD's
   constants provide for. The game changes its resolution every few seconds, and neither remakes the images nor loses
   the history then. */
#include <math.h>
#include <string.h>
#include "nx/gpu/vk/dlss.h"
#include "nx/gpu/vk/framegen.h"
#include "nx/gpu/vk/fsr3.h"
#include "nx/gpu/vk/fsr3_spv.h"
#include "nx/runtime/options.h"
#include "nx/runtime/platform/log.h"
#include "nx/runtime/platform/plat.h"

/* AMD's Fsr3UpscalerConstants (ffx_fsr3upscaler_callbacks_glsl.h cbFSR3UPSCALER_t), std140 */
typedef struct {
    i32 render[2], prev_render[2], upscale[2], prev_upscale[2], max_render[2], max_upscale[2];
    float device_to_view_depth[4], jitter[2], prev_jitter[2], mv_scale[2], downscale[2], mv_jitter_cancel[2];
    float tan_half_fov, jitter_phases, delta_time, delta_pre_exposure, view_to_meters, frame_index;
    float velocity_factor, reactiveness_scale, shading_change_scale, accumulation_per_frame, min_disocclusion;
} Constants;

/* the images. A pair swaps each run: what one run writes the next one reads */
enum {
    I_ACC, /* and I_ACC + 1 */
    I_LUMA = I_ACC + 2,
    I_UP = I_LUMA + 2,
    I_LUMA_HIST = I_UP + 2,
    I_FARTHEST = I_LUMA_HIST + 2, /* the farthest depth, then the luma instability */
    I_SHADING,
    I_LOCKS,
    I_SPD,
    I_FARTHEST_MIP1,
    I_ATOMIC,
    I_REACTIVE,
    I_LUT,
    I_NO_REACTIVE, /* the reactive masks the game has none of: 0 */
    I_INFO,
    I_DILATED_DEPTH,
    I_DILATED_MV,
    I_PREV_DEPTH,
    I_MV,
    I_OUT,
    I_N
};
enum { S_FULL, S_HALF, S_ONE, S_LUT, S_OUT }; /* the scene's size, its half, .., the output's */
static const struct {
    VkFormat f;
    int size;
} k_img[I_N] = {
    [I_ACC] = {VK_FORMAT_R8_UNORM, S_FULL},
    [I_ACC + 1] = {VK_FORMAT_R8_UNORM, S_FULL},
    [I_LUMA] = {VK_FORMAT_R16_SFLOAT, S_FULL},
    [I_LUMA + 1] = {VK_FORMAT_R16_SFLOAT, S_FULL},
    [I_UP] = {VK_FORMAT_R16G16B16A16_SFLOAT, S_OUT},
    [I_UP + 1] = {VK_FORMAT_R16G16B16A16_SFLOAT, S_OUT},
    [I_LUMA_HIST] = {VK_FORMAT_R16G16B16A16_SFLOAT, S_FULL},
    [I_LUMA_HIST + 1] = {VK_FORMAT_R16G16B16A16_SFLOAT, S_FULL},
    [I_FARTHEST] = {VK_FORMAT_R16_SFLOAT, S_FULL},
    [I_SHADING] = {VK_FORMAT_R8_UNORM, S_HALF},
    [I_LOCKS] = {VK_FORMAT_R8_UNORM, S_OUT},
    [I_SPD] = {VK_FORMAT_R16G16_SFLOAT, S_HALF},
    [I_FARTHEST_MIP1] = {VK_FORMAT_R16_SFLOAT, S_HALF},
    [I_ATOMIC] = {VK_FORMAT_R32_UINT, S_ONE},
    [I_REACTIVE] = {VK_FORMAT_R8G8B8A8_UNORM, S_FULL},
    [I_LUT] = {VK_FORMAT_R16_SNORM, S_LUT},
    [I_NO_REACTIVE] = {VK_FORMAT_R8_UNORM, S_ONE},
    [I_INFO] = {VK_FORMAT_R32G32B32A32_SFLOAT, S_ONE},
    [I_DILATED_DEPTH] = {VK_FORMAT_R32_SFLOAT, S_FULL},
    [I_DILATED_MV] = {VK_FORMAT_R16G16_SFLOAT, S_FULL},
    [I_PREV_DEPTH] = {VK_FORMAT_R32_UINT, S_FULL},
    [I_MV] = {VK_FORMAT_R16G16_SFLOAT, S_FULL},
    [I_OUT] = {VK_FORMAT_R16G16B16A16_SFLOAT, S_OUT},
};

/* what else a binding can name: the scene's images, the pairs by their turn, the pyramid's levels, the constants */
enum {
    R_COLOR = I_N,
    R_DEPTH,
    R_ACC_WAS,
    R_ACC_NEW,
    R_UP_WAS,
    R_UP_NEW,
    R_HIST_WAS,
    R_HIST_NEW,
    R_LUMA_NEW,
    R_LUMA_WAS,
    R_SPD0,
    R_CB = R_SPD0 + 6, /* AMD's constants, the pyramid's, the motion vectors' */
    R_CB_SPD,
    R_CB_MV,
    R_CB_SHARPEN
};
enum { P_MV, P_INPUTS, P_LUMA, P_SHADING_PYR, P_SHADING, P_REACTIVITY, P_INSTABILITY, P_ACCUMULATE, P_SHARPEN, P_N };
/* a pass's bindings are 0, 1, 2 .. in the order of its file: nsrv textures, then storage images, its constants last */
#define BINDS 13
static const struct {
    const u32* code;
    size_t size;
    u8 n, nsrv, ncb, r[BINDS];
} k_pass[P_N] = {
    {fsr3_mv_spv, sizeof fsr3_mv_spv, 3, 1, 1, {R_DEPTH, I_MV, R_CB_MV}},
    {fsr3_prepare_inputs_spv,
     sizeof fsr3_prepare_inputs_spv,
     9,
     3,
     1,
     {I_MV, R_DEPTH, R_COLOR, I_DILATED_MV, I_DILATED_DEPTH, I_PREV_DEPTH, I_FARTHEST, R_LUMA_NEW, R_CB}},
    {fsr3_luma_pyramid_spv,
     sizeof fsr3_luma_pyramid_spv,
     13,
     2,
     2,
     {R_LUMA_NEW, I_FARTHEST, I_ATOMIC, I_INFO, R_SPD0, R_SPD0 + 1, R_SPD0 + 2, R_SPD0 + 3, R_SPD0 + 4, R_SPD0 + 5,
      I_FARTHEST_MIP1, R_CB, R_CB_SPD}},
    {fsr3_shading_change_pyramid_spv,
     sizeof fsr3_shading_change_pyramid_spv,
     13,
     4,
     2,
     {R_LUMA_NEW, R_LUMA_WAS, I_DILATED_MV, I_INFO, I_ATOMIC, R_SPD0, R_SPD0 + 1, R_SPD0 + 2, R_SPD0 + 3, R_SPD0 + 4,
      R_SPD0 + 5, R_CB, R_CB_SPD}},
    {fsr3_shading_change_spv, sizeof fsr3_shading_change_spv, 3, 1, 1, {I_SPD, I_SHADING, R_CB}},
    {fsr3_prepare_reactivity_spv,
     sizeof fsr3_prepare_reactivity_spv,
     13,
     9,
     1,
     {I_PREV_DEPTH, I_DILATED_MV, I_DILATED_DEPTH, I_NO_REACTIVE, I_NO_REACTIVE, R_ACC_WAS, I_SHADING, R_LUMA_NEW,
      I_INFO, I_REACTIVE, I_LOCKS, R_ACC_NEW, R_CB}},
    {fsr3_luma_instability_spv,
     sizeof fsr3_luma_instability_spv,
     10,
     7,
     1,
     {I_INFO, I_REACTIVE, I_DILATED_MV, I_INFO, R_HIST_WAS, I_FARTHEST_MIP1, R_LUMA_NEW, R_HIST_NEW, I_FARTHEST, R_CB}},
    {fsr3_accumulate_spv,
     sizeof fsr3_accumulate_spv,
     13,
     9,
     1,
     {I_INFO, I_REACTIVE, I_DILATED_MV, R_UP_WAS, I_LUT, I_FARTHEST_MIP1, R_LUMA_NEW, I_FARTHEST, R_COLOR, R_UP_NEW,
      I_OUT, I_LOCKS, R_CB}},
    /* into the older history, which nothing reads any more and the next run writes whole */
    {fsr3_sharpen_spv, sizeof fsr3_sharpen_spv, 3, 1, 1, {I_OUT, R_UP_WAS, R_CB_SHARPEN}},
};

#define SLOTS                                                                                                          \
    (2 * (VK_FRAMES + 1)) /* a run's sets are free once VK_FRAMES more frames have started. Two of the game's
                                       frames can fall in one of the renderer's */
#define LEVELS 13
static struct {
    int tried, ok;
    VkSampler sampler[2];
    VkDescriptorSetLayout ds[P_N];
    VkPipelineLayout layout[P_N];
    VkPipeline pipe[P_N];
    VkDescriptorSet set[SLOTS][P_N];
    u64 slot_frame[SLOTS]; /* vk_frame_id of the run that wrote each slot's sets */
    u32 slot;              /* of the run being recorded */
    struct {
        VkImage img;
        VmaAllocation mem;
        VkImageView all, level[6]; /* level 0 and, for the pyramid, the five after it */
    } img[I_N];
    u32 w, h, uw, uh; /* the images', for the scene and for the output */
    int fresh;        /* just made: to be cleared */
    u32 turn;
    Constants k;
    int have_prev;
    double prev_vp[16];
    float prev_forward[3], prev_pos[3];
    double prev_jitter[2]; /* NDC */
    u64 frame, t_last, runs, resets;
} g;

static int usable(void) {
    VkPhysicalDeviceFeatures* f = &g_vk.feat;
    if (!f->shaderStorageImageExtendedFormats || !f->shaderStorageImageWriteWithoutFormat) return 0;
    for (int i = 0; i < I_N; i++) {
        VkFormatProperties p;
        VkFormatFeatureFlags need = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
        if (i != I_LUT) need |= VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT;
        if (k_img[i].f == VK_FORMAT_R32_UINT) need |= VK_FORMAT_FEATURE_STORAGE_IMAGE_ATOMIC_BIT;
        vkGetPhysicalDeviceFormatProperties(g_vk.phys, k_img[i].f, &p);
        if ((p.optimalTilingFeatures & need) != need) return 0;
    }
    return 1;
}

int vk_fsr3_on(void) {
    static int can = -1;
    if (!g_opt_upscaler) return 0;
    if (can < 0 && !(can = usable())) WARN("vulkan: FSR 3.1 is off, the device lacks storage images it needs\n");
    return can;
}
float vk_fsr3_ratio(void) { /* AMD's and NVIDIA's */
    static const float k[5] = {1.0f, 1.5f, 1.7f, 2.0f, 3.0f};
    return vk_fsr3_on() ? k[g_opt_upscaler_mode] : 1.0f;
}
u32 vk_fsr3_phases(u32 w, u32 uw) { return (u32)(8.0 * uw / w * uw / w + 0.5); }

static int init(void) {
    VkDescriptorPoolSize sz[4] = {{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, SLOTS * P_N * BINDS},
                                  {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, SLOTS * P_N * BINDS},
                                  {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, SLOTS * P_N * 2},
                                  {VK_DESCRIPTOR_TYPE_SAMPLER, SLOTS * P_N * 2}};
    VkDescriptorPoolCreateInfo pi = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                                     .maxSets = SLOTS * P_N,
                                     .poolSizeCount = 4,
                                     .pPoolSizes = sz};
    VkDescriptorPool pool;
    u64 t0 = plat_ns();
    if (g.tried) return g.ok;
    g.tried = 1;
    for (int i = 0; i < 2; i++) {
        VkSamplerCreateInfo si = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                                  .magFilter = i ? VK_FILTER_LINEAR : VK_FILTER_NEAREST,
                                  .minFilter = i ? VK_FILTER_LINEAR : VK_FILTER_NEAREST,
                                  .mipmapMode = i ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST,
                                  .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                  .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                  .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                  .maxLod = VK_LOD_CLAMP_NONE};
        if (!VK_OK(vkCreateSampler(g_vk.dev, &si, NULL, &g.sampler[i]))) return 0;
    }
    if (!VK_OK(vkCreateDescriptorPool(g_vk.dev, &pi, NULL, &pool))) return 0;
    for (int p = 0; p < P_N; p++) {
        VkDescriptorSetLayoutBinding b[BINDS + 2];
        u32 n = k_pass[p].n;
        for (u32 i = 0; i < n; i++)
            b[i] = (VkDescriptorSetLayoutBinding){i,
                                                  i < k_pass[p].nsrv      ? VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE
                                                  : i < n - k_pass[p].ncb ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE
                                                                          : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
                                                  1, VK_SHADER_STAGE_COMPUTE_BIT, NULL};
        for (u32 i = 0; i < 2; i++) /* AMD's s_PointClamp and s_LinearClamp */
            b[n + i] = (VkDescriptorSetLayoutBinding){1000 + i, VK_DESCRIPTOR_TYPE_SAMPLER, 1,
                                                      VK_SHADER_STAGE_COMPUTE_BIT, NULL};
        VkDescriptorSetLayoutCreateInfo di = {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = n + 2, .pBindings = b};
        VkPipelineLayoutCreateInfo li = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &g.ds[p]};
        VkShaderModuleCreateInfo mi = {
            .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = k_pass[p].size, .pCode = k_pass[p].code};
        VkShaderModule module;
        if (!VK_OK(vkCreateDescriptorSetLayout(g_vk.dev, &di, NULL, &g.ds[p])) ||
            !VK_OK(vkCreatePipelineLayout(g_vk.dev, &li, NULL, &g.layout[p])) ||
            !VK_OK(vkCreateShaderModule(g_vk.dev, &mi, NULL, &module)))
            return 0;
        VkComputePipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
                                          .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                                    .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                                                    .module = module,
                                                    .pName = "main"},
                                          .layout = g.layout[p]};
        int made = VK_OK(vkCreateComputePipelines(g_vk.dev, vk_pipeline_cache(), 1, &ci, NULL, &g.pipe[p]));
        vkDestroyShaderModule(g_vk.dev, module, NULL);
        if (!made) return 0;
    }
    for (int s = 0; s < SLOTS; s++) {
        VkDescriptorSetAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                                          .descriptorPool = pool,
                                          .descriptorSetCount = P_N,
                                          .pSetLayouts = g.ds};
        if (!VK_OK(vkAllocateDescriptorSets(g_vk.dev, &ai, g.set[s]))) return 0;
    }
    g.ok = 1;
    LOG("vulkan: FSR 3.1.4 ready, %d pipelines in %.0f ms\n", P_N, (double)(plat_ns() - t0) / 1e6);
    return 1;
}

static VkImageView view(int i, u32 level, u32 levels) {
    VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                                .image = g.img[i].img,
                                .viewType = VK_IMAGE_VIEW_TYPE_2D,
                                .format = k_img[i].f,
                                .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, level, levels, 0, 1}};
    VkImageView v = VK_NULL_HANDLE;
    VK_OK(vkCreateImageView(g_vk.dev, &vi, NULL, &v));
    return v;
}

static void drop(void) {
    for (int i = 0; i < I_N; i++) {
        if (!g.img[i].img) continue;
        for (int l = 1; l < 6; l++)
            if (g.img[i].level[l]) vk_defer_image(VK_NULL_HANDLE, NULL, g.img[i].level[l], VK_NULL_HANDLE);
        vk_defer_image(g.img[i].img, g.img[i].mem, g.img[i].all, g.img[i].level[0]);
    }
    memset(g.img, 0, sizeof g.img);
    g.w = g.h = g.uw = g.uh = 0;
}

/* the images for a scene of w x h and an output of uw x uh, history and all from the start */
static int make(VkCommandBuffer cb, u32 w, u32 h, u32 uw, u32 uh) {
    u64 t0 = plat_ns(), bytes = 0;
    drop();
    for (int i = 0; i < I_N; i++) {
        int s = k_img[i].size;
        u32 iw = s == S_FULL ? w : s == S_OUT ? uw : s == S_HALF ? w / 2 : s == S_LUT ? 128 : 1;
        u32 ih = s == S_FULL ? h : s == S_OUT ? uh : s == S_HALF ? h / 2 : 1, levels = 1;
        if (i == I_SPD)
            for (u32 m = iw > ih ? iw : ih; m > 1 && levels < LEVELS; m >>= 1) levels++;
        VkImageCreateInfo ii = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                                .imageType = VK_IMAGE_TYPE_2D,
                                .format = k_img[i].f,
                                .extent = {iw, ih, 1},
                                .mipLevels = levels,
                                .arrayLayers = 1,
                                .samples = VK_SAMPLE_COUNT_1_BIT,
                                .tiling = VK_IMAGE_TILING_OPTIMAL,
                                .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                                         VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                                         (i == I_LUT ? 0 : VK_IMAGE_USAGE_STORAGE_BIT) |
                                         (i == I_MV ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : 0)};
        VmaAllocationCreateInfo ai = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE};
        VmaAllocationInfo info;
        if (!VK_OK(vmaCreateImage(g_vk.vma, &ii, &ai, &g.img[i].img, &g.img[i].mem, &info))) {
            g.img[i].img = VK_NULL_HANDLE;
            drop();
            return 0;
        }
        bytes += info.size;
        vk_mem_tag(g.img[i].mem, VKM_TARGET);
        vk_barrier(cb, g.img[i].img, VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_NONE, 0, VK_IMAGE_LAYOUT_UNDEFINED,
                   VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_GENERAL);
        g.img[i].all = view(i, 0, levels);
        for (u32 l = 0; l < 6 && l < levels; l++) g.img[i].level[l] = view(i, l, 1);
        if (!g.img[i].all || !g.img[i].level[0]) {
            drop();
            return 0;
        }
    }
    g.w = w;
    g.h = h;
    g.uw = uw;
    g.uh = uh;
    g.fresh = 1;
    LOG("vulkan: FSR 3.1 images for %ux%u to %ux%u, %.0f MB, in %.1f ms\n", w, h, uw, uh, (double)bytes / 1048576.0,
        (double)(plat_ns() - t0) / 1e6);
    return 1;
}

/* AMD's table of Lanczos 2, which the accumulate pass binds */
static int lut_upload(VkCommandBuffer cb) {
    VkBufferImageCopy c = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {128, 1, 1}};
    VkBuffer buf;
    u64 off;
    i16* t = (i16*)vk_stage(128 * sizeof *t, 16, &buf, &off);
    if (!t) return 0;
    for (int i = 0; i < 128; i++) {
        double x = 3.14159265358979 * 2.0 * i / 127.0;
        t[i] = (i16)lround(32767.0 * (i ? sin(x) / x * sin(0.5 * x) / (0.5 * x) : 1.0));
    }
    c.bufferOffset = off;
    vkCmdCopyBufferToImage(cb, buf, g.img[I_LUT].img, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
    return 1;
}

static void clear(VkCommandBuffer cb, int i, VkClearColorValue c) {
    VkImageSubresourceRange r = {VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0, 1};
    vkCmdClearColorImage(cb, g.img[i].img, VK_IMAGE_LAYOUT_GENERAL, &c, 1, &r);
}

#define COMPUTE_TRANSFER (VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_TRANSFER_BIT)
static void barrier(VkCommandBuffer cb) {
    VkMemoryBarrier2 mb = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
                           .srcStageMask = COMPUTE_TRANSFER,
                           .srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT,
                           .dstStageMask = COMPUTE_TRANSFER,
                           .dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT};
    VkDependencyInfo d = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &mb};
    vkCmdPipelineBarrier2(cb, &d);
}

static int pair(int r) { /* the image a name stands for this run */
    u32 odd = g.turn & 1;
    switch (r) {
        case R_ACC_WAS: return I_ACC + (int)odd;
        case R_ACC_NEW: return I_ACC + (int)!odd;
        case R_UP_WAS: return I_UP + (int)odd;
        case R_UP_NEW: return I_UP + (int)!odd;
        case R_HIST_WAS: return I_LUMA_HIST + (int)odd;
        case R_HIST_NEW: return I_LUMA_HIST + (int)!odd;
        case R_LUMA_NEW: return I_LUMA + (int)odd;
        case R_LUMA_WAS: return I_LUMA + (int)!odd;
        default: return r;
    }
}

static void pass(VkCommandBuffer cb, int p, const VkDescriptorBufferInfo* cbs, const VkFsr3Scene* s, u32 gx, u32 gy) {
    VkWriteDescriptorSet w[BINDS + 2];
    VkDescriptorImageInfo ii[BINDS + 2];
    VkDescriptorSet set = g.set[g.slot][p];
    u32 n = k_pass[p].n;
    for (u32 i = 0; i < n + 2; i++) {
        int r = i < n ? k_pass[p].r[i] : 0;
        w[i] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                                      .dstSet = set,
                                      .dstBinding = i < n ? i : 1000 + i - n,
                                      .descriptorCount = 1,
                                      .pImageInfo = &ii[i]};
        ii[i] = (VkDescriptorImageInfo){.imageLayout = VK_IMAGE_LAYOUT_GENERAL};
        if (i >= n) {
            w[i].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
            ii[i].sampler = g.sampler[i - n];
        } else if (i >= n - k_pass[p].ncb) {
            w[i].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            w[i].pImageInfo = NULL;
            w[i].pBufferInfo = &cbs[r - R_CB];
        } else {
            int srv = i < k_pass[p].nsrv;
            w[i].descriptorType = srv ? VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
            ii[i].imageView = r == R_COLOR   ? s->color_view
                              : r == R_DEPTH ? s->depth_view
                              : r >= R_SPD0  ? g.img[I_SPD].level[r - R_SPD0]
                              : srv          ? g.img[pair(r)].all
                                             : g.img[pair(r)].level[0];
        }
    }
    vkUpdateDescriptorSets(g_vk.dev, n + 2, w, 0, NULL);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, g.pipe[p]);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, g.layout[p], 0, 1, &set, 0, NULL);
    vkCmdDispatch(cb, gx, gy, 1);
    barrier(cb);
}

/* 4x4 inverse, row major, by Gauss-Jordan with pivots. 0: singular */
static int invert(const double* m, double* o) {
    double a[4][8];
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 8; c++) a[r][c] = c < 4 ? m[r * 4 + c] : c - 4 == r;
    for (int c = 0; c < 4; c++) {
        int best = c;
        for (int r = c + 1; r < 4; r++)
            if (fabs(a[r][c]) > fabs(a[best][c])) best = r;
        if (a[best][c] == 0.0) return 0;
        for (int k = 0; k < 8; k++) {
            double t = a[c][k];
            a[c][k] = a[best][k];
            a[best][k] = t;
        }
        for (int r = 0; r < 4; r++) {
            double f = a[r][c] / a[c][c];
            if (r == c) continue;
            for (int k = c; k < 8; k++) a[r][k] -= f * a[c][k];
        }
    }
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++) o[r * 4 + c] = a[r][c + 4] / a[r][r];
    return 1;
}

static int stage_const(const void* data, u64 size, VkDescriptorBufferInfo* bi) {
    u64 off;
    u8* p = vk_stage(size, vk_stage_align(), &bi->buffer, &off);
    if (!p) return 0;
    memcpy(p, data, size);
    bi->offset = off;
    bi->range = size;
    return 1;
}

static float dot3(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

VkShaderModule vk_fsr3_object_fs(void) { return vk_module_spv(fsr3_object_spv, sizeof fsr3_object_spv / 4); }

int vk_fsr3_run(VkCommandBuffer cb, const VkFsr3Scene* s) {
    const float* m = s->camera;
    u32 w = s->w, h = s->h, uw = s->uw, uh = s->uh;
    VkDescriptorBufferInfo cbs[4];
    float sharpen[4] = {exp2f(-s->sharpness), (float)uw, (float)uh};
    int out;
    u64 now = plat_ns();
    u32 slot = (u32)(g.runs % SLOTS);
    if (!init() || w < 64 || h < 64 || uw < w || uh < h) return 0;
    if (g.runs >= SLOTS && g.slot_frame[slot] + VK_FRAMES > vk_frame_id()) return 0;
    if ((w > g.w || h > g.h || uw != g.uw || uh != g.uh) && !make(cb, w > g.w ? w : g.w, h > g.h ? h : g.h, uw, uh))
        return 0;
    if (g.fresh && !lut_upload(cb)) return 0;

    /* the jitter, read back from the projection's third column, 0 without it. More than a pixel is no jitter of ours
       but an off-centre projection (1.15: a camera jittered for the last, smaller resolution step reaches 1.09) */
    double jx = m[30] != 0.0f ? (double)m[18] / m[30] : 0.0, jy = m[30] != 0.0f ? (double)m[22] / m[30] : 0.0;
    if (fabs(jx) * w > 1.15 || fabs(jy) * h > 1.15) jx = jy = 0.0;
    double vp[16], inv[16];
    for (int i = 0; i < 16; i++) vp[i] = m[32 + i];
    for (int c = 0; c < 4; c++) {
        vp[c] -= jx * vp[12 + c];
        vp[4 + c] -= jy * vp[12 + c];
    }
    float fwd[3] = {-m[8], -m[9], -m[10]}, pos[3] = {m[51], m[55], m[59]}, moved[3];
    for (int i = 0; i < 3; i++) moved[i] = pos[i] - g.prev_pos[i];
    /* shortcut: a cut is a camera that turned 25 degrees or went 5 units in a frame; a game signal would be exact */
    int cut = g.have_prev &&
              (dot3(fwd, g.prev_forward) < 0.9f * sqrtf(dot3(fwd, fwd) * dot3(g.prev_forward, g.prev_forward)) ||
               dot3(moved, moved) > 25.0f);
    int reset = g.fresh || !g.have_prev || cut || s->frame != g.frame + 1 || !invert(vp, inv);

    double to_prev[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}, back[16]; /* row vectors, clip space */
    float mv[20] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, (float)w, (float)h, (float)jx, (float)jy};
    if (!reset)
        for (int r = 0; r < 4; r++)
            for (int c = 0; c < 4; c++) {
                double sum = 0;
                for (int k = 0; k < 4; k++) sum += g.prev_vp[r * 4 + k] * inv[k * 4 + c];
                to_prev[c * 4 + r] = sum;
                mv[c * 4 + r] = (float)sum;
            }

    /* AMD's constants (fsr3upscalerDispatch, setupDeviceDepthToViewSpaceDepthParams) */
    Constants k = g.k;
    double a = m[26], b = m[27]; /* -F / (F - N) and -N F / (F - N) */
    double zn = a != 0 ? b / a : 0.1, zf = a + 1.0 != 0 ? b / (a + 1.0) : 5000.0;
    if (!(zn > 0) || !(zf > zn)) zn = 0.1, zf = 5000.0;
    double q = zf / (zn - zf), ty = m[21] > 0 ? 1.0 / m[21] : 0.5, tx = m[16] > 0 ? 1.0 / m[16] : ty * w / h;
    double dt = g.t_last ? (double)(now - g.t_last) / 1e9 : 1.0 / 60.0;
    memcpy(k.prev_render, g.k.render, sizeof k.prev_render);
    memcpy(k.prev_upscale, g.k.upscale, sizeof k.prev_upscale);
    memcpy(k.prev_jitter, g.k.jitter, sizeof k.prev_jitter);
    k.render[0] = (i32)w;
    k.render[1] = (i32)h;
    k.upscale[0] = k.max_upscale[0] = (i32)uw;
    k.upscale[1] = k.max_upscale[1] = (i32)uh;
    k.max_render[0] = (i32)g.w;
    k.max_render[1] = (i32)g.h;
    k.device_to_view_depth[0] = (float)-q;
    k.device_to_view_depth[1] = (float)(q * zn);
    k.device_to_view_depth[2] = (float)tx;
    k.device_to_view_depth[3] = (float)ty;
    k.jitter[0] = (float)(jx * w * 0.5); /* pixels, y down */
    k.jitter[1] = (float)(-jy * h * 0.5);
    k.mv_scale[0] = k.mv_scale[1] = 1.0f;
    k.downscale[0] = (float)w / (float)uw;
    k.downscale[1] = (float)h / (float)uh;
    k.tan_half_fov = (float)tx;
    k.jitter_phases = (float)vk_fsr3_phases(w, uw); /* hle/scene_jitter.c */
    k.delta_time = (float)(dt > 1.0 ? 1.0 : dt);
    k.delta_pre_exposure = k.view_to_meters = 1.0f;
    k.frame_index = reset ? 0.0f : k.frame_index + 1.0f;
    k.velocity_factor = k.reactiveness_scale = k.shading_change_scale = 1.0f;
    k.accumulation_per_frame = 1.0f / 3.0f;
    k.min_disocclusion = -1.0f / 3.0f;

    u32 px = (w + 7) / 8, py = (h + 7) / 8, ox = (uw + 7) / 8, oy = (uh + 7) / 8, sx = (w - 1) / 64 + 1,
        sy = (h - 1) / 64 + 1, mips = 0;
    for (u32 n = w > h ? w : h; n > 1; n >>= 1) mips++;
    u32 spd[6] = {mips > 12 ? 12 : mips, sx * sy, 0, 0, w, h}; /* ffxSpdSetup */
    if (!stage_const(&k, sizeof k, &cbs[0]) || !stage_const(spd, sizeof spd, &cbs[1]) ||
        !stage_const(mv, sizeof mv, &cbs[2]) || !stage_const(sharpen, sizeof sharpen, &cbs[3]))
        return 0;

    g.slot = slot;
    g.slot_frame[slot] = vk_frame_id();
    g.k = k;
    g.t_last = now;
    g.frame = s->frame;
    g.have_prev = 1;
    memcpy(g.prev_vp, vp, sizeof vp);
    memcpy(g.prev_forward, fwd, sizeof fwd);
    memcpy(g.prev_pos, pos, sizeof pos);
    float object[4] = {2.0f / (float)w, 2.0f / (float)h, (float)(jx - g.prev_jitter[0]),
                       (float)(jy - g.prev_jitter[1])};
    g.prev_jitter[0] = jx;
    g.prev_jitter[1] = jy;

    VkClearColorValue zero = {{0}}, info = {{-1.0f, 1.0f, 0, 0}}, farthest = {.uint32 = {0x3f800000u}}; /* 1.0f */
    if (g.fresh) {
        for (int i = 0; i < I_N; i++)
            if (i != I_LUT) clear(cb, i, zero);
        barrier(cb);
        g.fresh = 0;
    }
    if (reset) {
        clear(cb, pair(R_ACC_WAS), zero);
        clear(cb, I_INFO, info);
        g.resets++;
    }
    clear(cb, I_PREV_DEPTH, farthest);
    clear(cb, I_ATOMIC, zero);
    clear(cb, I_SPD, zero);
    barrier(cb);
    pass(cb, P_MV, cbs, s, px, py);
    if (!reset) s->movers(g.img[I_MV].level[0], object);
    VkDlssFrame dlss = {.color = {s->color, s->color_view, s->color_f, w, h},
                        .depth = {s->depth, s->depth_view, s->depth_f, w, h},
                        .mv = {g.img[I_MV].img, g.img[I_MV].level[0], k_img[I_MV].f, w, h},
                        .out = {g.img[I_OUT].img, g.img[I_OUT].level[0], k_img[I_OUT].f, uw, uh},
                        .jitter = {k.jitter[0], k.jitter[1]},
                        .reset = reset};
    if (vk_framegen_on()) {
        float clip[2][16];
        int known = invert(to_prev, back);
        for (int i = 0; i < 16; i++) {
            clip[0][i] = known ? (float)to_prev[i] : (float)(i % 5 == 0);
            clip[1][i] = known ? (float)back[i] : (float)(i % 5 == 0);
        }
        vk_framegen_scene(cb, &(VkFramegenScene){.depth = s->depth,
                                                 .mv = g.img[I_MV].img,
                                                 .depth_view = s->depth_view,
                                                 .mv_view = g.img[I_MV].level[0],
                                                 .depth_f = s->depth_f,
                                                 .mv_f = k_img[I_MV].f,
                                                 .w = w,
                                                 .h = h,
                                                 .camera = m,
                                                 .clip_to_prev = clip[0],
                                                 .prev_to_clip = clip[1],
                                                 .jitter = {k.jitter[0], k.jitter[1]},
                                                 .zn = (float)zn,
                                                 .zf = (float)zf,
                                                 .reset = reset || !known});
        barrier(cb);
    }
    /* shortcut: with DLSS most of make's images go unused, up to 170 MB at 1440p; make fewer if memory runs short */
    if (vk_dlss_on() && vk_dlss_run(cb, &dlss)) {
        barrier(cb);
    } else {
        pass(cb, P_INPUTS, cbs, s, px, py);
        pass(cb, P_LUMA, cbs, s, sx, sy);
        pass(cb, P_SHADING_PYR, cbs, s, sx, sy);
        pass(cb, P_SHADING, cbs, s, (w / 2 + 7) / 8, (h / 2 + 7) / 8);
        pass(cb, P_REACTIVITY, cbs, s, px, py);
        pass(cb, P_INSTABILITY, cbs, s, px, py);
        pass(cb, P_ACCUMULATE, cbs, s, ox, oy);
    }
    pass(cb, P_SHARPEN, cbs, s, ox, oy);
    out = pair(R_UP_WAS);
    g.turn ^= 1;

    /* blits, for the scene's R11G11B10F. The bloom reads the small one */
    VkImageBlit bl = {.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                      .srcOffsets = {{0, 0, 0}, {(i32)uw, (i32)uh, 1}},
                      .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                      .dstOffsets = {{0, 0, 0}, {(i32)uw, (i32)uh, 1}}};
    vkCmdBlitImage(cb, g.img[out].img, VK_IMAGE_LAYOUT_GENERAL, s->out, VK_IMAGE_LAYOUT_GENERAL, 1, &bl,
                   VK_FILTER_NEAREST);
    bl.dstOffsets[1] = (VkOffset3D){(i32)w, (i32)h, 1};
    vkCmdBlitImage(
        cb, g.img[out].img, VK_IMAGE_LAYOUT_GENERAL, s->color, VK_IMAGE_LAYOUT_GENERAL, 1, &bl,
        VK_FILTER_LINEAR); /* shortcut: one linear step, so the bloom may shimmer above 2:1; reduce in steps then */
    if (g.runs++ == 0 || g.runs % 3600 == 0)
        LOG("vulkan: the upscaler ran %llu times, %llu new histories, %ux%u to %ux%u, jitter %.3f %.3f px\n",
            (unsigned long long)g.runs, (unsigned long long)g.resets, w, h, uw, uh, (double)k.jitter[0],
            (double)k.jitter[1]);
    return 1;
}
