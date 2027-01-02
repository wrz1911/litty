#pragma once

#include <string>
#include <string_view>

namespace litty {

// Persistent user settings. litty ships zero-config defaults; nothing is
// written until the user explicitly changes a setting in the overlay panel.
struct Settings {
    // 0 = dark (default), 1 = light, 2 = follow system portal color-scheme.
    int theme_mode = 0;
    bool blur = true;
    bool cursor_blink = true;
    float font_size = 15.0f;

    bool operator==(const Settings &) const = default;
};

inline constexpr float min_font_size = 11.0f;
inline constexpr float max_font_size = 22.0f;

std::string format_settings(const Settings &settings);
Settings parse_settings(std::string_view text);
Settings load_settings();
bool save_settings(const Settings &settings);

} // namespace litty
