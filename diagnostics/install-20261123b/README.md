# Install of 2026-11-23 (second): keyboard prompts for the sticks and the D-pad

Installed into `output/Bayo3_120/` on the user's request ("Yes, install it"):

| File | Before (kept in `preserved-installed/`) | Now |
|---|---|---|
| `Bayo3_120.exe` | `f7cdc4bf` (install of earlier the same day: the mouse camera, `diagnostics/install-20261123/`) | `a080b38e`: the same plus the sticks' and D-pad's keyboard prompts (`gpu/vk/prompts.c`, `prompt_art.h`, `backend_kbm_mouse_camera` in `sdl3.c`), uncommitted |

`Bayo3_120_code.dll` (`98e595ff`) and the other files are unchanged: no hook point changed. The launcher reports the
code ready (`module_ready` true, `code_mods_changed` false).

The install was not run here: runs never use the user's save. The same runtime ran in the test copy
`diagnostics/desktop-launch-20261028/isolated-cam/` (`docs/STATUS.md`, "Keyboard prompts for the sticks and the
D-pad").

Rollback: copy `preserved-installed/Bayo3_120.exe` back into `output/Bayo3_120/`.
