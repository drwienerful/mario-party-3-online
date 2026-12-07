"""Make the zip for players, or the old two-PC test package.

python -I np_package.py --online [ZIP]       THE PLAYERS' ZIP (netplay UI milestone step 4): one folder,
    "Mario Party 3 Online", with "Mario Party 3 Online.exe" (the launcher: it carries the netplay mod and its noise
    list inside), "How to play online.txt" (5 steps, for a friend who barely uses computers) and "More help.txt"
    (native/mp3_online/player/). Default ZIP: D:\\Projects\\mp3-online-test\\Mario Party 3 Online <version>.zip.
    Build the launcher first (native/mp3_online/build.ps1). No game files and no ROM inside: the launcher copies the
    player's own game and downloads the tested game program (gamever.c) itself.

python -I np_package.py [OUT=D:\\Projects\\mp3-online-test\\package] [--zip] [--scripts-only]
    The old two-PC test package (netplay Phase 2 step 5): one folder to copy to every PC that plays.

--scripts-only: rewrite just the .bat files and the guide (works while the package's game is running).

OUT gets a portable copy of the game (portable.txt: settings, saves and mods stay inside OUT), the netplay mod
(mods/netplay/build) turned on and no other mod, this PC's game settings and saves (so every PC starts from the same
save: a different save would put the PCs out of step), and:
  Host a game.bat / Join a game.bat   double-click starters (they ask a few questions, then start the game)
  How to test.txt                     the steps, in plain words
  netplay-files\\noise.txt             the desync checker's list of memory that may differ
  netplay-logs\\                       each run's logs (one folder per start), to send back after a test
NO ROM: the stored ROM copy is left out on purpose. Each PC picks its own ROM file the first time the game starts
(the game checks it is the right one). --zip also writes OUT.zip next to OUT, to copy to the other PC.
OUT holds the game's program files: keep it out of git.
"""
import json, os, shutil, sys, zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
GAME_DIR = os.environ.get('MP3_GAME_DIR') or os.path.dirname(REPO)
APPDATA = os.path.join(os.environ['LOCALAPPDATA'], 'MarioParty3Recompiled')
PROGRAM = ['MarioParty3Recompiled.exe', 'SDL2.dll', 'dxcompiler.dll', 'dxil.dll', 'recompcontrollerdb.txt', 'assets',
           'LICENSE']
SETTINGS = ['controls.json', 'general.json', 'graphics.json', 'sound.json']  # NOT the stored ROM copy
SETTING_DIRS = ['saves', 'mod_config']
PORT = 27016  # Phase 4: not the old forwarded 27015, so a test proves the punch works without it

HOST_BAT = r'''@echo off
rem Mario Party 3 online test: start the game as the HOST (player 1). Made by mp3-mods tools/np_package.py.
cd /d "%~dp0"
title Mario Party 3 online test - host
rem (Mods got from a host last time and not put in place yet: put them in place first.)
if exist "mods_incoming\install.cmd" (echo  Putting the host's mods in place first... & call "mods_incoming\install.cmd")
echo.
echo  Mario Party 3 online test - you are the HOST (player 1)
echo.
rem (Answers already set beforehand, e.g. by a test, are used as they are.)
:ask_players
if not defined PLAYERS set /p "PLAYERS=How many players in total, you included (2, 3 or 4)? "
if not "%PLAYERS%"=="2" if not "%PLAYERS%"=="3" if not "%PLAYERS%"=="4" (set PLAYERS=& echo  Please type 2, 3 or 4.& goto ask_players)
call :logs
rem (Players join with codes: the game makes a fresh invite code and match password each time.)
set MP3NET_HOST=@PORT@
set MP3NET_SEATS=%PLAYERS%
set MP3NET_CODES=1
echo.
echo  If Windows asks whether to allow the game on networks: allow it (Private networks).
echo  Starting the game. Press Start in its menu. A window "codes" then opens:
echo    1. Click Copy and paste your INVITE code to the other players (any chat).
echo    2. Each player sends you back a REPLY code: paste each one in and click Add.
echo  The game starts on every PC once everyone is in.
start "" MarioParty3Recompiled.exe %MP3_EXTRA%
rem (This window stays open so the steps can still be read; a test run, MP3_EXTRA set, doesn't wait.)
if not defined MP3_EXTRA (echo. & echo  You can close this window. & pause >nul)
exit /b

:logs
for /f %%t in ('powershell -NoProfile -Command "Get-Date -Format yyyy-MM-dd_HH-mm-ss"') do set STAMP=%%t
set MP3NET_LOG=%~dp0netplay-logs\%STAMP%-host
mkdir "%MP3NET_LOG%" 2>nul
set MP3NET_NOISE=%~dp0netplay-files\noise.txt
set MP3NET_RECORD=%MP3NET_LOG%\inputs.rec
set MP3NET_SNAPS=16
exit /b
'''

