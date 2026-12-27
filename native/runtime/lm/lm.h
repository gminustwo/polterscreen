/* Luigi's Mansion's own part of Polterscreen: the player's settings, the single screen, the camera, the cheats, the mods.
 * C interface for the runtime; the parts live in runtime/lm/ (C++, sharing src/lm's headers). */
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "../release.h"   /* the game's addresses in the running release */
#ifdef __cplusplus
extern "C" {
#endif

/* Reads the launcher's settings (user/lm/settings.ini, [General]) into the settings overlay (overlay_host.cpp), which
   publishes them: the single-screen presentation's options, the extras, the frame rate. Missing keys keep the main
   build's defaults. Returns 0 when the file was read. */
int lm_settings_load(const char *path);
/* Game frame rate the settings ask for (30, 60, 90, 120 or 144). */
int lm_settings_frame_rate(void);
/* The game's language (a 3DS system language: 1 English, 2 French, 5 Spanish) and the console region (1 USA) */
int lm_settings_language(void);
int lm_settings_region(void);
/* 3DS mode (the Game tab's, off by default): once the settings are read, 1 when the game plays so (both screens, the
   3DS's 5:3 view, the HUD on the touch screen; the caller sets the screens) */
int lm_original_3ds_start(void);
int lm_settings_aspect_4_3(void);            /* 4:3 mode as played (not in 3DS mode): the window opens 4:3 */
void lm_state_quick_save(void);             /* state.c: the settings' Quick save and Quick load (main thread) */
void lm_state_quick_load(void);
const char *lm_state_message(void);          /* state.c: "Saved", "Loaded"... once, for the screen */
int lm_fxaa(void);                           /* FXAA on the game's picture (#51) */
int lm_smooth_packs(void);                   /* texture packs' textures filtered smoothly (#51) */
float lm_gc_colors(void);                    /* the world's warm colors toward the GameCube game's: strength, 0 off */
int lm_grade(float *v);                      /* brightness, contrast, saturation into v[0..2] (#25); 0 when all are 1 */
float lm_gyro_scale(void);                   /* the controller's gyro to the console's (0: off) */
int lm_amiibo_placed(unsigned char id[8]);  /* lm/amiibo.cpp: the amiibo on the NFC reader (its id), 1; none: 0 */
void lm_amiibo_set(int mask);        /* overlay_host.cpp: the lab's amiibo list turned a function on or off (1 Luigi, 2 Boo, 4 Toad, 8 Mario): saved */
/* ui.cpp: the mouse while the lab's amiibo list is up: its own (1). top, bottom: the screens' places in the window (bottom NULL:
   one screen) */
int  lm_amiibo_list_click(float wx, float wy, const float top[4], const float bottom[4], int pressed);
void video_top_rect(float w, float h, float out[4]);   /* video.c: the top screen's place in a window of w x h, either layout */
float lm_mouse_scale(void);                  /* the mouse's movement to the right stick's */
float lm_bloom(void);                        /* the player's Bloom setting, 1 = the game's glow as drawn */
int lm_hdr(float *peak, float *paper);       /* HDR on; its brightness in nits (0 = the display's) */
/* stereoscopic 3D (#17): 0 off, 1 side by side at half width (each eye squeezed into half the window: 3D TVs, Acer
   SpatialLabs), 2 side by side at full width (each eye half the window at its own shape: VR viewers, a double-wide
   window); *depth the 3DS's 3D slider (0..1), *swap the eyes swapped (the right eye on the left) */
int lm_stereo(float *depth, int *swap);
int  lm_settings_save(void);           /* the overlay's player settings back into the settings file; 0 when written */
/* Co-op (uds.c, uds_online.c; the menu's CO-OP tab): the console's user name as the game reads it (settings.ini player_name,
   at most 10 characters, as of the start; "Player" when none is given); the hosts a search asks besides this network's
   (join_address, "host[:port],..."); online rooms: online_mode (0 off, 1 direct first, 2 private relay only),
   online_public (this copy's rooms listed for everyone), room_code (a room to join; empty: the public rooms show) */
const char *lm_settings_player_name(void);
void lm_settings_join_address(char *out, size_t size);
int  lm_settings_online_mode(void);
int  lm_settings_online_public(void);
void lm_settings_room_code(char *out, size_t size);
const char *lm_settings_file(void);    /* settings.ini */

/* polterscreen's exit code asking the launcher to start it again (the overlay's Restart) */
#define LM_EXIT_RESTART 75
/* ... and to open its window (the overlay's Quit to the launcher, in a game started without it: launcher.cpp) */
#define LM_EXIT_LAUNCHER 76

/* ---- Discord Rich Presence (discord.cpp; the Game tab's setting). Not in the Android app. ---- */
void lm_discord_start(int launcher);         /* the connection to the Discord app: the launcher's ("In the launcher") or the game's */
void lm_discord_hold(int held);              /* the launcher while the game runs: its presence cleared, its connection closed */
void lm_discord_tick(void);                  /* main.c, every 2 s on the main thread: what the game is at (lm_presence) */
void lm_discord_stop(void);                  /* the end: the presence cleared */
/* screen.cpp: what the player is doing, in words ("Exploring the mansion"), and a second line or "" ("In the Parlor") */
void lm_presence(char *details, int details_size, char *state, int state_size);
/* Bug reports from the game's menu (launcher.cpp, the REPORT tab): its user folder at the start, each frame's news
   for the menu (overlay_host.cpp), and a report under way stopped when the game closes */
void lm_report_game_start(const char *user_dir);
void lm_report_tick(void);
void lm_report_stop(void);
/* Save sync with the player's own save server (save_sync.cpp; recomp_saves/recomp_saves_c.h for the rest): on when
   user_dir has save_server.json and this is no test run (input_none: --input=none). 1 when on. */
int  lm_save_sync_start(const char *user_dir, int input_none);

/* ---- game mods (mods.cpp, layered_fs.cpp; the launcher's Mods and Textures tabs) ---- */
/* The user folder (ending in '/'), settings.ini and polterscreen's folder; then, before the dump is read, the enabled
   mods and texture packs (the packs only when none were given with --texture-pack) */
void lm_mods_init(const char *user, const char *settings, const char *exe);
void lm_mods_boot(int packs_given);
int  lm_mods_exheader(uint8_t *ex, size_t size);             /* 1: the first mod's exheader.bin is in ex */
int  lm_mods_code(uint8_t **code, uint32_t *size, uint32_t room);   /* 1: changed (code.bin, IPS, BPS), -1: does not fit */
/* The RomFS the game reads: the dump's level-3 image, or one rebuilt with the mods' files (lm_romfs_layered) */
int      lm_romfs_open(const char *dump, uint64_t offset, uint64_t size);
int      lm_romfs_layered(void);
uint64_t lm_romfs_size(void);
size_t   lm_romfs_read(uint64_t offset, size_t length, uint8_t *out);
/* A read of the game file for the game failed (fs.c, lm_romfs_read): the log names the file and why (dump_error) */
void     lm_romfs_read_failed(uint64_t offset, uint64_t length);

/* ---- the game's code (game.cpp): its hooks, once the native code is loaded ---- */
void lm_game_install(void);

/* ---- the scene, from the files the game loads (layered_fs.cpp): screen.cpp ---- */
void lm_scene_note(const char *path);

/* ---- the single screen (screen.cpp) ---- */
/* each presented frame: the view's aspect eased toward the window's, and where the top screen goes in a w x h window
   (x, y, w, h); single: the single screen is shown (not 3DS mode's two) */
void lm_view_frame(int single, double now, float w, float h, float top[4]);
void lm_view_layout(float w, float h, float top[4]);   /* the same place, nothing moved on */
int  lm_single(void);              /* the single screen is shown */
int  lm_original(void);            /* 3DS mode */
float lm_view_aspect(void);        /* the view's aspect now: 5:3 up to 32:9 */
int  lm_view_wide(void);           /* ...wider than the 3DS's */
int  lm_in_play(void);             /* Luigi can be moved: no menu of the game's, no cutscene, the settings closed */
/* ---- the game's interface on one screen (ui.cpp) ---- */
/* input.c, each VBlank, before the buttons reach the game: the Game Boy Horror's touch buttons on the controller. *buttons
   may lose and gain some, the circle pad *cx, *cy too; 1 while a touch is held for the game at *x, *y (touch-screen pixels) */
int  lm_ui_input(uint32_t *buttons, int *cx, int *cy, int *x, int *y);
/* the buttons kept from the game now, of these held (L, R, ZL and ZR on the file select, where they turn the tabs:
   lm/ui.cpp), each until let go; input.c asks for the pad's and for ZL and ZR's */
uint32_t lm_ui_withhold(uint32_t held);
int  lm_call_inset(float dst[4], float src[4]);   /* a call answered: E. Gadd's picture from the touch screen, in the map's corner */
int  lm_ui_open(void);             /* the Game Boy Horror is open over the view: the buttons and sticks are its own */
int  lm_panel_touch(float wx, float wy, float ww, float wh, int *tx, int *ty);   /* the mouse on a panel: the touch-screen point under it */
void lm_texts_frame(void);         /* texts.cpp: the game's words about the 3DS's controls */
int  lm_texts_lend(uint32_t number, const char *words, uint32_t saved[2]);   /* texts.cpp: message `number` says `words` until returned */
void lm_texts_return(uint32_t number, const uint32_t saved[2]);
uint32_t lm_texts_kept(void);      /* texts.cpp: 256 bytes of the game's memory for the port's own (in save states) */
int  lm_texts_plain(uint32_t number, char *out, int cap);   /* texts.cpp: a message's words, its codes left out (0: none) */
uint32_t lm_texts_file(void);      /* texts.cpp: the message file loaded, or 0 */
void lm_pad_combo_fired(void);     /* video.c: a save-state combo went off (its buttons do nothing else) */
/* ---- the buttons' names and icons (glyphs.cpp, font_glyphs.cpp) ---- */
int  lm_input_keyboard_active(void);   /* ...from the keyboard or the mouse */
int  lm_input_pad_active(void);    /* the last input came from a gamepad */
void lm_input_device(int pad, int sdl_type);   /* video.c: the input just used (0 = keyboard/mouse) */
void lm_input_bindings_changed(void);
int  lm_settings_choose(void);     /* the SDL button that chooses in the port's settings menu (a Nintendo pad's right one), and goes back */
int  lm_settings_back(void);
int  lm_glyph_sheet(const uint8_t *level0, uint32_t w, uint32_t h, int fmt);   /* pica_vk.c: a texture of the game's with a button's picture (1 on), or 0 */
void lm_glyph_patch(int sheet, uint8_t *rgba, uint32_t w, uint32_t h);
/* ...and before it, for a texture pack's: the characters its font lacks, from the game's sheet (level0, gw x gh), into out */
void lm_glyph_fill(int sheet, const uint8_t *level0, uint32_t gw, uint32_t gh, const uint8_t *pack, uint8_t *out, uint32_t w, uint32_t h);
/* a sheet no pack replaces: its key for lm_texture_take, which gives its large picture (lm_glyph_take: 1, 0 not one of these) */
uint64_t lm_glyph_key(int sheet);
int  lm_glyph_take(uint64_t key, const uint8_t **rgba, uint32_t *w, uint32_t *h);
unsigned lm_glyph_version(void);
unsigned lm_glyph_version_of(int sheet);
const char *lm_pad_label(int button);   /* a pad button's (or PAD_TRIGGER_*'s) short name on the device in use: "LT", "RS", "View" ... */

/* ---- cheats (cheats.cpp) ---- */
void lm_cheats_frame(double now);   /* each VBlank */
void lm_amiibo_frame(void);         /* the game's thread, each frame: the launcher's amiibo functions (lm/amiibo.cpp) */
void lm_achievements_load(const char *settings_path);   /* lm/achievements.cpp: earned ones, beside settings.ini */
void lm_achievements_frame(int mansion);   /* the game's thread, each frame: what happened in play */
void lm_achievements_rebase(void);         /* a save state loaded: no event in what it holds */
int lm_achievement_count(void);
int lm_achievement_info(int i, const char **title, const char **description, int *points, int *tracked, long long *when);
int lm_achievement_toast(float *age);
uint32_t lm_achievement_set_id(int i);      /* its achievement in RetroAchievements' set */
void lm_ra_start(const char *settings_path, int game);   /* lm/retroach.cpp (src/lm/retroach.h): RetroAchievements */
void lm_player_frame(void);         /* the game's thread, each frame: the cheats made, the player read for the rumble */
struct CPU;
void lm_run_now(struct CPU *c);     /* lm/camera.cpp: from a call hook, the hooked function run to its return now */
int lm_game_hook(struct CPU *c);

/* ---- the saves' folder (launcher.cpp) ---- */
const char *lm_save_default(void);   /* where the saves are when PWR_SAVE_DIR names no other: this game's own folder in user/native-save */
void lm_save_own(void);              /* the saves of before copied there, once */

/* ---- texture packs (textures.cpp; Azahar's custom textures, as the emulator-based build loads them) ---- */
int  lm_textures_add_pack(const char *dir);   /* the enabled packs, highest priority first, before the game starts */
void lm_textures_start(void);
int  lm_textures_active(void);
/* pica_vk: new bytes of a texture (level 0, w x h, PICA format; content = its hash of all levels): the pack's hash when
   a pack replaces it (its PNG then loads on a worker), else 0. *pending: not known yet (a worker works out the legacy
   hash); ask again later with the same content. */
uint64_t lm_texture_find(const uint8_t *level0, uint32_t w, uint32_t h, int fmt, uint64_t content, int *pending);
/* "Dump game textures" (#64, settings.ini [native] dump_textures; the game's start reads it): the renderers offer a
   texture to lm_texture_dump (as lm_texture_find) when its bytes are new or its dump_gen is not g_lm_dump_gen, which
   is 0 while not dumping and changes each time dumping starts. Each is written once, on a worker. */
extern volatile unsigned g_lm_dump_gen;
void lm_textures_set_dump(int on);
/* "Preload textures" (settings.ini [native] preload_textures): every pack texture loaded ahead and kept (textures.cpp) */
void lm_textures_set_preload(int on);
void lm_texture_dump(const uint8_t *level0, uint32_t w, uint32_t h, int fmt, uint64_t content);
unsigned lm_textures_dumped(void);   /* this session's, including those already in the folder */
/* pica_vk: what prepares a replacement's upload on the workers (make: pixels -> its own handle, any thread; drop: a
   handle never taken). Not with PWR_TEXPACK_SYNC=1. */
void lm_textures_set_stager(void *(*make)(const uint8_t *rgba, uint32_t w, uint32_t h), void (*drop)(void *staged));
/* The replacement's RGBA rows (in pica_vk's order): 2 with its prepared upload in *staged (the caller's now), 1 with
   the pixels only (the caller uploads them; always when !want_staged), 0 while loading or being prepared, -1 when it
   cannot be read */
int  lm_texture_take(uint64_t key, int want_staged, void **staged, const uint8_t **rgba, uint32_t *w, uint32_t *h);
void lm_texture_done(uint64_t key);          /* uploaded: the pixels may go */
/* A copy of the replacement's RGBA rows (pica_vk's order: bottom-up), malloc'd for the caller: 1, 0 while loading, -1
   when it cannot be read (gui_assets.cpp: the game's atlases) */
int  lm_texture_copy(uint64_t key, uint8_t **rgba, uint32_t *w, uint32_t *h);

/* layered_fs.cpp: a RomFS file by its path (with the game mods' files), malloc'd for the caller; NULL if not there */
uint8_t *lm_romfs_file(const char *path, size_t *size);
void lm_textures_stats(unsigned *textures, unsigned *loaded, unsigned *failed);

/* kernel.c: the calling thread below the game's, for work no frame waits for (texture decodes, scans, cache saves) */
void k_background_thread(void);

#ifdef __cplusplus
}
#endif
