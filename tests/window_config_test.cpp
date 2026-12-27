#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>

#include <unistd.h>

#include "window_config.hpp"

namespace {

int failures = 0;

void check(bool condition, const char *expression, int line) {
    if (!condition) {
        std::fprintf(stderr, "FAIL line %d: %s\n", line, expression);
        ++failures;
    }
}

#define CHECK(expression) check((expression), #expression, __LINE__)

void test_parse_and_format() {
    using litty::WindowSize;

    const auto basic = litty::parse_window_size("width=1100\nheight=700\n");
    CHECK(basic.has_value());
    CHECK(basic && *basic == (WindowSize{1100, 700}));

    const auto whitespace = litty::parse_window_size(
        " width = 1024 \r\nheight=768");
    CHECK(whitespace && *whitespace == (WindowSize{1024, 768}));

    const auto annotated = litty::parse_window_size(
        "# remembered size\nwidth=1024\nheight=768\nfuture-key=value\n");
    CHECK(annotated && *annotated == (WindowSize{1024, 768}));

    CHECK(!litty::parse_window_size("").has_value());
    CHECK(!litty::parse_window_size("width=1000\n").has_value());
    CHECK(!litty::parse_window_size("height=600\n").has_value());
    CHECK(!litty::parse_window_size("width=0\nheight=600\n").has_value());
    CHECK(!litty::parse_window_size("width=16385\nheight=600\n").has_value());
    CHECK(!litty::parse_window_size("width=abc\nheight=600\n").has_value());
    CHECK(!litty::parse_window_size("width=-5\nheight=600\n").has_value());
    CHECK(!litty::parse_window_size("width=1000\nheight=600\nextra\n")
               .has_value());

    CHECK(litty::format_window_size(WindowSize{1000, 600}) ==
          "width=1000\nheight=600\n");
    CHECK(!litty::valid_window_size((WindowSize{0, 600})));
    CHECK(!litty::valid_window_size((WindowSize{960, 16385})));
    CHECK(litty::valid_window_size(litty::default_window_size));
}

void test_file_roundtrip() {
    using litty::WindowSize;

    char directory_template[] = "/tmp/litty-window-config-XXXXXX";
    const char *directory = ::mkdtemp(directory_template);
    CHECK(directory != nullptr);
    if (directory == nullptr) {
        return;
    }

    const char *previous = std::getenv("XDG_CONFIG_HOME");
    const std::optional<std::string> previous_value =
        previous != nullptr ? std::optional<std::string>{previous} : std::nullopt;
    CHECK(::setenv("XDG_CONFIG_HOME", directory, 1) == 0);

    CHECK(!litty::load_window_size().has_value());
    CHECK(litty::save_window_size((WindowSize{1100, 720})));
    auto loaded = litty::load_window_size();
    CHECK(loaded && *loaded == (WindowSize{1100, 720}));

    const std::filesystem::path config =
        std::filesystem::path(directory) / "litty" / "window.conf";
    CHECK(std::filesystem::exists(config));

    CHECK(litty::save_window_size((WindowSize{1024, 768})));
    loaded = litty::load_window_size();
    CHECK(loaded && *loaded == (WindowSize{1024, 768}));
    CHECK(!std::filesystem::exists(config.string() + ".tmp." +
                                   std::to_string(static_cast<long long>(::getpid()))));

    {
        std::ofstream broken(config, std::ios::trunc);
        broken << "width=oops\nheight=768\n";
    }
    CHECK(!litty::load_window_size().has_value());
    CHECK(!litty::save_window_size((WindowSize{0, 0})));

    if (previous_value) {
        CHECK(::setenv("XDG_CONFIG_HOME", previous_value->c_str(), 1) == 0);
    } else {
        CHECK(::unsetenv("XDG_CONFIG_HOME") == 0);
    }
    std::error_code error;
    std::filesystem::remove_all(directory, error);
    CHECK(!error);
}

} // namespace

int main() {
    test_parse_and_format();
    test_file_roundtrip();
    if (failures == 0) {
        std::printf("litty.window_config: all checks passed\n");
        return 0;
    }
    std::fprintf(stderr, "litty.window_config: %d check(s) failed\n", failures);
    return 1;
}