JOIN_BAT = r'''@echo off
rem Mario Party 3 online test: join a host's game. Made by mp3-mods tools/np_package.py.
cd /d "%~dp0"
title Mario Party 3 online test - join
rem (Mods got from a host last time and not put in place yet: put them in place first.)
if exist "mods_incoming\install.cmd" (echo  Putting the host's mods in place first... & call "mods_incoming\install.cmd")
echo.
echo  Mario Party 3 online test - JOIN a game
echo.
rem (Answers already set beforehand, e.g. by a test, are used as they are.)
rem Last time's answers (netplay-files\last-join.txt), e.g. when starting again after getting the host's mods.
if defined HOSTADDR goto ask_host
if not exist "netplay-files\last-join.txt" goto ask_host
(set /p LAST_HOST=& set /p LAST_PLAYERS=& set /p LAST_PLAYER=& set /p LAST_ROOM=) < "netplay-files\last-join.txt"
if "%LAST_PLAYERS%"=="code" (echo  Last time you joined with an invite code, as player %LAST_PLAYER%.) else (echo  Last time you joined %LAST_HOST% as player %LAST_PLAYER% of %LAST_PLAYERS%.)
echo  (Same game = the host's game is still open, e.g. you're back after getting the host's mods.)
set SAME=
set /p "SAME=Join the same game again? Press Enter for yes, or type N and Enter to answer again: "
if /i "%SAME%"=="n" goto ask_host
set HOSTADDR=%LAST_HOST%
set PLAYERS=%LAST_PLAYERS%
set PLAYER=%LAST_PLAYER%
set ROOM=%LAST_ROOM%
:ask_host
if not defined HOSTADDR set /p "HOSTADDR=Paste the host's INVITE code (right-click or Ctrl+V), then Enter: "
if not defined HOSTADDR goto ask_host
set "HOSTADDR=%HOSTADDR: =%"
rem (An invite code: letters, digits and dashes. The old way, an address, still works: then the questions below.)
powershell -NoProfile -Command "if ($env:HOSTADDR -match '^[0-9A-Za-z]{5}(-[0-9A-Za-z]{1,5}){4,}$') { exit 0 } else { exit 1 }" && (set PLAYERS=code& set ROOM=-& goto ask_player)
powershell -NoProfile -Command "if ($env:HOSTADDR -match '^((25[0-5]|2[0-4]\d|1?\d?\d)(\.(25[0-5]|2[0-4]\d|1?\d?\d)){3}|[A-Za-z][A-Za-z0-9.-]*)(:\d{1,5})?$') { exit 0 } else { exit 1 }" || (echo  That isn't an invite code. Copy it again: the whole line, like ABCDE-12345-...& set HOSTADDR=& goto ask_host)
:ask_players
if not defined PLAYERS set /p "PLAYERS=How many players in total (the same number the host typed)? "
if not "%PLAYERS%"=="2" if not "%PLAYERS%"=="3" if not "%PLAYERS%"=="4" (set PLAYERS=& echo  Please type 2, 3 or 4.& goto ask_players)
:ask_player
set MAXP=%PLAYERS%
if "%PLAYERS%"=="code" set MAXP=4
if not defined PLAYER set /p "PLAYER=Which player are you (2 up to %MAXP%; each player a different number)? "
set OK=
for /l %%n in (2,1,%MAXP%) do if "%PLAYER%"=="%%n" set OK=1
if not defined OK (set PLAYER=& echo  Please type a number from 2 to %MAXP%.& goto ask_player)
if "%PLAYERS%"=="code" goto join_code
:ask_room
if not defined ROOM set /p "ROOM=The room password: "
if not defined ROOM goto ask_room
rem (remembered for next time; the room password too, which is only this game's)
(echo %HOSTADDR%& echo %PLAYERS%& echo %PLAYER%& echo %ROOM%) > "netplay-files\last-join.txt"
call :logs
echo %HOSTADDR% | "%SystemRoot%\System32\find.exe" ":" >nul || set HOSTADDR=%HOSTADDR%:@PORT@
set MP3NET_JOIN=%HOSTADDR%
set /a MP3NET_SEAT=%PLAYER%-1
set MP3NET_SEATS=%PLAYERS%
set MP3NET_KEY=%ROOM%
echo.
echo  Joining %HOSTADDR% as player %PLAYER% of %PLAYERS%.
echo  Starting the game. Press Start in its menu; it connects to the host from there.
start "" MarioParty3Recompiled.exe %MP3_EXTRA%
if not defined MP3_EXTRA (echo. & echo  You can close this window. & pause >nul)
exit /b

:join_code
rem (The invite code holds the host's addresses, the number of players and the match password.)
(echo %HOSTADDR%& echo code& echo %PLAYER%& echo -) > "netplay-files\last-join.txt"
call :logs
set MP3NET_JOIN=%HOSTADDR%
set /a MP3NET_SEAT=%PLAYER%-1
rem (The same network port each time, so a restart, e.g. after getting the host's mods, can keep the same reply code.)
set /a MP3NET_LOCAL_PORT=@PORT@+10+%PLAYER%
echo.
echo  If Windows asks whether to allow the game on networks: allow it (Private networks).
echo  Starting the game as player %PLAYER%. Press Start in its menu. A window "codes" then opens:
echo    click Copy and send your REPLY code back to the host (same chat).
echo  The game starts on every PC once the host has pasted everyone's reply code.
start "" MarioParty3Recompiled.exe %MP3_EXTRA%
if not defined MP3_EXTRA (echo. & echo  You can close this window. & pause >nul)
exit /b

:logs
for /f %%t in ('powershell -NoProfile -Command "Get-Date -Format yyyy-MM-dd_HH-mm-ss"') do set STAMP=%%t
set MP3NET_LOG=%~dp0netplay-logs\%STAMP%-player%PLAYER%
mkdir "%MP3NET_LOG%" 2>nul
set MP3NET_NOISE=%~dp0netplay-files\noise.txt
set MP3NET_RECORD=%MP3NET_LOG%\inputs.rec
set MP3NET_SNAPS=16
exit /b
'''

