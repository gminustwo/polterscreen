# polterscreen: the runtime

`polterscreen` runs Luigi's Mansion (Nintendo 3DS) the way [Woohoo! Flight School](https://github.com/thefixinhixon/woohoo-flight-school)
runs Pilotwings Resort: the game's ARM code is native code recompiled from the player's own dump, and everything around it (the
3DS kernel, the system services, the PICA200 GPU, the DSP) is a small hand-written runtime instead of an emulator.

```
your dump --> tools/lm/recomp/build_module.py --> user/lm/recomp/lm_aot.dll   (what the launcher's "Build the native code" makes)
polterscreen --- loads the dump's .code, ExHeader and RomFS straight from the dump file (a compressed .zcci too)
             --- loads lm_aot and checks it (module version, sizeof(Ctx), SHA-256 of aot_runtime.h)
             --- runtime/dispatch.cpp: one host thread per guest thread, function to function through the module
             --- runtime/kernel.c, services.c, fs.c, gsp.c, dsp.c, pica*.c, video.c, input.c, motion.c, ir.c
```

The game's own part is `runtime/lm/`:

| File | What it does |
|---|---|
| `ui.cpp` | the game's interface on one screen: the touch screen's views drawn by the game in the top screen's picture, the Game Boy Horror on the controller |
| `camera.cpp` | the camera widened to the view's shape, the zoom, the gyro's aim |
| `screen.cpp` | the view's shape in the window |
| `glyphs.cpp` | the game's button pictures for the player's device |
| `texts.cpp` | the game's words about the 3DS's controls |
| `cheats.cpp`, `rumble.cpp` | the cheats; the controller's rumble |
| `launcher.cpp`, `overlay_host.cpp`, `settings.cpp` | the launcher, the settings menu, `user/lm/settings.ini` |
| `mods.cpp`, `layered_fs.cpp`, `textures.cpp` | game mods and texture packs |

Every play session writes a log of its own (`user/logs/`, `log.c`).
