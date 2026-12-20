"""Logic the launcher can get wrong without showing it: test_launcher.py. Runs on made-up data only, in a temporary folder."""
import os, sys, tempfile
from pathlib import Path
sys.path.insert(0, r'D:\Project-B3PC\B3-PC-Port-Portable\launcher')
os.environ['B3_GAME_DIR'] = tempfile.mkdtemp()
import bayonetta_launcher as L

INI = '; comment one\r\n[Display]\r\nfullscreen=0\r\n; about resolution\r\n[Graphics]\r\nresolution=1.6\r\nshadows=1\r\n'
t = L.ini_set(INI, 'resolution', '1.2', 'docked')
assert 'resolution=1.2\r\n' in t and '; about resolution\r\n' in t and t.count('resolution=') == 1
t = L.ini_set(t, 'fsr', '1.2', 'resolution')
assert 'resolution=1.2\r\nfsr=1.2\r\nshadows=1\r\n' in t, repr(t)
t2 = L.ini_set(t, 'fsr', '0', 'resolution')
assert t2.count('fsr=') == 1 and 'fsr=0\r\n' in t2
t3 = L.ini_set('a=1\nb=2\n', 'c', '3', 'a')
assert t3 == 'a=1\nc=3\nb=2\n', repr(t3)
assert L.ini_get(INI, 'resolution') == '1.6' and L.ini_get(INI, 'missing', 'x') == 'x'
try:
    L.ini_set('a=1\n', 'c', '3', 'nothere')
    raise SystemExit('a missing anchor must fail')
except ValueError:
    pass
# a key that only ends the same must not match
assert L.ini_get('xresolution=9\nresolution=2\n', 'resolution') == '2'
assert L.ini_set('xfsr=9\nfsr=1\n', 'fsr', '5', 'x') == 'xfsr=9\nfsr=5\n'

assert L.scale_settings(1.6, 1.0) == (1.6, 1.6)
assert L.scale_settings(1.2, 1.0) == (1.2, 1.2)
assert L.scale_settings(1.0, 1.0) == (1.0, 0)
assert L.scale_settings(1.2, 1.25) == (1.2, 0)
assert L.scale_settings(1.6, 1.25) == (1.6, 1.28)
assert L.scale_settings(1.6, None) == (1.6, 0)
assert L.quality_of(1.6, 1.6) == 'Smooth 60'
assert L.quality_of(1.6, 1.28) == 'Balanced'
assert L.quality_of(1.6, 0) == 'Sharp'
assert L.quality_of(1.0, 0) == 'Smooth 60'
assert L.quality_of(1.6, 2.0) == 'Custom'
for name, value in L.SCREENS:  # what is saved reads back as the same choice
    for q, scene in L.QUALITY:
        r, f = L.scale_settings(value, scene)
        assert L.screen_of(r) == name
        got = L.quality_of(r, f)
        assert got == q or value <= 1.25, (name, q, got)  # up to 1080p some choices are the same picture
assert L.screen_of(1.777).startswith('Custom')
assert L.best_screen(1920, 1080) == '1920 x 1080' and L.best_screen(2560, 1440) == '2560 x 1440'
assert L.best_screen(1366, 768) == '1600 x 900' and L.best_screen(3840, 2160) == '3840 x 2160'

folder = Path(os.environ['B3_GAME_DIR'])
log = folder / 'a.log'
log.write_text("[ 300.00] nvn-live: pace, a frame on average: before the first window 1 ms, windows 1 (vk_lock 0), after the last 1; held by the pacer 1; frames over 33.4 ms 6 of 600; schedule restarts 0; GPU busy at the first window 0\n"
               "[ 300.10] nvn-live: 600 frames: draws 1, drawn 1;\n[ 300.20] nvn-live: recording 1 ms a frame; worst frame 190.5 ms, over 50 ms 1;\n[ 360.00] Exit.\n")
s = L.session_summary(log)
assert s['over33'] == 1 and s['worst_ms'] == 190.5 and s['frames'] == 600 and abs(s['minutes'] - 6) < .01, s
assert 'Longest hitch: 190 ms' in L.summary_text(s) or 'Longest hitch: 191 ms' in L.summary_text(s)
log.write_text('nothing useful')
assert L.session_summary(log) is None and L.session_summary(folder / 'none.log') is None
assert 'No session' in L.summary_text(None)

cache = folder / 'shader_cache'
cache.mkdir(exist_ok=True)
assert not L.shaders_ready(cache, True)
(cache / 'gpu.txt').write_text('9b404000 1\n')
assert not L.shaders_ready(cache, True)
(cache / 'prepared.txt').write_text('9b404000 1\n')
assert L.shaders_ready(cache, True) and not L.shaders_ready(cache, False)
(cache / 'gpu.txt').write_text('9c000000 1\n')
assert not L.shaders_ready(cache, True)
assert L.prepare_progress(cache) is None
(cache / 'prepare_progress.txt').write_text('25 75\n')
assert L.prepare_progress(cache) == (25, 75)
assert L.scaled_mode('resolution=1.6\nfsr=0\n') and not L.scaled_mode('resolution=1\nfsr=0\n')
assert L.scaled_mode('resolution=1.2\nfsr=1.2\n') and L.scaled_mode('resolution=1\nfsr=1.2\n')

