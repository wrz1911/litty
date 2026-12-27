#pragma once

#include <array>
#include <cstdint>

namespace litty {

struct Rgb {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
};

inline constexpr bool operator==(const Rgb &lhs, const Rgb &rhs) noexcept {
    return lhs.r == rhs.r && lhs.g == rhs.g && lhs.b == rhs.b;
}

inline constexpr bool operator!=(const Rgb &lhs, const Rgb &rhs) noexcept {
    return !(lhs == rhs);
}

// The default look. litty ships zero configuration: these values are the
// product, not placeholders for a settings panel.
struct Theme {
    float font_size = 15.0f;   // logical pixels
    float line_height = 21.0f; // logical pixels
    float padding = 14.0f;     // logical pixels around the grid
    Rgb background{27, 30, 36};
    // Opacity used when the window is transparent and the compositor
    // advertises background blur; otherwise the background is drawn opaque.
    float background_alpha = 0.88f;
    // Window corner radius used with the translucent background.
    float corner_radius = 12.0f;
    // Self-drawn window chrome (logical pixels): title bar with window
    // controls and reserved tab area, plus a bottom agent status bar. The
    // bars sit outside the terminal grid so they never affect scrolling.
    float top_bar_height = 38.0f;
    float bottom_bar_height = 24.0f;
    float control_width = 44.0f;
    Rgb bar_background{22, 25, 30};
    // Client-side shadow: transparent margin around the content with a soft
    // shadow drawn by the app; the margin carries a resize band and
    // disappears when maximized, tiled or fullscreen.
    float shadow_margin = 24.0f;
    float shadow_resize_border = 16.0f;
    float shadow_blur = 14.0f;
    float shadow_alpha = 0.40f;
    Rgb foreground{215, 218, 224};
    Rgb cursor{143, 180, 255};
    Rgb selection{51, 65, 90};
    std::array<Rgb, 256> palette{};

    bool operator==(const Theme &) const = default;
};

Theme default_theme();

// Optional light theme kept for a future settings layer; litty does not apply
// it by default (the app always opens in the dark default theme). It keeps the
// default metrics and changes only colors/translucency.
Theme light_theme();

// Maps org.freedesktop.appearance color-scheme (0 no preference, 1 dark,
// 2 light) to a built-in theme; retained for future theme settings only.
Theme theme_for_scheme(std::uint32_t scheme);

} // namespace litty
