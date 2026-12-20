# B3-Express launcher

Start it with `B3-Express.exe`, a small starter (`exe/b3express.c`, built with its icon by `exe/build.py`) that runs `web_launcher.py` with the Python in `launcher/python`, so nothing needs installing. `Launch-Bayonetta3.cmd` does the same from a repository checkout.

The window is `ui/index.html`, shown by Microsoft Edge WebView2 (part of Windows 11, and of Windows 10 with a current
Edge) through pywebview; `web_launcher.py` holds what its buttons call, and `bayonetta_launcher.py` the logic. On a PC
without WebView2 the old window opens instead, with the same logic.

- **Play:** one button that always does the next step: Install, then Prepare shaders (once for a graphics card and
  driver, about 3 minutes, the game sits at its title meanwhile), then Play. Progress with time left while it works,
  and the last session's average FPS, 1% low and frame time.
- **Graphics:** window size and quality, the upscaler (FSR 3.1 or DLSS), its quality and the sharpening, NVIDIA Reflex, Frame Warp and frame generation (one button downloads what it needs from NVIDIA's and MFGUnlocker's GitHub releases), fullscreen, muting, aspect ratio and HUD position, shadows, texture
  filtering, texture detail, highest model detail, film grain, object fade.
- **Controls:** the controller's button prompts, A/B swap, dead zone and vibration, and the keyboard and mouse: the
  mouse as the camera with its sensitivity, and the keys and mouse buttons of every control, changed by clicking one
  and pressing the new key. Both pages save the game's `Bayo3_120.ini`, which its own menu also uses, every comment
  kept. The first version of that file stays beside it as `Bayo3_120.ini.before-launcher`.
- **Saves:** back up the game's save folder to `backups/`, and restore one (the current save is backed up first).
- **Mods:** add a mod from its folder or its `.zip` (yuzu's and Ryujinx's `<name>/romfs/` layout, Atmosphère's
  `atmosphere/contents/<title>/romfs/`, or a bare `romfs` folder), turn mods on and off, set their order (a lower one
  wins where two change the same file), remove one. Each shows how many game files it replaces and adds, files a
  later mod covers, and files whose names differ from the game's only in capitals (the game won't read those). Mods
  are copied into `Bayo3_120_data/mods/`, and `mods/mods.txt` lists the ones on. The game reads it at start (from
  runtime build m1 on, the page says when the installed game is older). Code patches work from build m2 on: `.ips`
  (IPS, IPS32) and `.pchtxt` (IPSwitch) files for v1.2.0 in a mod's `exefs/`, or Atmosphère's
  `exefs_patches/<name>/`. They are compiled into the game code, so turning one on or off makes the next Play
  compile again (the blocks the patches change, up to about 3 minutes). `Bayo3_120.codemods` records what the code was built with, and the game itself
  refuses code built with other patches (`Bayo3_120.patches`). Cheats work in Atmosphère's format: a mod's
  `cheats/<build id>.txt` (or `atmosphere/contents/<title>/cheats/` in a download), each cheat ticked on its own under
  the mod (all start off, saved in `cheats/enabled.txt`). The game runs the ones on every frame; the writes into
  game code they always make are compiled in, so changing which cheats are on compiles again too. The bug report names the
  mods on.
- **Help:** a bug report zip in `reports/` (the game's log, the settings, the graphics card; no game files, no saves),
  the GitHub issues page, preparing shaders again, and updates. The launcher asks GitHub for the latest release when
  it starts. **Update now** downloads that release's `-windows-x64.zip` into `update/`, checks its size and SHA-256
  against GitHub's record, and unpacks it. Then the launcher closes, `update/apply.cmd` copies the new files over the
  old ones (robocopy, its log in `logs/update.log`) and starts `B3-Express.exe` again. Files only the player has
  stay: the game's files, saves, settings, mods, backups, the shader cache. The compiled code's stamp
  (`Bayo3_120.abi`) is removed, so the next Play compiles the game code again for the new program, in seconds: each compiled block is kept in
  `code_cache/` by its code, and only blocks that changed are compiled again. If a file can't
  be replaced, the release page opens instead. The old window only links to the release page.

**RecompLauncher.** `recomplauncher.json` (at the repository's root, copied beside `B3-Express.exe` in every package by
`make-release.py`) lets [RecompLauncher](https://recomplauncher.com) install, set up and start the game with no
window of ours. Its setup step is `B3-Express.exe --prepare --game=<folder>`: Install's checks, copy and compile,
printed as `progress <0-1> <text>` lines, a wrong folder as `wrong-input game <reason>`, and `progress 1 Already
built` when the code was compiled for this package's `VERSION` (`Bayo3_120.built`). Its Play is
`B3-Express.exe --play`: the game as Play starts it, the player's launch options after ours, its exit code passed
back. With any argument the starter runs `python.exe` with this program's output and waits; with none, the window as
before. When `RECOMPLAUNCHER=1` the update check says RecompLauncher keeps it up to date and nothing downloads.

Install needs your own extracted dump, a folder holding `exefs` and `romfs` with the 1.2.0 update applied. It checks
the version against `game-files.txt` before copying anything, copies the files in, then compiles the game code on
this PC, about 3 minutes. Your folder stays as it was. The launcher doesn't extract dumps and never needs keys.

The game's folder is `output/Bayo3_120`, or `Bayo3_120` beside this folder in a package. `B3_GAME_DIR` picks another one, which is how the tests stay off your real install.

## Tests

`test_launcher.py` checks the logic on made-up data. `diagnostics/launcher-install-20261101/` has the real Install tests and results. `test_launcher_live.py <test game folder> <picture folder>` drives the old window against a test copy of the game, and refuses `output/`. `diagnostics/release-0.1/test-fresh.py ... --web` runs a new player's Install through the new window's logic.

## Not done

There is no packaged single `.exe` yet, and the portable package doesn't contain this launcher yet. `code-hints.txt` lists addresses only, code that past runs found and the compiler can't, for version 1.2.0.

The old window's look and a few helper methods are adapted from the Bloodborne launcher; the new window's packages and fonts are listed in `ATTRIBUTION.md`.