assert L.build_jobs(16) == 16 and L.build_jobs(2) == 2 and L.build_jobs(1) == 1 and L.build_jobs(None) == 1
assert L.block_progress('  compiled block 12/83: code_000, 0x8000000-0x805E000, 488 functions (47.1 s)') == (12, 83)
assert L.block_progress('Copying RomFS...') is None
assert L.block_progress('  compiled block 3/83: code_002, 0x80B69F0-0x810E844, 318 functions (cached)') == (3, 83)
cmd = L.build_command('rt.exe', 'in', 'out', 'repo', 14)  # the cache outlives the work folder each compile clears
assert cmd[cmd.index('--cache') + 1] == str(L.GAME / 'code_cache') and L.WORK not in L.GAME.joinpath('code_cache').parents
a, b = folder / 'a.hints', folder / 'b.hints'
a.write_text('80016D0\n800138c\n\nnot-hex\n')
b.write_text('800138c\n9326220\n')
assert L.merged_hints(a, b, folder / 'none') == ['80016d0', '800138c', '9326220']
seed = L.merged_hints(L.SEED_HINTS)
assert len(seed) >= 351 and all(int(x, 16) % 4 == 0 for x in seed)  # the compiler drops an unaligned one


# the build, with a stand-in for the compiler: a fresh folder of its own, as the module's paths are fixed at import
class Fake:
    """What Popen gives build_code. Writes what the compiler would, or fails"""
    def __init__(self, args, fail):
        self.stdout = iter(['Recompiling\n', '  compiled block 1/2: x\n', '  compiled block 2/2: y\n'])
        self.args, self.fail = args, fail

    def wait(self):
        out = Path(self.args[self.args.index('--outdir') + 1]) / L.NAME
        self.__class__.hints = (out / (L.NAME + '.hints')).read_text().split()
        self.__class__.beside = sorted(p.name for p in Path(self.args[0]).parent.iterdir())
        self.__class__.env_portable = 'SNX_RECOMPILE_PORTABLE' in self.env
        if self.fail:
            return 3
        (out / L.CODE.name).write_text('new code')
        (out / L.STAMP.name).write_text('8\n')
        return 0


def fake_popen(fail):
    def make(args, **kw):
        Fake.env = kw['env']
        return Fake(args, fail)
    return make


L.LOGS = folder / 'logs'
(L.DATA / 'exefs').mkdir(parents=True)
(L.DATA / 'exefs' / 'main').write_text('x')
(L.DATA / 'romfs').mkdir()
(L.DATA / 'romfs' / 'big').write_text('x')
(folder / (L.NAME + '.exe')).write_text('exe')
(folder / 'libLLVM-23.dll').write_text('dll')
L.CODE.write_text('old code')  # beside the runtime it would be copied over the new one
(folder / (L.NAME + '.hints')).write_text('abc0\n')
os.environ['SNX_RECOMPILE_PORTABLE'] = '1'
assert not L.module_ready()  # no stamp: a stopped build doesn't count
real = L.subprocess.Popen
seen = []
try:
    L.subprocess.Popen = fake_popen(True)
    problem = L.build_code(seen.append)
    assert problem and 'code 3' in problem and L.CODE.read_text() == 'old code' and not L.STAMP.exists(), problem
    L.subprocess.Popen = fake_popen(False)
    seen.clear()
    assert L.build_code(seen.append) is None
finally:
    L.subprocess.Popen = real
    del os.environ['SNX_RECOMPILE_PORTABLE']
assert seen == [(1, 2), (2, 2)] and L.module_ready() and L.CODE.read_text() == 'new code' and not L.WORK.exists()
assert Fake.beside == ['libLLVM-23.dll', 'scarletnx.exe'] and not Fake.env_portable, (Fake.beside, Fake.env_portable)
assert Fake.hints[:len(seed)] == seed and Fake.hints[-1] == 'abc0'
assert (L.LOGS / 'build-code.log').read_text().startswith('Recompiling')

source = folder / 'extracted'
(source / 'exefs').mkdir(parents=True)
(source / 'exefs' / 'main').write_text('x')
(source / 'romfs' / 'a').mkdir(parents=True)
(source / 'romfs' / 'a' / 'f').write_text('yy')
assert L.has_game(source) and not L.has_game(folder)
(L.DATA / 'exefs' / 'main').unlink()
(L.DATA / 'exefs').rmdir()
(L.DATA / 'romfs' / 'big').unlink()
(L.DATA / 'romfs').rmdir()
percents = []
L.copy_game(source, percents.append)
assert percents[-1] == 100 and (L.DATA / 'romfs' / 'a' / 'f').read_text() == 'yy' and L.installed()
assert not (folder / '_copy').exists() and (source / 'exefs' / 'main').is_file()  # the player's folder stays
(L.DATA / 'romfs' / 'big').write_text('x')

L.ROOT = folder
assert L.version_problem() is None  # no list: only the folders can be checked
digest = L.hashlib.sha256(b'x').hexdigest()
(folder / 'game-files.txt').write_text(f'1 {digest} exefs/main\n1 {digest} romfs/big\n')
assert L.version_problem() is None
(L.DATA / 'exefs' / 'main').write_text('y')
assert 'Different: exefs/main' in L.version_problem()
(L.DATA / 'romfs' / 'big').unlink()
assert 'Missing: romfs/big' in L.version_problem()

# what the review found
L.ROOT = folder / 'no-list'
err = L.shutil.Error([('a', 'b', 'first reason'), ('c', 'd', 'second')])
assert L.error_text(err) == 'first reason' and L.error_text(OSError('plain')) == 'plain'

L.shutil.rmtree(L.DATA / 'exefs')
L.shutil.rmtree(L.DATA / 'romfs')
locked = source / 'exefs' / 'main'
os.chmod(locked, 0o444)  # a read-only dump: the attribute must not come along
L.copy_game(source, lambda p: None)
os.chmod(locked, 0o666)
assert os.access(L.DATA / 'exefs' / 'main', os.W_OK)

L.shutil.rmtree(L.DATA / 'exefs')
L.shutil.rmtree(L.DATA / 'romfs')
real_replace = os.replace


def refuse_romfs(a, b):
    if Path(a).name == 'romfs':
        raise PermissionError('held by a scanner')
    real_replace(a, b)


os.replace = refuse_romfs
try:
    L.copy_game(source, lambda p: None)
    raise SystemExit('the refused move must fail')
