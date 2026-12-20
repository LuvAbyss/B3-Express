/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* NVIDIA Reflex 2 Frame Warp, called as VODKA calls it (github.com/skuza-oss/vodka, crates/larp-gpu, GPL-3.0-or-later):
   NGX feature 15 from the player's own nvngx_latewarp.dll. It takes a finished picture, the camera it was drawn with and
   the camera it should have, and moves the picture to the second, filling what the first didn't see.

   The second camera is the first one turned by what the mouse moved since the game read it (hle/mouse_look.c keeps
   the sum each camera was made with): the turn the game's own camera makes one frame later. Only the turn about the eye
   is made. The play camera also swings around Bayonetta, which would uncover what stands behind her, so for a part of a
   frame she leads by as much as the turn. The interface is drawn after it and stays still */
#include "nx/gpu/vk/framewarp.h"
#ifdef _WIN32
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "nx/gpu/vk/ngx.h"
#include "nx/hle/mouse_look.h"
#include "nx/runtime/options.h"
#include "nx/runtime/platform/log.h"

#define MOST      0.033f /* radians: past 1.9 degrees the library softens the whole picture */
/* The library fills the strip a turn uncovers with what is beside it, again, and the seam shows. So it gets a picture
   with a margin, the picture mirrored at its edges, as wide as MOST uncovers: 0.033 times the focal length, which is 0.87
   of the width for the game's 60 degrees, and a third more at the sides. VODKA's method, whose margin is 96 pixels */
#define MARGIN(w) ((w) / 24 + 7 & ~7u)
typedef struct {
    VkImage img;
    VkImageView view;
    VmaAllocation mem;
} Image;
static struct {
    int ok;
    Param* par;
    Feature* f;
    Image in, out, depth; /* with the margin */
    VkFormat format;
    u32 w, h, id;
    u64 runs, idle;
    float most;
} g;

int vk_framewarp_wanted(void) { return g_opt_frame_warp && g_opt_upscaler && vk_ngx_dll("nvngx_latewarp.dll"); }
int vk_framewarp_on(void) { return g.ok; }
static int off(const char* why, Result r) {
    g.ok = 0;
    WARN("vulkan: Frame Warp is off: %s (%08x)\n", why, r);
    return 0;
}

void vk_framewarp_start(int can) {
    Param* p = NULL;
    int have = 0;
    if (!can) {
        off("it needs an RTX card, an upscaler and your own nvngx_latewarp.dll beside Bayo3_120.exe", 0);
        return;
    }
    if (!vk_ngx_start() || g_ngx.alloc(&g.par) != 1 || !g.par || g_ngx.caps(&p) != 1 || !p) {
        off("NGX did not start", 0);
        return;
    }
    get_i(p, "Latewarp.Available", &have);
    g_ngx.destroy(p);
    if (!have) {
        off("not on this card, or the display driver is older than the DLL asks for", 0);
        return;
    }
    g.ok = 1;
    LOG("vulkan: Frame Warp ready\n");
}

static int image(Image* i, VkFormat f, u32 w, u32 h, VkImageUsageFlags usage) {
    VkImageCreateInfo ii = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                            .imageType = VK_IMAGE_TYPE_2D,
                            .format = f,
                            .extent = {w, h, 1},
                            .mipLevels = 1,
                            .arrayLayers = 1,
                            .samples = VK_SAMPLE_COUNT_1_BIT,
                            .usage = usage | VK_IMAGE_USAGE_SAMPLED_BIT};
    VmaAllocationCreateInfo ai = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE};
    VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                                .viewType = VK_IMAGE_VIEW_TYPE_2D,
                                .format = f,
                                .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    if (!VK_OK(vmaCreateImage(g_vk.vma, &ii, &ai, &i->img, &i->mem, NULL))) return 0;
    vi.image = i->img;
    return VK_OK(vkCreateImageView(g_vk.dev, &vi, NULL, &i->view));
}
static void move(VkCommandBuffer cb, VkImage i, VkImageLayout from, VkImageLayout to) {
    vk_barrier(cb, i, VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT,
               from, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT,
               to);
}
/* the feature and its images for one size, once: the window's, which a run keeps (nvn_res.c makes its images so).
   Another size turns it off */
