#include "app.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <sys/types.h>
#include <unistd.h>
#include <utility>
#include <vector>

#include <libliui/core/application.hpp>
#include <libliui/core/canvas.hpp>
#include <libliui/core/font.h>
#include <libliui/core/input.hpp>
#include <libliui/core/text_layout.hpp>
#include <libliui/core/window.hpp>
#include <libliui/unix/unix.hpp>

#include <xkbcommon/xkbcommon-keysyms.h>

#include "keys.hpp"
#include "lap.hpp"
#include "terminal.hpp"
#include "theme.hpp"

extern "C" char **environ;

namespace litty {
namespace {

using libliui::core::Application;
using libliui::core::Backend;
using libliui::core::Canvas;
using libliui::core::Color;
using libliui::core::DecorationMode;
using libliui::core::EventFlag;
using libliui::core::EventSource;
using libliui::core::KeyEvent;
using libliui::core::PasteEvent;
using libliui::core::PointerEvent;
using libliui::core::Rect;
using libliui::core::TextInputEvent;
using libliui::core::TextInputState;
using libliui::core::TextStyle;
using libliui::core::Window;
using libliui::core::WindowState;
using libliui::native::PtySession;
using libliui::native::PtySessionOptions;

Color to_color(const Rgb &color, float alpha = 1.0f) noexcept {
    return Color{static_cast<float>(color.r) / 255.0f,
                 static_cast<float>(color.g) / 255.0f,
                 static_cast<float>(color.b) / 255.0f, alpha};
}

// The child inherits our environment, minus what litty owns itself, so that
// programs inside the terminal see the capabilities litty actually has.
std::vector<std::string> child_environment() {
    std::vector<std::string> env;
    for (char **item = environ; item != nullptr && *item != nullptr; ++item) {
        std::string entry{*item};
        const std::size_t equals = entry.find('=');
        const std::string_view name = equals == std::string::npos
                                          ? std::string_view{entry}
                                          : std::string_view{entry}.substr(0, equals);
        if (name == "TERM" || name == "COLORTERM" || name == "TERM_PROGRAM" ||
            name == "TERM_PROGRAM_VERSION") {
            continue;
        }
        env.push_back(std::move(entry));
    }
    env.emplace_back("TERM=xterm-256color");
    env.emplace_back("COLORTERM=truecolor");
    env.emplace_back("TERM_PROGRAM=litty");
    env.emplace_back("TERM_PROGRAM_VERSION=0.1.0");
    return env;
}

class LittyApp {
public:
    int run(const Options &options);

private:
    void on_frame(Canvas &canvas);
    void on_key(const KeyEvent &event);
    void on_pointer(const PointerEvent &event);
    void on_paste(const PasteEvent &event);
    void on_text_input(const TextInputEvent &event);
    void on_blink_timer();
    void draw_chrome(Canvas &canvas);
    [[nodiscard]] float window_corner_radius() const;
    [[nodiscard]] bool bottom_bar_visible() const;
    void start_fast_lap_timer();
    static void fast_lap_stop_task(void *userdata);
    void copy_selection();
    void request_paste();
    [[nodiscard]] std::optional<std::pair<std::uint16_t, std::uint16_t>>
    cell_at(float x, float y) const;
    void scroll_rows(int delta_rows);
    void apply_scroll(const LapScrollCommand &command);
    void apply_selection(const LapSelectionCommand &command);
    void on_pty_event(EventFlag flags);
    void on_write_timer();
    void drain_pty();
    void update_title();
    void render(Canvas &canvas, const Snapshot &snap);
    void start_shell(std::uint16_t cols, std::uint16_t rows);
    void handle_shell_exit();
    void queue_pty_write(std::string_view bytes);
    void flush_pty();
    void start_write_timer();
    void schedule_write_timer_stop();
    void request_exit(int exit_code);
    void fail(const char *message);
    [[nodiscard]] std::uint32_t cell_width_px() const;
    [[nodiscard]] std::uint32_t cell_height_px() const;

    static void timer_stop_task(void *userdata) {
        auto *self = static_cast<LittyApp *>(userdata);
        if (self == nullptr) {
            return;
        }
        self->write_timer_stop_posted_ = false;
        if (self->write_buffer_.empty() && self->write_timer_) {
            // Runs from a posted task, never from the timer's own callback, so
            // destroying the event source here cannot free its own stack.
            self->write_timer_.reset();
        }
    }

