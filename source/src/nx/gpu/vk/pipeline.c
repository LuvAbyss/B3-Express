/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* Shaders and pipelines. A guest shader is translated directly to SPIR-V and kept as a module.
   Every stage has a descriptor set of the same bindings, one set per stage
   (shader_vk_set). Pipelines are made per PipeKey: the shaders, vertex layout, attachment formats and blend state;
   everything else is dynamic state. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nx/runtime/main.h"
#include "nx/runtime/options.h"
#include "nx/gpu/gpu.h"
#include "nx/gpu/shader/shader.h"
#include "nx/runtime/platform/log.h"
#include "nx/runtime/platform/plat.h"
#include "nx/gpu/vk/vk.h"
#include "nx/gpu/vk/internal_spv.h"
#if !defined(_WIN32)
#include <unistd.h>
#endif

/* The caches live in shader_cache/ next to the games, shared by all of them, wherever the runtime was started from */
static char g_cache_dir[1100], g_pcache_path[1200], g_pcache_tmp[1230];
static int g_pcache_dirty; /* pipelines made since the cache was last written (atomic: it is saved outside vk_lock) */
static u64 g_pcache_used;  /* when the newest of them was made (atomic) */
static void pcache_note(void) {
    __atomic_store_n(&g_pcache_used, plat_ns(), __ATOMIC_RELAXED);
    __atomic_store_n(&g_pcache_dirty, 1, __ATOMIC_RELAXED);
}

VkPipelineLayout g_vk_playout;
VkDescriptorSetLayout g_vk_dslayout[5];
u32 g_vk_stage_sets;
static VkPipelineCache g_pcache;
static size_t g_pcache_saved; /* its size as loaded or last written (vk_pipeline_save) */
/* Whether size bytes at data, the pipeline cache's file, may go to the driver: they start with the header Vulkan puts
   first in a pipeline cache's data (VkPipelineCacheHeaderVersionOne, least significant byte first), and it names this
   device: its vendor, device and pipelineCacheUUID, which changes with the driver's build. Vulkan lets a driver be
   given only data it gave out, whole, and some drivers do not check what they are given: a file cut short by a run
   that stopped while writing, or one from another GPU or driver. 0, or -1 with what was found in why. From upstream
   ScarletNX's snx_vk_pipeline_cache_check (911fd5e9) */
