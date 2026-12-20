# Third install of 2026-11-29: commands recorded on their own thread

Installed into `output/Bayo3_120/` on the user's request ("Yes"):

| File | Before (kept in `preserved-installed/`) | Now |
|---|---|---|
| `Bayo3_120.exe` | `eb6e7243` (`diagnostics/install-20261129b/`) | `eefe3eed`, `diagnostics/record-thread-20261129/candidate.exe` |

Game code, settings and shaders are unchanged. Not played by hand at that point. To look at: chapter 3's gate, chapter 4's
boss, any flicker or missing objects. `SNX_VK_DEFER=0` turns the thread off.

Rollback: copy `preserved-installed/Bayo3_120.exe` back into `output/Bayo3_120/`.
