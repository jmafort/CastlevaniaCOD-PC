// HD texture packs made for PCSX2, drawn in place of the game's textures.
//
// The Xbox release kept the PS2's textures: the same palette indices and colours. A PCSX2 pack names each picture
// by PCSX2's hashes of the PS2 texture, so each P8 texture the game uploads is hashed the way PCSX2 hashes it in GS
// memory, and a picture with that name replaces it:
//
//   <texture hash>-<palette hash>-<TEX0 bits>.png (or .dds, BC1 to BC3, which WIC also decodes)
//
//   texture hash   XXH3-64 of the texture's 256 byte GS blocks, row by row, each block in the GS's own layout of
//                  8 bit (16x16 texels) or 4 bit (32x16) indices; a texture smaller than a block, of its indices
//                  row by row instead
//   palette hash   XXH3-64 of its 256 (8 bit) or 16 (4 bit) colours as the GS holds them: R G B A bytes, alpha
//                  0..128 where the Xbox's is 0..255
//
// A 4 bit texture is 8 bit on the Xbox, its indices under 16. Pictures load in the background, scaled to the size
// set, their PS2 alpha doubled, with every mip level; the game's own texture is drawn until they are ready. They go
// in the textures folder beside the game (any folders inside it), which is looked for like the assets folder. Of two
// pictures with one name, the HD extras' (a folder named CastlevaniaCOD-PC-HD-extras) gives way to the other, and
// between others the first by path is drawn, the same one on Windows and Linux (Rank).
//
// Material maps: a pack's materials\manifest.json (schema pcsx2-material-replacements-v1, as the PCSX2 build of the
// game with material replacements reads it) names a normal map and an ORM map (occlusion, roughness, metalness) for a
// picture by the same hashes, "<texture>:<palette>:<region>:<TEX0 bits>", with how strongly each shades it. They load
// with the picture, at its size cap, and the renderer shades the picture's colour with them (the SDK's
// gpu/shaders.cpp, material). texture_pack_materials = false leaves them out. surface_depth (menu.cpp) sees into them
// too (parallax), as deep as the material's family has it (or the manifest's parallax_strength): its height map
// ("height" beside "normal" and "orm", grey, white the top) is how deep each point lies, or where it has none, its
// occlusion map, dark in their crevices and along a wall's mortar.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#ifdef _WIN32
#include <wincodec.h>
#include <wrl/client.h>
#else
#include <fstream>

#include "linux/image.h"  // Linux: PNG and DDS as WIC reads and writes them
#endif

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#define XXH_INLINE_ALL
#include <xxhash.h>

#include "app/app.h"
#include "core/log.h"
#include "gpu/ext.h"
#include "gpu/texture.h"
#include "kernel/kernel.h"
#include "ps2_buttons.h"
#include "ps2_cells.h"
#include "quit_art.h"

bool g_texture_pack = true;         // settings file: texture_pack
bool g_texture_pack_materials = true;  // texture_pack_materials: a pack's material maps (manifest.json) too
uint32_t g_texture_pack_size = 2048;  // texture_pack_size: the largest side a picture is loaded at, 0 as it is
uint32_t g_button_layout = 0;         // button_layout: 0 Xbox, 1 PS2 (its icons here, its shoulders in keyboard.cpp)

int RoomId();  // telemetry.cpp: map * 256 + room, -1 before the game has one
uint32_t SceneWord();  // telemetry.cpp: the game's scene word, 0x8000 while a room loads

namespace {

namespace fs = std::filesystem;
#ifdef _WIN32
using Microsoft::WRL::ComPtr;
#endif

// where a texel of a 16x16 8 bit block is in the block's bytes, and of a 32x16 4 bit block in its nibbles: four
// columns of four rows, each column's two halves of rows swapped on odd columns
uint32_t Block8(uint32_t x, uint32_t y) {
    uint32_t c = y >> 2, r = y & 3;
    return c * 64 + ((((x >> 2) & 1) ^ (r >> 1) ^ (c & 1)) << 5) + (((x >> 1) & 1) << 4) + ((r & 1) << 3) +
           ((x & 1) << 2) + (((x >> 3) & 1) << 1) + (r >> 1);
}
uint32_t Block4(uint32_t x, uint32_t y) {
    uint32_t c = y >> 2, r = y & 3;
    return c * 128 + ((((x >> 2) & 1) ^ (r >> 1) ^ (c & 1)) << 6) + (((x >> 1) & 1) << 5) + ((r & 1) << 4) +
           ((x & 1) << 3) + (((x >> 3) & 3) << 1) + (r >> 1);
}

uint64_t TextureHash(const std::vector<uint8_t>& idx, uint32_t w, uint32_t h, bool four) {
    uint32_t bw = four ? 32 : 16, bh = 16;
    if (w < bw || h < bh || w % bw || h % bh) return XXH3_64bits(idx.data(), idx.size());
    XXH3_state_t st;
    XXH3_64bits_reset(&st);
    uint8_t block[256];
    for (uint32_t by = 0; by < h; by += bh)
        for (uint32_t bx = 0; bx < w; bx += bw) {
            std::fill(std::begin(block), std::end(block), uint8_t(0));
            for (uint32_t y = 0; y < bh; y++) {
                const uint8_t* row = &idx[size_t(by + y) * w + bx];
                for (uint32_t x = 0; x < bw; x++) {
                    if (four) {
                        uint32_t n = Block4(x, y);
                        block[n >> 1] |= uint8_t((row[x] & 15) << ((n & 1) * 4));
                    } else {
                        block[Block8(x, y)] = row[x];
                    }
                }
            }
            XXH3_64bits_update(&st, block, sizeof(block));
        }
    return XXH3_64bits_digest(&st);
}

// A path as UTF-8, whatever its folders are called: on Windows from its UTF-16 names (an unpaired surrogate, which
// NTFS allows, as WTF-8 has it, so no two names give one string), on Linux its bytes as they are. Never the code
// page's narrow form (path::string() on Windows), which throws for a name the code page cannot hold (a folder named in
// Chinese on code page 1252; through 1.15's test builds that ended the game): every log line, sort key and name read
// here goes through this; the files themselves are opened by their native paths
std::string Utf8(const fs::path& p) {
#ifdef _WIN32
    const std::wstring& w = p.native();
    std::string s;
    s.reserve(w.size());
    for (size_t i = 0; i < w.size(); i++) {
        uint32_t c = w[i];
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < w.size() && w[i + 1] >= 0xDC00 && w[i + 1] < 0xE000)
            c = 0x10000 + ((c - 0xD800) << 10) + (uint32_t(w[++i]) - 0xDC00);
        if (c < 0x80) {
            s += char(c);
        } else if (c < 0x800) {
            s += char(0xC0 | c >> 6);
            s += char(0x80 | (c & 0x3F));
        } else if (c < 0x10000) {
            s += char(0xE0 | c >> 12);
            s += char(0x80 | (c >> 6 & 0x3F));
            s += char(0x80 | (c & 0x3F));
        } else {
            s += char(0xF0 | c >> 18);
            s += char(0x80 | (c >> 12 & 0x3F));
            s += char(0x80 | (c >> 6 & 0x3F));
            s += char(0x80 | (c & 0x3F));
        }
    }
    return s;
#else
    return p.native();
#endif
}

// a path written as UTF-8 (a material manifest's map, CV_TEXTURES on Linux), never through the code page
fs::path FromUtf8(const std::string& s) {
#ifdef _WIN32
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n > 0 ? n : 0), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return fs::path(w);
#else
    return fs::path(s);
#endif
}

// ASCII letters only, the same on every system and locale (bytes of UTF-8 above 0x7F kept as they are)
char AsciiUpper(char c) { return c >= 'a' && c <= 'z' ? char(c - 'a' + 'A') : c; }
char AsciiLower(char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; }

uint64_t PaletteHash(const uint32_t* palette, uint32_t n) {
    uint32_t gs[256];
    for (uint32_t i = 0; i < n; i++) {
        uint32_t c = palette[i];  // A R G B
        uint32_t a = ((c >> 24) + 1) >> 1;
        gs[i] = a << 24 | (c & 0xFF) << 16 | (c & 0xFF00) | ((c >> 16) & 0xFF);
    }
    return XXH3_64bits(gs, n * sizeof(uint32_t));
}

struct Key {
    uint64_t texture, palette;
    bool operator<(const Key& o) const { return texture != o.texture ? texture < o.texture : palette < o.palette; }
    bool operator==(const Key& o) const { return texture == o.texture && palette == o.palette; }
};

// The button icons are cells of a sheet of item icons, drawn with a palette of their own. The Xbox repainted those
// cells (A B X Y, L R, white and black: 8 bit, for their shading) in the PS2's places, so the PS2's 4 bit sheet,
// in the palette its icons were drawn with, is the Xbox sheet with the PS2's icons: O, triangle, square, X where B
// Y X A are, L1 L2 R1 R2 where L, white, R and black are (the PS2's shoulders, keyboard.cpp). A pack made from the
// PS2 game has that sheet; the PS2 layout draws it for the Xbox one. Without one (or with the pack off), the Xbox
// sheet with the PS2's button cells over it (ps2_buttons.h, OwnButtons). (The Xbox sheet's name came from
// CV_TEXPACK_MISSES on the controller settings screen.)
constexpr Key kXboxButtons = {0xf381b771eed6d1a7ull, 0x485f27ac31c8011full};
constexpr Key kPs2Buttons = {0x27818fa40a1117afull, 0x66279948575c23d7ull};
constexpr uint64_t kOwnButtons = 1ull << 61;  // OwnButtons' replacement id (a pack picture's is its index + 1,
                                              // a movie frame's has bit 62, movies.cpp)

// The Xbox drew buttons of its own in other sheets than the button sheet too, where the PS2 has its own: L and R
// beside the pause pages' arrows (the status sheet, issue 36) and on the shop's lists, where the PS2 has L1 and R1.
// The PS2 layout draws each with the PS2's cells (ps2_cells.h) over it in the sheet's own colours (OwnCells), the
// European languages' sheets too; with a pack, its picture of the sheet made for that layout (kPs2Variant) or the PS2
// game's (where the two sheets differ in those cells alone), else its picture of the Xbox sheet with the PS2's cells
// drawn in (IndexPictures, DrawCells): the page stays the pack's
constexpr uint64_t kOwnCells = kOwnButtons + 1;  // OwnCells' replacement ids: this + their index
bool Own(uint64_t id) { return id >= kOwnButtons && id < kOwnButtons + (1ull << 32); }
const cv::Ps2Sheet* SheetOf(uint64_t texture) {
    for (const cv::Ps2Sheet& s : cv::kPs2Sheets)
        if (s.texture == texture) return &s;
    return nullptr;
}

