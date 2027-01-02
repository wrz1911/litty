#include "terminal.hpp"

#include "keys.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace litty {
namespace {

Rgb to_rgb(GhosttyColorRgb color) noexcept {
    return Rgb{color.r, color.g, color.b};
}

Rgb mix(const Rgb &a, const Rgb &b) noexcept {
    return Rgb{static_cast<std::uint8_t>((static_cast<unsigned>(a.r) + b.r) / 2),
               static_cast<std::uint8_t>((static_cast<unsigned>(a.g) + b.g) / 2),
               static_cast<std::uint8_t>((static_cast<unsigned>(a.b) + b.b) / 2)};
}

Rgb resolve(const GhosttyStyleColor &color, const GhosttyColorRgb *palette,
            const Rgb &fallback) noexcept {
    switch (color.tag) {
    case GHOSTTY_STYLE_COLOR_PALETTE:
        return to_rgb(palette[color.value.palette]);
    case GHOSTTY_STYLE_COLOR_RGB:
        return to_rgb(color.value.rgb);
    default:
        return fallback;
    }
}

std::uint32_t first_codepoint(std::string_view text) noexcept {
    if (text.empty()) {
        return 0;
    }
    const auto lead = static_cast<unsigned char>(text[0]);
    if (lead < 0x80) {
        return lead;
    }
    const std::size_t expected =
        (lead & 0xe0) == 0xc0 ? 2 : (lead & 0xf0) == 0xe0 ? 3 : 4;
    if (text.size() < expected || expected == 4) {
        return 0; // astral characters never match a 7-bit base codepoint
    }
    std::uint32_t value = lead & (expected == 2 ? 0x1f : 0x0f);
    for (std::size_t i = 1; i < expected; ++i) {
        const auto next = static_cast<unsigned char>(text[i]);
        if ((next & 0xc0) != 0x80) {
            return 0;
        }
        value = (value << 6) | (next & 0x3f);
    }
    return value;
}

bool mode_enabled(GhosttyTerminal terminal, GhosttyMode mode) {
    GhosttyTerminalModeConfig config{};
    config.mode = mode;
    config.value = false;
    if (ghostty_terminal_get(terminal, GHOSTTY_TERMINAL_DATA_MODE, &config) !=
        GHOSTTY_SUCCESS) {
        return false;
    }
    return config.value;
}

} // namespace

Terminal::Terminal(std::uint16_t cols, std::uint16_t rows, const Theme &theme)
    : theme_(theme) {
    GhosttyTerminal terminal = nullptr;
    if (ghostty_terminal_new(nullptr, &terminal, cols, rows) != GHOSTTY_SUCCESS) {
        return;
    }
    terminal_ = terminal;

    ghostty_terminal_set(terminal_, GHOSTTY_TERMINAL_OPT_USERDATA, this);
    ghostty_terminal_set(
        terminal_, GHOSTTY_TERMINAL_OPT_WRITE_PTY,
        reinterpret_cast<const void *>(&Terminal::write_pty_callback));

    apply_theme_colors();
    const bool blink = false;
    ghostty_terminal_set(terminal_, GHOSTTY_TERMINAL_OPT_DEFAULT_CURSOR_BLINK,
                         &blink);
    // libghostty-vt defaults to a 10,000-byte scrollback budget (~550 rows
    // after page rounding), which is far too small for a real terminal. Use
    // Ghostty's 10 MiB default; history stays in whole pages within this
    // byte budget.
    std::size_t scrollback_bytes = 10u * 1024u * 1024u;
    ghostty_terminal_set(terminal_,
                         GHOSTTY_TERMINAL_OPT_SCROLLBACK_MAX_BYTES,
                         &scrollback_bytes);

    GhosttyRenderState state = nullptr;
    if (ghostty_render_state_new(nullptr, &state) != GHOSTTY_SUCCESS) {
        return;
    }
    render_state_ = state;

    GhosttyRenderStateRowIterator iterator = nullptr;
    if (ghostty_render_state_row_iterator_new(nullptr, &iterator) !=
        GHOSTTY_SUCCESS) {
        return;
    }
    row_iterator_ = iterator;

    GhosttyRenderStateRowCells cells = nullptr;
    if (ghostty_render_state_row_cells_new(nullptr, &cells) != GHOSTTY_SUCCESS) {
        return;
    }
    row_cells_ = cells;

    GhosttyKeyEncoder encoder = nullptr;
    if (ghostty_key_encoder_new(nullptr, &encoder) != GHOSTTY_SUCCESS) {
        return;
    }
    encoder_ = encoder;

    GhosttyKeyEvent event = nullptr;
    if (ghostty_key_event_new(nullptr, &event) != GHOSTTY_SUCCESS) {
        return;
    }
    key_event_ = event;

    GhosttyMouseEncoder mouse_encoder = nullptr;
    if (ghostty_mouse_encoder_new(nullptr, &mouse_encoder) ==
        GHOSTTY_SUCCESS) {
        mouse_encoder_ = mouse_encoder;
        const bool skip_same_cell = true;
        ghostty_mouse_encoder_set(
            mouse_encoder_, GHOSTTY_MOUSE_ENCODER_OPT_TRACK_LAST_CELL,
            &skip_same_cell);
    }
    GhosttyMouseEvent mouse_event = nullptr;
    if (ghostty_mouse_event_new(nullptr, &mouse_event) == GHOSTTY_SUCCESS) {
        mouse_event_ = mouse_event;
    }

    GhosttyFormatter formatter = nullptr;
    if (ghostty_formatter_terminal_new(nullptr, &formatter, terminal_) ==
        GHOSTTY_SUCCESS) {
        formatter_ = formatter;
    }
}

