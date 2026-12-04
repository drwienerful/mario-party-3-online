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

You need: Mario Party 3: Recompiled installed and working on this PC, with your own Mario Party 3 ROM (US).

1. Put "Mario Party 3 Online.exe" in any folder (for example a new folder on your Desktop) and double-click it.
   It keeps everything in a folder "MP3 Online" next to itself.
2. The first time, click Start (or Game settings): it makes a separate online copy of your game (the game program,
   your ROM copy, settings, save and mods, copied on your own PC; nothing is downloaded). If it can't find your
   game by itself, it asks you to pick MarioParty3Recompiled.exe in your normal game folder. Your normal game and
   save are never changed.
   Check your controller once: click Game settings, look in the game's menu, then close the game.
3. HOST: pick "Host a game", the number of players, and click Start. A "codes" window opens over the game:
   click Copy and paste your INVITE code to the others in any chat. Each player sends you a REPLY code: paste it in
   the box and click Add. The match starts once everyone is in.
4. JOIN: pick "Join a game", click Paste (with the host's invite code copied), pick your player number (2, 3 or 4,
   each player a different one) and click Start. The "codes" window shows your REPLY code: click Copy and send it
   to the host.
5. If the host has mods you don't, a window asks whether to get them. Yes = they download; close the game when it
   says so, then click Start again in the launcher (it puts the mods in place first).

No router settings are needed. If Windows asks whether to let the game use networks, allow it (Private networks).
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
