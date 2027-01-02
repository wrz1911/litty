#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "keys.hpp"
#include "terminal_actions.hpp"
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

std::string visible_text(const litty::Snapshot &snap) {
    std::string out;
    for (int row = 0; row < snap.rows; ++row) {
        if (row != 0) {
            out.push_back('\n');
        }
        std::uint32_t next = 0;
        for (const auto &cell : snap.lines[static_cast<std::size_t>(row)]) {
            if (cell.text.empty() || cell.style.invisible) {
                continue;
            }
            if (cell.column > next) {
                out.append(cell.column - next, ' ');
            }
            out.append(cell.text);
            next = static_cast<std::uint32_t>(cell.column) + cell.span;
        }
    }
    return out;
}

void test_scrollback_and_status() {
    const litty::Theme theme = litty::default_theme();
    litty::Terminal terminal(20, 4, theme);
    std::string content;
    for (int i = 1; i <= 12; ++i) {
        content += "line" + std::to_string(i) + "\r\n";
    }
    terminal.write(content);

    litty::Snapshot snap = terminal.snapshot();
    const std::string bottom = visible_text(snap);
    CHECK(bottom.find("line12") != std::string::npos);
    CHECK(bottom.find("line1\n") == std::string::npos);
    CHECK(snap.cursor.in_viewport);

    litty::TerminalStatus status = terminal.status();
    CHECK(status.cols == 20);
    CHECK(status.rows == 4);
    CHECK(status.scrollback_rows > 0);
    CHECK(status.total_rows >=
          static_cast<std::uint64_t>(status.rows) + status.scrollback_rows);
    CHECK(status.scrollbar_len == status.rows);
    CHECK(status.scrollbar_total >= status.scrollbar_len);
    CHECK(status.scrollbar_offset + status.scrollbar_len ==
          status.scrollbar_total);
    CHECK(!status.alternate_screen);
    const std::uint64_t bottom_offset = status.scrollbar_offset;

    terminal.scroll_rows(-2);
    status = terminal.status();
    CHECK(status.scrollbar_offset + 2 == bottom_offset);
    snap = terminal.snapshot();
    CHECK(visible_text(snap) != bottom);
    CHECK(!snap.cursor.in_viewport);

    terminal.scroll_to_top();
    status = terminal.status();
    CHECK(status.scrollbar_offset == 0);
    snap = terminal.snapshot();
    CHECK(visible_text(snap).find("line1\n") != std::string::npos);
    CHECK(!snap.cursor.in_viewport);

    terminal.scroll_to_row(3);
    status = terminal.status();
    CHECK(status.scrollbar_offset == 3);

    terminal.scroll_to_bottom();
    status = terminal.status();
    CHECK(status.scrollbar_offset == bottom_offset);
    snap = terminal.snapshot();
    CHECK(visible_text(snap) == bottom);
    CHECK(snap.cursor.in_viewport);

    // Scroll intents are harmless when there is no scrollback.
    litty::Terminal fresh(20, 4, theme);
    fresh.scroll_rows(-5);
    litty::TerminalStatus fresh_status = fresh.status();
    CHECK(fresh_status.scrollbar_offset == 0);
    CHECK(fresh_status.scrollbar_len == 4);
    CHECK(fresh_status.scrollbar_total == 4);
}

