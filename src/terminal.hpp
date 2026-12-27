#pragma once

#include <cstdint>
#include <functional>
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

    void write(std::string_view data);
    void resize(std::uint16_t cols, std::uint16_t rows,
                std::uint32_t cell_width_px, std::uint32_t cell_height_px);
    [[nodiscard]] std::string title() const;
    [[nodiscard]] Snapshot snapshot();
    [[nodiscard]] std::vector<std::uint8_t> encode_key(const KeyInput &input);

    // Bytes the terminal wants to send back to the PTY (DA/DSR replies,
    // in-band size reports, ...). Called synchronously during write().
    void set_write_pty(std::function<void(std::string_view)> callback);

private:
    static void write_pty_callback(GhosttyTerminal terminal, void *userdata,
                                   const std::uint8_t *data, std::size_t len);

    GhosttyTerminal terminal_ = nullptr;
    GhosttyRenderState render_state_ = nullptr;
    GhosttyRenderStateRowIterator row_iterator_ = nullptr;
    GhosttyRenderStateRowCells row_cells_ = nullptr;
    GhosttyKeyEncoder encoder_ = nullptr;
    GhosttyKeyEvent key_event_ = nullptr;
    Theme theme_{};
    std::function<void(std::string_view)> write_pty_{};
    std::vector<std::uint8_t> text_buffer_{};
};

} // namespace litty
