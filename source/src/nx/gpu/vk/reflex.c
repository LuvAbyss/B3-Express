/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright 2026 the ScarletNX contributors */
/* NVIDIA Reflex: the driver holds the game's thread as a frame of it starts, until the card can take that frame, so its
   input is read late and no frame queues behind another. The driver needs a sleep it may hold, and markers that say
   where each frame's simulation, submits and present are. The game has neither, so they stand around what the runtime
   knows of a frame, as VODKA's do (github.com/skuza-oss/vodka, crates/larp-gpu/src/reflex.rs, GPL-3.0-or-later):

   - the sleep and the simulation's start, where the game takes its next buffer (hle/services/vi.c, after present_pace:
     the game's own pace stays the runtime's, the driver only adds to it);
   - the simulation's end and the submits' start, at the first submit of the frame;
   - the submits' end in the renderer's show(), and the present's two around vkQueuePresentKHR.

   A frame's number is given at its start and travels with its buffer. The frame recorded now is the one after the
   frame last shown.

   With frame generation on, Streamline has Reflex too, and wants it through its own calls: the sleep and the markers go
   there then (framegen.c).

   No library: VK_NV_low_latency2 is in the display driver (GeForce 900 and newer) */
#include "nx/gpu/vk/reflex.h"
#include <stdlib.h>
#include "nx/gpu/vk/framegen.h"
#include "nx/runtime/options.h"
#include "nx/runtime/platform/log.h"
#include "nx/runtime/platform/plat.h"

#define REPORT 600 /* frames between the log's lines */
#define KEPT   64  /* starts kept */
static struct {
    int on;
    VkSemaphore sem; /* the sleep's */
    u64 slept;       /* the last sleep's value */
    u64 started;     /* atomic: the last number given */
    u64 shown;       /* atomic: the last frame shown */
    u64 submitted;   /* the frame whose first submit went */
    u64 presented, wait_ns, waits;
} g;
static u64 g_start_ns[KEPT];

int vk_reflex_stats(void) { /* with reflex=0 too: the markers alone, without the low latency mode */
    const char* e = getenv("SNX_REFLEX_STATS");
    return e && e[0] == '1';
}
int vk_reflex_wanted(void) { return (g_opt_reflex || vk_reflex_stats() || vk_framegen_on()) && !g_opt_headless; }
int vk_reflex_on(void) { return g.on && !vk_framegen_on(); }
u64 vk_reflex_recording(void) {
    u64 frame = g.shown + 1;
    return g.on && frame <= __atomic_load_n(&g.started, __ATOMIC_ACQUIRE) ? frame : 0;
}

static void stats_main(void* arg);
void vk_reflex_start(int can) {
    VkSemaphoreTypeCreateInfo ti = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,
                                    .semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE};
    VkSemaphoreCreateInfo si = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, .pNext = &ti};
    if (vk_framegen_on()) {
        g.on = 1;
        return;
    }
    if (!can)
        LOG("vulkan: Reflex is off: the card or its driver has no VK_NV_low_latency2\n");
    else
        g.on = VK_OK(vkCreateSemaphore(g_vk.dev, &si, NULL, &g.sem));
    if (g.on && vk_reflex_stats()) plat_thread(stats_main, NULL, 0);
}

void vk_reflex_swapchain(void) {
    VkLatencySleepModeInfoNV mode = {.sType = VK_STRUCTURE_TYPE_LATENCY_SLEEP_MODE_INFO_NV,
                                     .lowLatencyMode = g_opt_reflex != 0};
    VkResult r;
    if (!vk_reflex_on()) return;
    r = vkSetLatencySleepModeNV(g_vk.dev, g_vk.swapchain, &mode);
    if (r != VK_SUCCESS) {
        WARN("vulkan: Reflex is off: the driver refused it (%d)\n", (int)r);
        g.on = 0;
    } else
        LOG("vulkan: Reflex %s\n", g_opt_reflex ? "on" : "off, its times logged");
}

static void mark(u64 frame, VkLatencyMarkerNV m) {
    if (vk_framegen_on()) {
        vk_framegen_mark(frame, m);
        return;
    }
    VkSetLatencyMarkerInfoNV i = {
        .sType = VK_STRUCTURE_TYPE_SET_LATENCY_MARKER_INFO_NV, .presentID = frame, .marker = m};
    if (g_vk.swapchain) vkSetLatencyMarkerNV(g_vk.dev, g_vk.swapchain, &i);
}

