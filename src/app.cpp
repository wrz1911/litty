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
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <sys/types.h>
#include <termios.h>
#include <unistd.h>
#include <utility>
#include <vector>

#include <libliui/core/application.hpp>
#include <libliui/core/canvas.hpp>
#include <libliui/core/font.h>
#include <libliui/core/input.hpp>
#include <libliui/core/layer.hpp>
#include <libliui/core/text_layout.hpp>
#include <libliui/core/window.hpp>
#include <libliui/unix/process.hpp>
#include <libliui/unix/unix.hpp>

#include <xkbcommon/xkbcommon-keysyms.h>

#include "keys.hpp"
#include "settings.hpp"
#include "lap.hpp"
#include "overlay_xun.hpp"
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
    void draw_chrome_backgrounds(Canvas &canvas);
    void render_cell_backgrounds(Canvas &canvas, const Snapshot &snap);
    void draw_window_background(Canvas &canvas, const Snapshot &snap,
                                float background_alpha);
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
                                   std::uint16_t rows,
                                   std::string_view cwd = {});
    [[nodiscard]] std::string session_cwd(const Session *session) const;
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
    void ensure_active_tab_visible();
    void close_tab_by_index(std::size_t index);
    [[nodiscard]] bool handle_top_bar_pointer(const PointerEvent &event);

    // Firefox-style tab strip layout. Slots on the right (+ and optional >)
    // are reserved so tabs never jump when hover reveals the + icon, and never
    // overlap the window minimize/maximize/close buttons.
    struct TabStripMetrics {
        float clip_x = 0.0f;
        float clip_right = 0.0f;
        float plus_x = 0.0f;        // + slot left edge (width 34)
        float prev_btn_x = 0.0f;    // < slot left edge (width 28, only when overflow)
        float next_btn_x = 0.0f;    // > slot left edge (width 28, only when overflow)
        float tab_width = 160.0f;
        float slot_width = 165.0f;  // tab_width + gap
        float max_scroll = 0.0f;
        bool overflow = false;
    };
    struct TabItemRect {
        std::size_t index = 0;
        float x = 0.0f;
        float width = 0.0f;
        bool visible = false;        // intersects the clip region
        bool close_visible = false;  // close button fully inside clip region
    };
    [[nodiscard]] TabStripMetrics tab_strip_metrics() const;
    [[nodiscard]] std::vector<TabItemRect> tab_item_rects() const;
    void clamp_tab_scroll();
    void scroll_tabs_by(float delta);
    void ensure_tab_visible(std::size_t index);

    // Hover animation timer (shared by + fade/scale and tab strip scroll).
    void ensure_ui_anim_timer();
    void tick_ui_anim();
    static void ui_anim_stop_task(void *userdata);
    void update_pointer_hover(const PointerEvent &event);
    void update_cursor_shape(float x, float y, bool in_top_bar);

    // Overlay context menu & settings panel rendered via Xun (巽为风) engine.
    [[nodiscard]] std::vector<OverlayMenuItem> overlay_menu_items() const;
    [[nodiscard]] OverlayInputs current_overlay_inputs() const;
    void refresh_overlay_plan();
    void draw_overlay(Canvas &canvas);
    void open_terminal_menu(float x, float y);
    void open_tab_menu(float x, float y, std::size_t tab_index);
    void close_context_menu();
    void run_context_menu_action(const std::string &id, std::size_t tab_index);
    void open_settings();
    void close_settings();
    void apply_settings_now();
    void update_opacity_drag(float screen_x);
    void sync_color_scheme_watch();
    void draw_top_bar_tooltip(Canvas &canvas);
    void open_search_bar();
    void close_search_bar();
    void run_search_step(int direction);
    void draw_search_bar(Canvas &canvas);
    [[nodiscard]] bool handle_search_pointer(const PointerEvent &event);
    void confirm_paste_now();
    void cancel_paste_now();
    void sync_primary_selection();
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

    // Tab strip scrolling & hover-reveal "+" animation state.
    float tab_scroll_current_ = 0.0f;
    float tab_scroll_target_ = 0.0f;
    float plus_alpha_ = 0.58f;
    float plus_scale_ = 0.85f;
    bool pointer_over_plus_ = false;
    bool pointer_in_window_ = false;
    bool plus_pressed_ = false;
    float pointer_x_ = 0.0f;
    float pointer_y_ = 0.0f;
    std::optional<EventSource> ui_anim_timer_;
    bool ui_anim_stop_posted_ = false;

    // Context menu & settings panel state (rendered by Xun engine).
    bool context_menu_open_ = false;
    float context_menu_x_ = 0.0f;
    float context_menu_y_ = 0.0f;
    std::string menu_hover_id_;
    std::size_t context_menu_tab_ = 0;
    bool context_menu_is_tab_ = false;
    bool settings_open_ = false;
    bool opacity_dragging_ = false;
    Settings settings_{};
    OverlayXun xun_overlay_;
    float overlay_ox_ = 0.0f;
    float overlay_oy_ = 0.0f;
    bool active_light_theme_ = false;
    float switch_blur_anim_ = 1.0f;
    float switch_blink_anim_ = 1.0f;
    float switch_primary_anim_ = 1.0f;
    float switch_paste_anim_ = 1.0f;
    std::optional<EventSource> color_scheme_watch_;
    std::unique_ptr<libliui::core::Layer> bg_layer_;

    // Compact find bar & multi-line paste confirmation state.
    bool search_bar_open_ = false;
    std::string search_query_;
    bool paste_confirm_open_ = false;
    std::string pending_paste_text_;
    std::string paste_confirm_preview_;
    int paste_confirm_lines_ = 0;

    // Applied pointer cursor shape cache.
    libliui::core::Cursor applied_cursor_ = libliui::core::Cursor::arrow;
    bool cursor_initialized_ = false;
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
    // Background opacity is applied once to a pre-composed opaque background
    // layer so every background pixel (tab bar, corners, tab pills, scrollback)
    // has the exact requested alpha without layer-over-layer alpha build-up.
    const float background_alpha =
        std::clamp(settings_.background_opacity, min_bg_opacity, max_bg_opacity) /
        100.0f;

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
    draw_window_background(canvas, snap, background_alpha);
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
    if (paste_confirm_open_) {
        if (event.pressed) {
            if (event.keysym == XKB_KEY_Return || event.keysym == XKB_KEY_KP_Enter) {
                confirm_paste_now();
            } else if (event.keysym == XKB_KEY_Escape) {
                cancel_paste_now();
            }
        }
        return;
    }
    if (settings_open_) {
        if (event.pressed && event.keysym == XKB_KEY_Escape) {
            close_settings();
        }
        return; // Settings modal swallows terminal input until closed.
    }
    if (context_menu_open_) {
        if (!event.pressed) {
            return;
        }
        const auto items = overlay_menu_items();
        auto item_at_id = [&](const std::string &hid) -> int {
            for (std::size_t i = 0; i < items.size(); ++i) {
                if (("item:" + items[i].id) == hid) {
                    return static_cast<int>(i);
                }
            }
            return -1;
        };
        auto is_selectable = [&](int i) {
            return i >= 0 && i < static_cast<int>(items.size()) &&
                   items[i].enabled && !items[i].separator;
        };
        if (event.keysym == XKB_KEY_Escape) {
            close_context_menu();
            return;
        }
        if (event.keysym == XKB_KEY_Up || event.keysym == XKB_KEY_Down) {
            const int dir = event.keysym == XKB_KEY_Down ? 1 : -1;
            int idx = item_at_id(menu_hover_id_);
            for (std::size_t step = 0; step < items.size() + 1; ++step) {
                const int n = static_cast<int>(items.size());
                idx = (idx < 0) ? (dir > 0 ? 0 : n - 1) : (((idx + dir) % n + n) % n);
                if (is_selectable(idx)) {
                    menu_hover_id_ = "item:" + items[idx].id;
                    refresh_overlay_plan();
                    if (window_) (void)window_->request_frame();
                    break;
                }
            }
            return;
        }
        if (event.keysym == XKB_KEY_Return || event.keysym == XKB_KEY_KP_Enter) {
            const int idx = item_at_id(menu_hover_id_);
            if (is_selectable(idx)) {
                const std::string id = items[idx].id;
                const std::size_t tab_idx = context_menu_tab_;
                close_context_menu();
                run_context_menu_action(id, tab_idx);
            } else {
                close_context_menu();
            }
            return;
        }
        switch (event.keysym) {
        case XKB_KEY_Control_L: case XKB_KEY_Control_R:
        case XKB_KEY_Shift_L: case XKB_KEY_Shift_R:
        case XKB_KEY_Alt_L: case XKB_KEY_Alt_R:
        case XKB_KEY_Super_L: case XKB_KEY_Super_R:
            return;
        default:
            close_context_menu();
            break;
        }
    }
    // Ctrl+Shift+F toggles the compact find bar.
    const bool k_shift = (event.mods & libliui::core::modifier_shift) != 0;
    const bool k_ctrl = (event.mods & libliui::core::modifier_ctrl) != 0;
    const bool k_alt = (event.mods & libliui::core::modifier_alt) != 0;
    const bool k_super = (event.mods & libliui::core::modifier_super) != 0;
    if (event.pressed && k_ctrl && k_shift && !k_alt && !k_super &&
        (event.keysym == XKB_KEY_F || event.keysym == XKB_KEY_f)) {
        if (search_bar_open_) close_search_bar(); else open_search_bar();
        return;
    }
    if (search_bar_open_) {
        if (!event.pressed) {
            return;
        }
        if (event.keysym == XKB_KEY_Escape) {
            close_search_bar();
            return;
        }
        if (event.keysym == XKB_KEY_Return || event.keysym == XKB_KEY_KP_Enter) {
            run_search_step(k_shift ? -1 : 1);
            return;
        }
        if (event.keysym == XKB_KEY_Down || event.keysym == XKB_KEY_Up) {
            run_search_step(event.keysym == XKB_KEY_Down ? 1 : -1);
            return;
        }
        if (event.keysym == XKB_KEY_BackSpace) {
            if (!search_query_.empty()) {
                search_query_.pop_back();
                while (!search_query_.empty() &&
                       (static_cast<unsigned char>(search_query_.back()) & 0xc0u) == 0x80u) {
                    search_query_.pop_back();
                }
                if (Session *s = active_session(); s != nullptr && s->terminal != nullptr) {
                    s->terminal->set_search(search_query_);
                }
                if (window_) (void)window_->request_frame();
            }
            return;
        }
        if (!k_ctrl && !k_alt && !k_super && !event.text.empty()) {
            std::string clean;
            for (unsigned char ch : event.text) {
                if (ch >= 0x20 && ch != 0x7f) clean.push_back(static_cast<char>(ch));
            }
            if (!clean.empty()) {
                search_query_ += clean;
                if (search_query_.size() > 512) {
                    search_query_.resize(512);
                }
                if (Session *s = active_session(); s != nullptr && s->terminal != nullptr) {
                    s->terminal->set_search(search_query_);
                }
                if (window_) (void)window_->request_frame();
            }
            return;
        }
    }
    // Alt+1..8 switch to tab N, Alt+9 switch to last tab (Firefox convention).
    if (event.pressed && event.mods == libliui::core::modifier_alt &&
        event.keysym >= XKB_KEY_1 && event.keysym <= XKB_KEY_9) {
        std::size_t idx = static_cast<std::size_t>(event.keysym - XKB_KEY_1);
        if (event.keysym == XKB_KEY_9) {
            idx = sessions_.empty() ? 0 : sessions_.size() - 1;
        }
        if (idx < sessions_.size()) {
            activate_session(idx);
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
    if (event.pressed && event.keysym == XKB_KEY_comma && ctrl && !shift && !alt && !super) {
        if (settings_open_) close_settings(); else open_settings();
        return;
    }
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
    if (search_bar_open_) {
        return;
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
    using libliui::core::PointerButton;
    using libliui::core::PointerEventType;
    const bool press = event.type == PointerEventType::press;
    const bool release = event.type == PointerEventType::release;
    const bool left = event.button == PointerButton::left;
    const bool right = event.button == PointerButton::right;
    const bool middle = event.button == PointerButton::middle;

    update_pointer_hover(event);

    if (window_ == nullptr) {
        return;
    }

    // 0. Multi-line paste confirmation modal has highest pointer priority.
    if (paste_confirm_open_) {
        if (event.type == PointerEventType::move ||
            event.type == PointerEventType::enter) {
            bool inside = false;
            const std::string hid = xun_overlay_.hit_id(
                event.x, event.y, overlay_ox_, overlay_oy_, inside);
            if (hid != menu_hover_id_) {
                menu_hover_id_ = hid;
                refresh_overlay_plan();
            }
            (void)window_->set_cursor(hid.rfind("paste:", 0) == 0
                                          ? libliui::core::Cursor::pointer
                                          : libliui::core::Cursor::arrow);
            (void)window_->request_frame();
            return;
        }
        if (press) {
            bool inside = false;
            const std::string hid = xun_overlay_.hit_id(
                event.x, event.y, overlay_ox_, overlay_oy_, inside);
            if (!inside || hid == "paste:cancel") {
                cancel_paste_now();
                return;
            }
            if (left && hid == "paste:ok") {
                confirm_paste_now();
                return;
            }
        }
        return;
    }

    // 1. Settings modal has highest pointer priority.
    if (settings_open_) {
        // Active slider drag: Wayland implicit pointer grab delivers move and
        // release to this window even if the cursor leaves the panel bounds.
        if (opacity_dragging_) {
            if (event.type == PointerEventType::move) {
                update_opacity_drag(event.x);
                return;
            }
            if (release) {
                opacity_dragging_ = false;
                (void)save_settings(settings_);
                refresh_overlay_plan();
                (void)window_->request_frame();
                return;
            }
        }
        if (event.type == PointerEventType::move ||
            event.type == PointerEventType::enter) {
            bool inside = false;
            const std::string hid = xun_overlay_.hit_id(
                event.x, event.y, overlay_ox_, overlay_oy_, inside);
            if (hid != menu_hover_id_) {
                menu_hover_id_ = hid;
                refresh_overlay_plan();
            }
            (void)window_->set_cursor(hid.empty()
                                          ? libliui::core::Cursor::arrow
                                          : libliui::core::Cursor::pointer);
            (void)window_->request_frame();
            return;
        }
        if (event.type == PointerEventType::leave) {
            if (!menu_hover_id_.empty()) {
                menu_hover_id_.clear();
                refresh_overlay_plan();
                (void)window_->request_frame();
            }
            return;
        }
        if (press) {
            bool inside = false;
            const std::string hid = xun_overlay_.hit_id(
                event.x, event.y, overlay_ox_, overlay_oy_, inside);
            if (!inside) {
                close_settings();
                return;
            }
            if (left && !hid.empty()) {
                if (hid == "theme:0" || hid == "theme:1" || hid == "theme:2") {
                    settings_.theme_mode = hid.back() - '0';
                    apply_settings_now();
                    (void)save_settings(settings_);
                    refresh_overlay_plan();
                } else if (hid == "sw:blur") {
                    settings_.blur = !settings_.blur;
                    apply_settings_now();
                    (void)save_settings(settings_);
                    ensure_ui_anim_timer();
                    refresh_overlay_plan();
                } else if (hid == "sw:blink") {
                    settings_.cursor_blink = !settings_.cursor_blink;
                    (void)save_settings(settings_);
                    ensure_ui_anim_timer();
                    refresh_overlay_plan();
                } else if (hid == "fs:dec" || hid == "fs:inc") {
                    float fs = settings_.font_size +
                               (hid == "fs:inc" ? 1.0f : -1.0f);
                    settings_.font_size = std::clamp(fs, min_font_size, max_font_size);
                    apply_settings_now();
                    (void)save_settings(settings_);
                    refresh_overlay_plan();
                } else if (hid == "sw:auto_primary") {
                    settings_.auto_primary = !settings_.auto_primary;
                    (void)save_settings(settings_);
                    ensure_ui_anim_timer();
                    refresh_overlay_plan();
                } else if (hid == "sw:paste_confirm") {
                    settings_.paste_confirm = !settings_.paste_confirm;
                    (void)save_settings(settings_);
                    ensure_ui_anim_timer();
                    refresh_overlay_plan();
                } else if (hid == "sh:cycle") {
                    const auto choices = shell_choices();
                    std::size_t cur = 0;
                    for (std::size_t i = 0; i < choices.size(); ++i) {
                        if (choices[i].second == settings_.shell) {
                            cur = i;
                            break;
                        }
                    }
                    settings_.shell = choices[(cur + 1) % choices.size()].second;
                    (void)save_settings(settings_);
                    refresh_overlay_plan();
                } else if (hid == "rb:dec" || hid == "rb:inc") {
                    settings_.scrollback_mb = std::clamp(
                        settings_.scrollback_mb +
                            (hid == "rb:inc" ? scrollback_step_mb
                                             : -scrollback_step_mb),
                        min_scrollback_mb, max_scrollback_mb);
                    apply_settings_now();
                    (void)save_settings(settings_);
                    refresh_overlay_plan();
                } else if (hid == "op:dec" || hid == "op:inc") {
                    settings_.background_opacity = std::clamp(
                        settings_.background_opacity +
                            (hid == "op:inc" ? bg_opacity_step : -bg_opacity_step),
                        min_bg_opacity, max_bg_opacity);
                    apply_settings_now();
                    (void)save_settings(settings_);
                    refresh_overlay_plan();
                } else if (hid == "op:slider") {
                    opacity_dragging_ = true;
                    update_opacity_drag(event.x);
                } else if (hid == "st:close") {
                    close_settings();
                    return;
                }
            }
            (void)window_->request_frame();
            return;
        }
        return; // Release/scroll inside settings modal never reaches PTY.
    }

    // 2. Context menu captures pointer via Xun hit_test.
    if (context_menu_open_) {
        if (event.type == PointerEventType::move ||
            event.type == PointerEventType::enter) {
            bool inside = false;
            std::string hid = xun_overlay_.hit_id(
                event.x, event.y, overlay_ox_, overlay_oy_, inside);
            if (hid.rfind("item:", 0) != 0) {
                hid.clear();
            } else {
                const auto items = overlay_menu_items();
                const std::string action = hid.substr(5);
                for (const auto &it : items) {
                    if (it.id == action && (!it.enabled || it.separator)) {
                        hid.clear();
                        break;
                    }
                }
            }
            if (hid != menu_hover_id_) {
                menu_hover_id_ = hid;
                refresh_overlay_plan();
            }
            (void)window_->request_frame();
            return;
        }
        if (event.type == PointerEventType::leave) {
            if (!menu_hover_id_.empty()) {
                menu_hover_id_.clear();
                refresh_overlay_plan();
                (void)window_->request_frame();
            }
            return;
        }
        if (event.type == PointerEventType::scroll) {
            return;
        }
        if (press) {
            bool inside = false;
            const std::string hid = xun_overlay_.hit_id(
                event.x, event.y, overlay_ox_, overlay_oy_, inside);
            if (!inside) {
                close_context_menu();
                if (right && event.y >= theme_.top_bar_height) {
                    open_terminal_menu(event.x, event.y);
                }
                return;
            }
            if (left && hid.rfind("item:", 0) == 0) {
                const std::string action = hid.substr(5);
                const auto items = overlay_menu_items();
                for (const auto &it : items) {
                    if (it.id == action && it.enabled && !it.separator) {
                        const std::size_t tab_idx = context_menu_tab_;
                        close_context_menu();
                        run_context_menu_action(action, tab_idx);
                        return;
                    }
                }
            }
            (void)window_->request_frame();
            return;
        }
        if (release) {
            return;
        }
    }

    if (release && plus_pressed_) {
        plus_pressed_ = false;
        (void)window_->request_frame();
    }

    // 2. Window chrome (top bar and bottom bar).
    const bool in_top_bar = event.y >= 0.0f && event.y < theme_.top_bar_height;
    if (in_top_bar) {
        if (press) {
            const float control = theme_.control_width;
            const float close_x = window_width_ - control;
            const float maximize_x = close_x - control;
            const float minimize_x = maximize_x - control;
            if (left) {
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
            if (handle_top_bar_pointer(event)) {
                update_cursor_shape(event.x, event.y, true);
                return;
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
                if (edges != 0) {
                    (void)window_->resize(edges);
                    return;
                }
            }
            if (left) {
                if (event.click_count >= 2) {
                    (void)window_->toggle_maximize();
                } else {
                    (void)window_->move();
                }
                return;
            }
        } else if (event.type == PointerEventType::scroll) {
            const TabStripMetrics m = tab_strip_metrics();
            if (m.overflow) {
                const float delta = event.scroll_y != 0.0f
                                        ? event.scroll_y
                                        : event.scroll_x;
                scroll_tabs_by(delta);
            }
        }
        update_cursor_shape(event.x, event.y, true);
        return;
    }

    const float bottom_top =
        window_height_ -
        (bottom_bar_visible() ? theme_.bottom_bar_height : 0.0f);
    if (event.y >= bottom_top || event.x < 0.0f || event.y < 0.0f ||
        event.x >= window_width_ || event.y >= window_height_) {
        update_cursor_shape(event.x, event.y, false);
        return;
    }
    if (pending_authorization_) {
        return;
    }
    if (handle_search_pointer(event)) {
        return;
    }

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
    const bool tracking = terminal_->mouse_tracking();
    const bool shift_held =
        (event.mods & libliui::core::modifier_shift) != 0;
    const bool local_context = !tracking || (shift_held && !terminal_->mouse_shift_capture());

    // Right-click opens the context menu (Shift+right-click also works in TUI apps).
    if (press && right && local_context) {
        selecting_ = false;
        open_terminal_menu(event.x, event.y);
        return;
    }
    // Middle-click pastes PRIMARY selection into the terminal.
    if (press && middle && local_context) {
        (void)window_->request_paste_text_primary();
        return;
    }
    if (press && left) {
        // Clear menu state safety (already closed above if open).
        (void)middle;
    }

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
        if (event.click_count >= 2) {
            sync_primary_selection();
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
        sync_primary_selection();
        if (window_) {
            (void)window_->request_frame();
        }
    }
    update_cursor_shape(event.x, event.y, false);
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
    if (pending_authorization_ || settings_open_) {
        return;
    }
    if (search_bar_open_) {
        std::string clean;
        for (unsigned char ch : event.text) {
            if ((ch >= 0x20 && ch != 0x7f) || ch >= 0x80) {
                clean.push_back(static_cast<char>(ch));
            }
        }
        if (!clean.empty()) {
            search_query_ += clean;
            if (search_query_.size() > 512) search_query_.resize(512);
            if (session->terminal != nullptr) {
                session->terminal->set_search(search_query_);
            }
        }
        if (window_) (void)window_->request_frame();
        return;
    }
    if (event.text.empty()) {
        return;
    }
    std::string_view body = event.text;
    while (!body.empty() && (body.back() == '\n' || body.back() == '\r')) {
        body.remove_suffix(1);
    }
    if (settings_.paste_confirm && !body.empty() &&
        (body.find('\n') != std::string_view::npos ||
         body.find('\r') != std::string_view::npos)) {
        paste_confirm_open_ = true;
        pending_paste_text_.assign(event.text);
        int lines = 1;
        for (char c : body) {
            if (c == '\n') ++lines;
        }
        paste_confirm_lines_ = lines;
        std::string prev;
        int kept_lines = 1;
        for (unsigned char ch : body) {
            if (prev.size() >= 200) break;
            if (ch == '\n') {
                if (kept_lines >= 4) break;
                ++kept_lines;
                prev.push_back('\n');
            } else if (ch >= 0x20 || ch == '\t') {
                prev.push_back(static_cast<char>(ch));
            }
        }
        if (body.size() > prev.size()) {
            prev += "\n…";
        }
        paste_confirm_preview_ = prev;
        menu_hover_id_.clear();
        refresh_overlay_plan();
        if (window_) (void)window_->request_frame();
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
    if (pending_authorization_ || paste_confirm_open_ || settings_open_) {
        return;
    }
    if (search_bar_open_) {
        std::string clean;
        for (unsigned char ch : event.commit) {
            if ((ch >= 0x20 && ch != 0x7f) || ch >= 0x80) {
                clean.push_back(static_cast<char>(ch));
            }
        }
        if (!clean.empty()) {
            search_query_ += clean;
            if (search_query_.size() > 512) search_query_.resize(512);
            session->terminal->set_search(search_query_);
        }
        session->preedit.clear();
        session->preedit_cursor = -1;
        if (window_) (void)window_->request_frame();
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
    if (!settings_.cursor_blink || !focused_ || !cursor_blinking_) {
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

std::string LittyApp::session_cwd(const Session *session) const {
    if (session == nullptr || !session->pty || session->pty->fd() < 0) {
        return {};
    }
    int32_t pid = ::tcgetpgrp(session->pty->fd());
    if (pid <= 0) {
        pid = session->pty->pid();
    }
    if (pid <= 0) {
        return {};
    }
    ::libliui::unix::ProcessInfo info{};
    if (!::libliui::unix::process_read(pid, info) || info.cwd.empty()) {
        return {};
    }
    std::error_code ec;
    if (!std::filesystem::is_directory(info.cwd, ec) || ec) {
        return {};
    }
    return info.cwd;
}

bool LittyApp::start_shell(Session &session, std::uint16_t cols,
                           std::uint16_t rows, std::string_view cwd) {
    PtySessionOptions options{};
    options.rows = rows;
    options.cols = cols;
    options.env = child_environment();
    if (!settings_.shell.empty() &&
        ::access(settings_.shell.c_str(), X_OK) == 0) {
        options.program = settings_.shell;
    }
    if (!cwd.empty()) {
        std::error_code ec;
        if (std::filesystem::is_directory(std::string(cwd), ec) && !ec) {
            options.cwd.assign(cwd);
            const std::string pwd_entry = "PWD=" + std::string(cwd);
            bool replaced = false;
            for (auto &entry : options.env) {
                if (entry.rfind("PWD=", 0) == 0) {
                    entry = pwd_entry;
                    replaced = true;
                    break;
                }
            }
            if (!replaced) {
                options.env.push_back(pwd_entry);
            }
        }
    }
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
    ensure_tab_visible(index);
    if (Session *current = active_session(); current != nullptr) {
        current->blink_phase = true;
        if (search_bar_open_ && !search_query_.empty() && current->terminal != nullptr) {
            current->terminal->set_search(search_query_);
        }
        if (lap_) {
            lap_->set_active_node(current->node_id);
        }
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
    if (lap_) {
        if (const Session *cur = active_session()) {
            lap_->set_active_node(cur->node_id);
        }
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
    const std::string inherit_cwd = session_cwd(active_session());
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
    raw->terminal->set_scrollback_bytes(
        static_cast<std::size_t>(settings_.scrollback_mb) * 1024u * 1024u);
    sessions_.push_back(std::move(session));
    if (!start_shell(*raw, cols_, rows_, inherit_cwd)) {
        if (first) {
            fail("could not start the shell");
        }
        remove_session(raw);
        return nullptr;
    }
    if (activate) {
        active_ = sessions_.size() - 1;
        ensure_active_tab_visible();
        if (search_bar_open_ && !search_query_.empty() && raw->terminal != nullptr) {
            raw->terminal->set_search(search_query_);
        }
    }
    clamp_tab_scroll();
    if (window_) {
        (void)window_->request_frame();
    }
    return raw;
}

namespace {
constexpr float kPlusSlotWidth = 34.0f;
constexpr float kArrowSlotWidth = 28.0f;
constexpr float kTabGap = 5.0f;
constexpr float kTabStartInset = 10.0f;
constexpr float kMinTabWidth = 110.0f;
constexpr float kMaxTabWidth = 200.0f;

} // namespace

LittyApp::TabStripMetrics LittyApp::tab_strip_metrics() const {
    TabStripMetrics m{};
    const float control = theme_.control_width;
    const float minimize_left = window_width_ - 3.0f * control;
    const float right_plus_x = std::max(0.0f, minimize_left - kPlusSlotWidth);
    const float avail0 = std::max(0.0f, right_plus_x - kTabStartInset);
    const std::size_t count = sessions_.size();
    const float count_f = count > 0 ? static_cast<float>(count) : 1.0f;
    const float ideal = count > 0
        ? std::clamp((avail0 - (kTabGap * (count_f - 1.0f))) / count_f, kMinTabWidth, kMaxTabWidth)
        : 160.0f;
    m.tab_width = ideal;
    m.slot_width = ideal + kTabGap;
    const float content_w = count > 0 ? count_f * m.slot_width - kTabGap : 0.0f;
    m.overflow = content_w > avail0 + 0.5f;
    if (m.overflow) {
        m.plus_x = right_plus_x;
        m.clip_x = kArrowSlotWidth;
        m.prev_btn_x = 0.0f;
        m.next_btn_x = right_plus_x - kArrowSlotWidth;
        m.clip_right = m.next_btn_x;
        const float clip_w = std::max(0.0f, m.clip_right - m.clip_x);
        m.max_scroll = std::max(0.0f, content_w - clip_w);
    } else {
        // "+" sits right after the last tab, clearly visible in context.
        m.plus_x = std::min(right_plus_x, kTabStartInset + content_w + 6.0f);
        m.clip_x = kTabStartInset;
        m.prev_btn_x = 0.0f;
        m.next_btn_x = 0.0f;
        m.clip_right = m.plus_x;
        m.max_scroll = 0.0f;
    }
    return m;
}

std::vector<LittyApp::TabItemRect> LittyApp::tab_item_rects() const {
    std::vector<TabItemRect> out;
    if (sessions_.empty() || window_width_ <= 0.0f) {
        return out;
    }
    const TabStripMetrics m = tab_strip_metrics();
    const float scroll = m.overflow
        ? std::clamp(tab_scroll_current_, 0.0f, m.max_scroll)
        : 0.0f;
    out.reserve(sessions_.size());
    for (std::size_t i = 0; i < sessions_.size(); ++i) {
        TabItemRect r{};
        r.index = i;
        r.x = m.clip_x + static_cast<float>(i) * m.slot_width - scroll;
        r.width = m.tab_width;
        r.visible = (r.x + r.width > m.clip_x + 1.0f) && (r.x < m.clip_right - 1.0f);
        const float close_cx = r.x + r.width - 14.0f;
        r.close_visible = r.visible &&
            (close_cx - 8.0f >= m.clip_x) && (close_cx + 8.0f <= m.clip_right);
        out.push_back(r);
    }
    return out;
}

void LittyApp::clamp_tab_scroll() {
    const TabStripMetrics m = tab_strip_metrics();
    if (!m.overflow) {
        tab_scroll_target_ = 0.0f;
        tab_scroll_current_ = 0.0f;
        return;
    }
    tab_scroll_target_ = std::clamp(tab_scroll_target_, 0.0f, m.max_scroll);
    tab_scroll_current_ = std::clamp(tab_scroll_current_, 0.0f, m.max_scroll);
}

void LittyApp::scroll_tabs_by(float delta) {
    const TabStripMetrics m = tab_strip_metrics();
    if (!m.overflow) {
        return;
    }
    tab_scroll_target_ = std::clamp(tab_scroll_target_ + delta, 0.0f, m.max_scroll);
    ensure_ui_anim_timer();
    if (window_) {
        (void)window_->request_frame();
    }
}

void LittyApp::ensure_tab_visible(std::size_t index) {
    if (index >= sessions_.size()) {
        return;
    }
    const TabStripMetrics m = tab_strip_metrics();
    if (!m.overflow) {
        tab_scroll_target_ = 0.0f;
        return;
    }
    const float clip_w = m.clip_right - m.clip_x;
    const float left = static_cast<float>(index) * m.slot_width;
    const float right = left + m.tab_width;
    float target = tab_scroll_target_;
    if (left < target) {
        target = left;
    } else if (right > target + clip_w) {
        target = right - clip_w;
    }
    tab_scroll_target_ = std::clamp(target, 0.0f, m.max_scroll);
    ensure_ui_anim_timer();
}

void LittyApp::ensure_active_tab_visible() {
    ensure_tab_visible(active_);
}

void LittyApp::close_tab_by_index(std::size_t index) {
    if (index >= sessions_.size()) {
        return;
    }
    schedule_session_close(*sessions_[index]);
    if (window_) {
        (void)window_->request_frame();
    }
}

bool LittyApp::handle_top_bar_pointer(const PointerEvent &event) {
    if (window_ == nullptr || event.type != libliui::core::PointerEventType::press) {
        return false;
    }
    using libliui::core::PointerButton;
    const bool left = event.button == PointerButton::left;
    const bool right = event.button == PointerButton::right;
    const bool middle = event.button == PointerButton::middle;
    const TabStripMetrics m = tab_strip_metrics();

    // "+" slot (always reserved, icon revealed on hover).
    if (event.x >= m.plus_x && event.x < m.plus_x + kPlusSlotWidth) {
        if (left) {
            plus_pressed_ = true;
            (void)add_session(true);
            ensure_ui_anim_timer();
        }
        return true;
    }

    if (m.overflow) {
        const float step = std::max(120.0f, (m.clip_right - m.clip_x) * 0.6f);
        if (event.x >= m.prev_btn_x && event.x < m.prev_btn_x + kArrowSlotWidth) {
            if (left) {
                scroll_tabs_by(-step);
            }
            return true;
        }
        if (event.x >= m.next_btn_x && event.x < m.next_btn_x + kArrowSlotWidth) {
            if (left) {
                scroll_tabs_by(step);
            }
            return true;
        }
    }

    if (event.x >= m.clip_x && event.x < m.clip_right) {
        for (const TabItemRect &item : tab_item_rects()) {
            if (!item.visible) {
                continue;
            }
            const float left_bound = std::max(item.x, m.clip_x);
            const float right_bound = std::min(item.x + item.width, m.clip_right);
            if (event.x < left_bound || event.x >= right_bound) {
                continue;
            }
            const float close_left = item.x + item.width - 28.0f;
            const float close_right = item.x + item.width - 4.0f;
            if (left && item.close_visible &&
                event.x >= close_left && event.x <= close_right) {
                close_tab_by_index(item.index);
                return true;
            }
            if (middle) {
                close_tab_by_index(item.index);
                return true;
            }
            if (right) {
                open_tab_menu(event.x, event.y, item.index);
                return true;
            }
            if (left) {
                activate_session(item.index);
                return true;
            }
        }
    }
    return false;
}

void LittyApp::ensure_ui_anim_timer() {
    if (ui_anim_timer_ || app_ == nullptr) {
        return;
    }
    auto timer = app_->add_timer(
        std::chrono::milliseconds(16), std::chrono::milliseconds(16),
        [this] { tick_ui_anim(); });
    if (!timer) {
        return;
    }
    ui_anim_stop_posted_ = false;
    ui_anim_timer_.emplace(std::move(*timer));
}

void LittyApp::tick_ui_anim() {
    const float target_alpha = pointer_over_plus_ ? 1.0f : 0.58f;
    plus_alpha_ += (target_alpha - plus_alpha_) * 0.28f;
    if (std::abs(target_alpha - plus_alpha_) < 0.01f) {
        plus_alpha_ = target_alpha;
    }
    plus_scale_ = 0.92f + 0.14f * plus_alpha_;

    tab_scroll_current_ +=
        (tab_scroll_target_ - tab_scroll_current_) * 0.32f;
    if (std::abs(tab_scroll_target_ - tab_scroll_current_) < 0.4f) {
        tab_scroll_current_ = tab_scroll_target_;
    }

    if (window_) {
        (void)window_->request_frame();
    }

    const float blur_t = settings_.blur ? 1.0f : 0.0f;
    switch_blur_anim_ += (blur_t - switch_blur_anim_) * 0.28f;
    if (std::abs(blur_t - switch_blur_anim_) < 0.01f) switch_blur_anim_ = blur_t;
    const float blink_t = settings_.cursor_blink ? 1.0f : 0.0f;
    switch_blink_anim_ += (blink_t - switch_blink_anim_) * 0.28f;
    if (std::abs(blink_t - switch_blink_anim_) < 0.01f) switch_blink_anim_ = blink_t;
    const float primary_t = settings_.auto_primary ? 1.0f : 0.0f;
    switch_primary_anim_ += (primary_t - switch_primary_anim_) * 0.28f;
    if (std::abs(primary_t - switch_primary_anim_) < 0.01f) switch_primary_anim_ = primary_t;
    const float paste_t = settings_.paste_confirm ? 1.0f : 0.0f;
    switch_paste_anim_ += (paste_t - switch_paste_anim_) * 0.28f;
    if (std::abs(paste_t - switch_paste_anim_) < 0.01f) switch_paste_anim_ = paste_t;

    const bool done = (plus_alpha_ == target_alpha) &&
                      (tab_scroll_current_ == tab_scroll_target_) &&
                      (switch_blur_anim_ == blur_t) &&
                      (switch_blink_anim_ == blink_t) &&
                      (switch_primary_anim_ == primary_t) &&
                      (switch_paste_anim_ == paste_t);
    if (done && !ui_anim_stop_posted_ && app_ != nullptr) {
        ui_anim_stop_posted_ = true;
        (void)app_->post(&LittyApp::ui_anim_stop_task, this);
    }
}

void LittyApp::ui_anim_stop_task(void *userdata) {
    auto *self = static_cast<LittyApp *>(userdata);
    if (self == nullptr) {
        return;
    }
    self->ui_anim_stop_posted_ = false;
    const float target_alpha = self->pointer_over_plus_ ? 1.0f : 0.58f;
    const bool plus_done = std::abs(self->plus_alpha_ - target_alpha) < 1e-6f;
    const float blur_t = self->settings_.blur ? 1.0f : 0.0f;
    const float blink_t = self->settings_.cursor_blink ? 1.0f : 0.0f;
    const float primary_t = self->settings_.auto_primary ? 1.0f : 0.0f;
    const float paste_t = self->settings_.paste_confirm ? 1.0f : 0.0f;
    const bool scroll_done =
        std::abs(self->tab_scroll_target_ - self->tab_scroll_current_) < 1e-6f &&
        std::abs(self->switch_blur_anim_ - blur_t) < 1e-6f &&
        std::abs(self->switch_blink_anim_ - blink_t) < 1e-6f &&
        std::abs(self->switch_primary_anim_ - primary_t) < 1e-6f &&
        std::abs(self->switch_paste_anim_ - paste_t) < 1e-6f;
    // Never destroy the timer from its own callback; if new motion resumed
    // meanwhile, keep it running.
    if (plus_done && scroll_done) {
        self->ui_anim_timer_.reset();
    }
}

void LittyApp::update_pointer_hover(const PointerEvent &event) {
    using libliui::core::PointerEventType;
    if (event.type == PointerEventType::leave) {
        pointer_in_window_ = false;
        pointer_over_plus_ = false;
    } else {
        pointer_x_ = event.x;
        pointer_y_ = event.y;
        pointer_in_window_ =
            event.x >= 0.0f && event.x < window_width_ &&
            event.y >= 0.0f && event.y < window_height_;
        const TabStripMetrics m = tab_strip_metrics();
        pointer_over_plus_ =
            pointer_in_window_ && !context_menu_open_ &&
            event.x >= m.plus_x && event.x < m.plus_x + kPlusSlotWidth &&
            event.y >= 0.0f && event.y < theme_.top_bar_height;
    }
    const float target_alpha = pointer_over_plus_ ? 1.0f : 0.0f;
    if (std::abs(target_alpha - plus_alpha_) > 1e-4f) {
        ensure_ui_anim_timer();
    }
}

void LittyApp::update_cursor_shape(float x, float y, bool in_top_bar) {
    if (window_ == nullptr) {
        return;
    }
    libliui::core::Cursor target = libliui::core::Cursor::arrow;
    if (!context_menu_open_) {
        if (in_top_bar) {
            const TabStripMetrics m = tab_strip_metrics();
            bool interactive = (x >= m.plus_x && x < m.plus_x + kPlusSlotWidth);
            if (m.overflow &&
                ((x >= m.prev_btn_x && x < m.prev_btn_x + kArrowSlotWidth) ||
                 (x >= m.next_btn_x && x < m.next_btn_x + kArrowSlotWidth))) {
                interactive = true;
            }
            for (const TabItemRect &item : tab_item_rects()) {
                if (item.visible && x >= std::max(item.x, m.clip_x) &&
                    x < std::min(item.x + item.width, m.clip_right)) {
                    interactive = true;
                    break;
                }
            }
            const float control = theme_.control_width;
            if (x >= window_width_ - 3.0f * control) {
                interactive = true;
            }
            if (interactive) {
                target = libliui::core::Cursor::pointer;
            }
        } else if (y >= theme_.top_bar_height) {
            target = libliui::core::Cursor::text;
        }
    }
    if (!cursor_initialized_ || target != applied_cursor_) {
        (void)window_->set_cursor(target);
        applied_cursor_ = target;
        cursor_initialized_ = true;
    }
}

std::vector<OverlayMenuItem> LittyApp::overlay_menu_items() const {
    std::vector<OverlayMenuItem> items;
    if (context_menu_is_tab_) {
        items.push_back({"new_tab", "新建标签页", "Ctrl+Shift+T", true, false});
        items.push_back({"close_tab", "关闭此标签页", "Ctrl+Shift+W",
                         context_menu_tab_ < sessions_.size(), false});
        items.push_back({"close_others", "关闭其它标签页", "",
                         sessions_.size() > 1, false});
        // Bottom separated Settings entry (no global menu bar).
        items.push_back({"sep_settings", "", "", false, true});
        items.push_back({"settings", "设置", "Ctrl+,", true, false});
        return items;
    }
    const Session *s = active_session();
    const bool has_sel =
        s != nullptr && s->terminal != nullptr && s->terminal->has_selection();
    items.push_back({"copy", "复制", "Ctrl+Shift+C", has_sel, false});
    items.push_back({"paste", "粘贴", "Ctrl+Shift+V", true, false});
    items.push_back({"select_all", "全选", "", true, false});
    items.push_back({"sep_main", "", "", false, true});
    items.push_back({"new_tab", "新建标签页", "Ctrl+Shift+T", true, false});
    items.push_back({"close_tab", "关闭当前标签页", "Ctrl+Shift+W",
                     s != nullptr, false});
    // Bottom separated Settings entry (no global menu bar).
    items.push_back({"sep_settings", "", "", false, true});
    items.push_back({"settings", "设置", "Ctrl+,", true, false});
    return items;
}

OverlayInputs LittyApp::current_overlay_inputs() const {
    OverlayInputs in{};
    in.light_theme = active_light_theme_;
    in.hover_id = menu_hover_id_;
    in.theme_mode = settings_.theme_mode;
    in.blur = settings_.blur;
    in.blur_anim = switch_blur_anim_;
    in.cursor_blink = settings_.cursor_blink;
    in.blink_anim = switch_blink_anim_;
    in.font_size = settings_.font_size;
    in.auto_primary = settings_.auto_primary;
    in.auto_primary_anim = switch_primary_anim_;
    in.paste_confirm = settings_.paste_confirm;
    in.paste_confirm_anim = switch_paste_anim_;
    in.shell_label = shell_choice_label(settings_.shell);
    in.scrollback_mb = settings_.scrollback_mb;
    in.background_opacity = settings_.background_opacity;
    in.opacity_dragging = opacity_dragging_;
    return in;
}

void LittyApp::refresh_overlay_plan() {
    const OverlayInputs in = current_overlay_inputs();
    if (paste_confirm_open_) {
        if (xun_overlay_.solve_paste_confirm(
                paste_confirm_lines_, paste_confirm_preview_, in,
                window_width_, window_height_)) {
            overlay_ox_ = std::floor((window_width_ - xun_overlay_.width()) * 0.5f);
            overlay_oy_ = std::floor((window_height_ - xun_overlay_.height()) * 0.5f);
        }
        return;
    }
    if (settings_open_) {
        if (xun_overlay_.solve_settings(in, window_width_, window_height_)) {
            overlay_ox_ = std::floor((window_width_ - xun_overlay_.width()) * 0.5f);
            overlay_oy_ = std::floor((window_height_ - xun_overlay_.height()) * 0.5f);
        }
        return;
    }
    if (context_menu_open_) {
        if (xun_overlay_.solve_menu(overlay_menu_items(), in,
                                    window_width_, window_height_)) {
            overlay_ox_ = std::clamp(context_menu_x_, 4.0f,
                                     std::max(4.0f, window_width_ - xun_overlay_.width() - 4.0f));
            overlay_oy_ = std::clamp(context_menu_y_, 4.0f,
                                     std::max(4.0f, window_height_ - xun_overlay_.height() - 4.0f));
        }
    }
}

void LittyApp::draw_overlay(Canvas &canvas) {
    if (context_menu_open_ || settings_open_ || paste_confirm_open_) {
        xun_overlay_.draw(canvas.native_handle(), overlay_ox_, overlay_oy_,
                          current_overlay_inputs());
    }
}

void LittyApp::open_terminal_menu(float x, float y) {
    if (pending_authorization_ || settings_open_) {
        return;
    }
    context_menu_is_tab_ = false;
    context_menu_tab_ = active_;
    context_menu_x_ = x;
    context_menu_y_ = y;
    menu_hover_id_.clear();
    context_menu_open_ = true;
    refresh_overlay_plan();
    if (window_) {
        (void)window_->request_frame();
    }
}

void LittyApp::open_tab_menu(float x, float y, std::size_t tab_index) {
    if (pending_authorization_ || settings_open_ || tab_index >= sessions_.size()) {
        return;
    }
    activate_session(tab_index);
    context_menu_is_tab_ = true;
    context_menu_tab_ = tab_index;
    context_menu_x_ = x;
    context_menu_y_ = std::max(y, theme_.top_bar_height + 2.0f);
    menu_hover_id_.clear();
    context_menu_open_ = true;
    refresh_overlay_plan();
    if (window_) {
        (void)window_->request_frame();
    }
}

void LittyApp::close_context_menu() {
    context_menu_open_ = false;
    menu_hover_id_.clear();
    if (window_) {
        (void)window_->request_frame();
    }
}

void LittyApp::run_context_menu_action(const std::string &id, std::size_t tab_index) {
    if (id == "copy") {
        copy_selection();
    } else if (id == "paste") {
        request_paste();
    } else if (id == "select_all") {
        if (Session *s = active_session(); s != nullptr && s->terminal != nullptr &&
            rows_ > 0 && cols_ > 0) {
            (void)s->terminal->select_range(0, 0, rows_ - 1, cols_ - 1);
        }
    } else if (id == "new_tab") {
        (void)add_session(true);
    } else if (id == "close_tab") {
        close_tab_by_index(tab_index);
    } else if (id == "close_others") {
        if (tab_index < sessions_.size()) {
            for (std::size_t i = sessions_.size(); i-- > 0;) {
                if (i != tab_index) {
                    schedule_session_close(*sessions_[i]);
                }
            }
        }
    } else if (id == "settings") {
        open_settings();
        return;
    }
    if (window_) {
        (void)window_->request_frame();
    }
}

void LittyApp::open_settings() {
    close_context_menu();
    settings_open_ = true;
    menu_hover_id_.clear();
    switch_blur_anim_ = settings_.blur ? 1.0f : 0.0f;
    switch_blink_anim_ = settings_.cursor_blink ? 1.0f : 0.0f;
    switch_primary_anim_ = settings_.auto_primary ? 1.0f : 0.0f;
    switch_paste_anim_ = settings_.paste_confirm ? 1.0f : 0.0f;
    refresh_overlay_plan();
    if (window_) {
        (void)window_->request_frame();
    }
}

void LittyApp::close_settings() {
    if (opacity_dragging_) {
        opacity_dragging_ = false;
        (void)save_settings(settings_);
    }
    settings_open_ = false;
    menu_hover_id_.clear();
    if (window_) {
        (void)window_->set_cursor(libliui::core::Cursor::arrow);
        applied_cursor_ = libliui::core::Cursor::arrow;
        cursor_initialized_ = true;
        (void)window_->request_frame();
    }
}

void LittyApp::apply_settings_now() {
    Theme next;
    if (settings_.theme_mode == 1) {
        next = light_theme();
        active_light_theme_ = true;
    } else if (settings_.theme_mode == 2) {
        const std::uint32_t scheme = Application::read_color_scheme().value_or(1);
        next = theme_for_scheme(scheme);
        active_light_theme_ = (scheme == 2);
    } else {
        next = default_theme();
        active_light_theme_ = false;
    }
    next.font_size = settings_.font_size;
    theme_ = next;
    for (auto &s : sessions_) {
        if (s->terminal != nullptr) {
            s->terminal->set_theme(theme_);
            s->terminal->set_scrollback_bytes(
                static_cast<std::size_t>(settings_.scrollback_mb) * 1024u * 1024u);
            s->blink_phase = true;
        }
    }
    if (window_ != nullptr) {
        (void)window_->set_background_blur(settings_.blur);
        (void)window_->request_frame();
    }
    sync_color_scheme_watch();
}

void LittyApp::update_opacity_drag(float screen_x) {
    for (const auto &entry : xun_overlay_.control_boxes()) {
        if (entry.first != "op:slider") {
            continue;
        }
        constexpr float pad = 7.0f;
        const float track_w = std::max(1.0f, entry.second.width - 2.0f * pad);
        const float local_x = screen_x - overlay_ox_ - entry.second.x;
        const float t = std::clamp((local_x - pad) / track_w, 0.0f, 1.0f);
        settings_.background_opacity = std::clamp(
            static_cast<int>(std::lround(
                min_bg_opacity + t * (max_bg_opacity - min_bg_opacity))),
            min_bg_opacity, max_bg_opacity);
        apply_settings_now();
        refresh_overlay_plan();
        break;
    }
}

void LittyApp::sync_color_scheme_watch() {
    if (settings_.theme_mode != 2) {
        // Only reset outside the watch callback itself (theme_mode==2 never resets).
        if (color_scheme_watch_) {
            color_scheme_watch_.reset();
        }
        return;
    }
    if (color_scheme_watch_ || app_ == nullptr) {
        return;
    }
    auto watch = app_->watch_color_scheme([this](std::uint32_t /*scheme*/) {
        if (settings_.theme_mode == 2) {
            apply_settings_now();
            if (window_) {
                (void)window_->request_frame();
            }
        }
    });
    if (watch) {
        color_scheme_watch_.emplace(std::move(*watch));
    }
}

void LittyApp::open_search_bar() {
    search_bar_open_ = true;
    if (window_) (void)window_->request_frame();
}

void LittyApp::close_search_bar() {
    search_bar_open_ = false;
    search_query_.clear();
    for (auto &s : sessions_) {
        if (s->terminal != nullptr) {
            s->terminal->clear_search();
        }
    }
    if (window_) (void)window_->request_frame();
}

void LittyApp::run_search_step(int direction) {
    Session *s = active_session();
    if (s == nullptr || s->terminal == nullptr) {
        return;
    }
    if (search_query_.empty()) {
        if (window_) (void)window_->request_frame();
        return;
    }
    if (!s->terminal->search_active()) {
        s->terminal->set_search(search_query_);
    } else if (direction >= 0) {
        s->terminal->search_next();
    } else {
        s->terminal->search_prev();
    }
    if (window_) (void)window_->request_frame();
}

void LittyApp::sync_primary_selection() {
    if (!settings_.auto_primary) {
        return;
    }
    Session *s = active_session();
    if (s == nullptr || s->terminal == nullptr || window_ == nullptr ||
        !s->terminal->has_selection()) {
        return;
    }
    const std::string text = s->terminal->selected_text();
    if (!text.empty()) {
        (void)window_->copy_text_primary(text);
    }
}

void LittyApp::confirm_paste_now() {
    const std::string text = pending_paste_text_;
    paste_confirm_open_ = false;
    pending_paste_text_.clear();
    paste_confirm_preview_.clear();
    paste_confirm_lines_ = 0;
    menu_hover_id_.clear();
    if (Session *s = active_session(); s != nullptr && s->terminal != nullptr &&
        !text.empty()) {
        (void)s->terminal->paste(text);
    }
    if (window_) (void)window_->request_frame();
}

void LittyApp::cancel_paste_now() {
    paste_confirm_open_ = false;
    pending_paste_text_.clear();
    paste_confirm_preview_.clear();
    paste_confirm_lines_ = 0;
    menu_hover_id_.clear();
    if (window_) (void)window_->request_frame();
}

void LittyApp::draw_search_bar(Canvas &canvas) {
    if (!search_bar_open_ || window_width_ <= 0.0f) {
        return;
    }
    const float sw = 396.0f;
    const float sh = 38.0f;
    const float sx = std::max(8.0f, window_width_ - sw - 14.0f);
    const float sy = theme_.top_bar_height + 8.0f;
    const Color bg = active_light_theme_
        ? to_color(Rgb{248, 250, 252}, 1.0f)
        : to_color(Rgb{32, 37, 45}, 1.0f);
    (void)canvas.draw_shadow(Rect{sx, sy, sw, sh},
                             Color{0.0f, 0.0f, 0.0f, 0.35f}, 10.0f, 14.0f);
    (void)canvas.fill_rect(Rect{sx, sy, sw, sh}, bg, 10.0f);
    (void)canvas.stroke_rect(Rect{sx, sy, sw, sh},
                             to_color(theme_.foreground, 0.16f), 10.0f, 1.0f);

    TextStyle lbl{};
    lbl.size = std::max(11.0f, theme_.font_size - 2.5f);
    lbl.color = to_color(theme_.foreground, 0.58f);
    lbl.line_height = 22.0f;
    TextStyle txt = lbl;
    txt.color = to_color(theme_.foreground, 0.95f);
    (void)canvas.draw_text(sx + 14.0f, sy + 25.0f, "查找", lbl);

    std::string shown = search_query_;
    const float max_tw = 190.0f;
    const auto measure = [&](const std::string &s) {
        auto m = canvas.measure_text(s, txt);
        return m ? *m : 0.0f;
    };
    while (!shown.empty() && measure(shown) > max_tw) {
        shown.erase(0, 1);
        while (!shown.empty() &&
               (static_cast<unsigned char>(shown[0]) & 0xc0u) == 0x80u) {
            shown.erase(0, 1);
        }
    }
    const float tw = measure(shown);
    (void)canvas.draw_text(sx + 52.0f, sy + 25.0f, shown, txt);
    if (focused_) {
        (void)canvas.fill_rect(
            Rect{sx + 53.0f + tw, sy + 10.0f, 1.8f, 18.0f},
            to_color(theme_.cursor, 0.95f));
    }

    std::string count_text;
    if (!search_query_.empty() && active_session() &&
        active_session()->terminal != nullptr) {
        const auto sum = active_session()->terminal->search_summary();
        if (sum.total == 0) {
            count_text = "0/0";
        } else {
            const std::size_t idx = sum.selected.value_or(0) + 1;
            count_text = std::to_string(idx) + "/" + std::to_string(sum.total);
        }
    }
    TextStyle cnt = lbl;
    cnt.color = to_color(theme_.foreground,
                         count_text == "0/0" ? 0.42f : 0.78f);
    (void)canvas.draw_text(sx + sw - 140.0f, sy + 25.0f, count_text, cnt);

    const float bx_up = sx + sw - 106.0f;
    const float bx_dn = sx + sw - 72.0f;
    const float bx_close = sx + sw - 38.0f;
    const float boxes[3] = {bx_up, bx_dn, bx_close};
    const char *labels[3] = {"↑", "↓", "×"};
    for (int i = 0; i < 3; ++i) {
        const bool hov = pointer_in_window_ &&
            pointer_x_ >= boxes[i] && pointer_x_ < boxes[i] + 34.0f &&
            pointer_y_ >= sy && pointer_y_ < sy + sh;
        if (hov) {
            (void)canvas.fill_rect(
                Rect{boxes[i] + 2.0f, sy + 5.0f, 30.0f, 28.0f},
                to_color(theme_.cursor, 0.18f), 6.0f);
        }
        TextStyle bs = txt;
        bs.size = std::max(12.0f, theme_.font_size - 1.5f);
        (void)canvas.draw_text(boxes[i] + 10.0f, sy + 25.0f, labels[i], bs);
    }
}

bool LittyApp::handle_search_pointer(const PointerEvent &event) {
    if (!search_bar_open_) {
        return false;
    }
    const float sw = 396.0f;
    const float sh = 38.0f;
    const float sx = std::max(8.0f, window_width_ - sw - 14.0f);
    const float sy = theme_.top_bar_height + 8.0f;
    if (event.x < sx || event.x >= sx + sw || event.y < sy || event.y >= sy + sh) {
        return false;
    }
    using libliui::core::PointerEventType;
    if (event.type == PointerEventType::press &&
        event.button == libliui::core::PointerButton::left) {
        const float bx_up = sx + sw - 106.0f;
        const float bx_dn = sx + sw - 72.0f;
        const float bx_close = sx + sw - 38.0f;
        if (event.x >= bx_close) {
            close_search_bar();
            return true;
        }
        if (event.x >= bx_dn) {
            run_search_step(1);
            return true;
        }
        if (event.x >= bx_up) {
            run_search_step(-1);
            return true;
        }
    }
    if (window_) (void)window_->request_frame();
    return true;
}

void LittyApp::draw_top_bar_tooltip(Canvas &canvas) {
    if (context_menu_open_ || settings_open_ || !pointer_in_window_ || pointer_y_ >= theme_.top_bar_height) {
        return;
    }
    const TabStripMetrics m = tab_strip_metrics();
    std::string tip;
    float anchor_cx = pointer_x_;
    if (pointer_x_ >= m.plus_x && pointer_x_ < m.plus_x + kPlusSlotWidth && plus_alpha_ > 0.6f) {
        tip = "新建标签页 (Ctrl+Shift+T)";
        anchor_cx = m.plus_x + kPlusSlotWidth * 0.5f;
    } else if (m.overflow && pointer_x_ >= m.prev_btn_x && pointer_x_ < m.prev_btn_x + kArrowSlotWidth) {
        tip = "向左滚动标签";
        anchor_cx = m.prev_btn_x + kArrowSlotWidth * 0.5f;
    } else if (m.overflow && pointer_x_ >= m.next_btn_x && pointer_x_ < m.next_btn_x + kArrowSlotWidth) {
        tip = "向右滚动标签";
        anchor_cx = m.next_btn_x + kArrowSlotWidth * 0.5f;
    }
    if (tip.empty()) {
        return;
    }
    TextStyle st{};
    st.size = std::max(10.0f, theme_.font_size - 2.5f);
    st.color = to_color(theme_.foreground, 0.94f);
    st.line_height = 20.0f;
    const auto w = canvas.measure_text(tip, st);
    const auto metrics = canvas.text_metrics(st);
    const float tw = (w ? *w : 160.0f) + 20.0f;
    const float th = 26.0f;
    float tx = anchor_cx - tw * 0.5f;
    tx = std::clamp(tx, 4.0f, std::max(4.0f, window_width_ - tw - 4.0f));
    const float ty = theme_.top_bar_height + 6.0f;
    (void)canvas.draw_shadow(Rect{tx, ty, tw, th},
                             Color{0.0f, 0.0f, 0.0f, 0.35f}, 7.0f, 8.0f);
    (void)canvas.fill_rect(Rect{tx, ty, tw, th},
                                 to_color(Rgb{34, 39, 48}, 0.97f), 7.0f);
    (void)canvas.stroke_rect(Rect{tx, ty, tw, th},
                             to_color(theme_.foreground, 0.14f), 7.0f, 1.0f);
    if (metrics) {
        const float baseline = ty + th - (th - metrics->line_height) * 0.5f - metrics->descent;
        (void)canvas.draw_text(tx + 10.0f, baseline, tip, st);
    }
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
    // Default and explicit cell backgrounds are painted in the background
    // layer (see render_cell_backgrounds) so they share the exact window alpha.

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
        !settings_.cursor_blink || !cursor.blinking || !focused_ || blink_phase_;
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
    if (session.terminal->search_active()) {
        for (const auto &h : session.terminal->search_highlights()) {
            if (h.row >= snap.rows || h.start_col >= snap.cols) continue;
            const float x = origin_x_ + h.start_col * cell_width_;
            const float y = origin_y_ + h.row * cell_height_;
            const float w = std::max(
                cell_width_,
                (h.end_col - h.start_col + 1.0f) * cell_width_);
            const Color color = h.selected
                ? Color{0.30f, 0.56f, 0.96f, 0.45f}
                : Color{0.92f, 0.72f, 0.22f, 0.30f};
            (void)canvas.fill_rect(Rect{x, y, w, cell_height_}, color, 3.0f);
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
    // Corner geometry is a fixed window decoration: never mutated by dragging
    // the opacity slider or toggling blur, so all four corners stay rock solid.
    if (maximized_ || fullscreen_ || tiled_) {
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

void LittyApp::render_cell_backgrounds(Canvas &canvas, const Snapshot &snap) {
    // Adjacent cells share one physical-pixel grid. Snap each background rect
    // to physical pixels so neighbouring cells abut without hairline seams.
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
                Rect{x0, y0, x1 - x0, y1 - y0},
                to_color(cell.style.bg, 1.0f));
        }
    }
}

void LittyApp::draw_chrome_backgrounds(Canvas &canvas) {
    // Painted inside the opaque background layer: all base fills use alpha=1,
    // then end_layer applies the window opacity once across the whole layer.
    const float top_height = theme_.top_bar_height;
    const float bottom_height = theme_.bottom_bar_height;
    const float radius = window_corner_radius();
    const Color bar = to_color(theme_.bar_background, 1.0f);
    (void)canvas.fill_rect_radii(
        Rect{0.0f, 0.0f, window_width_, top_height}, bar,
        std::array<float, 4>{radius, radius, 0.0f, 0.0f});
    if (bottom_bar_visible()) {
        const float bottom_y = window_height_ - bottom_height;
        (void)canvas.fill_rect_radii(
            Rect{0.0f, bottom_y, window_width_, bottom_height}, bar,
            std::array<float, 4>{0.0f, 0.0f, radius, radius});
    }

    const TabStripMetrics tm = tab_strip_metrics();
    const float tab_top = 5.0f;
    const float tab_height = top_height - tab_top;
    (void)canvas.push_clip(Rect{tm.clip_x, 0.0f,
                                std::max(0.0f, tm.clip_right - tm.clip_x),
                                top_height});
    for (const TabItemRect &tab : tab_item_rects()) {
        if (!tab.visible || tab.index >= sessions_.size()) {
            continue;
        }
        const bool is_active = tab.index == active_;
        const bool tab_hovered = pointer_in_window_ && !context_menu_open_ &&
            pointer_y_ >= tab_top && pointer_y_ < top_height &&
            pointer_x_ >= std::max(tab.x, tm.clip_x) &&
            pointer_x_ < std::min(tab.x + tab.width, tm.clip_right);
        Color bg;
        if (active_light_theme_) {
            bg = is_active ? to_color(theme_.background, 1.0f)
                           : to_color(theme_.bar_background, tab_hovered ? 0.75f : 0.55f);
        } else {
            bg = is_active ? to_color(Rgb{36, 43, 54}, 1.0f)
                           : to_color(theme_.background, tab_hovered ? 0.72f : 0.42f);
        }
        (void)canvas.fill_rect_radii(
            Rect{tab.x, tab_top, tab.width, tab_height - 2.0f},
            bg, std::array<float, 4>{9.0f, 9.0f, 0.0f, 0.0f});
    }
    (void)canvas.pop_clip();
}

void LittyApp::draw_window_background(Canvas &canvas, const Snapshot &snap,
                                      float background_alpha) {
    if (!bg_layer_) {
        if (auto created = libliui::core::Layer::create(canvas)) {
            (void)(*created).set_color_space(libliui::core::ColorSpace::srgb);
            (void)(*created).set_blend(libliui::core::LayerBlend::normal);
            bg_layer_ = std::make_unique<libliui::core::Layer>(
                std::move(*created));
        }
    }
    bool composited = false;
    if (bg_layer_) {
        (void)(*bg_layer_).set_alpha(background_alpha);
        if (libliui::core::begin_layer(canvas, *bg_layer_)) {
            const float radius = window_corner_radius();
            (void)canvas.fill_rect(
                Rect{0.0f, 0.0f, window_width_, window_height_},
                to_color(theme_.background, 1.0f), radius);
            render_cell_backgrounds(canvas, snap);
            draw_chrome_backgrounds(canvas);
            composited = libliui::core::end_layer(canvas).has_value();
        }
    }
    if (!composited) {
        // Safe fallback if an offscreen layer is unavailable: one single
        // background fill at exact alpha (still no double-blending).
        (void)canvas.fill_rect(
            Rect{0.0f, 0.0f, window_width_, window_height_},
            to_color(theme_.background, background_alpha),
            window_corner_radius());
    }
}

void LittyApp::draw_chrome(Canvas &canvas) {
    if (window_width_ <= 0.0f || window_height_ <= 0.0f) {
        return;
    }
    const float top_height = theme_.top_bar_height;
    const float bottom_height = theme_.bottom_bar_height;
    const bool show_bar = bottom_bar_visible();
    const float bottom_y = window_height_ - bottom_height;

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

    // Firefox-style session tabs: rounded tabs with per-tab close "x",
    // overflow < / > controls, and hover-revealed animated "+".
    clamp_tab_scroll();
    const TabStripMetrics tm = tab_strip_metrics();
    const float tab_top = 5.0f;
    const float tab_height = top_height - tab_top;

    // Overflow scroll buttons < and > at the far left/right of the tab area.
    if (tm.overflow) {
        const bool can_left = tab_scroll_current_ > 1.0f;
        const bool can_right = tab_scroll_current_ < tm.max_scroll - 1.0f;
        const float lx = tm.prev_btn_x + kArrowSlotWidth * 0.5f - 2.0f;
        const float rx = tm.next_btn_x + kArrowSlotWidth * 0.5f + 2.0f;
        const float ay = top_height * 0.52f;
        if (pointer_in_window_ && pointer_y_ >= 0.0f && pointer_y_ < top_height) {
            if (pointer_x_ >= tm.prev_btn_x && pointer_x_ < tm.prev_btn_x + kArrowSlotWidth) {
                (void)canvas.fill_rect(Rect{tm.prev_btn_x + 2.0f, tab_top, kArrowSlotWidth - 4.0f, tab_height - 4.0f},
                                             to_color(theme_.foreground, 0.08f), 6.0f);
            }
            if (pointer_x_ >= tm.next_btn_x && pointer_x_ < tm.next_btn_x + kArrowSlotWidth) {
                (void)canvas.fill_rect(Rect{tm.next_btn_x + 2.0f, tab_top, kArrowSlotWidth - 4.0f, tab_height - 4.0f},
                                             to_color(theme_.foreground, 0.08f), 6.0f);
            }
        }
        const Color lc = to_color(theme_.foreground, can_left ? 0.85f : 0.30f);
        const Color rc = to_color(theme_.foreground, can_right ? 0.85f : 0.30f);
        // "<" chevron with both strokes meeting at the tip (lx, ay)
        (void)canvas.fill_rect_rotated(Rect{lx + 3.0f - 4.25f, ay - 3.0f - 0.85f, 8.5f, 1.7f}, lc, 0.85f, -0.785398163f);
        (void)canvas.fill_rect_rotated(Rect{lx + 3.0f - 4.25f, ay + 3.0f - 0.85f, 8.5f, 1.7f}, lc, 0.85f, 0.785398163f);
        // ">" chevron with both strokes meeting at the tip (rx, ay)
        (void)canvas.fill_rect_rotated(Rect{rx - 3.0f - 4.25f, ay - 3.0f - 0.85f, 8.5f, 1.7f}, rc, 0.85f, 0.785398163f);
        (void)canvas.fill_rect_rotated(Rect{rx - 3.0f - 4.25f, ay + 3.0f - 0.85f, 8.5f, 1.7f}, rc, 0.85f, -0.785398163f);
    }

    TextStyle title_style{};
    title_style.size = std::max(10.0f, theme_.font_size - 2.0f);
    title_style.line_height = std::max(14.0f, theme_.line_height - 4.0f);
    const auto metrics = canvas.text_metrics(title_style);

    // Tab backgrounds (clipped) first, then labels and close buttons inside clip.
    (void)canvas.push_clip(Rect{tm.clip_x, 0.0f, std::max(0.0f, tm.clip_right - tm.clip_x), top_height});
    for (const TabItemRect &tab : tab_item_rects()) {
        if (!tab.visible || tab.index >= sessions_.size()) {
            continue;
        }
        const bool is_active = tab.index == active_;
        const Session &item = *sessions_[tab.index];
        const bool tab_hovered = pointer_in_window_ && !context_menu_open_ &&
            pointer_y_ >= tab_top && pointer_y_ < top_height &&
            pointer_x_ >= std::max(tab.x, tm.clip_x) &&
            pointer_x_ < std::min(tab.x + tab.width, tm.clip_right);

        if (is_active) {
            (void)canvas.fill_rect(
                Rect{tab.x + 10.0f, top_height - 3.0f, std::max(0.0f, tab.width - 20.0f), 2.0f},
                to_color(theme_.cursor, 0.85f));
        }

        TextStyle style = title_style;
        style.color = to_color(theme_.foreground, is_active ? 0.94f : 0.64f);
        std::string label =
            !item.label.empty()
                ? item.label
                : (item.title.empty() ? std::string{"shell"} : item.title);
        const auto measure = [&](const std::string &text) {
            const auto measured = canvas.measure_text(text, style);
            return measured ? *measured : 0.0f;
        };
        // Reserve right 30px for the close "x" button.
        const float max_text = std::max(0.0f, tab.width - 38.0f);
        float advance = measure(label);
        while (!label.empty() && advance > max_text) {
            label.pop_back();
            while (!label.empty() &&
                   (static_cast<unsigned char>(label.back()) & 0xc0u) == 0x80u) {
                label.pop_back();
            }
            advance = measure(label);
        }
        if (metrics && !label.empty()) {
            const float baseline =
                tab_top + tab_height -
                (tab_height - metrics->line_height) * 0.5f - metrics->descent;
            (void)canvas.draw_text(tab.x + 11.0f, baseline, label, style);
        }

        // Close "x" at the far right of this tab.
        if (tab.close_visible) {
            const float ccx = tab.x + tab.width - 14.0f;
            const float ccy = tab_top + (tab_height - 2.0f) * 0.5f;
            const bool x_hovered = tab_hovered &&
                pointer_x_ >= tab.x + tab.width - 28.0f &&
                pointer_x_ <= tab.x + tab.width - 4.0f;
            if (x_hovered) {
                (void)canvas.fill_rect(
                    Rect{ccx - 10.0f, ccy - 10.0f, 20.0f, 20.0f},
                    to_color(theme_.foreground, 0.14f), 10.0f);
            }
            const Color xc = to_color(theme_.foreground,
                                      x_hovered ? 0.95f : (is_active ? 0.72f : 0.46f));
            (void)canvas.fill_rect_rotated(
                Rect{ccx - 4.5f, ccy - 0.75f, 9.0f, 1.5f}, xc, 0.75f, 0.785398163f);
            (void)canvas.fill_rect_rotated(
                Rect{ccx - 4.5f, ccy - 0.75f, 9.0f, 1.5f}, xc, 0.75f, -0.785398163f);
        }
    }
    (void)canvas.pop_clip();

    // Hover-revealed animated "+" button inside its reserved slot.
    if (plus_alpha_ > 0.01f) {
        const float pcx = tm.plus_x + kPlusSlotWidth * 0.5f;
        const float pcy = top_height * 0.5f;
        const bool hover_bg = pointer_over_plus_ && !context_menu_open_ &&
                              !settings_open_ && !paste_confirm_open_;
        if (hover_bg || plus_pressed_) {
            (void)canvas.fill_rect(
                Rect{tm.plus_x + 2.0f, tab_top, kPlusSlotWidth - 4.0f, tab_height - 4.0f},
                to_color(theme_.cursor, plus_pressed_ ? 0.26f : 0.16f),
                7.0f);
        }
        const float half_len = 6.5f * plus_scale_;
        const Color pc = to_color(theme_.foreground, 0.95f * plus_alpha_);
        (void)canvas.fill_rect(
            Rect{pcx - half_len, pcy - 0.9f, half_len * 2.0f, 1.8f}, pc, 0.9f);
        (void)canvas.fill_rect(
            Rect{pcx - 0.9f, pcy - half_len, 1.8f, half_len * 2.0f}, pc, 0.9f);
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
    draw_top_bar_tooltip(canvas);
    draw_search_bar(canvas);
    draw_overlay(canvas);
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
    settings_ = load_settings();
    switch_blur_anim_ = settings_.blur ? 1.0f : 0.0f;
    switch_blink_anim_ = settings_.cursor_blink ? 1.0f : 0.0f;
    switch_primary_anim_ = settings_.auto_primary ? 1.0f : 0.0f;
    switch_paste_anim_ = settings_.paste_confirm ? 1.0f : 0.0f;
    (void)xun_overlay_.set_fonts(fonts);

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
    apply_settings_now();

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
    ops.close_session = [this](std::string_view node) -> int {
        Session *session = find_session(node);
        if (session == nullptr) {
            return -1;
        }
        schedule_session_close(*session);
        if (window_) {
            (void)window_->request_frame();
        }
        return static_cast<int>(sessions_.size()) - 1;
    };
    ops.activate_session = [this](std::string_view node) -> bool {
        Session *session = find_session(node);
        if (session == nullptr) {
            return false;
        }
        for (std::size_t i = 0; i < sessions_.size(); ++i) {
            if (sessions_[i].get() == session) {
                activate_session(i);
                if (lap_) {
                    lap_->set_active_node(session->node_id);
                }
                return true;
            }
        }
        return false;
    };
    ops.list_tabs = [this]() -> std::vector<LapTabInfo> {
        std::vector<LapTabInfo> out;
        out.reserve(sessions_.size());
        for (std::size_t i = 0; i < sessions_.size(); ++i) {
            const Session &s = *sessions_[i];
            LapTabInfo info;
            info.node = s.node_id;
            info.label = !s.label.empty()
                             ? s.label
                             : (s.title.empty() ? std::string{"shell"} : s.title);
            info.title = s.title;
            info.active = (i == active_);
            out.push_back(std::move(info));
        }
        return out;
    };
    ops.overlay_kind = [this]() -> std::string {
        if (paste_confirm_open_) return "paste_confirm";
        if (settings_open_) return "settings";
        if (context_menu_open_) return "menu";
        return {};
    };
    ops.overlay_controls = [this]() -> std::vector<LapControlBox> {
        std::vector<LapControlBox> out;
        if (!paste_confirm_open_ && !settings_open_ && !context_menu_open_) {
            return out;
        }
        for (const auto &entry : xun_overlay_.control_boxes()) {
            out.push_back(LapControlBox{
                entry.first,
                entry.second.x + overlay_ox_,
                entry.second.y + overlay_oy_,
                entry.second.width,
                entry.second.height});
        }
        return out;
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