static u32 pcache_le32(const u8* p) { return p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static int pcache_check(const void* data, size_t size, char* why, size_t n) {
    const u8* p = (const u8*)data;
    const VkPhysicalDeviceProperties* props = &g_vk.props;
    u32 header, version, vendor, device;
    *why = 0;
    if (size < 16 + VK_UUID_SIZE) {
        snprintf(why, n, "holds %zu bytes, fewer than the %u of a pipeline cache's header", size,
                 (unsigned)(16 + VK_UUID_SIZE));
        return -1;
    }
    header = pcache_le32(p), version = pcache_le32(p + 4), vendor = pcache_le32(p + 8), device = pcache_le32(p + 12);
    if (header < 16 + VK_UUID_SIZE || header > size) {
        snprintf(why, n, "has a header of %u bytes, where a pipeline cache's is %u or more and within the file's %zu",
                 header, (unsigned)(16 + VK_UUID_SIZE), size);
        return -1;
    }
    if (version != VK_PIPELINE_CACHE_HEADER_VERSION_ONE) {
        snprintf(why, n, "has a header of version %u, where Vulkan's is %u", version,
                 (unsigned)VK_PIPELINE_CACHE_HEADER_VERSION_ONE);
        return -1;
    }
    if (vendor != props->vendorID || device != props->deviceID) {
        snprintf(why, n, "was written for the GPU %04x:%08x, and this one is %04x:%08x", vendor, device,
                 (unsigned)props->vendorID, (unsigned)props->deviceID);
        return -1;
    }
    if (memcmp(p + 16, props->pipelineCacheUUID, VK_UUID_SIZE)) {
        snprintf(why, n, "was written by another build of the driver (its pipeline cache UUID is not this one's)");
        return -1;
    }
    return 0;
}
/* the channel and stage whose bound constant buffers the translator reads, for the vk_shader_get call running */
static const GpuChannel* g_sh_ch;
static int g_sh_bind;

static int sh_cb_read(u32 idx, u32 off, u32* out) {
    if (idx >= 18) return 0;
    u64 a = g_sh_ch->cbind[g_sh_bind][idx];
    u32 sz = g_sh_ch->cbind_size[g_sh_bind][idx];
    u32 limit = sz ? sz : 65536;
    if (!a || limit < 4 || off > limit - 4) return 0;
    gmem_read(a + off, out, 4);
    return 1;
}
static VkCbReader g_rec_read;
static VkCbReads* g_rec;
static int g_rec_failed;
static int rec_read(u32 idx, u32 off, u32* out) {
    int ok = g_rec_read(idx, off, out);
    VkCbReads* reads = g_rec;
    if (reads->n % 16 == 0) {
        VkCbRead* grown = realloc(reads->r, sizeof *grown * (reads->n + 16));
        if (!grown) {
            g_rec_failed = 1;
            return ok;
        }
        reads->r = grown;
    }
    reads->r[reads->n++] = (VkCbRead){idx, off, (u32)ok, ok ? *out : 0};
    return ok;
}
const char* vk_corpus_dir(void) {
    static char dir[sizeof g_exedir + sizeof "captures/shaders"];
    static const char* at = (const char*)-1;
    if (at != (const char*)-1) return at;
    at = getenv("SNX_SHADER_CORPUS");
    if (!at && g_opt_diag) { /* a phone's game has no environment to set */
        snprintf(dir, sizeof dir, "%scaptures", g_exedir);
        plat_mkdir(dir);
        snprintf(dir, sizeof dir, "%scaptures/shaders", g_exedir);
        plat_mkdir(dir);
        at = dir;
    }
    return at;
}

const char* vk_spirv_unavailable(const u32* spv, size_t words) {
    for (size_t at = 5; at < words;) { /* the capabilities come first */
        u32 width = spv[at] >> 16;
        if (!width || at + width > words || (spv[at] & 0xffffu) != 17) break;
        if (width == 2 && spv[at + 1] == 10 && !g_vk.feat.shaderFloat64) return "shaderFloat64 is unavailable";
        if (width == 2 && spv[at + 1] == 11 && !g_vk.feat.shaderInt64) return "shaderInt64 is unavailable";
        if (width == 2 && spv[at + 1] == 9 && !g_shader_float16) return "shaderFloat16 is unavailable";
        if (width == 2 && spv[at + 1] == 2 && !g_vk.feat.geometryShader) return "geometryShader is unavailable";
        if (width == 2 && spv[at + 1] == 3 && !g_vk.feat.tessellationShader) return "tessellationShader is unavailable";
        if (width == 2 && spv[at + 1] == 25 && !g_vk.feat.shaderImageGatherExtended)
            return "shaderImageGatherExtended is unavailable";
        if (width == 2 && spv[at + 1] == 32 && !g_vk.feat.shaderClipDistance)
            return "shaderClipDistance is unavailable";
        if (width == 2 && spv[at + 1] == 35 && !g_vk.feat.sampleRateShading) return "sampleRateShading is unavailable";
        if (width == 2 && spv[at + 1] == 4427 && !g_vk.has_shader_draw_parameters)
            return "shaderDrawParameters is unavailable";
        if (width == 2 && spv[at + 1] == 5055 && !g_shader_clock_scopes) return "shaderClock is unavailable";
        at += width;
    }
    return NULL;
}

u32* vk_translate_spirv(const u8* code, u32 max_bytes, int stage, ShaderInfo* si, size_t* words, VkCbReader read,
                        VkCbReads* reads) {
    int (*old)(u32, u32, u32*) = g_shader_cb_read;
    g_rec_read = read;
    g_rec = reads;
    g_rec_failed = 0;
    g_shader_cb_read = rec_read;
    const VkShaderStageFlagBits stages[] = {VK_SHADER_STAGE_VERTEX_BIT,
                                            VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT,
                                            VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT,
                                            VK_SHADER_STAGE_GEOMETRY_BIT,
                                            VK_SHADER_STAGE_FRAGMENT_BIT,
                                            VK_SHADER_STAGE_COMPUTE_BIT};
    VkShaderStageFlagBits shader_stage = stages[stage];
    u32* result = shader_to_spirv(code, max_bytes, stage, si, words, g_vk_flush_denorm, g_vk_preserve_infnan,
                                  g_vk_preserve_infnan64, (g_vk_subgroup_stages & shader_stage) != 0);
    g_shader_cb_read = old;
    g_rec = NULL;
    if (g_rec_failed) {
        free(result);
        return NULL;
    }
    if (result) {
        const char* reason = vk_spirv_unavailable(result, *words);
        /* Texture uploads and render targets are single-sampled. Reject a shader whose descriptor needs MS before
           the draw reaches vk_stage_set's null descriptor path. */
        for (int i = 0; i < si->ntex && !reason; i++)
            if (si->tex[i].flags & 2) reason = "multisample texture binding unavailable";
        if (reason) {
            snprintf(si->first_unsupported, sizeof si->first_unsupported, "%s", reason);
            si->unsupported = 1;
            free(result);
            return NULL;
        }
    }
    return result;
}

/* shader_hash with the jump tables of BRX read through read, as the translation reads them: without a reader the
   length stops at the first EXIT and leaves out code only a jump table reaches */
u64 vk_shader_hash(const u8* code, u32 max_bytes, u32* out_len, VkCbReader read) {
    int (*old)(u32, u32, u32*) = g_shader_cb_read;
    g_shader_cb_read = read;
    u64 h = shader_hash(code, max_bytes, out_len);
    g_shader_cb_read = old;
    return h;
}
int vk_cb_reads_hold(const VkCbReads* reads, VkCbReader read) {
    for (u32 i = 0; i < reads->n; i++) {
        const VkCbRead* c = &reads->r[i];
        u32 v = 0;
        int ok = read(c->idx, c->off, &v);
        if ((u32)ok != c->ok || (ok && v != c->v)) return 0;
    }
    return 1;
}

u32 g_vk_buffer_image_slots;

/* descriptors of each type in one set: the binding ranges in shader.h */
static VkDescriptorType binding_type(u32 i) {
    if (i == SNX_VKB_SMAP) return VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    if (i == SNX_VKB_TEXARRAY || i == SNX_VKB_TEXDEPTH) return VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    if (i == SNX_VKB_TEXFUNCS || i == SNX_VKB_TEXMAP) return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    if (i >= SNX_VKB_IMGBUF) return VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER;
    return i < SNX_VKB_SSBO  ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER
           : i < SNX_VKB_TEX ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER
           : i < SNX_VKB_IMG ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER
           : i < SNX_VKB_RS  ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE
                             : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
}
void vk_pool_sizes(VkDescriptorPoolSize* sz, u32 sets) {
    static const VkDescriptorType ty[VK_POOL_TYPES] = {
        VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER};
    int k;
    for (k = 0; k < VK_POOL_TYPES; k++) {
        u32 n = 0;
        u32 i;
        for (i = 0; i < SNX_VKB_END; i++)
            if (binding_type(i) == ty[k]) n += (i == SNX_VKB_TEXARRAY || i == SNX_VKB_TEXDEPTH) ? SNX_TEX_ARRAY : 1;
        sz[k] = (VkDescriptorPoolSize){ty[k], n * sets};
    }
}

void vk_pipeline_init(void) {
    /* a layout per set, the same bindings, each visible to the stage that uses the set (shader_vk_set): within the
       per-stage limits a device has, which all stages seeing every set would multiply by five */
    static const VkShaderStageFlags vis[5] = {VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_COMPUTE_BIT,
                                              VK_SHADER_STAGE_FRAGMENT_BIT, VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT,
                                              VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT,
                                              VK_SHADER_STAGE_GEOMETRY_BIT};
    /* the tessellation and geometry stages' sets come after the first two, where the device binds that many */
    g_vk_stage_sets = g_vk.props.limits.maxBoundDescriptorSets >= 5 ? 5 : 2;
    for (int s = 0; s < 5; s++) {
        VkDescriptorSetLayoutBinding b[SNX_VKB_END];
        u32 count = 0;
        u32 image_slots = g_vk.props.limits.maxPerStageDescriptorStorageImages;
        u32 buffer_slots;
        u32 i;
        if (image_slots > g_vk.props.limits.maxDescriptorSetStorageImages)
            image_slots = g_vk.props.limits.maxDescriptorSetStorageImages;
        /* storage texel buffers count against the storage image limits, so buffer images get what images leave */
        buffer_slots = image_slots;
        if (image_slots > SNX_VKB_RS - SNX_VKB_IMG) image_slots = SNX_VKB_RS - SNX_VKB_IMG;
        buffer_slots -= image_slots;
        if (buffer_slots > SNX_VKB_TEXARRAY - SNX_VKB_IMGBUF) buffer_slots = SNX_VKB_TEXARRAY - SNX_VKB_IMGBUF;
        g_vk_buffer_image_slots = buffer_slots;
        /* A compact array holds the unique handles selected by all indexed tables. */
        if (g_vk.props.limits.maxPerStageDescriptorSamplers < SH_MAXTEX + 2 * SNX_TEX_ARRAY ||
            g_vk.props.limits.maxPerStageDescriptorSampledImages < SH_MAXTEX + 2 * SNX_TEX_ARRAY ||
            g_vk.props.limits.maxDescriptorSetSamplers < 5 * (SH_MAXTEX + 2 * SNX_TEX_ARRAY) ||
            g_vk.props.limits.maxDescriptorSetSampledImages < 5 * (SH_MAXTEX + 2 * SNX_TEX_ARRAY))
            g_shader_texture_arrays = 0;
        for (i = 0; i < SNX_VKB_END; i++) {
            int image = i >= SNX_VKB_IMG && i < SNX_VKB_RS;
            if (image && (s >= 2 || i - SNX_VKB_IMG >= image_slots)) continue; /* compute and fragment */
            if (i >= SNX_VKB_TEXARRAY && !g_shader_texture_arrays) continue;
            if (i >= SNX_VKB_IMGBUF && i < SNX_VKB_TEXARRAY && (s != 0 || i - SNX_VKB_IMGBUF >= buffer_slots)) continue;
            if (i >= SNX_VKB_IMGBUF && i < SNX_VKB_TEXARRAY) image = 1;
            b[count++] = (VkDescriptorSetLayoutBinding){
                .binding = i,
                .descriptorType = binding_type(i),
                .descriptorCount = (i == SNX_VKB_TEXARRAY || i == SNX_VKB_TEXDEPTH) ? SNX_TEX_ARRAY : 1,
                .stageFlags = image ? (s == 0 ? VK_SHADER_STAGE_COMPUTE_BIT : VK_SHADER_STAGE_FRAGMENT_BIT) : vis[s]};
        }
        VkDescriptorSetLayoutCreateInfo dl = {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = count, .pBindings = b};
        if (!VK_OK(vkCreateDescriptorSetLayout(g_vk.dev, &dl, NULL, &g_vk_dslayout[s])))
            fatal("vulkan: cannot create shader descriptor layout");
    }
    {
        VkDescriptorPoolSize n[VK_POOL_TYPES];
        vk_pool_sizes(n, 1);
        const VkPhysicalDeviceLimits* l = &g_vk.props.limits;
        if (!g_shader_texture_arrays) { /* the pools' sizes hold the arrays and their two tables, layouts leave them out */
            n[2].descriptorCount -= 2 * SNX_TEX_ARRAY;
            n[0].descriptorCount -= 2;
        }
        if (n[0].descriptorCount > l->maxPerStageDescriptorUniformBuffers ||
            n[1].descriptorCount > l->maxPerStageDescriptorStorageBuffers ||
            n[2].descriptorCount > l->maxPerStageDescriptorSamplers ||
            n[2].descriptorCount > l->maxPerStageDescriptorSampledImages ||
            n[3].descriptorCount > l->maxPerStageDescriptorStorageImages ||
            n[0].descriptorCount + n[1].descriptorCount + n[2].descriptorCount + n[3].descriptorCount + 8 >
                l->maxPerStageResources)
            WARN("vulkan: a stage's descriptor set (%u uniform and %u storage buffers, %u textures, %u images) is "
                 "past this GPU's per-stage limits (%u, %u, %u, %u): pipelines may fail\n",
                 n[0].descriptorCount, n[1].descriptorCount, n[2].descriptorCount, n[3].descriptorCount,
                 l->maxPerStageDescriptorUniformBuffers, l->maxPerStageDescriptorStorageBuffers,
                 l->maxPerStageDescriptorSamplers, l->maxPerStageDescriptorStorageImages);
    }
    /* push constants: viewport/depth pc[0..3] at 0, fragment alpha test pc[4..6] and sprite T flip pc[7] at 16 */
    VkPushConstantRange pc = {VK_PUSH_STAGES, 0, 32};
    VkPipelineLayoutCreateInfo pl = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                                     .setLayoutCount = g_vk_stage_sets,
                                     .pSetLayouts = g_vk_dslayout,
                                     .pushConstantRangeCount = 1,
                                     .pPushConstantRanges = &pc};
    if (!VK_OK(vkCreatePipelineLayout(g_vk.dev, &pl, NULL, &g_vk_playout)))
        fatal("vulkan: cannot create shader pipeline layout");
    snprintf(g_cache_dir, sizeof g_cache_dir, "%sshader_cache", g_cachedir);
    plat_mkdir(g_cache_dir);
    snprintf(g_pcache_path, sizeof g_pcache_path, "%s/vk_pipelines.bin", g_cache_dir);
    /* the temporary name is the process's own: two games running at once would otherwise write the same file */
#if defined(_WIN32)
    unsigned pid = (unsigned)GetCurrentProcessId();
#else
    unsigned pid = (unsigned)getpid();
#endif
    snprintf(g_pcache_tmp, sizeof g_pcache_tmp, "%s.%u.tmp", g_pcache_path, pid);
    /* the driver's compiled pipelines from earlier runs, when the file is this driver's own (pcache_check) */
    VkPipelineCacheCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    PFileMap data;
    char why[256];
    if (!plat_file_map(&data, g_pcache_path) && data.data) {
        if (pcache_check(data.data, (size_t)data.size, why, sizeof why))
            LOG("vulkan: the pipeline cache file %s, so the pipeline cache starts empty\n", why);
        else {
            ci.initialDataSize = (size_t)data.size;
            ci.pInitialData = data.data;
        }
    }
    if (!VK_OK(vkCreatePipelineCache(g_vk.dev, &ci, NULL, &g_pcache)) && ci.initialDataSize) {
        LOG("vulkan: the driver refused the pipeline cache file's %zu bytes, so the pipeline cache starts empty\n",
            ci.initialDataSize);
        ci.initialDataSize = 0;
        ci.pInitialData = NULL;
        VK_OK(vkCreatePipelineCache(g_vk.dev, &ci, NULL, &g_pcache));
    }
    if (ci.initialDataSize) {
        LOG("vulkan: pipeline cache loaded (%zu KB)\n", ci.initialDataSize >> 10);
        /* what the driver would write back now: only a cache grown past this is worth writing (vk_pipeline_save) */
        if (vkGetPipelineCacheData(g_vk.dev, g_pcache, &g_pcache_saved, NULL) != VK_SUCCESS) g_pcache_saved = 0;
    }
    plat_file_unmap(&data); /* the cache copied it, and a mapped file can't be replaced on Windows */
}

