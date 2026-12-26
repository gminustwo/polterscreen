Polterscreen - Luigi's Mansion (Nintendo 3DS) on PC, on one screen, without an emulator
=======================================================================================

The game's code runs as native code that is built on your PC from your own copy of the
game. A small 3DS runtime of its own stands in for the console: no emulator is involved.
Nothing of the game comes with this program. The game runs on one screen: the 3DS's top
screen fills yours, and nothing needs a touch screen.

You need
--------
- A decrypted dump of Luigi's Mansion (Nintendo 3DS), the North American release: a .3ds, .cci
  or .cxi file, or one compressed by Azahar (.zcci, .zcxi), which is read as it is. It plays in
  English, French or Spanish.
- A graphics card with Vulkan 1.3.
- About 1 GB of free space and an internet connection for the first build (it downloads
  the build tools: Zig, capstone and, on Windows, Python; about 105 MB).

First start
-----------
1. Windows: unpack the zip anywhere you can write to and start polterscreen.exe.
   Linux / Steam Deck: make the AppImage executable and start it.
2. GAME tab, "Game file": choose your dump with Browse... or type its path.
3. "Build the native code". This takes a few minutes the first time, then it is done.
4. Play.

The same menu opens in the game with F1, or Back + Start on a controller. The launcher comes
back when the game closes.

polterscreen-direct.exe, beside polterscreen.exe, starts the game straight away, without the
launcher: use it for a desktop shortcut, Steam or a frontend. When the game cannot start yet
(no game file, or the native code needs building), it opens the launcher. On Linux the
launcher makes polterscreen-direct.sh beside the AppImage once the native code is built.

Updates
-------
When a new version is out, the launcher's GAME tab says so when it starts. "Update now"
downloads it and replaces this program's files where they are (the same folder or the same
AppImage), then starts the new version. Your saves, settings, mods and the native code are
kept. "What's new" opens the release's page.

Your files
----------
Everything goes in the user folder ("Open the user folder" on the GAME tab): user\ beside
polterscreen.exe, user/ beside the AppImage on Linux. It holds your saves (native-save/polterscreen/savedata/:
GC_S00.bin to GC_S02.bin), settings, logs, save states, the native code and its build tools. To bring saves from a 3DS or an emulator, use "Import saves..." and choose the
folder they are in (a Checkpoint or JKSM backup, or the emulator's folder); your current
saves are kept in lm/save-backups.

Controls
--------
Controller (the CONTROLS tab rearranges it):
  Move: left stick              Aim: right stick, or the controller's gyro
  Poltergust 3000: RT draws in, LT blows out       Flashlight off: hold A
  Open, shake, talk: Y          Search: X          Walk sideways: hold B      Pause: Start
  Game Boy Horror: Back opens it and puts it away, LB and RB change its page, the D-pad its floor, A zooms
  Settings: Back + Start        Save state: Back + RB     Load state: Back + LB
  Fast-forward: hold the right stick's click
Keyboard and mouse (change the keys in the menu's CONTROLS tab):
  Move WASD or the arrows       Aim the mouse      Draw in left button or E   Blow out right button or Q
  Flashlight off, choose F      Open, shake, talk R       Search V            Walk sideways, back Space
  Game Boy Horror M             Pause Tab          Settings F1
  Save state F5, load state F8  Fast-forward: hold G      Fullscreen F11
The picture fills 16:10, 21:9 and 32:9 screens with more of the rooms; the HUD keeps its shape in
the corners.

Licenses
--------
Polterscreen is free software under the GNU GPL version 3 or later (LICENSE-GPL-3.0.txt). The
parts from the Samus Returns port it grew from are GPL 2.0 or later
(LICENSE-GPL-2.0.txt). zstd, which reads compressed game files, is BSD (LICENSE-zstd.txt).
shaderc, which compiles the game's vertex shaders for the graphics card, is Apache 2.0 (in
the Windows zip: LICENSE-shaderc.txt). Dear ImGui and AMD FidelityFX FSR 1 are MIT. The
system archives in sysdata/ (the Mii data, the bad word list, the font) are free
replacements, described in sysdata/README.md; the font's license is
sysdata/OFL-Montserrat.txt. The Linux AppImage also holds MHGU Recomp's second display code
(MIT, LICENSE-MHGU-Recomp.txt).
Luigi's Mansion belongs to Nintendo; this program contains none of it.
