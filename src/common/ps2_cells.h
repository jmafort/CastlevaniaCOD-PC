// The PS2's button cells of the sheets other than the button sheet (ps2_buttons.h) that draw an Xbox button, each
// sheet below with what it draws. A cell is the PS2 USA game's texels, a palette index a hex digit (the sheets are 4
// bit, drawn with the game's own palettes), a texel more each way than the Xbox's button; it is placed on each Xbox
// sheet that has that button there, the European languages' too (texpack.cpp OwnCells, DrawCells). Found by comparing
// every Xbox texture with the PS2 disc's of the same entry.
#pragma once

#include <cstdint>

namespace cv {

struct Ps2Cell {
    uint16_t width, height;
    const char* const* rows;
};

// R1 (the Xbox's R): the pause pages' right arrow
inline constexpr const char* kCellR1Rows[] = {
    "000000000000000000000000",
    "022222222200000000022220",
    "025666666520000002246620",
    "029fffffff820000258fff20",
    "029ffffffff620002fffff20",
    "029ffc9cfffd32002fffff20",
    "029ee6229eee32002eaeee20",
    "029ee6226eee3200222eee20",
    "029ee6229eee3200002eee20",
    "029ddddddddc2000002ddd20",
    "028dddddddd62000002ddd20",
    "028ddddddd720000002ddd20",
    "028ccaacca200000002ccc20",
    "028cc54ccc200000002ccc20",
    "028bb529bb720000002bbb20",
    "028bb526bbb20000002bbb20",
    "028aa522aaa72000002aaa20",
    "028aa5228aa91200002aaa20",
    "028aa5202aaa5200002aaa20",
    "022222202111320000211120",
    "000000000000000000000000",
};
inline constexpr Ps2Cell kCellR1 = {24, 21, kCellR1Rows};

// L1 (L): the pause pages' left arrow
inline constexpr const char* kCellL1Rows[] = {
    "000000000000000000000000",
    "022222200000000000022220",
    "025665200000000002246620",
    "029ff92000000000259fff20",
    "029ff920000000002fffff20",
    "029ff920000000002fffff20",
    "029ee920000000002eaeee20",
    "029ee92000000000222eee20",
    "029ee92000000000002eee20",
    "029dd92000000000002ddd20",
    "028dd82000000000002ddd20",
    "028dd82000000000002ddd20",
    "028cc82000000000002ccc20",
    "028cc82000000000002ccc20",
    "028bb82222222000002bbb20",
    "028bba8888882000002bbb20",
    "028aaaaaaaaa2000002aaa20",
    "028aaaaaaaaa2000002aaa20",
    "028aaaaaaaaa2000002aaa20",
    "022111111111200000211120",
    "000000000000000000000000",
};
inline constexpr Ps2Cell kCellL1 = {24, 21, kCellL1Rows};

// R1 L1 (R, L): the shop's lists
inline constexpr const char* kCellShopR1L1Rows[] = {
    "000000000000000000000000000000000000000000000000",
    "022222222200000000022220022222200000000000022220",
    "025666666520000002246620025665200000000002246620",
    "029fffffff820000258fff20029ff92000000000259fff20",
    "029ffffffff620002fffff20029ff920000000002fffff20",
    "029ffc9cfffd32002fffff20029ff920000000002fffff20",
    "029ee6229eee32002eaeee20029ee920000000002eaeee20",
    "029ee6226eee3200222eee20029ee92000000000222eee20",
    "029ee6229eee3200002eee20029ee92000000000002eee20",
    "029ddddddddc2000002ddd20029dd92000000000002ddd20",
    "028dddddddd62000002ddd20028dd82000000000002ddd20",
    "028ddddddd720000002ddd20028dd82000000000002ddd20",
    "028ccaacca200000002ccc20028cc82000000000002ccc20",
    "028cc54ccc200000002ccc20028cc82000000000002ccc20",
    "028bb529bb720000002bbb20028bb82222222000002bbb20",
    "028bb526bbb20000002bbb20028bba8888882000002bbb20",
    "028aa522aaa72000002aaa20028aaaaaaaaa2000002aaa20",
    "028aa5228aa91200002aaa20028aaaaaaaaa2000002aaa20",
    "028aa5202aaa5200002aaa20028aaaaaaaaa2000002aaa20",
    "022222202111320000211120022111111111200000211120",
    "000000000000000000000000000000000000000000000000",
};
inline constexpr Ps2Cell kCellShopR1L1 = {48, 21, kCellShopR1L1Rows};

struct Ps2CellAt {
    uint16_t x, y;
    const Ps2Cell* cell;
};
struct Ps2Sheet {
    uint64_t texture;  // the Xbox sheet's texture hash (4 bit, texpack.cpp TextureHash)
    uint64_t ps2;      // the PS2 game's sheet, where it differs from this one in the cells alone; else 0
    Ps2CellAt at[2];
};

// Both PS2 sheets also supply the shoulder symbols for packs with translated pages.
inline constexpr uint64_t kPs2Status = 0x9a8c878d68c2589bull;
inline constexpr uint64_t kPs2Shop = 0xb10c12dbc9a10c84ull;

inline constexpr Ps2Sheet kPs2Sheets[] = {
    // the pause pages' arrows
    {0x46736299550f532full, 0, {{200, 70, &kCellR1}, {200, 102, &kCellL1}}},  // statusue.dar
    {0x95c41ac285e103c3ull, 0, {{200, 70, &kCellR1}, {200, 102, &kCellL1}}},  // statusef.dar
    {0x78cd604bf7d4faf7ull, 0, {{200, 70, &kCellR1}, {200, 102, &kCellL1}}},  // statuseg.dar
    {0xfe35e344a0fd9c89ull, 0, {{200, 70, &kCellR1}, {200, 102, &kCellL1}}},  // statusei.dar
    {0xe8696484dd40a9f2ull, 0, {{200, 70, &kCellR1}, {200, 102, &kCellL1}}},  // statusep.dar
    // the shop's lists
    {0xcb73844b53a85fbaull, kPs2Shop, {{0, 214, &kCellShopR1L1}}},  // shopue.dar
    {0x07a2155a4c96d4aeull, 0, {{0, 214, &kCellShopR1L1}}},  // shopef.dar
    {0x1cbf25308fa7f610ull, 0, {{0, 214, &kCellShopR1L1}}},  // shopeg.dar
    {0x7e4b7b542926e44cull, 0, {{0, 214, &kCellShopR1L1}}},  // shopei.dar
    {0x4a0ef45524cbd6deull, 0, {{0, 214, &kCellShopR1L1}}},  // shopep.dar
};

}  // namespace cv
