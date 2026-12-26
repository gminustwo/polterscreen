// The game's words about the 3DS's controls, for this port's: the Circle Pad, the C Stick and the touch buttons of the Game Boy
// Horror are sticks and pages here. Only those words are changed, in the game's message file once it has loaded it (GMSG: a table
// of {index, group, offset, size} at header + 0x10, the texts' bytes behind it), so a player's own language and a mod's texts stay
// as they are where they say something else. A changed message is written to a spare area of the game's memory (Area) and the
// table's entry pointed there (its offset counts from the file, so any address will do).
//
// A text is bytes (UTF-8) with codes between: 0x7F, up to the next even byte, the code (16 bits: 0 the end, 1 a new line, 2 a new
// page) and for some a value (8: a button's picture, 21: a color, 25: two pictures to choose from; 32 bits each, aligned; 17: 16
// bits). Picture 14 was the HOME button's: here it shows what opens the Game Boy Horror (glyphs.cpp).
//
// The lab's amiibo list (ui.cpp) has the game set its texts from the port's words: a message's entry is pointed at them for the
// one call that lays the text out (lm_texts_lend), then put back (lm_texts_return); they go in the area's last part (Lent). Its
// last 256 bytes (Kept) are the list's own: the game's memory, so a save state has them as the game was then.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>
#include "lm.h"
#include "cpu.h"
extern "C" {
uint32_t k_region_state(uint32_t addr);   // kernel.c
void k_add_region(uint32_t base, uint32_t size, uint32_t perm, uint32_t state);
}

namespace {

constexpr GameAddr File{0x4CDD98};             // the text manager's: the message file, its size
constexpr uint32_t Area = 0x1E000000, AreaSize = 0x8000, Lent = Area + 0x7000, Kept = Area + 0x7F00;
constexpr uint32_t Magic = 0x47534D47;

struct Token { std::string text; std::vector<uint32_t> code; };   // a text's piece: bytes, or a code and its values

std::vector<Token> Parse(std::string_view b) {
    std::vector<Token> out;
    std::string run;
    const auto flush = [&] { if (!run.empty()) { out.push_back({run, {}}); run.clear(); } };
    const auto u16 = [&](size_t i) { return static_cast<uint32_t>(static_cast<uint8_t>(b[i])) | static_cast<uint32_t>(static_cast<uint8_t>(b[i + 1])) << 8; };
    for (size_t i = 0; i < b.size();) {
        if (b[i] != 0x7F) { run += b[i++]; continue; }
        i = (i + 2) & ~size_t{1};
        if (i + 2 > b.size()) break;
        flush();
        Token t; t.code.push_back(u16(i)); i += 2;
        const uint32_t k = t.code[0];
        if (k == 17) { if (i + 2 > b.size()) break; t.code.push_back(u16(i)); i += 2; }
        else for (int n = k == 8 || k == 21 ? 1 : k == 25 ? 2 : 0; n > 0; n--) {
            i = (i + 3) & ~size_t{3};
            if (i + 4 > b.size()) break;
            t.code.push_back(u16(i) | u16(i + 2) << 16); i += 4;
        }
        out.push_back(t);
        if (k == 0) break;
    }
    flush();
    return out;
}
std::string Build(const std::vector<Token>& all) {
    std::string b;
    const auto put = [&](uint32_t v, int n) { for (int i = 0; i < n; i++) b += static_cast<char>(v >> (8 * i)); };
    for (const Token& t : all) {
        if (t.code.empty()) { b += t.text; continue; }
        b += '\x7F'; if (b.size() & 1) b += '\0';
        put(t.code[0], 2);
        if (t.code[0] == 17 && t.code.size() > 1) { put(t.code[1], 2); continue; }
        for (size_t i = 1; i < t.code.size(); i++) { while (b.size() & 3) b += '\0'; put(t.code[i], 4); }
    }
    return b;
}
// the words to put in: "{8:1}" is a code, "\n" a new line
std::vector<Token> Words(std::string_view s) {
    std::vector<Token> out;
    std::string run;
    const auto flush = [&] { if (!run.empty()) { out.push_back({run, {}}); run.clear(); } };
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '\n') { flush(); out.push_back({"", {1}}); }
        else if (s[i] == '{') { flush(); unsigned a = 0, v = 0; std::sscanf(s.data() + i, "{%u:%u}", &a, &v); out.push_back({"", {a, v}}); i = s.find('}', i); if (i == std::string_view::npos) break; }
        else run += s[i];
    }
    flush();
    return out;
}