    Theme theme_ = default_theme();
    std::unique_ptr<Application> app_;
    std::unique_ptr<Window> window_;
    std::unique_ptr<Lap> lap_;
    std::optional<EventSource> lap_timer_;
    std::optional<EventSource> blink_timer_;
    bool focused_ = false;
    bool cursor_blinking_ = false;
    bool blink_phase_ = true;
    std::unique_ptr<Terminal> terminal_;
    std::optional<PtySession> pty_;
    std::optional<EventSource> pty_watch_;
    std::optional<EventSource> write_timer_;
    std::string write_buffer_;
    std::size_t write_offset_ = 0;
    bool write_timer_stop_posted_ = false;
    bool stop_requested_ = false;
    bool shell_gone_ = false;
    bool frame_failed_ = false;
    int exit_code_ = 0;
    std::uint16_t cols_ = 0;
    std::uint16_t rows_ = 0;
    float cell_width_ = 0.0f;
    float cell_height_ = 0.0f;
    float origin_x_ = 0.0f;
    float origin_y_ = 0.0f;
    float scale_ = 1.0f;
    float scroll_accum_ = 0.0f;
    float mouse_scroll_accum_ = 0.0f;
    std::uint32_t mouse_button_ = 0;
    float window_width_ = 0.0f;
    float window_height_ = 0.0f;
    bool selecting_ = false;
    std::uint16_t select_anchor_row_ = 0;
    std::uint16_t select_anchor_col_ = 0;
    std::string preedit_;
    std::int32_t preedit_cursor_ = -1;
    std::string last_title_;
    bool maximized_ = false;
    bool fullscreen_ = false;
    bool tiled_ = false;
    float applied_blur_radius_ = -1.0f;
    std::string agent_status_;
    bool agent_bar_visible_ = false;
    std::optional<EventSource> fast_lap_timer_;
    bool fast_lap_stop_posted_ = false;
    std::optional<PendingAuthorization> pending_authorization_;
};

std::uint32_t LittyApp::cell_width_px() const {
    return static_cast<std::uint32_t>(
        std::max(1.0f, std::round(cell_width_ * scale_)));
}

std::uint32_t LittyApp::cell_height_px() const {
    return static_cast<std::uint32_t>(
        std::max(1.0f, std::round(cell_height_ * scale_)));
}

void LittyApp::fail(const char *message) {
    if (frame_failed_) {
        return;
    }
    frame_failed_ = true;
    std::fprintf(stderr, "litty: %s\n", message);
    request_exit(1);
}

void LittyApp::request_exit(int exit_code) {
    if (stop_requested_) {
        return;
    }
    stop_requested_ = true;
    exit_code_ = exit_code;
    if (app_) {
        (void)app_->stop();
    }
}

void LittyApp::on_frame(Canvas &canvas) {
    if (frame_failed_) {
        return;
    }
    const auto size = canvas.size();
    if (!size) {
        return;
    }
    window_width_ = size->width;
    window_height_ = size->height;
    if (window_) {
        // Keep the compositor blur region on the same rounded rectangle the
        // application draws (12 px unless maximized/tiled/fullscreen/opaque).
        const float blur_radius = window_corner_radius();
        if (blur_radius != applied_blur_radius_) {
            (void)window_->set_background_blur_radius(blur_radius);
            applied_blur_radius_ = blur_radius;
        }
    }
    // Soft CSD shadow drawn in the surface margin around the rounded window.
    if (!maximized_ && !fullscreen_ && !tiled_) {
        (void)canvas.draw_shadow_cutout(
            Rect{0.0f, 0.0f, window_width_, window_height_},
            Color{0.0f, 0.0f, 0.0f, theme_.shadow_alpha},
            window_corner_radius(), theme_.shadow_blur);
    }
    // Transparent background only when the compositor actually provides
    // background blur; without blur the window stays visually opaque.
    const bool translucent = window_ && window_->background_blur_active();
    const float background_alpha =
        translucent ? theme_.background_alpha : 1.0f;
    if (!canvas.fill_rect(
            Rect{0.0f, 0.0f, size->width, size->height},
            to_color(theme_.background, background_alpha),
            translucent ? window_corner_radius() : 0.0f)) {
        fail("could not fill the window background");
        return;
    }

    TextStyle base{};
    base.size = theme_.font_size;
    base.color = to_color(theme_.foreground);
    base.line_height = theme_.line_height;
    const auto metrics = canvas.text_metrics(base);
    const auto advance = canvas.measure_text("M", base);
    if (!metrics || !advance) {
        fail("the default font could not be measured");
        return;
    }
    if (*advance <= 0.0f || metrics->line_height <= 0.0f) {
        fail("the default font has no usable metrics");
        return;
    }
    cell_width_ = *advance;
    cell_height_ = metrics->line_height;
    scale_ = size->scale > 0.0f ? size->scale : 1.0f;

    const float usable_w =
        std::max(0.0f, size->width - 2.0f * theme_.padding);
    const float usable_h =
        std::max(0.0f, size->height - theme_.top_bar_height -
                           (bottom_bar_visible() ? theme_.bottom_bar_height
                                                 : 0.0f) -
                           2.0f * theme_.padding);
    const int cols = std::clamp(
        static_cast<int>(std::floor(usable_w / cell_width_)), 1, 4096);
    const int rows = std::clamp(
        static_cast<int>(std::floor(usable_h / cell_height_)), 1, 4096);
    const auto new_cols = static_cast<std::uint16_t>(cols);
    const auto new_rows = static_cast<std::uint16_t>(rows);
    // Centre the grid horizontally; the vertical anchor stays at the top.
    origin_x_ =
        std::floor(theme_.padding + (usable_w - cols * cell_width_) * 0.5f);
    origin_y_ = std::floor(theme_.top_bar_height + theme_.padding);

    if (terminal_ == nullptr) {
        cols_ = new_cols;
        rows_ = new_rows;
        terminal_ = std::make_unique<Terminal>(cols_, rows_, theme_);
        if (!terminal_->ok()) {
            fail("libghostty-vt initialization failed");
            return;
        }
        terminal_->set_write_pty(
            [this](std::string_view bytes) { queue_pty_write(bytes); });
        terminal_->resize(cols_, rows_, cell_width_px(), cell_height_px());
        start_shell(cols_, rows_);
    } else if (new_cols != cols_ || new_rows != rows_) {
        cols_ = new_cols;
        rows_ = new_rows;
        terminal_->resize(cols_, rows_, cell_width_px(), cell_height_px());
        if (pty_) {
            (void)pty_->resize(rows_, cols_);
        }
    } else {
        // Pixel metrics can change on a fractional-scale change even when the
        // grid shape does not.
        terminal_->resize(cols_, rows_, cell_width_px(), cell_height_px());
    }

    const Snapshot snap = terminal_->snapshot();
    cursor_blinking_ = snap.cursor.blinking;
    if (!cursor_blinking_) {
        blink_phase_ = true;
    }
    // Keep the IME caret rectangle on the terminal cursor cell.
    if (window_) {
        const std::uint16_t cursor_column =
            cols_ > 0 && snap.cursor.column >= cols_ ? cols_ - 1
                                                     : snap.cursor.column;
        const std::uint16_t cursor_row =
            rows_ > 0 && snap.cursor.row >= rows_ ? rows_ - 1
                                                  : snap.cursor.row;
        TextInputState state{};
        state.enabled = true;
        state.x = static_cast<std::int32_t>(
            std::lround(origin_x_ + cursor_column * cell_width_));
        state.y = static_cast<std::int32_t>(
            std::lround(origin_y_ + cursor_row * cell_height_));
        state.w = static_cast<std::int32_t>(std::lround(
            cell_width_ * (snap.cursor.wide_tail ? 2.0f : 1.0f)));
        state.h = static_cast<std::int32_t>(std::lround(cell_height_));
        (void)window_->set_text_input(state);
    }
    update_title();
    render(canvas, snap);
    draw_chrome(canvas);
    if (lap_ && lap_->active()) {
        LapGeometry geometry{};
        geometry.origin_x = origin_x_;
        geometry.origin_y = origin_y_;
        geometry.cell_width = cell_width_;
        geometry.cell_height = cell_height_;
        geometry.window_width = size->width;
        geometry.window_height = size->height;
        geometry.cols = cols_;
        geometry.rows = rows_;
        lap_->publish(snap, geometry, last_title_, focused_);
    }
    if (lap_) {
        lap_->capture_if_requested();
    }
}

void LittyApp::on_key(const KeyEvent &event) {
    if (pending_authorization_) {
        if (event.pressed) {
            if (event.keysym == XKB_KEY_Return ||
                event.keysym == XKB_KEY_KP_Enter) {
                if (lap_) {
                    (void)lap_->decide_authorization(true);
                }
            } else if (event.keysym == XKB_KEY_Escape) {
                if (lap_) {
                    (void)lap_->decide_authorization(false);
                }
            }
        }
        return;
    }
    if (terminal_ == nullptr) {
        return;
    }
    if (event.pressed && cursor_blinking_) {
        blink_phase_ = true;
        if (window_) {
            (void)window_->request_frame();
        }
    }
    const bool shift = (event.mods & libliui::core::modifier_shift) != 0;
    const bool ctrl = (event.mods & libliui::core::modifier_ctrl) != 0;
    const bool alt = (event.mods & libliui::core::modifier_alt) != 0;
    const bool super = (event.mods & libliui::core::modifier_super) != 0;
    // Terminal copy/paste shortcuts.
    if (event.pressed && ctrl && shift && !alt && !super) {
        if (event.keysym == XKB_KEY_C || event.keysym == XKB_KEY_c) {
            copy_selection();
            return;
        }
        if (event.keysym == XKB_KEY_V || event.keysym == XKB_KEY_v) {
            request_paste();
            return;
        }
    }
    // Scrollback keys follow the common terminal convention:
    // Shift+PageUp/PageDown scroll the viewport instead of reaching the shell.
    if (event.pressed && shift && !ctrl &&
        (event.keysym == XKB_KEY_Prior || event.keysym == XKB_KEY_Next)) {
        const int page = std::max(1, static_cast<int>(rows_) - 1);
        scroll_rows(event.keysym == XKB_KEY_Prior ? -page : page);
        return;
    }
    if (event.pressed && terminal_->has_selection()) {
        terminal_->clear_selection();
        if (window_) {
            (void)window_->request_frame();
        }
    }
    const auto bytes = terminal_->encode_key(KeyInput{
        .keysym = event.keysym,
        .mods = event.mods,
        .pressed = event.pressed,
        .repeat = event.repeat,
        .text = event.text,
    });
    if (!bytes.empty()) {
        queue_pty_write(std::string_view{
            reinterpret_cast<const char *>(bytes.data()), bytes.size()});
    }
}

void LittyApp::scroll_rows(int delta_rows) {
    if (terminal_ == nullptr || delta_rows == 0) {
        return;
    }
    terminal_->scroll_rows(delta_rows);
    if (window_) {
        (void)window_->request_frame();
    }
}

void LittyApp::apply_scroll(const LapScrollCommand &command) {
    if (terminal_ == nullptr) {
        return;
    }
    switch (command.kind) {
    case LapScrollKind::delta:
        terminal_->scroll_rows(command.delta);
        break;
    case LapScrollKind::top:
        terminal_->scroll_to_top();
        break;
    case LapScrollKind::bottom:
        terminal_->scroll_to_bottom();
        break;
    case LapScrollKind::row:
        terminal_->scroll_to_row(command.row);
        break;
    }
    if (window_) {
        (void)window_->request_frame();
    }
}

void LittyApp::apply_selection(const LapSelectionCommand &command) {
    if (terminal_ == nullptr) {
        return;
    }
    if (command.clear) {
        terminal_->clear_selection();
    } else {
        (void)terminal_->select_range(command.start_row, command.start_col,
                                      command.end_row, command.end_col);
    }
    if (window_) {
        (void)window_->request_frame();
    }
}

void LittyApp::on_pointer(const PointerEvent &event) {
    if (terminal_ == nullptr) {
        return;
    }
    if (window_) {
        const bool press =
            event.type == libliui::core::PointerEventType::press;
        const bool left =
            event.button == libliui::core::PointerButton::left;
        if (press) {
            const float control = theme_.control_width;
            const float close_x = window_width_ - control;
            const float maximize_x = close_x - control;
            const float minimize_x = maximize_x - control;
            if (left && event.y >= 0.0f &&
                event.y < theme_.top_bar_height) {
                if (event.x >= close_x) {
                    request_exit(0);
                    return;
                }
                if (event.x >= maximize_x) {
                    (void)window_->toggle_maximize();
                    return;
                }
                if (event.x >= minimize_x) {
                    (void)window_->minimize();
                    return;
                }
            }
            if (left && !maximized_ && !fullscreen_ && !tiled_) {
                std::uint32_t edges = 0;
                if (event.x <= 6.0f) {
                    edges |= LIBLIUI_CORE_WINDOW_RESIZE_EDGE_LEFT;
                }
                if (event.x >= window_width_ - 6.0f) {
                    edges |= LIBLIUI_CORE_WINDOW_RESIZE_EDGE_RIGHT;
                }
                if (event.y <= 6.0f) {
                    edges |= LIBLIUI_CORE_WINDOW_RESIZE_EDGE_TOP;
                }
                if (event.y >= window_height_ - 6.0f) {
                    edges |= LIBLIUI_CORE_WINDOW_RESIZE_EDGE_BOTTOM;
                }
                if (edges != 0) {
                    (void)window_->resize(edges);
                    return;
                }
            }
            if (left && event.y >= 0.0f &&
                event.y < theme_.top_bar_height) {
                if (event.click_count >= 2) {
                    (void)window_->toggle_maximize();
                } else {
                    (void)window_->move();
                }
                return;
            }
        }
        // The chrome bars belong to the window, not to the terminal grid;
        // wheel events there must not scroll the terminal.
        const float bottom_top =
            window_height_ -
            (bottom_bar_visible() ? theme_.bottom_bar_height : 0.0f);
        if (event.y < theme_.top_bar_height || event.y >= bottom_top) {
            return;
        }
        // Pointer events in the shadow/resize margin (negative or beyond
        // content size) belong to the window chrome, not the terminal.
        if (event.x < 0.0f || event.y < 0.0f ||
            event.x >= window_width_ || event.y >= window_height_) {
            return;
        }
    }
    if (pending_authorization_) {
        return;
    }
    const bool tracking = terminal_->mouse_tracking();
    if (!tracking) {
        mouse_button_ = 0;
    }
    const bool shift_held =
        (event.mods & libliui::core::modifier_shift) != 0;
    if (tracking && (terminal_->mouse_shift_capture() || !shift_held)) {
        // The program asked for mouse reporting (DECSET 1000/1002/1003).
        // Shift keeps the local selection behavior unless XTSHIFTESCAPE
        // (CSI > Ps s) captured it.
        MouseGeometry geometry{};
        geometry.screen_width = window_width_;
        geometry.screen_height = window_height_;
        geometry.cell_width = cell_width_;
        geometry.cell_height = cell_height_;
        geometry.origin_x = origin_x_;
        geometry.origin_y = origin_y_;
        geometry.padding_right =
            std::max(0.0f,
                     window_width_ - origin_x_ - cols_ * cell_width_);
        geometry.padding_bottom =
            std::max(0.0f,
                     window_height_ - origin_y_ - rows_ * cell_height_);
        const auto send_wheel = [&](int steps) {
            if (steps == 0) {
                return;
            }
            const std::uint32_t button = steps < 0 ? 4u : 5u;
            const int count = std::abs(steps);
            for (int i = 0; i < count; ++i) {
                MouseInput input{};
                input.action = MouseInput::Action::press;
                input.button = button;
                input.mods = event.mods & 0x0fu;
                input.x = event.x;
                input.y = event.y;
                const std::string bytes =
                    terminal_->encode_mouse(input, geometry);
                if (!bytes.empty()) {
                    queue_pty_write(bytes);
                }
            }
        };
        if (event.type == libliui::core::PointerEventType::scroll) {
            if (event.wheel) {
                const int steps = event.scroll_y < 0.0f
                                      ? -1
                                      : event.scroll_y > 0.0f ? 1 : 0;
                send_wheel(steps);
                return;
            }
            mouse_scroll_accum_ += event.scroll_y;
            const int steps =
                static_cast<int>(mouse_scroll_accum_ / 48.0f);
            if (steps != 0) {
                mouse_scroll_accum_ -= static_cast<float>(steps) * 48.0f;
                send_wheel(steps);
            }
            return;
        }
        const auto mapped_button = [](libliui::core::PointerButton button) {
            switch (button) {
            case libliui::core::PointerButton::left:
                return std::uint32_t{1};
            case libliui::core::PointerButton::right:
                return std::uint32_t{2};
            case libliui::core::PointerButton::middle:
                return std::uint32_t{3};
            default:
                return std::uint32_t{0};
            }
        };
        MouseInput input{};
        input.mods = event.mods & 0x0fu;
        input.x = event.x;
        input.y = event.y;
        if (event.type == libliui::core::PointerEventType::press) {
            input.action = MouseInput::Action::press;
            input.button = mapped_button(event.button);
            if (input.button == 0) {
                return;
            }
            if (!cell_at(event.x, event.y)) {
                return;
            }
            mouse_button_ = input.button;
        } else if (event.type == libliui::core::PointerEventType::release) {
            input.action = MouseInput::Action::release;
            input.button = mapped_button(event.button);
            if (input.button == 0 || !cell_at(event.x, event.y)) {
                return;
            }
            if (mouse_button_ == input.button) {
                mouse_button_ = 0;
            }
        } else if (event.type == libliui::core::PointerEventType::move) {
            input.action = MouseInput::Action::motion;
            input.button = mouse_button_;
            if (!cell_at(event.x, event.y)) {
                return;
            }
        } else {
            return;
        }
        const std::string bytes = terminal_->encode_mouse(input, geometry);
        if (!bytes.empty()) {
            queue_pty_write(bytes);
        }
        return;
    }
    if (event.type == libliui::core::PointerEventType::scroll) {
        // libliui reports a wheel notch as 48 logical pixels; 16 pixels per
        // row makes one notch scroll three rows, and fractional touchpad
        // deltas accumulate. Positive scroll_y is downward (newer content),
        // the same sign as the ghostty viewport delta.
        scroll_accum_ += event.scroll_y;
        const int rows = static_cast<int>(scroll_accum_ / 16.0f);
        if (rows == 0) {
            return;
        }
        scroll_accum_ -= static_cast<float>(rows * 16);
        scroll_rows(rows);
        return;
    }
    const auto cell = cell_at(event.x, event.y);
    if (!cell) {
        return;
    }
    const std::uint16_t row = cell->first;
    const std::uint16_t column = cell->second;
    if (event.type == libliui::core::PointerEventType::press &&
        event.button == libliui::core::PointerButton::left) {
        if (event.click_count >= 3) {
            selecting_ = false;
            (void)terminal_->select_line_at(row, column);
        } else if (event.click_count == 2) {
            selecting_ = false;
            (void)terminal_->select_word_at(row, column);
        } else {
            selecting_ = true;
            select_anchor_row_ = row;
            select_anchor_col_ = column;
            (void)terminal_->select_range(row, column, row, column);
        }
        if (window_) {
            (void)window_->request_frame();
        }
    } else if (event.type == libliui::core::PointerEventType::move) {
        if (selecting_) {
            (void)terminal_->select_range(select_anchor_row_,
                                          select_anchor_col_, row, column);
            if (window_) {
                (void)window_->request_frame();
            }
        }
    } else if (event.type == libliui::core::PointerEventType::release &&
               event.button == libliui::core::PointerButton::left &&
               selecting_) {
        selecting_ = false;
        if (window_) {
            (void)window_->request_frame();
        }
    }
}

std::optional<std::pair<std::uint16_t, std::uint16_t>> LittyApp::cell_at(
    float x, float y) const {
    if (terminal_ == nullptr || cell_width_ <= 0.0f || cell_height_ <= 0.0f) {
        return std::nullopt;
    }
    const int column =
        static_cast<int>(std::floor((x - origin_x_) / cell_width_));
    const int row =
        static_cast<int>(std::floor((y - origin_y_) / cell_height_));
    if (column < 0 || row < 0 || column >= cols_ || row >= rows_) {
        return std::nullopt;
    }
    return std::pair<std::uint16_t, std::uint16_t>{
        static_cast<std::uint16_t>(row), static_cast<std::uint16_t>(column)};
}

void LittyApp::copy_selection() {
    if (terminal_ == nullptr || window_ == nullptr) {
        return;
    }
    const std::string text = terminal_->selected_text();
    if (text.empty()) {
        return;
    }
    (void)window_->copy_text(text);
}

void LittyApp::request_paste() {
    if (window_ != nullptr) {
        (void)window_->request_paste_text();
    }
}

void LittyApp::on_paste(const PasteEvent &event) {
    if (terminal_ == nullptr) {
        return;
    }
    if (pending_authorization_) {
        return;
    }
    if (terminal_->paste(event.text) && window_) {
        (void)window_->request_frame();
    }
}

void LittyApp::on_text_input(const TextInputEvent &event) {
    if (terminal_ == nullptr) {
        return;
    }
    if (pending_authorization_) {
        return;
    }
    const std::uint32_t delete_before =
        std::min<std::uint32_t>(event.delete_before, 4096);
    const std::uint32_t delete_after =
        std::min<std::uint32_t>(event.delete_after, 4096);
    if (delete_before > 0) {
        queue_pty_write(std::string(delete_before, '\x7f'));
    }
    for (std::uint32_t i = 0; i < delete_after; ++i) {
        queue_pty_write("\x1b[3~");
    }
    if (!event.commit.empty()) {
        queue_pty_write(event.commit);
    }
    preedit_.assign(event.preedit);
    preedit_cursor_ = event.preedit_cursor;
    if (window_) {
        (void)window_->request_frame();
    }
}

void LittyApp::on_blink_timer() {
    if (!focused_ || !cursor_blinking_) {
        if (!blink_phase_) {
            blink_phase_ = true;
            if (window_) {
                (void)window_->request_frame();
            }
        }
        return;
    }
    blink_phase_ = !blink_phase_;
    if (window_) {
        (void)window_->request_frame();
    }
}

void LittyApp::on_pty_event(EventFlag /*flags*/) {
    drain_pty();
}

void LittyApp::drain_pty() {
    if (!pty_ || terminal_ == nullptr || shell_gone_) {
        return;
    }
    std::array<std::uint8_t, 65536> buffer{};
    bool gone = false;
    for (int round = 0; round < 64; ++round) {
        const ssize_t n =
            ::read(pty_->fd(), buffer.data(), buffer.size());
        if (n > 0) {
            terminal_->write(
                std::string_view{reinterpret_cast<const char *>(buffer.data()),
                                 static_cast<std::size_t>(n)});
            continue;
        }
        if (n == 0) {
            gone = true;
            break;
        }
        if (errno == EINTR) {
            continue;
        }
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            break;
        }
        // EIO means the slave side of the PTY is gone.
        gone = true;
        break;
    }
    update_title();
    if (window_) {
        (void)window_->request_frame();
    }
    if (gone) {
        handle_shell_exit();
    }
}

void LittyApp::handle_shell_exit() {
    if (shell_gone_) {
        return;
    }
    shell_gone_ = true;
    int code = 0;
    if (pty_) {
        const auto reaped = pty_->reap();
        if (reaped) {
            if (reaped->exited && reaped->exit_code >= 0) {
                code = reaped->exit_code;
            }
            if (reaped->term_signal != 0) {
                code = 128 + reaped->term_signal;
            }
        }
    }
    request_exit(code);
}

void LittyApp::start_shell(std::uint16_t cols, std::uint16_t rows) {
    PtySessionOptions options{};
    options.rows = rows;
    options.cols = cols;
    options.env = child_environment();
    auto session = PtySession::start(options);
    if (!session) {
        fail("could not start the shell");
        return;
    }
    pty_.emplace(std::move(*session));
    auto watch = app_->watch_fd(
        pty_->fd(), EventFlag::read,
        [this](EventFlag flags) { on_pty_event(flags); });
    if (!watch) {
        fail("could not watch the shell's terminal");
        return;
    }
    pty_watch_.emplace(std::move(*watch));
}

void LittyApp::update_title() {
    if (!window_ || !terminal_) {
        return;
    }
    std::string title = terminal_->title();
    if (title.empty()) {
        title = "litty";
    }
    if (title == last_title_) {
        return;
    }
    last_title_ = title;
    (void)window_->set_title(title);
}

void LittyApp::queue_pty_write(std::string_view bytes) {
    if (!pty_ || bytes.empty()) {
        return;
    }
    if (write_offset_ >= write_buffer_.size()) {
        write_buffer_.clear();
        write_offset_ = 0;
    }
    write_buffer_.append(bytes);
    flush_pty();
}

void LittyApp::flush_pty() {
    if (!pty_) {
        write_buffer_.clear();
        write_offset_ = 0;
        return;
    }
    while (write_offset_ < write_buffer_.size()) {
        const ssize_t n = ::write(
            pty_->fd(), write_buffer_.data() + write_offset_,
            write_buffer_.size() - write_offset_);
        if (n > 0) {
            write_offset_ += static_cast<std::size_t>(n);
            continue;
        }
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            start_write_timer();
            return;
        }
        // The other end is gone; drop whatever is left.
        write_buffer_.clear();
        write_offset_ = 0;
        return;
    }
    write_buffer_.clear();
    write_offset_ = 0;
    if (write_timer_) {
        schedule_write_timer_stop();
    }
}