void test_selection_and_paste() {
    const litty::Theme theme = litty::default_theme();
    litty::Terminal terminal(10, 4, theme);
    terminal.write("abcdef\r\nghij\r\nklm");

    CHECK(terminal.select_range(0, 0, 0, 2));
    CHECK(terminal.has_selection());
    CHECK(terminal.selected_text() == "abc");
    litty::Snapshot snap = terminal.snapshot();
    CHECK(snap.selections.size() == snap.rows);
    CHECK(snap.selections[0].size() == 1);
    if (!snap.selections[0].empty()) {
        CHECK(snap.selections[0][0].start == 0);
        CHECK(snap.selections[0][0].end == 2);
    }
    CHECK(snap.selections[1].empty());

    // Multi-line selection includes the newline and the end cell.
    CHECK(terminal.select_range(0, 0, 1, 2));
    CHECK(terminal.selected_text() == "abcdef\nghi");
    snap = terminal.snapshot();
    if (!snap.selections[0].empty()) {
        CHECK(snap.selections[0][0].start == 0);
        CHECK(snap.selections[0][0].end == 9);
    }
    CHECK(snap.selections[1].size() == 1);
    if (!snap.selections[1].empty()) {
        CHECK(snap.selections[1][0].start == 0);
        CHECK(snap.selections[1][0].end == 2);
    }

    // A reversed drag selects the same content.
    CHECK(terminal.select_range(1, 1, 0, 0));
    CHECK(terminal.selected_text() == "abcdef\ngh");

    terminal.clear_selection();
    CHECK(!terminal.has_selection());
    CHECK(terminal.selected_text().empty());
    snap = terminal.snapshot();
    CHECK(snap.selections[0].empty());
    CHECK(snap.selections[1].empty());

    CHECK(terminal.select_word_at(0, 2));
    CHECK(terminal.selected_text() == "abcdef");
    terminal.clear_selection();
    CHECK(terminal.select_line_at(1, 0));
    CHECK(terminal.selected_text() == "ghij");

    CHECK(!terminal.select_range(0, 0, 0, 10));
    CHECK(!terminal.select_range(0, 0, 4, 0));
    terminal.clear_selection();

    std::string written;
    terminal.set_write_pty(
        [&](std::string_view bytes) { written.append(bytes); });
    CHECK(terminal.paste("one\ntwo"));
    CHECK(written == "one\rtwo");
    written.clear();
    terminal.write("\x1b[?2004h");
    CHECK(terminal.paste("x\ny"));
    CHECK(written == "\x1b[200~x\ny\x1b[201~");
    written.clear();
    terminal.write("\x1b[?2004l");
    CHECK(terminal.paste(std::string_view("a\x1b", 2)));
    CHECK(written == "a ");
    written.clear();
    CHECK(!terminal.paste(""));
}

void test_cursor_blink_mode() {
    const litty::Theme theme = litty::default_theme();
    litty::Terminal terminal(20, 4, theme);
    CHECK(!terminal.status().cursor_blinking);
    terminal.write("\x1b[?12h");
    CHECK(terminal.status().cursor_blinking);
    CHECK(terminal.snapshot().cursor.blinking);
    terminal.write("\x1b[?12l");
    CHECK(!terminal.status().cursor_blinking);
    CHECK(!terminal.snapshot().cursor.blinking);
}

void test_terminal_action_details() {
    constexpr std::size_t action_count =
        sizeof(litty::kTerminalActions) / sizeof(litty::kTerminalActions[0]);
    constexpr std::size_t detail_count =
        sizeof(litty::kTerminalActionDetails) /
        sizeof(litty::kTerminalActionDetails[0]);
    CHECK(action_count == detail_count);
    for (std::size_t i = 0; i < detail_count; ++i) {
        const libliui_agency_action_desc &detail =
            litty::kTerminalActionDetails[i];
        CHECK(detail.struct_size == sizeof(detail));
        CHECK(detail.name != nullptr &&
              std::string_view(detail.name) ==
                  std::string_view(litty::kTerminalActions[i]));
        CHECK(detail.description != nullptr &&
              detail.description[0] != '\0');
        CHECK(detail.arguments_json != nullptr &&
              detail.example_json != nullptr);
        const nlohmann::json arguments =
            nlohmann::json::parse(detail.arguments_json);
        CHECK(arguments.is_object());
        CHECK(arguments.contains("properties") &&
              arguments["properties"].is_object());
        const nlohmann::json example =
            nlohmann::json::parse(detail.example_json);
        CHECK(example.is_object());
        for (auto it = example.begin(); it != example.end(); ++it) {
            CHECK(arguments["properties"].contains(it.key()));
        }
    }
    const nlohmann::json scroll = nlohmann::json::parse(
        litty::kTerminalActionDetails[0].arguments_json);
    CHECK(scroll["properties"].contains("delta"));
    CHECK(scroll["properties"].contains("to"));
    CHECK(scroll["properties"].contains("type"));
    const nlohmann::json selection = nlohmann::json::parse(
        litty::kTerminalActionDetails[1].arguments_json);
    const nlohmann::json required =
        nlohmann::json::array({"caret", "anchor"});
    CHECK(selection["required"] == required);
}

