# Install of 2026-12-20, second: upscaling, DLSS, Reflex, Frame Warp, frame generation

Installed on the user's request ("install it"): `Bayo3_120.exe`, before `104bb6b3`, now `565a2de3` (`candidate.exe`: the working tree
on `f1dfaaa`, not committed, without the phase probe that `fg5.exe` has). The game code stays `fec4540c`. In the ini `fsr3=1` became
`upscaler=1` and `upscaler_mode=0`, the same picture as before; the new options are off. NVIDIA's signed DLLs were copied beside the
exe: `nvngx_dlss`, `nvngx_latewarp`, `nvngx_dlssg`, `sl.*`, `NvLowLatencyVk`. The unsigned `MFGUnlocker.dll` (`ae31d1d4`) followed on
the user's own request ("Copy the unlocker"); the runtime loads it only with `frame_generation` on. Delete it to undo that. Saves the same before and after (`saves-before.txt`).

Checked in the test copy with this exe, this game code and this ini, not by starting the installed game: into the save at the shop message, as installed
(`diagnostics/nvidia-20261220/inst-own`) and with DLSS Quality, Reflex and Frame Warp on (`inst-rtx`), `check.png`. With
`frame_generation=1` and the unlocker (`inst-fg`): it starts and is ready at 2x, but 600 shown of 600, as the test window is never in front
and frames are made only then. Generation itself was measured with `fg4.exe`.

Rollback: copy everything in `preserved-installed/` back into `output/Bayo3_120/` (the ini there also undoes settings changed since).
The NVIDIA DLLs can stay: the older runtime does not load them.