void LittyApp::start_write_timer() {
    if (write_timer_ || app_ == nullptr) {
        return;
    }
    auto timer = app_->add_timer(std::chrono::milliseconds(4),
                                 std::chrono::milliseconds(4),
                                 [this] { on_write_timer(); });
    if (!timer) {
        // Without a retry the unsent bytes cannot be delivered; dropping them
        // is better than growing the queue forever.
        write_buffer_.clear();
        write_offset_ = 0;
        return;
    }
    write_timer_.emplace(std::move(*timer));
}

void LittyApp::on_write_timer() {
    flush_pty();
}

void LittyApp::schedule_write_timer_stop() {
    if (!write_timer_ || write_timer_stop_posted_ || app_ == nullptr) {
        return;
    }
    write_timer_stop_posted_ = true;
    if (!app_->post(&LittyApp::timer_stop_task, this)) {
        write_timer_stop_posted_ = false;
    }
}

void LittyApp::render(Canvas &canvas, const Snapshot &snap) {
    if (snap.cols != cols_ || snap.rows != rows_) {
        return;
    }
    // Cell backgrounds first.
    for (std::uint32_t row = 0; row < snap.rows; ++row) {
        for (const Cell &cell : snap.lines[row]) {
            if (cell.style.bg == snap.background) {
                continue;
            }
            const float x = origin_x_ + cell.column * cell_width_;
            const float y = origin_y_ + row * cell_height_;
            (void)canvas.fill_rect(
                Rect{x, y, cell_width_ * cell.span, cell_height_},
                to_color(cell.style.bg));
        }
    }

    // Selection highlight sits over cell backgrounds and under the cursor and
    // text. Row ranges are inclusive cell columns.
    if (!snap.selections.empty()) {
        for (std::uint32_t row = 0;
             row < snap.rows && row < snap.selections.size(); ++row) {
            for (const SelectionRange &range : snap.selections[row]) {
                if (range.end < range.start) {
                    continue;
                }
                const float x = origin_x_ + range.start * cell_width_;
                const float y = origin_y_ + row * cell_height_;
                const float width =
                    (static_cast<float>(range.end - range.start) + 1.0f) *
                    cell_width_;
                (void)canvas.fill_rect(Rect{x, y, width, cell_height_},
                                       to_color(theme_.selection));
            }
        }
    }

    const Cursor &cursor = snap.cursor;
    const bool cursor_blink_ok =
        !cursor.blinking || !focused_ || blink_phase_;
    const bool show_cursor = cursor_blink_ok && cursor.visible &&
                             cursor.column < snap.cols &&
                             cursor.row < snap.rows;
    const std::uint16_t cursor_start =
        cursor.column > 0 && cursor.wide_tail ? cursor.column - 1
                                              : cursor.column;
    const std::uint16_t cursor_span = cursor.wide_tail ? 2 : 1;
    const float cursor_x = origin_x_ + cursor_start * cell_width_;
    const float cursor_y = origin_y_ + cursor.row * cell_height_;
    const float cursor_w = cursor_span * cell_width_;
    if (show_cursor) {
        const Color color = to_color(snap.cursor_color);
        switch (cursor.style) {
        case 0: { // bar
            const float width = std::max(2.0f, cell_width_ * 0.14f);
            (void)canvas.fill_rect(Rect{cursor_x, cursor_y, width, cell_height_},
                                   color, width * 0.5f);
            break;
        }
        case 2: { // underline
            const float height = std::max(2.0f, cell_height_ * 0.12f);
            (void)canvas.fill_rect(
                Rect{cursor_x, cursor_y + cell_height_ - height, cursor_w,
                     height},
                color, height * 0.5f);
            break;
        }
        case 3: { // hollow block
            (void)canvas.stroke_rect(
                Rect{cursor_x + 0.75f, cursor_y + 0.75f, cursor_w - 1.5f,
                     cell_height_ - 1.5f},
                color, std::min(4.0f, cell_height_ * 0.2f),
                std::max(1.5f, cell_width_ * 0.12f));
            break;
        }
        case 1:
        default: { // filled block
            const float radius = std::min(3.0f, cell_height_ * 0.16f);
            (void)canvas.fill_rect(
                Rect{cursor_x, cursor_y, cursor_w, cell_height_}, color,
                radius);
            break;
        }
        }
    }

    std::vector<libliui::core::TextCell> cells;
    cells.reserve(static_cast<std::size_t>(snap.cols) * snap.rows);
    for (std::uint32_t row = 0; row < snap.rows; ++row) {
        for (const Cell &cell : snap.lines[row]) {
            if (cell.text.empty() || cell.style.invisible) {
                continue;
            }
            TextStyle style{};
            style.size = theme_.font_size;
            style.line_height = theme_.line_height;
            Rgb fg = cell.style.fg;
            if (show_cursor && cursor.style == 1 && row == cursor.row) {
                const std::uint32_t cell_start = cell.column;
                const std::uint32_t cell_end =
                    static_cast<std::uint32_t>(cell.column) + cell.span;
                if (cell_start < cursor_start + cursor_span &&
                    cell_end > cursor_start) {
                    // Text under a filled cursor takes the background color.
                    fg = snap.background;
                }
            }
            style.color = to_color(fg);
            style.bold = cell.style.bold;
            style.italic = cell.style.italic;
            style.underline = cell.style.underline != 0;
            if (style.underline) {
                style.underline_style =
                    static_cast<libliui_text_underline_style>(
                        cell.style.underline);
            }
            style.strikethrough = cell.style.strikethrough;
            style.overline = cell.style.overline;
            if (style.underline || style.strikethrough || style.overline) {
                style.decoration_color =
                    to_color(cell.style.underline_color);
            }
            libliui::core::TextCell out{};
            out.text = cell.text;
            out.style = style;
            out.column = cell.column;
            out.row = row;
            out.span = cell.span;
            cells.push_back(out);
        }
    }
    if (!cells.empty()) {
        (void)libliui::core::draw_text_cells(canvas, origin_x_, origin_y_,
                                             cell_width_, cell_height_, cells);
    }

    // IME pre-edit overlay: drawn at the terminal cursor with an underline.
    if (!preedit_.empty() && cursor.in_viewport) {
        TextStyle style{};
        style.size = theme_.font_size;
        style.line_height = theme_.line_height;
        style.color = to_color(theme_.foreground);
        style.underline = true;
        style.underline_style = LIBLIUI_TEXT_UNDERLINE_SINGLE;
        style.decoration_color = to_color(theme_.cursor);
        const auto advance = canvas.measure_text(preedit_, style);
        const auto metrics = canvas.text_metrics(style);
        if (advance && metrics) {
            const float x = origin_x_ + cursor_start * cell_width_;
            const float top = origin_y_ + cursor.row * cell_height_;
            const float width = std::min(
                *advance + 2.0f,
                std::max(cell_width_, origin_x_ + snap.cols * cell_width_ - x));
            (void)canvas.fill_rect(Rect{x, top, width, cell_height_},
                                   to_color(theme_.background));
            const float baseline = top + cell_height_ -
                                   (cell_height_ - metrics->line_height) * 0.5f -
                                   metrics->descent;
            (void)canvas.draw_text(x, baseline, preedit_, style);
        }
    }
}