// A picture with an Xbox button drawn in (a tip's Y, the Glide lesson's) may come with its PS2 layout's version (the
// triangle there), named by the same texture hash and its palette hash with kPs2Variant flipped in: the PS2 layout
// draws that one where there is one, the Xbox layout the picture itself.
constexpr uint64_t kPs2Variant = 0x5053325F4C41594Full;  // "PS2_LAYO"

// Xbox textures a pack has under other names. On the PS2 each of these used part of its texture only (the rest is
// never sampled), and the rest held whatever else was in GS memory there, which PCSX2 hashed with it; the Xbox has
// that part blank, so the names cannot match. The used parts are the same pictures: found by their colours (the
// same palette, but for the two marked) and those parts (CV_TEXPACK_MISSES pictures against a pack's), each looked
// at. The names are the PS2 game's, so any PCSX2 pack of it has them; a picture caught with two or three different
// leftovers is there as often, any of them will do. Not here: Xbox textures that differ (the save screens' HARD DISK
// where the PS2 has MEMORY CARD, an icon sheet with an extra NEW!), and those no pack has.
struct Alias {
    Key xbox;
    Key ps2[3];
};
constexpr Alias kAliases[] = {
    {{0x0cf3381b4682dc75ull, 0xb014ec40749e17abull}, {{0xb6b4a1f431c15313ull, 0xb014ec40749e17abull}}},  // a misty backdrop
    {{0x146b17b78291a0daull, 0x46361247dbb7b045ull}, {{0x51240b26560f7efdull, 0x46361247dbb7b045ull}}},  // the Konami logo
    {{0x2df803e5a08f824aull, 0x887cfe00634f8c92ull},  // an arch and carved panels
     {{0x19a172cc2f3576b3ull, 0x887cfe00634f8c92ull}, {0x37b7ed40d9a49f51ull, 0x887cfe00634f8c92ull},
      {0x09c7b8db618feadfull, 0x887cfe00634f8c92ull}}},
    {{0x43cd7f2402145e02ull, 0xd63eec7aa2ab2be3ull}, {{0xff56bb0d4b8bb6d3ull, 0xd63eec7aa2ab2be3ull}}},  // a cloudy sky
    {{0x4cbd1e391f78ce11ull, 0x3b3c2ba9916b03e1ull},  // a floor of carved scrolls
     {{0x10a949fa295fb1fbull, 0x3b3c2ba9916b03e1ull}, {0x25be1d1b1ecdd45cull, 0x3b3c2ba9916b03e1ull}}},
    {{0x6c619b9c19ccc7acull, 0x5ee9432c853b6524ull}, {{0x6ef4962b126286eeull, 0x44d9cb6a52ad4540ull}}},  // dark water, 4 bit,
                                                                                                        // other colours
    {{0xc57de7c4b83fd34aull, 0x47911e17dd5e98b8ull},  // a mossy floor
     {{0x90bbc4ca79461f9dull, 0x47911e17dd5e98b8ull}, {0xe529931929ecbfccull, 0x47911e17dd5e98b8ull}}},
    {{0xe0274fd1ae6986b8ull, 0x990f730a3507fd8dull}, {{0x6d7882647efda698ull, 0x32ee5c1e2825e7dfull}}},  // pale rock, other
                                                                                                        // colours
};

// just enough JSON for a material manifest: objects, arrays, strings, numbers, true, false, null
struct Json {
    enum Kind { kNull, kBool, kNumber, kString, kArray, kObject } kind = kNull;
    double number = 0;
    std::string text;
    std::vector<Json> items;
    // an object's, key by key (two lists: a vector of pairs would hold a Json while it is incomplete)
    std::vector<std::string> keys;
    std::vector<Json> values;
    const Json* Get(const char* key) const {
        for (size_t i = 0; i < keys.size(); i++)
            if (keys[i] == key) return &values[i];
        return nullptr;
    }
    double Num(const char* key, double fallback) const {
        const Json* v = Get(key);
        return v && v->kind == kNumber ? v->number : fallback;
    }
    std::string Str(const char* key) const {
        const Json* v = Get(key);
        return v && v->kind == kString ? v->text : std::string();
    }
};

class JsonReader {
public:
    explicit JsonReader(const std::string& s) : s_(s) {}
    bool Read(Json& out) {
        bool ok = Value(out, 0);
        Space();
        return ok && i_ == s_.size();
    }

private:
    void Space() {
        while (i_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[i_]))) i_++;
    }
    bool Value(Json& v, int depth) {
        if (depth > 64) return false;
        Space();
        if (i_ >= s_.size()) return false;
        char c = s_[i_];
        if (c == '{') {
            v.kind = Json::kObject;
            i_++;
            Space();
            if (i_ < s_.size() && s_[i_] == '}') return ++i_, true;
            for (;;) {
                Space();
                std::string key;
                if (!String(key)) return false;
                Space();
                if (i_ >= s_.size() || s_[i_++] != ':') return false;
                Json item;
                if (!Value(item, depth + 1)) return false;
                v.keys.push_back(std::move(key));
                v.values.push_back(std::move(item));
                Space();
                if (i_ < s_.size() && s_[i_] == ',') {
                    i_++;
                    continue;
                }
                return i_ < s_.size() && s_[i_++] == '}';
            }
        }
        if (c == '[') {
            v.kind = Json::kArray;
            i_++;
            Space();
            if (i_ < s_.size() && s_[i_] == ']') return ++i_, true;
            for (;;) {
                Json item;
                if (!Value(item, depth + 1)) return false;
                v.items.push_back(std::move(item));
                Space();
                if (i_ < s_.size() && s_[i_] == ',') {
                    i_++;
                    continue;
                }
                return i_ < s_.size() && s_[i_++] == ']';
            }
        }
        if (c == '"') {
            v.kind = Json::kString;
            return String(v.text);
        }
        for (const char* word : {"true", "false", "null"})
            if (s_.compare(i_, std::strlen(word), word) == 0) {
                v.kind = word[0] == 'n' ? Json::kNull : Json::kBool;
                v.number = word[0] == 't';
                i_ += std::strlen(word);
                return true;
            }
        char* end = nullptr;
        v.number = std::strtod(s_.c_str() + i_, &end);
        if (end == s_.c_str() + i_) return false;
        v.kind = Json::kNumber;
        i_ = size_t(end - s_.c_str());
        return true;
    }
    // a string, its escapes kept as the character after the backslash (a manifest's names have none)
    bool String(std::string& out) {
        if (i_ >= s_.size() || s_[i_] != '"') return false;
        for (i_++; i_ < s_.size(); i_++) {
            char c = s_[i_];
            if (c == '"') return ++i_, true;
            if (c == '\\' && i_ + 1 < s_.size()) c = s_[++i_];
            out += c;
        }
        return false;
    }
    const std::string& s_;
    size_t i_ = 0;
};

// a manifest's material: its two maps, its height map if it has one, and how they shade (gpu::Material::params)
struct MaterialEntry {
    fs::path normal, orm, height;
    float params[3][4];
    float gloss[2];  // gpu::Material::gloss
};

class Pack {
public:
    // at the start: the pack's pictures indexed when it is on (else when it is first switched on, Epoch)
    void Init() {
        on_ = g_texture_pack;
        layout_ = g_button_layout;
        if (const char* list = std::getenv("CV_TEXPACK_WATCH"); list && Observing()) {  // name=texture-palette,...
            std::string s = list;
            for (size_t at = 0; at < s.size();) {
                size_t end = std::min(s.find(',', at), s.size());
                std::string item = s.substr(at, end - at);
                size_t eq = item.find('=');
                unsigned long long t = 0, p = 0;
                if (eq != std::string::npos && std::sscanf(item.c_str() + eq + 1, "%llx-%llx", &t, &p) == 2) {
                    Watch w;
                    w.name = item.substr(0, eq);
                    w.key = Key{t, p};
                    watch_.push_back(std::move(w));
                }
                at = end + 1;
            }
        }
        if (on_ && !indexing_.exchange(true)) Index();
    }

    bool HasMaterials() const { return ready_ && !materials_.empty(); }

    // the replacements' epoch (gpu::Extension::ReplaceEpoch), asked once a frame: the pack switched on or off while
    // the game runs moves it on, every texture then asking again; switched on for the first time, its pictures are
    // indexed on a thread of their own, the epoch moving on again once they are. The button layout changed moves it on
    // too: the button sheet asks again, for the PS2's icons or the Xbox's (Match), and so do the pictures with a
    // version for the PS2 layout (kPs2Variant)
    uint32_t Epoch() {
        uint32_t layout = g_button_layout;
        if (layout != layout_) {
            layout_ = layout;
            epoch_++;
            LOGR("texpack: the %s button icons", layout == 1 ? "PS2" : "Xbox");
        }
        bool on = g_texture_pack;
        if (on != on_) {
            on_ = on;
            epoch_++;
            LOGR("texpack: switched %s", on ? "on" : "off");
            if (on && !indexing_.exchange(true)) {
                try {
                    std::thread([this] { Index(); }).detach();
                } catch (const std::exception& e) {  // no thread to be had: tried again at the next switch
                    indexing_ = false;
                    LOGW("texpack: the pack's pictures not indexed (%s)", e.what());
                }
            }
        }
        return epoch_ + (ready_ ? 1u : 0u);
    }

private:
    // Of the pictures with one name, the one drawn: any other folder's before the HD extras' (the port's own pictures
    // of what packs lack, some of its folders made for one pack holding what another has: a pack's own picture is
    // drawn wherever it has one, whatever folders of the extras a player left in), then CV_TEXTURES' earlier folder
    // before a later one, then by path, its folders' names compared as NTFS lists them (letters as capitals), so the
    // choice is the same on Windows and on Linux, whose folders list in no order.
    //
    // The HD extras' picture: one with a folder named CastlevaniaCOD-PC-HD-extras on its path, the whole name and
    // nothing else (ASCII letters in either case), anywhere from the drive down: in the textures folder (or a
    // CV_TEXTURES folder), or the textures (or CV_TEXTURES) folder itself or a folder it is in, so CV_TEXTURES naming a
    // folder inside the extras is the extras too. A folder whose name only contains it (My-CastlevaniaCOD-PC-HD-
    // extras-remake) is another pack's.
    //
    // The order is by each name's UTF-8 (Utf8: the same bytes for the same name on both systems, whatever the code
    // page), its ASCII letters as capitals (AsciiUpper; the locale plays no part), compared byte by byte as unsigned,
    // so any other character, accented or not Latin, sorts by its Unicode code point after every ASCII one and is not
    // folded (É and é are two names here, where NTFS folds them: only the order between two such names of one
    // picture can differ from Explorer's, never between Windows and Linux); the exact path last
    struct Rank {
        bool extras = false;
        size_t folder = 0;
        std::string order, path;
        bool operator<(const Rank& o) const {
            if (extras != o.extras) return !extras;
            if (folder != o.folder) return folder < o.folder;
            return order != o.order ? order < o.order : path < o.path;
        }
    };
    static bool ExtrasFolder(const std::string& utf8) {
        static constexpr char kName[] = "castlevaniacod-pc-hd-extras";
        if (utf8.size() != sizeof(kName) - 1) return false;
        for (size_t i = 0; i < utf8.size(); i++)
            if (AsciiLower(utf8[i]) != kName[i]) return false;
        return true;
    }
    static Rank RankOf(const fs::path& root, size_t folder, const fs::path& file) {
        Rank r;
        r.folder = folder;
        std::error_code ec;
        fs::path whole = fs::absolute(root, ec);
        for (const fs::path& part : (ec ? root : whole).lexically_normal()) r.extras = r.extras || ExtrasFolder(Utf8(part));
        fs::path rel = file.lexically_relative(root);
        size_t parts = size_t(std::distance(rel.begin(), rel.end()));
        size_t n = 0;
        for (const fs::path& part : rel) {
            std::string s = Utf8(part);
            if (++n < parts) r.extras = r.extras || ExtrasFolder(s);  // a folder, not the picture's own name
            r.path += (r.path.empty() ? "" : "/") + s;
            std::transform(s.begin(), s.end(), s.begin(), AsciiUpper);
            r.order += s + '\x01';  // under any character of a name: a folder's own entries before a longer name's
        }
        return r;
    }

