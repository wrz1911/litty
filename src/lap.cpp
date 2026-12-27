#include "lap.hpp"

#include <libliui/agency/agency.h>
#include <libliui/agency/text_surface.h>
#include <libliui/agency_host/host.h>
#include <libliui/core/window.hpp>

#include <nlohmann/json.hpp>
#include <xkbcommon/xkbcommon.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace litty {
namespace {

constexpr const char *kWindowNode = "litty.window";
constexpr const char *kTerminalNode = "litty.terminal";

// Build the projected value exactly as the text-surface contract defines it:
// cells in column order, gaps as spaces, trailing blanks omitted, lines joined
// with '\n' and no trailing newline. Only visible cells are exposed (hidden
// text, for example a password, must not leak to agents or screen readers).
std::string build_value(const Snapshot &snap) {
    std::string value;
    for (std::uint32_t row = 0; row < snap.rows; ++row) {
        if (row != 0) {
            value.push_back('\n');
        }
        std::uint32_t next = 0;
        for (const Cell &cell : snap.lines[row]) {
            if (cell.text.empty() || cell.style.invisible) {
                continue;
            }
            if (cell.column > next) {
                value.append(cell.column - next, ' ');
            }
            value.append(cell.text);
            next = static_cast<std::uint32_t>(cell.column) + cell.span;
        }
    }
    return value;
}

std::string encode_base64(const std::uint8_t *data, std::size_t size) {
    static constexpr char alphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((size + 2u) / 3u) * 4u);
    for (std::size_t i = 0; i + 2u < size; i += 3u) {
        const std::uint32_t value =
            (static_cast<std::uint32_t>(data[i]) << 16) |
            (static_cast<std::uint32_t>(data[i + 1]) << 8) |
            static_cast<std::uint32_t>(data[i + 2]);
        out.push_back(alphabet[(value >> 18) & 63u]);
        out.push_back(alphabet[(value >> 12) & 63u]);
        out.push_back(alphabet[(value >> 6) & 63u]);
        out.push_back(alphabet[value & 63u]);
    }
    const std::size_t remaining = size % 3u;
    if (remaining != 0) {
        const std::size_t i = size - remaining;
        std::uint32_t value = static_cast<std::uint32_t>(data[i]) << 16;
        if (remaining == 2) {
            value |= static_cast<std::uint32_t>(data[i + 1]) << 8;
        }
        out.push_back(alphabet[(value >> 18) & 63u]);
        out.push_back(alphabet[(value >> 12) & 63u]);
        out.push_back(remaining == 2 ? alphabet[(value >> 6) & 63u] : '=');
        out.push_back('=');
    }
    return out;
}

} // namespace

struct Lap::Impl {
    libliui_agency_host *host = nullptr;
    libliui_agency_world *world = nullptr;
    std::string socket_path;
    std::string app_version;
    std::string error;
    std::string last_signature;
    libliui::core::Window *window = nullptr;
    std::function<void(std::string_view)> write_pty;
    std::uint64_t command_route = 0;
    std::vector<std::uint8_t> frame;
    std::uint32_t frame_width = 0;
    std::uint32_t frame_height = 0;
    std::uint64_t frame_generation = 0;
    bool capture_wanted = false;
    bool capture_in_flight = false;

    static libliui_result LIBLIUI_CALL handle_input(void *userdata,
                                                     const char *event_json);
    static libliui_result LIBLIUI_CALL handle_render(void *userdata,
                                                      const char *params_json,
                                                      char **out_json);
    static libliui_result LIBLIUI_CALL handle_command(void *userdata,
                                                       const char *name,
                                                       const char *args_json,
                                                       char **out_result_json);
};