except PermissionError:
    pass
finally:
    os.replace = real_replace
assert not (L.DATA / 'exefs').exists() and not (L.DATA / 'romfs').exists()  # never half a game
L.shutil.rmtree(folder / '_copy')
L.copy_game(source, lambda p: None)
assert L.installed()


class Page:
    events = L.queue.Queue()
    builder = 'old'


real_build = L.build_code


def raises(*_):
    raise ValueError('something unforeseen')


L.build_code = raises
L.Launcher.build_run(Page)
L.build_code = real_build
kinds = []
while not Page.events.empty():
    kinds.append(Page.events.get())
assert kinds[-1][0] == 'installed' and 'something unforeseen' in kinds[-1][1] and Page.builder is None, kinds

# a compile whose work folder can't be removed afterwards is still a finished game
L.subprocess.Popen = fake_popen(False)
real_rmtree = L.shutil.rmtree


def stubborn(path, ignore_errors=False):
    if ignore_errors:
        return
    if Path(path).exists():
        raise PermissionError('locked')


try:
    L.shutil.rmtree = stubborn
    assert L.build_code(lambda got: None) is None and L.module_ready() and L.WORK.exists()
    assert 'locked' in L.build_code(lambda got: None)  # can't clear the old one: said, not a dead thread
finally:
    L.subprocess.Popen = real
    L.shutil.rmtree = real_rmtree

# tasklist answers in the PC's code page: German cp850 "ausgeführt" is not UTF-8 (issue 1: Install did nothing)
class Answer:
    def __init__(self, stdout):
        self.stdout = stdout


real_run = L.subprocess.run
try:
    L.subprocess.run = lambda *a, **k: Answer(b'INFORMATION: Es werden keine Tasks mit den angegebenen Kriterien ausgef\x81hrt.\r\n')
    assert L.game_running() is False
    L.subprocess.run = lambda *a, **k: Answer(b'Bayo3_120.exe   1234 Console   1   2.000.000 K\r\n')
    assert L.game_running() is True
    L.subprocess.run = lambda *a, **k: Answer(None)  # what a decode failure in run's reader thread leaves
    assert L.game_running() is False
    L.subprocess.run = lambda *a, **k: Answer(b'NVIDIA GeForce RTX 3080, 10240, 621.01\r\n')
    assert L.gpu_info() == 'NVIDIA GeForce RTX 3080, 10 GB, driver 621.01', L.gpu_info()
    L.subprocess.run = lambda *a, **k: Answer(None)
    real_windows_gpu = L.windows_gpu
    L.windows_gpu = lambda: 'AMD Radeon RX 6700 XT, 12 GB, driver 32.0'  # no nvidia-smi: Windows' own record
    assert L.gpu_info().startswith('AMD Radeon')
    L.windows_gpu = lambda: max(None)
    assert L.gpu_info() == 'Graphics card not found.'
    L.windows_gpu = real_windows_gpu
finally:
    L.subprocess.run = real_run
_home = str(Path.home())  # a bug report doesn't carry the Windows user's name
assert L.no_user(f'Game folder {_home}\\Games\n{_home.replace(chr(92), "/").upper()}/x') == 'Game folder %USERPROFILE%\\Games\n%USERPROFILE%/x'
L.LOGS = Path(tempfile.mkdtemp())
try:
    raise KeyError('x')
except KeyError:
    shown = L.log_error(*sys.exc_info())
assert 'KeyError' in shown and 'launcher-errors.log' in shown
assert 'KeyError' in (L.LOGS / 'launcher-errors.log').read_text(encoding='utf8')

# the shader preparation key, as the game writes it (nvn_res.c prep_mode): scaling + 2 x dither, dither 3 by default
assert L.prep_mode('resolution=1.6\nfsr=0\n') == 7
assert L.prep_mode('resolution=1\nfsr=0\ndither=0\n') == 0 and L.prep_mode('resolution=1.6\ndither=0\n') == 1
assert L.prep_mode('resolution=1\ndither=x\n') == 0 and L.prep_mode('resolution=1\ndither=9\n') == 6
# the game's id after the driver ("c": AMD and others, vertex stages with depth clamp too): a pass from before is redone
_c = Path(tempfile.mkdtemp())
(_c / 'gpu.txt').write_text('00800161c 7\n')
(_c / 'prepared.txt').write_text('00800161 7\n')
assert not L.shaders_ready(_c, 7)
(_c / 'prepared.txt').write_text('00800161c 7\n')
assert L.shaders_ready(_c, 7)
# a driver update the game hasn't run on yet: Windows' display drivers differ from the ones the game last started with
_real = L.display_drivers
L.display_drivers = lambda: 'NVIDIA GeForce RTX 3080 32.0.16.2135'
assert L.shaders_ready(_c, 7)  # nothing recorded yet: not known to have changed
L.record_drivers(_c)
assert (_c / 'drivers.txt').read_text(encoding='utf8') == 'NVIDIA GeForce RTX 3080 32.0.16.2135' and L.shaders_ready(_c, 7)
L.display_drivers = lambda: 'NVIDIA GeForce RTX 3080 32.0.16.2224'
assert not L.shaders_ready(_c, 7)
L.display_drivers = lambda: ''  # can't be read: the game's own check alone
assert L.shaders_ready(_c, 7)
L.record_drivers(_c)
assert (_c / 'drivers.txt').read_text(encoding='utf8') == 'NVIDIA GeForce RTX 3080 32.0.16.2135'  # nothing to record
L.display_drivers = _real
assert isinstance(L.display_drivers(), str)

# the new window's options: what is read writes back the same, every comment kept
GAME_INI = ('; settings\r\n[Display]\r\ndocked=1\r\nresolution=1.6\r\nfsr=1.6\r\nfullscreen=1\r\nvsync=1\r\n'
            '; pad\r\n[Input]\r\ngamepad_swap_ab=0\r\n')