struct Edit { int message; const char* from; const char* to; };   // message: its index, or -1: in all of Controls; an edit each time it is found
// the messages about the controls (the options' and E. Gadd's lessons); their indices are the same in the three languages
constexpr int Controls[] = {36, 40, 43, 46, 47, 69, 70, 74, 282, 283, 804, 805, 806, 808, 6030, 6107, 6132, 6217, 6218, 6219, 6220};

constexpr Edit English[] = {
    {36, "C Stick", "Right Stick"}, {40, "Circle Pad Pro", "Right Stick, ZL, ZR"}, {43, "Circle Pad Pro Adjustment", "Right Stick Adjustment"},
    {804, "Circle Pad (R)", "Right Stick"}, {-1, "C Stick", "right stick"}, {-1, "Circle Pad (R)", "right stick"}, {-1, "Circle Pad", "left stick"},
    {-1, "the A Button", "{8:1}"}, {6030, "motion controls", "right stick"}, {6132, "motion controls", "right stick"},
    {6217, "It has all sorts of functions.", "It has all sorts of functions.\nPress {8:14} to open it!"},
    {6218, "touch the", "open the"}, {6218, "button on the left", "page on the left"}, {6219, "button on the right", "page on the right"},
    {6220, "button in the middle", "page in the middle"},
};
constexpr Edit French[] = {
    {36, "Levier de contr\u00f4le C", "Stick droit"}, {40, "Pad circulaire Pro", "Stick droit, ZL, ZR"}, {43, "R\u00e9glage pad circulaire Pro", "R\u00e9glage du stick droit"},
    {804, "Pad circulaire (D)", "Stick droit"}, {-1, "levier C", "stick droit"}, {805, "direction du pad", "direction du stick"}, {805, "circulaire (D)", "droit"},
    {806, "pad circulaire", "stick droit."}, {806, "(D). Haut", "Haut"}, {74, "pad circulaire (D)", "stick droit"}, {-1, "pad circulaire", "stick gauche"},
    {-1, "le bouton {8:1}", "{8:1}"}, {6030, "commandes", "mouvements"}, {6030, "par mouvements", "du stick droit"},
    {6132, "commandes par mouvements", "mouvements du stick droit"},
    {6217, "communication rempli de fonctions.", "communication rempli de fonctions.\nAppuie sur {8:14} pour l'ouvrir!"},
    {6218, "que tu touches", "que tu ouvres"}, {6218, "le ", "la "}, {6218, "bouton sur la gauche", "page de gauche"},
    {6219, "Le ", "La "}, {6219, "bouton sur la droite", "page de droite"}, {6220, "utiliser le ", "utiliser la "}, {6220, "bouton du", "page du"},
};
constexpr Edit Spanish[] = {
    {36, "Palanca C", "Palanca derecha"}, {40, "Bot\u00f3n deslizante Pro", "Palanca derecha, ZL, ZR"}, {43, "Ajustes del bot\u00f3n deslizante Pro", "Ajustes de la palanca derecha"},
    {804, "Bot\u00f3n deslizante (D)", "Palanca derecha"}, {-1, "palanca C", "palanca derecha"},
    {805, "del bot\u00f3n", "de la palanca"}, {805, "deslizante derecho", "derecha"}, {806, "del bot\u00f3n", "de la palanca"}, {806, "deslizante derecho", "derecha"},
    {74, "sensibilidad del", "sensibilidad de la"}, {74, "bot\u00f3n deslizante derecho", "palanca derecha"},
    {282, "el bot\u00f3n deslizante", "la palanca izquierda"}, {283, "El bot\u00f3n deslizante", "La palanca izquierda"},
    {6107, "mueve el ", "mueve la "}, {6107, "bot\u00f3n deslizante", "palanca izquierda"}, {6132, "mu\u00e9vete con el", "gira con la"}, {6132, "bot\u00f3n deslizante", "palanca derecha"},
    {-1, "el bot\u00f3n A", "{8:1}"}, {6030, "el ", "la "}, {6030, "sensor de", "palanca"}, {6030, "movimiento", "derecha"},
    {6217, "Tiene todo tipo de funciones.", "Tiene todo tipo de funciones.\n\u00a1\u00c1brelo con {8:14}!"},
    {6218, "si seleccionas el ", "si abres la "}, {6218, "bot\u00f3n de la", "p\u00e1gina de la"}, {6219, "Con el ", "Con la "}, {6219, "bot\u00f3n de la derecha", "p\u00e1gina de la derecha"},
    {6220, "con el ", "con la "}, {6220, "bot\u00f3n del centro", "p\u00e1gina del centro"},
};

