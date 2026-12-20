# Install of 2026-11-23: the mouse turns the play camera itself

Installed into `output/Bayo3_120/` on the user's request ("Yes, install it"):

| File | Before (kept in `preserved-installed/`) | Now |
|---|---|---|
| `Bayo3_120.exe` | `84a5241e` (install of 2026-11-22: 90 FPS step 2 and the in-game preparation screen, `diagnostics/install-20261122b/`) | `f7cdc4bf`: the same plus `hle/mouse_look.c` and `backend_mouse_look` in `sdl3.c`, uncommitted |
| `Bayo3_120_code.dll` | `b6efb54a` | `98e595ff`: compiled by the launcher's own `build_code` with the 2 new hook points (`launcher/code-insnhooks.txt`, 103 lines) |
| `Bayo3_120.codemods` | `1521d86f` | `931bc185` |

The launcher reports the code ready (`module_ready` true, `code_mods_changed` false), so Play doesn't compile again.
Shaders are unchanged: the user deleted `shader_cache/prepared.txt` on 2026-11-22, so the in-game preparation screen
still shows once at the next Play.

The install was not run here: runs never use the user's save. The same runtime ran the fight route in the test copy
`diagnostics/desktop-launch-20261028/isolated-cam/` with `SNX_MOUSE_LOOK_TEST` (`docs/STATUS.md`, "The mouse turns
the play camera itself").

Rollback: copy the files in `preserved-installed/` back into `output/Bayo3_120/`, and remove the last two lines of
`launcher/code-insnhooks.txt` (`8641830`, `8641840`) so the launcher's fingerprint matches the old code.