u64 vk_reflex_frame_start(void) {
    u64 frame, value = 0, t0;
    if (!g.on) return 0;
    frame = g.started + 1;
    if (vk_framegen_on()) {
        t0 = plat_ns();
        vk_framegen_sleep(frame);
        g.wait_ns += plat_ns() - t0;
        g.waits++;
    }
    vk_queue_lock(); /* the swapchain stays */
    if (g_vk.swapchain && vk_reflex_on()) {
        VkLatencySleepInfoNV s = {
            .sType = VK_STRUCTURE_TYPE_LATENCY_SLEEP_INFO_NV, .signalSemaphore = g.sem, .value = g.slept + 1};
        if (vkLatencySleepNV(g_vk.dev, g_vk.swapchain, &s) == VK_SUCCESS) value = ++g.slept;
    }
    vk_queue_unlock();
    if (value) {
        VkSemaphoreWaitInfo w = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO,
                                 .semaphoreCount = 1,
                                 .pSemaphores = &g.sem,
                                 .pValues = &value};
        t0 = plat_ns();
        vkWaitSemaphores(g_vk.dev, &w, 100000000ull); /* a swapchain that goes meanwhile may never signal it */
        g.wait_ns += plat_ns() - t0;
        g.waits++;
    }
    g_start_ns[frame % KEPT] = plat_ns();
    __atomic_store_n(&g.started, frame, __ATOMIC_RELEASE);
    vk_queue_lock();
    mark(frame, VK_LATENCY_MARKER_SIMULATION_START_NV);
    vk_queue_unlock();
    return frame;
}

const void* vk_reflex_submit(void) {
    static VkLatencySubmissionPresentIdNV id = {.sType = VK_STRUCTURE_TYPE_LATENCY_SUBMISSION_PRESENT_ID_NV};
    u64 frame = vk_reflex_recording();
    if (!frame) return NULL;
    if (g.submitted < frame) {
        g.submitted = frame;
        vk_queue_lock();
        mark(frame, VK_LATENCY_MARKER_SIMULATION_END_NV);
        mark(frame, VK_LATENCY_MARKER_RENDERSUBMIT_START_NV);
        vk_queue_unlock();
    }
    id.presentID = frame;
    return vk_framegen_on() ? NULL : &id;
}

void vk_reflex_recorded(u64 frame) {
    if (!g.on || frame <= g.shown) return;
    g.shown = frame;
    vk_queue_lock();
    mark(frame, VK_LATENCY_MARKER_RENDERSUBMIT_END_NV);
    vk_queue_unlock();
}

void vk_reflex_present(u64 frame, VkPresentInfoKHR* pi) {
    static u64 id;
    static VkPresentIdKHR ids = {.sType = VK_STRUCTURE_TYPE_PRESENT_ID_KHR, .swapchainCount = 1, .pPresentIds = &id};
    if (!g.on || frame <= id) return; /* the numbers only rise */
    id = frame;
    if (!vk_framegen_on()) {
        ids.pNext = pi->pNext;
        pi->pNext = &ids;
    }
    mark(frame, VK_LATENCY_MARKER_PRESENT_START_NV);
}

/* SNX_REFLEX_STATS: each frame's time from its start to the display, by a thread that waits for it there. For tests: a
   swapchain that goes meanwhile isn't waited for */
static u64 g_on_screen; /* atomic: the last frame given to the display */
static void stats_main(void* arg) {
    static float ms[REPORT];
    u32 n = 0;
    (void)arg;
    for (u64 last = 0;;) {
        u64 frame = __atomic_load_n(&g_on_screen, __ATOMIC_ACQUIRE);
        if (frame == last) {
            plat_sleep_ns(200000);
            continue;
        }
        last = frame;
        if (vkWaitForPresentKHR(g_vk.dev, g_vk.swapchain, frame, 100000000ull) != VK_SUCCESS) continue;
        ms[n++] = (float)((double)(plat_ns() - g_start_ns[frame % KEPT]) / 1e6);
        if (n < REPORT) continue;
        float sum = 0, most = 0;
        for (u32 i = 0; i < n; i++) {
            sum += ms[i];
            if (ms[i] > most) most = ms[i];
        }
        LOG("vulkan: Reflex %s: from a frame's start to the display %.2f ms on average, %.1f at most\n",
            g_opt_reflex ? "on" : "off", (double)(sum / (float)n), (double)most);
        n = 0;
    }
}

void vk_reflex_presented(u64 frame) {
    if (!g.on || !frame) return;
    mark(frame, VK_LATENCY_MARKER_PRESENT_END_NV);
    __atomic_store_n(&g_on_screen, frame, __ATOMIC_RELEASE);
    if (++g.presented % REPORT) return;
    LOG("vulkan: Reflex: the driver held a frame's start %.2f ms on average\n",
        g.waits ? (double)g.wait_ns / (double)g.waits / 1e6 : 0.0);
    g.wait_ns = g.waits = 0;
}