o = L.options_read(GAME_INI)
assert o['screen'] == '2560 x 1440' and o['quality'] == 'Smooth 60' and o['fullscreen'] is True, o
assert o['fade'] == 'Transparent' and o['prompts'] == 'Auto' and o['deadzone'] == '20' and o['rumble'] == '100', o
again = L.options_apply(GAME_INI, o)
assert L.options_read(again) == o and '; pad\r\n' in again and again.count('resolution=') == 1, repr(again)
assert o['lod_bias'] == '0' and o['model_lod'] is False and o['film_grain'] is True, o  # the game's, when not set
o2 = dict(o, screen='3840 x 2160', quality='Balanced', shadows=False, fade='Off', prompts='Xbox', deadzone='25', rumble='50',
          lod_bias='-1', model_lod=True, film_grain=False, anisotropy='8', aspect='2.3333')
t = L.options_apply(GAME_INI, o2)  # Balanced on 1080p is stored as native, the same as Sharp: a bigger screen
assert L.options_read(t) == o2, (L.options_read(t), o2)
assert L.ini_get(t, 'dither') == '1' and L.ini_get(t, 'button_prompts') == '3' and L.ini_get(t, 'shadows') == '0'
assert L.ini_get(L.options_apply(t, dict(o2, prompts='Keyboard')), 'button_prompts') == '4'
assert L.ini_get(t, 'aspect_ratio') == '2.3333'
# 90 FPS: off is the console's 60, on is 90, and a rate above 60 set by hand stays while it is on
assert o['fps90'] is False and L.ini_get(t, 'frame_rate') == '60'
assert L.ini_get(L.options_apply(t, dict(o2, fps90=True)), 'frame_rate') == '90'
assert L.ini_get(L.options_apply('frame_rate=120\r\n' + t, dict(o2, fps90=True)), 'frame_rate') == '120'
assert L.options_read('frame_rate=90\r\n')['fps90'] is True
# the upscaler: off when not set; the sharpening is the game's 0.2 then, and one set by hand stays
assert o['upscaler'] == '0' and o['upscaler_mode'] == '1' and o['sharpness'] == '0.2' and 'fsr_sharpness' not in again, o
fsr = L.options_apply(GAME_INI, dict(o, upscaler='2', upscaler_mode='3', sharpness='1'))
assert L.ini_get(fsr, 'upscaler') == '2' and L.ini_get(fsr, 'upscaler_mode') == '3' and L.ini_get(fsr, 'fsr_sharpness') == '1' and L.ini_get(fsr, 'fsr') == '1.6', repr(fsr)
hand = L.options_apply('docked=1\r\nfsr_sharpness=0.55\r\n' + GAME_INI, o | {'sharpness': '0.55'})
assert L.ini_get(hand, 'fsr_sharpness') == '0.55' and L.options_read(hand)['sharpness'] == '0.55'
# Reflex and Frame Warp: off when not set
assert o['reflex'] is False and o['frame_warp'] is False and L.ini_get(again, 'reflex', '0') == '0'
nv = L.options_apply(GAME_INI, dict(o, reflex=True, frame_warp=True))
assert L.ini_get(nv, 'reflex') == '1' and L.ini_get(nv, 'frame_warp') == '1' and L.options_read(nv)['reflex'] is True
# frame generation: off when not set
assert o['frame_generation'] == '0'
assert L.ini_get(L.options_apply(GAME_INI, dict(o, frame_generation='3')), 'frame_generation') == '3'
with tempfile.TemporaryDirectory() as d:  # its files in the game folder, and the card
    for n in list(L.STREAMLINE[2])[1:]:
        (Path(d) / n).touch()
    assert L.framegen_files(Path(d), None) == {'missing': ['sl.interposer.dll'], 'unlocker': False, 'series': 0}
    for n in ('sl.interposer.dll', 'MFGUnlocker.dll'):
        (Path(d) / n).touch()
    assert L.framegen_files(Path(d), 'x') == {'missing': [], 'unlocker': True, 'series': 0}
    for card, series in (('NVIDIA GeForce RTX 3080, 10 GB', 30), ('NVIDIA GeForce RTX 2060 SUPER', 20), ('NVIDIA GeForce RTX 4050 Laptop GPU', 40),
                         ('NVIDIA GeForce RTX 5090', 50), ('NVIDIA GeForce GTX 1660', 0), ('AMD Radeon RX 6700 XT', 0)):
        assert L.framegen_files(Path(d), card)['series'] == series, card
# wider than 16:9 the scene is drawn wider (prepared shaders for scaling); 16:10 and 16:9 aren't
assert L.scaled_mode('resolution=1\r\naspect_ratio=2.3333\r\n') and not L.scaled_mode('resolution=1\r\naspect_ratio=1.6\r\n')
assert not L.scaled_mode('resolution=1\r\naspect_ratio=0\r\n') and L.scaled_mode('resolution=1\r\nupscaler=1\r\n')
assert L.ini_get(t, 'texture_lod_bias') == '-1' and L.ini_get(t, 'model_lod') == '1' and L.ini_get(t, 'film_grain') == '0'
for bad in ({'anisotropy': '3'}, {'deadzone': '99'}, {'rumble': '-1'}, {'lod_bias': '-3'}, {'aspect': '2.0'}, {'hud': '2'},
            {'sharpness': '3'}, {'upscaler': '3'}, {'upscaler_mode': '5'}, {'frame_generation': '6'}):
    try:
        L.options_apply(GAME_INI, dict(o, **bad))
        raise SystemExit(f'{bad} must be refused')
    except ValueError:
        pass
custom = 'docked=1\r\nresolution=1.7\r\nfsr=0\r\nfullscreen=1\r\nvsync=1\r\ngamepad_swap_ab=0\r\n'  # set by hand: kept
assert L.ini_get(L.options_apply(custom, L.options_read(custom)), 'resolution') == '1.7'

