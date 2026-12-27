// Achievements (2026-12-24, the user: "add retro achievements. there is a pdf on the desktop with all of them from the
// gamecube game. match those events in this game"): RetroAchievements' set for the GameCube game, its 49 achievements with
// their names, descriptions and points, earned here in the 3DS game. Kept by polterscreen in user/lm/achievements.ini, and
// sent to the player's RetroAchievements account once they log in (lm/retroach.cpp: Casual mode, as RetroAchievements
// allows ports since 2026-12-06; each one's place in the set is its set_id). As there, one is earned when it happens in
// play, not for what a save file already holds, and not while a cheat is on.
//
// Read on the game's thread each frame (ui.cpp, after the screens are looked at): the game's progress record and its event
// variables, compared with the frame before; a new file, a save state loaded or the title starts the comparison again.
// What is known of the game so far (tools: work/tools, the session's notes):
//   - the progress record at 0x4C3FE4 (its saved copy in the save file's third block, 0x4D625C): the elements' medals at
//     +0x359 (fire bit 5, water bit 7, ice bit 6), Mario's things at +0x362 (hat bit 4, star 5, glove 6, shoe 7) and
//     +0x363 bit 0 (the letter) - each found by setting it and seeing the Game Boy Horror's Items page show that one;
//   - the GameCube game's event flags and variables (GCFlagsVar, the object at *0x4B8CF8: +0 the flags' words, +8 the
//     variables, 8 bytes each: a type, then the value): variable 36 is the Boos caught (0 to 1 with the user's first, the
//     Game Boy Horror's 1/50), 32 the ghosts caught.
// The rest of the set waits on more of the game's records (the portrait ghosts and bosses, the Hidden Mansion, the
// ending's rank, ghost battles): listed, shown as not tracked yet.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <mutex>
#include <string>
#include "lm.h"
#include "lm/cheats.h"
#include "lm/ini.h"
#include "lm/retroach.h"
#include "cpu.h"
extern "C" uint32_t k_region_state(uint32_t addr);   // kernel.c

