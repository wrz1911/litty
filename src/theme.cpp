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

// Light ANSI colors: darker, slightly muted tones readable on a light
// background. "white" becomes a readable neutral gray rather than near-white.
constexpr std::array<Rgb, 16> kAnsiLight = {{
    Rgb{58, 62, 70},    // black
    Rgb{190, 50, 60},   // red
    Rgb{64, 130, 72},   // green
    Rgb{160, 120, 20},  // yellow
    Rgb{42, 94, 186},   // blue
    Rgb{140, 64, 170},  // magenta
    Rgb{20, 128, 140},  // cyan
    Rgb{118, 124, 136}, // white
    Rgb{132, 138, 150}, // bright black
    Rgb{214, 68, 80},   // bright red
    Rgb{82, 152, 90},   // bright green
    Rgb{184, 140, 36},  // bright yellow
    Rgb{60, 112, 208},  // bright blue
    Rgb{162, 84, 192},  // bright magenta
    Rgb{36, 152, 166},  // bright cyan
    Rgb{90, 96, 108},   // bright white
}};

void fill_palette(Theme &theme, const std::array<Rgb, 16> &ansi) {
    for (std::size_t i = 0; i < ansi.size(); ++i) {
        theme.palette[i] = ansi[i];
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
}

} // namespace

Theme default_theme() {
    Theme theme;
    fill_palette(theme, kAnsi);
    return theme;
}

Theme light_theme() {
    Theme theme;
    theme.background = Rgb{244, 245, 248};
    theme.background_alpha = 0.92f;
    theme.bar_background = Rgb{230, 232, 237};
    theme.shadow_alpha = 0.22f;
    theme.foreground = Rgb{32, 35, 42};
    theme.cursor = Rgb{40, 104, 196};
    theme.selection = Rgb{186, 206, 238};
    fill_palette(theme, kAnsiLight);
    return theme;
}

Theme theme_for_scheme(std::uint32_t scheme) {
    // 2 = prefer light; 0 (no preference), 1 (dark) and unknown keep dark.
    return scheme == 2 ? light_theme() : default_theme();
}

} // namespace litty
