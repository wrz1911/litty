#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <ghostty/vt.h>

#include "theme.hpp"

namespace litty {

// One rendered cluster with its fully resolved colors. The renderer does not
// interpret terminal styling; everything here is ready to draw.
struct CellStyle {
    Rgb fg{};
    Rgb bg{};
    Rgb underline_color{};
    bool bold = false;
    bool italic = false;
    bool invisible = false;
    bool strikethrough = false;
    bool overline = false;
    std::uint8_t underline = 0; // 0 none, otherwise GhosttySgrUnderline 1..5
};

struct Cell {
    std::string text; // UTF-8 grapheme cluster
    std::uint16_t column = 0;
    std::uint16_t span = 1; // cells covered (2 for a wide cluster)
    CellStyle style{};
};

struct Cursor {
    bool visible = false;
    bool in_viewport = false;
    bool blinking = false;
    bool wide_tail = false;
    std::uint16_t column = 0;
    std::uint16_t row = 0;
    std::uint8_t style = 1; // GhosttyCursorStyle: bar 0, block 1, underline 2, hollow 3
};

// One row-local inclusive selected cell range (render state selection).
struct SelectionRange {
    std::uint16_t start = 0;
    std::uint16_t end = 0;
};

struct Snapshot {
    std::uint16_t cols = 0;
    std::uint16_t rows = 0;
    Rgb background{};
    Rgb foreground{};
    Rgb cursor_color{};
    Cursor cursor{};
    // Per viewport row, only the cells that carry text or a non-default
    // background, ordered by column. Empty space stays out of the draw list.
    std::vector<std::vector<Cell>> lines{};
    // Per viewport row, row-local inclusive selected cell ranges.
    std::vector<std::vector<SelectionRange>> selections{};
};

struct KeyInput {
    std::uint32_t keysym = 0; // XKB keysym
    std::uint32_t mods = 0;   // libliui / ghostty modifier bits
    bool pressed = false;
    bool repeat = false;
    // Printable text the key produced, if any. Control characters are
    // omitted; the terminal reconstructs their unmodified character for
    // Ctrl combinations.
    std::string_view text{};
};

// Per-frame pointer-to-cell context for Ghostty's mouse encoder. All values
// are window-content logical pixels; cell dimensions must be non-zero.
struct MouseGeometry {
    float screen_width = 1.0f;
    float screen_height = 1.0f;
    float cell_width = 1.0f;
    float cell_height = 1.0f;
    float origin_x = 0.0f;
    float origin_y = 0.0f;
    float padding_right = 0.0f;
    float padding_bottom = 0.0f;
};

// One normalized pointer event. Button: 0 none, 1 left, 2 right, 3 middle,
// 4 wheel up, 5 wheel down. Button and mods use libghostty-vt's values.
struct MouseInput {
    enum class Action : std::uint8_t { press, release, motion };
    Action action = Action::motion;
    std::uint32_t button = 0;
    std::uint32_t mods = 0;
    float x = 0.0f;
    float y = 0.0f;
};

// A read-only view of terminal state for observation (LAP status command and
// scroll-position reporting). Scroll offsets use the scrollbar row space.
struct TerminalStatus {
    std::uint16_t cols = 0;
    std::uint16_t rows = 0;
    std::uint64_t total_rows = 0;
    std::uint64_t scrollback_rows = 0;
    std::uint64_t scrollbar_total = 0;
    std::uint64_t scrollbar_offset = 0;
    std::uint64_t scrollbar_len = 0;
    bool alternate_screen = false;
    bool mouse_tracking = false;
    std::string mouse_mode = "none";   // none|x10|normal|button|any
    std::string mouse_format = "x10";  // x10|utf8|sgr|urxvt|sgr_pixels
    bool mouse_shift_capture = false;  // XTSHIFTESCAPE (CSI > Ps s)
    bool focus_reporting = false;      // DEC mode 1004
    std::uint8_t keyboard_flags = 0;
    std::uint16_t cursor_x = 0;
    std::uint16_t cursor_y = 0;
    bool cursor_visible = false;
    bool cursor_blinking = false;
    std::string title{};
};

// Owns the libghostty-vt terminal state machine, the render-state snapshot
// handles, and the key encoder. It performs no I/O; the application connects
// the write-back callback and feeds PTY bytes to write().
class Terminal {
public:
    Terminal(std::uint16_t cols, std::uint16_t rows, const Theme &theme);
    ~Terminal();
    Terminal(const Terminal &) = delete;
    Terminal &operator=(const Terminal &) = delete;