extern "C" uint32_t lm_cheats_counted(void);   // lm/cheats.cpp
namespace {

enum class Kind {
    None,       // not tracked yet
    ProgBit,    // a bit of the progress record set
    BooCount,   // the Boos caught reaching a number
};

struct Achievement {
    const char* key;
    const char* title;
    const char* description;
    int points;
    Kind kind;
    uint32_t a, b;   // ProgBit: offset, bit; BooCount: the number
    uint32_t set_id; // its achievement in RetroAchievements' set (lm/retroach.cpp; from the set's page, 2026-12-24)
};

// RetroAchievements' order (the set's display order)
constexpr Achievement List[] = {
    {"musical_madness", "Musical Madness", "Hear Totaka's Song", 0, Kind::None, 0, 0, 438141},
    {"long_way_to_mastery", "A Long Way to Mastery", "Disappoint Professor E. Gadd twice in the tutorial without leaving", 1, Kind::None, 0, 0, 438142},
    {"ghost_bustin", "Ghost Bustin'", "Make Professor E. Gadd proud by catching at least 10 ghosts in the tutorial", 2, Kind::None, 0, 0, 438143},
    {"mansion_express", "Mansion Express", "Warp to the Foyer", 1, Kind::None, 0, 0, 406781},
    {"freaky_ghost_baby", "Uh, Freaky Ghost Baby", "Capture Chauncey", 3, Kind::None, 0, 0, 427090},
    {"mario_is_missing", "Mario Is Missing!", "Capture Neville, Lydia and Chauncey, then obtain Chauncey's key within the first 7 minutes of a Hidden Mansion run", 10, Kind::None, 0, 0, 437955},
    {"boosting_out", "BOOsting Out!", "Set free a hoard of Boos that have been locked away for good", 3, Kind::None, 0, 0, 438144},
    {"boosting_confidence", "BOOsting the Confidence", "Capture 5 Boos", 2, Kind::BooCount, 5, 0, 438145},
    {"burn_it_all_down", "Burn It All Down!", "Unlock the ability to use fire with your Poltergust", 3, Kind::ProgBit, 0x359, 5, 438146},
    {"squeaky_clean", "Squeaky Clean", "Find Mario's Hat, you better keep an eye on it!", 3, Kind::ProgBit, 0x362, 4, 438149},
    {"new_gardener", "The New Gardener", "Unlock the ability to use water with your Poltergust", 4, Kind::ProgBit, 0x359, 7, 438148},
    {"glow_up", "Glow Up", "Capture Bogmire", 5, Kind::None, 0, 0, 427088},
    {"speedrun_ready", "Speedrun Ready", "Capture Bogmire in a single ghost battle without letting him break free", 25, Kind::None, 0, 0, 435221},
    {"you_got_mail", "You Got Mail", "Find Mario's Letter, you better keep an eye on it!", 5, Kind::ProgBit, 0x363, 0, 438150},
    {"key_to_fitness", "The Key to Fitness", "Find the first floor shortcut key", 1, Kind::None, 0, 0, 406689},
    {"dinner_served_cold", "Dinner Is Served Cold Today", "Unlock the ability to use ice with your Poltergust", 5, Kind::ProgBit, 0x359, 6, 438147},
    {"gold_inside_the_moon", "The Gold Inside the Moon", "Find Mario's Star, you better keep an eye on it!", 5, Kind::ProgBit, 0x362, 5, 438151},
    {"bowsers_best_buddy", "Bowser's Best Buddy", "Find Mario's Glove, you better keep an eye on it!", 5, Kind::ProgBit, 0x362, 6, 438152},
    {"dangerous_territory", "Stepping in Dangerous Territory", "Find Mario's Shoe, you better keep an eye on it!", 5, Kind::ProgBit, 0x362, 7, 438153},
    {"ice_dreams", "Ice Dreams", "Capture Boolossus", 5, Kind::None, 0, 0, 427086},
    {"boold_of_you", "BOOld of You to BOOll up Like That", "Freeze at least 10 Little Boos at once using an ice ball during the Boolossus fight", 5, Kind::None, 0, 0, 439012},
    {"telephone_prank", "Telephone Prank", "Learn about Uncle Grimmly and successfully escape a pack of ghosts", 2, Kind::None, 0, 0, 439013},
    {"stealthy", "Stealthy", "Capture the 3 Speedy Spirits that can only be found during the blackout", 5, Kind::None, 0, 0, 427092},
    {"final_laugh", "The Final Laugh", "Obtain the Spade Key and gain access to the Secret Altar", 2, Kind::None, 0, 0, 439011},
    {"its_lit", "It's Lit", "Turn on the lights in every possible area in the mansion", 5, Kind::None, 0, 0, 437957},
    {"art_emporium", "Luigi's Art Emporium", "Collect all 19 Big Pearls before capturing King Boo", 25, Kind::None, 0, 0, 427081},
    {"boo_ya_gonna_call", "BOO Ya Gonna Call?", "Capture all 50 Boos before capturing King Boo", 5, Kind::BooCount, 50, 0, 424311},
    {"green_thumb", "Mr. Green Thumb", "Earn a gold diamond after taking excellent care of the Boneyard plant", 2, Kind::None, 0, 0, 409983},
    {"crowned_the_victor", "Crowned the Victor", "Capture King Boo and beat the game", 10, Kind::None, 0, 0, 427076},
    {"penniless_plumber", "Penniless Plumber", "Beat the game with less than 4,999,999G on hand and earn the Rank H NEW Mansion", 25, Kind::None, 0, 0, 427084},
    {"real_mansion", "The REAL Mansion", "Beat the Hidden Mansion with at least 150,000,000G on hand and earn the Rank A NEW Mansion", 25, Kind::None, 0, 0, 427083},
    {"art_collector", "Art Collector", "Get a gold frame for every portrait ghost in the Gallery", 10, Kind::None, 0, 0, 427082},
    {"golden_child", "The Golden Child", "Capture Chauncey in the Hidden Mansion with at least 90 HP remaining", 25, Kind::None, 0, 0, 427077},
    {"graveyard_gauntlet", "Graveyard Gauntlet", "Capture Bogmire in the Hidden Mansion with at least 90 HP remaining", 10, Kind::None, 0, 0, 427078},
    {"afraid_of_unicorns", "Afraid of Unicorns", "Capture Boolossus in the Hidden Mansion with at least 90 HP remaining", 25, Kind::None, 0, 0, 427079},
    {"coroner_of_the_crown", "Coroner of the Crown", "Capture King Boo in the Hidden Mansion with at least 90 HP remaining", 25, Kind::None, 0, 0, 427080},
    {"double_crown", "Double Crown", "Capture King Boo in the Hidden Mansion", 10, Kind::None, 0, 0, 437382},
    {"high_dive_champion", "High Dive Champion", "Capture the Gold Mouse in the Sealed Room", 5, Kind::None, 0, 0, 427087},
    {"bricked_up", "Bricked Up", "Beat the game with all 61 Gold Bars collected in the Normal Mansion, or all 76 in the Hidden Mansion", 10, Kind::None, 0, 0, 427085},
    {"hidden_riches", "Hidden Riches", "Collect all 30 Emeralds, Sapphires, and Rubies in the Normal Mansion, or all 15 in the Hidden Mansion", 5, Kind::None, 0, 0, 438154},
    {"shiny_seeker", "Shiny Seeker", "Find 15 Silver Diamonds in the Hidden Mansion", 10, Kind::None, 0, 0, 427074},
    {"hide_and_squeak", "Hide and Squeak", "Find all 30 Silver Diamonds in the Hidden Mansion", 10, Kind::None, 0, 0, 424312},
    {"heart_thief", "Mr. Heart Thief", "Capture 3 ghosts within a single ghost battle in the Normal Mansion", 3, Kind::None, 0, 0, 437459},
    {"heartthrob", "Mr. Heartthrob", "Capture 5 ghosts within a single ghost battle in the Hidden Mansion", 5, Kind::None, 0, 0, 437069},
    {"inversion_exertion", "Inversion Exertion", "Capture a ghost while upside-down", 1, Kind::None, 0, 0, 435609},
    {"booring_to_see", "BOOrning to See Them Like That", "Use a certain element on a Boo to capture it faster", 1, Kind::None, 0, 0, 439014},
    {"absabootley", "Absabootley BOOtiful", "Deal at least 150 HP of damage and capture a Boo without letting it escape to another room", 50, Kind::None, 0, 0, 427089},
    {"makes_me_feel_good", "Makes Me Feel Good", "Deal at least 100 HP of damage and capture a portrait ghost in the Hidden Mansion in under 5 seconds", 10, Kind::None, 0, 0, 437956},
    {"double_grounded", "Double Grounded", "Capture both Henry and Orville in a single ghost battle without letting either break free", 25, Kind::None, 0, 0, 427075},
};
constexpr int Count = static_cast<int>(sizeof List / sizeof *List);
static_assert(Count == 49, "the set's 49");

constexpr uint32_t Progress = 0x4C3FE4, ProgressSize = 0xEF0;
constexpr uint32_t FlagsObject = 0x4B8CF8, BoosVar = 36;

std::mutex lock;
std::string path;
long long unlocked[Count];          // the time each was earned (seconds since 1970), 0 not yet
int toast_index = -1;               // the latest earned, for the overlay's notice
std::chrono::steady_clock::time_point toast_at;
std::atomic<int> rebase{1};         // the next frame in the mansion only notes what is there

bool Mapped(uint32_t a) { return a >= 0x100000 && k_region_state(a) != 0; }

int Boos() {
    const uint32_t o = rd32(FlagsObject);
    if (!Mapped(o)) return -1;
    const uint32_t vars = rd32(o + 8), n = rd32(o + 12);
    if (!Mapped(vars) || BoosVar >= n || n > 1024) return -1;
    return static_cast<int>(rd32(vars + 8 * BoosVar + 4));
}

bool Holds(const Achievement& a) {
    switch (a.kind) {
        case Kind::ProgBit: return (g_mem[Progress + a.a] >> a.b) & 1;
        case Kind::BooCount: return Boos() >= static_cast<int>(a.a);
        default: return false;
    }
}

void Save() {
    LmIni::File file(path);
    for (int i = 0; i < Count; i++) {
        if (unlocked[i]) file.SetNumber("Unlocked", List[i].key, static_cast<double>(unlocked[i]));
    }
    if (!file.Save()) std::fprintf(stderr, "[achievement] %s could not be written\n", path.c_str());
}

void Earn(int i) {
    const long long now = static_cast<long long>(std::time(nullptr));
    {
        std::scoped_lock hold{lock};
        if (unlocked[i]) return;
        unlocked[i] = now;
        toast_index = i;
        toast_at = std::chrono::steady_clock::now();
        Save();
    }
    std::fprintf(stderr, "[achievement] earned: %s (%d points)\n", List[i].title, List[i].points);
    lm_ra_earned();   // (sent to RetroAchievements when logged in)
}

}  // namespace

