#include "app.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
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
#include "window_config.hpp"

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

class LittyApp;

// One terminal tab: its PTY, terminal state machine and UI-local state.
struct Session {
    LittyApp *owner = nullptr;
    std::string node_id;
    std::string label;
    std::unique_ptr<Terminal> terminal;
    std::optional<PtySession> pty;
    std::optional<EventSource> pty_watch;
    std::optional<EventSource> write_timer;
    std::string write_buffer;
    std::size_t write_offset = 0;
    bool write_timer_stop_posted = false;
    bool shell_gone = false;
    bool close_posted = false;
    int exit_code = 0;
    std::string title;
    std::string preedit;
    std::int32_t preedit_cursor = -1;
    bool cursor_blinking = false;
    bool blink_phase = true;
    float scroll_accum = 0.0f;
    std::uint32_t mouse_button = 0;
    bool selecting = false;
    std::uint16_t select_anchor_row = 0;
    std::uint16_t select_anchor_col = 0;
};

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
    void apply_scroll(Session &session, const LapScrollCommand &command);
    void apply_selection(Session &session,
                         const LapSelectionCommand &command);
    void on_pty_event(Session &session, EventFlag flags);
    void on_write_timer(Session &session);
    void drain_pty(Session &session);
    void update_titles();
    void render(Canvas &canvas, Session &session, const Snapshot &snap);
    Session *add_session(bool activate, std::string node_id = {},
                         std::string label = {});
    [[nodiscard]] bool start_shell(Session &session, std::uint16_t cols,
                                   std::uint16_t rows);
    void handle_shell_exit(Session &session);
    void queue_pty_write(Session &session, std::string_view bytes);
    void flush_pty(Session &session);
    void start_write_timer(Session &session);
    void schedule_write_timer_stop(Session &session);
    void schedule_session_close(Session &session);
    void remove_session(Session *session);
    static void close_session_task(void *userdata);
    [[nodiscard]] Session *active_session() const;
    [[nodiscard]] Session *find_session(std::string_view node_id) const;
    void activate_session(std::size_t index);
    void switch_tab(int direction);
    struct TabRect {
        std::size_t index = 0;
        float x = 0.0f;
        float width = 0.0f;
    };
    [[nodiscard]] std::vector<TabRect> tab_rects() const;
    void request_exit(int exit_code);
    void fail(const char *message);
    void flush_window_size();
    [[nodiscard]] std::uint32_t cell_width_px() const;
    [[nodiscard]] std::uint32_t cell_height_px() const;

    static void timer_stop_task(void *userdata) {
        auto *session = static_cast<Session *>(userdata);
        if (session == nullptr) {
            return;
        }
        session->write_timer_stop_posted = false;
        if (session->write_buffer.empty() && session->write_timer) {
            // Runs from a posted task, never from the timer's own callback, so
            // destroying the event source here cannot free its own stack.
            session->write_timer.reset();
        }
    }

    Theme theme_ = default_theme();
    std::unique_ptr<Application> app_;
    std::unique_ptr<Window> window_;
    std::unique_ptr<Lap> lap_;
    std::optional<EventSource> lap_timer_;
    std::optional<EventSource> blink_timer_;
    bool focused_ = false;
    bool stop_requested_ = false;
    bool frame_failed_ = false;
    int exit_code_ = 0;
    WindowSize window_size_ = default_window_size;
    bool window_size_dirty_ = false;
    std::optional<EventSource> window_size_timer_;
    std::uint16_t cols_ = 0;
    std::uint16_t rows_ = 0;
    float cell_width_ = 0.0f;
    float cell_height_ = 0.0f;
    float origin_x_ = 0.0f;
    float origin_y_ = 0.0f;
    float scale_ = 1.0f;
    float mouse_scroll_accum_ = 0.0f;
    float window_width_ = 0.0f;
    float window_height_ = 0.0f;
    std::string window_title_;
    bool maximized_ = false;
    bool fullscreen_ = false;
    bool tiled_ = false;
    float applied_blur_radius_ = -1.0f;
    std::string agent_status_;
    bool agent_bar_visible_ = false;
    std::optional<EventSource> fast_lap_timer_;
    bool fast_lap_stop_posted_ = false;
    std::optional<PendingAuthorization> pending_authorization_;
    std::vector<std::unique_ptr<Session>> sessions_;
    std::size_t active_ = 0;
    std::size_t next_terminal_number_ = 1;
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

    if (sessions_.empty()) {
        cols_ = new_cols;
        rows_ = new_rows;
        if (add_session(true) == nullptr) {
            return;
        }
    } else if (new_cols != cols_ || new_rows != rows_) {
        cols_ = new_cols;
        rows_ = new_rows;
        for (auto &item : sessions_) {
            if (item->terminal != nullptr) {
                item->terminal->resize(cols_, rows_, cell_width_px(),
                                       cell_height_px());
            }
            if (item->pty) {
                (void)item->pty->resize(rows_, cols_);
            }
        }
    } else {
        // Pixel metrics can change on a fractional-scale change even when the
        // grid shape does not.
        for (auto &item : sessions_) {
            if (item->terminal != nullptr) {
                item->terminal->resize(cols_, rows_, cell_width_px(),
                                       cell_height_px());
            }
        }
    }

    Session *current = active_session();
    if (current == nullptr || current->terminal == nullptr) {
        return;
    }
    Session &session = *current;
    auto &terminal_ = session.terminal;
    auto &cursor_blinking_ = session.cursor_blinking;
    auto &blink_phase_ = session.blink_phase;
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
    update_titles();
    render(canvas, session, snap);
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
        std::vector<LapSessionView> views;
        views.reserve(sessions_.size());
        std::deque<Snapshot> other_snapshots;
        for (std::size_t i = 0; i < sessions_.size(); ++i) {
            Session &item = *sessions_[i];
            if (item.terminal == nullptr) {
                continue;
            }
            const Snapshot *item_snapshot = nullptr;
            if (i == active_) {
                item_snapshot = &snap;
            } else {
                other_snapshots.push_back(item.terminal->snapshot());
                item_snapshot = &other_snapshots.back();
            }
            LapSessionView view;
            view.node_id = item.node_id;
            view.name =
                item.label.empty() ? std::string{"Terminal"} : item.label;
            view.snapshot = item_snapshot;
            view.active = i == active_;
            views.push_back(std::move(view));
        }
        const std::string title =
            !session.label.empty()
                ? session.label
                : (session.title.empty() ? std::string{"litty"}
                                         : session.title);
        lap_->publish(views, geometry, title, focused_);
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
    Session *session = active_session();
    if (session == nullptr || session->terminal == nullptr) {
        return;
    }
    auto &terminal_ = session->terminal;
    auto &cursor_blinking_ = session->cursor_blinking;
    auto &blink_phase_ = session->blink_phase;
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
    // Tab management: Ctrl+Shift+T new, Ctrl+Shift+W close, Ctrl+Tab /
    // Ctrl+PageDown next, Ctrl+Shift+Tab / Ctrl+PageUp previous.
    if (event.pressed && ctrl && shift && !alt && !super) {
        if (event.keysym == XKB_KEY_T || event.keysym == XKB_KEY_t) {
            (void)add_session(true);
            return;
        }
        if (event.keysym == XKB_KEY_W || event.keysym == XKB_KEY_w) {
            schedule_session_close(*session);
            return;
        }
    }
    if (event.pressed && ctrl && !alt && !super) {
        if (event.keysym == XKB_KEY_Tab ||
            event.keysym == XKB_KEY_ISO_Left_Tab) {
            switch_tab(shift ? -1 : 1);
            return;
        }
        if (event.keysym == XKB_KEY_Next) {
            switch_tab(1);
            return;
        }
        if (event.keysym == XKB_KEY_Prior) {
            switch_tab(-1);
            return;
        }
    }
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
        queue_pty_write(*session, std::string_view{
            reinterpret_cast<const char *>(bytes.data()), bytes.size()});
    }
}