# keyboard and mouse: a file from before the section gets it whole, before [Network]; the keys read back as lists
assert o['mouse_camera'] is True and o['mouse_sensitivity'] == '100' and o['keys']['key_x'] == ['Mouse Left', 'C'], o
assert '[Keyboard and mouse]\r\nmouse_camera=1\r\n' in again and again.count('key_zr=Left Shift, 3\r\n') == 1, repr(again)
net = L.kbm_ensure('[Display]\nfullscreen=1\n\n[Network]\nnetwork=0\n')
assert net.index('[Keyboard and mouse]') < net.index('[Network]') and net.endswith('[Network]\nnetwork=0\n'), repr(net)
assert L.kbm_ensure(net) == net  # once
k2 = dict(o['keys'], key_x=['Mouse Left'], key_zr=['Space', 'Mouse 4', '='], key_b=[])
t = L.options_apply(again, dict(o, mouse_camera=False, mouse_invert_y=True, mouse_sensitivity='150', keys=k2))
assert L.ini_get(t, 'key_zr') == 'Space, Mouse 4, =' and L.ini_get(t, 'key_b') == '' and L.ini_get(t, 'mouse_camera') == '0'
assert L.options_read(t)['keys'] == k2 and L.options_read(t)['mouse_sensitivity'] == '150', L.options_read(t)
for bad in ({'mouse_sensitivity': '5'}, {'mouse_sensitivity': 'x'}, {'keys': dict(k2, key_x=['A,B'])},
            {'keys': dict(k2, key_x=['A', 'B', 'C', 'D'])}, {'keys': dict(k2, key_x=['A\nlog=2'])},
            {'keys': {'key_x': ['A']}}, {'keys': dict(k2, key_x=[' A'])}):
    try:
        L.options_apply(again, dict(o, **bad))
        raise SystemExit(f'{bad} must be refused')
    except ValueError:
        pass

# save backups: made, listed newest first, restored with the current save backed up first, nothing outside the folder
import zipfile
L.SAVE = L.DATA / 'save'
L.BACKUPS = Path(tempfile.mkdtemp()) / 'backups'
L.game_running = lambda name=L.NAME: False
assert L.backup_save() is None and L.backup_list() == []  # no save yet
(L.SAVE / 'slot').mkdir(parents=True)
(L.SAVE / 'slot' / 'data.bin').write_bytes(b'chapter 3')
first = L.backup_save('first')
(L.SAVE / 'slot' / 'data.bin').write_bytes(b'chapter 9')
assert first and L.backup_list()[0][3] == 'first'
assert L.restore_save(first) is None and (L.SAVE / 'slot' / 'data.bin').read_bytes() == b'chapter 3'
notes = [b[3] for b in L.backup_list()]
assert 'before a restore' in notes and len(notes) == 2, notes
assert L.restore_save('../x.zip') and L.restore_save('save-1.zip')  # names outside backups/, or missing
evil = L.BACKUPS / 'save-20990101-000000.zip'
with zipfile.ZipFile(evil, 'w') as z:
    z.writestr('../escaped.bin', b'x')
assert 'outside' in L.restore_save(evil.name) and not (L.DATA / 'escaped.bin').exists()
assert (L.SAVE / 'slot' / 'data.bin').read_bytes() == b'chapter 3'  # a refused restore leaves the save alone
real_replace = os.replace
def failing_replace(a, b):  # the restored folder can't be moved into place
    if Path(a).name == 'save.restoring':
        raise OSError('in use')
    real_replace(a, b)
L.os.replace = failing_replace
try:
    L.restore_save(first)
    raise SystemExit('a failed restore must say so')
except OSError:
    pass
L.os.replace = real_replace
assert (L.SAVE / 'slot' / 'data.bin').read_bytes() == b'chapter 3'  # a failed restore puts the save back
real_replace(L.SAVE, L.DATA / 'save.old')  # an older launcher's failed restore left the save in save.old
assert L.restore_save(first) is None and (L.SAVE / 'slot' / 'data.bin').read_bytes() == b'chapter 3'
assert any(b[3] == 'before a restore' for b in L.backup_list())

# mods: listed with the ones on first in mods.txt order, turned on and off by rewriting mods.txt whole
data_before = L.DATA
L.DATA = Path(tempfile.mkdtemp()) / 'data'
assert L.mod_list() == []
for rel in ('romfs/a.bin', 'romfs/ui/menu.dat'):  # the game's own files
    (L.DATA / rel).parent.mkdir(parents=True, exist_ok=True)
    (L.DATA / rel).write_bytes(b'game')
for name, files in {'b-skin': {'romfs/a.bin': b'one', 'romfs/Ui/menu.dat': b'x'},
                    'a-music': {'romfs/sound/x.bin': b'four', 'romfs/a.bin': b'two'},
                    'empty-folder': {'readme.txt': b'no romfs'}}.items():
    for rel, content in files.items():
        (L.mods_dir() / name / rel).parent.mkdir(parents=True, exist_ok=True)
        (L.mods_dir() / name / rel).write_bytes(content)
assert [(m['name'], m['on']) for m in L.mod_list()] == [('a-music', False), ('b-skin', False), ('empty-folder', False)]
L.mods_set(['b-skin', 'a-music'])
mods = {m['name']: m for m in L.mod_list()}
assert [n for n in mods] == ['b-skin', 'a-music', 'empty-folder'], mods
# b-skin replaces a.bin, has Ui/menu.dat where the game has ui/menu.dat (never read), and a-music, later, hides a.bin
assert (mods['b-skin']['replaces'], mods['b-skin']['case'], mods['b-skin']['hidden_by']) == (1, 1, {'a-music': 1})
assert (mods['a-music']['files'], mods['a-music']['bytes'], mods['a-music']['adds'], mods['a-music']['hidden_by']) \
    == (2, 7, 1, {})
