# Install of 2026-11-22: 90 FPS step 2, frame counters in play's time

Installed into `output/Bayo3_120/` on the user's request ("Yes, install it"):

| File | Before (kept in `preserved-installed/`) | Now |
|---|---|---|
| `Bayo3_120.exe` | `5556e5c7` (install of 2026-11-19: 0.3.6's slack) | `21f106c3`: `42a1396` plus the frame counters (`hle/scene60.c`, `runtime/rtapi.c`) and the uncommitted GPU markers and crash naming, uncommitted |
| `Bayo3_120_code.dll` | `f13c034c` | `b6efb54a`: compiled by the launcher's `build_code` (197.7 s) with `launcher/code-insnhooks.txt` (101 hook points) and `code-tablecalls.txt` without `8560058` |
| `Bayo3_120.abi`, `.codemods` | `ba795e9e`, `16b92051` | `53bc83ef` (`8` / `42a1396-dirty`), `1521d86f` (the fingerprint now counts the hook points) |
| `Bayo3_120.patches`, `.hints`, `.ini` | unchanged (`frame_rate=90`, `cutscene_fps=60`, `fps_limit=game`) | the same |

The launcher reports the code ready and its code mods unchanged, so the next Play doesn't compile. The install was
not run here: runs never use the user's save. The same runtime and hook list ran the fight route at 90 in the isolated
copy (`fc90-d`; `docs/STATUS.md`, "90 FPS, step 2").

Rollback: copy everything in `preserved-installed/` back into `output/Bayo3_120/`. The old code was built with the old
hook list and fingerprint, so put `launcher/code-insnhooks.txt`, `code-tablecalls.txt` and `bayonetta_launcher.py`
back as well (`git checkout`), or the launcher will compile again at the next Play.