void test_mouse_and_focus_reporting() {
    const litty::Theme theme = litty::default_theme();
    litty::Terminal terminal(20, 5, theme);
    litty::MouseGeometry geometry{};
    geometry.screen_width = 200.0f;
    geometry.screen_height = 100.0f;
    geometry.cell_width = 10.0f;
    geometry.cell_height = 20.0f;
    geometry.origin_x = 0.0f;
    geometry.origin_y = 0.0f;
    const auto event = [&](litty::MouseInput::Action action,
                           std::uint32_t button, std::uint32_t mods, float x,
                           float y) {
        litty::MouseInput input{};
        input.action = action;
        input.button = button;
        input.mods = mods;
        input.x = x;
        input.y = y;
        return terminal.encode_mouse(input, geometry);
    };

    // No tracking mode means the pointer stays local to the terminal.
    CHECK(event(litty::MouseInput::Action::press, 1, 0, 15.0f, 10.0f).empty());
    litty::TerminalStatus status = terminal.status();
    CHECK(!status.mouse_tracking);
    CHECK(status.mouse_mode == "none");
    CHECK(status.mouse_format == "x10");

    terminal.write("\x1b[?1000h");
    terminal.write("\x1b[?1006h");
    status = terminal.status();
    CHECK(status.mouse_tracking);
    CHECK(status.mouse_mode == "normal");
    CHECK(status.mouse_format == "sgr");
    CHECK(!status.mouse_shift_capture);
    CHECK(!status.focus_reporting);

    CHECK(event(litty::MouseInput::Action::press, 1, 0, 15.0f, 10.0f) ==
          "\x1b[<0;2;1M");
    CHECK(event(litty::MouseInput::Action::release, 1, 0, 15.0f, 10.0f) ==
          "\x1b[<0;2;1m");
    CHECK(event(litty::MouseInput::Action::press, 2, 0, 15.0f, 10.0f) ==
          "\x1b[<2;2;1M");
    CHECK(event(litty::MouseInput::Action::press, 3, 0, 15.0f, 10.0f) ==
          "\x1b[<1;2;1M");
    CHECK(event(litty::MouseInput::Action::press, 1, 1, 15.0f, 10.0f) ==
          "\x1b[<4;2;1M");
    CHECK(event(litty::MouseInput::Action::press, 1, 3, 15.0f, 10.0f) ==
          "\x1b[<20;2;1M");
    CHECK(event(litty::MouseInput::Action::press, 4, 0, 15.0f, 10.0f) ==
          "\x1b[<64;2;1M");
    CHECK(event(litty::MouseInput::Action::press, 5, 0, 15.0f, 10.0f) ==
          "\x1b[<65;2;1M");
    // Normal tracking ignores plain motion.
    CHECK(event(litty::MouseInput::Action::motion, 0, 0, 25.0f, 30.0f).empty());

    // Button-event tracking reports drags with the held button.
    terminal.write("\x1b[?1000l\x1b[?1002h");
    CHECK(terminal.status().mouse_mode == "button");
    CHECK(event(litty::MouseInput::Action::motion, 1, 0, 25.0f, 30.0f) ==
          "\x1b[<32;3;2M");
    CHECK(event(litty::MouseInput::Action::motion, 0, 0, 25.0f, 30.0f).empty());

    // Any-event tracking reports plain motion as button code 35.
    terminal.write("\x1b[?1002l\x1b[?1003h");
    CHECK(terminal.status().mouse_mode == "any");
    CHECK(event(litty::MouseInput::Action::motion, 0, 0, 35.0f, 30.0f) ==
          "\x1b[<35;4;2M");

    // XTSHIFTESCAPE lets the program capture shift-modified pointer input.
    terminal.write("\x1b[>1s");
    CHECK(terminal.mouse_shift_capture());
    CHECK(terminal.status().mouse_shift_capture);
    terminal.write("\x1b[>0s");
    CHECK(!terminal.mouse_shift_capture());

    // Focus reporting is opt-in through DEC mode 1004.
    std::string written;
    terminal.set_write_pty([&](std::string_view bytes) {
        written.append(bytes);
    });
    CHECK(!terminal.send_focus(true));
    CHECK(written.empty());
    terminal.write("\x1b[?1004h");
    CHECK(terminal.status().focus_reporting);
    CHECK(terminal.send_focus(true));
    CHECK(written == "\x1b[I");
    written.clear();
    CHECK(terminal.send_focus(false));
    CHECK(written == "\x1b[O");
    written.clear();
    terminal.write("\x1b[?1004l");
    CHECK(!terminal.send_focus(true));
    CHECK(written.empty());
}