/* ------------------------------------------------------------ shaders */

static VkSh* g_shh[1024];
/* the shader last found for an address and key, two per set. It is checked against memory once per submit: unchanged
   by write tracking since then, or else by the hash of its code */
typedef struct {
    u64 gva, gva_a, gw;
    u32 mask[20], epoch, wseen;
    int stage;
    VkSh* s;
} ShA;
static ShA g_sha[4096];

static int code_hash(u64 gva, u32 len, u64* hash) {
    u8* p = gmem_ptr(gva, len);
    if (p) {
        *hash = vk_hash(p, len);
        return 1;
    }
    u8* t = malloc(len ? len : 1);
    if (!t) return 0;
    gmem_read(gva, t, len);
    *hash = vk_hash(t, len);
    free(t);
    return 1;
}
static int code_same(const ShA* ca, u64 gva, u32 len, u64 qh) {
    if (!gpu_mem_dirty_since(ca->gw, gva, len) && vk_written_since(gmem_ptr(gva, len), len, ca->wseen) == 0) return 1;
    u64 hash;
    return code_hash(gva, len, &hash) && hash == qh;
}

VkSh* vk_shader_get(const GpuChannel* ch, u64 gva, u64 gva_a, int stage, u64 int_mask, u64 sint_mask, u32 rt_int,
                    u32 rt_sint, u32 clip, u64 dc_color, u32 dc_funcs, u32 unfed) {
    g_sh_ch = ch;
    g_sh_bind = stage <= ST_FS ? stage : 0;
    u32 mask[20] = {(u32)int_mask,
                    (u32)(int_mask >> 32),
                    (u32)sint_mask,
                    (u32)(sint_mask >> 32),
                    rt_int,
                    rt_sint,
                    clip,
                    (u32)dc_color,
                    (u32)(dc_color >> 32),
                    dc_funcs,
                    unfed};
    if (stage == ST_GS && ch) memcpy(mask + 12, ch->r3d + 0x490, 8 * sizeof(u32));
    u32 mix = (u32)vk_hash(mask, 12 * sizeof(u32));
    if (stage == ST_GS) mix ^= (u32)vk_hash(mask + 12, 8 * sizeof(u32));
    ShA* set = &g_sha[(u32)((gva >> 6) ^ (gva >> 18) ^ (gva_a >> 4) ^ mix ^ ((u32)stage << 11)) & 4094];
    ShA* ca = NULL;
    for (int w = 0; w < 2 && !ca; w++)
        if (set[w].s && set[w].gva == gva && set[w].gva_a == gva_a && set[w].stage == stage &&
            !memcmp(set[w].mask, mask, sizeof mask))
            ca = &set[w];
    if (ca) {
        VkSh* s = ca->s;
        int same = ca->epoch == g_vk_epoch ||
                   (code_same(ca, gva, s->clen, s->qh) && (!gva_a || code_same(ca, gva_a, s->clen_a, s->qh_a)));
        if (same && ca->epoch != g_vk_epoch) {
            ca->epoch = g_vk_epoch;
            ca->wseen = vk_ww_now();
            ca->gw = gpu_mem_generation();
        }
        if (same && vk_cb_reads_hold(&s->cbr, sh_cb_read)) return s;
    } else /* the way used longest ago */
        ca = !set[0].s || (set[1].s && (i32)(set[0].epoch - set[1].epoch) <= 0) ? &set[0] : &set[1];
    u32 wseen = vk_ww_now();
    u64 gw = gpu_mem_generation();
    u8* code = malloc(0x10000);
    if (!code) return NULL;
    gmem_read_code(gva, code, 0x10000);
    u32 len, len_a = 0;
    u64 qh, qh_a = 0;
    vk_shader_hash(code, 0x10000, &len, sh_cb_read);
    qh = vk_hash(code, len);
    if (gva_a) { /* VertexA + VertexB: one merged program */
        u8* a = malloc(0x10000);
        if (!a) {
            free(code);
            return NULL;
        }
        gmem_read_code(gva_a, a, 0x10000);
        vk_shader_hash(a, 0x10000, &len_a, sh_cb_read);
        qh_a = vk_hash(a, len_a);
        u8* m = malloc(0x10000);
        if (!m) {
            free(a);
            free(code);
            return NULL;
        }
        /* the merge sizes A and B with shader_hash too */
        int (*old)(u32, u32, u32*) = g_shader_cb_read;
        g_shader_cb_read = sh_cb_read;
        int merged = shader_merge_dual(a, code, m, 0x10000);
        g_shader_cb_read = old;
        if (merged) {
            free(code);
            code = m;
        } else {
            free(m);
            WARN_LIMIT(8, "vulkan: VertexA %llx and VertexB %llx couldn't be merged: VertexB runs alone\n",
                       (unsigned long long)gva_a, (unsigned long long)gva);
        }
        free(a);
    }
    u32 mlen;
    u64 h = vk_shader_hash(code, 0x10000, &mlen, sh_cb_read);
    VkSh* s = NULL;
    for (VkSh* q = g_shh[h & 1023]; q && !s; q = q->next)
        if (q->hash == h && q->stage == stage && !memcmp(q->mask, mask, sizeof mask) &&
            vk_cb_reads_hold(&q->cbr, sh_cb_read))
            s = q;
    if (!s) {
        s = calloc(1, sizeof *s);
        if (!s) {
            free(code);
            return NULL;
        }
        s->hash = h;
        s->stage = stage;
        memcpy(s->mask, mask, sizeof mask);
        s->clen = len;
        s->qh = qh;
        s->clen_a = len_a;
        s->qh_a = qh_a;
        if (stage == ST_FS) {
            s->si.tex_int_mask = int_mask;
            s->si.tex_sint_mask = sint_mask;
            s->si.rt_int_mask = rt_int;
            s->si.rt_sint_mask = rt_sint;
            s->si.tex_dc_color_mask = dc_color;
            s->si.tex_dc_color_funcs = dc_funcs;
            s->si.in_unfed_mask = unfed;
        } else {
            s->si.attr_int_mask = int_mask;
            s->si.attr_sint_mask = sint_mask;
            s->si.rt_int_mask = rt_int; /* the tessellation or geometry primitive */
            s->si.clip_enable = clip;
            memcpy(s->si.gp_skip_mask, mask + 12, sizeof s->si.gp_skip_mask);
        }
        if (vk_corpus_dir()) shader_corpus_save(vk_corpus_dir(), code, mlen, 0x10000, stage, &s->si, h ^ mix);
        size_t nw = 0;
        u32* spv = vk_translate_spirv(code, 0x10000, stage, &s->si, &nw, sh_cb_read, &s->cbr);
        if (spv && s->si.nimg) {
            u32 image_slots = g_vk.props.limits.maxPerStageDescriptorStorageImages;
            if (image_slots > g_vk.props.limits.maxDescriptorSetStorageImages)
                image_slots = g_vk.props.limits.maxDescriptorSetStorageImages;
            int needs_unformatted = 0;
            for (int i = 0; i < s->si.nimg; i++) needs_unformatted |= s->si.img[i].kind == 0;
            if (stage != ST_FS || s->si.nimg > (int)image_slots ||
                (needs_unformatted && !g_vk.feat.shaderStorageImageWriteWithoutFormat)) {
                free(spv);
                spv = NULL;
                snprintf(s->si.first_unsupported, sizeof s->si.first_unsupported,
                         "fragment storage image feature or descriptor limit");
            }
        }
        if (spv) {
            VkShaderModuleCreateInfo mi = {
                .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = nw * 4, .pCode = spv};
            if (!VK_OK(vkCreateShaderModule(g_vk.dev, &mi, NULL, &s->mod))) s->failed = 1;
            free(spv);
        } else {
            s->failed = 1;
            WARN("vulkan: shader %016llx (stage %d) not translated: %s\n", (unsigned long long)h, stage,
                 s->si.first_unsupported[0] ? s->si.first_unsupported : "unsupported feature or float controls");
        }
        s->next = g_shh[h & 1023];
        g_shh[h & 1023] = s;
    }
    free(code);
    ca->gva = gva;
    ca->gva_a = gva_a;
    memcpy(ca->mask, mask, sizeof mask);
    ca->stage = stage;
    ca->epoch = g_vk_epoch;
    ca->wseen = wseen;
    ca->gw = gw;
    ca->s = s;
    return s;
}

