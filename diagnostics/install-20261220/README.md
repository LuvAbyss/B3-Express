# Install of 2026-12-20: FSR 3.1 (steps 1 to 3)

Installed on the user's request ("Install it"): `Bayo3_120.exe`, before `13250e57`, now `104bb6b3` (`candidate.exe`: the working
tree on `f1dfaaa`, not committed). The game code was compiled again with the new hook points (`install.py`, 70 s), before
`7a90b4f2`, now `fec4540c`. `fsr3=1` was added to `Bayo3_120.ini`. Saves the same before and after (`saves-before.txt`).

Checked in the test copy, not by starting the installed game: this exe and this code to the title, and this code with the
phase jump build (`sharp.exe`) in chapter 3.

Turn FSR off: `fsr3=0` in the ini. Rollback: copy everything in `preserved-installed/` back into `output/Bayo3_120/`
(the exe and the game code go together; the ini there also undoes settings changed since).
