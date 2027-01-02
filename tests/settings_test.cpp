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
              def.font_size == 15.0f && def.auto_primary && def.paste_confirm &&
              def.shell.empty() && def.scrollback_mb == 10 &&
              def.background_opacity == 88,
          "default settings match dark + blur + blink + 15pt + new defaults");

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
    custom.auto_primary = false;
    custom.paste_confirm = false;
    custom.shell = "/bin/bash";
    custom.scrollback_mb = 50;
    custom.background_opacity = 65;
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


    // New keys: partial parse, invalid values rejected, shell path hygiene.
    Settings n1 = parse_settings(
        "auto_primary=0\npaste_confirm=false\nshell=/usr/bin/zsh\n"
        "scrollback_mb=80\n");
    check(!n1.auto_primary && !n1.paste_confirm &&
              n1.shell == "/usr/bin/zsh" && n1.scrollback_mb == 80,
          "new settings keys parse valid explicit values");

    Settings n2 = parse_settings(
        "auto_primary=maybe\npaste_confirm=\nshell=relative/bash\n"
        "scrollback_mb=5\n");
    check(n2.auto_primary && n2.paste_confirm && n2.shell.empty() &&
              n2.scrollback_mb == 10,
          "invalid new settings values fall back to defaults");

    Settings n3 = parse_settings("shell=/tmp/a b\nscrollback_mb=999\n");
    check(n3.shell.empty() && n3.scrollback_mb == 10,
          "shell whitespace rejected and oversized scrollback rejected");
    check(parse_settings("shell=/tmp/b\n").shell == "/tmp/b",
          "valid absolute shell path without whitespace accepted");

    check(parse_settings("background_opacity=45\n").background_opacity == 45,
          "background_opacity 45 accepted");
    check(parse_settings("background_opacity=20\n").background_opacity == 88 &&
              parse_settings("background_opacity=101\n").background_opacity == 88 &&
              parse_settings("background_opacity=abc\n").background_opacity == 88,
          "background_opacity out-of-range and non-numeric fall back to 88");

    // Shell choices: first entry is automatic (empty path), canonical dedup.
    const auto choices = shell_choices();
    check(!choices.empty() && choices[0].second.empty() &&
              choices[0].first == "自动",
          "shell_choices starts with automatic entry");
    for (std::size_t i = 0; i < choices.size(); ++i) {
        for (std::size_t j = i + 1; j < choices.size(); ++j) {
            check(choices[i].second != choices[j].second,
                  "shell_choices deduplicates canonical executable paths");
        }
    }
    check(shell_choice_label("") == "自动",
          "empty shell label is 自动");
    if (choices.size() > 1) {
        check(shell_choice_label(choices[1].second) == choices[1].first,
              "shell_choice_label resolves candidate path to its label");
    }

    if (failures != 0) {
        std::fprintf(stderr, "%d failures\n", failures);
        return 1;
    }
    std::puts("settings tests passed");
    return 0;
}