VkShaderModule vk_module_spv(const u32* spv, size_t nw) {
    VkShaderModuleCreateInfo mi = {
        .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = nw * 4, .pCode = spv};
    VkShaderModule m = VK_NULL_HANDLE;
    VK_OK(vkCreateShaderModule(g_vk.dev, &mi, NULL, &m));
    return m;
}
VkShaderModule vk_module_spv_location(const u32* source, size_t nw, u32 location) {
    u32* spv = malloc(nw * sizeof *spv);
    if (!spv) return VK_NULL_HANDLE;
    memcpy(spv, source, nw * sizeof *spv);
    int found = 0;
    for (size_t i = 5; i < nw;) {
        u32 count = spv[i] >> 16, op = spv[i] & 0xffffu;
        if (!count || i + count > nw) break;
        if (op == 71 && count == 4 && spv[i + 2] == 30) {
            spv[i + 3] = location;
            found++;
        }
        i += count;
    }
    VkShaderModule result = found == 1 ? vk_module_spv(spv, nw) : VK_NULL_HANDLE;
    free(spv);
    return result;
}
/* an empty fragment shader for depth-only passes */
static VkShaderModule null_fs(void) {
    static VkShaderModule m;
    if (!m) m = vk_module_spv(snx_null_fs_spv, sizeof snx_null_fs_spv / sizeof *snx_null_fs_spv);
    return m;
}

