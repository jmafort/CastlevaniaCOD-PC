#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <vector>

// The menus use whole-word sprites. Reuse letters from the displayed
// texture, including the player's HD replacement.
namespace native_quit::art {

constexpr uint64_t kTitleInk = 0x9e1e20a9d67fb6f6ull;
constexpr uint64_t kPauseInk = 0x216b6ba910fe717aull;

struct Cut {
    int left, right;  // limits at the centre line, slanted to follow the type
    int row;          // top of the 24-texel strip
    int dy = 0;
    int heading_width = 0, height = 0;  // scale a larger 27-texel heading into the cut
};

struct Heading {
    const char* archive;
    uint32_t id;
    uint64_t hash;
};

struct Word {
    uint64_t sheet;
    std::string_view text;
    bool title;
    Cut cuts[7];
    Heading heading{};
};

inline constexpr Word kWords[] = {
    // Title. O from Options, u from Continue, i and t from Options.
    {0x674ba9d8731981bfull, "Quit", true, {{-1,17,72}, {69,81,24}, {36,41,72}, {29,36,72}}},
    {0xbb12fc1ac3533192ull, "Quitter", true, {{-1,17,72}, {62,72,24,1}, {36,41,72}, {29,36,72}, {29,36,72},
                                             {72,81,24,1}, {81,89,24,1}}},
    {0x649c9f2d6d1a38c0ull, "Salir", true, {{15,28,48}, {72,81,24}, {37,44,48}, {47,52,24}, {81,89,24}}},
    // The remaining titles borrow a capital from Sel. som, Bestien or Evoca,
    // and in Italian a lower-case s from Bestiar. on the same sheet.
    {0xeb762d2b61b43463ull, "Sair", true, {{-1,13,176,3,21,18}, {80,90,24}, {51,57,24}, {90,97,24}},
                                    {"statusue", 0x3b7b, 0x3aad8f54c4c96610ull}},
    {0xfef4f4b7fab1c900ull, "Beenden", true, {{1,15,224,5,25,15}, {54,63,72}, {54,63,72}, {63,73,72},
                                              {32,43,48,1}, {54,63,72}, {63,73,72}},
                                       {"statuseg", 0x3f0b, 0x66f2e7b902aebf16ull}},
    {0xe95691801be136edull, "Esci", true, {{1,15,128,5,23,14}, {41,49,224,5,13,14}, {22,31,48}, {51,56,24}},
                                    {"statusei", 0x3f0c, 0x112b7bcfd388fe1dull}},

    // Pause plates. The lettering has a heavier contour on the green background.
    {0xcd27c3a331979040ull, "Quit", false, {{6,21,48}, {195,205,0,-1}, {35,40,48}, {29,35,48}}},
    {0x9f34e99632249390ull, "Quitter", false, {{6,21,48}, {191,201,0,1}, {35,40,48}, {29,35,48}, {29,35,48},
                                               {38,47,72}, {106,112,168,-1}}},
    {0x9d11f90ce3524bc9ull, "Salir", false, {{138,149,168}, {149,156,168}, {156,160,168}, {167,172,72},
                                             {106,112,168,-1}}},
    {0xdd8343e3305cf32full, "Sair", false, {{138,149,168}, {149,156,168}, {167,172,72}, {106,112,168,-1}}},
    {0x725a0f2e290b824dull, "Beenden", false, {{0,10,24}, {50,58,48}, {50,58,48}, {58,65,48},
                                               {34,43,96,-1}, {50,58,48}, {58,65,48}}},
    {0x46cbd16cf9be93f0ull, "Esci", false, {{75,87,72}, {39,46,96}, {104,111,72}, {37,42,48}}},
};

constexpr const Word* Find(uint64_t sheet, uint64_t ink) {
    for (const auto& word : kWords)
        if (word.sheet == sheet && ink == (word.title ? kTitleInk : kPauseInk)) return &word;
    return nullptr;
}

// DAR table entries are (id, kind, relative offset, byte count). The image
// starts after its 256-byte header. The caller also checks its content hash.
inline const uint8_t* HeadingPixels(const std::vector<uint8_t>& file, uint32_t id) {
    if (file.size() < 32) return nullptr;
    uint32_t count;
    std::memcpy(&count, file.data() + 16, 4);
    if (count > (file.size() - 32) / 16) return nullptr;
    for (size_t i = 0; i < count; ++i) {
        size_t at = 32 + 16 * i;
        uint32_t entry[4];
        std::memcpy(entry, file.data() + at, sizeof(entry));
        if (entry[0] != id || entry[1] != 2) continue;
        if (entry[3] < 256 + 256 * 256 || entry[2] > file.size() - at ||
            entry[3] > file.size() - at - entry[2]) return nullptr;
        return file.data() + at + entry[2] + 256;
    }
    return nullptr;
}

struct Stamp {
    std::string_view text;
    int width = 0, height = 0, scale = 0;
    struct Vertex { uint16_t x, y; uint32_t color; };
    std::vector<Vertex> vertices;
    std::vector<uint16_t> triangles;
};

// The Q is the only letter missing from both English sheets. Extend the
// bottom of the O with a short curved tail, silver inside its dark edge.
inline uint32_t Tail(float x, float y, bool title, uint32_t background) {
    float t = (x - 5.f) / (title ? 13.f : 11.f);
    if (t < 0.f || t > 1.f) return background;
    float centre = (title ? 20.f : 18.f) + (title ? 2.8f : 2.6f) * t * (2.f - t)
                 - 1.2f * std::max(0.f, (t - 0.78f) / .22f);
    float r = std::abs(y - centre) - (1.10f - .55f * t);
    if (r > .8f) return background;
    int grey = int(32.f + (title ? 154.f : 171.f) * std::clamp(.50f - r, 0.f, 1.f));
    if ((background >> 24) && int(background & 255) >= grey) return background;
    return 0xff000000u | (0x10101u * grey);
}

// The first 112 x 24 cell of each title sheet contains the complete
// localized New Game label. Add only the plus, using the same slant and ink.
inline constexpr Word kPlus{0, "New Game+", true, {{0, 126, 0}}};

inline uint32_t PlusInk(float u, float v) {
    float x = std::abs(u - 118.f + (v - 12.f) * .18f);
    float y = std::abs(v - 12.f);
    float d = std::max(std::min(x, y) - 1.3f, std::max(x, y) - 5.9f);
    if (d > 1.f) return 0;
    unsigned gray = unsigned(std::clamp(0.55f - d, 0.f, 1.f) * (252.f - 3.f * v));
    return 0xff000000u | (gray * 0x10101u);
}

template<class Sample>
Stamp Compose(const Word& word, int detail, Sample sample) {
    const bool plus = &word == &kPlus;
    int span = 0;
    for (auto cut : word.cuts) span += cut.right - cut.left;
    Stamp out;
    out.text = word.text;
    int scale = out.scale = std::clamp(detail, 1, 4);
    out.width = (span + 6) * scale;
    out.height = 26 * scale;
    std::vector<uint32_t> pixels(out.width * out.height);
    int start = 3;
    for (auto cut : word.cuts) {
        if (cut.left == cut.right) break;
        bool ink = false;
        float step = cut.heading_width ? float(cut.heading_width) / (cut.right - cut.left) : 1.f;
        for (int j = 0; j < out.height; j++) {
            float y = (j + .5f) / scale - 1.f;
            float v = y - cut.dy;
            if (cut.heading_width) {
                v *= 27.f / cut.height;
                if (v < 0 || v >= 27.f) continue;
            } else if (plus ? (v < 0.f || v >= 24.f) : (v < 1.f || v >= 21.f)) continue;
            if (start == 3 && word.text.front() == 'Q' && v > (word.title ? 20.5f : 19.2f)) continue;
            float slant = ((cut.heading_width ? 13.5f : 12.f) - v) * .18f / step;
            int begin = int(std::round((start + slant) * scale));
            for (int i = begin; i < begin + (cut.right - cut.left) * scale; ++i) {
                float x = (i + .5f) / scale - start;
                float u = x * step + cut.left;
                if (plus && u >= 110.f) {
                    pixels[j * out.width + i] = PlusInk(u, v);
                    continue;
                }
                uint32_t pixel = u >= 0.f && u < 256.f ? sample(u, v + cut.row, cut.heading_width != 0) : 0;
                ink |= (pixel >> 24) != 0;
                pixels[j * out.width + i] = pixel;
            }
        }
        if (!ink) return {};  // A custom pack may be missing individual letters.
        start += cut.right - cut.left;
    }

    if (word.text.front() == 'Q') {
        for (int j = 18 * scale; j < out.height; ++j)
            for (int i = 7 * scale; i < 21 * scale; ++i) {
                auto& c = pixels[j * out.width + i];
                c = Tail((i + .5f) / scale - 3, (j + .5f) / scale - 1, word.title, c);
            }
    }
    // Only submit cells touching ink. Each shared corner is written once.
    std::vector<uint16_t> indices(pixels.size(), UINT16_MAX);
    auto vertex = [&](int i) {
        if (indices[i] == UINT16_MAX) {
            indices[i] = uint16_t(out.vertices.size());
            out.vertices.push_back({uint16_t(i % out.width), uint16_t(i / out.width), pixels[i]});
        }
        return indices[i];
    };
    for (int y = 0; y + 1 < out.height; ++y) {
        for (int x = 0; x + 1 < out.width; ++x) {
            int i = y * out.width + x, j = i + out.width;
            if (!((pixels[i] | pixels[i + 1] | pixels[j] | pixels[j + 1]) >> 24)) continue;
            auto a = vertex(i), b = vertex(i + 1), c = vertex(j), d = vertex(j + 1);
            out.triangles.insert(out.triangles.end(), {a, b, d, a, d, c});
        }
    }
    return out;
}

// Texture replacement and the menu overlay both run on the render thread.
struct Label {
    Stamp normal, large;
    const Stamp& At(float sy) const {
        return sy > 2.6f && !large.vertices.empty() ? large : normal;
    }
};
inline Label title_label, pause_label, plus_label;
inline Label& Current(bool title) { return title ? title_label : pause_label; }

}  // namespace native_quit::art
