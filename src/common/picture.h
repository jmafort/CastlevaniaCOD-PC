#pragma once

#include <algorithm>
#include <cmath>

namespace cv {

// Match the renderer's centred, whole-pixel viewport. Native menu labels
// and the HUD use the game picture even when the window has black bars.
struct PictureFrame {
    float right, top, height;
};

inline PictureFrame Picture(float w, float h, float aspect) {
    if (!(w > 0 && h > 0 && aspect > 0)) return {};
    float width = std::min(w, h * aspect), height = std::min(h, w / aspect);
    return {std::floor((w - width) / 2) + std::round(width),
            std::floor((h - height) / 2), std::round(height)};
}

}  // namespace cv