/* ------------------------------------------------------------ pipelines */
typedef struct Pipe {
    PipeKey k;
    u64 h;
    VkPipeline p;
    struct Pipe* next;
} Pipe;
#define PIPEH 4096
static Pipe* g_pipeh[PIPEH];

/* ------------------------------------------------------------ pipeline libraries */
/* A pipeline in four parts: vertex input, the stages before rasterization, the fragment stage, and the output (blend,
   formats). The two with shaders compile once per set of stages, whatever the rest is, and the other two hold no shader.
   A pipeline is a link of the four, without compiling. A library is keyed by a PipeKey holding only what its part reads */
enum { LIB_VI, LIB_PR, LIB_FS, LIB_FO, LIB_PARTS };
#define LIBH 4096u
typedef struct Lib {
    PipeKey k;
    u64 h;
    u32 part;
    VkPipeline p;
    int pending;
    struct Lib* next;
} Lib;
static Lib* g_libh[LIBH];
static PMutex g_lib_lk = PMUTEX_INIT;
/* The draws' shader modules (vk_nvn_shader's, never destroyed) by their code: a library is keyed by its SPIR-V's hash,
   so one shader preparation made from the same code is the draw's. Other modules are keyed by their handle */
#define MODH 16384u
static struct {
    VkShaderModule m;
    u64 id;
} g_modid[MODH];
static u32 mod_slot(VkShaderModule m) {
    u64 h = (u64)(size_t)m * 0x9E3779B97F4A7C15ull;
    return (u32)(h >> 40) & (MODH - 1);
}
u64 vk_spirv_id(const u32* spv, size_t words) { return vk_hash(spv, (u64)words * 4) | 2; /* never 0 or 1 */ }
void vk_module_note(VkShaderModule m, u64 id) {
    u32 i, n;
    pm_lock(&g_lib_lk);
    for (i = mod_slot(m), n = 0; n < MODH && g_modid[i].m && g_modid[i].m != m; n++) i = (i + 1) & (MODH - 1);
    if (n < MODH) g_modid[i].m = m, g_modid[i].id = id;
    pm_unlock(&g_lib_lk);
}
static VkShaderModule mod_key(VkShaderModule m) { /* lock held */
    u32 i, n;
    if (!m) return m;
    for (i = mod_slot(m), n = 0; n < MODH && g_modid[i].m; n++, i = (i + 1) & (MODH - 1))
        if (g_modid[i].m == m) return (VkShaderModule)(size_t)g_modid[i].id;
    return m;
}
static VkLibStats g_libs;
void vk_pipeline_lib_stats(VkLibStats* s) {
    pm_lock(&g_lib_lk);
    *s = g_libs;
    memset(&g_libs, 0, sizeof g_libs);
    pm_unlock(&g_lib_lk);
}
static VkPipeline lib_compile(u32 part, const VkGraphicsPipelineCreateInfo* gi) {
    static const VkGraphicsPipelineLibraryFlagsEXT flags[LIB_PARTS] = {
        VK_GRAPHICS_PIPELINE_LIBRARY_VERTEX_INPUT_INTERFACE_BIT_EXT,
        VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT,
        VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_SHADER_BIT_EXT,
        VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_OUTPUT_INTERFACE_BIT_EXT};
    VkGraphicsPipelineLibraryCreateInfoEXT li = {
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT, .pNext = gi->pNext, .flags = flags[part]};
    VkGraphicsPipelineCreateInfo c = *gi;
    VkPipeline p = VK_NULL_HANDLE;
    c.pNext = &li;
    c.flags = VK_PIPELINE_CREATE_LIBRARY_BIT_KHR;
    VK_OK(vkCreateGraphicsPipelines(g_vk.dev, g_pcache, 1, &c, NULL, &p));
    return p;
}
/* part's library for key m, compiled from gi when new. A library another worker is making is waited for */
static VkPipeline lib_get(u32 part, const PipeKey* m, const VkGraphicsPipelineCreateInfo* gi) {
    u64 h = vk_hash(m, sizeof *m) ^ part, t0;
    u32 b = (u32)(h ^ (h >> 32)) & (LIBH - 1);
    Lib* l;
    pm_lock(&g_lib_lk);
    for (l = g_libh[b]; l; l = l->next)
        if (l->h == h && l->part == part && !memcmp(&l->k, m, sizeof *m)) break;
    if (l) {
        pm_unlock(&g_lib_lk);
        while (__atomic_load_n(&l->pending, __ATOMIC_ACQUIRE)) plat_sleep_ns(100000);
        return l->p;
    }
    l = calloc(1, sizeof *l);
    l->k = *m;
    l->h = h;
    l->part = part;
    l->pending = 1;
    l->next = g_libh[b];
    g_libh[b] = l;
    pm_unlock(&g_lib_lk);
    t0 = plat_ns();
    l->p = lib_compile(part, gi);
    t0 = plat_ns() - t0;
    __atomic_store_n(&l->pending, 0, __ATOMIC_RELEASE);
    if (t0 > 30000000ull) /* a draw's library the driver's cache didn't have: what shader preparation missed */
        LOG_LIMIT(400, "vk: a %s library took %.1f ms: geometry or tessellation %d, polygon %d, depth clamp %d\n",
                  part == LIB_PR   ? "vertex"
                  : part == LIB_FS ? "fragment"
                                   : "state",
                  (double)t0 / 1e6, m->gs || m->tes, m->polygon, m->depth_clamp);
    pm_lock(&g_lib_lk);
    g_libs.n[part]++;
    g_libs.ns[part] += t0;
    if (t0 > g_libs.max[part]) g_libs.max[part] = t0;
    pm_unlock(&g_lib_lk);
    return l->p;
}

