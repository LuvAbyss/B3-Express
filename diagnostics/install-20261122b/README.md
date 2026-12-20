# Install of 2026-11-22 (second): shader preparation in the game, before the title

Installed into `output/Bayo3_120/` on the user's request ("Yes, install it"):

| File | Before (kept in `preserved-installed/`) | Now |
|---|---|---|
| `Bayo3_120.exe` | `21f106c3` (install of earlier the same day: 90 FPS step 2, `diagnostics/install-20261122/`) | `84a5241e`: the same plus the preparation screen (`nvn_res.c`, `gpu/vk/ui.c`, `runtime/platform/ui.c`, `sdl3.c`), uncommitted |

`Bayo3_120_code.dll` (`b6efb54a`), `.abi`, `.codemods`, `.patches`, `.hints` and `.ini` are unchanged: the runtime has
the same ABI and the hook list is the same. The launcher reports the code ready, and Play now starts the game without
its own Prepare step (`can_prepare` is false for a game with `SNX_NVN_PREP_SCREEN`).

The install's `shader_cache/prepared.txt` already names this driver (`9b48c000 7`: the user ran Prepare shaders after
the driver update), so the screen won't show on the next Play by itself. Deleting that file shows it once: the
stages are in `prepared_9b48c000_7.bin`, so it should end about 5 s after the game hands over its stages.

The install was not run here: runs never use the user's save. The same exe ran from boot in the isolated copy with an
empty shader cache (`prepscreen-a`, `prepscreen-b`; `docs/STATUS.md`, "Shader preparation in the game").

Rollback: copy `preserved-installed/Bayo3_120.exe` back, and `git checkout launcher/bayonetta_launcher.py` for the
launcher's Prepare step.