void Terminal::apply_theme_colors() {
    if (terminal_ == nullptr) {
        return;
    }
    GhosttyColorRgb foreground{theme_.foreground.r, theme_.foreground.g,
                               theme_.foreground.b};
    GhosttyColorRgb background{theme_.background.r, theme_.background.g,
                               theme_.background.b};
    GhosttyColorRgb cursor{theme_.cursor.r, theme_.cursor.g, theme_.cursor.b};
    std::array<GhosttyColorRgb, 256> palette{};
    for (std::size_t i = 0; i < palette.size(); ++i) {
        palette[i] = GhosttyColorRgb{theme_.palette[i].r, theme_.palette[i].g,
                                     theme_.palette[i].b};
    }
    ghostty_terminal_set(terminal_, GHOSTTY_TERMINAL_OPT_COLOR_FOREGROUND,
                         &foreground);
    ghostty_terminal_set(terminal_, GHOSTTY_TERMINAL_OPT_COLOR_BACKGROUND,
                         &background);
    ghostty_terminal_set(terminal_, GHOSTTY_TERMINAL_OPT_COLOR_CURSOR, &cursor);
    ghostty_terminal_set(terminal_, GHOSTTY_TERMINAL_OPT_COLOR_PALETTE,
                         palette.data());
}

void Terminal::set_theme(const Theme &theme) {
    theme_ = theme;
    apply_theme_colors();
}

Terminal::~Terminal() {
    if (search_ != nullptr) {
        ghostty_search_free(search_);
        search_ = nullptr;
    }
    if (formatter_ != nullptr) {
        ghostty_formatter_free(formatter_);
    }
    if (key_event_ != nullptr) {
        ghostty_key_event_free(key_event_);
    }
    if (mouse_event_ != nullptr) {
        ghostty_mouse_event_free(mouse_event_);
    }
    if (mouse_encoder_ != nullptr) {
        ghostty_mouse_encoder_free(mouse_encoder_);
    }
    if (encoder_ != nullptr) {
        ghostty_key_encoder_free(encoder_);
    }
    if (row_cells_ != nullptr) {
        ghostty_render_state_row_cells_free(row_cells_);
    }
    if (row_iterator_ != nullptr) {
        ghostty_render_state_row_iterator_free(row_iterator_);
    }
    if (render_state_ != nullptr) {
        ghostty_render_state_free(render_state_);
    }
    if (terminal_ != nullptr) {
        ghostty_terminal_free(terminal_);
    }
}

bool Terminal::ok() const noexcept {
    return terminal_ != nullptr && render_state_ != nullptr &&
           row_iterator_ != nullptr && row_cells_ != nullptr &&
           encoder_ != nullptr && key_event_ != nullptr;
}

void Terminal::write_pty_callback(GhosttyTerminal /*terminal*/, void *userdata,
                                  const std::uint8_t *data, std::size_t len) {
    auto *self = static_cast<Terminal *>(userdata);
    if (self != nullptr && self->write_pty_ && data != nullptr && len > 0) {
        self->write_pty_(std::string_view{reinterpret_cast<const char *>(data),
                                          len});
    }
}

void Terminal::set_write_pty(std::function<void(std::string_view)> callback) {
    write_pty_ = std::move(callback);
}

void Terminal::write(std::string_view data) {
    if (!ok() || data.empty()) {
        return;
    }
    ghostty_terminal_vt_write(terminal_,
                              reinterpret_cast<const std::uint8_t *>(data.data()),
                              data.size());
}

void Terminal::resize(std::uint16_t cols, std::uint16_t rows,
                      std::uint32_t cell_width_px,
                      std::uint32_t cell_height_px) {
    if (!ok()) {
        return;
    }
    ghostty_terminal_resize(terminal_, cols, rows,
                            std::max<std::uint32_t>(1, cell_width_px),
                            std::max<std::uint32_t>(1, cell_height_px));
}

std::string Terminal::title() const {
    if (!ok()) {
        return {};
    }
    GhosttyString value{};
    if (ghostty_terminal_get(terminal_, GHOSTTY_TERMINAL_DATA_TITLE, &value) !=
            GHOSTTY_SUCCESS ||
        value.ptr == nullptr || value.len == 0) {
        return {};
    }
    return std::string{reinterpret_cast<const char *>(value.ptr), value.len};
}

