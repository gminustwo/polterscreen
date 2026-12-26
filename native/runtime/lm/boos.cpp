// The BOOS tab (src/lm/boos.h): the game's 50 Boos, caught or not, in the file being played (2026-12-25, the user: "add a boo
// checklist tab to the menu that shows which boos you caught or didn't catch").
//
// The mansion's Boos are the map's TelesaInfo (map/map02.gar, JMP.gar: 35, in order, the first field each one's room), then
// Boolossus's 15. The game keeps one bit a Boo, in that order, from 0x4C4397 in its progress (the save file's block at
// 0x4D625C has it at the same place, +0x3B3): set when it is caught (the Kitchen's, the 6th, turned bit 5 on as it was
// caught; the count, the game's variable 36, follows the bits). Their names are the game's own words, so in its language:
// a Boo's lines are 4 messages from 7000 (the second, from 7001, starts "Name: "), Boolossus is 11115, the rooms are the
// names their title cards show (600 + floor, 0 1F to 3 B1; 604 on: each room's, read off the cards) and the Balcony 645.
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include "lm.h"
#include "cpu.h"
#include "lm/boos.h"

namespace {

constexpr GameAddr Caught{0x4C4397};   // 50 bits, the mansion's 35 then Boolossus's 15
constexpr uint32_t Names = 7001, NameStep = 4, BoolossusName = 11115, Balcony = 645, Floors = 600, RoomNames = 600;
constexpr int Mansion = 35, Boolossus = 15;
struct Where { uint8_t floor, room; };   // messages Floors + floor, RoomNames + room
// each Boo's room (TelesaInfo's: 0 1 3 4 5 8 9 10 12 13 14 21 22 24 25 27 28 33 34 35 38 39 40 46 47 48 50 52 55 56 57 61
// 63 66 67), as its floor and title card name
constexpr Where Rooms[Mansion] = {
    {0, 8},  {0, 7},  {0, 5},  {0, 6},  {0, 9},  {0, 10}, {0, 11}, {0, 12}, {0, 15}, {0, 14}, {0, 13}, {0, 20},
    {0, 21}, {1, 23}, {1, 24}, {1, 25}, {1, 26}, {1, 30}, {1, 29}, {1, 28}, {1, 31}, {1, 32}, {1, 33}, {1, 36},
    {1, 35}, {2, 39}, {2, 40}, {2, 41}, {2, 44}, {2, 43}, {2, 42}, {3, 48}, {3, 47}, {3, 49}, {3, 50},
};

std::mutex mutex;
LmBoo rows[LM_BOO_ROWS];
int caught_all = 0;
std::atomic<bool> loaded{false};

// a message's words, or what's before its first ':' (a Boo's name), trimmed; empty if there is none
std::string Message(uint32_t number, bool before_colon) {
    char b[256];
    if (!lm_texts_plain(number, b, sizeof b)) return {};
    std::string s = b;
    if (before_colon) {
        const size_t at = s.find(':');
        if (at == std::string::npos) return {};
        s.resize(at);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\xa0')) s.pop_back();
    while (!s.empty() && s.front() == ' ') s.erase(0, 1);
    return s;
}
void Put(char* to, size_t cap, const std::string& s) { std::snprintf(to, cap, "%s", s.c_str()); }

}  // namespace

extern "C" void lm_boos_frame(int is_loaded) {
    loaded.store(is_loaded != 0, std::memory_order_relaxed);
    if (!is_loaded) return;
    uint8_t b[7];
    std::memcpy(b, g_mem + static_cast<uint32_t>(Caught), sizeof b);
    const auto bit = [&](int i) { return (b[i >> 3] >> (i & 7)) & 1; };
    static uint32_t named_for = 0;   // (the names once a message file: a language or a mod changes them)
    const uint32_t file_now = lm_texts_file();
    std::scoped_lock lock{mutex};
    if (file_now && file_now != named_for) {
        named_for = file_now;
        for (int i = 0; i < Mansion; ++i) {
            std::string n = Message(Names + NameStep * static_cast<uint32_t>(i), true);
            if (n.empty()) { char d[16]; std::snprintf(d, sizeof d, "Boo %d", i + 1); n = d; }
            Put(rows[i].name, sizeof rows[i].name, n);
            Put(rows[i].floor, sizeof rows[i].floor, Message(Floors + Rooms[i].floor, false));
            Put(rows[i].room, sizeof rows[i].room, Message(RoomNames + Rooms[i].room, false));
        }
        LmBoo& z = rows[Mansion];
        const std::string n = Message(BoolossusName, false);
        Put(z.name, sizeof z.name, n.empty() ? "Boolossus" : n);
        Put(z.floor, sizeof z.floor, Message(Floors + 2, false));
        Put(z.room, sizeof z.room, Message(Balcony, false));
    }
    int all = 0;
    for (int i = 0; i < Mansion; ++i) { rows[i].caught = bit(i); rows[i].of = 1; all += bit(i); }
    int big = 0;
    for (int i = 0; i < Boolossus; ++i) big += bit(Mansion + i);
    rows[Mansion].caught = big; rows[Mansion].of = Boolossus;
    caught_all = all + big;
}

extern "C" int lm_boos_get(LmBoo* out, int* caught) {
    if (!loaded.load(std::memory_order_relaxed)) return 0;
    std::scoped_lock lock{mutex};
    if (!rows[0].name[0]) return 0;   // (no message file yet)
    std::memcpy(out, rows, sizeof rows);
    if (caught) *caught = caught_all;
    return 1;
}