float LittyApp::window_corner_radius() const {
    const bool translucent = window_ && window_->background_blur_active();
    if (!translucent || maximized_ || fullscreen_ || tiled_) {
        return 0.0f;
    }
    return theme_.corner_radius;
}

bool LittyApp::bottom_bar_visible() const {
    return pending_authorization_.has_value() || agent_bar_visible_;
}

void LittyApp::start_fast_lap_timer() {
    if (fast_lap_timer_ || app_ == nullptr) {
        return;
    }
    auto timer = app_->add_timer(
        std::chrono::milliseconds(16), std::chrono::milliseconds(16),
        [this] {
            if (!lap_) {
                return;
            }
            if (lap_->needs_fast_tick()) {
                lap_->tick();
                return;
            }
            // Destroying the timer source from its own callback is unsafe;
            // post the stop task so it runs after the callback returns.
            if (!fast_lap_stop_posted_) {
                fast_lap_stop_posted_ = true;
                if (!app_->post(&LittyApp::fast_lap_stop_task, this)) {
                    fast_lap_stop_posted_ = false;
                }
            }
        });
    if (timer) {
        fast_lap_timer_.emplace(std::move(*timer));
    }
}

void LittyApp::fast_lap_stop_task(void *userdata) {
    auto *self = static_cast<LittyApp *>(userdata);
    if (self == nullptr) {
        return;
    }
    self->fast_lap_stop_posted_ = false;
    self->fast_lap_timer_.reset();
}

