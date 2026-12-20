# Install of 2026-12-05: the log names the stage areas and cutscenes loaded

Installed on the user's request ("Install it"): `Bayo3_120.exe`, before `6922f317`, now the build of the 0.4.2 source
(`c92a9a6`) plus `pkz_note` in `source/src/nx/hle/filesystem/fs.c` (`candidate.exe`). Each stage area or cutscene the
game loads logs a `stage: st9/z9a00` line. Game code, settings and shaders are unchanged.

Rollback: copy `preserved-installed/Bayo3_120.exe` back into `output/Bayo3_120/`.
