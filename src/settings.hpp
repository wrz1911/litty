#pragma once

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace litty {

// Persistent user settings. litty ships zero-config defaults; nothing is
// written until the user explicitly changes a setting in the overlay panel.
struct Settings {
    // 0 = dark (default), 1 = light, 2 = follow system portal color-scheme.
    int theme_mode = 0;
    bool blur = true;
    bool cursor_blink = true;
    float font_size = 15.0f;
    // Sync mouse selection to PRIMARY clipboard automatically.
    bool auto_primary = true;
    // Ask before pasting text that contains embedded newlines.
    bool paste_confirm = true;
    // Shell executable for NEW tabs (empty = default $SHELL).
    std::string shell;
    // Scrollback byte budget in MiB (10..200, applied live to all tabs).
    int scrollback_mb = 10;
    // Window background opacity in percent (30..100). 88 matches the default blur glass look.
    int background_opacity = 88;

    bool operator==(const Settings &) const = default;
};

inline constexpr float min_font_size = 11.0f;
inline constexpr float max_font_size = 22.0f;
inline constexpr int min_scrollback_mb = 10;
inline constexpr int max_scrollback_mb = 200;
inline constexpr int scrollback_step_mb = 10;
inline constexpr int min_bg_opacity = 30;
inline constexpr int max_bg_opacity = 100;
inline constexpr int bg_opacity_step = 5;

// Ordered choices for the settings panel: first entry {"自动", ""}, followed by
// installed bash/fish/zsh executables (deduplicated by canonical path).
std::vector<std::pair<std::string, std::string>> shell_choices();
// Human-readable label for a settings.shell value ("自动" when empty).
std::string shell_choice_label(std::string_view shell_path);

std::string format_settings(const Settings &settings);
Settings parse_settings(std::string_view text);
Settings load_settings();
bool save_settings(const Settings &settings);

} // namespace litty