void LittyApp::scroll_rows(int delta_rows) {
    Session *session = active_session();
    if (session == nullptr || session->terminal == nullptr || delta_rows == 0) {
        return;
    }
    session->terminal->scroll_rows(delta_rows);
    if (window_) {
        (void)window_->request_frame();
    }
}

void LittyApp::apply_scroll(Session &session,
                            const LapScrollCommand &command) {
    if (session.terminal == nullptr) {
        return;
    }
    auto &terminal_ = session.terminal;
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

void LittyApp::apply_selection(Session &session,
                               const LapSelectionCommand &command) {
    if (session.terminal == nullptr) {
        return;
    }
    auto &terminal_ = session.terminal;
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
    Session *session = active_session();
    if (session == nullptr || session->terminal == nullptr) {
        return;
    }
    auto &terminal_ = session->terminal;
    auto &scroll_accum_ = session->scroll_accum;
    auto &mouse_button_ = session->mouse_button;
    auto &selecting_ = session->selecting;
    auto &select_anchor_row_ = session->select_anchor_row;
    auto &select_anchor_col_ = session->select_anchor_col;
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
            if (left && event.y >= 5.0f &&
                event.y < theme_.top_bar_height) {
                for (const TabRect &tab : tab_rects()) {
                    if (event.x >= tab.x && event.x < tab.x + tab.width) {
                        activate_session(tab.index);
                        return;
                    }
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
        // Pointer events outside the content bounds belong to the window
        // chrome, not the terminal.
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
                    queue_pty_write(*session, bytes);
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
            queue_pty_write(*session, bytes);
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
    const Session *session = active_session();
    if (session == nullptr || session->terminal == nullptr ||
        cell_width_ <= 0.0f || cell_height_ <= 0.0f) {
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
    Session *session = active_session();
    if (session == nullptr || session->terminal == nullptr ||
        window_ == nullptr) {
        return;
    }
    const std::string text = session->terminal->selected_text();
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
    Session *session = active_session();
    if (session == nullptr || session->terminal == nullptr) {
        return;
    }
    if (pending_authorization_) {
        return;
    }
    if (session->terminal->paste(event.text) && window_) {
        (void)window_->request_frame();
    }
}

void LittyApp::on_text_input(const TextInputEvent &event) {
    Session *session = active_session();
    if (session == nullptr || session->terminal == nullptr) {
        return;
    }
    auto &preedit_ = session->preedit;
    auto &preedit_cursor_ = session->preedit_cursor;
    if (pending_authorization_) {
        return;
    }
    const std::uint32_t delete_before =
        std::min<std::uint32_t>(event.delete_before, 4096);
    const std::uint32_t delete_after =
        std::min<std::uint32_t>(event.delete_after, 4096);
    if (delete_before > 0) {
        queue_pty_write(*session, std::string(delete_before, '\x7f'));
    }
    for (std::uint32_t i = 0; i < delete_after; ++i) {
        queue_pty_write(*session, "\x1b[3~");
    }
    if (!event.commit.empty()) {
        queue_pty_write(*session, event.commit);
    }
    preedit_.assign(event.preedit);
    preedit_cursor_ = event.preedit_cursor;
    if (window_) {
        (void)window_->request_frame();
    }
}

void LittyApp::on_blink_timer() {
    Session *session = active_session();
    if (session == nullptr) {
        return;
    }
    auto &cursor_blinking_ = session->cursor_blinking;
    auto &blink_phase_ = session->blink_phase;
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

void LittyApp::on_pty_event(Session &session, EventFlag /*flags*/) {
    drain_pty(session);
}

void LittyApp::drain_pty(Session &session) {
    auto &pty_ = session.pty;
    auto &terminal_ = session.terminal;
    auto &shell_gone_ = session.shell_gone;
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
    if (window_) {
        (void)window_->request_frame();
    }
    if (gone) {
        handle_shell_exit(session);
    }
}

void LittyApp::handle_shell_exit(Session &session) {
    if (session.shell_gone) {
        return;
    }
    session.shell_gone = true;
    int code = 0;
    if (session.pty) {
        const auto reaped = session.pty->reap();
        if (reaped) {
            if (reaped->exited && reaped->exit_code >= 0) {
                code = reaped->exit_code;
            }
            if (reaped->term_signal != 0) {
                code = 128 + reaped->term_signal;
            }
        }
    }
    session.exit_code = code;
    schedule_session_close(session);
}

bool LittyApp::start_shell(Session &session, std::uint16_t cols,
                           std::uint16_t rows) {
    PtySessionOptions options{};
    options.rows = rows;
    options.cols = cols;
    options.env = child_environment();
    auto pty = PtySession::start(options);
    if (!pty) {
        return false;
    }
    session.pty.emplace(std::move(*pty));
    auto watch = app_->watch_fd(
        session.pty->fd(), EventFlag::read,
        [this, raw = &session](EventFlag flags) {
            on_pty_event(*raw, flags);
        });
    if (!watch) {
        session.pty.reset();
        return false;
    }
    session.pty_watch.emplace(std::move(*watch));
    return true;
}

void LittyApp::update_titles() {
    for (auto &item : sessions_) {
        if (item->terminal == nullptr) {
            continue;
        }
        std::string title = item->terminal->title();
        if (title != item->title) {
            item->title = std::move(title);
        }
    }
    if (!window_) {
        return;
    }
    const Session *current = active_session();
    std::string title = "litty";
    if (current != nullptr) {
        if (!current->label.empty()) {
            title = current->label;
        } else if (!current->title.empty()) {
            title = current->title;
        }
    }
    if (title != window_title_) {
        window_title_ = std::move(title);
        (void)window_->set_title(window_title_);
    }
}

Session *LittyApp::active_session() const {
    if (sessions_.empty() || active_ >= sessions_.size()) {
        return nullptr;
    }
    return sessions_[active_].get();
}

Session *LittyApp::find_session(std::string_view node_id) const {
    if (node_id.empty()) {
        return nullptr;
    }
    for (const auto &item : sessions_) {
        if (item->node_id == node_id) {
            return item.get();
        }
    }
    return nullptr;
}

void LittyApp::activate_session(std::size_t index) {
    if (index >= sessions_.size() || index == active_) {
        return;
    }
    active_ = index;
    if (Session *current = active_session(); current != nullptr) {
        current->blink_phase = true;
    }
    if (window_) {
        (void)window_->request_frame();
    }
}

void LittyApp::switch_tab(int direction) {
    if (sessions_.size() <= 1) {
        return;
    }
    const int count = static_cast<int>(sessions_.size());
    int next = static_cast<int>(active_) + direction;
    next = ((next % count) + count) % count;
    activate_session(static_cast<std::size_t>(next));
}

void LittyApp::schedule_session_close(Session &session) {
    if (session.close_posted || app_ == nullptr) {
        return;
    }
    session.close_posted = true;
    if (!app_->post(&LittyApp::close_session_task, &session)) {
        session.close_posted = false;
    }
}

void LittyApp::close_session_task(void *userdata) {
    auto *session = static_cast<Session *>(userdata);
    if (session != nullptr && session->owner != nullptr) {
        session->owner->remove_session(session);
    }
}

void LittyApp::remove_session(Session *session) {
    const auto it = std::find_if(
        sessions_.begin(), sessions_.end(),
        [&](const std::unique_ptr<Session> &item) {
            return item.get() == session;
        });
    if (it == sessions_.end()) {
        return;
    }
    const std::size_t index =
        static_cast<std::size_t>(it - sessions_.begin());
    const int code = (*it)->exit_code;
    sessions_.erase(it);
    if (sessions_.empty()) {
        request_exit(code);
        return;
    }
    if (index < active_) {
        --active_;
    }
    if (active_ >= sessions_.size()) {
        active_ = sessions_.size() - 1;
    }
    if (window_) {
        (void)window_->request_frame();
    }
}

Session *LittyApp::add_session(bool activate, std::string node_id,
                               std::string label) {
    if (app_ == nullptr || cols_ == 0 || rows_ == 0) {
        return nullptr;
    }
    auto session = std::make_unique<Session>();
    session->owner = this;
    if (node_id.empty()) {
        node_id = sessions_.empty()
                      ? std::string{"litty.terminal"}
                      : "litty.terminal." +
                            std::to_string(next_terminal_number_++);
    }
    session->node_id = std::move(node_id);
    session->label = std::move(label);
    session->terminal = std::make_unique<Terminal>(cols_, rows_, theme_);
    if (!session->terminal->ok()) {
        fail("libghostty-vt initialization failed");
        return nullptr;
    }
    Session *raw = session.get();
    const bool first = sessions_.empty();
    raw->terminal->set_write_pty(
        [this, raw](std::string_view bytes) { queue_pty_write(*raw, bytes); });
    raw->terminal->resize(cols_, rows_, cell_width_px(), cell_height_px());
    sessions_.push_back(std::move(session));
    if (!start_shell(*raw, cols_, rows_)) {
        if (first) {
            fail("could not start the shell");
        }
        remove_session(raw);
        return nullptr;
    }
    if (activate) {
        active_ = sessions_.size() - 1;
    }
    if (window_) {
        (void)window_->request_frame();
    }
    return raw;
}

std::vector<LittyApp::TabRect> LittyApp::tab_rects() const {
    std::vector<TabRect> out;
    if (sessions_.empty() || window_width_ <= 0.0f) {
        return out;
    }
    const float area = std::max(
        0.0f, window_width_ - 3.0f * theme_.control_width -
                   2.0f * theme_.padding);
    const float width =
        std::min(200.0f, area / static_cast<float>(sessions_.size()));
    const float tab_width = width - 4.0f;
    if (tab_width <= 8.0f) {
        return out;
    }
    out.reserve(sessions_.size());
    for (std::size_t i = 0; i < sessions_.size(); ++i) {
        out.push_back(TabRect{i, theme_.padding + width * static_cast<float>(i),
                              tab_width});
    }
    return out;
}

void LittyApp::queue_pty_write(Session &session, std::string_view bytes) {
    auto &pty_ = session.pty;
    auto &write_buffer_ = session.write_buffer;
    auto &write_offset_ = session.write_offset;
    if (!pty_ || bytes.empty()) {
        return;
    }
    if (write_offset_ >= write_buffer_.size()) {
        write_buffer_.clear();
        write_offset_ = 0;
    }
    write_buffer_.append(bytes);
    flush_pty(session);
}

void LittyApp::flush_pty(Session &session) {
    auto &pty_ = session.pty;
    auto &write_buffer_ = session.write_buffer;
    auto &write_offset_ = session.write_offset;
    auto &write_timer_ = session.write_timer;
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
            start_write_timer(session);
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
        schedule_write_timer_stop(session);
    }
}

void LittyApp::start_write_timer(Session &session) {
    auto &write_buffer_ = session.write_buffer;
    auto &write_offset_ = session.write_offset;
    auto &write_timer_ = session.write_timer;
    if (write_timer_ || app_ == nullptr) {
        return;
    }
    auto timer = app_->add_timer(
        std::chrono::milliseconds(4), std::chrono::milliseconds(4),
        [this, raw = &session] { on_write_timer(*raw); });
    if (!timer) {
        // Without a retry the unsent bytes cannot be delivered; dropping them
        // is better than growing the queue forever.
        write_buffer_.clear();
        write_offset_ = 0;
        return;
    }
    write_timer_.emplace(std::move(*timer));
}

void LittyApp::on_write_timer(Session &session) {
    flush_pty(session);
}

void LittyApp::schedule_write_timer_stop(Session &session) {
    auto &write_timer_ = session.write_timer;
    auto &write_timer_stop_posted_ = session.write_timer_stop_posted;
    if (!write_timer_ || write_timer_stop_posted_ || app_ == nullptr) {
        return;
    }
    write_timer_stop_posted_ = true;
    if (!app_->post(&LittyApp::timer_stop_task, &session)) {
        write_timer_stop_posted_ = false;
    }
}

void LittyApp::render(Canvas &canvas, Session &session, const Snapshot &snap) {
    if (snap.cols != cols_ || snap.rows != rows_) {
        return;
    }
    auto &blink_phase_ = session.blink_phase;
    auto &preedit_ = session.preedit;
    // Cell backgrounds first.
    // Adjacent cells share one physical-pixel grid. Drawing each cell's
    // background at an anti-aliased fractional edge (for example a 9 px cell
    // at 1.5x = 13.5 px) double-blends the shared column/row and leaves a
    // visible hairline in solid colour bars such as powerline prompts. Snap
    // each background rect to physical pixels so neighbouring cells abut
    // exactly without seams.
    const float physical_scale = scale_ > 0.0f ? scale_ : 1.0f;
    const auto snap_physical = [physical_scale](float logical) {
        return std::round(logical * physical_scale) / physical_scale;
    };
    for (std::uint32_t row = 0; row < snap.rows; ++row) {
        for (const Cell &cell : snap.lines[row]) {
            if (cell.style.bg == snap.background) {
                continue;
            }
            const float x0 = snap_physical(
                origin_x_ + cell.column * cell_width_);
            const float x1 = snap_physical(
                origin_x_ + (cell.column + cell.span) * cell_width_);
            const float y0 = snap_physical(
                origin_y_ + row * cell_height_);
            const float y1 = snap_physical(
                origin_y_ + (row + 1) * cell_height_);
            (void)canvas.fill_rect(
                Rect{x0, y0, x1 - x0, y1 - y0}, to_color(cell.style.bg));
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

    // Session tabs: one tab per terminal session; the active tab is
    // highlighted and clicking a tab switches sessions.
    TextStyle title_style{};
    title_style.size = std::max(10.0f, theme_.font_size - 2.0f);
    title_style.line_height = std::max(14.0f, theme_.line_height - 4.0f);
    const float tab_top = 5.0f;
    const float tab_height = top_height - tab_top;
    const auto metrics = canvas.text_metrics(title_style);
    for (const TabRect &tab : tab_rects()) {
        if (tab.index >= sessions_.size()) {
            continue;
        }
        const bool is_active = tab.index == active_;
        const Session &item = *sessions_[tab.index];
        (void)canvas.fill_rect_radii(
            Rect{tab.x, tab_top, tab.width, tab_height},
            to_color(theme_.background, is_active ? 1.0f : 0.45f),
            std::array<float, 4>{8.0f, 8.0f, 0.0f, 0.0f});
        TextStyle style = title_style;
        style.color = to_color(theme_.foreground, is_active ? 0.92f : 0.62f);
        std::string label =
            !item.label.empty()
                ? item.label
                : (item.title.empty() ? std::string{"shell"} : item.title);
        const auto measure = [&](const std::string &text) {
            const auto measured = canvas.measure_text(text, style);
            return measured ? *measured : 0.0f;
        };
        const float max_text = std::max(0.0f, tab.width - 20.0f);
        float advance = measure(label);
        while (!label.empty() && advance > max_text) {
            label.pop_back();
            while (!label.empty() &&
                   (static_cast<unsigned char>(label.back()) & 0xc0u) ==
                       0x80u) {
                label.pop_back();
            }
            advance = measure(label);
        }
        if (metrics && !label.empty()) {
            const float baseline =
                tab_top + tab_height -
                (tab_height - metrics->line_height) * 0.5f -
                metrics->descent;
            (void)canvas.draw_text(tab.x + 10.0f, baseline, label, style);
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
    // litty always opens in its dark default theme, independent of the desktop
    // color-scheme. The light theme and Terminal::set_theme remain available
    // for a future settings layer.

    constexpr std::string_view latin = "JetBrainsMono Nerd Font Mono";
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
            "litty: could not load JetBrainsMono Nerd Font Mono / Noto Sans Mono CJK SC "
            "(install ttf-jetbrains-mono-nerd and noto-fonts-cjk)\n");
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
        if (Session *session = active_session(); session != nullptr) {
            session->blink_phase = true;
            if (!focused) {
                session->preedit.clear();
                session->preedit_cursor = -1;
            }
            if (changed && session->terminal != nullptr) {
                (void)session->terminal->send_focus(focused);
            }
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
        // Remember the floating content size only. Maximized, tiled and
        // fullscreen sizes are compositor-driven and must not replace the
        // normal size the user chose.
        if (!state.maximized && !state.fullscreen && !state.tiled) {
            const WindowSize size{state.width, state.height};
            if (valid_window_size(size) && size != window_size_) {
                window_size_ = size;
                window_size_dirty_ = true;
            }
        }
        if (changed && window_) {
            (void)window_->request_frame();
        }
    };

    window_size_ = load_window_size().value_or(default_window_size);
    auto window = Window::create(
        *app_,
        Window::Options{.width = window_size_.width,
                        .height = window_size_.height,
                        .title = "litty"},
        std::move(callbacks));
    if (!window) {
        std::fprintf(stderr, "litty: could not create the window\n");
        return 1;
    }
    window_ = std::make_unique<Window>(std::move(*window));
    // Match litty.desktop (and its theme icon) for Wayland/KDE window
    // association; libliui defaults the app id to "libliui".
    (void)window_->set_app_id("litty");
    (void)window_->set_decoration_mode(DecorationMode::client_side);
    (void)window_->set_transparent(true);
    (void)window_->set_background_blur(true);

    lap_ = std::make_unique<Lap>();
    LapOps ops;
    ops.write_pty = [this](std::string_view node,
                           std::string_view bytes) -> bool {
        Session *session = find_session(node);
        if (session == nullptr || !session->pty) {
            return false;
        }
        queue_pty_write(*session, bytes);
        return true;
    };
    ops.scroll = [this](std::string_view node,
                        const LapScrollCommand &command) -> bool {
        Session *session = find_session(node);
        if (session == nullptr) {
            return false;
        }
        apply_scroll(*session, command);
        return true;
    };
    ops.select = [this](std::string_view node,
                        const LapSelectionCommand &command) -> bool {
        Session *session = find_session(node);
        if (session == nullptr) {
            return false;
        }
        apply_selection(*session, command);
        return true;
    };
    ops.status = [this](std::string_view node)
        -> std::optional<TerminalStatus> {
        Session *session = find_session(node);
        if (session == nullptr || session->terminal == nullptr) {
            return std::nullopt;
        }
        return session->terminal->status();
    };
    ops.open_session =
        [this](std::string_view title, bool activate)
            -> std::optional<std::string> {
        if (sessions_.empty()) {
            return std::nullopt;
        }
        const std::size_t number = next_terminal_number_;
        std::string label;
        if (title.empty()) {
            label = "Agent " + std::to_string(number);
        } else {
            label.assign(title);
        }
        const std::string node_id =
            "litty.terminal." + std::to_string(number);
        Session *session = add_session(activate, node_id, label);
        if (session == nullptr) {
            return std::nullopt;
        }
        ++next_terminal_number_;
        return node_id;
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
    if (!lap_->start("0.1.0", options.agency_socket, *window_, *app_,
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
    // Coalesce resizes to at most one config write per 500 ms; a final flush
    // runs after the event loop returns.
    auto window_size_save = app_->add_timer(
        std::chrono::milliseconds(500), std::chrono::milliseconds(500),
        [this] { flush_window_size(); });
    if (window_size_save) {
        window_size_timer_.emplace(std::move(*window_size_save));
    }

    const auto loop = app_->run();
    flush_window_size();
    if (!loop) {
        std::fprintf(stderr, "litty: the event loop failed\n");
        return 1;
    }
    if (frame_failed_) {
        return 1;
    }
    return exit_code_;
}

void LittyApp::flush_window_size() {
    if (!window_size_dirty_) {
        return;
    }
    if (save_window_size(window_size_)) {
        window_size_dirty_ = false;
    }
}

} // namespace

int run(const Options &options) {
    LittyApp app;
    return app.run(options);
}

} // namespace litty