void LittyApp::draw_chrome(Canvas &canvas) {
    if (window_width_ <= 0.0f || window_height_ <= 0.0f) {
        return;
    }
    const float top_height = theme_.top_bar_height;
    const float bottom_height = theme_.bottom_bar_height;
    const float radius = window_corner_radius();
    const Color bar = to_color(theme_.bar_background);
    (void)canvas.fill_rect_radii(
        Rect{0.0f, 0.0f, window_width_, top_height}, bar,
        std::array<float, 4>{radius, radius, 0.0f, 0.0f});
    const bool show_bar = bottom_bar_visible();
    const float bottom_y = window_height_ - bottom_height;
    if (show_bar) {
        (void)canvas.fill_rect_radii(
            Rect{0.0f, bottom_y, window_width_, bottom_height}, bar,
            std::array<float, 4>{0.0f, 0.0f, radius, radius});
    }

    const Color glyph = to_color(theme_.foreground, 0.88f);
    const float control = theme_.control_width;
    const float center_y = top_height * 0.5f;
    const float close_x = window_width_ - control * 0.5f;
    const float maximize_x = close_x - control;
    const float minimize_x = maximize_x - control;
    (void)canvas.fill_rect(
        Rect{minimize_x - 5.0f, center_y - 0.75f, 10.0f, 1.5f}, glyph,
        0.75f);
    if (!maximized_) {
        (void)canvas.stroke_rect(
            Rect{maximize_x - 5.0f, center_y - 5.0f, 10.0f, 10.0f}, glyph,
            1.0f, 1.4f);
    } else {
        (void)canvas.stroke_rect(
            Rect{maximize_x - 5.0f, center_y - 3.0f, 8.0f, 8.0f}, glyph,
            1.0f, 1.4f);
        (void)canvas.fill_rect(
            Rect{maximize_x - 3.0f, center_y - 5.0f, 8.5f, 1.3f}, glyph,
            0.65f);
        (void)canvas.fill_rect(
            Rect{maximize_x + 4.0f, center_y - 5.0f,1.3f, 8.5f}, glyph,
            0.65f);
    }
    (void)canvas.fill_rect_rotated(
        Rect{close_x - 5.5f, center_y - 0.75f, 11.0f, 1.5f}, glyph, 0.75f,
        0.785398163f);
    (void)canvas.fill_rect_rotated(
        Rect{close_x - 5.5f, center_y - 0.75f, 11.0f, 1.5f}, glyph, 0.75f,
        -0.785398163f);

    // Title tab on the left; the top bar is sized to host future tabs.
    TextStyle title_style{};
    title_style.size = std::max(10.0f, theme_.font_size - 2.0f);
    title_style.line_height = std::max(14.0f, theme_.line_height - 4.0f);
    title_style.color = to_color(theme_.foreground, 0.92f);
    std::string label =
        last_title_.empty() ? std::string{"litty"} : last_title_;
    const float max_tab_width = std::max(
        0.0f, window_width_ - 3.0f * control - 2.0f * theme_.padding);
    const auto measure = [&](const std::string &text) {
        const auto measured = canvas.measure_text(text, title_style);
        return measured ? *measured : 0.0f;
    };
    float advance = measure(label);
    while (!label.empty() && advance + 24.0f > max_tab_width) {
        label.pop_back();
        while (!label.empty() &&
               (static_cast<unsigned char>(label.back()) & 0xc0u) ==
                   0x80u) {
            label.pop_back();
        }
        advance = measure(label);
    }
    if (advance + 24.0f <= max_tab_width) {
        const float tab_width = advance + 24.0f;
        const float tab_top = 5.0f;
        const float tab_height = top_height - tab_top;
        (void)canvas.fill_rect_radii(
            Rect{theme_.padding, tab_top, tab_width, tab_height},
            to_color(theme_.background),
            std::array<float, 4>{8.0f, 8.0f, 0.0f, 0.0f});
        if (const auto metrics = canvas.text_metrics(title_style)) {
            const float baseline =
                tab_top + tab_height -
                (tab_height - metrics->line_height) * 0.5f -
                metrics->descent;
            (void)canvas.draw_text(theme_.padding + 12.0f, baseline, label,
                                   title_style);
        }
    }

    if (show_bar && !agent_status_.empty()) {
        TextStyle status_style{};
        status_style.size = std::max(9.0f, theme_.font_size - 2.5f);
        status_style.line_height = std::max(12.0f, theme_.line_height - 5.0f);
        status_style.color = pending_authorization_.has_value()
                                 ? to_color(theme_.cursor, 0.98f)
                                 : to_color(theme_.foreground, 0.72f);
        if (const auto metrics = canvas.text_metrics(status_style)) {
            const float baseline =
                bottom_y + bottom_height -
                (bottom_height - metrics->line_height) * 0.5f -
                metrics->descent;
            (void)canvas.draw_text(theme_.padding, baseline, agent_status_,
                                   status_style);
        }
    }
}