Snapshot Terminal::snapshot() {
    Snapshot snap;
    if (!ok()) {
        return snap;
    }
    if (ghostty_render_state_update(render_state_, terminal_) !=
        GHOSTTY_SUCCESS) {
        return snap;
    }

    GhosttyRenderStateColors colors = GHOSTTY_INIT_SIZED(GhosttyRenderStateColors);
    if (ghostty_render_state_get(render_state_, GHOSTTY_RENDER_STATE_DATA_COLORS,
                                 &colors) != GHOSTTY_SUCCESS) {
        return snap;
    }
    std::uint16_t cols = 0;
    std::uint16_t rows = 0;
    ghostty_render_state_get(render_state_, GHOSTTY_RENDER_STATE_DATA_COLS, &cols);
    ghostty_render_state_get(render_state_, GHOSTTY_RENDER_STATE_DATA_ROWS, &rows);
    if (cols == 0 || rows == 0) {
        return snap;
    }
    snap.cols = cols;
    snap.rows = rows;
    snap.background = to_rgb(colors.background);
    snap.foreground = to_rgb(colors.foreground);
    snap.cursor_color =
        colors.cursor_has_value ? to_rgb(colors.cursor) : theme_.cursor;
    snap.lines.resize(rows);
    snap.selections.resize(rows);

    GhosttyRenderStateCursor cursor = GHOSTTY_INIT_SIZED(GhosttyRenderStateCursor);
    if (ghostty_render_state_get(render_state_, GHOSTTY_RENDER_STATE_DATA_CURSOR,
                                 &cursor) == GHOSTTY_SUCCESS &&
        cursor.viewport_has_value) {
        snap.cursor.in_viewport = true;
        snap.cursor.visible = cursor.visible;
        snap.cursor.blinking = cursor.blinking;
        snap.cursor.wide_tail = cursor.wide_tail;
        snap.cursor.column = cursor.viewport_x;
        snap.cursor.row = cursor.viewport_y;
        snap.cursor.style = static_cast<std::uint8_t>(cursor.visual_style);
    }

    if (ghostty_render_state_get(render_state_,
                                 GHOSTTY_RENDER_STATE_DATA_ROW_ITERATOR,
                                 &row_iterator_) != GHOSTTY_SUCCESS) {
        return snap;
    }
    while (ghostty_render_state_row_iterator_next(row_iterator_)) {
        std::int32_t viewport_y = -1;
        if (ghostty_render_state_row_get(row_iterator_,
                                         GHOSTTY_RENDER_STATE_ROW_DATA_VIEWPORT_Y,
                                         &viewport_y) != GHOSTTY_SUCCESS ||
            viewport_y < 0 || viewport_y >= static_cast<std::int32_t>(rows)) {
            continue;
        }
        if (ghostty_render_state_row_get(row_iterator_,
                                         GHOSTTY_RENDER_STATE_ROW_DATA_CELLS,
                                         &row_cells_) != GHOSTTY_SUCCESS) {
            continue;
        }
        GhosttyRenderStateRowSelection selection =
            GHOSTTY_INIT_SIZED(GhosttyRenderStateRowSelection);
        if (ghostty_render_state_row_get(
                row_iterator_, GHOSTTY_RENDER_STATE_ROW_DATA_SELECTION,
                &selection) == GHOSTTY_SUCCESS) {
            snap.selections[static_cast<std::size_t>(viewport_y)].push_back(
                SelectionRange{selection.start_x, selection.end_x});
        }
        auto &line = snap.lines[static_cast<std::size_t>(viewport_y)];
        std::uint16_t column = 0;
        while (ghostty_render_state_row_cells_next(row_cells_)) {
            const std::uint16_t x = column++;

            GhosttyCell raw = 0;
            ghostty_render_state_row_cells_get(
                row_cells_, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_RAW, &raw);
            GhosttyCellWide wide = GHOSTTY_CELL_WIDE_NARROW;
            ghostty_cell_get(raw, GHOSTTY_CELL_DATA_WIDE, &wide);
            if (wide == GHOSTTY_CELL_WIDE_SPACER_TAIL ||
                wide == GHOSTTY_CELL_WIDE_SPACER_HEAD) {
                continue;
            }

            GhosttyStyle style{};
            if (ghostty_render_state_row_cells_get(
                    row_cells_, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_STYLE,
                    &style) != GHOSTTY_SUCCESS) {
                style = GhosttyStyle{};
            }

            // Grapheme cluster as UTF-8: query the needed size first.
            GhosttyBuffer requested{};
            std::string text;
            const GhosttyResult text_result =
                ghostty_render_state_row_cells_get(
                    row_cells_,
                    GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_GRAPHEMES_UTF8,
                    &requested);
            if (text_result == GHOSTTY_OUT_OF_SPACE && requested.len > 0) {
                text_buffer_.resize(requested.len);
                GhosttyBuffer out{text_buffer_.data(), text_buffer_.size(), 0};
                if (ghostty_render_state_row_cells_get(
                        row_cells_,
                        GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_GRAPHEMES_UTF8,
                        &out) == GHOSTTY_SUCCESS &&
                    out.len > 0) {
                    text.assign(reinterpret_cast<const char *>(text_buffer_.data()),
                                out.len);
                }
            } else if (text_result == GHOSTTY_SUCCESS && requested.len > 0 &&
                       requested.ptr != nullptr) {
                text.assign(reinterpret_cast<const char *>(requested.ptr),
                            requested.len);
            }

            GhosttyColorRgb own_bg{};
            Rgb bg = snap.background;
            if (ghostty_render_state_row_cells_get(
                    row_cells_, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_BG_COLOR,
                    &own_bg) == GHOSTTY_SUCCESS) {
                bg = to_rgb(own_bg);
            }

            Rgb fg = resolve(style.fg_color, colors.palette, snap.foreground);
            if ((style.flags & GHOSTTY_STYLE_FLAG_BOLD) != 0 &&
                style.fg_color.tag == GHOSTTY_STYLE_COLOR_PALETTE &&
                style.fg_color.value.palette < 8) {
                fg = to_rgb(colors.palette[style.fg_color.value.palette + 8]);
            }
            if ((style.flags & GHOSTTY_STYLE_FLAG_FAINT) != 0) {
                fg = mix(fg, bg);
            }
            if ((style.flags & GHOSTTY_STYLE_FLAG_INVERSE) != 0) {
                std::swap(fg, bg);
            }
            Rgb underline_color = fg;
            if (style.underline_color.tag != GHOSTTY_STYLE_COLOR_NONE) {
                underline_color =
                    resolve(style.underline_color, colors.palette, fg);
            }

            const bool has_bg = bg != snap.background;
            if (text.empty() && !has_bg) {
                continue;
            }

            Cell cell;
            cell.text = std::move(text);
            cell.column = x;
            cell.span = wide == GHOSTTY_CELL_WIDE_WIDE ? 2 : 1;
            cell.style.fg = fg;
            cell.style.bg = bg;
            cell.style.underline_color = underline_color;
            cell.style.bold = (style.flags & GHOSTTY_STYLE_FLAG_BOLD) != 0;
            cell.style.italic = (style.flags & GHOSTTY_STYLE_FLAG_ITALIC) != 0;
            cell.style.invisible =
                (style.flags & GHOSTTY_STYLE_FLAG_INVISIBLE) != 0;
            cell.style.strikethrough =
                (style.flags & GHOSTTY_STYLE_FLAG_STRIKETHROUGH) != 0;
            cell.style.overline =
                (style.flags & GHOSTTY_STYLE_FLAG_OVERLINE) != 0;
            const auto underline =
                static_cast<std::uint8_t>((style.flags >> GHOSTTY_STYLE_UNDERLINE_SHIFT) & 0x7u);
            cell.style.underline = underline <= 5 ? underline : 0;
            line.push_back(std::move(cell));
        }
    }
    return snap;
}