bool Apply(std::vector<Token>& all, const Edit& e) {
    bool any = false;
    // (a search with a code in it: text, then the code)
    const std::string_view from = e.from;
    const size_t brace = from.find('{');
    const std::string_view head = from.substr(0, brace);
    const std::vector<Token> want = brace == std::string_view::npos ? std::vector<Token>{} : Words(from.substr(brace));
    for (size_t i = 0; i < all.size(); i++) {
        if (!all[i].code.empty()) continue;
        const std::string text = all[i].text;
        const size_t at = want.empty() ? text.find(head) : text.size() >= head.size() && text.compare(text.size() - head.size(), head.size(), head) == 0 ? text.size() - head.size() : std::string::npos;
        if (at == std::string::npos || (!want.empty() && (i + 1 >= all.size() || all[i + 1].code != want[0].code))) continue;
        std::vector<Token> put;
        if (at) put.push_back({text.substr(0, at), {}});
        for (Token& t : Words(e.to)) put.push_back(t);
        const size_t end = at + head.size();
        const size_t next = i + put.size();
        if (end < text.size()) put.push_back({text.substr(end), {}});
        all.erase(all.begin() + static_cast<std::ptrdiff_t>(i), all.begin() + static_cast<std::ptrdiff_t>(i + 1 + want.size()));
        all.insert(all.begin() + static_cast<std::ptrdiff_t>(i), put.begin(), put.end());
        any = true;
        i = next - 1;
    }
    return any;
}

// the message file as loaded (its address), or 0
uint32_t Loaded() {
    const uint32_t file = rd32(File);
    return file >= 0x100000 && k_region_state(file) && rd32(file) == Magic ? file : 0;
}
// the entry of a message by its number (sorted; the numbers are a message's, not its place), or 0
uint32_t Entry(uint32_t file, uint32_t number) {
    const uint32_t count = rd32(file + 0x0C), table = file + rd32(file + 0x10);
    if (count > 20000) return 0;
    uint32_t lo = 0, hi = count;
    while (lo < hi) { const uint32_t mid = (lo + hi) / 2; if (rd32(table + 16 * mid) < number) lo = mid + 1; else hi = mid; }
    return lo < count && rd32(table + 16 * lo) == number ? table + 16 * lo : 0;
}

}  // namespace

