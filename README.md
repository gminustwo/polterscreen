# Polterscreen

[![release](https://img.shields.io/github/v/release/gminustwo/polterscreen?filter=v%2A&sort=semver&display_name=tag&label=release&color=orange)](https://github.com/gminustwo/polterscreen/releases/latest)
[![downloads](https://img.shields.io/github/downloads/gminustwo/polterscreen/total?label=downloads&color=brightgreen)](https://github.com/gminustwo/polterscreen/releases)
[![Buy Me a Coffee](https://img.shields.io/badge/Buy%20Me%20a%20Coffee-support-FFDD00?logo=buymeacoffee&logoColor=black)](https://buymeacoffee.com/rengar)

*Luigi's Mansion* (Nintendo 3DS, 2018) on PC, made to play on a single screen, without an emulator: the game's own code,
recompiled from your copy into a native program. The 3DS's top screen fills your display at its shape (16:9, 16:10, 21:9 or
32:9). Nothing needs a touch screen: the mansion's map sits in a corner of the view, and the Game Boy Horror comes up over it on
a button.

Polterscreen holds nothing from the game. You supply your own decrypted dump of *Luigi's Mansion* (the North American release);
the launcher builds the native code from it once.

**Status: early.** The whole game has been played through on Windows, from the opening to King Boo, with all 50 Boos, and
parts of it on a Steam Deck and a Mac. The Hidden Mansion (after the ending) has not been played through yet.

## Features

- **One screen.** The game's camera sees your display's whole shape and draws the rooms out to its edges, and stops as far
  from a room's or a hallway's ends as a wide view needs, so it doesn't look past their walls. The HUD keeps its shape
  in the corners. Menus that used both 3DS screens are one picture.
- **The Game Boy Horror without touching**: its map is always in a corner of the view (which corner, how large and how solid are
  settings); one button opens it whole, and the controller changes its page and floor, zooms, moves the zoomed map and chooses
  ghosts and items. The mouse presses its buttons too.
- **Aim your way**: the right stick, the mouse, or the gyro of a controller that has one (all four directions).
- **Co-op with Gooigi** between two computers: the lab's **Play Co-op** on the same network by itself, or over the internet
  with a room code through a private relay (no router setup, and neither player sees the other's address). See
  [Playing co-op](#playing-co-op).
- **30 FPS as the game runs it, or 60, 90, 120 and 144 FPS** by frame interpolation (pictures between the game's frames).
- **Up to 4K internal resolution** (9x, 2160 lines) and beyond, FSR 1 upscaling, FXAA, anisotropic filtering, video presets;
  Vulkan or OpenGL.
- **HDR** (HDR10 or scRGB), with highlight and paper-white levels and a reset.
- **GameCube colors** (on by default): the rooms' warm light toward the GameCube game's, whites, skin and stone less
  yellow; off shows the 3DS game's own colors.
- Widescreen, 16:10, ultrawide up to 32:9 and a 4:3 mode, V-Sync, an FPS counter; stereoscopic 3D side by side.
  **3DS mode** shows both screens as the 3DS does, with the mouse as the stylus.
- **The game's button pictures follow your device**: an Xbox controller's letters, a PlayStation controller's symbols, a Nintendo
  controller's letters or your keyboard's keys, as you have them bound.
- A launcher, a settings menu (F1, or Back + Start on a controller), rebinding, rumble, save states (Back + RB saves, Back + LB
  loads), fast-forward (held), cheats (infinite health, infinite elements, walking twice as fast, no frights when a ghost
  appears, instant capture, and a hint for hitting Biff Atlas), a Boo checklist (the menu's BOOS tab: each of the 50, where
  it hides and whether your file has caught it), a log of every play session, in-game updates, game mods, and texture packs
  in Azahar's format.
- The launcher and the game open in a 16:9 window sized to your display (or fullscreen, with the DISPLAY tab's Fullscreen).
  The menu fills it: its tabs along a bar across the top, the page's rows on the left, what the chosen row does on a card
  at the right.
- **amiibo without an amiibo**: the game's four amiibo functions (Luigi, Boo, Toad, Mario) as switches. The lab's **amiibo**
  entry lists them in the game's own menu (the choose button turns one on or off), and the launcher's GAME tab has them too.
- **Achievements**: the 49 of [RetroAchievements](https://retroachievements.org/game/4325)' set for the GameCube game (its
  names, descriptions and points), earned as they happen in play and not while a cheat is on, with a notice when one is
  earned and an **ACHIEVEMENTS** tab listing them. They are kept in `user/lm/achievements.ini`, and log in to
  RetroAchievements at the top of that tab (in the launcher or in game) to have them sent to your account, to the GameCube
  set in Casual mode, as RetroAchievements allows for ports: ones earned before logging in or while offline go too. Log in
  with your name and password there, or with **Log in with your phone**: it shows a code for the phone's camera that opens
  a page on this computer (the phone on the same network), to type them on the phone. Only the login's token is kept (`user/lm/retroachievements.txt`), not your password; Log out deletes it. Needs curl (part of
  Windows 10 and 11). 10 are tracked so far: the fire, water and ice medals, Mario's five things, and 5 and 50 Boos; the
  others show as not tracked yet.
- English, French and Spanish.

## Play

1. Download the newest release for your system from
   [Releases](https://github.com/gminustwo/polterscreen/releases/latest): the Windows zip, the Linux AppImage (Steam Deck too),
   the macOS zip (Apple Silicon) or the Android APK.
2. Unpack it anywhere you can write to. Your saves, settings and logs go in a `user` folder beside the program (beside the
   AppImage on Linux; on a Mac in `~/Library/Application Support/polterscreen`, or in a `user` folder you make beside
   `polterscreen.app`). The Mac app is not notarized: the first time, choose **Open Anyway** in System Settings, Privacy &
   Security.
3. Start `polterscreen.exe` (or the AppImage). In the launcher's GAME tab, choose your decrypted dump of **Luigi's Mansion**, the
   North American release: a `.3ds`, `.cci`, `.cxi` or `.zcci` file. The launcher checks it and builds the native code (a few
   minutes, once). On Android, **Browse...** copies the game file into the app; the native code is built on a PC (**Build for
   Android** on its GAME tab), and **Import the native code...** takes the `recomp-android` folder it makes.
4. Press **Play**. `polterscreen-direct.exe`, which the launcher writes beside the program, starts the game without the launcher;
   so does **Skip the launcher**.

## Controls

| Action | Controller | Keyboard and mouse |
|---|---|---|
| Move | Left stick | W A S D (or the arrows) |
| Aim | Right stick, or the controller's gyro | The mouse |
| Draw in with the Poltergust 3000 | RT (R2) | Left button, or E |
| Blow out, use an element | LT (L2) | Right button, or Q |
| Flashlight off (hold); choose | A (Cross) | F |
| Walk sideways (hold); back | B (Circle) | Space |
| Open, shake, talk | Y (Triangle) | R |
| Search with the Game Boy Horror | X (Square) | V |
| Open or put away the Game Boy Horror; answer its call | Back (View, Create, -), when let go | M |
| In it: page | LB, RB | Left Shift, C |
| In it: floor, zoom, choose | D-pad, A | 1 to 4, F |
| Pause | Start | Tab |
| Settings | Back + Start | F1 |
| Save state / load state | Back + RB / Back + LB | F5 / F8 |
| Fast-forward (held, up to 3x) | Right stick click | G |
| Fullscreen | | F11 |

Every control can be bound to another button or key on the CONTROLS tab, where the face buttons, the gyro's and the mouse's
sensitivity, the rumble, the trigger press point and the stick's dead zone (5% by default) are too. The game's menus follow the
same layout as play; the settings menu itself always chooses with the bottom button (a Nintendo controller's right one). The
flashlight's behavior and how Luigi walks are the game's own options (its pause menu).

## Settings

The settings menu (F1, Back + Start) has these tabs:

- **GAME**: volume, 3DS mode (from the next start), punching bags that hit Biff Atlas when swung into him with the
  Poltergust (on by default; off, only a punched bag hits him, as in the original), quick save and load, restart, quit. In
  the launcher: the game file, the native code, the language, saves import, updates, and the amiibo functions (AMIIBO).
- **DISPLAY**: video presets, fullscreen, the display the game opens on (with two or more connected), widescreen, ultrawide, fill
  16:10, 4:3 mode, HDR, stereoscopic 3D, FXAA, smooth texture packs, GameCube colors, brightness, contrast and saturation, internal
  resolution, anisotropic filtering, upscaling, frame rate (30, 60, 90, 120, 144), V-Sync, the FPS counter, the menu's size; for
  slower computers, power-saving waits and the graphics API (Vulkan or OpenGL).
- **CO-OP**: your player name, the host's address for joining over the internet without a room, online play (private
  relay, direct first, or off), the room code of a friend's room, public rooms, and your own room's code.
- **HUD**: the HUD shown or hidden, its size, and whether it keeps to the middle 16:9 on ultrawide screens; the map in play (its
  corner, size and opacity, or off); the Game Boy Horror's size and how dark the game behind it is.
- **CONTROLS**, **MODS** (in `user/mods/game/`), **TEXTURES** (packs in `user/mods/textures/`, preloading, and dumping the game's
  own textures for making packs), **CHEATS**, **ACHIEVEMENTS** and **REPORT** (your session logs, and the bug report form).

## Playing co-op

The 3DS game's co-op needs a second 3DS with its own copy of the game; Polterscreen carries it between two computers, each
with its own copy of Polterscreen and of the game, over your network or over the internet through room codes.

- **Host:** in the lab, choose **Play Co-op**, then **Create a room**. The room's code shows under the game's box and in the
  menu (F1 or Back + Start, CO-OP tab): give it to your friend. When their name shows, press **Start**.
- **Join:** in the menu's CO-OP tab, type the code in **Room code**, close the menu, then in the lab choose **Play Co-op**,
  **Search for a room**. The host's name shows up there; choose it. You play as Gooigi.
- **Online play** (CO-OP tab) chooses how: **private relay** (the default: both players' play goes through the relay,
  and neither sees the other's address), **direct first** (the two computers connect straight to each other when they can,
  else through the relay; they may see each other's address), or **off** (this network only). **Public rooms** lists the
  rooms you create for everyone, so a friend can join without the code.
- On the same network no code is needed: Search for a room finds the host as on a 3DS. **Join address** takes a host's
  address on another network if you'd rather not use a room (the host's router must forward UDP port 46130).
- **Player name** (CO-OP tab) is the name the other player sees.

## Saves

Saves are in `user/native-save/polterscreen/savedata/` (the game's own files, `GC_S00.bin` to `GC_S02.bin`). **Import saves...** in the
launcher brings them from a 3DS backup (Checkpoint, JKSM) or a 3DS emulator's folder (Azahar, Citra, Lime3DS); the saves it
replaces go to `user/lm/save-backups/` first. Save states are in `user/states/` and load only into the build that made them.

## Known issues

- The Hidden Mansion has not been played through in Polterscreen yet.
- The Android app has not been tried on a phone or tablet yet.
- Co-op has been played in the lab and the Foyer so far, not yet through the rest of the mansion.
- On a Steam Deck, the first few seconds in a room whose shaders the Deck hasn't built yet run slower (they are kept for
  the next time). To skip that, copy `pwr_shaders.bin` from beside the program on a PC where you've played further to the
  same place on the Deck: the Deck then builds them all before the title, once (about 2.5 minutes for the whole game).
- With OpenGL (graphics without Vulkan 1.3), 60 FPS is the most that keeps up.
- The save import has not been tried yet.

## Reporting a problem

Bugs go on [Issues](https://github.com/gminustwo/polterscreen/issues/new/choose): pick **Bug report**, and the form asks for what
helps. The **REPORT** tab, in the launcher or in the game's menu (F1 or Back + Start), lists your session logs by date and time,
and its button opens the form in your browser and the logs folder beside it. Please check the open issues first, and report one
problem per issue. What to have at hand:

- **The version**: at the bottom of the launcher's GAME tab and on the log's first line, e.g. "Polterscreen 0.0.1". Newer
  versions may already fix it: the launcher offers updates.
- **What happened and where**: the room and floor, the area of the story (or a menu, a cutscene, the launcher) and the moment,
  whether it happens every time, and how to get there.
- **The session log (required)**: a bug report needs the log of the play session where the problem happened. Every start of the
  game writes a new one, named by the date and time it started (`polterscreen_2026-12-19_21-43-50.log`), and the newest 10 are
  kept: a later start writes a newer log and never overwrites this one. So if you started the game again afterwards, the newest
  log is from that later start: pick the right one by its date and time, and drag it into the issue. It's in the `logs` folder of
  your user folder (**Open the user folder** in the launcher opens it):
  - Windows: `user\logs` next to `polterscreen.exe` (or `%LOCALAPPDATA%\polterscreen\user\logs` if that folder can't be written)
  - Steam Deck / Linux: `user/logs` beside the AppImage (or `~/.local/share/polterscreen/user/logs` if that folder can't be
    written)
  - macOS: `~/Library/Application Support/polterscreen/user/logs` (or `user/logs` beside `polterscreen.app`)
  - Android: `Android/data/io.github.gminustwo.polterscreen/files/user/logs` (over USB from a PC)

  It lists your settings, your PC, the frame rate every 30 seconds, the screens you went through, and what the game was doing in a
  freeze or a crash. Your home folder is written as `%USERPROFILE%` or `~`, so you can attach it as it is.
- **Your setup**: the controller (and whether you start Polterscreen from Steam), your display and aspect ratio, the frame rate,
  a texture pack or mods if you use them, your PC's CPU and graphics card.
- **A screenshot or a short video** for anything you can see.

Ideas and feature requests go on
[Discussions > Feature Requests](https://github.com/gminustwo/polterscreen/discussions/categories/feature-requests) instead,
where others can upvote them; if someone asked already, upvote theirs.

## How it works

`tools/lm/recomp/` translates the game's ARM code (its `code.bin`, from your dump) into C++, built into a library the program
loads. `native/` runs it: the 3DS's operating system services, the graphics chip (PICA200) on Vulkan or OpenGL, the DSP's audio,
the motion sensors, the buttons and sticks, all in the program, with no 3DS system files. The touch screen's panels are drawn by
the game itself, in the top screen's picture and at its resolution (`native/runtime/lm/ui.cpp`), and the game's frames are
blended for the faster frame rates.

## Build

No dump is needed to build: the program holds nothing from the game. It needs CMake, Ninja, GCC or Clang, SDL2, the Vulkan
headers and loader, glslc (or glslangValidator), zstd, and libpng with zlib; online co-op also needs libdatachannel and its
libraries, which `tools/build_netdeps.sh <prefix>` builds from pinned sources (pass the prefix as `-DLM_NETDEPS=<prefix>`;
without it the build has co-op on the same network only). The version is `LM_NATIVE_VERSION` in `native/CMakeLists.txt`.

### Windows (MSYS2 UCRT64)

```sh
pacman -S --needed mingw-w64-ucrt-x86_64-{gcc,cmake,ninja,SDL2,zstd,libpng,vulkan-headers,vulkan-loader,shaderc}
cmake -S native -B build -G Ninja && cmake --build build -j 8
build/polterscreen.exe                      # from the UCRT64 shell; its user folder is build/user
python tools/package/windows.py build    # -> dist/polterscreen-<version>-windows-x64.zip
```

### Linux and the Steam Deck AppImage

```sh
sudo apt install cmake ninja-build g++ libsdl2-dev libvulkan-dev glslc libzstd-dev libpng-dev
cmake -S native -B build -G Ninja && cmake --build build
LINUXDEPLOY=<linuxdeploy AppImage> bash tools/package/appimage.sh build   # -> dist/polterscreen-<version>-x86_64.AppImage
```

The macOS app is built with `tools/package/macos.sh` on a Mac. The Android app (`native/android`) builds, but has not been tried on
a phone or tablet yet; the Switch part, from the ports this one is built on, has not been tried with this game.

### The native code by hand

```sh
python tools/lm/recomp/build_module.py --dump <dump.cci> --user <user folder> [--cxx clang++]
```

It needs Python 3 with capstone, and a C++ compiler. The library goes into `<user>/lm/recomp/`. It is code translated from the
game: keep it for your own use.

## Credits

Polterscreen is built on [3DNewLand](https://github.com/gminustwo/3DNewLand) and [msr2ds](https://github.com/gminustwo/msr2ds),
the native *Super Mario 3D Land* and *Metroid: Samus Returns* ports: their recompiler, 3DS runtime, renderer, launcher and menus.

## License

`native/` is GPL-3.0-or-later (`native/LICENSE`); `src/` and `tools/` are GPL-2.0-or-later (`license.txt`). Dear ImGui, AMD
FidelityFX FSR 1, RetroAchievements' rcheevos (`externals/rcheevos`) and Project Nayuki's QR Code generator
(`externals/qrcodegen`) are MIT. Online co-op uses libdatachannel and libjuice (MPL 2.0), usrsctp (BSD), plog (MIT) and Mbed
TLS (Apache 2.0); the packages carry each license beside the program. *Luigi's Mansion* belongs to
Nintendo; this project contains none of it and is not affiliated with Nintendo.