std::vector<std::uint8_t> Terminal::encode_key(const KeyInput &input) {
    std::vector<std::uint8_t> out;
    if (!ok()) {
        return out;
    }
    const GhosttyKey key = map_keysym(input.keysym);
    if (key == GHOSTTY_KEY_UNIDENTIFIED) {
        // Layouts whose characters have no W3C key mapping (for example
        // composed Latin or non-Latin text) still type their text.
        if (!input.pressed || input.text.empty()) {
            return out;
        }
        std::string bytes{input.text};
        if ((input.mods & GHOSTTY_MODS_CTRL) != 0 && bytes.size() == 1) {
            unsigned char c = static_cast<unsigned char>(bytes[0]);
            if (c >= 'a' && c <= 'z') {
                c = static_cast<unsigned char>(c - 'a' + 1);
            } else if (c >= 'A' && c <= 'Z') {
                c = static_cast<unsigned char>(c - 'A' + 1);
            } else if (c == '?') {
                c = 0x7f;
            }
            if (c < 0x20 || c == 0x7f) {
                bytes.assign(1, static_cast<char>(c));
            }
        }
        if ((input.mods & GHOSTTY_MODS_ALT) != 0) {
            bytes.insert(bytes.begin(), '\x1b');
        }
        out.assign(bytes.begin(), bytes.end());
        return out;
    }

    ghostty_key_encoder_set_from_terminal(encoder_, terminal_);
    const GhosttyKeyAction action =
        input.repeat ? GHOSTTY_KEY_ACTION_REPEAT
                     : (input.pressed ? GHOSTTY_KEY_ACTION_PRESS
                                      : GHOSTTY_KEY_ACTION_RELEASE);
    ghostty_key_event_set_action(key_event_, action);
    ghostty_key_event_set_key(key_event_, key);
    ghostty_key_event_set_mods(
        key_event_, input.mods & (GHOSTTY_MODS_SHIFT | GHOSTTY_MODS_CTRL |
                                  GHOSTTY_MODS_ALT | GHOSTTY_MODS_SUPER));
    // libliui omits control characters from text, but the Ghostty encoder
    // expects the unmodified character for Ctrl combinations. The keysym is
    // printable ASCII with the layout's Shift applied.
    std::string reconstructed;
    std::string_view text = input.text;
    const std::uint32_t base = unshifted_codepoint(input.keysym);
    if (text.empty() && input.pressed &&
        (input.mods & GHOSTTY_MODS_CTRL) != 0 &&
        input.keysym >= 0x20 && input.keysym < 0x7f) {
        reconstructed.assign(1, static_cast<char>(input.keysym));
        text = reconstructed;
    }
    GhosttyString utf8{};
    if (!text.empty()) {
        utf8.ptr = reinterpret_cast<const std::uint8_t *>(text.data());
        utf8.len = text.size();
    }
    ghostty_key_event_set_utf8(key_event_, utf8);
    ghostty_key_event_set_unshifted_codepoint(key_event_, base);
    // libliui does not report consumed modifiers. Shift is consumed when the
    // produced character differs from the key's unshifted codepoint; that is
    // exactly when the encoder should treat Shift as text composition rather
    // than as a binding modifier.
    GhosttyMods consumed = 0;
    if ((input.mods & GHOSTTY_MODS_SHIFT) != 0 && base != 0 &&
        !text.empty() && first_codepoint(text) != base) {
        consumed |= GHOSTTY_MODS_SHIFT;
    }
    ghostty_key_event_set_consumed_mods(key_event_, consumed);

    std::size_t written = 0;
    GhosttyResult result =
        ghostty_key_encoder_encode(encoder_, key_event_, nullptr, 0, &written);
    if (result == GHOSTTY_SUCCESS) {
        return out; // nothing to send
    }
    if (result != GHOSTTY_OUT_OF_SPACE || written == 0) {
        return out;
    }
    out.resize(written);
    std::size_t actual = 0;
    result = ghostty_key_encoder_encode(encoder_, key_event_, out.data(),
                                        out.size(), &actual);
    if (result != GHOSTTY_SUCCESS) {
        out.clear();
        return out;
    }
    out.resize(actual);
    return out;
}