EXTRA_BAT = r'''@echo off
rem Mario Party 3 online test, Phase 3 step 4: the HOST turns on one extra mod (Unlock All) that the other players
rem don't have, to test that the game offers it to them. Made by mp3-mods tools/np_package.py.
cd /d "%~dp0"
copy /y "netplay-files\step4\mp3_unlock_all.nrm" "mods\" >nul || (echo  Couldn't copy the mod. & pause & exit /b 1)
(
echo {
echo     "enabled_mods": [
echo         "mp3_unlock_all",
echo         "mp3_netplay"
echo     ],
echo     "mod_order": [
echo         "mp3_unlock_all",
echo         "mp3_netplay"
echo     ],
echo     "latest_game_mode": ""
echo }
) > mods.json
echo.
echo  Done: this copy now has the Unlock All mod turned on. Now start "Host a game.bat".
echo.
pause
'''

GUIDE = '''Mario Party 3 online test
=========================

This folder is a separate copy of Mario Party 3: Recompiled with only the online mod turned on. It keeps its own
settings and save inside this folder and doesn't touch your normal game. There is NO game ROM in it: the first time
you start it on a PC, the game asks for your own Mario Party 3 ROM file (the same US one you normally use).

1. Copy this whole folder to every PC that plays (a USB stick or a shared folder is fine).
2. On every PC: start "Host a game.bat" or "Join a game.bat" once, pick the ROM file when the game asks, then close
   the game. (Only needed the first time on each PC.)
   Mod test (Phase 3 step 4): the HOST only also double-clicks "Step 4 - host only - add a test mod.bat" once. The
   others don't: their game will offer to get that mod from the host.
3. Each player plugs in one controller (it plays as their player) and checks it works in the game's own menu.
4. The host double-clicks "Host a game.bat", types the number of players and presses Start in the game's menu.
   A window "Mario Party 3 online: codes" opens with an INVITE code: click Copy and paste it to the others in any
   chat (Discord, text message...). No router settings are needed.
5. Everyone else double-clicks "Join a game.bat", pastes the invite code, types their player number (2, 3 or 4,
   each different) and presses Start in the game's menu. Their codes window shows a REPLY code: Copy it and send it
   back to the host. The host pastes each reply code into the box in their codes window and clicks Add.
   (The old way still works too: the host's address instead of the invite code, with UDP port {port} forwarded.)
6. Everyone presses Start in the game's menu. A small box says "Waiting for players to join" / "Connecting to the
   host" until everyone is in; then the game starts on every PC at once and a note in the corner shows the input
   delay and the ping.
7. Play as usual: the host (player 1) goes through the menus; on the character screen each player picks with their
   own controller. Play at least one full board turn and one minigame.

What you might see
- "Waiting for Player N ... s": that player's inputs are late (slow connection or their game froze). After 60 s
  everyone gets "Player N left: the online match has ended" and the game goes on offline.
- The codes window says "connected" per player once the PCs reach each other. If a player stays "reply code added,
  connecting ..." for a minute, the networks block it: send the logs from both PCs.
- Windows asks whether to let the game use networks: allow it (Private networks).
- A window "get the host's mods?" (Yes/No, players 2-4 only): your game's mods, mod options or
  game settings differ from the host's. Yes = the game downloads the host's mods (checked piece by piece), then a
  note says to close the game; close it, start "Join a game.bat" again and press Start: you now have the host's
  mods. Your old mod files and mod list are kept in the mods_backup folder. No = no match this time. Mods with a
  .dll (programs) are flagged in the window: only say Yes if you trust the host.
- The host plays on its own save file: a joining player's own save is not touched (their game uses a separate
  online save while connected).

Afterwards, send back from EVERY PC the newest folder in netplay-logs (it has the run's logs and a record of the
inputs; no ROM or personal files). The host's "autopsy-seat0.txt" says whether all the games stayed the same.
'''.format(port=PORT)