/* prep: 0 a draw's pipeline; 1 only the stage's library, made and dropped, for the driver's cache; 2 the same kept in
   the library table under id, the hash of its code, for the draw that uses it */
static VkPipeline pipe_create(const PipeKey* k, int prep, u64 id) {
    VkPipelineShaderStageCreateInfo st[5];
    VkShaderModule modules[5];
    static const VkShaderStageFlagBits bits[5] = {VK_SHADER_STAGE_VERTEX_BIT, VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT,
                                                  VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT,
                                                  VK_SHADER_STAGE_GEOMETRY_BIT, VK_SHADER_STAGE_FRAGMENT_BIT};
    VkPipelineTessellationStateCreateInfo ts;
    VkPipelineLayout layout = k->layout ? k->layout : g_vk_playout;
    u32 nst = 0, s;
    modules[0] = k->vs;
    modules[1] = k->tcs;
    modules[2] = k->tes;
    modules[3] = k->gs;
    modules[4] = k->fs ? k->fs : null_fs();
    for (s = 0; s < 5; s++) {
        if (!modules[s]) continue;
        memset(&st[nst], 0, sizeof st[nst]);
        st[nst].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        st[nst].stage = bits[s];
        st[nst].module = modules[s];
        st[nst].pName = "main";
        nst++;
    }
    memset(&ts, 0, sizeof ts);
    ts.sType = VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_STATE_CREATE_INFO;
    ts.patchControlPoints = k->patch;
    VkVertexInputBindingDescription vb[33];
    VkVertexInputBindingDivisorDescriptionEXT dv[33];
    u32 ndv = 0;
    for (u32 i = 0; i < k->nbind; i++) {
        vb[i] = (VkVertexInputBindingDescription){.binding = i,
                                                  .stride = 0, /* dynamic */
                                                  .inputRate = k->bind[i].divisor ? VK_VERTEX_INPUT_RATE_INSTANCE
                                                                                  : VK_VERTEX_INPUT_RATE_VERTEX};
        if (k->bind[i].divisor > 1 && g_vk.has_divisor)
            dv[ndv++] = (VkVertexInputBindingDivisorDescriptionEXT){i, k->bind[i].divisor};
    }
    VkVertexInputAttributeDescription va[32];
    for (u32 i = 0; i < k->nattr; i++)
        va[i] = (VkVertexInputAttributeDescription){k->attr[i].loc, k->attr[i].binding, (VkFormat)k->attr[i].format,
                                                    k->attr[i].offset};
    VkPipelineVertexInputDivisorStateCreateInfoEXT dvi = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_DIVISOR_STATE_CREATE_INFO_EXT,
        .vertexBindingDivisorCount = ndv,
        .pVertexBindingDivisors = dv};
    VkPipelineVertexInputStateCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
                                               .pNext = ndv ? &dvi : NULL,
                                               .vertexBindingDescriptionCount = k->nbind,
                                               .pVertexBindingDescriptions = vb,
                                               .vertexAttributeDescriptionCount = k->nattr,
                                               .pVertexAttributeDescriptions = va};
    VkPipelineInputAssemblyStateCreateInfo ia = {.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
                                                 .topology = (VkPrimitiveTopology)k->topo_class};
    VkPipelineViewportStateCreateInfo vp = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    VkPipelineRasterizationStateCreateInfo rs = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
                                                 .depthClampEnable = k->depth_clamp,
                                                 .polygonMode = (VkPolygonMode)k->polygon,
                                                 .lineWidth = 1.0f};
    VkPipelineMultisampleStateCreateInfo ms = {.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
                                               .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
    VkPipelineDepthStencilStateCreateInfo ds = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    VkPipelineColorBlendAttachmentState cba[8];
    int changed = 0;
    for (u32 i = 0; i < k->ncolor; i++) {
        cba[i] = (VkPipelineColorBlendAttachmentState){.blendEnable = k->blend[i].en,
                                                       .srcColorBlendFactor = (VkBlendFactor)k->blend[i].sc,
                                                       .dstColorBlendFactor = (VkBlendFactor)k->blend[i].dc,
                                                       .colorBlendOp = (VkBlendOp)k->blend[i].cop,
                                                       .srcAlphaBlendFactor = (VkBlendFactor)k->blend[i].sa,
                                                       .dstAlphaBlendFactor = (VkBlendFactor)k->blend[i].da,
                                                       .alphaBlendOp = (VkBlendOp)k->blend[i].aop,
                                                       /* no fragment shader: its outputs would be undefined */
                                                       .colorWriteMask = k->fs ? k->blend[i].mask : 0};
        if (!g_vk.feat.dualSrcBlend) { /* the second source's factors become the first's */
            VkBlendFactor* f[4] = {&cba[i].srcColorBlendFactor, &cba[i].dstColorBlendFactor,
                                   &cba[i].srcAlphaBlendFactor, &cba[i].dstAlphaBlendFactor};
            for (int j = 0; j < 4; j++) {
                VkBlendFactor o = *f[j];
                *f[j] = o == VK_BLEND_FACTOR_SRC1_COLOR             ? VK_BLEND_FACTOR_SRC_COLOR
                        : o == VK_BLEND_FACTOR_ONE_MINUS_SRC1_COLOR ? VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR
                        : o == VK_BLEND_FACTOR_SRC1_ALPHA           ? VK_BLEND_FACTOR_SRC_ALPHA
                        : o == VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA ? VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA
                                                                    : o;
                changed |= *f[j] != o;
            }
        }
    }
    if (!g_vk.feat.independentBlend) /* every attachment blends as the first */
        for (u32 i = 1; i < k->ncolor; i++) {
            changed |= memcmp(&cba[i], &cba[0], sizeof cba[0]) != 0;
            cba[i] = cba[0];
        }
    if (changed) {
        LOG_LIMIT(
            1, "vulkan: blending that needs dual-source or independent blend, which this GPU lacks, is simplified\n");
    }
    VkPipelineColorBlendStateCreateInfo cb = {.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
                                              .attachmentCount = k->ncolor,
                                              .pAttachments = cba};
    VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT,
                            VK_DYNAMIC_STATE_SCISSOR_WITH_COUNT,
                            VK_DYNAMIC_STATE_CULL_MODE,
                            VK_DYNAMIC_STATE_FRONT_FACE,
                            VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY,
                            VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE,
                            VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE,
                            VK_DYNAMIC_STATE_DEPTH_COMPARE_OP,
                            VK_DYNAMIC_STATE_DEPTH_BOUNDS_TEST_ENABLE,
                            VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE,
                            VK_DYNAMIC_STATE_STENCIL_OP,
                            VK_DYNAMIC_STATE_DEPTH_BIAS_ENABLE,
                            VK_DYNAMIC_STATE_PRIMITIVE_RESTART_ENABLE,
                            VK_DYNAMIC_STATE_RASTERIZER_DISCARD_ENABLE,
                            VK_DYNAMIC_STATE_LINE_WIDTH,
                            VK_DYNAMIC_STATE_DEPTH_BIAS,
                            VK_DYNAMIC_STATE_BLEND_CONSTANTS,
                            VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK,
                            VK_DYNAMIC_STATE_STENCIL_WRITE_MASK,
                            VK_DYNAMIC_STATE_STENCIL_REFERENCE,
                            VK_DYNAMIC_STATE_DEPTH_BOUNDS,
                            VK_DYNAMIC_STATE_DEPTH_CLAMP_ENABLE_EXT,
                            VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE};
    u32 ndyn = sizeof dyn / sizeof dyn[0];
    if (!g_vk.has_dyn_clamp)
        dyn[ndyn - 2] = dyn[ndyn - 1], ndyn--; /* depth clamp in the pipeline: the stride moves up */
    /* the stride is set by vkCmdBindVertexBuffers2, which a draw without vertex buffers never calls: a pipeline without
       bindings leaves it out (it is last) */
    VkPipelineDynamicStateCreateInfo dy = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                                           .dynamicStateCount = ndyn - (k->nbind ? 0 : 1),
                                           .pDynamicStates = dyn};
    VkFormat cf[8];
    for (u32 i = 0; i < k->ncolor; i++) cf[i] = (VkFormat)k->color[i];
    VkPipelineRenderingCreateInfo ri = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
                                        .colorAttachmentCount = k->ncolor,
                                        .pColorAttachmentFormats = cf,
                                        .depthAttachmentFormat = (VkFormat)k->depth,
                                        .stencilAttachmentFormat = (VkFormat)k->stencil};
    VkGraphicsPipelineCreateInfo gi = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                                       .pNext = &ri,
                                       .stageCount = nst,
                                       .pStages = st,
                                       .pVertexInputState = &vi,
                                       .pInputAssemblyState = &ia,
                                       .pTessellationState = k->tes ? &ts : NULL,
                                       .pViewportState = &vp,
                                       .pRasterizationState = &rs,
                                       .pMultisampleState = &ms,
                                       .pDepthStencilState = &ds,
                                       .pColorBlendState = &cb,
                                       .pDynamicState = &dy,
                                       .layout = layout};
    VkPipeline p = VK_NULL_HANDLE;
    if (g_vk.has_gpl) {
        VkPipelineDynamicStateCreateInfo dy2 = dy; /* the stride belongs to vertex input */
        VkGraphicsPipelineCreateInfo base = {
            .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pDynamicState = &dy2, .layout = layout};
        VkGraphicsPipelineCreateInfo c = base;
        VkPipeline libs[LIB_PARTS];
        PipeKey m;
        u64 t0;
        dy2.dynamicStateCount = ndyn - 1;
        if (prep) { /* only the stage's library, as a pipeline's would be made */
            c.stageCount = 1;
            c.pNext = &ri;
            memset(&m, 0, sizeof m); /* the key the draw's lib_get below makes for it */
            if (k->vs) {
                c.pStages = st;
                c.pViewportState = &vp;
                c.pRasterizationState = &rs;
                m.vs = (VkShaderModule)(size_t)id;
                m.polygon = k->polygon;
                m.depth_clamp = k->depth_clamp;
                if (prep == 2) return lib_get(LIB_PR, &m, &c);
                p = lib_compile(LIB_PR, &c);
            } else {
                c.pStages = &st[nst - 1];
                c.pMultisampleState = &ms;
                c.pDepthStencilState = &ds;
                m.fs = (VkShaderModule)(size_t)id;
                if (prep == 2) return lib_get(LIB_FS, &m, &c);
                p = lib_compile(LIB_FS, &c);
            }
            if (p) vkDestroyPipeline(g_vk.dev, p, NULL);
            return VK_NULL_HANDLE;
        }
        memset(&m, 0, sizeof m);
        m.topo_class = k->topo_class;
        m.nattr = k->nattr;
        m.nbind = k->nbind;
        memcpy(m.attr, k->attr, sizeof m.attr);
        memcpy(m.bind, k->bind, sizeof m.bind);
        c.pVertexInputState = &vi;
        c.pInputAssemblyState = &ia;
        c.pDynamicState = &dy;
        libs[LIB_VI] = lib_get(LIB_VI, &m, &c);

        memset(&m, 0, sizeof m);
        pm_lock(&g_lib_lk);
        m.vs = mod_key(k->vs);
        m.tcs = mod_key(k->tcs);
        m.tes = mod_key(k->tes);
        m.gs = mod_key(k->gs);
        pm_unlock(&g_lib_lk);
        m.patch = k->patch;
        m.polygon = k->polygon;
        m.depth_clamp = k->depth_clamp;
        m.layout = k->layout;
        c = base;
        c.pNext = &ri;
        c.stageCount = nst - 1; /* the fragment stage is last */
        c.pStages = st;
        c.pTessellationState = k->tes ? &ts : NULL;
        c.pViewportState = &vp;
        c.pRasterizationState = &rs;
        libs[LIB_PR] = lib_get(LIB_PR, &m, &c);

        memset(&m, 0, sizeof m);
        pm_lock(&g_lib_lk);
        m.fs = mod_key(k->fs);
        pm_unlock(&g_lib_lk);
        m.layout = k->layout;
        c = base;
        c.pNext = &ri;
        c.stageCount = 1;
        c.pStages = &st[nst - 1];
        c.pMultisampleState = &ms;
        c.pDepthStencilState = &ds;
        libs[LIB_FS] = lib_get(LIB_FS, &m, &c);

        memset(&m, 0, sizeof m);
        m.fs = k->fs ? (VkShaderModule)(size_t)1 : VK_NULL_HANDLE; /* no fragment shader writes no colors */
        m.ncolor = k->ncolor;
        memcpy(m.color, k->color, sizeof m.color);
        m.depth = k->depth;
        m.stencil = k->stencil;
        memcpy(m.blend, k->blend, sizeof m.blend);
        c = base;
        c.pNext = &ri;
        c.pMultisampleState = &ms;
        c.pColorBlendState = &cb;
        libs[LIB_FO] = lib_get(LIB_FO, &m, &c);

        if (!libs[0] || !libs[1] || !libs[2] || !libs[3]) return VK_NULL_HANDLE;
        VkPipelineLibraryCreateInfoKHR pl = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR, .libraryCount = LIB_PARTS, .pLibraries = libs};
        VkGraphicsPipelineCreateInfo link = {
            .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &pl, .layout = layout};
        t0 = plat_ns();
        VK_OK(vkCreateGraphicsPipelines(g_vk.dev, g_pcache, 1, &link, NULL, &p));
        t0 = plat_ns() - t0;
        pm_lock(&g_lib_lk);
        g_libs.links++;
        g_libs.link_ns += t0;
        if (t0 > g_libs.link_max) g_libs.link_max = t0;
        pm_unlock(&g_lib_lk);
        return p;
    }
    VK_OK(vkCreateGraphicsPipelines(g_vk.dev, g_pcache, 1, &gi, NULL, &p));
    return p;
}