extern "C" void lm_achievements_load(const char* settings_path) {
    std::string p = settings_path ? settings_path : "user/lm/settings.ini";
    const size_t slash = p.find_last_of("/\\");
    path = (slash == std::string::npos ? std::string() : p.substr(0, slash + 1)) + "achievements.ini";
    LmIni::File file(path);
    int have = 0, points = 0;
    for (int i = 0; i < Count; i++) {
        unlocked[i] = static_cast<long long>(file.Number("Unlocked", List[i].key, 0.0));
        if (unlocked[i]) { have++; points += List[i].points; }
    }
    int tracked = 0;
    for (const Achievement& a : List) tracked += a.kind != Kind::None;
    std::fprintf(stderr, "[achievement] %d of %d earned (%d points); %d tracked\n", have, Count, points, tracked);
}

extern "C" void lm_achievements_rebase(void) { rebase.store(1, std::memory_order_relaxed); }

/// Each frame on the game's thread: `mansion` when the play's HUD is in the views (the title, the files and the lab start
/// the comparison again)
extern "C" void lm_achievements_frame(int mansion) {
    static bool had[Count];
    if (!mansion) {   // (between files and areas: what the next mansion holds is no new event)
        rebase.store(1, std::memory_order_relaxed);
        return;
    }
    if (!Mapped(Progress) || !Mapped(Progress + ProgressSize - 1)) return;
    bool now[Count];
    for (int i = 0; i < Count; i++) now[i] = Holds(List[i]);
    if (rebase.exchange(0, std::memory_order_relaxed)) {
        std::memcpy(had, now, sizeof had);
        return;
    }
    const bool cheating = lm_cheats_counted() != 0;   // (in co-op the session's, game options left out: lm/cheats.cpp)
    for (int i = 0; i < Count; i++) {
        if (now[i] && !had[i]) {
            if (cheating) std::fprintf(stderr, "[achievement] %s happened with a cheat on: not earned\n", List[i].title);
            else Earn(i);
        }
        had[i] = now[i];
    }
}

// ---- the overlay's view (its thread) ----
extern "C" int lm_achievement_count(void) {
    if (path.empty()) lm_achievements_load(nullptr);   // (the launcher, before the game has started)
    return Count;
}

extern "C" int lm_achievement_info(int i, const char** title, const char** description, int* points, int* tracked,
                                   long long* when) {
    if (i < 0 || i >= Count) return 0;
    *title = List[i].title;
    *description = List[i].description;
    *points = List[i].points;
    *tracked = List[i].kind != Kind::None;
    std::scoped_lock hold{lock};
    *when = unlocked[i];
    return 1;
}

/// Its achievement in RetroAchievements' set (0: none)
extern "C" uint32_t lm_achievement_set_id(int i) { return i >= 0 && i < Count ? List[i].set_id : 0; }

/// The latest earned while it is new: its index and how long ago (seconds); -1 when none
extern "C" int lm_achievement_toast(float* age) {
    std::scoped_lock hold{lock};
    if (toast_index < 0) return -1;
    *age = std::chrono::duration<float>(std::chrono::steady_clock::now() - toast_at).count();
    return toast_index;
}
