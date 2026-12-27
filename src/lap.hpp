#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

#include "terminal.hpp"

namespace libliui::core {
class Window;
}

namespace litty {

struct LapGeometry {
    float origin_x = 0.0f;
    float origin_y = 0.0f;
    float cell_width = 0.0f;
    float cell_height = 0.0f;
    float window_width = 0.0f;
    float window_height = 0.0f;
    std::uint16_t cols = 0;
    std::uint16_t rows = 0;
};

enum class LapScrollKind {
    delta, // relative rows: negative reveals older content (up)
    top,
    bottom,
    row, // absolute scrollbar row offset
};

struct LapScrollCommand {
    LapScrollKind kind = LapScrollKind::delta;
    int delta = 0;
    std::uint64_t row = 0;
};

struct LapSelectionCommand {
    bool clear = false;
    std::uint16_t start_row = 0;
    std::uint16_t start_col = 0;
    std::uint16_t end_row = 0;
    std::uint16_t end_col = 0;
};

// Host operations the LAP layer calls. All functions run on the application
// thread from the host tick.
struct LapOps {
    std::function<void(std::string_view)> write_pty;
    std::function<void(const LapScrollCommand &)> scroll;
    std::function<void(const LapSelectionCommand &)> select;
    std::function<TerminalStatus()> status;
};

// The shared World of litty: LAP (agent) and AT-SPI (accessibility) observe
// and act on the same terminal node. The World is created even without a LAP
// socket so accessibility works in the default configuration.
class Lap {
public:
    Lap();
    ~Lap();
    Lap(const Lap &) = delete;
    Lap &operator=(const Lap &) = delete;

    [[nodiscard]] bool start(
        std::string_view app_version, std::string_view socket_path,
        libliui::core::Window &window, LapOps ops);
    [[nodiscard]] bool active() const noexcept;
    [[nodiscard]] bool atspi_available() const noexcept;

    // Advance the World, poll the LAP server, and sync AT-SPI. Call on the
    // application thread.
    void tick();

    // Publish the visible terminal surface. Cheap when nothing changed: the
    // caller passes the snapshot it already rendered.
    void publish(const Snapshot &snapshot, const LapGeometry &geometry,
                 std::string_view title, bool focused);

    // Called at the end of every frame. When a LAP render.snapshot request is
    // pending, asks the window to capture the next frame (the window's own
    // frame only; never a desktop screenshot).
    void capture_if_requested();

    [[nodiscard]] const std::string &last_error() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace litty
