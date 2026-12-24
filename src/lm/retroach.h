// RetroAchievements: the achievements earned here sent to the player's account (native/runtime/lm/retroach.cpp), and what
// the ACHIEVEMENTS tab shows of it (src/lm/overlay.cpp)
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    LM_RA_UNAVAILABLE,  // can't be used here (msg says why: no curl, Android, a test run)
    LM_RA_LOGGED_OUT,
    LM_RA_WORKING,      // logging in
    LM_RA_ONLINE,       // logged in, the server reached
    LM_RA_OFFLINE,      // logged in, the server not reached now: tried again in a while
    LM_RA_REFUSED,      // the server turned the login (or the kept token) down: log in again
};

typedef struct {
    int state;           // LM_RA_*
    int logged_in;       // a login is kept (its token)
    char user[64];       // the account's name (shown in the tab, never logged)
    char msg[256];       // what the tab says about it
    uint32_t points;     // the account's Casual points (0: not known)
    int session;         // a game session is open on the server (the game is running)
    int counted;         // the counts below are known: a session listed the account's unlocks since the login
    int on_account;      // achievements earned here that the account has
    int waiting;         // ... earned here, not on the account yet
    int unplaced;        // ... earned here that have no place in the set (not sent)
} LmRaStatus;

// once the settings are known: the thread (game: the game's process, which opens a session and sends; else the launcher's,
// which logs in and out)
void lm_ra_start(const char* settings_path, int game);
// a login, done on the thread; its number for lm_ra_login_outcome (0: not taken, RetroAchievements isn't available here)
unsigned lm_ra_login(const char* user, const char* password);
int lm_ra_login_outcome(unsigned n, char* msg, int cap);   // 0 not done yet, 1 logged in, -1 not (msg: why)
void lm_ra_logout(void);
void lm_ra_status(LmRaStatus* out);
void lm_ra_earned(void);   // (lm/achievements.cpp) one was just earned

#ifdef __cplusplus
}
#endif
