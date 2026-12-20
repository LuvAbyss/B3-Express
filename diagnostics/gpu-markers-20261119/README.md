# GPU markers for a lost device (issue 16, 2026-11-19)

Issue 16 (RX 6750 XT, Ryzen 5 5600X3D): the GPU resets at two places in the prologue, when the monster lands on the
platform soon after Bayonetta takes control, and at the first heavy in New York. The log ends with
`FATAL: vulkan: the GPU device was lost (driver reset or crash)` at 138 s. The reporter sees a GPU usage spike just
before, which emulators don't have. The usual cause is a single draw or dispatch running longer than the driver's
watchdog allows (about 2 s on Windows). The test PC has the RTX 3080 now, so it can't be reproduced here, and the
log didn't say which work the GPU was doing.

## The change

- `SNX_GPU_MARKERS=1` (environment) enables `VK_AMD_buffer_marker` and `VK_EXT_device_fault` when the driver offers
  them (`gpu/vk/device.c`). The log says which: `vulkan: SNX_GPU_MARKERS: buffer markers on, device fault reports on`.
- The replay numbers each draw and dispatch (`gpu/vk/nvn_res.c` `mk_begin`, `mk_end`): the number is written into a
  host buffer at the top of the pipe as the work starts and at the bottom as it ends. A ring of 65,536 records keeps
  each number's frame, draw count and stages' SPIR-V hashes.
- On a lost device (`vk_device_lost_report`, from `vk_ok_` and the three submit sites in `cmd.c`, `compute.c`,
  `vic.c`), once: `gpu markers: ... started up to N and finished up to M`, then up to 16 `unfinished` lines from
  M + 1. Ends are written in order, so the first unfinished one is the work the GPU stood at. Then the driver's
  `vulkan: device fault:` description, faulting addresses and vendor codes.
- Without the variable a lost device logs a line saying to set it.

## Measured (RTX 3080, driver 621.24)

- The driver offers both extensions.
- Fight route with markers on (`bench-mk1.out`): 5,098 frames, 12 over 33 ms, 3 hitches, 1% low 47.6 / 22.7 FPS
  (median / worst window), exit 0, saves unchanged. That is the render-thread build's range without markers
  (`diagnostics/rt-20261117/README.md`: 10-13 over 33 ms, worst window 18.9-23.3). The heavy fight still had
  10.4-11.0 ms of its frame to spare at 60.
- The report, called once mid-run in a throwaway build (removed): "started up to 299904 and finished up to 299899",
  then the 5 unfinished draws, frame 1437, with their vertex and fragment hashes. The readback of the GPU's progress
  works; the lost-device path itself was not triggered.

## Not checked

- AMD, and a real lost device. The test build is `new/` (runtime `3fbe98b7`, 0.3.6 plus this, before formatting).
- Whether the hang is in our translated shader or the game's own heavy effect: that's what the reporter's log is for.
