# Install of 2026-11-29: smaller shaders and less CPU time a draw

Installed into `output/Bayo3_120/` on the user's request ("Yes, install it"):

| File | Before (kept in `preserved-installed/`) | Now |
|---|---|---|
| `Bayo3_120.exe` | `f1162087` (`diagnostics/install-20261128b/`) | `68128398`, `diagnostics/draw-cost-20261129/candidate.exe`: the smaller shaders (port of ScarletNX `250fde5791` with two fixes) and the cuts in recording |

The game code (`Bayo3_120_code.dll` `7a90b4f2`) and the settings are unchanged. `shader_cache/`, `.hints` and `.ini`
were backed up as well, since the first start rewrites the cache.

The stages are new, so the preparation of the build before counts as stale and runs again once.

Checked before installing, all on the test copy: see STATUS, "Less CPU time a draw" and "Smaller shaders". Not played by
hand at that point. To look at: chapter 3 (frame rate, the clouds of erasure), chapter 14 (the Kraken's goo), objects
fading near the camera.

Rollback: copy `preserved-installed/Bayo3_120.exe` and `.hints` back into `output/Bayo3_120/`, and replace its
`shader_cache/` with `preserved-installed/shader_cache/` (no preparation needed then). `Bayo3_120.ini` is the copy of
the settings of that moment, not needed for a rollback.