int LittyApp::run(const Options &options) {
    auto application = Application::create(Backend::Wayland);
    if (!application) {
        std::fprintf(stderr,
                     "litty: could not open the Wayland display\n");
        return 1;
    }
    app_ = std::make_unique<Application>(std::move(*application));

    constexpr std::string_view latin = "JetBrains Mono";
    constexpr std::string_view cjk = "Noto Sans Mono CJK SC";
    libliui_core_font_desc fonts{};
    fonts.struct_size = sizeof(fonts);
    fonts.latin = latin.data();
    fonts.latin_length = static_cast<std::uint32_t>(latin.size());
    fonts.cjk = cjk.data();
    fonts.cjk_length = static_cast<std::uint32_t>(cjk.size());
    if (!app_->set_fonts(fonts)) {
        std::fprintf(
            stderr,
            "litty: could not load JetBrains Mono / Noto Sans Mono CJK SC "
            "(install ttf-jetbrains-mono and noto-fonts-cjk)\n");
        return 1;
    }

    Window::Callbacks callbacks;
    callbacks.frame = [this](Canvas &canvas) { on_frame(canvas); };
    callbacks.key = [this](const KeyEvent &event) { on_key(event); };
    callbacks.pointer = [this](const PointerEvent &event) {
        on_pointer(event);
    };
    callbacks.paste = [this](const PasteEvent &event) { on_paste(event); };
    callbacks.text_input = [this](const TextInputEvent &event) {
        on_text_input(event);
    };
    callbacks.focus = [this](bool focused) {
        const bool changed = focused_ != focused;
        focused_ = focused;
        blink_phase_ = true;
        if (!focused) {
            preedit_.clear();
            preedit_cursor_ = -1;
        }
        if (changed && terminal_ != nullptr) {
            (void)terminal_->send_focus(focused);
        }
        if (window_) {
            (void)window_->request_frame();
        }
    };
    callbacks.close = [this] { request_exit(0); };
    callbacks.state = [this](const WindowState &state) {
        const bool changed = maximized_ != state.maximized ||
                             fullscreen_ != state.fullscreen ||
                             tiled_ != state.tiled;
        maximized_ = state.maximized;
        fullscreen_ = state.fullscreen;
        tiled_ = state.tiled;
        if (changed && window_) {
            (void)window_->request_frame();
        }
    };

    auto window = Window::create(
        *app_,
        Window::Options{.width = 960, .height = 600, .title = "litty"},
        std::move(callbacks));
    if (!window) {
        std::fprintf(stderr, "litty: could not create the window\n");
        return 1;
    }
    window_ = std::make_unique<Window>(std::move(*window));
    (void)window_->set_decoration_mode(DecorationMode::client_side);
    (void)window_->set_shadow(
        static_cast<std::uint32_t>(theme_.shadow_margin),
        static_cast<std::uint32_t>(theme_.shadow_resize_border));
    (void)window_->set_transparent(true);
    (void)window_->set_background_blur(true);

    lap_ = std::make_unique<Lap>();
    LapOps ops;
    ops.write_pty = [this](std::string_view bytes) { queue_pty_write(bytes); };
    ops.scroll = [this](const LapScrollCommand &command) {
        apply_scroll(command);
    };
    ops.select = [this](const LapSelectionCommand &command) {
        apply_selection(command);
    };
    ops.status = [this] {
        return terminal_ ? terminal_->status() : TerminalStatus{};
    };
    ops.authorization_requested =
        [this](const PendingAuthorization &authorization) {
            pending_authorization_ = authorization;
            if (window_) {
                (void)window_->request_frame();
            }
        };
    ops.authorization_decided = [this](std::uint64_t, bool) {
        pending_authorization_.reset();
        if (window_) {
            (void)window_->request_frame();
        }
    };
    ops.agent_status = [this](std::string_view status, bool show_bar) {
        agent_status_.assign(status);
        agent_bar_visible_ = show_bar;
        if (window_) {
            (void)window_->request_frame();
        }
    };
    if (!lap_->start("0.1.0", options.agency_socket, *window_,
                     std::move(ops), options.agency_auto_allow)) {
        std::fprintf(stderr, "litty: %s\n", lap_->last_error().c_str());
        return 1;
    }
    auto tick = app_->add_timer(
        std::chrono::milliseconds(64), std::chrono::milliseconds(64),
        [this] {
            if (!lap_ || fast_lap_timer_) {
                return;
            }
            lap_->tick();
            if (lap_->needs_fast_tick()) {
                start_fast_lap_timer();
            }
        });
    if (!tick) {
        std::fprintf(stderr,
                     "litty: could not schedule the agency World tick\n");
        return 1;
    }
    lap_timer_.emplace(std::move(*tick));
    auto blink = app_->add_timer(
        std::chrono::milliseconds(530), std::chrono::milliseconds(530),
        [this] { on_blink_timer(); });
    if (!blink) {
        std::fprintf(stderr, "litty: could not schedule cursor blinking\n");
        return 1;
    }
    blink_timer_.emplace(std::move(*blink));

    const auto loop = app_->run();
    if (!loop) {
        std::fprintf(stderr, "litty: the event loop failed\n");
        return 1;
    }
    if (frame_failed_) {
        return 1;
    }
    return exit_code_;
}

} // namespace

int run(const Options &options) {
    LittyApp app;
    return app.run(options);
}

} // namespace litty