def copy_any(src, dst):
    if os.path.isdir(src):
        shutil.copytree(src, dst, dirs_exist_ok=True)
    elif os.path.exists(src):
        shutil.copy2(src, dst)
    else:
        print('  missing (skipped):', src)


def write_scripts(out):
    for name, text in (('Host a game.bat', HOST_BAT), ('Join a game.bat', JOIN_BAT),
                       ('Step 4 - host only - add a test mod.bat', EXTRA_BAT)):
        open(os.path.join(out, name), 'w', newline='\r\n').write(text.replace('@PORT@', str(PORT)))
    open(os.path.join(out, 'How to test.txt'), 'w', newline='\r\n').write(GUIDE)


LAUNCHER = os.path.join(REPO, 'native', 'mp3_online', 'build', 'Mario Party 3 Online.exe')
PLAYER_NOTES = os.path.join(REPO, 'native', 'mp3_online', 'player')


def launcher_version():
    import re
    src = open(os.path.join(REPO, 'native', 'mp3_online', 'update.c'), encoding='utf-8').read()
    return re.search(r'#define LAUNCHER_VERSION "([^"]+)"', src).group(1)


def online_zip(zpath=None):
    """The players' zip. Returns its path."""
    ver = launcher_version()
    zpath = os.path.abspath(zpath or r'D:\Projects\mp3-online-test\Mario Party 3 Online %s.zip' % ver)
    if not os.path.exists(LAUNCHER):
        raise SystemExit('build the launcher first: native/mp3_online/build.ps1')
    notes = sorted(f for f in os.listdir(PLAYER_NOTES) if f.endswith('.txt'))
    with zipfile.ZipFile(zpath, 'w', zipfile.ZIP_DEFLATED) as z:
        z.write(LAUNCHER, 'Mario Party 3 Online/Mario Party 3 Online.exe')
        for f in notes:  # (Windows line ends, so Notepad shows them right everywhere)
            text = open(os.path.join(PLAYER_NOTES, f), encoding='utf-8').read().replace('\r\n', '\n')
            z.writestr('Mario Party 3 Online/' + f, text.replace('\n', '\r\n').encode('utf-8'))
    with zipfile.ZipFile(zpath) as z:  # nothing from the game in it, ever
        bad = [n for n in z.namelist() if n.lower().endswith(('.z64', '.n64', '.v64', '.dll', '.nrm'))]
    if bad:
        os.remove(zpath)
        raise SystemExit('refused: game files in the zip: %s' % bad)
    print('zip:', zpath, '(%.1f MB): launcher %s + %s' % (os.path.getsize(zpath) / 1e6, ver, ', '.join(notes)))
    return zpath