TerminalStatus Terminal::status() const {
    TerminalStatus result;
    if (!ok()) {
        return result;
    }
    ghostty_terminal_get(terminal_, GHOSTTY_TERMINAL_DATA_COLS, &result.cols);
    ghostty_terminal_get(terminal_, GHOSTTY_TERMINAL_DATA_ROWS, &result.rows);
    std::size_t total = 0;
    std::size_t scrollback = 0;
    ghostty_terminal_get(terminal_, GHOSTTY_TERMINAL_DATA_TOTAL_ROWS, &total);
    ghostty_terminal_get(terminal_, GHOSTTY_TERMINAL_DATA_SCROLLBACK_ROWS,
                         &scrollback);
    result.total_rows = total;
    result.scrollback_rows = scrollback;
    GhosttyTerminalScrollbar scrollbar{};
    if (ghostty_terminal_get(terminal_, GHOSTTY_TERMINAL_DATA_SCROLLBAR,
                             &scrollbar) == GHOSTTY_SUCCESS) {
        result.scrollbar_total = scrollbar.total;
        result.scrollbar_offset = scrollbar.offset;
        result.scrollbar_len = scrollbar.len;
    }
    GhosttyTerminalScreen screen = GHOSTTY_TERMINAL_SCREEN_PRIMARY;
    if (ghostty_terminal_get(terminal_, GHOSTTY_TERMINAL_DATA_ACTIVE_SCREEN,
                             &screen) == GHOSTTY_SUCCESS) {
        result.alternate_screen = screen == GHOSTTY_TERMINAL_SCREEN_ALTERNATE;
    }
    bool mouse = false;
    if (ghostty_terminal_get(terminal_, GHOSTTY_TERMINAL_DATA_MOUSE_TRACKING,
                             &mouse) == GHOSTTY_SUCCESS) {
        result.mouse_tracking = mouse;
    }
    if (mode_enabled(terminal_, GHOSTTY_MODE_MOUSE_EVENT_ANY)) {
        result.mouse_mode = "any";
    } else if (mode_enabled(terminal_, GHOSTTY_MODE_MOUSE_EVENT_BUTTON)) {
        result.mouse_mode = "button";
    } else if (mode_enabled(terminal_, GHOSTTY_MODE_MOUSE_EVENT_NORMAL)) {
        result.mouse_mode = "normal";
    } else if (mode_enabled(terminal_, GHOSTTY_MODE_MOUSE_EVENT_X10)) {
        result.mouse_mode = "x10";
    } else {
        result.mouse_mode = "none";
    }
    if (mode_enabled(terminal_, GHOSTTY_MODE_MOUSE_FORMAT_SGR_PIXELS)) {
        result.mouse_format = "sgr_pixels";
    } else if (mode_enabled(terminal_, GHOSTTY_MODE_MOUSE_FORMAT_SGR)) {
        result.mouse_format = "sgr";
    } else if (mode_enabled(terminal_, GHOSTTY_MODE_MOUSE_FORMAT_URXVT)) {
        result.mouse_format = "urxvt";
    } else if (mode_enabled(terminal_, GHOSTTY_MODE_MOUSE_FORMAT_UTF8)) {
        result.mouse_format = "utf8";
    } else {
        result.mouse_format = "x10";
    }
    bool shift_capture = false;
    if (ghostty_terminal_get(terminal_,
                             GHOSTTY_TERMINAL_DATA_MOUSE_SHIFT_CAPTURE,
                             &shift_capture) == GHOSTTY_SUCCESS) {
        result.mouse_shift_capture = shift_capture;
    }
    result.focus_reporting = mode_enabled(terminal_, GHOSTTY_MODE_FOCUS_EVENT);
    ghostty_terminal_get(terminal_, GHOSTTY_TERMINAL_DATA_KITTY_KEYBOARD_FLAGS,
                         &result.keyboard_flags);
    ghostty_terminal_get(terminal_, GHOSTTY_TERMINAL_DATA_CURSOR_X,
                         &result.cursor_x);
    ghostty_terminal_get(terminal_, GHOSTTY_TERMINAL_DATA_CURSOR_Y,
                         &result.cursor_y);
    ghostty_terminal_get(terminal_, GHOSTTY_TERMINAL_DATA_CURSOR_VISIBLE,
                         &result.cursor_visible);
    GhosttyTerminalModeConfig blink_mode{};
    blink_mode.mode = GHOSTTY_MODE_CURSOR_BLINKING;
    blink_mode.value = false;
    if (ghostty_terminal_get(terminal_, GHOSTTY_TERMINAL_DATA_MODE,
                             &blink_mode) == GHOSTTY_SUCCESS) {
        result.cursor_blinking = blink_mode.value;
    }
    result.title = title();
    return result;
}

bool Terminal::mouse_tracking() const {
    if (!ok()) {
        return false;
    }
    bool mouse = false;
    return ghostty_terminal_get(terminal_,
                                GHOSTTY_TERMINAL_DATA_MOUSE_TRACKING,
                                &mouse) == GHOSTTY_SUCCESS &&
           mouse;
}

bool Terminal::mouse_shift_capture() const {
    if (!ok()) {
        return false;
    }
    bool capture = false;
    return ghostty_terminal_get(
               terminal_, GHOSTTY_TERMINAL_DATA_MOUSE_SHIFT_CAPTURE,
               &capture) == GHOSTTY_SUCCESS &&
           capture;
}

bool Terminal::focus_reporting() const {
    return ok() && mode_enabled(terminal_, GHOSTTY_MODE_FOCUS_EVENT);
}