    // the startup's index, and the one a thread of its own makes when the pack is first switched on while the game
    // runs: nothing it meets may end the game (an exception left on that thread would), the pack left without its
    // pictures at worst
    void Index() {
        try {
            IndexPictures();
        } catch (const std::exception& e) {
            LOGW("texpack: the pack's pictures not indexed (%s); the game's own textures are drawn", e.what());
        } catch (...) {
            LOGW("texpack: the pack's pictures not indexed; the game's own textures are drawn");
        }
    }

    void IndexPictures() {
        std::string dirs;
        std::vector<fs::path> manifests;
        struct Found {
            Rank rank;
            fs::path file;
            bool extras_too;  // the HD extras have a picture of this name too
        };
        std::map<Key, Found> found;
        std::vector<fs::path> folders = Folders();
        for (size_t f = 0; f < folders.size(); f++) {
            const fs::path& dir = folders[f];
            std::error_code ec;
            for (auto it = fs::recursive_directory_iterator(dir, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
                if (!it->is_regular_file(ec)) continue;
                // a file that cannot be read as a picture's name or ranked: left out, said once, never the end
                try {
                    if (it->path().filename() == "manifest.json" && it->path().parent_path().filename() == "materials") {
                        manifests.push_back(it->path());
                        continue;
                    }
                    std::string ext = Utf8(it->path().extension());
                    std::transform(ext.begin(), ext.end(), ext.begin(), AsciiLower);
                    if (ext != ".png" && ext != ".dds") continue;
                    // texture-palette-bits, no region
                    std::string name = Utf8(it->path().stem());
                    unsigned long long t = 0, p = 0;
                    unsigned bits = 0;
                    char tail = 0;
                    if (std::sscanf(name.c_str(), "%llx-%llx-%8x%c", &t, &p, &bits, &tail) != 3) continue;
                    uint32_t psm = bits & 0x3F;
                    if (psm != 0x13 && psm != 0x14) continue;  // PSMT8, PSMT4
                    Rank rank = RankOf(dir, f, it->path());
                    bool extras = rank.extras;
                    auto [at, added] = found.try_emplace(Key{t, p}, Found{rank, it->path(), extras});
                    if (added) continue;
                    at->second.extras_too |= extras;
                    if (rank < at->second.rank) at->second.rank = std::move(rank), at->second.file = it->path();
                } catch (const std::exception& e) {
                    LOGW("texpack: %s left out (%s)", Utf8(it->path()).c_str(), e.what());
                }
            }
            dirs += (dirs.empty() ? "" : "; ") + Utf8(dir);
        }
        if (dirs.empty()) return;
        size_t beaten = 0;  // names the HD extras have a picture of and another folder too
        for (auto& [key, picture] : found) {
            beaten += picture.extras_too && !picture.rank.extras;
            index_.emplace(key, uint32_t(files_.size()));
            files_.push_back(std::move(picture.file));
            keys_.push_back(key);
        }
        LOGR("texpack: %zu pictures in %s, up to %u px", files_.size(), dirs.c_str(), g_texture_pack_size);
        if (beaten) LOGR("texpack: %zu of the HD extras' pictures left for another folder's of the same name", beaten);
        if (files_.empty()) return;
        state_.resize(files_.size());
        material_of_.assign(files_.size(), -1);
        static const bool off = std::getenv("CV_MATERIALS") && std::string(std::getenv("CV_MATERIALS")) == "0";
        if (g_texture_pack_materials && !off)
            for (const fs::path& m : manifests) {
                try {
                    ReadManifest(m);
                } catch (const std::exception& e) {
                    LOGW("texpack: %s left out (%s)", Utf8(m).c_str(), e.what());
                }
            }
        // a picture of a sheet with the Xbox's L and R (ps2_cells.h) whose pack has none made for the PS2 layout: that
        // layout's version of it is the same picture with the PS2's cells drawn in (Work), named as a version for the
        // layout would be (kPs2Variant), so the layout keeps the pack's picture of the sheet
        for (size_t i = 0, pictures = files_.size(); i < pictures; i++) {
            const cv::Ps2Sheet* sheet = SheetOf(keys_[i].texture);
            Key v{keys_[i].texture, keys_[i].palette ^ kPs2Variant};
            if (!sheet || index_.count(v)) continue;
            index_.emplace(v, uint32_t(files_.size()));
            files_.push_back(files_[i]);
            keys_.push_back(v);
            material_of_.push_back(material_of_[i]);
            state_.emplace_back();
            state_.back().cells = sheet;
        }
        unsigned n = std::clamp(std::thread::hardware_concurrency() / 2, 2u, 6u);
        for (unsigned i = 0; i < n; i++) std::thread([this] { Work(); }).detach();
        ready_ = true;
    }

public:
    uint64_t Replace(const gpu::TextureDesc& d, const uint8_t* guest, const uint32_t* palette) {
        Key tried{};
        // the pack off (or its pictures not indexed yet): the game's own texture, the census as without a pack
        uint64_t id = g_texture_pack && ready_ ? Match(d, guest, palette, tried) : 0;
        MenuLetters(d, guest, palette, tried);
        asked_.fetch_add(1, std::memory_order_relaxed);
        if (id) matched_.fetch_add(1, std::memory_order_relaxed);
        Census(d, guest, palette, id, tried);
        if (!id && g_button_layout == 1) id = OwnButtons(d, guest, palette);
        if (!id && g_button_layout == 1) id = OwnCells(d, guest, palette);
        if (Observing()) Uploaded(d, guest, palette, id, tried);
        return id;
    }

    // CV_TEXPACK_BINDS set (a test's switch: without it nothing here runs): which textures the draws were drawn with
    // and whether with the pack's picture, by the room and the pack's epoch they were drawn in, for the telemetry's
    // texpack.room, .watch and .largest (Telemetry). The renderer (the SDK's D3D12Backend::BindGuestTexture, the same on
    // Linux through vkd3d) asks Replace when a texture's bytes or the epoch change, Replaced while its picture loads,
    // and binds the picture from the draw where Replaced handed it over until Replace gives it another id (or none);
    // each bind then tells the extension (Sampled, widescreen.cpp), which tells Drawn: a picture handed over is bound at
    // the next draw of the texture whose id it is, and every draw of that texture after with the same id is drawn with
    // it (the renderer's own copy, no Replaced). CV_TEXPACK_BINDS=2 logs each picture's first bind in a room and epoch.
    // CV_TEXPACK_WATCH=<name>=<texture hash>-<palette hash>,...: the draws of those textures by name since the epoch.
    // Bound here is handed over, not drawn: the renderer makes the picture's GPU texture (and its material's maps)
    // after Replaced, and should that fail it draws the game's own texture and tells Sampled the same; it also keeps
    // a texture per palette address, which this, by the texture's address alone, does not. What was drawn is read from
    // the frame (the test texpack-drawn, tools/cvtest/probe-courtyard's colours)
    static bool Observing() {
        static const bool on = BindsSwitch() >= 1;
        return on;
    }
    // CV_TEXPACK_BINDS as written: 1, or 2 (with the bind lines); unset, empty, 0 or anything else, off
    static int BindsSwitch() {
        const char* v = std::getenv("CV_TEXPACK_BINDS");
        std::string s = v ? v : "";
        return s == "1" ? 1 : s == "2" ? 2 : 0;
    }

    // a draw bound the texture at data (Sampled, not a target); world: a 3D draw of the world (widescreen.cpp's
    // d_.world). The room's counts are of 3D draws: a 2D sheet the game draws with several palettes is a texture of
    // the renderer's for each (by the palette's address, D3D12Backend::BindGuestTexture), one address here
    void Drawn(uint32_t data, bool world) {
        if (!Observing()) return;
        std::lock_guard lock(obs_m_);
        auto it = uploads_.find(data);
        if (it == uploads_.end()) return;
        Upload& u = it->second;
        bool fresh = false;
        if (handed_.id && u.id == handed_.id) {
            u.bound = true;
            u.size = handed_;
            fresh = true;
            handed_ = {};
        }
        if (!world) return;
        // the room: started over by another room, another epoch, or a room loaded (the game's scene word 0x8000
        // while one loads, telemetry.cpp: a new game's first courtyard loads after its title, the same room number)
        bool loading = (SceneWord() & 0x8000) != 0;
        if (loading_room_ && !loading) loads_++;
        loading_room_ = loading;
        uint32_t epoch = epoch_.load() + (ready_ ? 1u : 0u);
        int room = RoomId();
        if (room != scope_.room || epoch != scope_.epoch || loads_ != scope_.load) {
            scope_ = Scope{};
            scope_.room = room;
            scope_.epoch = epoch;
            scope_.load = loads_;
        }
        scope_.draws++;
        scope_.bound_draws += u.bound;
        bool pack = u.id && !Own(u.id);
        if (u.eligible) {
            scope_.eligible.insert(u.key);
            if (pack) scope_.matched.insert(u.key);
            if (u.bound && scope_.bound.insert(u.key).second) {
                if (std::max(u.size.raw_w, u.size.raw_h) > std::max(scope_.largest.raw_w, scope_.largest.raw_h))
                    scope_.largest = u.size;
                scope_.widest = std::max({scope_.widest, u.size.w, u.size.h});
                if (Observing2())
                    LOGR("texpack bind: %d.%d epoch %u load %u %016llx-%016llx %s %ux%u at %ux%u%s", room >> 8,
                         room & 255, epoch, loads_, (unsigned long long)u.key.texture, (unsigned long long)u.key.palette,
                         pack ? Utf8(files_[size_t(u.id - 1)].filename()).c_str() : "the port's own", u.size.raw_w,
                         u.size.raw_h, u.size.w, u.size.h, fresh ? " (handed over now)" : "");
            }
        }
        for (Watch& w : watch_) {
            if (w.epoch != epoch) {
                w.epoch = epoch;
                w.draws = w.bound = 0;
                w.matched = false;
                w.picture.clear();
                w.size = {};
            }
            if (u.key == w.key || (pack && u.id <= keys_.size() && keys_[size_t(u.id - 1)] == w.key)) {
                w.draws++;
                w.bound += u.bound;
                w.matched |= pack;
                if (pack) w.picture = Utf8(files_[size_t(u.id - 1)].filename());
                if (u.bound) w.size = u.size;
            }
        }
    }

    // The title sheets in three languages are missing letters. Read the
    // corresponding heading once, from the mounted game or translation.
    uint64_t heading_hash_ = 0;
    std::vector<uint8_t> heading_;
    uint32_t heading_ink_[16]{};
    bool LoadHeading(const native_quit::art::Heading& h, const uint32_t* palette) {
        if (!h.archive) return true;
        if (heading_hash_ == h.hash) return !heading_.empty();
        heading_hash_ = h.hash;
        heading_.clear();
        std::vector<uint8_t> file;
        if (!kernel::ReadGameFile(std::string("D:\\data\\") + h.archive + ".dar", file)) return false;
        const auto* source = native_quit::art::HeadingPixels(file, h.id);
        if (!source || XXH3_64bits(source, 256 * 256) != h.hash) return false;
        gpu::TextureDesc d{};
        d.format = 0x0b;
        d.width = d.height = 256;
        if (!gpu::PaletteIndices(d, source, heading_) || heading_.size() != 256 * 256 ||
            std::any_of(heading_.begin(), heading_.end(), [](uint8_t i) { return i >= 16; })) {
            heading_.clear();
            return false;
        }
        for (int i = 0; i < 16; ++i) heading_ink_[i] = MenuPixel(palette[i]);
        return true;
    }

    static uint32_t MenuPixel(uint32_t c) {
        return (c & 0xff00ff00u) | ((c >> 16) & 255u) | ((c & 255u) << 16);
    }

    void MenuLetters(const gpu::TextureDesc& d, const uint8_t* guest, const uint32_t* palette, Key key) {
        namespace art = native_quit::art;
        if (!guest || !palette || d.width != 256 || d.height != 256 || d.depth > 1 || d.cube) return;
        if (!key.palette) key.palette = PaletteHash(palette, 16);
        if (key.palette != art::kTitleInk && key.palette != art::kPauseInk) return;
        if (key.texture && !art::Find(key.texture, key.palette)) return;
        std::vector<uint8_t> idx;
        if (!gpu::PaletteIndices(d, guest, idx) || idx.size() != 256 * 256) return;
        if (!key.texture) key.texture = TextureHash(idx, 256, 256, true);
        if (auto word = art::Find(key.texture, key.palette)) {
            if (!LoadHeading(word->heading, palette)) return;
            auto& label = art::Current(word->title);
            label.large = {};
            auto sample = [&](float u, float v, bool extra) {
                int at = int(v) * 256 + int(u);
                return extra ? heading_ink_[heading_[at]] : MenuPixel(palette[idx[at]]);
            };
            label.normal = art::Compose(*word, 1, sample);
            if (word->title) art::plus_label = {art::Compose(art::kPlus, 1, sample), {}};
        }
    }

    void PackLetters(const native_quit::art::Word& word, const gpu::Picture& r) {
        namespace art = native_quit::art;
        if (word.heading.archive && (heading_hash_ != word.heading.hash || heading_.empty())) return;
        // Use the pack's own mip levels. At small sizes, drawing every texel
        // of the largest picture would make the label sharper than the menu.
        auto stamp = [&](const art::Word& text, int detail) {
            size_t level = 0;
            uint32_t w = r.width, h = r.height;
            while (w >= 512u * detail && h >= 512u * detail && level + 1 < r.levels.size()) {
                w /= 2;
                h /= 2;
                ++level;
            }
            if (!w || !h || r.levels.empty() || r.levels[level].size() != size_t(w) * h * 4) return art::Stamp{};
            return art::Compose(text, int(w / 256), [&](float u, float v, bool extra) {
                if (extra) return heading_ink_[heading_[int(v) * 256 + int(u)]];
                size_t at = size_t(v * h / 256) * w + size_t(u * w / 256);
                auto p = r.levels[level].data() + 4 * at;
                return p[2] | uint32_t(p[1]) << 8 | uint32_t(p[0]) << 16 | uint32_t(p[3]) << 24;
            });
        };
        auto update = [&](art::Label& label, const art::Word& text) {
            auto normal = stamp(text, 2);
            if (normal.vertices.empty()) return;  // keep the game's own lettering
            label.normal = std::move(normal);
            if (label.normal.scale < int(r.width / 256)) label.large = stamp(text, 4);
        };
        update(art::Current(word.title), word);
        if (word.title) update(art::plus_label, art::kPlus);
    }

    // the PS2 layout's icons where the pack has none for the button sheet (or is off): the Xbox sheet as the game
    // draws it with the button palette, the PS2's button cells (ps2_buttons.h) over it in the PS2's colours. Only
    // the button cells are drawn with that palette; the rest of the sheet keeps the game's own
    uint64_t OwnButtons(const gpu::TextureDesc& d, const uint8_t* guest, const uint32_t* palette) {
        if (!guest || !palette || d.width != 256 || d.height != 256 || d.depth > 1 || d.cube) return 0;
        if (PaletteHash(palette, 256) != kXboxButtons.palette) return 0;
        std::vector<uint8_t> idx;
        if (!gpu::PaletteIndices(d, guest, idx) || idx.size() != 256 * 256 ||
            TextureHash(idx, 256, 256, false) != kXboxButtons.texture)
            return 0;
        std::lock_guard lock(m_);
        if (own_buttons_) return kOwnButtons;
        std::vector<uint8_t> px(idx.size() * 4);  // B G R A, the Xbox's alpha
        for (size_t i = 0; i < idx.size(); i++) {
            uint32_t c = palette[idx[i]];  // A R G B
            px[i * 4] = uint8_t(c);
            px[i * 4 + 1] = uint8_t(c >> 8);
            px[i * 4 + 2] = uint8_t(c >> 16);
            px[i * 4 + 3] = uint8_t(c >> 24);
        }
        for (const cv::ButtonStrip& s : cv::kPs2ButtonStrips)
            for (uint32_t y = 0; y < 24; y++)
                for (uint32_t x = 0; x < s.width; x++) {
                    char h = s.rows[y][x];
                    uint32_t c = cv::kPs2ButtonColours[h <= '9' ? h - '0' : h - 'a' + 10];  // R G B A
                    uint32_t a = c & 0xFF;
                    uint8_t* p = &px[(size_t(s.y + y) * 256 + s.x + x) * 4];
                    p[0] = uint8_t(c >> 8);
                    p[1] = uint8_t(c >> 16);
                    p[2] = uint8_t(c >> 24);
                    p[3] = uint8_t(std::min(255u, (a * 255u + 64) / 128));  // the PS2's alpha doubled, as a pack's
                }
        auto r = std::make_shared<gpu::Replacement>();
        r->width = r->height = 256;
        r->levels.push_back(std::move(px));
        MakeMipmaps(*r);
        own_buttons_ = std::move(r);
        LOGR("texpack: the PS2 button icons drawn by the port (no pack picture for them)");
        return kOwnButtons;
    }

    // the PS2 layout's cells (ps2_cells.h) where the pack has no picture of a sheet for that layout (or is off): the
    // sheet as the game draws it, in each of its palettes, with the PS2's texels in the cells (the same palette's
    // colours: the sheets are 4 bit, the cells their indices)
    uint64_t OwnCells(const gpu::TextureDesc& d, const uint8_t* guest, const uint32_t* palette) {
        if (!guest || !palette || d.width != 256 || d.height != 256 || d.depth > 1 || d.cube) return 0;
        std::vector<uint8_t> idx;
        if (!gpu::PaletteIndices(d, guest, idx) || idx.size() != 256 * 256 ||
            *std::max_element(idx.begin(), idx.end()) >= 16)
            return 0;
        const cv::Ps2Sheet* sheet = SheetOf(TextureHash(idx, 256, 256, true));
        if (!sheet) return 0;
        Key key{sheet->texture, PaletteHash(palette, 16)};
        std::lock_guard lock(m_);
        if (auto it = own_cells_index_.find(key); it != own_cells_index_.end()) return kOwnCells + it->second;
        for (const cv::Ps2CellAt& at : sheet->at) {
            if (!at.cell) continue;
            for (uint32_t y = 0; y < at.cell->height; y++)
                for (uint32_t x = 0; x < at.cell->width; x++) {
                    char h = at.cell->rows[y][x];
                    idx[size_t(at.y + y) * 256 + at.x + x] = uint8_t(h <= '9' ? h - '0' : h - 'a' + 10);
                }
        }
        std::vector<uint8_t> px(idx.size() * 4);  // B G R A, the Xbox's alpha
        for (size_t i = 0; i < idx.size(); i++) {
            uint32_t c = palette[idx[i]];  // A R G B
            px[i * 4] = uint8_t(c);
            px[i * 4 + 1] = uint8_t(c >> 8);
            px[i * 4 + 2] = uint8_t(c >> 16);
            px[i * 4 + 3] = uint8_t(c >> 24);
        }
        auto r = std::make_shared<gpu::Replacement>();
        r->width = r->height = 256;
        r->levels.push_back(std::move(px));
        MakeMipmaps(*r);
        if (own_cells_sheets_.insert(sheet->texture).second)
            LOGR("texpack: the PS2 button cells drawn by the port on %016llx", (unsigned long long)sheet->texture);
        own_cells_index_.emplace(key, own_cells_.size());
        own_cells_.push_back(std::move(r));
        return kOwnCells + (own_cells_.size() - 1);
    }

    uint64_t Match(const gpu::TextureDesc& d, const uint8_t* guest, const uint32_t* palette, Key& tried) {
        if (files_.empty() || !palette) return 0;
        std::vector<uint8_t> idx;
        if (!gpu::PaletteIndices(d, guest, idx)) return 0;
        Key key{TextureHash(idx, d.width, d.height, false), PaletteHash(palette, 256)};
        auto it = Find(key == kXboxButtons && g_button_layout == 1 ? kPs2Buttons : key);
        bool four = *std::max_element(idx.begin(), idx.end()) < 16;
        if (it == index_.end() && four) {
            key = Key{TextureHash(idx, d.width, d.height, true), PaletteHash(palette, 16)};
            // a sheet with the Xbox's L and R in the PS2 layout: the pack's picture of it for that layout, else the PS2
            // game's sheet, else its picture of the Xbox sheet with the PS2's cells drawn in (IndexPictures), else none
            // (OwnCells): never the Xbox's buttons
            const cv::Ps2Sheet* sheet = g_button_layout == 1 ? SheetOf(key.texture) : nullptr;
            if (!sheet) {
                it = Find(key);
            } else {
                it = index_.find(Key{key.texture, key.palette ^ kPs2Variant});
                if (sheet->ps2 && (it == index_.end() || state_[it->second].cells)) {
                    auto ps2 = Find(Key{sheet->ps2, key.palette});
                    if (ps2 != index_.end()) it = ps2;
                }
                if (it == index_.end()) {
                    tried = key;
                    return 0;
                }
                if (state_[it->second].cells) {
                    std::lock_guard lock(m_);
                    std::copy(palette, palette + 16, state_[it->second].colours);
                }
            }
        }
        tried = key;
        if (it == index_.end()) {
            Missed(key, d, idx, palette, four);
            return 0;
        }
        uint32_t i = it->second;
        std::lock_guard lock(m_);
        if (state_[i].stage == Stage::Idle) {
            state_[i].stage = Stage::Queued;
            loading_.fetch_add(1, std::memory_order_relaxed);
            queue_.push_back(i);
            cv_.notify_one();
        }
        return uint64_t(i) + 1;
    }

    std::shared_ptr<const gpu::Replacement> Replaced(uint64_t id) {
        std::lock_guard lock(m_);
        if (id == kOwnButtons) {
            if (own_buttons_ && Observing()) {
                std::lock_guard obs(obs_m_);
                handed_ = {id, 256, 256, 256, 256};
            }
            return own_buttons_;
        }
        if (Own(id)) {
            size_t n = size_t(id - kOwnCells);
            if (n >= own_cells_.size()) return std::make_shared<gpu::Replacement>();
            if (Observing()) {
                std::lock_guard obs(obs_m_);
                handed_ = {id, 256, 256, 256, 256};
            }
            return own_cells_[n];
        }
        Entry& e = state_[size_t(id - 1)];
        if (e.stage == Stage::Failed) return std::make_shared<gpu::Replacement>();  // empty: drawn as it was
        if (e.stage != Stage::Ready) return nullptr;
        e.stage = Stage::Idle;  // the renderer keeps it now; loaded again should it drop it
        const auto& key = keys_[size_t(id - 1)];
        if (const auto* word = native_quit::art::Find(key.texture, key.palette))
            PackLetters(*word, *e.pixels);
        if (Observing()) {
            std::lock_guard obs(obs_m_);
            const gpu::Material* m = e.pixels->material.get();
            handed_ = {id, e.raw_w, e.raw_h, e.pixels->width, e.pixels->height, m != nullptr, m && m->params[2][3] < 0};
        }
        // CV_TEXPACK_TRACE: every picture handed over, not only the first ones
        static const bool trace = std::getenv("CV_TEXPACK_TRACE") != nullptr;
        if (trace) LOGR("texpack: %s at %ux%u", Utf8(files_[size_t(id - 1)].filename()).c_str(), e.pixels->width, e.pixels->height);
        else LOG_FIRST(40, "texpack: %s at %ux%u", Utf8(files_[size_t(id - 1)].filename()).c_str(), e.pixels->width, e.pixels->height);
        return std::move(e.pixels);
    }

private:
    static bool Observing2() {
        static const bool on = BindsSwitch() == 2;
        return on;
    }

    // Replace's answer for the texture at d.data, kept for its draws (Drawn): its name as a pack's picture of it would
    // have it, whether a pack could have one (a P8 texture: its colours, its indices read), the id given. The renderer
    // drops a texture's picture when Replace gives it another id, keeps it when the same (D3D12Backend), and so here
    void Uploaded(const gpu::TextureDesc& d, const uint8_t* guest, const uint32_t* palette, uint64_t id, Key tried) {
        bool eligible = palette && guest;
        if (eligible && !tried.texture) {  // not looked for (the pack off, or not indexed yet): its name all the same
            std::vector<uint8_t> idx;
            eligible = gpu::PaletteIndices(d, guest, idx) && !idx.empty();
            if (eligible) {
                tried = Key{TextureHash(idx, d.width, d.height, false), PaletteHash(palette, 256)};
                if (*std::max_element(idx.begin(), idx.end()) < 16 && !Find(tried, false))
                    tried = Key{TextureHash(idx, d.width, d.height, true), PaletteHash(palette, 16)};
            }
        }
        std::lock_guard lock(obs_m_);
        Upload& u = uploads_[d.data];
        if (u.id != id) u.bound = false;
        u.id = id;
        u.key = tried;
        u.eligible = eligible && tried.texture;
    }
    // with the pack's index there: whether it has a picture of key (else its 4 bit name is the one to keep, as Match)
    bool Find(const Key& key, bool) const { return ready_ && Find(key) != index_.end(); }

    // a material manifest: each material whose picture the pack has, by that picture
    void ReadManifest(const fs::path& file) {
        std::ifstream f(file, std::ios::binary);
        std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        Json root;
        if (!JsonReader(text).Read(root) || root.kind != Json::kObject) {
            LOGW("texpack: %s is not a material manifest", Utf8(file).c_str());
            return;
        }
        if (root.Str("schema") != "pcsx2-material-replacements-v1") {
            LOGW("texpack: %s has schema %s, not pcsx2-material-replacements-v1", Utf8(file).c_str(),
                 root.Str("schema").c_str());
            return;
        }
        if (const Json* on = root.Get("enabled"); on && on->kind == Json::kBool && !on->number) {
            LOGR("texpack: %s has its materials turned off", Utf8(file).c_str());
            return;
        }
        const Json* list = root.Get("materials");
        size_t listed = list && list->kind == Json::kArray ? list->items.size() : 0, matched = 0, missing = 0,
               heights = 0;
        for (size_t n = 0; n < listed; n++) {
            const Json& m = list->items[n];
            unsigned long long t = 0, p = 0;
            if (std::sscanf(m.Str("semantic_key").c_str(), "%llx:%llx:", &t, &p) != 2) continue;
            const Json* maps = m.Get("maps");
            if (!maps) continue;
            // a map's path is the manifest folder's, never above it
            auto map = [&](const char* key) {
                std::string rel = maps->Str(key);  // UTF-8, as JSON is
                fs::path path = (file.parent_path() / FromUtf8(rel)).lexically_normal();
                bool inside = !rel.empty() && rel.find("..") == std::string::npos && FromUtf8(rel).is_relative();
                std::error_code ec;
                return inside && fs::is_regular_file(path, ec) ? path : fs::path();
            };
            MaterialEntry e{map("normal"), map("orm"), map("height"), {}, {}};
            if (e.normal.empty() || e.orm.empty()) {
                missing++;
                continue;
            }
            // as the PCSX2 build's defaults where the manifest says nothing
            const Json* r = m.Get("response");
            Json none;
            const Json& q = r ? *r : none;
            float light[3] = {-0.35f, -0.45f, 0.82f};
            if (const Json* l = q.Get("light_direction"); l && l->kind == Json::kArray && l->items.size() == 3)
                for (int i = 0; i < 3; i++) light[i] = float(l->items[size_t(i)].number);
            // how deep it reads under parallax (surface_depth: its height map, or the occlusion map as the depth):
            // masonry, rock and plaster fully; wood and iron less; leaves and grass, whose maps are veins and blades,
            // not at all
            std::string family = m.Str("material_family");
            float parallax = family == "vegetation" ? 0.0f : family == "iron" ? 0.5f : family == "wood" ? 0.6f : 1.0f;
            float params[3][4] = {
                {1.0f, float(q.Num("normal_strength", 1.0)), float(q.Num("response_strength", 0.75)),
                 float(q.Num("specular_strength", 0.35))},
                {light[0], light[1], light[2], 0.0f},
                {float(q.Num("ao_strength", 0.35)), float(q.Num("roughness_bias", 0.0)),
                 float(q.Num("metalness_scale", 1.0)), float(q.Num("parallax_strength", parallax))},
            };
            std::memcpy(e.params, params, sizeof(params));
            // ray traced reflections' gloss (gpu::Material::gloss): the pack's ORM maps are rough all over (about 0.8,
            // metalness 0), too rough for any reflection, so a family the castle has polished or forged is given its
            // own: iron (railings, gates, candelabra) as metal, dressed stone as a worn polish that shows at a low
            // angle. A manifest's reflect_roughness and reflect_metalness say it themselves
            float gr = family == "iron" ? 0.35f : family == "stone" ? 0.45f : family == "stone_masonry" ? 0.5f : 0.0f;
            float gm = family == "iron" ? 0.85f : 0.0f;
            e.gloss[0] = float(q.Num("reflect_roughness", gr));
            e.gloss[1] = float(q.Num("reflect_metalness", gm));
            auto it = Find(Key{t, p});
            if (it == index_.end()) continue;
            if (material_of_[it->second] < 0) {
                material_of_[it->second] = int(materials_.size());
                heights += !e.height.empty();
                materials_.push_back(std::move(e));
                matched++;
            }
        }
        LOGR("texpack: %zu materials in %s, %zu for pictures of the pack, %zu of them with height maps%s", listed,
             Utf8(file).c_str(), matched, heights,
             missing ? (", " + std::to_string(missing) + " without both maps").c_str() : "");
    }

    // the pack's picture for a texture, under its own name or the PS2's (kAliases); in the PS2 layout its version
    // for that layout first, where a pack has one (kPs2Variant)
    std::map<Key, uint32_t>::const_iterator Find(const Key& key) const {
        auto it = index_.end();
        if (g_button_layout == 1 && (it = index_.find(Key{key.texture, key.palette ^ kPs2Variant})) != index_.end())
            return it;
        it = index_.find(key);
        if (it != index_.end()) return it;
        for (const Alias& a : kAliases)
            if (a.xbox == key)
                for (const Key& ps2 : a.ps2)
                    if (ps2.texture && (it = index_.find(ps2)) != index_.end()) return it;
        return index_.end();
    }

    // CV_TEXPACK_CENSUS set: each texture the game uploads, once (its level 0 bytes and colours), with its format,
    // size and what the pack made of it: the picture, none for a P8 texture (its name as the pack would have it), or
    // not looked for, as the pack has pictures of P8 textures only
    void Census(const gpu::TextureDesc& d, const uint8_t* guest, const uint32_t* palette, uint64_t id, const Key& tried) {
        static const bool on = std::getenv("CV_TEXPACK_CENSUS") != nullptr;
        if (!on || !guest) return;
        uint64_t seen = XXH3_64bits(guest, gpu::LevelSize(d, 0)) ^ (palette ? XXH3_64bits(palette, 1024) * 31 : 0) ^
                        (uint64_t(d.format) << 56 | uint64_t(d.width) << 32 | d.height);
        std::string what;
        if (id) what = "picture " + Utf8(files_[size_t(id - 1)].filename());
        else if (!palette) what = "not looked for";
        else {
            char name[48];
            std::snprintf(name, sizeof(name), "none %016llx-%016llx", (unsigned long long)tried.texture,
                          (unsigned long long)tried.palette);
            what = name;
        }
        {
            std::lock_guard lock(m_);
            if (census_.insert(seen).second)
                LOGR("texpack census: %s %ux%u %u levels%s: %s", gpu::Format(d.format).name, d.width, d.height, d.levels,
                     d.cube ? " cube" : "", what.c_str());
        }
        if (palette && tried.texture) CensusEntry(d, guest, palette, id, tried);
    }

public:
    // CV_TEXPACK_CENSUS=<folder> (not 1): census.jsonl there, every paletted texture the game uploaded since it
    // started, by the name a pack's picture of it has, rewritten every few seconds (CensusFlush): its size, the pack's
    // picture and whether it has a material, how it was drawn (into the 3D world by a plain or a skinned vertex
    // program, the characters', or in 2D, and adding to the target or not), the maps it was seen on and its first
    // room; the game's
    // own texture is saved once as originals\<name>.png, as CV_TEXPACK_MISSES saves one
    static const fs::path& CensusDir() {
        static const fs::path dir = [] {
            const char* v = std::getenv("CV_TEXPACK_CENSUS");
            return v && std::string(v) != "1" ? fs::path(v) : fs::path();
        }();
        return dir;
    }

    // a draw sampled the texture at data
    void Used(uint32_t data, bool world, bool skinned, bool additive) {
        auto it = census_by_data_.find(data);
        if (it == census_by_data_.end()) return;
        CensusRow& c = census_list_[size_t(it->second)];
        (world ? (skinned ? c.skinned : c.world) : c.flat)++;
        c.additive += additive;
        int room = RoomId();
        if (room >= 0) {
            c.maps |= 1u << ((room >> 8) & 31);
            if (c.room < 0) c.room = room;
        }
    }

    // the census's name of the texture at data (a pack's picture's name for it), empty without the census
    std::string NameOf(uint32_t data) {
        auto it = census_by_data_.find(data);
        return it == census_by_data_.end() ? std::string() : census_list_[size_t(it->second)].name;
    }

    void CensusFlush() {
        if (CensusDir().empty() || census_list_.empty()) return;
        std::error_code ec;
        fs::create_directories(CensusDir(), ec);
        fs::path tmp = CensusDir() / "census.jsonl.tmp";
        {
            std::ofstream f(tmp);
            for (const CensusRow& c : census_list_) {
                std::string maps;
                for (int m = 0; m < 32; m++)
                    if ((c.maps >> m) & 1) maps += (maps.empty() ? "" : ",") + std::to_string(m);
                char room[16] = "";
                if (c.room >= 0) std::snprintf(room, sizeof(room), "%d.%d", c.room >> 8, c.room & 255);
                f << "{\"name\":\"" << c.name << "\",\"w\":" << c.w << ",\"h\":" << c.h << ",\"picture\":\"" << c.picture
                  << "\",\"material\":" << (c.material ? "true" : "false") << ",\"world\":" << c.world
                  << ",\"skinned\":" << c.skinned << ",\"flat\":" << c.flat << ",\"additive\":" << c.additive
                  << ",\"maps\":[" << maps << "],\"room\":\"" << room << "\"}\n";
            }
        }
        fs::rename(tmp, CensusDir() / "census.jsonl", ec);
    }

private:
    struct CensusRow {
        std::string name, picture;
        uint32_t w = 0, h = 0;
        bool material = false;
        uint64_t world = 0, skinned = 0, flat = 0, additive = 0;
        uint32_t maps = 0;
        int room = -1;
    };

    // the census's entry for a texture just uploaded at d.data, made the first time its name is met
    void CensusEntry(const gpu::TextureDesc& d, const uint8_t* guest, const uint32_t* palette, uint64_t id,
                     const Key& tried) {
        if (CensusDir().empty()) return;
        auto it = census_index_.find(tried);
        if (it == census_index_.end()) {
            std::vector<uint8_t> idx;
            if (!gpu::PaletteIndices(d, guest, idx)) return;
            bool four = Key{TextureHash(idx, d.width, d.height, false), PaletteHash(palette, 256)} != tried;
            char name[64];
            std::snprintf(name, sizeof(name), "%016llx-%016llx-000000%02x", (unsigned long long)tried.texture,
                          (unsigned long long)tried.palette, four ? 0x14 : 0x13);
            CensusRow c;
            c.name = name;
            c.w = d.width;
            c.h = d.height;
            if (id) {
                c.picture = Utf8(files_[size_t(id - 1)].filename());
                c.material = material_of_.size() > id - 1 && material_of_[size_t(id - 1)] >= 0;
            }
            it = census_index_.emplace(tried, int(census_list_.size())).first;
            census_list_.push_back(std::move(c));
            fs::path file = CensusDir() / "originals" / (std::string(name) + ".png");
            std::vector<uint8_t> px(idx.size() * 4);  // B G R A, the PS2's alpha
            for (size_t i = 0; i < idx.size(); i++) {
                uint32_t col = palette[idx[i]];
                px[i * 4] = uint8_t(col);
                px[i * 4 + 1] = uint8_t(col >> 8);
                px[i * 4 + 2] = uint8_t(col >> 16);
                px[i * 4 + 3] = uint8_t(((col >> 24) + 1) >> 1);
            }
            std::thread([file, px = std::move(px), w = d.width, h = d.height] { SavePng(file, px, w, h); }).detach();
        }
        census_by_data_[d.data] = it->second;
    }

    // CV_TEXPACK_MISSES set: each texture the pack has no picture for, once, as the pack would name it, with a 4 bit
    // one's colours (RRGGBB), to find a texture's name for a pack. Set to a folder rather than 1, the texture is saved
    // there too, a PNG named as its picture would be (the PSM alone in the TEX0 bits, which is all this reads) with
    // the PS2's alpha, as PCSX2 dumps a texture: an upscaled copy of it in the textures folder replaces it.
    void Missed(const Key& key, const gpu::TextureDesc& d, const std::vector<uint8_t>& idx, const uint32_t* palette,
                bool four) {
        static const char* to = std::getenv("CV_TEXPACK_MISSES");
        if (!to) return;
        {
            std::lock_guard lock(m_);
            if (!missed_.insert(key).second) return;
        }
        char colours[16 * 7 + 1] = {};
        for (uint32_t i = 0; four && i < 16; i++) std::snprintf(colours + i * 7, 8, " %06X", palette[i] & 0xFFFFFF);
        char name[64];
        std::snprintf(name, sizeof(name), "%016llx-%016llx-000000%02x", (unsigned long long)key.texture,
                      (unsigned long long)key.palette, four ? 0x14 : 0x13);
        LOGR("texpack: no picture for %s, %ux%u%s%s", name, d.width, d.height, four ? ", 4 bit:" : "", colours);
        if (std::string(to) == "1") return;
        fs::path file = fs::path(to) / (std::string(name) + ".png");
        std::vector<uint8_t> px(idx.size() * 4);  // B G R A
        for (size_t i = 0; i < idx.size(); i++) {
            uint32_t c = palette[idx[i]];
            px[i * 4] = uint8_t(c);
            px[i * 4 + 1] = uint8_t(c >> 8);
            px[i * 4 + 2] = uint8_t(c >> 16);
            px[i * 4 + 3] = uint8_t(((c >> 24) + 1) >> 1);
        }
        std::thread([file, px = std::move(px), w = d.width, h = d.height] { SavePng(file, px, w, h); }).detach();
    }

    static void SavePng(const fs::path& file, const std::vector<uint8_t>& bgra, uint32_t w, uint32_t h) {
        std::error_code ec;
        fs::create_directories(file.parent_path(), ec);
#ifndef _WIN32
        if (!linuximage::WritePng(file, bgra.data(), w, h, w * 4)) LOGW("texpack: %s not written", Utf8(file).c_str());
    }
#else
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        ComPtr<IWICImagingFactory> wic;
        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapEncoder> enc;
        ComPtr<IWICBitmapFrameEncode> frame;
        WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
        bool ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) &&
                  SUCCEEDED(wic->CreateStream(&stream)) &&
                  SUCCEEDED(stream->InitializeFromFilename(file.c_str(), GENERIC_WRITE)) &&
                  SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) &&
                  SUCCEEDED(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache)) &&
                  SUCCEEDED(enc->CreateNewFrame(&frame, nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) &&
                  SUCCEEDED(frame->SetSize(w, h)) && SUCCEEDED(frame->SetPixelFormat(&fmt)) &&
                  fmt == GUID_WICPixelFormat32bppBGRA &&
                  SUCCEEDED(frame->WritePixels(h, w * 4, UINT(bgra.size()), const_cast<BYTE*>(bgra.data()))) &&
                  SUCCEEDED(frame->Commit()) && SUCCEEDED(enc->Commit());
        if (!ok) LOGW("texpack: %s not written", Utf8(file).c_str());
        frame.Reset();
        enc.Reset();
        stream.Reset();
        wic.Reset();
        CoUninitialize();
    }
