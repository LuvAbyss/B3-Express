# Install of 2026-11-23 (fourth): the chapter select's snap counts play's time at 90

Installed into `output/Bayo3_120/` on the user's request ("Yes, install it"):

| File | Before (kept in `preserved-installed/`) | Now |
|---|---|---|
| `Bayo3_120.exe` | `dca7bb20` (the easing, `diagnostics/install-20261123c/`) | `792e79f2`: the same plus the 68th frame counter (`main+0x9202bc`, `k_counters` in `hle/scene60.c`), uncommitted |
| `Bayo3_120_code.dll` | `0ead2af0` | `7a90b4f2`: compiled by the launcher's own `build_code` with the new hook point (`launcher/code-insnhooks.txt`, 107 lines), 23 s |
| `Bayo3_120.codemods` | `9ec9d5db` | `8dd4c43f` |

`.abi`, `.patches` and `.hints` are unchanged (backed up anyway). The launcher reports the code ready (`module_ready`
true, `code_mods_changed` false), so Play doesn't compile again.

The install was not run here: runs never use the user's save. The same runtime ran the fight route in the test copy
`diagnostics/desktop-launch-20261028/isolated-cam/` (run `snap90-c`: "68 of 68 frame counters", exit 0, saves
unchanged; `docs/STATUS.md`, "90 FPS: the chapter select's ring and camera ease in real time").

Rollback: copy the files in `preserved-installed/` back into `output/Bayo3_120/`, and remove the last line of
`launcher/code-insnhooks.txt` (`89252bc`), keeping the file's bytes as they were (lines joined by LF, a final CRLF),
since the launcher's fingerprint hashes the file's bytes.
