#include "settings.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <unistd.h>

namespace {
int failures = 0;
void check(bool ok, const char *what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}
} // namespace

int main() {
    using namespace litty;
    Settings def{};
    check(def.theme_mode == 0 && def.blur && def.cursor_blink &&
              def.font_size == 15.0f,
          "default settings match dark + blur + blink + 15pt");

    // Partial keys merge over defaults; invalid values keep defaults.
    Settings parsed = parse_settings(
        "# comment\ntheme_mode=1\nfont_size=18.5\nblur=0\nunknown_key=99\n"
        "cursor_blink=notabool\n");
    check(parsed.theme_mode == 1 && !parsed.blur && parsed.cursor_blink &&
              parsed.font_size == 18.5f,
          "partial valid fields parsed with fallback for invalid ones");

    Settings bad = parse_settings("theme_mode=9\nfont_size=99\n");
    check(bad.theme_mode == 0 && bad.font_size == 15.0f,
          "out-of-range values rejected to defaults");

    // Round-trip format/parse equality
    Settings custom{};
    custom.theme_mode = 2;
    custom.blur = false;
    custom.cursor_blink = false;
    custom.font_size = 17.0f;
    check(parse_settings(format_settings(custom)) == custom,
          "format_settings / parse_settings round-trip");

    // Atomic save/load through temporary XDG_CONFIG_HOME
    const std::string tmp =
        "/tmp/litty-settings-test-" + std::to_string(::getpid());
    std::filesystem::remove_all(tmp);
    ::setenv("XDG_CONFIG_HOME", tmp.c_str(), 1);
    check(save_settings(custom), "save_settings writes atomically");
    Settings loaded = load_settings();
    check(loaded == custom, "load_settings returns saved values");
    std::filesystem::remove_all(tmp);
    ::unsetenv("XDG_CONFIG_HOME");

    if (failures != 0) {
        std::fprintf(stderr, "%d failures\n", failures);
        return 1;
    }
    std::puts("settings tests passed");
    return 0;
}
