# Install of 2026-11-23 (third): the chapter select eases in real time at 90

Installed into `output/Bayo3_120/` on the user's request ("Yes, install it"):

| File | Before (kept in `preserved-installed/`) | Now |
|---|---|---|
| `Bayo3_120.exe` | `a080b38e` (the sticks' keyboard prompts, `diagnostics/install-20261123b/`) | `dca7bb20`: the same plus `ease_hook` in `hle/scene60.c`, uncommitted |
| `Bayo3_120_code.dll` | `98e595ff` | `0ead2af0`: compiled by the launcher's own `build_code` with the 3 new hook points (`launcher/code-insnhooks.txt`, 106 lines), 50 s |
| `Bayo3_120.codemods` | `931bc185` | `9ec9d5db` |

`.abi`, `.patches` and `.hints` are unchanged (backed up anyway). The launcher reports the code ready (`module_ready`
true, `code_mods_changed` false), so Play doesn't compile again.

The install was not run here: runs never use the user's save. The same runtime ran the fight route in the test copy
`diagnostics/desktop-launch-20261028/isolated-cam/` (`docs/STATUS.md`, "90 FPS: the chapter select's ring and camera
ease in real time").

Rollback: copy the files in `preserved-installed/` back into `output/Bayo3_120/`, and remove the last three lines of
`launcher/code-insnhooks.txt` (`89241c8`, `8922ba8`, `862b404`) so the launcher's fingerprint matches the old code.