std::string Terminal::encode_mouse(const MouseInput &input,
                                   const MouseGeometry &geometry) {
    std::string out;
    if (!ok() || mouse_encoder_ == nullptr || mouse_event_ == nullptr) {
        return out;
    }
    const auto pixels = [](float value) {
        return static_cast<std::uint32_t>(
            std::max(0.0f, std::round(value)));
    };
    GhosttyMouseEncoderSize size =
        GHOSTTY_INIT_SIZED(GhosttyMouseEncoderSize);
    size.screen_width = pixels(geometry.screen_width);
    size.screen_height = pixels(geometry.screen_height);
    size.cell_width = std::max<std::uint32_t>(1, pixels(geometry.cell_width));
    size.cell_height = std::max<std::uint32_t>(1, pixels(geometry.cell_height));
    size.padding_top = pixels(geometry.origin_y);
    size.padding_bottom = pixels(geometry.padding_bottom);
    size.padding_right = pixels(geometry.padding_right);
    size.padding_left = pixels(geometry.origin_x);
    if (ghostty_mouse_encoder_set(mouse_encoder_,
                                  GHOSTTY_MOUSE_ENCODER_OPT_SIZE,
                                  &size) != GHOSTTY_SUCCESS ||
        ghostty_mouse_encoder_set_from_terminal(mouse_encoder_, terminal_) !=
            GHOSTTY_SUCCESS) {
        return out;
    }
    GhosttyMouseAction action = GHOSTTY_MOUSE_ACTION_MOTION;
    switch (input.action) {
    case MouseInput::Action::press:
        action = GHOSTTY_MOUSE_ACTION_PRESS;
        break;
    case MouseInput::Action::release:
        action = GHOSTTY_MOUSE_ACTION_RELEASE;
        break;
    case MouseInput::Action::motion:
        break;
    }
    (void)ghostty_mouse_event_set_action(mouse_event_, action);
    if (input.button == 0) {
        (void)ghostty_mouse_event_clear_button(mouse_event_);
    } else {
        const std::uint32_t button = std::min<std::uint32_t>(
            input.button,
            static_cast<std::uint32_t>(GHOSTTY_MOUSE_BUTTON_MAX_VALUE) - 1u);
        (void)ghostty_mouse_event_set_button(
            mouse_event_, static_cast<GhosttyMouseButton>(button));
    }
    (void)ghostty_mouse_event_set_mods(
        mouse_event_, static_cast<GhosttyMods>(input.mods & 0x3fu));
    (void)ghostty_mouse_event_set_position(
        mouse_event_, GhosttyMousePosition{input.x, input.y});
    std::uint8_t buffer[128];
    std::size_t written = 0;
    if (ghostty_mouse_encoder_encode(mouse_encoder_, mouse_event_, buffer,
                                     sizeof(buffer), &written) ==
            GHOSTTY_SUCCESS &&
        written != 0 && written <= sizeof(buffer)) {
        out.assign(reinterpret_cast<const char *>(buffer), written);
    }
    return out;
}

bool Terminal::send_focus(bool focused) {
    if (!focus_reporting() || !write_pty_) {
        return false;
    }
    std::uint8_t buffer[16];
    std::size_t written = 0;
    const GhosttyFocusEvent event =
        focused ? GHOSTTY_FOCUS_GAINED : GHOSTTY_FOCUS_LOST;
    if (ghostty_focus_encode(event, buffer, sizeof(buffer), &written) !=
            GHOSTTY_SUCCESS ||
        written == 0 || written > sizeof(buffer)) {
        return false;
    }
    write_pty_(std::string_view{
        reinterpret_cast<const char *>(buffer), written});
    return true;
}

void Terminal::scroll_rows(int delta_rows) {
    if (!ok() || delta_rows == 0) {
        return;
    }
    GhosttyTerminalScrollViewport behavior{};
    behavior.tag = GHOSTTY_TERMINAL_SCROLL_VIEWPORT_DELTA;
    behavior.value.delta = static_cast<intptr_t>(delta_rows);
    (void)ghostty_terminal_scroll_viewport(terminal_, behavior);
}

void Terminal::scroll_to_top() {
    if (!ok()) {
        return;
    }
    GhosttyTerminalScrollViewport behavior{};
    behavior.tag = GHOSTTY_TERMINAL_SCROLL_VIEWPORT_TOP;
    (void)ghostty_terminal_scroll_viewport(terminal_, behavior);
}

void Terminal::scroll_to_bottom() {
    if (!ok()) {
        return;
    }
    GhosttyTerminalScrollViewport behavior{};
    behavior.tag = GHOSTTY_TERMINAL_SCROLL_VIEWPORT_BOTTOM;
    (void)ghostty_terminal_scroll_viewport(terminal_, behavior);
}

void Terminal::scroll_to_row(std::uint64_t row) {
    if (!ok()) {
        return;
    }
    GhosttyTerminalScrollViewport behavior{};
    behavior.tag = GHOSTTY_TERMINAL_SCROLL_VIEWPORT_ROW;
    behavior.value.row = static_cast<std::size_t>(row);
    (void)ghostty_terminal_scroll_viewport(terminal_, behavior);
}

namespace {

bool viewport_ref(GhosttyTerminal terminal, std::uint16_t row,
                  std::uint16_t column, GhosttyGridRef &out) {
    GhosttyPoint point{};
    point.tag = GHOSTTY_POINT_TAG_VIEWPORT;
    point.value.coordinate.x = column;
    point.value.coordinate.y = row;
    return ghostty_terminal_grid_ref(terminal, point, &out) == GHOSTTY_SUCCESS;
}

} // namespace

bool Terminal::has_selection() const {
    if (!ok()) {
        return false;
    }
    GhosttySelection selection{};
    return ghostty_terminal_get(terminal_, GHOSTTY_TERMINAL_DATA_SELECTION,
                                &selection) == GHOSTTY_SUCCESS;
}

void Terminal::clear_selection() {
    if (!ok()) {
        return;
    }
    (void)ghostty_terminal_set(terminal_, GHOSTTY_TERMINAL_OPT_SELECTION,
                               nullptr);
}