libliui_result LIBLIUI_CALL Lap::Impl::handle_input(void *userdata,
                                                    const char *event_json) {
    auto *self = static_cast<Impl *>(userdata);
    if (self == nullptr || event_json == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        const auto event = nlohmann::json::parse(event_json);
        if (!event.is_object()) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        const std::string type = event.value("type", std::string{});
        if (type != "key") {
            // Pointer, text and IME injection are not wired yet.
            return LIBLIUI_RESULT_UNSUPPORTED;
        }
        const std::string phase = event.value("phase", std::string{"press"});
        bool pressed = true;
        if (phase == "press") {
            pressed = true;
        } else if (phase == "release") {
            pressed = false;
        } else {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }

        std::uint32_t keysym = 0;
        if (event.contains("keysym") && event["keysym"].is_number()) {
            const auto raw = event["keysym"].get<std::int64_t>();
            if (raw > 0 && raw <= 0xffffffffLL) {
                keysym = static_cast<std::uint32_t>(raw);
            }
        }
        if (keysym == 0 && event.contains("key") && event["key"].is_string()) {
            keysym = static_cast<std::uint32_t>(xkb_keysym_from_name(
                event["key"].get<std::string>().c_str(),
                XKB_KEYSYM_CASE_INSENSITIVE));
        }
        if (keysym == 0) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }

        std::uint32_t mods = 0;
        if (event.contains("mods") && event["mods"].is_number()) {
            const auto raw = event["mods"].get<std::int64_t>();
            if (raw >= 0) {
                mods = static_cast<std::uint32_t>(raw) & 0x0fu;
            }
        }
        const bool repeat = event.value("repeat", false);
        std::uint32_t serial = 0;
        if (event.contains("serial") && event["serial"].is_number()) {
            const auto raw = event["serial"].get<std::int64_t>();
            if (raw >= 0 && raw <= 0xffffffffLL) {
                serial = static_cast<std::uint32_t>(raw);
            }
        }
        const std::string text = event.value("text", std::string{});

        if (self->window == nullptr) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        libliui::core::KeyEvent key{};
        key.keysym = keysym;
        key.mods = mods;
        key.serial = serial;
        key.pressed = pressed;
        key.repeat = repeat;
        key.text = text;
        const auto injected = self->window->inject_key(key);
        if (!injected) {
            return injected.error().code;
        }
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
}

