"""Zip the launcher for players (netplay Phase 4 step 2): "Mario Party 3 Online.exe" + "Read me.txt".

python -I np_launcher_pack.py [OUT=D:\\Projects\\mp3-online-test\\Mario Party 3 Online.zip]

Build the launcher first (native/mp3_online/build.ps1: it builds the netplay mod and packs it inside the .exe).
The zip holds no game files and no ROM: the launcher copies those from each player's own normal game.
"""
import os, sys, zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
EXE = os.path.join(REPO, 'native', 'mp3_online', 'build', 'Mario Party 3 Online.exe')

README = '''Mario Party 3 online
====================

You need: Mario Party 3: Recompiled installed and working on this PC (any version), with your own Mario Party 3
ROM (US).

1. Put "Mario Party 3 Online.exe" in any folder (for example a new folder on your Desktop) and double-click it.
   It keeps everything in a folder "MP3 Online" next to itself.
2. The first time, click Start (or Game settings): it makes a separate online copy of your game. Your ROM copy,
   settings, save and mods are copied on your own PC; the game program itself (27 MB) is downloaded from
   Mario Party 3: Recompiled's own GitHub page, in the version online play was tested with, so everyone in a match
   has the same one. If the launcher can't find your game by itself, it asks you to pick MarioParty3Recompiled.exe
   in your normal game folder. Your normal game and save are never changed.
   Online, the picture is 4:3 (Aspect Ratio "Original") on every PC: with widescreen, players with differently
   shaped windows would see different things.
   Check your controller once: click Game settings, look in the game's menu, then close the game.
3. HOST: pick "Host a game", the number of players, and click Start. A window with your INVITE code opens over
   the game: click Copy and send the code to the others in any chat. The match starts once everyone is in.
4. JOIN: copy the host's invite code, pick "Join a game", click Paste and click Start. That's all: the host's game
   gives you your player number.
   If you can't get in: the host clicks "Manual codes" in their invite window and sends you that longer code. Paste
   it, pick your player number (2, 3 or 4, each player a different one) and Start; a window then shows your REPLY
   code: send it to the host, who pastes it into their window and clicks Add.
5. If the host has mods you don't, a window asks whether to get them. Yes = they download; close the game when it
   says so, then click Start again in the launcher (it puts the mods in place first).

No router settings are needed (if the host's router allows it, the game opens its port by itself while hosting,
and closes it again). If Windows asks whether to let the game use networks, allow it (Private networks).
After a test, click "Open logs folder" and send the newest folder (it has no ROM and no personal files).
'''


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else r'D:\Projects\mp3-online-test\Mario Party 3 Online.zip'
    if not os.path.exists(EXE):
        raise SystemExit('build the launcher first: native/mp3_online/build.ps1')
    with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as z:
        z.write(EXE, 'Mario Party 3 Online/Mario Party 3 Online.exe')
        z.writestr('Mario Party 3 Online/Read me.txt', README.replace('\n', '\r\n'))
    print('zip:', out, '(%.1f MB)' % (os.path.getsize(out) / 1e6))


if __name__ == '__main__':
    main()