VkPipeline vk_pipeline_get(const PipeKey* k) {
    u64 h = vk_hash(k, sizeof *k);
    u32 b = (u32)(h ^ (h >> 32)) & (PIPEH - 1);
    for (Pipe* p = g_pipeh[b]; p; p = p->next)
        if (p->h == h && !memcmp(&p->k, k, sizeof *k)) return p->p;
    Pipe* p = calloc(1, sizeof *p);
    p->k = *k;
    p->h = h;
    p->p = pipe_create(k, 0, 0);
    pcache_note();
    p->next = g_pipeh[b];
    g_pipeh[b] = p;
    return p->p;
}

/* a pipeline made outside vk_lock and outside the table: its caller keeps it (the driver synchronizes the cache) */
void vk_pipeline_prep(VkShaderModule m, int vertex, u64 keep) {
    PipeKey k;
    memset(&k, 0, sizeof k);
    if (vertex)
        k.vs = m;
    else
        k.fs = m;
    k.topo_class = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    k.polygon = VK_POLYGON_MODE_FILL;
    pipe_create(&k, keep ? 2 : 1, keep);
    if (vertex && g_vk.feat.depthClamp && !g_vk.has_dyn_clamp && vk_lib_cache_slow()) { /* 40-76 ms each unprepared */
        k.depth_clamp = 1;
        pipe_create(&k, keep ? 2 : 1, keep);
    }
}
/* AMD's driver compiles depth clamp into the vertex library and takes about 1.5 ms for a library its cache has, where
   NVIDIA's ignores depth clamp there and takes 0.25 (RX 6700 XT and RTX 3080, 2026-11-14) */
