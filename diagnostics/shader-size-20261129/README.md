# Smaller shaders (2026-11-29)

The change and its numbers are in `docs/STATUS.md` ("Smaller shaders"). What is here:

- `trall.c`, `build.sh TREE OUT`: the offline translator. It translates every program of a folder as the preparation
  does and prints words, hashes and the fades found.
- `validate.sh DIR [every]`: `spirv-val` over a folder of modules.
- `same.py BEFORE AFTER [trials] [limit]`: runs each module of two folders on the same random inputs and compares the
  outputs, discards and memory writes. It found the fault in `reg_flushed_at`.
- `prep.sh LABEL EXE SALT`: one cold preparation pass of the test copy. Runs `ss-*` in `diagnostics/issue18-20261126`.
- `codelen.py`, `sheet2.py`: the corpus's code lengths against drawn stages; two runs' pictures side by side.
- `candidate.exe` (local only): the build to play-test.
