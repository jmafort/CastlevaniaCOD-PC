// Fan translations: a folder in mods beside the game (CV_MODS another mods folder), the one chosen in the launcher or
// the in-game menu (translation in castlevania.toml, the folder's name; translation_packs.h finds them). In one:
//
//   files\...          the game disc's files read in their place, by the same path (files\data\title.dar for
//                      D:\data\title.dar): its pictures and menus, the movies' voices (movie\movie_sound_E.cv2) and the
//                      story scenes' (sound\se\sd*.xwb)
//   ptbr_strings.bin   its texts by the game's text IDs (the string table, data\strdataue.dar's), each drawn in place
//                      of the English one: "CODPTBR1", a u32 count, then for each a u32 ID, a u32 length and its UTF-8
//                      bytes (no zero), all little-endian. The game draws UTF-8 as its own tables have it ("..."), its
//                      font Windows-1252's letters
//
// as Neguchads' port (github.com/Neguchads/Castlevania-COD-Recomp) has its Brazilian Portuguese pack, mods\PTBR-PS2:
// HNNEWGAMES', STR Brasil's, MATTH dubs' and Os Aristocratas do Giz Vermelho's PS2 translation and dub made into the
// Xbox's files from the player's own discs. Its files are the USA release's, so is its catalog: the European release
// plays without it. translation_dub = false leaves the voices out (movie\, sound\): the game's own, the texts
// translated. A pack's textures folder (that port's HD pictures, not the translation's) is not read: HD textures are a
// texture pack's (texpack.cpp). Read at the game's start: another choice takes the next.
//
// That pack's status page (data\statusue.dar) is put right as it is read: see kLabels.
#include <algorithm>
#include <atomic>
#include <bit>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "app/app.h"
#include "common/guest_read.h"
#include "common/read_patch.h"
#include "common/release.h"
#include "common/translation_packs.h"
#include "core/log.h"
#include "kernel/kernel.h"
#include "kernel/memory.h"

namespace fs = std::filesystem;

std::string g_translation;       // the pack's folder in mods, empty none (game_info.cpp keeps it)
bool g_translation_dub = true;   // its voices with its texts (movie\, sound\)
bool Testing();                            // keyboard.cpp: a test drives this game
std::string TestSwitch(const char* name);  // keyboard.cpp: a test's switch, empty unless a test drives this game
extern std::atomic<uint32_t> g_observer_locks;  // telemetry.cpp: the observations' locks taken (tests)

