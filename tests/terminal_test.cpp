#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#include <xkbcommon/xkbcommon-keysyms.h>

#include "keys.hpp"
#include "terminal.hpp"
#include "theme.hpp"

namespace {

int failures = 0;

void check(bool condition, const char *expression, int line) {
    if (!condition) {
        std::fprintf(stderr, "FAIL line %d: %s\n", line, expression);
        ++failures;
    }
}

#define CHECK(expression) check((expression), #expression, __LINE__)

std::string bytes_to_string(const std::vector<std::uint8_t> &bytes) {
    return std::string(bytes.begin(), bytes.end());
}

const litty::Cell *find_cell(const litty::Snapshot &snap, int row, int column) {
    if (row < 0 || row >= static_cast<int>(snap.lines.size())) {
        return nullptr;
    }
    for (const auto &cell : snap.lines[static_cast<std::size_t>(row)]) {
        if (cell.column <= column &&
            column < static_cast<int>(cell.column) + cell.span) {
            return &cell;
        }
    }
    return nullptr;
}

void test_defaults_and_cursor() {
    const litty::Theme theme = litty::default_theme();
    litty::Terminal terminal(20, 4, theme);
    CHECK(terminal.ok());
    litty::Snapshot snap = terminal.snapshot();
    CHECK(snap.cols == 20);
    CHECK(snap.rows == 4);
    CHECK(snap.background == theme.background);
    CHECK(snap.foreground == theme.foreground);
    CHECK(snap.cursor_color == theme.cursor);
    CHECK(snap.cursor.visible);
    CHECK(snap.cursor.column == 0);
    CHECK(snap.cursor.row == 0);
    CHECK(snap.cursor.style == 1); // block

    terminal.write("ab");
    snap = terminal.snapshot();
    CHECK(snap.cursor.column == 2);
    CHECK(snap.cursor.row == 0);
    const litty::Cell *a = find_cell(snap, 0, 0);
    CHECK(a != nullptr);
    if (a != nullptr) {
        CHECK(a->text == "a");
        CHECK(a->span == 1);
        CHECK(a->style.fg == theme.foreground);
        CHECK(a->style.bg == theme.background);
        CHECK(!a->style.bold);
    }
    CHECK(find_cell(snap, 0, 2) == nullptr); // trailing blank stays out
}

void test_styles() {
    const litty::Theme theme = litty::default_theme();
    litty::Terminal terminal(40, 5, theme);
    terminal.write("Hello \x1b[1;32mworld\x1b[0m\r\n");
    litty::Snapshot snap = terminal.snapshot();
    const litty::Cell *h = find_cell(snap, 0, 0);
    CHECK(h != nullptr && h->text == "H");
    if (h != nullptr) {
        CHECK(h->style.fg == theme.foreground);
        CHECK(!h->style.bold);
    }
    const litty::Cell *w = find_cell(snap, 0, 6);
    CHECK(w != nullptr && w->text == "w");
    if (w != nullptr) {
        CHECK(w->style.bold);
        // Bold turns a basic palette color into its bright variant.
        CHECK(w->style.fg == theme.palette[10]);
    }
    CHECK(snap.cursor.row == 1);
    CHECK(snap.cursor.column == 0);
}

void test_colors() {
    const litty::Theme theme = litty::default_theme();
    litty::Terminal terminal(40, 4, theme);
    terminal.write("\x1b[38;2;10;20;30mT\x1b[0m"
                   "\x1b[38;5;196mP\x1b[0m"
                   "\x1b[48;2;1;2;3mB\x1b[0m"
                   "\x1b[31;1mR\x1b[0m");
    const litty::Snapshot snap = terminal.snapshot();
    const litty::Cell *t = find_cell(snap, 0, 0);
    CHECK(t != nullptr && t->style.fg == (litty::Rgb{10, 20, 30}));
    const litty::Cell *p = find_cell(snap, 0, 1);
    CHECK(p != nullptr && p->style.fg == theme.palette[196]);
    CHECK(theme.palette[196] == (litty::Rgb{255, 0, 0}));
    const litty::Cell *b = find_cell(snap, 0, 2);
    CHECK(b != nullptr && b->style.bg == (litty::Rgb{1, 2, 3}));
    const litty::Cell *r = find_cell(snap, 0, 3);
    CHECK(r != nullptr && r->style.bold);
    if (r != nullptr) {
        CHECK(r->style.fg == theme.palette[9]);
    }
}

void test_inverse_faint_invisible() {
    const litty::Theme theme = litty::default_theme();
    litty::Terminal terminal(20, 3, theme);
    terminal.write("\x1b[7mI\x1b[0m\x1b[2mF\x1b[0m\x1b[8mH\x1b[0m");
    const litty::Snapshot snap = terminal.snapshot();
    const litty::Cell *inverse = find_cell(snap, 0, 0);
    CHECK(inverse != nullptr && inverse->text == "I");
    if (inverse != nullptr) {
        CHECK(inverse->style.fg == theme.background);
        CHECK(inverse->style.bg == theme.foreground);
    }
    const litty::Cell *faint = find_cell(snap, 0, 1);
    CHECK(faint != nullptr && faint->text == "F");
    if (faint != nullptr) {
        CHECK(faint->style.fg ==
              (litty::Rgb{static_cast<std::uint8_t>((theme.foreground.r + theme.background.r) / 2),
                          static_cast<std::uint8_t>((theme.foreground.g + theme.background.g) / 2),
                          static_cast<std::uint8_t>((theme.foreground.b + theme.background.b) / 2)}));
    }
    const litty::Cell *hidden = find_cell(snap, 0, 2);
    CHECK(hidden != nullptr && hidden->text == "H");
    if (hidden != nullptr) {
        CHECK(hidden->style.invisible);
    }
}

void test_decorations() {
    const litty::Theme theme = litty::default_theme();
    litty::Terminal terminal(40, 4, theme);
    terminal.write("\x1b[3;9;53mS\x1b[0m "
                   "\x1b[4:3mC\x1b[0m "
                   "\x1b[4:2mD\x1b[0m "
                   "\x1b[4:4mO\x1b[0m "
                   "\x1b[4:5mA\x1b[0m "
                   "\x1b[4mU\x1b[0m "
                   "\x1b[58;2;255;0;0;4:3mX\x1b[0m");
    const litty::Snapshot snap = terminal.snapshot();
    const litty::Cell *s = find_cell(snap, 0, 0);
    CHECK(s != nullptr);
    if (s != nullptr) {
        CHECK(s->style.italic);
        CHECK(s->style.strikethrough);
        CHECK(s->style.overline);
        CHECK(s->style.underline == 0);
    }
    const litty::Cell *curly = find_cell(snap, 0, 2);
    CHECK(curly != nullptr && curly->style.underline == 3);
    const litty::Cell *double_line = find_cell(snap, 0, 4);
    CHECK(double_line != nullptr && double_line->style.underline == 2);
    const litty::Cell *dotted = find_cell(snap, 0, 6);
    CHECK(dotted != nullptr && dotted->style.underline == 4);
    const litty::Cell *dashed = find_cell(snap, 0, 8);
    CHECK(dashed != nullptr && dashed->style.underline == 5);
    const litty::Cell *single = find_cell(snap, 0, 10);
    CHECK(single != nullptr && single->style.underline == 1);
    const litty::Cell *colored = find_cell(snap, 0, 12);
    CHECK(colored != nullptr && colored->text == "X");
    if (colored != nullptr) {
        CHECK(colored->style.underline == 3);
        CHECK(colored->style.underline_color == (litty::Rgb{255, 0, 0}));
    }
}

void test_wide_and_combining() {
    const litty::Theme theme = litty::default_theme();
    litty::Terminal terminal(20, 4, theme);
    terminal.write("你好e\xcc\x81");
    const litty::Snapshot snap = terminal.snapshot();
    const litty::Cell *ni = find_cell(snap, 0, 0);
    CHECK(ni != nullptr && ni->text == "你" && ni->span == 2);
    CHECK(find_cell(snap, 0, 1) == ni); // covered by the same wide cluster
    const litty::Cell *hao = find_cell(snap, 0, 2);
    CHECK(hao != nullptr && hao->text == "好" && hao->span == 2);
    const litty::Cell *combining = find_cell(snap, 0, 4);
    CHECK(combining != nullptr && combining->text == "e\xcc\x81");
    if (combining != nullptr) {
        CHECK(combining->span == 1);
    }
    CHECK(snap.cursor.column == 5);
}

void test_background_only_cell() {
    const litty::Theme theme = litty::default_theme();
    litty::Terminal terminal(20, 3, theme);
    terminal.write("\x1b[41m \x1b[0m");
    const litty::Snapshot snap = terminal.snapshot();
    const litty::Cell *space = find_cell(snap, 0, 0);
    CHECK(space != nullptr && space->text == " ");
    if (space != nullptr) {
        CHECK(space->style.bg == theme.palette[1]);
    }
}

void test_title() {
    const litty::Theme theme = litty::default_theme();
    litty::Terminal terminal(20, 3, theme);
    CHECK(terminal.title().empty());
    terminal.write("\x1b]2;litty title\x07");
    CHECK(terminal.title() == "litty title");
    terminal.write("\x1b]0;second\x07");
    CHECK(terminal.title() == "second");
    terminal.write("\x1b]2;\x07");
    CHECK(terminal.title().empty());
}

void test_pty_replies() {
    const litty::Theme theme = litty::default_theme();
    litty::Terminal terminal(20, 3, theme);
    std::string reply;
    terminal.set_write_pty([&](std::string_view bytes) {
        reply.append(bytes);
    });
    terminal.write("\x1b[c");
    CHECK(!reply.empty());
    CHECK(reply.rfind("\x1b[?", 0) == 0);
    CHECK(!reply.empty() && reply.back() == 'c');
    reply.clear();
    terminal.write("\x1b[6n");
    CHECK(reply == "\x1b[1;1R");
}

void test_resize_and_cursor_modes() {
    const litty::Theme theme = litty::default_theme();
    litty::Terminal terminal(10, 3, theme);
    terminal.write("abc");
    terminal.resize(20, 5, 9, 21);
    litty::Snapshot snap = terminal.snapshot();
    CHECK(snap.cols == 20);
    CHECK(snap.rows == 5);
    terminal.write("\x1b[5;1HZ");
    snap = terminal.snapshot();
    const litty::Cell *z = find_cell(snap, 4, 0);
    CHECK(z != nullptr && z->text == "Z");
    CHECK(snap.cursor.row == 4);
    CHECK(snap.cursor.column == 1);
    terminal.write("\x1b[?25l");
    snap = terminal.snapshot();
    CHECK(!snap.cursor.visible);
    terminal.write("\x1b[?25h");
    snap = terminal.snapshot();
    CHECK(snap.cursor.visible);
}

void test_keysyms() {
    CHECK(litty::map_keysym(XKB_KEY_a) == GHOSTTY_KEY_A);
    CHECK(litty::map_keysym(XKB_KEY_A) == GHOSTTY_KEY_A);
    CHECK(litty::map_keysym(XKB_KEY_0) == GHOSTTY_KEY_DIGIT_0);
    CHECK(litty::map_keysym(XKB_KEY_Return) == GHOSTTY_KEY_ENTER);
    CHECK(litty::map_keysym(XKB_KEY_exclam) == GHOSTTY_KEY_DIGIT_1);
    CHECK(litty::map_keysym(XKB_KEY_Left) == GHOSTTY_KEY_ARROW_LEFT);
    CHECK(litty::map_keysym(XKB_KEY_ISO_Left_Tab) == GHOSTTY_KEY_TAB);
    CHECK(litty::map_keysym(XKB_KEY_F12) == GHOSTTY_KEY_F12);
    CHECK(litty::map_keysym(XKB_KEY_Shift_L) == GHOSTTY_KEY_SHIFT_LEFT);
    CHECK(litty::map_keysym(XKB_KEY_ssharp) == GHOSTTY_KEY_UNIDENTIFIED);
    CHECK(litty::unshifted_codepoint(XKB_KEY_A) == 'a');
    CHECK(litty::unshifted_codepoint(XKB_KEY_a) == 'a');
    CHECK(litty::unshifted_codepoint(XKB_KEY_exclam) == '1');
    CHECK(litty::unshifted_codepoint(XKB_KEY_space) == ' ');
    CHECK(litty::unshifted_codepoint(XKB_KEY_Return) == 0);
}

void test_key_encoding() {
    const litty::Theme theme = litty::default_theme();
    litty::Terminal terminal(20, 4, theme);
    const auto press = [&](std::uint32_t keysym, std::uint32_t mods,
                           std::string_view text = {}) {
        return terminal.encode_key(litty::KeyInput{
            .keysym = keysym,
            .mods = mods,
            .pressed = true,
            .repeat = false,
            .text = text,
        });
    };
    CHECK(bytes_to_string(press(XKB_KEY_Return, 0)) == "\r");
    CHECK(bytes_to_string(press(XKB_KEY_BackSpace, 0)) == "\x7f");
    CHECK(bytes_to_string(press(XKB_KEY_Tab, 0)) == "\t");
    CHECK(bytes_to_string(press(XKB_KEY_Escape, 0)) == "\x1b");
    CHECK(bytes_to_string(press(XKB_KEY_Delete, 0)) == "\x1b[3~");
    CHECK(bytes_to_string(press(XKB_KEY_Home, 0)) == "\x1b[H");
    CHECK(bytes_to_string(press(XKB_KEY_End, 0)) == "\x1b[F");
    CHECK(bytes_to_string(press(XKB_KEY_Prior, 0)) == "\x1b[5~");
    CHECK(bytes_to_string(press(XKB_KEY_Next, 0)) == "\x1b[6~");
    CHECK(bytes_to_string(press(XKB_KEY_Up, 0)) == "\x1b[A");
    CHECK(bytes_to_string(press(XKB_KEY_Down, 0)) == "\x1b[B");
    CHECK(bytes_to_string(press(XKB_KEY_Right, 0)) == "\x1b[C");
    CHECK(bytes_to_string(press(XKB_KEY_Left, 0)) == "\x1b[D");
    CHECK(bytes_to_string(press(XKB_KEY_F1, 0)) == "\x1bOP");
    CHECK(bytes_to_string(press(XKB_KEY_F5, 0)) == "\x1b[15~");
    CHECK(bytes_to_string(press(XKB_KEY_F12, 0)) == "\x1b[24~");
    CHECK(bytes_to_string(press(XKB_KEY_a, 0, "a")) == "a");
    CHECK(bytes_to_string(press(XKB_KEY_A, GHOSTTY_MODS_SHIFT, "A")) == "A");
    CHECK(bytes_to_string(press(XKB_KEY_c, GHOSTTY_MODS_CTRL)) == "\x03");
    CHECK(bytes_to_string(press(XKB_KEY_a, GHOSTTY_MODS_ALT, "a")) ==
          "\x1b" "a");
    CHECK(bytes_to_string(press(XKB_KEY_ISO_Left_Tab, GHOSTTY_MODS_SHIFT)) ==
          "\x1b[Z");
    CHECK(bytes_to_string(press(XKB_KEY_Left, GHOSTTY_MODS_CTRL)) ==
          "\x1b[1;5D");
    CHECK(bytes_to_string(press(XKB_KEY_space, 0, " ")) == " ");
    CHECK(bytes_to_string(press(XKB_KEY_space, GHOSTTY_MODS_CTRL)) ==
          std::string(1, '\0'));
    CHECK(bytes_to_string(press(XKB_KEY_exclam, GHOSTTY_MODS_SHIFT, "!")) == "!");
    CHECK(bytes_to_string(press(XKB_KEY_exclam, GHOSTTY_MODS_CTRL | GHOSTTY_MODS_SHIFT,
                                "!")) == "\x1b[33;5u");
    // Ctrl+Shift+letter follows Kitty: CSI u with the shift modifier.
    CHECK(bytes_to_string(press(XKB_KEY_C, GHOSTTY_MODS_CTRL | GHOSTTY_MODS_SHIFT)) ==
          "\x1b[99;6u");
    // A keysym with no W3C key still types its text.
    CHECK(bytes_to_string(press(XKB_KEY_ssharp, 0, "ß")) == "ß");

    const auto release = terminal.encode_key(litty::KeyInput{
        .keysym = XKB_KEY_a,
        .mods = 0,
        .pressed = false,
        .repeat = false,
        .text = {},
    });
    CHECK(release.empty());

    const auto repeated = terminal.encode_key(litty::KeyInput{
        .keysym = XKB_KEY_a,
        .mods = 0,
        .pressed = true,
        .repeat = true,
        .text = "a",
    });
    CHECK(bytes_to_string(repeated) == "a");

    // Kitty keyboard protocol flags come from the terminal modes.
    terminal.write("\x1b[>1u");
    CHECK(bytes_to_string(press(XKB_KEY_c, GHOSTTY_MODS_CTRL)) == "\x1b[99;5u");
    CHECK(bytes_to_string(press(XKB_KEY_a, GHOSTTY_MODS_ALT, "a")) ==
          "\x1b[97;3u");
    CHECK(bytes_to_string(press(XKB_KEY_A, GHOSTTY_MODS_SHIFT, "A")) == "A");
    CHECK(bytes_to_string(press(XKB_KEY_exclam, GHOSTTY_MODS_SHIFT, "!")) == "!");
    terminal.write("\x1b[<u");
    CHECK(bytes_to_string(press(XKB_KEY_c, GHOSTTY_MODS_CTRL)) == "\x03");
}

} // namespace

int main() {
    test_defaults_and_cursor();
    test_styles();
    test_colors();
    test_inverse_faint_invisible();
    test_decorations();
    test_wide_and_combining();
    test_background_only_cell();
    test_title();
    test_pty_replies();
    test_resize_and_cursor_modes();
    test_keysyms();
    test_key_encoding();
    if (failures == 0) {
        std::printf("litty.terminal: all checks passed\n");
        return 0;
    }
    std::fprintf(stderr, "litty.terminal: %d check(s) failed\n", failures);
    return 1;
}