static int make(VkCommandBuffer cb, const VkWarpScene* s) {
    /* a depth for the whole picture: a turn about the eye moves near and far alike, so the scene's own isn't needed */
    static const VkClearColorValue far_away = {.float32 = {0.95f}};
    static const VkImageSubresourceRange all = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    const u32 w = s->w + 2 * MARGIN(s->w), h = s->h + 2 * MARGIN(s->w);
    Result r;
    if (g.f) return off("the picture's size changed", 0);
    if (!image(&g.in, s->f, w, h, VK_IMAGE_USAGE_TRANSFER_DST_BIT) ||
        !image(&g.out, s->f, w, h, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT) ||
        !image(&g.depth, VK_FORMAT_R32_SFLOAT, w, h, VK_IMAGE_USAGE_TRANSFER_DST_BIT))
        return off("no memory for its images", 0);
    move(cb, g.out.img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
    move(cb, g.depth.img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
    vkCmdClearColorImage(cb, g.depth.img, VK_IMAGE_LAYOUT_GENERAL, &far_away, 1, &all);
    move(cb, g.depth.img, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    vk_defer_flush();
    set_u(g.par, "CreationNodeMask", 1);
    set_u(g.par, "VisibilityNodeMask", 1);
    set_u(g.par, "Latewarp.Output.Width", w);
    set_u(g.par, "Latewarp.Output.Height", h);
    if ((r = g_ngx.create(g_vk.dev, cb, 15, g.par, &g.f)) != 1 || !g.f) {
        g.f = NULL;
        return off("its feature was not made", r);
    }
    g.w = s->w;
    g.h = s->h;
    g.format = s->f;
    LOG("vulkan: Frame Warp made for %ux%u\n", s->w, s->h);
    return 1;
}

/* g.in: the picture in its margin of mirrored edges */
static void fill(VkCommandBuffer cb, const VkWarpScene* s) {
    const i32 m = (i32)MARGIN(s->w), w = (i32)s->w, h = (i32)s->h;
    /* for each third of a side, where it goes and what it shows: backwards in the margins */
    const i32 to_x[4] = {0, m, m + w, w + 2 * m}, to_y[4] = {0, m, m + h, h + 2 * m};
    const i32 of_x[3][2] = {{m, 0}, {0, w}, {w, w - m}}, of_y[3][2] = {{m, 0}, {0, h}, {h, h - m}};
    VkImageBlit r[9];
    for (int i = 0; i < 9; i++) {
        int x = i % 3, y = i / 3;
        r[i] = (VkImageBlit){.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                             .srcOffsets = {{of_x[x][0], of_y[y][0], 0}, {of_x[x][1], of_y[y][1], 1}},
                             .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                             .dstOffsets = {{to_x[x], to_y[y], 0}, {to_x[x + 1], to_y[y + 1], 1}}};
    }
    move(cb, g.in.img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    vkCmdBlitImage(cb, s->img, VK_IMAGE_LAYOUT_GENERAL, g.in.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 9, r,
                   VK_FILTER_NEAREST);
    move(cb, g.in.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

/* m: the turn by a about the unit axis (x, y, z), for row vectors */
static void turn(float m[16], float x, float y, float z, float a) {
    float c = cosf(a), s = sinf(a), d = 1 - c;
    const float r[16] = {c + x * x * d,
                         y * x * d + z * s,
                         z * x * d - y * s,
                         0,
                         x * y * d - z * s,
                         c + y * y * d,
                         z * y * d + x * s,
                         0,
                         x * z * d + y * s,
                         y * z * d - x * s,
                         c + z * z * d,
                         0,
                         0,
                         0,
                         0,
                         1};
    memcpy(m, r, sizeof r);
}

int vk_framewarp_run(VkCommandBuffer cb, const VkWarpScene* s) {
    static const char* const none[] = {"Latewarp.Backbuffer", "Latewarp.UIColorAlpha", "MotionVectors",
                                       "Latewarp.NoWarpMask", "Latewarp.MatrixBuffer"};
    static const char* const part[] = {"HudlessColor", "Output", "Depth"};
    float was[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}, now[16], proj[16];
    const float *v = s->camera, *p = v + 16;
    const u32 margin = MARGIN(s->w), w = s->w + 2 * margin, h = s->h + 2 * margin;
    float yaw, pitch, size, x, y, z;
    Result r;
    if (!g.ok) return 0;
    if (!mouse_look_pending(v, &yaw, &pitch) || fabsf(yaw) + fabsf(pitch) < 1e-5f) {
        g.idle++;
        return 0;
    }
    if ((!g.f || g.w != s->w || g.h != s->h || g.format != s->f) && !make(cb, s)) return 0;
    /* one turn in view space: the yaw about the world's up, which is the view's second column, the pitch about x. Both
       are parts of a degree, where their order makes no difference. The world turns against the camera */
    x = -(yaw * v[1] + pitch);
    y = -yaw * v[5];
    z = -yaw * v[9];
    size = sqrtf(x * x + y * y + z * z);
    turn(now, x / size, y / size, z / size, size > MOST ? MOST : size);
    if (size > g.most) g.most = size;
    for (int i = 0; i < 16; i++) proj[i] = p[i % 4 * 4 + i / 4]; /* for row vectors */
    proj[8] = proj[9] = 0;                                       /* without the jitter, which the upscaler took out */
    proj[0] *= (float)s->w / (float)w;
    proj[5] *= (float)s->h / (float)h;
    Resource c = {.view = g.in.view,
                  .img = g.in.img,
                  .range = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
                  .f = s->f,
                  .w = w,
                  .h = h},
             d = c, o = c;
    d.view = g.depth.view;
    d.img = g.depth.img;
    d.f = VK_FORMAT_R32_SFLOAT;
    o.view = g.out.view;
    o.img = g.out.img;
    o.storage = 1;
    set_p(g.par, "Latewarp.HudlessColor", &c);
    set_p(g.par, "Depth", &d);
    set_p(g.par, "Output", &o);
    for (u32 i = 0; i < sizeof none / sizeof *none; i++) set_p(g.par, none[i], NULL);
    set_p(g.par, "Latewarp.WorldToViewMatrix", now);
    set_p(g.par, "Latewarp.ViewToClipMatrix", proj);
    set_p(g.par, "Latewarp.PrevRenderedWorldToViewMatrix", was);
    set_p(g.par, "Latewarp.PrevRenderedViewToClipMatrix", proj);
    for (int i = 0; i < 3; i++) {
        char n[64];
        snprintf(n, sizeof n, "Latewarp.%s.Subrect.Base.X", part[i]);
        set_u(g.par, n, 0);
        snprintf(n, sizeof n, "Latewarp.%s.Subrect.Base.Y", part[i]);
        set_u(g.par, n, 0);
        snprintf(n, sizeof n, "Latewarp.%s.Subrect.Width", part[i]);
        set_u(g.par, n, w);
        snprintf(n, sizeof n, "Latewarp.%s.Subrect.Height", part[i]);
        set_u(g.par, n, h);
    }
    set_i(g.par, "Latewarp.DepthInverted", 0);
    set_i(g.par, "Latewarp.IsRenderedFrame", 0);
    set_u(g.par, "Latewarp.EvalFlags", 0);
    set_u(g.par, "Latewarp.UsePremultiplyUIAlpha", 0);
    set_u(g.par, "Latewarp.FrameID", ++g.id);
    fill(cb, s);
    vk_defer_flush(); /* NGX records into the command buffer itself */
    r = g_ngx.evaluate(cb, g.f, g.par, NULL);
    if (r != 1) return off("a frame failed", r);
    move(cb, g.out.img, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL);
    move(cb, s->img, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL); /* read by fill */
    vkCmdCopyImage(cb, g.out.img, VK_IMAGE_LAYOUT_GENERAL, s->img, VK_IMAGE_LAYOUT_GENERAL, 1,
                   &(VkImageCopy){.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                                  .srcOffset = {(i32)margin, (i32)margin, 0},
                                  .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                                  .extent = {s->w, s->h, 1}});
    if (g.runs++ == 0 || g.runs % 3600 == 0) {
        LOG("vulkan: Frame Warp turned %llu frames (%llu had nothing to turn), %.2f degrees at most\n",
            (unsigned long long)g.runs, (unsigned long long)g.idle, (double)(g.most * 57.29578f));
        g.most = 0;
    }
    return 1;
}
#else /* shortcut: Windows only, as dlss.c */
int vk_framewarp_wanted(void) { return 0; }
void vk_framewarp_start(int can) { (void)can; }
int vk_framewarp_on(void) { return 0; }
int vk_framewarp_run(VkCommandBuffer cb, const VkWarpScene* s) {
    (void)cb;
    (void)s;
    return 0;
}
#endif