#endif

    enum class Stage { Idle, Queued, Ready, Failed };
    struct Entry {
        Stage stage = Stage::Idle;
        std::shared_ptr<gpu::Replacement> pixels;
        uint32_t raw_w = 0, raw_h = 0;  // its file's size, before the size cap (LoadPicture)
        const cv::Ps2Sheet* cells = nullptr;  // a PS2 layout version made here: the sheet's cells drawn in its picture
        uint32_t colours[16] = {};            // in these colours, the texture's palette (A R G B), set by Match
    };

    // the textures folder; CV_TEXTURES set, its folders instead (separated by ;), a picture in an earlier one taking
    // the place of one with the same name in a later one (but for the HD extras', Rank): pictures tried out beside a
    // pack without changing it
    static std::vector<fs::path> Folders() {
        std::error_code ec;
        std::vector<fs::path> dirs;
        // read as the system holds it: on Windows its UTF-16 (the narrow getenv would make a name outside the code
        // page into question marks), on Linux its bytes
#ifdef _WIN32
        if (const wchar_t* list = _wgetenv(L"CV_TEXTURES")) {
            std::wstring s = list;
#else
        if (const char* list = std::getenv("CV_TEXTURES")) {
            std::string s = list;
#endif
            for (size_t at = 0; at <= s.size();) {
                size_t end = std::min(s.find(';', at), s.size());
                fs::path dir(s.substr(at, end - at));
                if (end > at && fs::is_directory(dir, ec)) dirs.push_back(std::move(dir));
                at = end + 1;
            }
            return dirs;
        }
        fs::path dir = app::ExeDir();
        for (int i = 0; i < 6; i++) {
            if (fs::is_directory(dir / "textures", ec)) return {dir / "textures"};
            if (!dir.has_parent_path() || dir.parent_path() == dir) break;
            dir = dir.parent_path();
        }
        return {};
    }

    void Work() {
#ifdef _WIN32
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        ComPtr<IWICImagingFactory> wic;
        CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic));
        Codec codec = wic.Get();
