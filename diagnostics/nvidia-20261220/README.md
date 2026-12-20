# NVIDIA Reflex, Frame Warp and frame generation, 2026-12-20

- `fg5.exe` (`e3516912`): the candidate with the phase probe (the installed exe, `../install-20261220b/candidate.exe`, is without it), also the exe in `isolated-cam`. Options `reflex=1`, `frame_warp=1`,
  `frame_generation=1` to `5`. `fg4.exe`: the same with `dbgfocus.py`, which generates without the window in front. `warp3.exe`: before frame generation.
- `probe.c`, `probe/`: what NGX makes on this card under Vulkan. `probe/` and `isolated-cam` hold copies of NVIDIA's DLLs: never commit them.
- `run.py LABEL PHASE FRAMES [--key=value]`: one windowed run. `build.sh OUT.exe [dbgwarp]`: with `dbgwarp` the log has each frame's foretold
  and made turn, and `DBG4=1` warps every fourth frame only. `SNX_REFLEX_STATS=1`: times to the display. `held.py`: the waits in a
  `SNX_PRESENT_TIMES` file. `shift.py DIR FIRST LAST`: how far the background moved between shots. `cost.py`: GPU time.
- Runs: `gb-0`, `gb-1` GPU-bound without and with Reflex; `t2-0`, `t2-1` 60 FPS; `w-yaw`, `w2-pitch` the foretold turns; `w2-pic`, `w3-pic` the
  picture without and with the margin; `cost-fw*`; `valid` the validation layer; `dlss` both with DLSS at 90.
- Frame generation: `slprobe.cpp`, `slbuild.sh` the standalone Streamline probe (`UNLOCK=MFGUnlocker.dll TOP=1 HIDE=1 ./slprobe.exe 3 200`, `TOP` keeps
  its window uncovered, `HIDE` hides `VK_NV_present_metering`). `grab.py` pictures, `resize.py` the window's size in a run. `q-*`, `r-6x`, `r-size` the fixed
  build; `m-*`, `n-4x`, `o-*` before the fix; `g-hud`, `g-menu`, `g-only` generated frames alone.
- `probe/` and `isolated-cam` also hold Streamline's DLLs and the unsigned `MFGUnlocker.dll`: never commit them.
