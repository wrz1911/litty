#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace litty {

// Logical (not physical) window content size.
struct WindowSize {
    std::uint32_t width = 0;
    std::uint32_t height = 0;

    friend constexpr bool operator==(const WindowSize &,
                                     const WindowSize &) = default;
};

inline constexpr WindowSize default_window_size{960, 600};
inline constexpr std::uint32_t max_window_dimension = 16384;

[[nodiscard]] bool valid_window_size(WindowSize size) noexcept;

// Parses "width=<logical px>" and "height=<logical px>", one per line.
// Blank lines, '#' comments and unknown keys are ignored; a missing key, a
// malformed value or an out-of-range dimension yields nullopt so a bad file
// never prevents startup.
[[nodiscard]] std::optional<WindowSize> parse_window_size(std::string_view text);

[[nodiscard]] std::string format_window_size(WindowSize size);

// Reads ~/.config/litty/window.conf (honoring an absolute XDG_CONFIG_HOME).
// Returns nullopt when the file is absent or unusable.
[[nodiscard]] std::optional<WindowSize> load_window_size();

// Writes the size atomically (temporary file + rename), creating the config
// directory when needed. Persistence is best-effort: false on I/O failure.
[[nodiscard]] bool save_window_size(WindowSize size);

} // namespace litty