#else
        Codec codec = nullptr;
#endif
        for (;;) {
            uint32_t i;
            {
                std::unique_lock lock(m_);
                cv_.wait(lock, [this] { return !queue_.empty(); });
                i = queue_.front();
                queue_.pop_front();
            }
            uint32_t raw_w = 0, raw_h = 0;
            const cv::Ps2Sheet* cells;
            uint32_t colours[16];
            {
                std::lock_guard lock(m_);
                cells = state_[i].cells;
                std::copy(std::begin(state_[i].colours), std::end(state_[i].colours), colours);
            }
            std::shared_ptr<gpu::Replacement> r;
            // a picture that cannot be opened is drawn as the game's own (Failed), never the end of the game
            try {
                r = std::make_shared<gpu::Replacement>();
                if (LoadBase(codec, files_[i], true, *r, &raw_w, &raw_h)) {
                    if (cells) DrawPackCells(codec, i, *r, *cells, colours);
                    MakeMipmaps(*r);
                } else {
                    LOGW("texpack: %s does not load", Utf8(files_[i].filename()).c_str());
                    r.reset();
                }
            } catch (const std::exception& e) {
                LOGW("texpack: %s (%s)", Utf8(files_[i].filename()).c_str(), e.what());
                r.reset();
            }
            if (r && material_of_[i] >= 0) try {
                const MaterialEntry& e = materials_[size_t(material_of_[i])];
                auto m = std::make_shared<gpu::Material>();
                bool ok = LoadPicture(codec, e.normal, false, m->normal) && LoadPicture(codec, e.orm, false, m->orm);
                if (ok) {
                    std::memcpy(m->params, e.params, sizeof(m->params));
                    std::memcpy(m->gloss, e.gloss, sizeof(m->gloss));
                    // the height map into the ORM map's alpha, each level from its own (the ORM map's colours are
                    // averaged unweighted, its alpha 255 as they were); the parallax's share made negative says so
                    if (!e.height.empty()) {
                        if (AddHeight(codec, e.height, m->orm))
                            m->params[2][3] = -std::abs(m->params[2][3]);
                        else
                            LOGW("texpack: %s does not load at its ORM map's size; its occlusion is read as the depth",
                                 Utf8(e.height.filename()).c_str());
                    }
                    r->material = std::move(m);
                    mapped_.fetch_add(1, std::memory_order_relaxed);
                    static std::atomic<int> logged{0};
                    if (logged.fetch_add(1) < 8)
                        LOGR("texpack: %s with its material maps", Utf8(files_[i].filename()).c_str());
                } else {
                    LOGW("texpack: the material maps of %s do not load", Utf8(files_[i].filename()).c_str());
                }
            } catch (const std::exception& e) {  // the picture without its material maps
                LOGW("texpack: the material maps of %s do not load (%s)", Utf8(files_[i].filename()).c_str(), e.what());
            }
            std::lock_guard lock(m_);
            state_[i].pixels = std::move(r);
            state_[i].stage = state_[i].pixels ? Stage::Ready : Stage::Failed;
            state_[i].raw_w = raw_w;
            state_[i].raw_h = raw_h;
            loading_.fetch_sub(1, std::memory_order_relaxed);
        }
    }

    // BGRA at half the size, each texel the mean of four, their colour weighted by their alpha: the colour under
    // transparent texels (a PS2 picture's is often a key colour, a green) would otherwise run into the edges of what
    // is drawn where a picture is drawn smaller than it is
    static std::vector<uint8_t> Half(const std::vector<uint8_t>& a, uint32_t lw, uint32_t lh) {
        uint32_t nw = std::max(lw / 2, 1u), nh = std::max(lh / 2, 1u);
        std::vector<uint8_t> b(size_t(nw) * nh * 4);
        for (uint32_t y = 0; y < nh; y++)
            for (uint32_t x = 0; x < nw; x++) {
                uint32_t x0 = std::min(x * 2, lw - 1), x1 = std::min(x * 2 + 1, lw - 1);
                uint32_t y0 = std::min(y * 2, lh - 1), y1 = std::min(y * 2 + 1, lh - 1);
                const uint8_t* t[4] = {&a[(size_t(y0) * lw + x0) * 4], &a[(size_t(y0) * lw + x1) * 4],
                                       &a[(size_t(y1) * lw + x0) * 4], &a[(size_t(y1) * lw + x1) * 4]};
                uint32_t alpha = t[0][3] + t[1][3] + t[2][3] + t[3][3];
                uint8_t* o = &b[(size_t(y) * nw + x) * 4];
                for (uint32_t c = 0; c < 3; c++) {
                    uint32_t s = 0, w = 0;
                    for (const uint8_t* p : t) {
                        s += alpha ? p[c] * p[3] : p[c];
                        w += alpha ? p[3] : 1;
                    }
                    o[c] = uint8_t((s + w / 2) / w);
                }
                o[3] = uint8_t((alpha + 2) / 4);
            }
        return b;
    }

    // Use the pack's full-resolution cells when available. Rebuild the mip chain after replacing both buttons.
    static void DrawCells(gpu::Replacement& r, const cv::Ps2Sheet& sheet, const uint32_t* colours,
                          const gpu::Picture* buttons) {
        if (r.levels.empty() || !r.width || !r.height) return;
        std::vector<uint8_t>& px = r.levels[0];
        for (const cv::Ps2CellAt& at : sheet.at) {
            if (!at.cell) continue;
            uint32_t x0 = at.x * r.width / 256, x1 = (at.x + at.cell->width) * r.width / 256;
            uint32_t y0 = at.y * r.height / 256, y1 = (at.y + at.cell->height) * r.height / 256;
            if (buttons) {
                for (uint32_t y = y0; y < y1; y++) {
                    size_t pos = (size_t(y) * r.width + x0) * 4;
                    std::memcpy(&px[pos], &buttons->levels[0][pos], (x1 - x0) * 4);
                }
                continue;
            }
            for (uint32_t y = y0; y < y1 && y < r.height; y++)
                for (uint32_t x = x0; x < x1 && x < r.width; x++) {
                    int cx = std::clamp(int(uint64_t(x) * 256 / r.width) - at.x, 0, at.cell->width - 1);
                    int cy = std::clamp(int(uint64_t(y) * 256 / r.height) - at.y, 0, at.cell->height - 1);
                    char h = at.cell->rows[cy][cx];
                    uint32_t c = colours[h <= '9' ? h - '0' : h - 'a' + 10];
                    uint8_t* p = &px[(size_t(y) * r.width + x) * 4];
                    p[0] = uint8_t(c);
                    p[1] = uint8_t(c >> 8);
                    p[2] = uint8_t(c >> 16);
                    p[3] = uint8_t(c >> 24);
                }
        }
    }

    static void MakeMipmaps(gpu::Picture& r) {
        for (uint32_t lw = r.width, lh = r.height; lw > 1 || lh > 1;) {
            r.levels.push_back(Half(r.levels.back(), lw, lh));
            lw = std::max(lw / 2, 1u);
            lh = std::max(lh / 2, 1u);
        }
    }

    // the worker's picture decoder: WIC on Windows; on Linux stb and the DDS reader (runtime/linux/image.h) need none
