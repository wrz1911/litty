#include "settings.hpp"

#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <system_error>

#include <unistd.h>

namespace litty {
namespace {

constexpr std::size_t max_settings_bytes = 4096;

std::string_view trim(std::string_view value) noexcept {
    constexpr std::string_view whitespace = " \t\r\n\v\f";
    const auto begin = value.find_first_not_of(whitespace);
    if (begin == std::string_view::npos) {
        return {};
    }
    const auto end = value.find_last_not_of(whitespace);
    return value.substr(begin, end - begin + 1);
}

std::optional<std::filesystem::path> settings_path() {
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
    return base / "litty" / "settings.conf";
}

} // namespace

std::string format_settings(const Settings &settings) {
    std::string out = "theme_mode=" + std::to_string(settings.theme_mode) +
                      "\nblur=" + (settings.blur ? "1\n" : "0\n") +
                      "cursor_blink=" + (settings.cursor_blink ? "1\n" : "0\n") +
                      "font_size=";
    char buf[32];
    const auto res = std::to_chars(buf, buf + sizeof(buf), settings.font_size);
    if (res.ec == std::errc{}) {
        out.append(buf, res.ptr);
    } else {
        out += "15";
    }
    out += '\n';
    return out;
}

Settings parse_settings(std::string_view text) {
    Settings out{};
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
        const auto eq = line.find('=');
        if (eq == std::string_view::npos) {
            continue;
        }
        const std::string_view key = trim(line.substr(0, eq));
        const std::string_view value = trim(line.substr(eq + 1));
        if (key == "theme_mode") {
            int mode = 0;
            const auto [end, ec] = std::from_chars(
                value.data(), value.data() + value.size(), mode);
            if (ec == std::errc{} && end == value.data() + value.size() &&
                mode >= 0 && mode <= 2) {
                out.theme_mode = mode;
            }
        } else if (key == "blur" || key == "cursor_blink") {
            bool flag = true;
            if (value == "1" || value == "true") {
                flag = true;
            } else if (value == "0" || value == "false") {
                flag = false;
            } else {
                continue;
            }
            if (key == "blur") {
                out.blur = flag;
            } else {
                out.cursor_blink = flag;
            }
        } else if (key == "font_size") {
            float fs = 15.0f;
            const auto [end, ec] = std::from_chars(
                value.data(), value.data() + value.size(), fs);
            if (ec == std::errc{} && end == value.data() + value.size() &&
                fs >= min_font_size && fs <= max_font_size) {
                out.font_size = fs;
            }
        }
    }
    return out;
}

Settings load_settings() {
    const auto path = settings_path();
    if (!path) {
        return {};
    }
    std::ifstream input(*path, std::ios::binary);
    if (!input) {
        return {};
    }
    std::string text;
    std::string line;
    while (std::getline(input, line)) {
        if (text.size() + line.size() + 1 > max_settings_bytes) {
            return {};
        }
        text += line;
        text += '\n';
    }
    return parse_settings(text);
}

bool save_settings(const Settings &settings) {
    const auto path = settings_path();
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
        const std::string text = format_settings(settings);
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