// ui.cpp, the game's thread: message `number` says `words` (as Words reads them) until lm_texts_return; its entry as it was in
// saved. 0: no such message (or no file yet), nothing changed.
extern "C" int lm_texts_lend(uint32_t number, const char* words, uint32_t saved[2]) {
    const uint32_t file = Loaded();
    const uint32_t e = file ? Entry(file, number) : 0;
    if (!e) return 0;
    std::vector<Token> all = Words(words);
    all.push_back({"", {0}});   // (the end)
    const std::string b = Build(all);
    if (b.size() > Kept - Lent) return 0;
    if (!k_region_state(Area)) k_add_region(Area, AreaSize, 3, 5);
    std::memcpy(g_mem + Lent, b.data(), b.size());
    saved[0] = rd32(e + 8); saved[1] = rd32(e + 12);
    wr32(e + 8, Lent - file);
    wr32(e + 12, static_cast<uint32_t>(b.size()));
    return 1;
}
// boos.cpp, the game's thread: message `number`'s words as plain text (its codes left out, a new line or page a space) in
// out; 0: no such message, or no file yet
extern "C" int lm_texts_plain(uint32_t number, char* out, int cap) {
    const uint32_t file = Loaded();
    const uint32_t e = file ? Entry(file, number) : 0;
    if (!e || cap < 1) return 0;
    const uint32_t size = std::min<uint32_t>(rd32(e + 12), 4096);
    std::string s;
    for (const Token& t : Parse(std::string_view(reinterpret_cast<const char*>(g_mem + static_cast<uint32_t>(file + rd32(e + 8))), size))) {
        if (!t.code.empty()) { if (t.code[0] == 1 || t.code[0] == 2) s += ' '; if (t.code[0] == 0) break; }
        else s += t.text;
    }
    std::snprintf(out, static_cast<size_t>(cap), "%s", s.c_str());
    return 1;
}
extern "C" uint32_t lm_texts_file(void) { return Loaded(); }   // the message file loaded (its address), or 0
extern "C" uint32_t lm_texts_kept(void) {
    if (!k_region_state(Area)) k_add_region(Area, AreaSize, 3, 5);
    return Kept;
}
extern "C" void lm_texts_return(uint32_t number, const uint32_t saved[2]) {
    const uint32_t file = Loaded();
    if (const uint32_t e = file ? Entry(file, number) : 0) { wr32(e + 8, saved[0]); wr32(e + 12, saved[1]); }
}

// ui.cpp, on the game's thread each frame: the message file as loaded, once
extern "C" void lm_texts_frame(void) {
    const uint32_t file = rd32(File);
    if (file < 0x100000 || !k_region_state(file) || rd32(file) != Magic) return;
    const uint32_t count = rd32(file + 0x0C), table = file + rd32(file + 0x10), size = rd32(File + 4);
    if (count < 1400 || count > 20000 || size < 0x1000) return;
    static uint32_t done_file, done_word;
    const auto entry = [&](uint32_t i) { return table + 16 * i; };
    // the entry of a message by its number (sorted; the numbers are a message's, not its place)
    const auto find = [&](uint32_t number) -> uint32_t {
        uint32_t lo = 0, hi = count;
        while (lo < hi) { const uint32_t mid = (lo + hi) / 2; if (rd32(entry(mid)) < number) lo = mid + 1; else hi = mid; }
        return lo < count && rd32(entry(lo)) == number ? entry(lo) : 0;
    };
    const uint32_t probe = find(36);
    if (!probe) return;
    if (file == done_file && rd32(probe + 8) == done_word) return;   // (a save state or another language puts the game's own back)
    done_file = file;
    const uint32_t five = find(5);
    const auto text_of = [&](uint32_t e) { return std::string_view(reinterpret_cast<const char*>(g_mem + static_cast<uint32_t>(file + rd32(e + 8))), std::min<uint32_t>(rd32(e + 12), 4096)); };
    const std::string_view confirm = five ? text_of(five) : std::string_view{};
    const Edit* edits = English; size_t nedits = std::size(English);
    if (confirm.find("Confirmer") != std::string_view::npos) { edits = French; nedits = std::size(French); }
    else if (confirm.find("Confirmar") != std::string_view::npos) { edits = Spanish; nedits = std::size(Spanish); }
    if (!k_region_state(Area)) k_add_region(Area, AreaSize, 3, 5);
    uint32_t at = Area; int changed = 0;
    for (const int number : Controls) {
        const uint32_t e = find(static_cast<uint32_t>(number));
        if (!e) continue;
        if (rd32(e + 8) + file >= Area && rd32(e + 8) + file < Area + AreaSize) continue;   // (one of these already)
        std::vector<Token> all = Parse(text_of(e));
        bool any = false;
        for (size_t i = 0; i < nedits; i++) if (edits[i].message == number || edits[i].message == -1) any |= Apply(all, edits[i]);
        if (!any) continue;
        const std::string b = Build(all);
        if (at + b.size() + 16 > Lent) break;
        std::memcpy(g_mem + at, b.data(), b.size());
        wr32(e + 12, static_cast<uint32_t>(b.size()));
        wr32(e + 8, at - file);
        at = (at + static_cast<uint32_t>(b.size()) + 15) & ~15u;
        changed++;
    }
    done_word = rd32(probe + 8);
    std::fprintf(stderr, "lm: %d of the game's messages say this port's controls\n", changed);
}