def main():
    args = sys.argv[1:]
    pos = [a for a in args if not a.startswith('--')]
    if '--online' in args:
        online_zip(pos[0] if pos else None)
        return
    out = os.path.abspath(pos[0] if pos else r'D:\Projects\mp3-online-test\package')
    os.makedirs(os.path.join(out, 'mods'), exist_ok=True)
    if '--scripts-only' in args:  # just the .bat files and the guide (works while the package's game is running)
        write_scripts(out)
        print('scripts refreshed:', out)
        return
    for name in PROGRAM:
        copy_any(os.path.join(GAME_DIR, name), os.path.join(out, name))
    open(os.path.join(out, 'portable.txt'), 'w').close()
    for name in SETTINGS + SETTING_DIRS:
        copy_any(os.path.join(APPDATA, name), os.path.join(out, name))
    for f in os.listdir(out):  # never a ROM copy, whatever its name
        if f.lower().endswith(('.z64', '.n64', '.v64')):
            os.remove(os.path.join(out, f))
    for f in ('mp3_netplay.nrm', 'mp3_netplay.dll'):
        shutil.copy2(os.path.join(REPO, 'mods', 'netplay', 'build', f), os.path.join(out, 'mods', f))
    json.dump({'enabled_mods': ['mp3_netplay'], 'mod_order': ['mp3_netplay'], 'latest_game_mode': ''},
              open(os.path.join(out, 'mods.json'), 'w'), indent=4)
    os.makedirs(os.path.join(out, 'netplay-files'), exist_ok=True)
    os.makedirs(os.path.join(out, 'netplay-logs'), exist_ok=True)
    shutil.copy2(os.path.join(REPO, 'mods', 'netplay', 'noise.txt'), os.path.join(out, 'netplay-files', 'noise.txt'))
    os.makedirs(os.path.join(out, 'netplay-files', 'step4'), exist_ok=True)  # the host-only test mod (our own mod)
    test_mod = os.path.join(REPO, 'mods', 'unlock_all', 'build', 'mp3_unlock_all.nrm')  # (the mods repo's)
    if os.path.exists(test_mod):
        shutil.copy2(test_mod, os.path.join(out, 'netplay-files', 'step4', 'mp3_unlock_all.nrm'))
    else:
        print('  no mods/unlock_all build here: the "add a test mod" step is left without its mod')
    write_scripts(out)
    print('package ready:', out)
    if '--zip' in args:
        zpath = out.rstrip('\\/') + '.zip'
        with zipfile.ZipFile(zpath, 'w', zipfile.ZIP_DEFLATED) as z:
            for root, _, files in os.walk(out):
                for f in files:
                    full = os.path.join(root, f)
                    rel = os.path.relpath(full, out)
                    if rel.startswith('netplay-logs' + os.sep) or f == 'last-join.txt' or f.lower().endswith(('.z64', '.n64', '.v64')):
                        continue
                    z.write(full, os.path.join(os.path.basename(out), rel))
        print('zip:', zpath, '(%.0f MB)' % (os.path.getsize(zpath) / 1e6))


if __name__ == '__main__':
    main()