int vk_lib_cache_slow(void) { return g_vk.props.vendorID != 0x10DE; }
const char* vk_pipeline_cache_dir(void) { return g_cache_dir; }
void vk_pipeline_mark_dirty(void) { pcache_note(); }
int vk_cpu_threads(void) {
#if defined(_WIN32)
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    return (int)si.dwNumberOfProcessors;
#else
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    return n > 0 ? (int)n : 1;
#endif
}
void vk_thread_low(void) {
#if defined(_WIN32)
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
#endif
}
VkPipeline vk_pipeline_make(const PipeKey* k) {
    VkPipeline p = pipe_create(k, 0, 0);
    pcache_note();
    return p;
}

VkPipelineCache vk_pipeline_cache(void) {
    pcache_note();
    return g_pcache;
}
/* Writes the pipeline cache when it has grown since it was last written (or loaded) and no pipeline was made for
   PCACHE_QUIET_NS; last: at exit, whenever it has grown. The copy out of the driver holds the driver's lock on the
   cache, 100 ms for 600 MB, and every pipeline being made waits for it: saved each 5 s whenever a pipeline had been
   made, even one the cache already had, that was one draw of 50-110 ms in most fights, and 600 MB written to disk
   each time (diagnostics/bench-20261112). The size alone is asked for in no time. The quiet time and the write
   tried again after one that failed are upstream ScarletNX's (6f704735, f7649a16). Called outside vk_lock: the
   driver synchronizes the cache itself. Saves one at a time, so the one at exit waits for a periodic one in progress
   to finish its file before the process ends */
#define PCACHE_QUIET_NS 20000000000ull
static PMutex g_psave = PMUTEX_INIT;
void vk_pipeline_save(int last) {
    size_t n = 0;
    void* d;
    const char* why = NULL;
    u64 t0, t1 = 0;
    VkResult r;
    if (!last && plat_ns() - __atomic_load_n(&g_pcache_used, __ATOMIC_RELAXED) < PCACHE_QUIET_NS) return;
    pm_lock(&g_psave);
    /* waiting for another save can span new pipelines: asked again before the flag is cleared */
    if (!g_pcache || (!last && plat_ns() - __atomic_load_n(&g_pcache_used, __ATOMIC_RELAXED) < PCACHE_QUIET_NS) ||
        !__atomic_exchange_n(&g_pcache_dirty, 0, __ATOMIC_RELAXED) ||
        (vkGetPipelineCacheData(g_vk.dev, g_pcache, &n, NULL) == VK_SUCCESS && n == g_pcache_saved)) {
        pm_unlock(&g_psave);
        return;
    }
    t0 = plat_ns();
    d = n ? malloc(n) : NULL;
    if (!d) why = "no memory for its data";
    /* VK_INCOMPLETE when a pipeline made since the size was asked grew the cache: what fits is no whole cache */
    else if ((r = vkGetPipelineCacheData(g_vk.dev, g_pcache, &n, d)) != VK_SUCCESS)
        why = r == VK_INCOMPLETE ? "it grew while it was copied" : "the driver did not give its data";
    else {
        FILE* f;
        t1 = plat_ns();
        f = fopen(g_pcache_tmp, "wb");
        if (!f || fwrite(d, 1, n, f) != n) why = "its temporary file cannot be written";
        if (f && fclose(f) && !why) why = "its temporary file cannot be written";
        if (!why && plat_replace_file(g_pcache_tmp, g_pcache_path)) /* the old cache stays whole until this */
            why = "its temporary file cannot be moved over it";
        if (why && f) remove(g_pcache_tmp);
    }
    if (why) {
        LOG_LIMIT(20, "vulkan: the pipeline cache could not be written to %s: %s\n", g_pcache_path, why);
        pcache_note(); /* written again after another quiet time, or at exit */
    } else {
        g_pcache_saved = n;
        LOG_LIMIT(200, "vulkan: pipeline cache saved, %zu KB: the copy out of the driver %.1f ms, the file %.1f\n",
                  n >> 10, (double)(t1 - t0) / 1e6, (double)(plat_ns() - t1) / 1e6);
    }
    free(d);
    pm_unlock(&g_psave);
}
