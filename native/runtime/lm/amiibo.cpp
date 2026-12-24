// The game's amiibo functions without an amiibo: the launcher's AMIIBO options (2026-12-22, the user: "add in the luigi's
// mansion amiibo support function. so it appears there are 4 amiibo features that work with 20 amiibo. just have the functions
// work as options in the launcher").
//
// The game reads an amiibo in the lab's "amiibo" entry (the NFC reader: services.c nfc:u) and keeps what it read in one word,
// 0x5173B4 (its record at 0x5173B0, made by 0x2D3690; +8 a copy the game keeps and puts back), a bit a function, which the
// game tests (0x2AD2FC) where each applies:
//   bit 0  Luigi: the furniture a Speedy Spirit hides in lights up
//   bit 1  Luigi: a chance to revive when Luigi's Health reaches zero (cleared when used: 0x38A1C0)
//   bit 2  Boo: the map shows up to three Boos that escaped capture
//   bit 3  Toad: talking to Toad restores Luigi's Health
//   bit 4  Mario: the mansion's Poison Mushrooms are Super Mushrooms
// (read with the test reader, PWR_NFC_AMIIBO: Luigi gave 3, Boo 4, Toad 8, Mario 16; each read once a play: "This amiibo has
// already been read"). The game empties the word and its copy at the title ("amiibo exchanges will be reset": 0x38A1B0).
// Here each function on keeps its bit set, and Luigi's revive is given once a play: when the word and its copy are found
// empty (the game's start, the title), as a Luigi amiibo read then would. The lab's amiibo list (ui.cpp) switches them while
// playing: one turned off has its bits taken out of the word and its copy (Luigi's revive with it), and Luigi turned on there
// gives the revive, as reading a Luigi amiibo there did.
#include <atomic>
#include <cstdint>
#include "lm.h"
#include "lm/presentation.h"
#include "cpu.h"

namespace {
constexpr GameAddr Record{0x5173B0};
constexpr uint32_t Read = 4, Kept = 8;
constexpr uint32_t SpeedySpirits = 1u << 0, Revive = 1u << 1, Boos = 1u << 2, ToadHeals = 1u << 3, SuperMushrooms = 1u << 4;
}  // namespace

// The amiibo on the NFC reader: none (the options set what an amiibo read would; the test reader is services.c's)
extern "C" int lm_amiibo_placed(unsigned char id[8]) { (void)id; return 0; }

// The game's thread, each frame (ui.cpp)
extern "C" void lm_amiibo_frame(void) {
    const int on = LM::Presentation::amiibo.load(std::memory_order_relaxed);
    static int was = -1;   // (the functions on the frame before; -1 the first)
    const int off = was < 0 ? 0 : was & ~on, now_on = was < 0 ? 0 : on & ~was;
    was = on;
    const auto bits = [](int which) {
        return (which & 1 ? SpeedySpirits | Revive : 0u) | (which & 2 ? Boos : 0u) | (which & 4 ? ToadHeals : 0u) | (which & 8 ? SuperMushrooms : 0u);
    };
    if (off) for (const uint32_t at : {Record + Read, Record + Kept}) wr32(at, rd32(at) & ~bits(off));
    if (now_on & 1) wr32(Record + Read, rd32(Record + Read) | Revive);
    if (!on) return;
    const uint32_t keep = (on & 1 ? SpeedySpirits : 0u) | (on & 2 ? Boos : 0u) | (on & 4 ? ToadHeals : 0u) | (on & 8 ? SuperMushrooms : 0u);
    uint32_t read = rd32(Record + Read);
    const bool fresh = read == 0 && rd32(Record + Kept) == 0;   // (a play's start: nothing read, nothing kept)
    if (fresh && (on & 1)) read |= Revive;
    if ((read & keep) != keep || fresh) wr32(Record + Read, read | keep);
}