namespace {

// its files by their path on the disc, lower case with backslashes: the host file
std::unordered_map<std::string, fs::path> g_files;
std::mutex g_served_lock;
std::set<std::string> g_served;  // those read so far, each logged once

// its texts, then in guest memory at the first one drawn (the system pool's: the game's own memory untouched)
std::vector<std::pair<uint32_t, std::string>> g_texts;
std::vector<uint32_t> g_guest;  // by ID, the guest address of its text, 0 none
std::once_flag g_guest_once;
std::atomic<bool> g_active{false};
std::atomic<uint32_t> g_table{0};      // the string table last seen
std::atomic<bool> g_english{false};    // that one the English (only it is translated: the USA release has Japanese too)

std::string Lower(std::string s) {
    for (char& c : s) c = c == '/' ? '\\' : char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// "CODPTBR1", count, then id, length, bytes; false (and nothing) when it is not exactly that
bool ReadCatalog(const fs::path& path, std::vector<std::pair<uint32_t, std::string>>& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::vector<uint8_t> d{std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
    size_t at = 8;
    auto u32 = [&](uint32_t& v) {
        if (d.size() - at < 4) return false;
        v = uint32_t(d[at]) | uint32_t(d[at + 1]) << 8 | uint32_t(d[at + 2]) << 16 | uint32_t(d[at + 3]) << 24;
        at += 4;
        return true;
    };
    uint32_t count = 0;
    if (d.size() < 12 || std::memcmp(d.data(), "CODPTBR1", 8) != 0 || !u32(count) || count > (d.size() - at) / 8)
        return false;
    std::vector<std::pair<uint32_t, std::string>> texts;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t id = 0, n = 0;
        if (!u32(id) || !u32(n) || n > d.size() - at || id > 0xFFFF) return false;
        std::string s(reinterpret_cast<const char*>(d.data() + at), n);
        if (s.find('\0') != std::string::npos) return false;
        at += n;
        texts.emplace_back(id, std::move(s));
    }
    if (at != d.size()) return false;
    out = std::move(texts);
    return true;
}

void MapOpened(const std::string& key);  // below: the map screen's file opened

// the disc's path ("data\title.dar"): the pack's file there, else empty for the disc's own (kernel::g_disc_file)
std::string DiscFile(const std::string& disc_path) {
    std::string key = Lower(disc_path);
    auto it = g_files.find(key);
    if (it == g_files.end()) return {};
    MapOpened(key);
    {
        std::lock_guard<std::mutex> lock(g_served_lock);
        if (g_served.insert(key).second) LOGR("translation: %s from the pack", key.c_str());
    }
    return it->second.string();
}

// the texts copied into guest memory, the first time one is drawn (the kernel is up by then)
void PlaceTexts() {
    uint32_t total = 0, top = 0;
    for (const auto& [id, s] : g_texts) {
        total += uint32_t(s.size()) + 1;
        top = std::max(top, id);
    }
    uint32_t va = total ? mem::AllocSystem(total) : 0;
    if (!va) {
        LOGE("translation: no memory for its %zu texts (%u bytes): drawn in English", g_texts.size(), total);
        g_active = false;
        return;
    }
    g_guest.assign(top + 1, 0);
    uint32_t at = va;
    for (const auto& [id, s] : g_texts) {
        std::memcpy(mem::Base() + at, s.c_str(), s.size() + 1);
        g_guest[id] = at;
        at += uint32_t(s.size()) + 1;
    }
    LOGR("translation: %zu texts placed at 0x%08X (%u bytes)", g_texts.size(), va, total);
}

uint32_t R32(const uint8_t* base, uint32_t va) {
    uint32_t v;
    std::memcpy(&v, base + va, 4);
    return v;
}

// The Brazilian Portuguese pack's status page. Its labels are pictures, cut from the pack's sheets by data\statusue.dar's
// table of sprites (from 0x200, 20 bytes each: centre x and y, width, height, u, v, width and height in the texture,
// then which texture; as pc_text.cpp's Spanish one). The pack redrew the sheets and kept the USA release's table, so
// three labels lost their last letter: Destreza's "a" lies past its button label's rectangle ("Destrez"), and Maldição
// and Gelo had no room in their sheet for their "o" ("Maldiçã", "Gel"). Destreza's rectangle reaches the sheet's edge,
// centred as the other buttons' labels are; Maldição and Gelo each draw Trovão's last "o", from the same sheet, with
// the second sprite of their element's frame (an empty cell after the name: the Japanese release's "resistance"). That
// "o" is taken with its outline (u 68..78) but only its own rows (v 129..141: the ã's tilde above it and another word
// below it left out), placed as it sits in its own row, on the baseline; Fogo's, in the names' row, would bring a
// pixel of its g's tail with its outline.
// Only in that pack's file, known by its SHA-1 (a pack that changes it is left as it is); CV_TRANSLATION_LABELS=0
// leaves it too.
struct Label {
    uint32_t at;       // the sprite in the file
    uint16_t was[8];   // x, y, w, h, u, v, uw, vh as the pack has them
    uint16_t now[8];
};
constexpr Label kLabels[] = {
    {0x3084, {51, 12, 56, 24, 192, 24, 56, 24}, {52, 12, 64, 24, 192, 24, 64, 24}},    // 240: Destreza, u 192..256
    {0x189c, {84, 12, 40, 24, 136, 64, 40, 24}, {53, 15, 10, 12, 68, 129, 10, 12}},    // 57: Maldição's "o", x 48..58
    {0x193c, {84, 12, 40, 24, 136, 64, 40, 24}, {29, 15, 10, 12, 68, 129, 10, 12}},    // 61: Gelo's "o", x 24..34
};
constexpr uintmax_t kStatusSize = 1292288;
constexpr char kStatusSha1[] = "e3c0f2e0b35dbbf0bd90085882ed58c894594161";
std::atomic<bool> g_labels_logged{false};

// the disc's data\statusue.dar, the pack's in its place (not another file of that name: readpatch::IsDiscFile)
bool IsStatusFile(const std::string& xbox_path) { return readpatch::IsDiscFile(xbox_path, "data\\statusue.dar"); }

// the part of each sprite this read holds (one can straddle two reads), changed where it is the pack's bytes
void FixLabels(const std::string& path, uint64_t offset, uint8_t* data, size_t size) {
    if (!IsStatusFile(path)) return;
    int changed = 0;
    for (const Label& l : kLabels) {
        uint64_t lo = std::max<uint64_t>(offset, l.at), hi = std::min<uint64_t>(offset + size, l.at + sizeof(l.was));
        if (lo >= hi) continue;
        size_t from = size_t(lo - l.at), n = size_t(hi - lo);
        uint8_t* at = data + (lo - offset);
        if (std::memcmp(at, reinterpret_cast<const uint8_t*>(l.was) + from, n) != 0) continue;
        std::memcpy(at, reinterpret_cast<const uint8_t*>(l.now) + from, n);
        changed++;
    }
    if (changed && !g_labels_logged.exchange(true))
        LOGR("translation: the status page's labels drawn whole (Destreza, Maldicao, Gelo: %s)", path.c_str());
}

// the pack's status page known, its reads put right after any other change to them (pc_text.cpp's)
void WatchLabels(const fs::path& file) {
    const char* off = std::getenv("CV_TRANSLATION_LABELS");
    if (off && std::strcmp(off, "0") == 0) {
        LOGR("translation: the status page's labels as the pack has them (CV_TRANSLATION_LABELS=0)");
        return;
    }
    std::error_code ec;
    if (fs::file_size(file, ec) != kStatusSize || ec) return;
    std::ifstream f(file, std::ios::binary);
    std::vector<uint8_t> d{std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
    if (d.size() != kStatusSize || app::Sha1(d) != kStatusSha1) return;
    static_assert(std::endian::native == std::endian::little, "the file's words are little-endian");
    kernel::g_file_read = [before = kernel::g_file_read](const std::string& path, uint64_t offset, uint8_t* data,
                                                         size_t size) {
        if (before) before(path, offset, data, size);
        FixLabels(path, offset, data, size);
    };
}

// The Brazilian Portuguese pack's save and load messages. Its catalog is the PS2 game's, whose memory card messages
// stand under the IDs of the eleven the Xbox release has as its own (the hard disk's, the PC's here: pc_text.cpp's
// kUE): with it the boxes said "Não há dados do jogo no Memory Card (cartão de memória) (8MB) (para PlayStation®2) no
// slot para MEMORY CARD..." where the English game says "No game data present on your PC.". Those eleven are given here
// in Brazilian Portuguese, the PC's words in the pack's own register and the English message's lines ("%d" where the
// Xbox game fills it in); the pack's other texts as it has them. And its save and load pages' header: data\mcdata.dar's
// sprite table (from 0x13280, kept as the USA release has it, 20 bytes a part as kLabels' table) cuts the device's
// label from the pack's redrawn sheet, where the PS2's memory card slot labels now lie (the load page said "CARREGAR
// ...mória) 1 ...mória) 2 (car", the save page "SALVAR (car"): those parts cut a blank of the sheet instead, so the pages
// say "CARREGAR" and "SALVAR" as the English save page says "SAVE". Only with that pack's catalog and files, known by
// their SHA-1 (another version of the pack is left as it is); CV_TRANSLATION_PC_TEXT=0 leaves both as the pack has them.
struct PcText {
    uint32_t id;
    const char* text;
};
constexpr PcText kPcTexts[] = {
    {1570, "Verificando...\nN\303\243o desligue o PC."},  // Verificando... / Não desligue o PC.
    {1574, "N\303\243o h\303\241 dados salvos no seu PC.\nCriar novos dados salvos?"},  // Não há dados salvos no seu PC. / Criar novos dados salvos?
    {1595, "Seu PC n\303\243o tem blocos livres\nsuficientes para salvar o jogo.\nVoc\303\252 precisa liberar mais %d blocos.\nPressione A para continuar sem salvar\nou B para liberar mais blocos."},  // Seu PC não tem blocos livres / suficientes para salvar o jogo. / Você precisa liberar mais %d blocos. / Pressione A para continuar sem salvar / ou B para liberar mais blocos.
    {1606, "Criando novos dados salvos...\nN\303\243o desligue o PC."},  // Criando novos dados salvos... / Não desligue o PC.
    {1607, "Apagando...\nN\303\243o desligue o PC."},  // Apagando... / Não desligue o PC.
    {1619, "Dados carregados do seu PC."},  // Dados carregados do seu PC.
    {1622, "Carregando...\nN\303\243o desligue o PC."},  // Carregando... / Não desligue o PC.
    {1623, "Carregando dados do seu PC.\nN\303\243o desligue o PC."},  // Carregando dados do seu PC. / Não desligue o PC.
    {1626, "Erro ao carregar dados do seu PC."},  // Erro ao carregar dados do seu PC.
    {1631, "N\303\243o h\303\241 dados do jogo no seu PC."},  // Não há dados do jogo no seu PC.
    {1635, "Salvando...\nN\303\243o desligue o PC."},  // Salvando... / Não desligue o PC.
};
constexpr uintmax_t kCatalogSize = 114970;
constexpr char kCatalogSha1[] = "7e74e85ad6a86fddae08f962922a7690f2c9ddc8";
// the header's device parts (sprites 5 to 10 of the table): each cuts u 0, v 224, 16 x 32 (a blank of the sheet) in
// place of the PS2 labels' rows (v 160 and v 192) and the 16 x 32 after them (u 192, v 160)
constexpr Label kHeader[] = {
    {0x13778, {296, 16, 16, 32, 192, 160, 16, 32}, {296, 16, 16, 32, 0, 224, 16, 32}},
    {0x137a0, {296, 16, 16, 32, 192, 160, 16, 32}, {296, 16, 16, 32, 0, 224, 16, 32}},
    {0x137b4, {192, 16, 192, 32, 0, 192, 192, 32}, {192, 16, 192, 32, 0, 224, 16, 32}},
    {0x137dc, {200, 16, 208, 32, 0, 160, 208, 32}, {200, 16, 208, 32, 0, 224, 16, 32}},
    {0x13818, {296, 16, 16, 32, 192, 160, 16, 32}, {296, 16, 16, 32, 0, 224, 16, 32}},
    {0x13840, {296, 16, 16, 32, 192, 160, 16, 32}, {296, 16, 16, 32, 0, 224, 16, 32}},
    {0x13854, {192, 16, 192, 32, 0, 192, 192, 32}, {192, 16, 192, 32, 0, 224, 16, 32}},
    {0x1387c, {200, 16, 208, 32, 0, 160, 208, 32}, {200, 16, 208, 32, 0, 224, 16, 32}},
};
struct McFile {
    const char* name;  // the disc's file, as the game reads it
    const char* sha1;  // the pack's
};
constexpr McFile kMcFiles[] = {{"\\mcdata.dar", "66fa15ebc3e80433e4c4f6373ed2e9437e8a0389"},
                               {"\\mcdatauj.dar", "a5054c347e1082ee155e3d21774b75c28e564cf9"},
                               {"\\mcdataue.dar", "653664f5457a2f89e8140889226621d6491e43a4"}};
constexpr uintmax_t kMcSize = 485376;
std::atomic<bool> g_header_logged{false};

bool PcTextOn() {
    const char* off = std::getenv("CV_TRANSLATION_PC_TEXT");
    return !(off && std::strcmp(off, "0") == 0);
}

// the file's bytes when it is that size and has that SHA-1, else none
std::vector<uint8_t> KnownBytes(const fs::path& file, uintmax_t size, const char* sha1) {
    std::error_code ec;
    if (fs::file_size(file, ec) != size || ec) return {};
    std::ifstream f(file, std::ios::binary);
    std::vector<uint8_t> d{std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
    if (d.size() != size || app::Sha1(d) != sha1) return {};
    return d;
}

bool SameSha1(const fs::path& file, uintmax_t size, const char* sha1) { return !KnownBytes(file, size, sha1).empty(); }

// the catalog's eleven save and load messages (read, not yet placed) given the PC's words
void PcTexts(const fs::path& catalog) {
    if (!PcTextOn()) {
        LOGR("translation: the save and load messages as the pack has them (CV_TRANSLATION_PC_TEXT=0)");
        return;
    }
    if (!SameSha1(catalog, kCatalogSize, kCatalogSha1)) return;
    int n = 0;
    for (auto& [id, s] : g_texts)
        for (const PcText& p : kPcTexts)
            if (id == p.id) {
                s = p.text;
                n++;
            }
    LOGR("translation: %d save and load messages say PC", n);
}

// the save and load pages' header: the pack's mcdata files known, each read's device parts put right
void WatchHeader() {
    if (!PcTextOn()) return;
    std::vector<std::string> known;
    for (const McFile& m : kMcFiles) {
        std::string key = std::string("data") + m.name;
        auto it = g_files.find(key);
        if (it != g_files.end() && SameSha1(it->second, kMcSize, m.sha1)) known.push_back(m.name);
    }
    LOGR("translation: the save and load pages' header: %zu of the pack's files known", known.size());
    if (known.empty()) return;
    kernel::g_file_read = [before = kernel::g_file_read, known](const std::string& path, uint64_t offset, uint8_t* data,
                                                                size_t size) {
        if (before) before(path, offset, data, size);
        bool ours = false;  // the disc's file of that name, the pack's in its place (readpatch::IsDiscFile)
        for (const std::string& name : known) ours = ours || readpatch::IsDiscFile(path, "data" + name);
        if (!ours) return;
        int changed = 0;
        for (const Label& l : kHeader) {
            uint64_t lo = std::max<uint64_t>(offset, l.at), hi = std::min<uint64_t>(offset + size, l.at + sizeof(l.was));
            if (lo >= hi) continue;
            size_t from = size_t(lo - l.at), n = size_t(hi - lo);
            uint8_t* at = data + (lo - offset);
            if (std::memcmp(at, reinterpret_cast<const uint8_t*>(l.was) + from, n) != 0) continue;
            std::memcpy(at, reinterpret_cast<const uint8_t*>(l.now) + from, n);
            changed++;
        }
        if (changed && !g_header_logged.exchange(true))
            LOGR("translation: the save and load pages' header without the PS2's slot labels (%s)", path.c_str());
    };
}

// The Brazilian Portuguese pack's map screen. Its area titles are pictures, cut from data\stmap_2due.dar's sheets by
// that file's sprite table (record 0x3cdf at 0x83300: an icon and one to five pieces a title, 20 bytes a part as
// kLabels' table, the part's sheet in its flags' second byte). The pack drew its titles over the European release's
// Spanish sheets, in their layout, and kept the USA table, which cuts the English layout: the first area read
// "Verlassen..ndonado" (a German word the Spanish sheet keeps where the English one has "Abandon"), "Cidade de Cordova"
// read "Castelo aba..ova", and nine of the twelve titles were cut short or mixed; a faint "...ova" showed under the map.
// The Spanish release's own table cuts that layout: its parts for the eleven titles the pack translated (Eneomaos
// Machine Tower it left in English, on the USA sheet: the USA parts kept) and the blank it cuts under the map are
// written over the USA table's, a title with more pieces than the USA one in the table's zeros after its end, where its
// index entry then points. Only in that pack's file, known by its SHA-1; CV_TRANSLATION_MAP=0 leaves it as the pack has
// it. The floor labels (S1, 1P...7P: the Spanish sheet's, subsolo and piso in Portuguese too) are the pack's, untouched.
// Only the disc's data\stmap_2due.dar is changed (the pack's file in its place: another file of that name is read as it
// is), only while the pack's file is still the one known at the start (looked at again at each open of it: one put in
// its place since is read as it is), and each part only where the read holds that file's own bytes (readpatch::Apply).
struct MapIndex {
    uint32_t at;  // the sprite's index entry in the file (its count at +4, its parts' offset from the table at +8)
    uint32_t was_n, was_off, n, off;
};
constexpr MapIndex kMapIndex[] = {
    {0x834b8, 3, 0x7d4, 4, 0xb58},  // sprite 34
    {0x834dc, 5, 0x888, 6, 0xba8},  // sprite 37
    {0x834e8, 3, 0x8ec, 2, 0x8ec},  // sprite 38
    {0x8350c, 3, 0x98c, 2, 0x98c},  // sprite 41
    {0x83518, 3, 0x9c8, 2, 0x9c8},  // sprite 42
    {0x83524, 3, 0xa04, 2, 0xa04},  // sprite 43
    {0x83530, 3, 0xa40, 2, 0xa40},  // sprite 44
};
struct MapPart {
    uint32_t at;     // the part in the file
    int16_t rect[8]; // x, y, w, h, u, v, uw, vh
    uint32_t flags;  // its four flag bytes, little-endian (the second the sheet, times 4)
};
constexpr MapPart kMapParts[] = {
    {0x83688, {228, 352, 56, 16, 0, 240, 56, 16}, 0x00001c00u},  // was (228, 352, 56, 16, 200, 208, 56, 16) 00040006
    {0x83a98, {296, 48, 32, 32, 0, 64, 32, 32}, 0x00001c00u},  // was (360, 48, 80, 32, 176, 0, 80, 32) 0004000e
    {0x83aac, {360, 48, 96, 32, 160, 32, 96, 32}, 0x0e000400u},  // was (304, 48, 32, 32, 0, 64, 32, 32) 001c0000
    {0x83ac0, {448, 48, 80, 32, 88, 160, 80, 32}, 0x0e000400u},  // was (444, 48, 88, 32, 80, 160, 88, 32) 0004000e
    {0x83b10, {284, 48, 32, 32, 64, 64, 32, 32}, 0x00001c00u},  // was (312, 48, 32, 32, 64, 64, 32, 32) 001c0000
    {0x83b24, {396, 48, 192, 32, 64, 64, 192, 32}, 0x0e000400u},  // was (408, 48, 160, 32, 64, 64, 160, 32) 0004000e
    {0x83b38, {348, 68, 16, 8, 0, 216, 16, 8}, 0x0e000400u},  // was (464, 68, 16, 8, 224, 64, 16, 8) 0004000e
    {0x83b4c, {272, 48, 32, 32, 96, 64, 32, 32}, 0x00001c00u},  // was (306, 48, 32, 32, 96, 64, 32, 32) 001c0000
    {0x83b60, {376, 48, 176, 32, 0, 0, 176, 32}, 0x0e000400u},  // was (404, 48, 168, 32, 0, 0, 168, 32) 0004000e
    {0x83b74, {476, 48, 24, 32, 16, 224, 24, 32}, 0x0e000400u},  // was (424, 68, 16, 8, 0, 192, 16, 8) 0004000e
    {0x83bec, {301, 48, 32, 32, 160, 64, 32, 32}, 0x00001c00u},  // was (400, 48, 96, 32, 160, 32, 96, 32) 0004000e
    {0x83c00, {405, 48, 176, 32, 0, 208, 176, 32}, 0x0e001c00u},  // was (336, 48, 32, 32, 160, 64, 32, 32) 001c0000
    {0x83c64, {321, 48, 32, 32, 224, 64, 32, 32}, 0x00001c00u},  // was (352, 48, 32, 32, 224, 64, 32, 32) 001c0000
    {0x83c78, {414, 48, 160, 32, 0, 128, 160, 32}, 0x0e000400u},  // was (428, 48, 120, 32, 0, 128, 120, 32) 0004000e
    {0x83c8c, {344, 48, 32, 32, 0, 96, 32, 32}, 0x00001c00u},  // was (388, 48, 104, 32, 0, 96, 104, 32) 0004000e
    {0x83ca0, {425, 48, 128, 32, 0, 96, 128, 32}, 0x0e000400u},  // was (320, 48, 32, 32, 0, 96, 32, 32) 001c0000
    {0x83cc8, {288, 48, 32, 32, 64, 96, 32, 32}, 0x00001c00u},  // was (376, 48, 112, 32, 0, 0, 112, 32) 001c000e
    {0x83cdc, {400, 48, 192, 32, 0, 128, 192, 32}, 0x0e001c00u},  // was (304, 48, 32, 32, 64, 96, 32, 32) 001c0000
    {0x83d04, {281, 48, 32, 32, 64, 96, 32, 32}, 0x00001c00u},  // was (368, 48, 112, 32, 112, 0, 112, 32) 001c000e
    {0x83d18, {392, 52, 192, 40, 0, 168, 192, 40}, 0x0e001c00u},  // was (296, 48, 32, 32, 64, 96, 32, 32) 001c0000
    {0x83d40, {304, 48, 32, 32, 32, 96, 32, 32}, 0x00001c00u},  // was (408, 48, 128, 32, 104, 96, 128, 32) 0004000e
    {0x83d54, {404, 48, 168, 32, 88, 224, 168, 32}, 0x0e000400u},  // was (328, 48, 32, 32, 32, 96, 32, 32) 001c0000
    {0x83e58, {288, 48, 32, 32, 32, 64, 32, 32}, 0x00001c00u},  // was (0, 0, 0, 0, 0, 0, 0, 0) 00000000
    {0x83e6c, {384, 48, 160, 32, 0, 32, 160, 32}, 0x0e000400u},  // was (0, 0, 0, 0, 0, 0, 0, 0) 00000000
    {0x83e80, {456, 68, 16, 8, 0, 208, 16, 8}, 0x0e000400u},  // was (0, 0, 0, 0, 0, 0, 0, 0) 00000000
    {0x83e94, {476, 48, 24, 32, 48, 224, 24, 32}, 0x0e000400u},  // was (0, 0, 0, 0, 0, 0, 0, 0) 00000000
    {0x83ea8, {348, 48, 88, 32, 168, 128, 88, 32}, 0x0e000400u},  // was (0, 0, 0, 0, 0, 0, 0, 0) 00000000
    {0x83ebc, {288, 48, 32, 32, 128, 64, 32, 32}, 0x00001c00u},  // was (0, 0, 0, 0, 0, 0, 0, 0) 00000000
    {0x83ed0, {408, 68, 32, 8, 0, 192, 32, 8}, 0x0e000400u},  // was (0, 0, 0, 0, 0, 0, 0, 0) 00000000
    {0x83ee4, {436, 48, 88, 32, 0, 160, 88, 32}, 0x0e000400u},  // was (0, 0, 0, 0, 0, 0, 0, 0) 00000000
    {0x83ef8, {484, 48, 8, 32, 40, 224, 8, 32}, 0x0e000400u},  // was (0, 0, 0, 0, 0, 0, 0, 0) 00000000
    {0x83f0c, {344, 68, 16, 8, 200, 160, 16, 8}, 0x0e000400u},  // was (0, 0, 0, 0, 0, 0, 0, 0) 00000000
};
constexpr uintmax_t kMapSize = 542720;
constexpr char kMapSha1[] = "ce2c56a5ce48114812e1e6a58d89bec22f15ef99";
constexpr char kMapDiscPath[] = "data\\stmap_2due.dar";
std::atomic<bool> g_map_logged{false};
fs::path g_map_file;                    // the pack's file, known at the start (WatchMap)
std::atomic<bool> g_map_known{false};   // and still that file at its latest open (MapOpened)
std::vector<readpatch::Patch> g_map_patches;

// at each open of the map screen's file (DiscFile): the pack's file looked at again, the patch kept only while it is
// still the one known at the start
void MapOpened(const std::string& key) {
    if (g_map_file.empty() || key != kMapDiscPath) return;
    bool known = !KnownBytes(g_map_file, kMapSize, kMapSha1).empty();
    if (g_map_known.exchange(known) != known)
        LOGR("translation: %s %s: the map screen's titles %s", g_map_file.string().c_str(),
             known ? "is the known file again" : "is not the file known at the start",
             known ? "cut as the pack drew them" : "as the file has them");
}

// the pack's map screen known: each read of its file has the title parts and index entries above written in
void WatchMap() {
    const char* off = std::getenv("CV_TRANSLATION_MAP");
    if (off && std::strcmp(off, "0") == 0) {
        LOGR("translation: the map screen's titles as the pack has them (CV_TRANSLATION_MAP=0)");
        return;
    }
    auto it = g_files.find(kMapDiscPath);
    if (it == g_files.end()) return;
    std::vector<uint8_t> d = KnownBytes(it->second, kMapSize, kMapSha1);
    if (d.empty()) return;
    // each part's bytes in the known file, and those given instead
    auto patch = [&](uint32_t at, const uint8_t* now, size_t n) {
        g_map_patches.push_back({at, std::vector<uint8_t>(d.begin() + at, d.begin() + at + n),
                                 std::vector<uint8_t>(now, now + n)});
    };
    for (const MapIndex& m : kMapIndex) {
        uint32_t now[2] = {m.n, m.off};
        patch(m.at + 4, reinterpret_cast<const uint8_t*>(now), sizeof(now));
    }
    for (const MapPart& p : kMapParts) {
        uint8_t now[20];
        std::memcpy(now, p.rect, 16);
        std::memcpy(now + 16, &p.flags, 4);
        patch(p.at, now, sizeof(now));
    }
    g_map_file = it->second;
    g_map_known = true;
    kernel::g_file_read = [before = kernel::g_file_read](const std::string& path, uint64_t offset, uint8_t* data,
                                                         size_t size) {
        if (before) before(path, offset, data, size);
        if (!g_map_known.load(std::memory_order_relaxed) || !readpatch::IsDiscFile(path, kMapDiscPath)) return;
        if (readpatch::Apply(g_map_patches, offset, data, size) && !g_map_logged.exchange(true))
            LOGR("translation: the map screen's area titles cut as the pack drew them (%s)", path.c_str());
    };
}

// Tests only (a game a test drives: Testing, keyboard.cpp; tools/cvtest translation.json): the texts the game looks up
// by their ID as it gets them. CV_TEXT_PIN=<id> (1 to 65535): that ID's lookups, "translation" in the game state
// (TranslationJson below): how many, the last one's source (catalog: the pack's text given in place of the table's;
// table: the table's own) and both texts as the game has them, each change of source logged with its text.
// CV_TEXT_TRACE=1: each ID's first lookup logged, its source and text (to find one a scene draws). Without them (and in
// a player's game) a lookup takes no lock; with the pin alone, only the pinned ID's does
std::mutex g_seen_m;
std::set<uint32_t> g_seen;  // CV_TEXT_TRACE's IDs logged
struct Pin {
    long id = -1;
    uint64_t looked = 0;
    int source = -1;  // 0 table, 1 catalog
    uint32_t text = 0, table = 0;  // the addresses of the text given and of the table's own
} g_pin;

long TextPin() {  // -1 none
    static const long pin = [] {
        std::string v = TestSwitch("CV_TEXT_PIN");
        char* end = nullptr;
        long id = v.empty() ? 0 : std::strtol(v.c_str(), &end, 0);
        return end && !*end && id > 0 && id <= 0xFFFF ? id : -1L;
    }();
    return pin;
}

bool TextTrace() {
    static const bool on = TestSwitch("CV_TEXT_TRACE") == "1";
    return on;
}

std::string GuestText(uint8_t* base, uint32_t va) {
    std::string s;
    for (uint32_t i = 0; va && i < 1024 && mem::IsCommitted(va + i) && base[va + i]; i++) s += char(base[va + i]);
    return s;
}

std::string Printable(const std::string& s) {  // for the log: one line
    std::string out;
    for (char c : s) out += c == '\n' ? '|' : c;
    return out;
}

void Observe(uint8_t* base, uint32_t id, uint32_t original, uint32_t given) {
    long pin = TextPin();
    bool trace = TextTrace();
    if (!trace && long(id) != pin) return;  // nothing asked of this ID: no lock
    int source = given != original ? 1 : 0;
    std::lock_guard lock(g_seen_m);
    g_observer_locks.fetch_add(1, std::memory_order_relaxed);
    if (trace && g_seen.insert(id).second)
        LOGR("translation: text %u from the %s: %s", id, source ? "catalog" : "table",
             Printable(GuestText(base, given)).c_str());
    if (long(id) != pin) return;
    g_pin.id = pin;
    g_pin.looked++;
    g_pin.text = given;
    g_pin.table = original;
    if (source != g_pin.source)
        LOGR("translation: text %u (pinned) from the %s: %s", id, source ? "catalog" : "table",
             Printable(GuestText(base, given)).c_str());
    g_pin.source = source;
}

}  // namespace

// the game's start, before its files are opened (setup.cpp)
void TranslationInit() {
    if (g_translation.empty()) return;
    fs::path pack = cv::ModsFolder(app::ExeDir()) / g_translation;
    std::error_code ec;
    if (!fs::is_directory(pack, ec)) {
        LOGR("translation: %s is not in %s: the game as it is", g_translation.c_str(), pack.parent_path().string().c_str());
        return;
    }
    if (cv::kEurope) {
        LOGR("translation: %s is made for the USA release: the European one plays as it is", g_translation.c_str());
        return;
    }
    // its files, the voices only with translation_dub
    size_t voices = 0;
    fs::path files = pack / "files";
    for (auto it = fs::recursive_directory_iterator(files, ec); !ec && it != fs::recursive_directory_iterator();
         it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        std::string rel = Lower(fs::relative(it->path(), files, ec).string());
        if (rel.rfind("movie\\", 0) == 0 || rel.rfind("sound\\", 0) == 0) {
            voices++;
            if (!g_translation_dub) continue;
        }
        g_files[rel] = it->path();
    }
    if (!g_files.empty()) kernel::g_disc_file = DiscFile;
    if (auto status = g_files.find("data\\statusue.dar"); status != g_files.end()) WatchLabels(status->second);
    WatchHeader();
    WatchMap();
    // its texts
    fs::path catalog = pack / cv::kCatalogFile;
    bool texts = false;
    if (fs::is_regular_file(catalog, ec)) {
        texts = ReadCatalog(catalog, g_texts);
        if (!texts) LOGE("translation: %s is not a catalog of texts (CODPTBR1): drawn in English", catalog.string().c_str());
        else PcTexts(catalog);
    }
    g_active = texts && !g_texts.empty();
    LOGR("translation: %s, %zu files in place of the disc's (voices %s, %zu of them), %zu texts", g_translation.c_str(),
         g_files.size(), g_translation_dub ? "its own" : "the game's", voices, g_texts.size());
}

bool TranslationActive() { return g_active.load(std::memory_order_relaxed); }

// the text the game looked up by its ID (hooks.cpp, CV_TEXT), its address in guest memory: the pack's in place of the
// English one, the table's own otherwise
static uint32_t Lookup(uint8_t* base, uint32_t id, uint32_t original) {
    if (!g_active.load(std::memory_order_relaxed)) return original;
    // the table the game has now: English when its first text is (a language changed in the options loads another)
    uint32_t table = R32(base, cv::kStringTable);
    if (table != g_table.load(std::memory_order_relaxed)) {
        uint32_t first = table ? R32(base, table + 0x10) : 0;
        static const char kFirst[] = "Garibaldi Temple";
        g_english = first && std::memcmp(base + first, kFirst, sizeof(kFirst)) == 0;
        g_table = table;
        LOGR("translation: the string table at 0x%08X, %s", table, g_english.load() ? "English: translated" : "not English: as it is");
    }
    if (!g_english.load(std::memory_order_relaxed)) return original;
    std::call_once(g_guest_once, PlaceTexts);
    if (!g_active.load(std::memory_order_relaxed) || id >= g_guest.size() || !g_guest[id]) return original;
    return g_guest[id];
}

// Tests only (a game a test plays, CV_PAD_LIVE; tools/cvtest steal-words.json): the live entry textfill=<id>/<name>
// has the text of ID <id> given with its first %s filled by the text of ID <name>, both as the game would have them
// (the string table's, a translation's where it has one): a steal's words (2884, "Stole\n%s !") as a steal of that
// item (1364, "Ceremonial Tool") draws them, in whatever release and language plays, without writing over the
// game's texts (the text made is put in guest memory of its own, once). textfill=0/0 ends it. "fill" in the
// translation's state (TranslationJson): the IDs, the text made, how many times it was given, and what of the string
// table could not be read for the name (its every read checked, both ends: guestread::TableText), the step failed by
// the error logged. Only in a game a test drives (Testing)
std::atomic<uint32_t> g_fill_id{0}, g_fill_name{0}, g_fill_given{0}, g_fill_at{0};
std::atomic<int> g_fill_error{0};  // a guestread::TableError

static uint32_t TableText(const uint8_t* base, uint32_t id) {
    guestread::TableError error = guestread::TableError::kNone;
    uint32_t text = guestread::TableText(base, [](uint32_t va) { return mem::IsCommitted(va); }, cv::kStringTable, id, error);
    if (g_fill_error.exchange(int(error)) != int(error) && error != guestread::TableError::kNone)
        LOGE("translation: textfill: text %u: the string table's %s cannot be read (test)", id,
             guestread::TableErrorName(error));
    return text;
}

static uint32_t Filled(uint8_t* base, uint32_t id, uint32_t given) {
    uint32_t fill = g_fill_id.load(std::memory_order_relaxed), name_id = g_fill_name.load(std::memory_order_relaxed);
    if (!fill || id != fill) return given;
    uint32_t table_name = TableText(base, name_id);
    if (!table_name) return given;
    std::string format = GuestText(base, given), name = GuestText(base, Lookup(base, name_id, table_name));
    size_t at = format.find("%s");
    if (name.empty() || at == std::string::npos) {
        static std::atomic<bool> said{false};
        if (!said.exchange(true))
            LOGE("translation: textfill %u/%u: no %%s in the text or no text %u (test)", id, name_id, name_id);
        return given;
    }
    std::string text = format.substr(0, at) + name + format.substr(at + 2);
    static std::mutex m;
    static std::unordered_map<std::string, uint32_t> made;
    std::lock_guard lock(m);
    uint32_t& va = made[text];
    if (!va) {
        va = mem::AllocSystem(uint32_t(text.size() + 1));
        if (!va) return given;
        std::memcpy(base + va, text.c_str(), text.size() + 1);
        LOGR("translation: text %u given with text %u in its %%s (test): %s", id, name_id, Printable(text).c_str());
    }
    g_fill_given.fetch_add(1, std::memory_order_relaxed);
    g_fill_at.store(va, std::memory_order_relaxed);
    return va;
}

void TextFill(uint32_t id, uint32_t name) {
    if (!Testing()) {
        LOGE("translation: textfill refused: no test drives this game (Testing)");
        return;
    }
    g_fill_error = 0;
    g_fill_name = name;
    g_fill_id = id;
    g_fill_given = 0;
    g_fill_at = 0;
    LOGR("translation: textfill %u/%u (test)", id, name);
}

// what the game gets (hooks.cpp, CV_TEXT), seen by a test (Observe)
uint32_t TranslatedText(uint8_t* base, uint32_t id, uint32_t original) {
    uint32_t given = Lookup(base, id, original);
    if (Testing()) {
        Observe(base, id, original, given);
        given = Filled(base, id, given);
    }
    return given;
}

std::string GuestTextJson(const char* s, size_t n);  // pc_text.cpp

// "translation" in the game state (tests only, telemetry.cpp): {"active": <a catalog read>, "english": <the string
// table last seen the English one>, "pin": null or {"id", "looked": <lookups>, "source": "catalog" | "table", "text":
// <the text given>, "table": <the table's own>}} (Observe above)
std::string TranslationJson() {
    std::string out = std::string("{\"active\":") + (g_active.load() ? "true" : "false") +
                      ",\"english\":" + (g_english.load() ? "true" : "false") + ",\"pin\":";
    if (uint32_t fill = g_fill_id.load(); fill) {
        uint32_t at = g_fill_at.load();
        std::string made = at ? GuestText(mem::Base(), at) : std::string();
        // "pin": taken off the end, the fill put before it
        int error = g_fill_error.load();
        out = out.substr(0, out.size() - 6) + "\"fill\":{\"id\":" + std::to_string(fill) + ",\"name\":" +
              std::to_string(g_fill_name.load()) + ",\"given\":" + std::to_string(g_fill_given.load()) +
              ",\"text\":" + GuestTextJson(made.data(), made.size()) + ",\"error\":" +
              (error ? std::string("\"") + guestread::TableErrorName(guestread::TableError(error)) + "\"" : "null") +
              "},\"pin\":";
    }
    std::lock_guard lock(g_seen_m);
    if (g_pin.id < 0) return out + "null}";
    std::string text = GuestText(mem::Base(), g_pin.text), table = GuestText(mem::Base(), g_pin.table);
    return out + "{\"id\":" + std::to_string(g_pin.id) + ",\"looked\":" + std::to_string(g_pin.looked) +
           ",\"source\":\"" + (g_pin.source ? "catalog" : "table") + "\",\"text\":" +
           GuestTextJson(text.data(), text.size()) + ",\"table\":" + GuestTextJson(table.data(), table.size()) + "}}";
}