#ifdef _WIN32
    using Codec = IWICImagingFactory*;
#else
    using Codec = std::nullptr_t;
#endif

    void DrawPackCells(Codec codec, uint32_t i, gpu::Replacement& r, const cv::Ps2Sheet& cells,
                       const uint32_t* colours) const {
        // The PS2 status sheet says "mon" instead of "mons" and has a different level label.
        // Borrow only the buttons, in the matching palette, even for a translated page.
        const bool shop = cells.at[0].cell == &cv::kCellShopR1L1;
        const Key source{shop ? cv::kPs2Shop : cv::kPs2Status, keys_[i].palette ^ kPs2Variant};
        gpu::Picture buttons;
        bool hd = false;
        if (auto it = index_.find(source); it != index_.end()) {
            try {
                hd = LoadBase(codec, files_[it->second], true, buttons) &&
                     buttons.width == r.width && buttons.height == r.height;
            } catch (const std::exception& e) {
                LOGW("texpack: %s (%s)", Utf8(files_[it->second].filename()).c_str(), e.what());
            }
        }
        DrawCells(r, cells, colours, hd ? &buttons : nullptr);
        static std::atomic<int> logged{0};
        if (logged.fetch_add(1) < 16)
            LOGR("texpack: %s with the PS2 button cells drawn in%s", Utf8(files_[i].filename()).c_str(),
                 hd ? " from the HD sheet" : "");
    }

    static bool LoadPicture(Codec codec, const fs::path& file, bool ps2_alpha, gpu::Picture& out) {
        if (!LoadBase(codec, file, ps2_alpha, out)) return false;
        MakeMipmaps(out);
        return true;
    }

    // a height map (grey, 1 the top) into the alpha of orm's levels: its own levels from the one at orm's size (a
    // larger map's halves; the levels are made with orm's alpha 255, so their colours were averaged unweighted)
    static bool AddHeight(Codec codec, const fs::path& file, gpu::Picture& orm) {
        gpu::Picture h;
        if (!LoadPicture(codec, file, false, h)) return false;
        size_t first = 0;
        while (first < h.levels.size() && (std::max(h.width >> first, 1u) > orm.width ||
                                           std::max(h.height >> first, 1u) > orm.height))
            first++;
        if (first >= h.levels.size() || std::max(h.width >> first, 1u) != orm.width ||
            std::max(h.height >> first, 1u) != orm.height || h.levels.size() - first < orm.levels.size())
            return false;
        for (size_t l = 0; l < orm.levels.size(); l++) {
            std::vector<uint8_t>& o = orm.levels[l];
            const std::vector<uint8_t>& g = h.levels[first + l];
            if (g.size() != o.size()) return false;
            for (size_t i = 3; i < o.size(); i += 4) o[i] = g[i - 1];  // its red, a grey's
        }
        return true;
    }

    // a picture file as BGRA pixels
    static bool Decode(Codec codec, const fs::path& file, std::vector<uint8_t>& px, uint32_t& w, uint32_t& h) {
#ifdef _WIN32
        if (!codec) return false;
        ComPtr<IWICBitmapDecoder> dec;
        ComPtr<IWICBitmapFrameDecode> frame;
        ComPtr<IWICFormatConverter> conv;
        if (FAILED(codec->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand,
                                                    &dec)) ||
            FAILED(dec->GetFrame(0, &frame)) || FAILED(codec->CreateFormatConverter(&conv)) ||
            FAILED(conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                                    WICBitmapPaletteTypeCustom)))
            return false;
        UINT cw = 0, ch = 0;
        conv->GetSize(&cw, &ch);
        if (!cw || !ch) return false;
        px.resize(size_t(cw) * ch * 4);
        if (FAILED(conv->CopyPixels(nullptr, cw * 4, UINT(px.size()), px.data()))) return false;
        w = cw;
        h = ch;
        return true;