bool Terminal::select_range(std::uint16_t start_row, std::uint16_t start_col,
                            std::uint16_t end_row, std::uint16_t end_col) {
    if (!ok()) {
        return false;
    }
    std::uint16_t cols = 0;
    std::uint16_t rows = 0;
    ghostty_terminal_get(terminal_, GHOSTTY_TERMINAL_DATA_COLS, &cols);
    ghostty_terminal_get(terminal_, GHOSTTY_TERMINAL_DATA_ROWS, &rows);
    if (start_row >= rows || end_row >= rows || start_col >= cols ||
        end_col >= cols) {
        return false;
    }
    GhosttyGridRef start{};
    GhosttyGridRef end{};
    if (!viewport_ref(terminal_, start_row, start_col, start) ||
        !viewport_ref(terminal_, end_row, end_col, end)) {
        return false;
    }
    GhosttySelection selection{};
    selection.start = start;
    selection.end = end;
    selection.rectangle = false;
    return ghostty_terminal_set(terminal_, GHOSTTY_TERMINAL_OPT_SELECTION,
                                &selection) == GHOSTTY_SUCCESS;
}

bool Terminal::select_word_at(std::uint16_t row, std::uint16_t column) {
    if (!ok()) {
        return false;
    }
    GhosttyGridRef reference{};
    if (!viewport_ref(terminal_, row, column, reference)) {
        return false;
    }
    GhosttyTerminalSelectWordOptions options =
        GHOSTTY_INIT_SIZED(GhosttyTerminalSelectWordOptions);
    options.ref = reference;
    GhosttySelection selection{};
    if (ghostty_terminal_select_word(terminal_, &options, &selection) !=
        GHOSTTY_SUCCESS) {
        return false;
    }
    return ghostty_terminal_set(terminal_, GHOSTTY_TERMINAL_OPT_SELECTION,
                                &selection) == GHOSTTY_SUCCESS;
}

bool Terminal::select_line_at(std::uint16_t row, std::uint16_t column) {
    if (!ok()) {
        return false;
    }
    GhosttyGridRef reference{};
    if (!viewport_ref(terminal_, row, column, reference)) {
        return false;
    }
    GhosttyTerminalSelectLineOptions options =
        GHOSTTY_INIT_SIZED(GhosttyTerminalSelectLineOptions);
    options.ref = reference;
    GhosttySelection selection{};
    if (ghostty_terminal_select_line(terminal_, &options, &selection) !=
        GHOSTTY_SUCCESS) {
        return false;
    }
    return ghostty_terminal_set(terminal_, GHOSTTY_TERMINAL_OPT_SELECTION,
                                &selection) == GHOSTTY_SUCCESS;
}

std::string Terminal::selected_text() {
    if (!ok() || formatter_ == nullptr) {
        return {};
    }
    GhosttySelection selection{};
    if (ghostty_terminal_get(terminal_, GHOSTTY_TERMINAL_DATA_SELECTION,
                             &selection) != GHOSTTY_SUCCESS) {
        (void)ghostty_formatter_set(formatter_,
                                    GHOSTTY_FORMATTER_OPT_SELECTION, nullptr);
        return {};
    }
    GhosttyFormatterFormat emit = GHOSTTY_FORMATTER_FORMAT_PLAIN;
    bool flag = true;
    (void)ghostty_formatter_set(formatter_, GHOSTTY_FORMATTER_OPT_EMIT,
                                &emit);
    (void)ghostty_formatter_set(formatter_, GHOSTTY_FORMATTER_OPT_UNWRAP,
                                &flag);
    (void)ghostty_formatter_set(formatter_, GHOSTTY_FORMATTER_OPT_TRIM, &flag);
    if (ghostty_formatter_set(formatter_, GHOSTTY_FORMATTER_OPT_SELECTION,
                              &selection) != GHOSTTY_SUCCESS) {
        return {};
    }
    std::size_t needed = 0;
    GhosttyResult result =
        ghostty_formatter_format_buf(formatter_, nullptr, 0, &needed);
    if (result == GHOSTTY_SUCCESS) {
        return {};
    }
    if (result != GHOSTTY_OUT_OF_SPACE) {
        return {};
    }
    std::vector<std::uint8_t> buffer(needed);
    std::size_t written = 0;
    if (ghostty_formatter_format_buf(formatter_, buffer.data(), buffer.size(),
                                     &written) != GHOSTTY_SUCCESS) {
        return {};
    }
    return std::string(reinterpret_cast<const char *>(buffer.data()),
                       written);
}

bool Terminal::paste(std::string_view text) {
    if (!ok() || text.empty() || !write_pty_) {
        return false;
    }
    bool bracketed = false;
    GhosttyTerminalModeConfig mode{};
    mode.mode = GHOSTTY_MODE_BRACKETED_PASTE;
    mode.value = false;
    if (ghostty_terminal_get(terminal_, GHOSTTY_TERMINAL_DATA_MODE, &mode) ==
        GHOSTTY_SUCCESS) {
        bracketed = mode.value;
    }
    std::vector<char> data(text.begin(), text.end());
    std::size_t needed = 0;
    GhosttyResult result = ghostty_paste_encode(
        data.data(), data.size(), bracketed, nullptr, 0, &needed);
    if (result == GHOSTTY_SUCCESS) {
        return true;
    }
    if (result != GHOSTTY_OUT_OF_SPACE) {
        return false;
    }
    std::vector<std::uint8_t> encoded(needed);
    std::size_t written = 0;
    result = ghostty_paste_encode(data.data(), data.size(), bracketed,
                                  encoded.data(), encoded.size(), &written);
    if (result != GHOSTTY_SUCCESS) {
        return false;
    }
    if (written > 0) {
        write_pty_(std::string_view{
            reinterpret_cast<const char *>(encoded.data()), written});
    }
    return true;
}