void test_scrollback_budget() {
    const litty::Theme theme = litty::default_theme();
    litty::Terminal terminal(40, 4, theme);
    // Write distinct scrolling lines through the viewport.
    for (int i = 0; i < 3000; ++i) {
        if (i != 0) {
            terminal.write("\r\n");
        }
        terminal.write("row ");
        terminal.write(std::to_string(i));
    }
    const litty::TerminalStatus status = terminal.status();
    // The library default (10,000 bytes) retains only ~550 rows; the 10 MiB
    // budget keeps the whole 3000-line history.
    CHECK(status.scrollback_rows >= 2900);
    // Runtime budget shrink: 64 KiB holds far fewer lines than 10 MiB.
    terminal.set_scrollback_bytes(64u * 1024u);
    for (int i = 3000; i < 3600; ++i) {
        terminal.write("\r\nfresh row ");
        terminal.write(std::to_string(i));
    }
    const litty::TerminalStatus shrunk = terminal.status();
    CHECK(shrunk.scrollback_rows < 2000);
    // Latest content remains intact after budget shrink.
    bool found_latest = false;
    for (const auto &line : terminal.snapshot().lines) {
        std::string joined;
        for (const auto &cell : line) joined += cell.text;
        if (joined.find("fresh row 3599") != std::string::npos) {
            found_latest = true;
        }
    }
    CHECK(found_latest);
}

void test_theme_switching() {
    const litty::Theme dark = litty::default_theme();
    const litty::Theme light = litty::light_theme();
    CHECK(dark != light);
    CHECK(light.background != dark.background);
    CHECK(light.foreground != dark.foreground);
    CHECK(light.cursor != dark.cursor);
    CHECK(light.bar_background != dark.bar_background);
    CHECK(light.palette[1] != dark.palette[1]);
    CHECK(light.palette[15] != dark.palette[15]);
    CHECK(light.palette[16] == dark.palette[16]); // color cube is standard
    CHECK(light.font_size == dark.font_size);
    CHECK(light.line_height == dark.line_height);
    CHECK(light.padding == dark.padding);
    CHECK(litty::theme_for_scheme(0) == dark);
    CHECK(litty::theme_for_scheme(1) == dark);
    CHECK(litty::theme_for_scheme(2) == light);
    CHECK(litty::theme_for_scheme(7) == dark);

    litty::Terminal terminal(20, 4, dark);
    CHECK(terminal.ok());
    litty::Snapshot snap = terminal.snapshot();
    CHECK(snap.background == dark.background);
    CHECK(snap.foreground == dark.foreground);
    CHECK(snap.cursor_color == dark.cursor);
    terminal.write("hello");
    terminal.set_theme(light);
    snap = terminal.snapshot();
    CHECK(snap.background == light.background);
    CHECK(snap.foreground == light.foreground);
    CHECK(snap.cursor_color == light.cursor);
    CHECK(find_cell(snap, 0, 0) != nullptr);
    CHECK(find_cell(snap, 0, 0)->text == "h");
    terminal.write("\x1b[31mR\x1b[0m");
    snap = terminal.snapshot();
    const litty::Cell *r = find_cell(snap, 0, 5);
    CHECK(r != nullptr && r->style.fg == light.palette[1]);
    terminal.set_theme(dark);
    snap = terminal.snapshot();
    CHECK(snap.background == dark.background);
    CHECK(snap.foreground == dark.foreground);
    CHECK(snap.cursor_color == dark.cursor);
    r = find_cell(snap, 0, 5);
    CHECK(r != nullptr && r->style.fg == dark.palette[1]);
}

} // namespace


void test_search() {
    litty::Terminal terminal(80, 10, litty::default_theme());
    CHECK(terminal.ok());
    for (int i = 0; i < 30; ++i) {
        if (i == 2 || i == 15 || i == 28) {
            terminal.write("hello needle-" + std::to_string(i) + "\r\n");
        } else {
            terminal.write("filler line " + std::to_string(i) + "\r\n");
        }
    }
    CHECK(!terminal.search_active());
    terminal.set_search("needle");
    CHECK(terminal.search_active());
    const auto summary = terminal.search_summary();
    CHECK(summary.total == 3);
    CHECK(summary.selected.has_value());
    const auto highlights = terminal.search_highlights();
    CHECK(!highlights.empty());
    bool has_selected = false;
    for (const auto &h : highlights) {
        if (h.selected) has_selected = true;
    }
    CHECK(has_selected);
    terminal.search_prev();
    CHECK(terminal.search_summary().selected.has_value());
    terminal.clear_search();
    CHECK(!terminal.search_active());
    CHECK(terminal.search_highlights().empty());
}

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
    test_scrollback_and_status();
    test_selection_and_paste();
    test_cursor_blink_mode();
    test_terminal_action_details();
    test_mouse_and_focus_reporting();
    test_scrollback_budget();
    test_theme_switching();
    test_search();
    if (failures == 0) {
        std::printf("litty.terminal: all checks passed\n");
        return 0;
    }
    std::fprintf(stderr, "litty.terminal: %d check(s) failed\n", failures);
    return 1;
}