#else
        std::string ext = Utf8(file.extension());
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        if (ext == ".dds") {
            std::ifstream f(file, std::ios::binary);
            std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), {});
            return linuximage::ReadDds(bytes, px, w, h) && w && h;
        }
        return linuximage::ReadFile(file, px, w, h) && w && h;
#endif
    }

    // a picture as BGRA levels; ps2_alpha: its alpha is the PS2's (128 opaque), a material map's is not
    // Decode only the base level. A composite sheet needs its lower levels just once, after the buttons are in.
    static bool LoadBase(Codec codec, const fs::path& file, bool ps2_alpha, gpu::Picture& out,
                         uint32_t* raw_w = nullptr, uint32_t* raw_h = nullptr) {
        std::vector<uint8_t> px;
        uint32_t w = 0, h = 0;
        if (!Decode(codec, file, px, w, h)) return false;
        if (raw_w) *raw_w = w;
        if (raw_h) *raw_h = h;
        // the PS2's alpha doubled; all but none (3 of 128 or less) none at all. A pack's transparent parts keep
        // some 1s from its compression, and 1 doubled passed the game's alpha test of its walls (2 or more): those
        // texels, drawn at 1% and writing depth, hid what is behind them. The save room's window (5.27) lost its
        // grille that way to a wall picture (f2ea6aeb36a931e5) whose opening is 1s where the game's texture has 0s
        if (ps2_alpha)
            for (size_t i = 3; i < px.size(); i += 4)
                px[i] = px[i] <= 3 ? 0 : uint8_t(std::min(255u, (px[i] * 255u + 64) / 128));
        uint32_t cap = g_texture_pack_size ? g_texture_pack_size : 16384;
        while (std::max(w, h) > cap && w > 1 && h > 1) {
            px = Half(px, w, h);
            w /= 2;
            h /= 2;
        }
        out.width = w;
        out.height = h;
        out.levels.clear();
        out.levels.push_back(std::move(px));
        return true;
    }