assert mods['empty-folder']['usable'] is False
for bad in (['empty-folder'], ['../x'], ['missing'], ['b-skin', 'b-skin'], [' b-skin']):
    try:
        L.mods_set(bad)
        raise SystemExit(f'{bad} must be refused')
    except ValueError:
        pass
assert L.mods_on() == ['b-skin', 'a-music']  # a refused change leaves mods.txt alone
(L.mods_dir() / 'mods.txt').write_text('# by hand\r\n  a-music  # first\r\nmissing\r\na-music\r\n', encoding='utf8')
assert L.mods_on() == ['a-music']  # read as the game reads it
L.mods_set([])
assert not any(m['on'] for m in L.mod_list())

# adding mods: from a folder in yuzu's layout, a zip in Atmosphère's, a bare romfs folder; each goes on, last
import zipfile
downloads = Path(tempfile.mkdtemp())
(downloads / 'Cool Hair' / 'romfs' / 'pl').mkdir(parents=True)
(downloads / 'Cool Hair' / 'romfs' / 'pl' / 'hair.dat').write_bytes(b'hair')
assert L.mod_import(downloads / 'Cool Hair') == 'Cool Hair'
with zipfile.ZipFile(downloads / 'outfit-v2.zip', 'w') as z:
    z.writestr('atmosphere/contents/01004A4010FEF000/romfs/pl/body.dat', b'body')
    z.writestr('atmosphere/contents/01004A4010FEF000/exefs/main', b'a replaced program: left out')
    z.writestr('readme.txt', b'thanks')
assert L.mod_import(downloads / 'outfit-v2.zip') == 'outfit-v2'
assert (L.mods_dir() / 'outfit-v2' / 'romfs' / 'pl' / 'body.dat').read_bytes() == b'body'
assert not (L.mods_dir() / 'outfit-v2' / 'exefs').exists()
assert L.mod_import(downloads / 'Cool Hair' / 'romfs') == 'Cool Hair (2)'  # its name taken: a second one
assert L.mods_on() == ['Cool Hair', 'outfit-v2', 'Cool Hair (2)']
with zipfile.ZipFile(downloads / 'two.zip', 'w') as z:
    z.writestr('Red/romfs/a.bin', b'r')
    z.writestr('Blue/romfs/a.bin', b'b')
with zipfile.ZipFile(downloads / 'code.zip', 'w') as z:
    z.writestr('exefs/main', b'a replaced program, not a patch')
with zipfile.ZipFile(downloads / 'evil.zip', 'w') as z:
    z.writestr('m/romfs/../../../escaped.bin', b'x')
(downloads / 'nothing').mkdir()
for bad, says in ((downloads / 'two.zip', 'holds 2'), (downloads / 'code.zip', 'no romfs'),
                  (downloads / 'evil.zip', 'outside'), (downloads / 'nothing', 'no romfs'),
                  (L.mods_dir() / 'outfit-v2', 'own folder'), (downloads / 'missing.zip', 'Choose')):
    try:
        L.mod_import(bad)
        raise SystemExit(f'{bad} must be refused')
    except ValueError as e:
        assert says in str(e), (bad, e)
assert not (L.mods_dir().parent / 'escaped.bin').exists() and not list(L.mods_dir().glob('*.part'))
assert L.mods_on() == ['Cool Hair', 'outfit-v2', 'Cool Hair (2)']  # a refused zip changes nothing

# removing: the folder and its line go, never while the game runs
L.mod_remove('Cool Hair (2)')
assert not (L.mods_dir() / 'Cool Hair (2)').exists() and L.mods_on() == ['Cool Hair', 'outfit-v2']
running = L.game_running
L.game_running = lambda name=L.NAME: True
try:
    L.mod_remove('outfit-v2')
    raise SystemExit('a mod must not be removed while the game runs')
except ValueError:
    pass
L.game_running = running
assert (L.mods_dir() / 'outfit-v2').is_dir() and 'Mods on Cool Hair, outfit-v2' in L.system_text()

# code mods: Atmosphère's exefs_patches/<name>/ alone, and a widescreen-style zip with both under one atmosphere/
L.CODEMODS = L.GAME / (L.NAME + '.codemods')
assert not L.code_mods_changed()  # nothing on, nothing recorded: the same
with zipfile.ZipFile(downloads / 'fps.zip', 'w') as z:
    z.writestr('atmosphere/exefs_patches/Bayo3 60fps/A0A1A2A3A4A5A6A7A8A9AAABACADAEAFB0B1B2B3.ips', b'PATCHEOF')
assert L.mod_import(downloads / 'fps.zip') == 'Bayo3 60fps'
fps = [m for m in L.mod_list() if m['name'] == 'Bayo3 60fps'][0]
assert fps['on'] and fps['usable'] and fps['files'] == 0 and fps['patches'] == ['A0A1A2A3A4A5A6A7A8A9AAABACADAEAFB0B1B2B3.ips']
with zipfile.ZipFile(downloads / 'ultrawide.zip', 'w') as z:
    z.writestr('atmosphere/contents/01004A4010FEF000/romfs/ui/hud.dat', b'hud')
    z.writestr('atmosphere/exefs_patches/uw/a0a1a2a3a4a5a6a7.pchtxt', b'@nsobid-a0a1a2a3a4a5a6a7\n')
    z.writestr('atmosphere/exefs_patches/uw/readme.txt', b'not a patch')
assert L.mod_import(downloads / 'ultrawide.zip') == 'ultrawide'
assert (L.mods_dir() / 'ultrawide' / 'romfs' / 'ui' / 'hud.dat').is_file()
assert L._mod_patches('ultrawide') == ['a0a1a2a3a4a5a6a7.pchtxt']
assert [(n, f) for n, f, _ in L.code_mods()] == [('Bayo3 60fps', 'A0A1A2A3A4A5A6A7A8A9AAABACADAEAFB0B1B2B3.ips'),
                                                ('ultrawide', 'a0a1a2a3a4a5a6a7.pchtxt')]