libliui_result LIBLIUI_CALL Lap::Impl::handle_render(void *userdata,
                                                     const char *params_json,
                                                     char **out_json) {
    auto *self = static_cast<Impl *>(userdata);
    if (self == nullptr || out_json == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_json = nullptr;
    self->capture_wanted = true;
    if (self->window != nullptr) {
        (void)self->window->request_frame();
    }
    if (self->frame.empty() || self->frame_width == 0 ||
        self->frame_height == 0) {
        return LIBLIUI_RESULT_INVALID_STATE; // "not ready; retry request"
    }

    std::string format = "bgra8";
    std::string transport = "auto";
    try {
        const auto params = nlohmann::json::parse(
            params_json != nullptr ? params_json : "{}");
        if (params.is_object()) {
            if (params.contains("format")) {
                if (!params["format"].is_string()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                format = params["format"].get<std::string>();
            }
            if (params.contains("transport")) {
                if (!params["transport"].is_string()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                transport = params["transport"].get<std::string>();
            }
        }
    } catch (const std::exception &) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (format != "bgra8") {
        // PNG encoding needs libliui_image; litty returns raw window frames.
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    if (transport != "auto" && transport != "inline" &&
        transport != "artifact") {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }

    nlohmann::json result{{"width", self->frame_width},
                          {"height", self->frame_height},
                          {"encoding", "bgra8"},
                          {"frame_generation", self->frame_generation}};
    const bool artifact =
        transport == "artifact" ||
        (transport == "auto" &&
         ((self->frame.size() + 2u) / 3u) * 4u > (2u << 20));
    if (artifact) {
        char *id = nullptr;
        const libliui_result stored = libliui_agency_world_put_blob(
            self->world, self->frame.data(), self->frame.size(), "image/bgra8",
            &id);
        if (stored != LIBLIUI_RESULT_OK || id == nullptr) {
            if (id != nullptr) {
                libliui_agency_string_free(id);
            }
            return stored != LIBLIUI_RESULT_OK ? stored
                                               : LIBLIUI_RESULT_INTERNAL;
        }
        const std::string id_string(id);
        libliui_agency_string_free(id);
        result["transport"] = "artifact";
        result["artifact"] = {{"id", id_string},
                              {"size", self->frame.size()},
                              {"media_type", "image/bgra8"}};
        result["artifact_id"] = id_string;
    } else {
        result["transport"] = "inline";
        result["image_base64"] =
            encode_base64(self->frame.data(), self->frame.size());
    }
    const std::string encoded = result.dump();
    char *copy = static_cast<char *>(std::malloc(encoded.size() + 1u));
    if (copy == nullptr) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    std::memcpy(copy, encoded.c_str(), encoded.size() + 1u);
    *out_json = copy;
    return LIBLIUI_RESULT_OK;
}

namespace {

libliui_result emit_json_result(char **out_result_json,
                                const nlohmann::json &value) {
    const std::string encoded = value.dump();
    char *copy = static_cast<char *>(std::malloc(encoded.size() + 1u));
    if (copy == nullptr) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    }
    std::memcpy(copy, encoded.c_str(), encoded.size() + 1u);
    *out_result_json = copy;
    return LIBLIUI_RESULT_OK;
}

} // namespace

// Agent PTY interface: the agent writes directly to the PTY instead of
// synthesizing key or pointer events. The shell's echo and the program's
// output therefore appear on the terminal screen and in the same World/AT-SPI
// projection as human input.
libliui_result LIBLIUI_CALL Lap::Impl::handle_command(
    void *userdata, const char *name, const char *args_json,
    char **out_result_json) {
    auto *self = static_cast<Impl *>(userdata);
    if (self == nullptr || name == nullptr || args_json == nullptr ||
        out_result_json == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_result_json = nullptr;
    try {
        const std::string command_name(name);
        const bool is_run = command_name == "terminal.run";
        const bool is_write = command_name == "terminal.write";
        if (!is_run && !is_write) {
            return LIBLIUI_RESULT_UNSUPPORTED;
        }
        const auto args = nlohmann::json::parse(args_json);
        if (!args.is_object()) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        const char *const field = is_run ? "command" : "data";
        if (!args.contains(field) || !args[field].is_string()) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        const std::string value = args[field].get<std::string>();
        constexpr std::size_t kMaxBytes = 64u * 1024u;
        if (value.size() > kMaxBytes) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        if (is_run && value.find_first_of("\r\n") != std::string::npos) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        if (!self->write_pty) {
            return LIBLIUI_RESULT_UNSUPPORTED;
        }
        if (is_run) {
            std::string line = value;
            line.push_back('\r');
            self->write_pty(line);
            return emit_json_result(
                out_result_json,
                nlohmann::json{{"bytes", line.size()}, {"command", value}});
        }
        self->write_pty(value);
        return emit_json_result(out_result_json,
                                nlohmann::json{{"bytes", value.size()}});
    } catch (const std::exception &) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
}

Lap::Lap() : impl_(std::make_unique<Impl>()) {}

Lap::~Lap() {
    if (impl_ != nullptr && impl_->host != nullptr) {
        libliui_agency_host_destroy(impl_->host);
        impl_->host = nullptr;
        impl_->world = nullptr;
    }
}

bool Lap::start(std::string_view app_version, std::string_view socket_path,
                libliui::core::Window &window,
                std::function<void(std::string_view)> write_pty) {
    Impl &impl = *impl_;
    if (impl.host != nullptr) {
        return true;
    }
    impl.window = &window;
    impl.write_pty = std::move(write_pty);
    impl.app_version.assign(app_version);
    impl.socket_path.assign(socket_path);

    libliui_agency_grant grant{};
    grant.struct_size = static_cast<std::uint32_t>(sizeof(grant));
    grant.profiles = LIBLIUI_AGENCY_PROFILE_AGENT;
    grant.capabilities = LIBLIUI_AGENCY_CAPABILITY_OBSERVE |
                         LIBLIUI_AGENCY_CAPABILITY_ACT |
                         LIBLIUI_AGENCY_CAPABILITY_INPUT |
                         LIBLIUI_AGENCY_CAPABILITY_COMMAND |
                         LIBLIUI_AGENCY_CAPABILITY_RENDER;

    libliui_agency_server_desc server{};
    server.struct_size = static_cast<std::uint32_t>(sizeof(server));
    server.socket_path =
        impl.socket_path.empty() ? nullptr : impl.socket_path.c_str();
    server.grant = &grant;
    server.max_clients = 8;

    libliui_agency_host_desc host_desc{};
    host_desc.struct_size = static_cast<std::uint32_t>(sizeof(host_desc));
    host_desc.app_name = "litty";
    host_desc.app_version = impl.app_version.c_str();
    host_desc.mode = LIBLIUI_AGENCY_MODE_LIVE;
    host_desc.server = impl.socket_path.empty() ? nullptr : &server;
    host_desc.atspi_application_name = "litty";

    libliui_agency_host *host = nullptr;
    const libliui_result created =
        libliui_agency_host_create(&host_desc, &host);
    if (created != LIBLIUI_RESULT_OK || host == nullptr) {
        impl.error = "could not create the agency host";
        return false;
    }
    impl.host = host;
    impl.world = libliui_agency_host_world(host);
    if (impl.world == nullptr) {
        impl.error = "the agency host has no world";
        return false;
    }
    const libliui_result handler = libliui_agency_world_set_input_handler(
        impl.world, &Impl::handle_input, &impl);
    if (handler != LIBLIUI_RESULT_OK) {
        impl.error = "could not register the LAP input handler";
        return false;
    }
    const libliui_result render_handler =
        libliui_agency_world_set_render_handler_ex(
            impl.world, &Impl::handle_render, &impl);
    if (render_handler != LIBLIUI_RESULT_OK) {
        impl.error = "could not register the LAP render provider";
        return false;
    }

    static constexpr char kRunArgs[] =
        "{\"type\":\"object\",\"properties\":{\"command\":"
        "{\"type\":\"string\",\"description\":\"Command line to run; a "
        "carriage return is appended\"}},\"required\":[\"command\"]}";
    static constexpr char kWriteArgs[] =
        "{\"type\":\"object\",\"properties\":{\"data\":"
        "{\"type\":\"string\",\"description\":\"Text written to the PTY "
        "exactly as given; no newline is added\"}},\"required\":[\"data\"]}";
    libliui_agency_command_desc run{};
    run.struct_size = static_cast<std::uint32_t>(sizeof(run));
    run.name = "terminal.run";
    run.description =
        "Run a command line in the terminal's shell by writing it directly "
        "to the PTY; the input and output appear on the terminal screen and "
        "in the World";
    run.arguments_json = kRunArgs;
    run.example_json = "{\"command\":\"echo hello\"}";
    libliui_agency_command_desc write{};
    write.struct_size = static_cast<std::uint32_t>(sizeof(write));
    write.name = "terminal.write";
    write.description =
        "Write text or control bytes directly to the PTY without appending a "
        "newline (for interactive programs and control keys)";
    write.arguments_json = kWriteArgs;
    write.example_json = "{\"data\":\"\\u0003\"}";
    if (libliui_agency_world_add_command(impl.world, &run) !=
            LIBLIUI_RESULT_OK ||
        libliui_agency_world_add_command(impl.world, &write) !=
            LIBLIUI_RESULT_OK) {
        impl.error = "could not register the terminal commands";
        return false;
    }
    if (libliui_agency_world_add_command_result_handler(
            impl.world, &Impl::handle_command, &impl,
            &impl.command_route) != LIBLIUI_RESULT_OK) {
        impl.error = "could not register the terminal command handler";
        return false;
    }
    return true;
}

bool Lap::active() const noexcept {
    return impl_ != nullptr && impl_->host != nullptr;
}

bool Lap::atspi_available() const noexcept {
    return impl_ != nullptr && impl_->host != nullptr &&
           libliui_agency_host_atspi_available(impl_->host);
}

void Lap::tick() {
    if (impl_ == nullptr || impl_->host == nullptr) {
        return;
    }
    (void)libliui_agency_host_tick(impl_->host);
}

void Lap::capture_if_requested() {
    Impl &impl = *impl_;
    if (!impl.capture_wanted || impl.capture_in_flight ||
        impl.window == nullptr) {
        return;
    }
    impl.capture_wanted = false;
    impl.capture_in_flight = true;
    auto requested = impl.window->capture_next(
        [&impl](std::uint32_t width, std::uint32_t height,
                std::span<const std::uint8_t> pixels) {
            impl.capture_in_flight = false;
            if (width == 0 || height == 0 ||
                pixels.size() !=
                    static_cast<std::size_t>(width) * height * 4u) {
                return;
            }
            impl.frame.assign(pixels.begin(), pixels.end());
            impl.frame_width = width;
            impl.frame_height = height;
            ++impl.frame_generation;
        });
    if (!requested) {
        impl.capture_in_flight = false;
        impl.capture_wanted = true;
    }
}

const std::string &Lap::last_error() const noexcept {
    return impl_->error;
}

void Lap::publish(const Snapshot &snap, const LapGeometry &geometry,
                  std::string_view title, bool focused) {
    Impl &impl = *impl_;
    if (impl.world == nullptr || snap.cols == 0 || snap.rows == 0) {
        return;
    }

    // Window root: the first parentless node is the snapshot's window.
    libliui_agency_node_desc window_node{};
    window_node.struct_size =
        static_cast<std::uint32_t>(sizeof(window_node));
    window_node.id = kWindowNode;
    window_node.role = "window";
    const std::string window_name =
        title.empty() ? std::string{"litty"} : std::string{title};
    window_node.name = window_name.c_str();
    window_node.description = "litty terminal window";
    window_node.bounds[0] = 0.0;
    window_node.bounds[1] = 0.0;
    window_node.bounds[2] = geometry.window_width;
    window_node.bounds[3] = geometry.window_height;
    (void)libliui_agency_world_set_node(impl.world, &window_node);

    // Per-row cell descriptions borrowing the snapshot's strings.
    std::vector<std::vector<libliui_agency_text_cell>> storage(snap.rows);
    std::vector<libliui_agency_text_surface_line> lines(snap.rows);
    for (std::uint32_t row = 0; row < snap.rows; ++row) {
        auto &cells = storage[row];
        cells.reserve(snap.lines[row].size());
        for (const Cell &cell : snap.lines[row]) {
            if (cell.text.empty() || cell.style.invisible) {
                continue;
            }
            libliui_agency_text_cell desc{};
            desc.struct_size = static_cast<std::uint32_t>(sizeof(desc));
            desc.utf8 = cell.text.data();
            desc.utf8_length =
                static_cast<std::uint32_t>(cell.text.size());
            desc.column = cell.column;
            desc.span = cell.span;
            cells.push_back(desc);
        }
        libliui_agency_text_surface_line line{};
        line.struct_size = static_cast<std::uint32_t>(sizeof(line));
        line.cells = cells.empty() ? nullptr : cells.data();
        line.cell_count = static_cast<std::uint32_t>(cells.size());
        lines[row] = line;
    }

    libliui_agency_text_surface surface{};
    surface.struct_size = static_cast<std::uint32_t>(sizeof(surface));
    surface.lines = lines.data();
    surface.line_count = snap.rows;
    surface.origin_x = geometry.origin_x;
    surface.origin_y = geometry.origin_y;
    surface.cell_width = geometry.cell_width;
    surface.cell_height = geometry.cell_height;
    surface.caret = 0;
    surface.anchor = 0;
    surface.flags = LIBLIUI_AGENCY_NODE_FOCUSABLE |
                    (focused ? LIBLIUI_AGENCY_NODE_FOCUSED : 0u);
    surface.id = kTerminalNode;
    surface.parent = kWindowNode;
    surface.name = "Terminal";
    surface.description = "Visible terminal screen";
    surface.bounds[0] = geometry.origin_x;
    surface.bounds[1] = geometry.origin_y;
    surface.bounds[2] = geometry.cols * geometry.cell_width;
    surface.bounds[3] = geometry.rows * geometry.cell_height;

    std::uint32_t value_length = 0;
    std::uint32_t rect_count = 0;
    if (libliui_agency_text_surface_measure(&surface, &value_length,
                                            &rect_count) !=
        LIBLIUI_RESULT_OK) {
        return;
    }

    std::uint64_t caret = value_length;
    if (snap.cursor.in_viewport && snap.cursor.row < snap.rows &&
        snap.cursor.column < snap.cols) {
        std::uint32_t offset = 0;
        if (libliui_agency_text_surface_offset(
                &surface, snap.cursor.row, snap.cursor.column, &offset) ==
            LIBLIUI_RESULT_OK) {
            caret = offset;
        }
    }
    surface.caret = caret;
    surface.anchor = caret;

    // Only rebuild the node when the projected content or geometry changed.
    std::string signature = build_value(snap);
    signature += "\n#title=";
    signature += window_name;
    signature += focused ? "\n#focus=1" : "\n#focus=0";
    signature += "\n#caret=" + std::to_string(caret);
    signature += "\n#cells=" + std::to_string(geometry.cols) + "x" +
                 std::to_string(geometry.rows);
    signature += "\n#window=" + std::to_string(geometry.window_width) + "x" +
                 std::to_string(geometry.window_height);
    signature += "\n#origin=" + std::to_string(geometry.origin_x) + "," +
                 std::to_string(geometry.origin_y);
    signature += "\n#cell=" + std::to_string(geometry.cell_width) + "," +
                 std::to_string(geometry.cell_height);
    if (signature == impl.last_signature) {
        return;
    }

    std::vector<char> value_buffer(
        static_cast<std::size_t>(value_length) + 1, '\0');
    std::vector<double> rects(static_cast<std::size_t>(rect_count) * 4);
    libliui_agency_node_desc node{};
    node.struct_size = static_cast<std::uint32_t>(sizeof(node));
    const libliui_result projected = libliui_agency_text_surface_project(
        &surface, &node, value_buffer.data(), value_length + 1,
        rects.empty() ? nullptr : rects.data(), rect_count);
    if (projected != LIBLIUI_RESULT_OK) {
        impl.error = "text surface projection failed";
        return;
    }
    if (libliui_agency_world_set_node(impl.world, &node) ==
        LIBLIUI_RESULT_OK) {
        impl.last_signature = std::move(signature);
    }
}

} // namespace litty
