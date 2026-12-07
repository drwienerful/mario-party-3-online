"""Make (or refresh) a portable test copy of the game for netplay testing.

python -I np_testcopy.py DEST [--mods-only]

DEST gets the game's program files (exe, DLLs, assets) and a portable.txt, so the game keeps its settings, saves,
mods and its stored ROM copy in DEST instead of %LOCALAPPDATA%\\MarioParty3Recompiled. Settings, the stored ROM,
saves and mod settings are copied from there (so both test copies start from the same save), and the mods folder
gets the installed mods plus the netplay build (mods/netplay/build: mp3_netplay.nrm + mp3_netplay.dll) and the
test_log build (mods/test_log/build, for np_test.py --speed). --mods-only refreshes just the mods.
The real install is only read, never changed. DEST holds the ROM and game files: keep it out of git and never upload it.
"""
import filecmp, json, os, shutil, sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
# The game the copies are made from: the folder above the repo (v0.2.18), or MP3_GAME_DIR (another version, e.g.
# D:\Projects\mp3-recomp-releases\v0.2.59\MarioParty3Recompiled-v0.2.59-windows-x64). A copy whose exe differs from
# that game's gets the game's program files again (settings, saves and mods kept).
GAME_DIR = os.environ.get('MP3_GAME_DIR') or os.path.dirname(REPO)
APPDATA = os.path.join(os.environ['LOCALAPPDATA'], 'MarioParty3Recompiled')
PROGRAM = ['MarioParty3Recompiled.exe', 'SDL2.dll', 'dxcompiler.dll', 'dxil.dll', 'recompcontrollerdb.txt', 'assets',
           'recomplauncher.json']  # (v0.2.59+)


def program_stale(dest):
    """True if the copy at dest has no exe or another game version's."""
    exe = os.path.join(dest, 'MarioParty3Recompiled.exe')
    return not os.path.exists(exe) or not filecmp.cmp(exe, os.path.join(GAME_DIR, 'MarioParty3Recompiled.exe'), shallow=False)
SETTINGS = ['controls.json', 'general.json', 'graphics.json', 'sound.json', 'marioparty3.n64.us.1.0.z64']
SETTING_DIRS = ['saves', 'mod_config']
# Mod builds to put in the copy: (build folder, files).
MODS = [
    ('unlock_all', ['mp3_unlock_all.nrm']),
    ('costume_swap', ['mp3_costume_swap.nrm', 'mp3_costume_swap.dll']),  # 0.18.0+ has a native library
    ('quick_start', ['mp3_quick_start.nrm', 'mp3_quick_start_watch.nrm']),
    ('menu_bot', ['mp3_menu_bot.nrm']),
    ('netplay', ['mp3_netplay.nrm', 'mp3_netplay.dll']),
    ('test_log', ['mp3_test_log.nrm', 'mp3_test_log.dll']),  # fast-forward for np_test.py --speed (testing aid)
]


def copy_any(src, dst):
    if os.path.isdir(src):
        shutil.copytree(src, dst, dirs_exist_ok=True)
    elif os.path.exists(src):
        shutil.copy2(src, dst)
    else:
        print('  missing (skipped):', src)


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        sys.exit(1)
    dest = os.path.abspath(sys.argv[1])
    os.makedirs(os.path.join(dest, 'mods'), exist_ok=True)
    if '--mods-only' in sys.argv and program_stale(dest):
        print('  game version changed: program files from', GAME_DIR)
        for name in PROGRAM:
            if name == 'assets' and os.path.isdir(os.path.join(dest, name)):
                shutil.rmtree(os.path.join(dest, name))
            copy_any(os.path.join(GAME_DIR, name), os.path.join(dest, name))
    if '--mods-only' not in sys.argv:
        for name in PROGRAM:
            copy_any(os.path.join(GAME_DIR, name), os.path.join(dest, name))
        open(os.path.join(dest, 'portable.txt'), 'w').close()
        for name in SETTINGS + SETTING_DIRS:
            copy_any(os.path.join(APPDATA, name), os.path.join(dest, name))
        if not os.environ.get('MP3TEST_SOUND'):  # test copies are muted (MP3TEST_SOUND=1 keeps the user's volume)
            open(os.path.join(dest, 'sound.json'), 'w').write('{\n    "main_volume": 0\n}\n')
    for folder, files in MODS:
        for f in files:
            # The netplay and test_log mods come from their build folders (test_log is never installed); the others are the installed ones (their build folders
            # may hold a test variant from the last run).
            src = os.path.join(REPO, 'mods', folder, 'build', f) if folder in ('netplay', 'test_log') else \
                os.path.join(APPDATA, 'mods', f)
            copy_any(src, os.path.join(dest, 'mods', f))
    # Every mod listed (the game turns on any mod it hasn't seen before), none on: watch.py picks what it needs.
    mj = os.path.join(dest, 'mods.json')
    ids = [f[:-4] for _, files in MODS for f in files if f.endswith('.nrm')]
    cfg = json.load(open(mj)) if os.path.exists(mj) else {'enabled_mods': [], 'latest_game_mode': ''}
    cfg['mod_order'] = cfg.get('mod_order', []) + [i for i in ids if i not in cfg.get('mod_order', [])]
    json.dump(cfg, open(mj, 'w'), indent=4)
    print('test copy ready:', dest)


if __name__ == '__main__':
    main()