# the code compiled with nothing: changed, so Play compiles again; recorded as built, the same until a change
assert L.code_mods_changed()
L.CODEMODS.write_text(L.code_mods_print() + '\n', encoding='ascii')
assert not L.code_mods_changed()
L.mods_set([n for n in L.mods_on() if n != 'Bayo3 60fps'])
assert L.code_mods_changed()  # one turned off
L.mods_set(L.mods_on() + ['Bayo3 60fps'])
assert L.code_mods_changed()  # back on, but later in the order: the patches apply in another order
L.mods_set([n for n in L.mods_on() if n not in ('Bayo3 60fps', 'ultrawide')])
L.CODEMODS.unlink()
assert not L.code_mods_changed()  # only RomFS mods on: nothing to compile

# cheats: Atmosphère's contents/<title>/cheats/<build id>.txt, all off at first, then some on
with zipfile.ZipFile(downloads / 'b3cheats.zip', 'w') as z:
    z.writestr('atmosphere/contents/01004A4010FEA000/cheats/B47CC79B88B7091E.txt',
               '[Title]\n\n[Halos]\n040E0000 04E50830 000F423F\n[Invincible]\n040E0000 0131FFF4 2A1F03E1\n'
               '[Halos]\n040E0000 04E50830 000F423F\n')
    z.writestr('atmosphere/contents/01004A4010FEA000/cheats/enabled.txt', 'Halos\n')  # not the player's choice
    z.writestr('atmosphere/contents/01004A4010FEA000/cheats/notes.txt', 'x')
assert L.mod_import(downloads / 'b3cheats.zip') == 'b3cheats'
assert sorted(p.name for p in (L.mods_dir() / 'b3cheats' / 'cheats').iterdir()) == ['B47CC79B88B7091E.txt']
cheats = [m for m in L.mod_list() if m['name'] == 'b3cheats'][0]
assert cheats['on'] and cheats['usable'] and cheats['cheats'] == [
    {'name': 'Halos', 'on': False}, {'name': 'Invincible', 'on': False}]
assert [(n, f) for n, f, _ in L.code_mods()] == [('b3cheats', 'cheats/B47CC79B88B7091E.txt')]
L.CODEMODS.write_text(L.code_mods_print() + '\n', encoding='ascii')
L.cheats_set('b3cheats', ['Invincible', 'Halos'])
assert L._cheats_on('b3cheats') == ['Invincible', 'Halos'] and L.code_mods_changed()
assert [f for _, f, _ in L.code_mods()] == ['cheats/B47CC79B88B7091E.txt', 'cheats/enabled.txt']
for bad in (['Nope'], ['../x']):
    try:
        L.cheats_set('b3cheats', bad)
        raise AssertionError(bad)
    except ValueError:
        pass
assert L._cheats_on('b3cheats') == ['Invincible', 'Halos']  # a refused list changes nothing
L.mods_set([n for n in L.mods_on() if n != 'b3cheats'])
L.CODEMODS.unlink()
assert not L.code_mods_changed()

# the game program reads mods only from build m1 on
assert L.mods_supported() is False  # no program in the test game folder
(L.GAME / (L.NAME + '.exe')).write_bytes(b'MZ...mods/mods.txt...')
assert L.mods_supported() is True
(L.GAME / (L.NAME + '.exe')).unlink()
L.DATA = data_before

# the bug report: logs and settings, never a save or game file
L.REPORTS = Path(tempfile.mkdtemp()) / 'reports'
L.gpu_info = lambda: 'test GPU'
(L.GAME / (L.NAME + '.log')).write_text('[ 1.00] log line\n', encoding='utf8')
with zipfile.ZipFile(L.make_report()) as z:
    names = z.namelist()
    assert 'system.txt' in names and L.NAME + '.log' in names, names
    assert not any('save' in n or n.endswith(('.nca', '.nso', 'main')) for n in names), names
    assert b'test GPU' in z.read('system.txt')

# the last session's tiles, from the game's reports every 600 frames (10 s at 60)
log = L.GAME / 'stats.log'
log.write_text(''.join(f'[{10 + 10 * i:7.2f}] nvn-live: frame times: median 17 ms, p99 20 ms, 1% low {low} FPS; ASTC 0.0 Mpx\n'
                       f'[{10 + 10 * i:7.2f}] vulkan: frames on the display: median 16.75 ms, p99 19.00 ms; under 14 ms 0\n'
                       for i, low in enumerate((40.0, 50.0, 47.6))), encoding='utf8')
s = L.session_stats(log)
assert abs(s['fps'] - 60) < 0.01 and s['low'] == 47.6 and s['frame_ms'] == 16.75 and abs(s['minutes'] - 0.5) < 0.01, s
assert L.session_stats(L.GAME / 'none.log') is None

# a release is newer only by its numbers
assert L.launcher_version() == 'dev'
REL = {'tag_name': 'v9.9.9', 'html_url': 'page', 'assets': [
    {'name': 'notes.txt', 'browser_download_url': f'https://github.com/{L.REPO}/releases/download/v9.9.9/notes.txt'},
    {'name': 'B3-Express-9.9.9-windows-x64.zip', 'size': 0, 'digest': 'sha256:AB',
     'browser_download_url': f'https://github.com/{L.REPO}/releases/download/v9.9.9/B3-Express-9.9.9-windows-x64.zip'}]}
