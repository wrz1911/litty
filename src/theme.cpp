#include "theme.hpp"

namespace litty {
namespace {

// The sixteen ANSI colors of the default dark theme: calm, low-glare, and
// distinguishable without being neon.
constexpr std::array<Rgb, 16> kAnsi = {{
    Rgb{35, 38, 45},    // black
    Rgb{224, 108, 117}, // red
    Rgb{152, 195, 121}, // green
    Rgb{229, 192, 123}, // yellow
    Rgb{97, 175, 239},  // blue
    Rgb{198, 120, 221}, // magenta
    Rgb{86, 182, 194},  // cyan
    Rgb{200, 204, 212}, // white
    Rgb{92, 99, 112},   // bright black
    Rgb{239, 128, 138}, // bright red
    Rgb{169, 209, 138}, // bright green
    Rgb{240, 209, 138}, // bright yellow
    Rgb{127, 184, 245}, // bright blue
    Rgb{214, 143, 235}, // bright magenta
    Rgb{111, 208, 221}, // bright cyan
    Rgb{242, 244, 248}, // bright white
}};

// The xterm 6x6x6 color cube and grayscale ramp, kept standard so that
// programs which emit indexed colors land on the colors they expect.
constexpr std::array<std::uint8_t, 6> kCubeLevels = {0, 95, 135, 175, 215, 255};

} // namespace

Theme default_theme() {
    Theme theme;
    for (std::size_t i = 0; i < kAnsi.size(); ++i) {
        theme.palette[i] = kAnsi[i];
    }
    for (std::size_t i = 0; i < 216; ++i) {
        const std::size_t r = i / 36;
        const std::size_t g = (i / 6) % 6;
        const std::size_t b = i % 6;
        theme.palette[16 + i] = Rgb{kCubeLevels[r], kCubeLevels[g],
                                    kCubeLevels[b]};
    }
    for (std::size_t i = 0; i < 24; ++i) {
        const auto level = static_cast<std::uint8_t>(8 + 10 * i);
        theme.palette[232 + i] = Rgb{level, level, level};
    }
    return theme;
}

} // namespace litty
