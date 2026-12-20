# Install of 2026-11-28: the clouds of erasure as one lane, and the object fade in stages with flow

Installed into `output/Bayo3_120/` on the user's request ("Install it"):

| File | Before (kept in `preserved-installed/`) | Now |
|---|---|---|
| `Bayo3_120.exe` | `792e79f2` (`diagnostics/install-20261123d/`) | `612c2fca`: tree `0f1898f` plus the uncommitted `spirv_translate.c` `lone_lane` (issue 18, the cloud tessellation stages), `dither.c` (fade in stages with flow) and the `nvn_res.c` preparation dump line |

The game code (`Bayo3_120_code.dll` `7a90b4f2`, `.abi`, `.codemods`, `.patches`) is unchanged and the same as in the
test copy. `.hints` was backed up as well (the runtime rewrites it).

Not run here: runs never use the user's save. The same exe booted in the test copy
`diagnostics/desktop-launch-20261028/isolated-cam/` (run `diagnostics/issue18-20261126/install-check`: exit 0, no crash
lines, saves unchanged). The fog itself has not been seen in chapter 3.

The changed stages get new pipelines on first use (a short build, once).

Rollback: copy `preserved-installed/Bayo3_120.exe` (and `.hints`) back into `output/Bayo3_120/`.