assert L.newer_release('0.2.7', REL) == ('v9.9.9', 'page') and L.newer_release('9.9.9', REL) == (None, None)
assert L.newer_release('dev', REL) == (None, None)
assert L.update_asset(REL)['url'].endswith('x64.zip') and L.update_asset(REL)['sha256'] == 'ab'
assert L.update_asset({'assets': [{'name': 'B3-Express-9-windows-x64.zip', 'browser_download_url': 'https://example.com/x.zip'}]}) is None

# the one-button update: the package downloaded and checked, then put over the old files once the launcher has closed
import hashlib, io, urllib.request
L.ROOT = Path(tempfile.mkdtemp())  # a package: its own files, and the player's
L.UPDATE, L.LOGS, L.STAMP = L.ROOT / 'update', L.ROOT / 'logs', L.ROOT / 'Bayo3_120' / 'Bayo3_120.abi'
for name, text in (('VERSION', '0.2.7'), ('launcher/web_launcher.py', 'old'), ('Bayo3_120/Bayo3_120.abi', '8'),
                   ('Bayo3_120/Bayo3_120_data/save/slot.bin', 'my save'), ('Bayo3_120/Bayo3_120.ini', 'mine')):
    (L.ROOT / name).parent.mkdir(parents=True, exist_ok=True)
    (L.ROOT / name).write_text(text)


def package(files):
    data = io.BytesIO()
    with zipfile.ZipFile(data, 'w') as z:
        for name, text in files.items():
            z.writestr(name, text)
    return data.getvalue()


def served(data):  # what urlopen gives for the download
    urllib.request.urlopen = lambda request, timeout=0: io.BytesIO(data)
    return {'url': 'https://x', 'size': len(data), 'sha256': hashlib.sha256(data).hexdigest()}


real_urlopen = urllib.request.urlopen


# frame generation's files: picked out of their zips by ranges, checked, and put beside the game all or none
def ranged(request, timeout=0):
    data = web[request.full_url]
    first, last = map(int, request.get_header('Range')[6:].split('-'))
    answer = io.BytesIO(data[first:last + 1])
    answer.status, answer.headers = 206, {'Content-Range': f'bytes {first}-{last}/{len(data)}'}
    asked.append(last + 1 - first)
    return answer


asked, real_sources = [], (L.STREAMLINE, L.UNLOCKER, L.game_running)
L.game_running = lambda: False
sha = {n: hashlib.sha256(n.encode()).hexdigest() for n in ('a.dll', 'b.dll', 'u.dll')}
L.STREAMLINE = ('https://n', 'bin/x64/', {'a.dll': sha['a.dll'], 'b.dll': sha['b.dll']})
L.UNLOCKER = ('https://u', '', {'u.dll': sha['u.dll']})
web = {'https://n': package({'bin/x64/a.dll': 'a.dll', 'big': 'x' * (5 << 20), 'bin/x64/b.dll': 'b.dll'}), 'https://u': package({'u.dll': 'u.dll'})}
urllib.request.urlopen = ranged
try:
    with tempfile.TemporaryDirectory() as d:
        game = Path(d)
        L.framegen_fetch(game, False)
        assert sorted(p.name for p in game.iterdir()) == ['a.dll', 'b.dll'] and (game / 'b.dll').read_text() == 'b.dll'
        assert sum(asked) < 4 << 20, asked  # the big file stays on the server
        L.framegen_fetch(game, True)
        assert sorted(p.name for p in game.iterdir()) == ['a.dll', 'b.dll', 'u.dll']
    for spoil in (lambda: web.update({'https://u': package({'u.dll': 'other'})}), lambda: setattr(L, 'game_running', lambda: True)):
        with tempfile.TemporaryDirectory() as d:
            spoil()
            try:
                L.framegen_fetch(Path(d), True)
                raise SystemExit('the setup must stop')
            except ValueError:
                assert not list(Path(d).iterdir())  # not one of them is put there
            web['https://u'] = package({'u.dll': 'u.dll'})
finally:
    urllib.request.urlopen = real_urlopen
    L.STREAMLINE, L.UNLOCKER, L.game_running = real_sources
try:
    for bad, why in ((package({'../out.txt': 'x'}), 'outside'), (package({'readme.txt': 'x'}), 'package')):
        try:
            L.update_fetch(served(bad))
            raise SystemExit('a bad package must be refused')
        except ValueError as e:
            assert why in str(e), e
    assert not (L.ROOT / 'out.txt').exists()
    try:
        L.update_fetch(dict(served(package({'a': 'b'})), sha256='00'))
        raise SystemExit('a download that differs from the release must be refused')
    except ValueError as e:
        assert 'different' in str(e)
    seen = []
    new = L.update_fetch(served(package({'B3-Express-9.9.9-windows-x64/VERSION': '9.9.9',
                                         'B3-Express-9.9.9-windows-x64/launcher/web_launcher.py': 'new',
                                         'B3-Express-9.9.9-windows-x64/Bayo3_120/Bayo3_120.exe': 'program'})), seen.append)
finally:
    urllib.request.urlopen = real_urlopen
assert seen and (new / 'VERSION').read_text() == '9.9.9' and (L.ROOT / 'VERSION').read_text() == '0.2.7'  # nothing touched yet
gone = L.subprocess.Popen(['cmd', '/c', 'exit'])  # stands for the launcher that has closed
gone.wait()
assert L.update_apply(new, gone.pid).wait(120) == 0
assert (L.ROOT / 'VERSION').read_text() == '9.9.9' and (L.ROOT / 'launcher/web_launcher.py').read_text() == 'new'
assert (L.ROOT / 'Bayo3_120/Bayo3_120.exe').read_text() == 'program'
assert (L.ROOT / 'Bayo3_120/Bayo3_120_data/save/slot.bin').read_text() == 'my save'  # the player's files stay
assert (L.ROOT / 'Bayo3_120/Bayo3_120.ini').read_text() == 'mine'
assert not L.STAMP.exists() and not new.exists()  # the game code is compiled again for the new program
print('launcher logic: all passed')