    [[nodiscard]] bool ok() const noexcept;

    // Re-applies foreground/background/cursor/palette after the theme changes;
    // existing cells and scrollback are kept. Metrics must stay unchanged.
    void set_theme(const Theme &theme);

    void write(std::string_view data);
    void resize(std::uint16_t cols, std::uint16_t rows,
                std::uint32_t cell_width_px, std::uint32_t cell_height_px);
    [[nodiscard]] std::string title() const;
    [[nodiscard]] Snapshot snapshot();
    [[nodiscard]] std::vector<std::uint8_t> encode_key(const KeyInput &input);
    [[nodiscard]] TerminalStatus status() const;
    [[nodiscard]] bool mouse_tracking() const;
    [[nodiscard]] bool mouse_shift_capture() const;
    [[nodiscard]] bool focus_reporting() const;
    // Encode one mouse event for the PTY from the terminal's current tracking
    // mode and output format. Empty when the mode does not report it.
    [[nodiscard]] std::string encode_mouse(const MouseInput &input,
                                           const MouseGeometry &geometry);
    // Send focus gained/lost when DEC mode 1004 is enabled and the write-back
    // callback is set. Returns true when bytes were handed to the callback.
    bool send_focus(bool focused);

    // Scroll the viewport through scrollback. Negative rows reveal older
    // content (up); positive rows move toward the active area (down).
    void scroll_rows(int delta_rows);
    void scroll_to_top();
    void scroll_to_bottom();
    void scroll_to_row(std::uint64_t row);

    // Selection in viewport cell coordinates, inclusive at both ends.
    [[nodiscard]] bool has_selection() const;
    void clear_selection();
    [[nodiscard]] bool select_range(std::uint16_t start_row,
                                    std::uint16_t start_col,
                                    std::uint16_t end_row,
                                    std::uint16_t end_col);
    [[nodiscard]] bool select_word_at(std::uint16_t row, std::uint16_t column);
    [[nodiscard]] bool select_line_at(std::uint16_t row, std::uint16_t column);
    // Plain text of the active selection, in Ghostty's clipboard form.
    [[nodiscard]] std::string selected_text();
    // Encode pasted text per the terminal's bracketed-paste mode and send it
    // through the write-back callback (unsafe control bytes are stripped).
    [[nodiscard]] bool paste(std::string_view text);

    // Native scrollback search backed by libghostty-vt ghostty_search_*.
    struct SearchSummary {
        std::size_t total = 0;
        std::optional<std::size_t> selected; // newest-first index (0 = newest)
    };
    struct SearchHighlight {
        std::uint16_t row = 0;
        std::uint16_t start_col = 0;
        std::uint16_t end_col = 0; // inclusive
        bool selected = false;
    };
    void set_search(std::string_view query);
    void clear_search();
    // Live scrollback byte budget (rounded up to whole pages internally).
    void set_scrollback_bytes(std::size_t bytes);
    void search_next();
    void search_prev();
    [[nodiscard]] bool search_active() const;
    [[nodiscard]] SearchSummary search_summary();
    [[nodiscard]] std::vector<SearchHighlight> search_highlights();

    // Bytes the terminal wants to send back to the PTY (DA/DSR replies,
    // in-band size reports, ...). Called synchronously during write().
    void set_write_pty(std::function<void(std::string_view)> callback);

private:
    static void write_pty_callback(GhosttyTerminal terminal, void *userdata,
                                   const std::uint8_t *data, std::size_t len);
    void apply_theme_colors();

    GhosttySearch search_ = nullptr;
    GhosttyTerminal terminal_ = nullptr;
    GhosttyRenderState render_state_ = nullptr;
    GhosttyRenderStateRowIterator row_iterator_ = nullptr;
    GhosttyRenderStateRowCells row_cells_ = nullptr;
    GhosttyKeyEncoder encoder_ = nullptr;
    GhosttyKeyEvent key_event_ = nullptr;
    GhosttyMouseEncoder mouse_encoder_ = nullptr;
    GhosttyMouseEvent mouse_event_ = nullptr;
    GhosttyFormatter formatter_ = nullptr;
    Theme theme_{};
    std::function<void(std::string_view)> write_pty_{};
    std::vector<std::uint8_t> text_buffer_{};
};

} // namespace litty
