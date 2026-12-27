#include "window_config.hpp"

#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#include <unistd.h>

namespace litty {
namespace {

constexpr std::size_t max_config_bytes = 4096;

std::string_view trim(std::string_view value) noexcept {
    constexpr std::string_view whitespace = " \t\r\n\v\f";
    const auto begin = value.find_first_not_of(whitespace);
    if (begin == std::string_view::npos) {
        return {};
    }
    const auto end = value.find_last_not_of(whitespace);
    return value.substr(begin, end - begin + 1);
}

std::optional<std::uint32_t> parse_dimension(std::string_view value) {
    if (value.empty()) {
        return std::nullopt;
    }
    std::uint32_t dimension = 0;
    const auto [end, error] = std::from_chars(
        value.data(), value.data() + value.size(), dimension);
    if (error != std::errc{} || end != value.data() + value.size() ||
        dimension == 0 || dimension > max_window_dimension) {
        return std::nullopt;
    }
    return dimension;
}

std::optional<std::filesystem::path> config_path() {
    std::filesystem::path base;
    if (const char *xdg = std::getenv("XDG_CONFIG_HOME");
        xdg != nullptr && xdg[0] == '/') {
        base = xdg;
    } else {
        const char *home = std::getenv("HOME");
        if (home == nullptr || home[0] == '\0') {
            return std::nullopt;
        }
        base = std::filesystem::path(home) / ".config";
    }
    return base / "litty" / "window.conf";
}

} // namespace

bool valid_window_size(WindowSize size) noexcept {
    return size.width > 0 && size.width <= max_window_dimension &&
           size.height > 0 && size.height <= max_window_dimension;
}

std::optional<WindowSize> parse_window_size(std::string_view text) {
    std::optional<std::uint32_t> width;
    std::optional<std::uint32_t> height;
    while (!text.empty()) {
        const auto line_end = text.find('\n');
        std::string_view line;
        if (line_end == std::string_view::npos) {
            line = text;
            text = {};
        } else {
            line = text.substr(0, line_end);
            text.remove_prefix(line_end + 1);
        }
        line = trim(line);
        if (line.empty() || line.front() == '#') {
            continue;
        }
        const auto equals = line.find('=');
        if (equals == std::string_view::npos) {
            return std::nullopt;
        }
        const auto key = trim(line.substr(0, equals));
        const auto value = trim(line.substr(equals + 1));
        if (key == "width") {
            width = parse_dimension(value);
            if (!width) {
                return std::nullopt;
            }
        } else if (key == "height") {
            height = parse_dimension(value);
            if (!height) {
                return std::nullopt;
            }
        }
        // Unknown keys are ignored for forward compatibility.
    }
    if (!width || !height) {
        return std::nullopt;
    }
    const WindowSize size{*width, *height};
    if (!valid_window_size(size)) {
        return std::nullopt;
    }
    return size;
}

std::string format_window_size(WindowSize size) {
    return "width=" + std::to_string(size.width) + "\nheight=" +
           std::to_string(size.height) + "\n";
}

std::optional<WindowSize> load_window_size() {
    const auto path = config_path();
    if (!path) {
        return std::nullopt;
    }
    std::ifstream input(*path, std::ios::binary);
    if (!input) {
        return std::nullopt;
    }
    std::string text;
    std::string line;
    while (std::getline(input, line)) {
        if (text.size() + line.size() + 1 > max_config_bytes) {
            return std::nullopt;
        }
        text += line;
        text += '\n';
    }
    return parse_window_size(text);
}

bool save_window_size(WindowSize size) {
    if (!valid_window_size(size)) {
        return false;
    }
    const auto path = config_path();
    if (!path) {
        return false;
    }
    std::error_code error;
    if (path->has_parent_path()) {
        std::filesystem::create_directories(path->parent_path(), error);
        if (error) {
            return false;
        }
    }
    auto temporary = *path;
    temporary += ".tmp." + std::to_string(static_cast<long long>(::getpid()));
    {
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        if (!output) {
            return false;
        }
        const std::string text = format_window_size(size);
        output.write(text.data(), static_cast<std::streamsize>(text.size()));
        output.flush();
        if (!output) {
            output.close();
            std::filesystem::remove(temporary, error);
            return false;
        }
    }
    std::filesystem::rename(temporary, *path, error);
    if (error) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        return false;
    }
    return true;
}

} // namespace litty