public:
    // telemetry's "texpack" (telemetry.cpp): on, its pictures indexed, and the textures that asked for a picture and
    // got one since the start, the materials its manifests list and the pictures loaded with theirs
    // With CV_TEXPACK_BINDS (Drawn) also: epoch, the replacements' (Epoch's), loading, the pictures queued or loading;
    // room, the textures the 3D draws drew in the room since it loaded, in this epoch (map, room, epoch, load: any of
    // them changed starts it over), by their names: eligible (P8, a pack could have a picture of it), matched (the pack
    // has one) and bound (drawn with it), the draws (with a picture bound), largest, of the pictures bound the one
    // whose file is the largest (its file's size raw_w, raw_h, and w, h as bound: the size cap's), and widest, the
    // largest side of a picture bound; watch, each of CV_TEXPACK_WATCH's names in this epoch: its 3D draws, those
    // with its picture bound (bound), whether the pack had one (matched), its file (picture) and sizes, and whether
    // the picture bound came with its material's normal and ORM maps (material) and a height map (height)
    std::string Telemetry() {
        std::string s = std::string("{\"on\":") + (g_texture_pack ? "true" : "false") + ",\"ready\":" +
                        (ready_ ? "true" : "false") + ",\"asked\":" + std::to_string(asked_.load()) +
                        ",\"matched\":" + std::to_string(matched_.load()) +
                        ",\"materials\":" + std::to_string(ready_ ? materials_.size() : 0) +
                        ",\"mapped\":" + std::to_string(mapped_.load());
        if (Observing()) {
            std::lock_guard lock(obs_m_);
            char b[768];
            std::string name = scope_.largest.id && !Own(scope_.largest.id) && scope_.largest.id <= files_.size()
                                   ? Utf8(files_[size_t(scope_.largest.id - 1)].filename())
                                   : std::string();
            std::snprintf(b, sizeof(b),
                          ",\"epoch\":%u,\"loading\":%d,\"room\":{\"map\":%d,\"room\":%d,\"epoch\":%u,\"load\":%u,"
                          "\"eligible\":%zu,\"matched\":%zu,\"bound\":%zu,\"draws\":%llu,\"bound_draws\":%llu,"
                          "\"largest\":{\"picture\":\"%s\",\"raw_w\":%u,\"raw_h\":%u,\"w\":%u,\"h\":%u},\"widest\":%u}",
                          epoch_.load() + (ready_ ? 1u : 0u), loading_.load(), scope_.room < 0 ? -1 : scope_.room >> 8,
                          scope_.room < 0 ? -1 : scope_.room & 255, scope_.epoch, scope_.load, scope_.eligible.size(),
                          scope_.matched.size(), scope_.bound.size(), (unsigned long long)scope_.draws,
                          (unsigned long long)scope_.bound_draws, name.c_str(), scope_.largest.raw_w,
                          scope_.largest.raw_h, scope_.largest.w, scope_.largest.h, scope_.widest);
            s += b;
            s += ",\"watch\":{";
            for (size_t i = 0; i < watch_.size(); i++) {
                const Watch& w = watch_[i];
                std::snprintf(b, sizeof(b),
                              "%s\"%s\":{\"key\":\"%016llx-%016llx\",\"epoch\":%u,\"draws\":%llu,\"bound\":%llu,"
                              "\"matched\":%s,\"picture\":\"%s\",\"raw_w\":%u,\"raw_h\":%u,\"w\":%u,\"h\":%u,"
                              "\"material\":%s,\"height\":%s}",
                              i ? "," : "", w.name.c_str(), (unsigned long long)w.key.texture,
                              (unsigned long long)w.key.palette, w.epoch, (unsigned long long)w.draws,
                              (unsigned long long)w.bound, w.matched ? "true" : "false", w.picture.c_str(), w.size.raw_w,
                              w.size.raw_h, w.size.w, w.size.h, w.size.material ? "true" : "false",
                              w.size.height ? "true" : "false");
                s += b;
            }
            s += "}";
        }
        return s + "}";
    }

private:
    std::atomic<uint64_t> asked_{0}, matched_{0};
    std::atomic<uint64_t> mapped_{0};  // pictures loaded with their material maps
    std::atomic<int> loading_{0};      // pictures queued or loading
    bool on_ = false;                     // g_texture_pack as Epoch last saw it
    uint32_t layout_ = 0;                 // g_button_layout as Epoch last saw it
    std::atomic<uint32_t> epoch_{0};
    // CV_TEXPACK_BINDS's (Uploaded, Drawn, Telemetry), under obs_m_
    struct Handed {
        uint64_t id = 0;
        uint32_t raw_w = 0, raw_h = 0, w = 0, h = 0;  // its file's size, and as handed over (the size cap's)
        bool material = false, height = false;        // with its normal and ORM maps; and a height map in the ORM's alpha
    };
    struct Upload {
        Key key{};
        uint64_t id = 0;
        bool eligible = false, bound = false;
        Handed size;  // the picture bound
    };
    struct Scope {
        int room = -1;
        uint32_t epoch = 0, load = 0;
        std::set<Key> eligible, matched, bound;
        uint64_t draws = 0, bound_draws = 0;
        Handed largest;       // of the pictures bound, the one whose file is the largest
        uint32_t widest = 0;  // the largest side of a picture bound
    };
    struct Watch {
        std::string name, picture;
        Key key{};
        uint32_t epoch = 0;
        uint64_t draws = 0, bound = 0;
        bool matched = false;
        Handed size;
    };
    std::mutex obs_m_;
    std::unordered_map<uint32_t, Upload> uploads_;  // by the texture's address
    Handed handed_;                                   // the picture Replaced last handed over, until its draw
    bool loading_room_ = false;                       // the game loading a room at the last 3D draw
    uint32_t loads_ = 0;                              // rooms loaded
    Scope scope_;
    std::vector<Watch> watch_;
    std::vector<Key> keys_;  // by picture, its name
    std::atomic<bool> indexing_{false};   // Index started, once
    std::atomic<bool> ready_{false};      // and done: index_, files_ and the workers there
    std::map<Key, uint32_t> index_;
    std::vector<fs::path> files_;
    std::mutex m_;
    std::condition_variable cv_;
    std::deque<uint32_t> queue_;
    std::vector<Entry> state_;
    std::set<Key> missed_;
    std::set<uint64_t> census_;
    std::vector<int> material_of_;  // by picture, its material in materials_, -1 none
    std::vector<MaterialEntry> materials_;
    std::shared_ptr<const gpu::Replacement> own_buttons_;  // OwnButtons' picture, made once
    std::vector<std::shared_ptr<const gpu::Replacement>> own_cells_;  // OwnCells' pictures, each made once
    std::map<Key, uint64_t> own_cells_index_;                         // by sheet and palette, its picture there
    std::set<uint64_t> own_cells_sheets_;                             // the sheets OwnCells has drawn
    // CV_TEXPACK_CENSUS's, on the render thread
    std::map<Key, int> census_index_;
    std::vector<CensusRow> census_list_;
    std::unordered_map<uint32_t, int> census_by_data_;
};

Pack g_pack;

}  // namespace

void TexturePackInit() { g_pack.Init(); }
bool TexturePackHasMaterials() { return g_texture_pack_materials && g_pack.HasMaterials(); }
uint32_t TexturePackEpoch() { return g_pack.Epoch(); }
std::string TexturePackJson() { return g_pack.Telemetry(); }
uint64_t TexturePackReplace(const gpu::TextureDesc& d, const uint8_t* guest, const uint32_t* palette) {
    return g_pack.Replace(d, guest, palette);
}
std::shared_ptr<const gpu::Replacement> TexturePackReplaced(uint64_t id) { return g_pack.Replaced(id); }
bool TexturePackCensus() { return !Pack::CensusDir().empty(); }
void TexturePackUsed(uint32_t data, bool world, bool skinned, bool additive) { g_pack.Used(data, world, skinned, additive); }
std::string TexturePackName(uint32_t data) { return g_pack.NameOf(data); }
void TexturePackCensusFlush() { g_pack.CensusFlush(); }
void TexturePackDrawn(uint32_t data, bool world) { g_pack.Drawn(data, world); }