void Terminal::set_scrollback_bytes(std::size_t bytes) {
    if (!ok()) {
        return;
    }
    const std::size_t budget = std::max<std::size_t>(bytes, 64u * 1024u);
    (void)ghostty_terminal_set(terminal_,
                               GHOSTTY_TERMINAL_OPT_SCROLLBACK_MAX_BYTES,
                               &budget);
}

void Terminal::set_search(std::string_view query) {
    if (!ok()) {
        return;
    }
    if (search_ == nullptr) {
        if (ghostty_search_new(nullptr, &search_, terminal_) != GHOSTTY_SUCCESS ||
            search_ == nullptr) {
            search_ = nullptr;
            return;
        }
    }
    GhosttyString needle{};
    if (!query.empty()) {
        needle.ptr = reinterpret_cast<const std::uint8_t *>(query.data());
        needle.len = query.size();
    }
    if (ghostty_search_set(search_, GHOSTTY_SEARCH_OPT_NEEDLE, &needle) !=
        GHOSTTY_SUCCESS) {
        return;
    }
    if (query.empty()) {
        return;
    }
    // Catch up with terminal + scrollback, then select newest match and scroll
    // it into view automatically (GHOSTTY_SEARCH_SCROLL_IF_NEEDED default).
    (void)ghostty_search_run(search_);
    (void)ghostty_search_select_next(search_);
}

void Terminal::clear_search() {
    if (search_ == nullptr) {
        return;
    }
    (void)ghostty_search_set(search_, GHOSTTY_SEARCH_OPT_NEEDLE, nullptr);
}

void Terminal::search_next() {
    if (search_ == nullptr) {
        return;
    }
    (void)ghostty_search_select_next(search_);
}

void Terminal::search_prev() {
    if (search_ == nullptr) {
        return;
    }
    (void)ghostty_search_select_prev(search_);
}

bool Terminal::search_active() const {
    if (search_ == nullptr) {
        return false;
    }
    GhosttyString needle{};
    return ghostty_search_get(search_, GHOSTTY_SEARCH_DATA_NEEDLE, &needle) ==
               GHOSTTY_SUCCESS &&
           needle.len > 0;
}

Terminal::SearchSummary Terminal::search_summary() {
    SearchSummary out{};
    if (search_ == nullptr) {
        return out;
    }
    std::size_t total = 0;
    if (ghostty_search_get(search_, GHOSTTY_SEARCH_DATA_TOTAL_MATCHES, &total) ==
        GHOSTTY_SUCCESS) {
        out.total = total;
    }
    std::size_t idx = 0;
    if (ghostty_search_get(search_, GHOSTTY_SEARCH_DATA_SELECTED_INDEX, &idx) ==
        GHOSTTY_SUCCESS) {
        out.selected = idx;
    }
    return out;
}

std::vector<Terminal::SearchHighlight> Terminal::search_highlights() {
    std::vector<SearchHighlight> out;
    if (!ok() || search_ == nullptr || !search_active()) {
        return out;
    }
    std::uint16_t cols = 0, rows = 0;
    ghostty_terminal_get(terminal_, GHOSTTY_TERMINAL_DATA_COLS, &cols);
    ghostty_terminal_get(terminal_, GHOSTTY_TERMINAL_DATA_ROWS, &rows);

    const auto to_highlight = [&](const GhosttySelection &sel, bool is_sel,
                                  std::vector<SearchHighlight> &dst) {
        GhosttyPointCoordinate a{}, b{};
        if (ghostty_terminal_point_from_grid_ref(terminal_, &sel.start,
                                                GHOSTTY_POINT_TAG_VIEWPORT, &a) !=
                GHOSTTY_SUCCESS ||
            ghostty_terminal_point_from_grid_ref(terminal_, &sel.end,
                                                GHOSTTY_POINT_TAG_VIEWPORT, &b) !=
                GHOSTTY_SUCCESS) {
            return;
        }
        if (a.y >= rows || b.y >= rows || a.y != b.y) {
            return; // Single-line matches cover typical find-bar needs
        }
        const std::uint16_t c0 = std::min(a.x, b.x);
        const std::uint16_t c1 = std::max(a.x, b.x);
        if (c0 >= cols || c1 < c0) {
            return;
        }
        SearchHighlight h{};
        h.row = static_cast<std::uint16_t>(a.y);
        h.start_col = c0;
        h.end_col = std::min<std::uint16_t>(c1, cols - 1);
        h.selected = is_sel;
        dst.push_back(h);
    };

    GhosttySelectionBuffer buf{};
    buf.ptr = nullptr;
    buf.cap = 0;
    const GhosttyResult q =
        ghostty_search_get(search_, GHOSTTY_SEARCH_DATA_VIEWPORT_MATCHES, &buf);
    if ((q == GHOSTTY_SUCCESS || q == GHOSTTY_OUT_OF_SPACE) && buf.len > 0) {
        std::vector<GhosttySelection> items(buf.len);
        GhosttySelectionBuffer fill{};
        fill.ptr = items.data();
        fill.cap = items.size();
        if (ghostty_search_get(search_, GHOSTTY_SEARCH_DATA_VIEWPORT_MATCHES,
                               &fill) == GHOSTTY_SUCCESS) {
            out.reserve(fill.len + 1);
            for (std::size_t i = 0; i < fill.len; ++i) {
                to_highlight(items[i], false, out);
            }
        }
    }
    // Draw the currently selected match on top marked selected.
    GhosttySelection selected{};
    if (ghostty_search_get(search_, GHOSTTY_SEARCH_DATA_SELECTED_MATCH,
                           &selected) == GHOSTTY_SUCCESS) {
        to_highlight(selected, true, out);
    }
    return out;
}

} // namespace litty

