# The game builds a frame while the one before is recorded (2026-11-30)

`candidate.exe` (`6922f317`). See STATUS for the mechanism and the numbers. `SNX_NVN_OVERLAP=0` turns it off. Runs `ov*`, `hz*`, `tl*`
and `e*` are in `diagnostics/issue18-20261126/`. `probe/` holds the throwaway patches: `tl.py` and `mktl2.py` (a timeline of
submits, fences, polls and releases), `hz.py` (what a frame reads, hashed, and compared at the next submit).
