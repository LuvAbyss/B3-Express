# FSR 3.1 step 1, test runs of 2026-12-20

Results: `docs/STATUS.md`, "FSR 3.1 as anti-aliasing, step 1". Headless runs of `isolated-cam`, never the user's install.

- `build_module.py`: compiles the isolated copy's game code with the working tree's hook points (69 s).
- `build.sh OUT.exe`: builds the runtime with the phase jump (`camera-rate-20261129/probe/probe.py`) patched in, takes it
  out again and puts the exe in `isolated-cam`. Build once more without it for a clean `scarletnx.exe`.
- `run.py LABEL PHASE FRAMES [--key=value ...]`: one run with a fresh copy of the preserved save.
  `SNX_MOUSE_LOOK_TEST=6,0` turns the camera, `SNX_NVN_PASSTIME=1` logs GPU time, `SHOTS=100` sets the frames between pictures.
- `before/`: the isolated copy's exe and game code from before these runs.
- `candidate.exe` (`6a32b481`): the clean build of the working tree.

## Step 2, object motion (same day)

Results: `docs/STATUS.md`, "FSR 3.1, step 2".

- The clean build of this step, `94761ada`, is replaced by step 3's. `movers-test.exe`: the same before formatting, with the
  phase jump, and `NOMOVE=1` in the environment leaves the objects out (`nomove.py`).
- `dump.py`, `dump.exe`: `DUMP_DIR` and `DUMP_AT=run` save 8 runs' colour and vectors; `warp.py`, `warp2.py` move each
  frame back by them and look for a better fit nearby.
- `vsinfo.py`, `patchall.c`, `val.py`: the vertex stages saved with `SNX_NVN_SPV_DUMP`, rewritten and through `spirv-val`.
- `detail.py`: detail kept in a run's pictures. `cost.py`: GPU time. `f256.png`: an attack with, without, and FSR off.
- The validation layer: `VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation`, `VK_LAYER_PATH=C:\VulkanSDK\1.4.363.0\Bin`.

## Step 3, sharpening (same day)

`candidate3.exe` (`104bb6b3`): the clean build with all three steps. `sharp.exe`: with the phase jump. `sharp.png`: FSR off,
`fsr_sharpness` 0.2 and 2.

## Upscaling and DLSS (same day)

Results: `docs/STATUS.md`, "Upscaling with FSR 3.1 and DLSS". `candidate4.exe`: the clean build. `up2.exe`: with the phase jump.

- Valid runs: `j*`, `m-*`, `n-*`, `final-*`. Runs `u-*`, `k-*`, `d-*`, `e-*` and `old-js*` are from before the tonemap's target was
  full size: their pictures and times say nothing about upscaling.
- `isolated-cam/Bayo3_120/nvngx_dlss.dll` is a local copy of the user's 310.9.16, for tests only.
