# Install of 2026-11-28 (second): tessellated draws get the game's mode

Installed into `output/Bayo3_120/` on the user's request ("Install it"):

| File | Before (kept in `preserved-installed/`) | Now |
|---|---|---|
| `Bayo3_120.exe` | `612c2fca` (`diagnostics/install-20261128/`) | `f1162087`: `612c2fca`'s tree plus `cmdlist.c` `prog_tess` (issue 18: an evaluation stage's domain, spacing and output read from the program's control section at 0x738) |

The game code (`Bayo3_120_code.dll` `7a90b4f2`) is unchanged. `.hints` was backed up as well (the runtime rewrites it).

Checked before installing: a 60 s headless run in the test copy (`diagnostics/issue18-20261126/tessmode2`, build
`5f75c7d1`, the same code but one line's whitespace) logged the game's mode, `GL_TRIANGLES`, `GL_EQUAL`, not points,
`GL_CCW` (register value `0x201`), exited 0, saves unchanged. No tessellated draw was seen: the clouds of erasure in
chapter 3 are the test. If they vanish instead of dotting, the triangle winding is the wrong way round.

Played by the user in chapter 3 the same day: the fog is fixed ("the bug is fix").

The evaluation stages get new pipelines on first use (a short build, once).

Rollback: copy `preserved-installed/Bayo3_120.exe` (and `.hints`) back into `output/Bayo3_120/`.
