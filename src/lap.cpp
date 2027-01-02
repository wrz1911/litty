#include "lap.hpp"
#include "terminal_actions.hpp"

#include <libliui/agency/agency.h>
#include <libliui/agency/text_surface.h>
#include <libliui/agency_host/host.h>
#include <libliui/core/application.hpp>
#include <libliui/core/window.hpp>
#include <libliui/image/image.h>

#include <nlohmann/json.hpp>
#include <xkbcommon/xkbcommon.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace litty {
namespace {

constexpr const char *kWindowNode = "litty.window";
constexpr const char *kTerminalNode = "litty.terminal";
constexpr const char *kConsentNode = "litty.consent";
const char *const kConsentActions[] = {"allow", "deny"};
const libliui_agency_action_desc kConsentActionDetails[] = {
    {.struct_size = sizeof(libliui_agency_action_desc),
     .name = "allow",
     .description =
         "Allow the pending agent connection with its requested capabilities",
     .arguments_json = "{}",
     .example_json = "{}"},
    {.struct_size = sizeof(libliui_agency_action_desc),
     .name = "deny",
     .description = "Deny the pending agent connection",
     .arguments_json = "{}",
     .example_json = "{}"},
};

struct CodePointPos {
    std::uint16_t line = 0;
    std::uint16_t column = 0;
    std::uint16_t span = 0;
};

struct BuiltValue {
    std::string value;
    std::vector<CodePointPos> positions; // one per codepoint of value
    CodePointPos end_position{};         // byte-after-value position
};

std::size_t utf8_length(unsigned char lead) {
    if (lead < 0x80) {
        return 1;
    }
    if ((lead & 0xe0) == 0xc0) {
        return 2;
    }
    if ((lead & 0xf0) == 0xe0) {
        return 3;
    }
    if ((lead & 0xf8) == 0xf0) {
        return 4;
    }
    return 1;
}

// Build the projected value exactly as the text-surface contract defines it
// (cells in column order, gaps as spaces, trailing blanks omitted, lines
// joined with '\n') and remember the grid position of every codepoint so
// byte-offset selection requests map back to cells. Only visible cells are
// exposed: hidden text must not leak to agents or screen readers.
BuiltValue build_value(const Snapshot &snap) {
    BuiltValue out;
    const auto append_cluster = [&out](std::string_view text,
                                       const CodePointPos &position) {
        out.value.append(text);
        std::size_t index = 0;
        while (index < text.size()) {
            const std::size_t len =
                utf8_length(static_cast<unsigned char>(text[index]));
            index += std::min(len, text.size() - index);
            out.positions.push_back(position);
        }
    };
    for (std::uint32_t row = 0; row < snap.rows; ++row) {
        std::uint32_t next = 0;
        for (const Cell &cell : snap.lines[row]) {
            if (cell.text.empty() || cell.style.invisible) {
                continue;
            }
            for (std::uint32_t column = next; column < cell.column; ++column) {
                out.value.push_back(' ');
                out.positions.push_back(CodePointPos{
                    static_cast<std::uint16_t>(row),
                    static_cast<std::uint16_t>(column), 1});
            }
            append_cluster(
                cell.text,
                CodePointPos{static_cast<std::uint16_t>(row), cell.column,
                             cell.span});
            next = static_cast<std::uint32_t>(cell.column) + cell.span;
        }
        const CodePointPos line_end{static_cast<std::uint16_t>(row),
                                    static_cast<std::uint16_t>(next), 0};
        if (row + 1 < snap.rows) {
            out.value.push_back('\n');
            out.positions.push_back(line_end);
        } else {
            out.end_position = line_end;
        }
    }
    return out;
}

std::size_t codepoint_index_at(std::string_view value,
                               std::uint64_t offset) {
    std::size_t index = 0;
    std::size_t position = 0;
    while (position < value.size() && position < offset) {
        position += std::min(
            utf8_length(static_cast<unsigned char>(value[position])),
            value.size() - position);
        ++index;
    }
    return index;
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

// Encode one premultiplied BGRA window frame as a straight-alpha PNG through
// libliui_image. The frame comes from libliui's window capture (premultiplied
// BGRA), while libliui_image_create takes premultiplied RGBA.
bool encode_png_frame(const std::vector<std::uint8_t> &frame,
                      std::uint32_t width, std::uint32_t height,
                      std::vector<std::uint8_t> &out) {
    if (width == 0 || height == 0) {
        return false;
    }
    const std::size_t pixel_count =
        static_cast<std::size_t>(width) * height;
    if (frame.size() != pixel_count * 4u) {
        return false;
    }
    std::vector<std::uint8_t> rgba(frame.size());
    for (std::size_t i = 0; i < frame.size(); i += 4u) {
        rgba[i] = frame[i + 2];
        rgba[i + 1] = frame[i + 1];
        rgba[i + 2] = frame[i];
        rgba[i + 3] = frame[i + 3];
    }
    libliui_image *image = nullptr;
    if (libliui_image_create(width, height, rgba.data(),
                             static_cast<std::uint32_t>(rgba.size()),
                             &image) != LIBLIUI_RESULT_OK ||
        image == nullptr) {
        if (image != nullptr) {
            libliui_image_destroy(image);
        }
        return false;
    }
    libliui_image_buffer buffer{};
    buffer.struct_size = sizeof(buffer);
    const libliui_result result = libliui_image_encode_png(image, &buffer);
    bool ok = false;
    if (result == LIBLIUI_RESULT_OK && buffer.data != nullptr &&
        buffer.length > 0) {
        const auto *bytes =
            static_cast<const std::uint8_t *>(buffer.data);
        out.assign(bytes, bytes + buffer.length);
        ok = true;
    }
    libliui_image_buffer_destroy(&buffer);
    libliui_image_destroy(image);
    return ok;
}

std::string truncate_utf8(std::string_view text, std::size_t max_bytes) {
    if (text.size() <= max_bytes) {
        return std::string{text};
    }
    std::size_t length = max_bytes;
    while (length > 0 &&
           (static_cast<unsigned char>(text[length]) & 0xc0) == 0x80) {
        --length;
    }
    return std::string{text.substr(0, length)};
}

std::string capability_names(std::uint32_t capabilities) {
    std::string out;
    const auto add = [&](std::uint32_t bit, std::string_view name) {
        if ((capabilities & bit) == 0) {
            return;
        }
        if (!out.empty()) {
            out += ", ";
        }
        out += name;
    };
    add(LIBLIUI_AGENCY_CAPABILITY_OBSERVE, "observe");
    add(LIBLIUI_AGENCY_CAPABILITY_ACT, "act");
    add(LIBLIUI_AGENCY_CAPABILITY_INPUT, "input");
    add(LIBLIUI_AGENCY_CAPABILITY_COMMAND, "command");
    add(LIBLIUI_AGENCY_CAPABILITY_RENDER, "render");
    return out.empty() ? std::string{"none"} : out;
}

} // namespace

struct Lap::Impl {
    libliui_agency_host *host = nullptr;
    libliui_agency_world *world = nullptr;
    libliui::core::Application *app_loop = nullptr;
    std::map<int, libliui::core::EventSource> fd_sources;
    std::atomic<bool> io_poll_posted{false};
    bool closing = false;
    std::string socket_path;
    std::string app_version;
    std::string error;
    struct TerminalState {
        std::string signature;
        std::string value;
        std::vector<CodePointPos> positions;
        CodePointPos end_position{};
    };
    std::unordered_map<std::string, TerminalState> terminal_states;
    std::string active_node_id;
    libliui::core::Window *window = nullptr;
    LapOps ops;
    LapGeometry last_geometry;
    std::uint64_t command_route = 0;
    std::vector<std::uint8_t> frame;
    std::uint32_t frame_width = 0;
    std::uint32_t frame_height = 0;
    std::uint64_t frame_generation = 0;
    bool capture_wanted = false;
    bool capture_in_flight = false;
    bool auto_allow = false;
    bool server_enabled = false;
    bool pending_active = false;
    std::uint64_t pending_request_id = 0;
    std::uint32_t pending_uid = 0;
    std::uint32_t pending_pid = 0;
    bool agent_bar_visible = false;
    std::uint32_t pending_capabilities = 0;
    std::string pending_profile;
    std::optional<bool> deferred_decision;
    std::string agent_status_text;
    int last_activity_kind = 0; // 0 none, 1 operate, 2 present
    std::chrono::steady_clock::time_point last_agent_activity{};
    std::chrono::steady_clock::time_point last_client_poll{};
    int cached_active_clients = 0;
    int cached_connected_clients = 0;

    static libliui_result LIBLIUI_CALL handle_input(void *userdata,
                                                     const char *event_json);
    static libliui_result LIBLIUI_CALL handle_render(void *userdata,
                                                      const char *params_json,
                                                      char **out_json);
    static libliui_result LIBLIUI_CALL handle_command(void *userdata,
                                                       const char *name,
                                                       const char *args_json,
                                                       char **out_result_json,
                                                       char **out_error_message);
    static libliui_result LIBLIUI_CALL handle_action(void *userdata,
                                                      const char *node,
                                                      const char *action,
                                                      const char *args_json);
    static void LIBLIUI_CALL on_fd_watch(void *userdata, int fd, bool active,
                                         uint32_t events);
    void on_fd_watch_impl(int fd, bool active, uint32_t events);
    void schedule_io_tick();
    static void io_tick_task(void *userdata);
    void tick_impl();
    [[nodiscard]] libliui_result announce(std::string_view message,
                                          bool assertive) const;
    void poll_authorizations();
    [[nodiscard]] libliui_result apply_pending_decision(bool allow);
    void publish_consent_node(const PendingAuthorization &authorization);
    void clear_consent_node();
    void mark_agent_activity(int kind);
    void refresh_agent_status();
    void publish_terminal(const LapSessionView &view,
                          const LapGeometry &geometry, bool focused);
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
        if (type == "key" || type == "pointer" || type == "text" ||
            type == "ime") {
            self->mark_agent_activity(1);
        }
        if (type == "focus") {
            if (self->window == nullptr) {
                return LIBLIUI_RESULT_INVALID_STATE;
            }
            if (!event.contains("focused") ||
                !event["focused"].is_boolean()) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const auto injected =
                self->window->inject_focus(event["focused"].get<bool>());
            if (!injected) {
                return injected.error().code;
            }
            return LIBLIUI_RESULT_OK;
        }
        if (type == "pointer") {
            if (self->window == nullptr) {
                return LIBLIUI_RESULT_INVALID_STATE;
            }
            libliui::core::PointerEvent pointer{};
            const std::string phase =
                event.value("phase", std::string{"move"});
            if (phase == "enter") {
                pointer.type = libliui::core::PointerEventType::enter;
            } else if (phase == "leave") {
                pointer.type = libliui::core::PointerEventType::leave;
            } else if (phase == "move" || phase == "motion") {
                pointer.type = libliui::core::PointerEventType::move;
            } else if (phase == "press") {
                pointer.type = libliui::core::PointerEventType::press;
            } else if (phase == "release") {
                pointer.type = libliui::core::PointerEventType::release;
            } else if (phase == "scroll") {
                pointer.type = libliui::core::PointerEventType::scroll;
            } else if (phase == "relative_motion") {
                pointer.type =
                    libliui::core::PointerEventType::relative_motion;
            } else {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            pointer.x = event.value("x", 0.0f);
            pointer.y = event.value("y", 0.0f);
            pointer.scroll_x = event.value("scroll_x", 0.0f);
            pointer.scroll_y = event.value("scroll_y", 0.0f);
            pointer.relative_x = event.value("relative_x", 0.0f);
            pointer.relative_y = event.value("relative_y", 0.0f);
            pointer.wheel = event.value("wheel", false);
            pointer.stop = event.value("stop", false);
            pointer.double_click = event.value("double_click", false);
            pointer.cancelled = event.value("cancelled", false);
            pointer.click_count = static_cast<std::uint32_t>(
                std::clamp<std::int64_t>(event.value("click_count", 0), 0, 4));
            pointer.time = static_cast<std::uint32_t>(std::clamp<std::int64_t>(
                event.value("time", 0), 0, 0xffffffffLL));
            if (event.contains("mods") && event["mods"].is_number()) {
                const auto raw = event["mods"].get<std::int64_t>();
                if (raw >= 0) {
                    pointer.mods = static_cast<std::uint32_t>(raw) & 0x0fu;
                }
            }
            const std::string button =
                event.value("button", std::string{});
            if (button == "left") {
                pointer.button = libliui::core::PointerButton::left;
            } else if (button == "right") {
                pointer.button = libliui::core::PointerButton::right;
            } else if (button == "middle") {
                pointer.button = libliui::core::PointerButton::middle;
            }
            const auto injected = self->window->inject_pointer(pointer);
            if (!injected) {
                return injected.error().code;
            }
            return LIBLIUI_RESULT_OK;
        }
        if (type == "text" || type == "ime") {
            if (self->window == nullptr) {
                return LIBLIUI_RESULT_INVALID_STATE;
            }
            const std::string fallback =
                type == "text" ? event.value("text", std::string{})
                               : std::string{};
            const std::string commit =
                event.value("commit", fallback);
            const std::string preedit =
                event.value("preedit", std::string{});
            libliui::core::TextInputEvent text{};
            text.commit = commit;
            text.preedit = preedit;
            text.preedit_cursor = event.value("preedit_cursor", -1);
            text.preedit_cursor_end = event.value("preedit_cursor_end", -1);
            text.delete_before = static_cast<std::uint32_t>(
                std::clamp<std::int64_t>(
                    event.value("delete_before", 0), 0, 100000));
            text.delete_after = static_cast<std::uint32_t>(
                std::clamp<std::int64_t>(
                    event.value("delete_after", 0), 0, 100000));
            const auto injected = self->window->inject_text_input(text);
            if (!injected) {
                return injected.error().code;
            }
            return LIBLIUI_RESULT_OK;
        }
        if (type != "key") {
            // Other event types (touch, etc.) are not wired yet.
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
    if (format != "bgra8" && format != "png") {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    if (transport != "auto" && transport != "inline" &&
        transport != "artifact") {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }

    std::vector<std::uint8_t> png_frame;
    const std::uint8_t *payload = self->frame.data();
    std::size_t payload_size = self->frame.size();
    std::string encoding = "bgra8";
    std::string media_type = "image/bgra8";
    if (format == "png") {
        if (!encode_png_frame(self->frame, self->frame_width,
                              self->frame_height, png_frame)) {
            return LIBLIUI_RESULT_INTERNAL;
        }
        payload = png_frame.data();
        payload_size = png_frame.size();
        encoding = "png";
        media_type = "image/png";
    }
    nlohmann::json result{{"width", self->frame_width},
                          {"height", self->frame_height},
                          {"encoding", encoding},
                          {"frame_generation", self->frame_generation}};
    const bool artifact =
        transport == "artifact" ||
        (transport == "auto" &&
         ((payload_size + 2u) / 3u) * 4u > (2u << 20));
    if (artifact) {
        char *id = nullptr;
        const libliui_result stored = libliui_agency_world_put_blob(
            self->world, payload, payload_size, media_type.c_str(), &id);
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
                              {"size", payload_size},
                              {"media_type", media_type}};
        result["artifact_id"] = id_string;
    } else {
        result["transport"] = "inline";
        result["image_base64"] =
            encode_base64(payload, payload_size);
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
    char **out_result_json, char **out_error_message) {
    auto *self = static_cast<Impl *>(userdata);
    if (out_error_message != nullptr) {
        *out_error_message = nullptr;
    }
    if (self == nullptr || name == nullptr || args_json == nullptr ||
        out_result_json == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_result_json = nullptr;
    // LAP 0.3: non-OK (except UNSUPPORTED) surfaces this exact reason in
    // JSON-RPC error.message so agents can self-correct.
    const auto fail = [out_error_message](libliui_result code,
                                          std::string_view message)
        -> libliui_result {
        if (out_error_message != nullptr &&
            code != LIBLIUI_RESULT_OK &&
            code != LIBLIUI_RESULT_UNSUPPORTED && !message.empty()) {
            char *copy = static_cast<char *>(std::malloc(message.size() + 1u));
            if (copy != nullptr) {
                std::memcpy(copy, message.data(), message.size());
                copy[message.size()] = '\0';
                *out_error_message = copy;
            }
        }
        return code;
    };
    try {
        const std::string command_name(name);
        const bool is_run = command_name == "terminal.run";
        const bool is_write = command_name == "terminal.write";
        const bool is_status = command_name == "terminal.status";
        const bool is_announce = command_name == "terminal.announce";
        const bool is_open = command_name == "terminal.session.open";
        const bool is_close = command_name == "terminal.session.close";
        const bool is_activate = command_name == "terminal.session.activate";
        const bool is_tabs = command_name == "terminal.tabs";
        const bool is_overlay = command_name == "terminal.overlay";
        if (!is_run && !is_write && !is_status && !is_announce && !is_open &&
            !is_close && !is_activate && !is_tabs && !is_overlay) {
            return LIBLIUI_RESULT_UNSUPPORTED;
        }
        if (is_run) {
            self->mark_agent_activity(2);
        } else if (is_write || is_open || is_close || is_activate) {
            self->mark_agent_activity(1);
        }
        const auto args = nlohmann::json::parse(args_json);
        if (!args.is_object()) {
            return fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                        "arguments must be a JSON object");
        }
        if (is_open) {
            if (!self->ops.open_session) {
                return LIBLIUI_RESULT_UNSUPPORTED;
            }
            std::string title;
            if (args.contains("title")) {
                if (!args["title"].is_string()) {
                    return fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                                "title must be a string");
                }
                title = truncate_utf8(args["title"].get<std::string>(), 256);
            }
            bool activate = true;
            if (args.contains("activate")) {
                if (!args["activate"].is_boolean()) {
                    return fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                                "activate must be a boolean");
                }
                activate = args["activate"].get<bool>();
            }
            const auto opened = self->ops.open_session(title, activate);
            if (!opened.has_value()) {
                return fail(LIBLIUI_RESULT_INVALID_STATE,
                            "could not open a new terminal PTY session");
            }
            if (activate || self->active_node_id.empty()) {
                self->active_node_id = *opened;
            }
            return emit_json_result(
                out_result_json,
                nlohmann::json{{"node", *opened},
                               {"title", title},
                               {"activated", activate}});
        }
        const auto target_node = [&]() -> std::optional<std::string> {
            if (args.contains("node")) {
                if (!args["node"].is_string()) {
                    return std::nullopt;
                }
                const std::string target = args["node"].get<std::string>();
                if (target.empty() || target.size() > 128) {
                    return std::nullopt;
                }
                return target;
            }
            if (!self->active_node_id.empty()) {
                return self->active_node_id;
            }
            return std::string{kTerminalNode};
        };
        if (is_tabs) {
            if (!self->ops.list_tabs) {
                return LIBLIUI_RESULT_UNSUPPORTED;
            }
            const auto tabs = self->ops.list_tabs();
            nlohmann::json items = nlohmann::json::array();
            std::string active_node;
            for (const auto &tab : tabs) {
                if (tab.active) {
                    active_node = tab.node;
                }
                items.push_back(nlohmann::json{{"node", tab.node},
                                               {"label", tab.label},
                                               {"title", tab.title},
                                               {"active", tab.active}});
            }
            return emit_json_result(
                out_result_json,
                nlohmann::json{{"tabs", std::move(items)},
                               {"count", tabs.size()},
                               {"active_node", active_node}});
        }
        if (is_overlay) {
            const std::string kind =
                self->ops.overlay_kind ? self->ops.overlay_kind() : std::string{};
            nlohmann::json boxes = nlohmann::json::array();
            if (self->ops.overlay_controls) {
                for (const auto &b : self->ops.overlay_controls()) {
                    boxes.push_back(nlohmann::json{{"id", b.id},
                                                   {"x", b.x},
                                                   {"y", b.y},
                                                   {"w", b.width},
                                                   {"h", b.height}});
                }
            }
            return emit_json_result(
                out_result_json,
                nlohmann::json{{"open", !kind.empty()},
                               {"kind", kind.empty() ? "none" : kind},
                               {"controls", std::move(boxes)}});
        }
        if (is_close) {
            if (!self->ops.close_session) {
                return LIBLIUI_RESULT_UNSUPPORTED;
            }
            const auto node = target_node();
            if (!node.has_value()) {
                return fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                            "node must be a non-empty string of at most 128 bytes");
            }
            const int remaining = self->ops.close_session(*node);
            if (remaining < 0) {
                return fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                            "unknown terminal node: " + *node);
            }
            return emit_json_result(
                out_result_json,
                nlohmann::json{{"node", *node},
                               {"closing", true},
                               {"remaining", remaining}});
        }
        if (is_activate) {
            if (!self->ops.activate_session) {
                return LIBLIUI_RESULT_UNSUPPORTED;
            }
            if (!args.contains("node") || !args["node"].is_string()) {
                return fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                            "node must be a string");
            }
            const std::string node = args["node"].get<std::string>();
            if (node.empty() || node.size() > 128) {
                return fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                            "node must be a non-empty string of at most 128 bytes");
            }
            if (!self->ops.activate_session(node)) {
                return fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                            "unknown terminal node: " + node);
            }
            self->active_node_id = node;
            return emit_json_result(
                out_result_json,
                nlohmann::json{{"node", node}, {"active", true}});
        }
        if (is_announce) {
            if (!args.contains("message") || !args["message"].is_string()) {
                return fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                            "message must be a string");
            }
            const std::string message = args["message"].get<std::string>();
            if (message.empty() || message.size() > 4096) {
                return fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                            "message must be 1..4096 bytes");
            }
            bool assertive = false;
            if (args.contains("priority")) {
                if (!args["priority"].is_string()) {
                    return fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                                "priority must be a string (polite or assertive)");
                }
                const std::string priority =
                    args["priority"].get<std::string>();
                if (priority == "assertive") {
                    assertive = true;
                } else if (priority != "polite") {
                    return fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                                "priority must be polite or assertive");
                }
            }
            const libliui_result announced =
                self->announce(message, assertive);
            return emit_json_result(
                out_result_json,
                nlohmann::json{{"announced",
                                announced == LIBLIUI_RESULT_OK}});
        }
        if (is_status) {
            if (!self->ops.status) {
                return LIBLIUI_RESULT_UNSUPPORTED;
            }
            const auto node = target_node();
            if (!node.has_value()) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const auto status_value = self->ops.status(*node);
            if (!status_value.has_value()) {
                return fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                            "unknown terminal node: " + *node);
            }
            const TerminalStatus &status = *status_value;
            const nlohmann::json result = {
                {"node", *node},
                {"cols", status.cols},
                {"rows", status.rows},
                {"total_rows", status.total_rows},
                {"scrollback_rows", status.scrollback_rows},
                {"alternate_screen", status.alternate_screen},
                {"mouse_tracking", status.mouse_tracking},
                {"mouse_mode", status.mouse_mode},
                {"mouse_format", status.mouse_format},
                {"mouse_shift_capture", status.mouse_shift_capture},
                {"focus_reporting", status.focus_reporting},
                {"authorization_pending", self->pending_active},
                {"authorization_auto_allow", self->auto_allow},
                {"agent_status", self->agent_status_text},
                {"agent_bar_visible", self->agent_bar_visible},
                {"keyboard_flags", status.keyboard_flags},
                {"cursor",
                 {{"x", status.cursor_x},
                  {"y", status.cursor_y},
                  {"visible", status.cursor_visible},
                  {"blinking", status.cursor_blinking}}},
                {"scrollbar",
                 {{"total", status.scrollbar_total},
                  {"offset", status.scrollbar_offset},
                  {"len", status.scrollbar_len}}},
                {"title", status.title},
            };
            return emit_json_result(out_result_json, result);
        }
        const char *const field = is_run ? "command" : "data";
        if (!args.contains(field) || !args[field].is_string()) {
            return fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                        std::string("missing string field: ") + field);
        }
        const std::string value = args[field].get<std::string>();
        constexpr std::size_t kMaxBytes = 64u * 1024u;
        if (value.size() > kMaxBytes) {
            return fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                        "input exceeds the 64 KiB limit");
        }
        if (is_run && value.find_first_of("\r\n") != std::string::npos) {
            return fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                        "terminal.run takes one line; use terminal.write for newlines");
        }
        const auto node = target_node();
        if (!node.has_value()) {
            return fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                        "node must be a non-empty string of at most 128 bytes");
        }
        if (!self->ops.write_pty) {
            return LIBLIUI_RESULT_UNSUPPORTED;
        }
        if (is_run) {
            std::string line = value;
            line.push_back('\r');
            if (!self->ops.write_pty(*node, line)) {
                return fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                            "target terminal session is unavailable: " + *node);
            }
            // Screen-reader users learn that an agent drove the PTY; polite
            // announcements coalesce in the AT-SPI bridge's fixed window.
            std::string announcement = "Agent ran: ";
            announcement += value;
            (void)self->announce(announcement, false);
            return emit_json_result(
                out_result_json,
                nlohmann::json{{"bytes", line.size()},
                               {"command", value},
                               {"node", *node}});
        }
        if (!self->ops.write_pty(*node, value)) {
            return fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                        "target terminal session is unavailable: " + *node);
        }
        return emit_json_result(
            out_result_json,
            nlohmann::json{{"bytes", value.size()}, {"node", *node}});
    } catch (const std::exception &) {
        return fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                    "invalid JSON arguments for command");
    }
}

libliui_result Lap::Impl::announce(std::string_view message,
                                   bool assertive) const {
    if (host == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    const std::string text = truncate_utf8(message, 4000);
    if (text.empty()) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const std::uint32_t priority =
        assertive ? LIBLIUI_AGENCY_ATSPI_ANNOUNCEMENT_ASSERTIVE
                  : LIBLIUI_AGENCY_ATSPI_ANNOUNCEMENT_POLITE;
    libliui_result announced = libliui_agency_host_announce(
        host, kTerminalNode, text.data(),
        static_cast<std::uint32_t>(text.size()), priority);
    if (announced != LIBLIUI_RESULT_OK) {
        // The terminal node may not be in a synced snapshot yet; the
        // application root always exists.
        announced = libliui_agency_host_announce(
            host, nullptr, text.data(),
            static_cast<std::uint32_t>(text.size()), priority);
    }
    return announced;
}

void Lap::Impl::publish_consent_node(
    const PendingAuthorization &authorization) {
    if (world == nullptr) {
        return;
    }
    const std::string description =
        "Agent process " + std::to_string(authorization.pid) + " (uid " +
        std::to_string(authorization.uid) + ") requests profile " +
        authorization.profile + " with capabilities: " +
        authorization.capability_names +
        ". Press Enter to allow or Escape to deny.";
    libliui_agency_node_desc node{};
    node.struct_size = static_cast<std::uint32_t>(sizeof(node));
    node.id = kConsentNode;
    node.parent = kWindowNode;
    node.role = "dialog";
    node.name = "Agent access request";
    node.description = description.c_str();
    node.help_text =
        "Enter allows, Escape denies; AT-SPI actions: allow, deny";
    node.bounds[2] = static_cast<double>(last_geometry.window_width);
    node.bounds[3] = static_cast<double>(last_geometry.window_height);
    node.flags = LIBLIUI_AGENCY_NODE_HOST_ONLY;
    node.actions = kConsentActions;
    node.action_count = 2;
    node.action_details = kConsentActionDetails;
    node.action_detail_count = 2;
    if (libliui_agency_world_set_node(world, &node) != LIBLIUI_RESULT_OK) {
        error = "could not publish the authorization request node";
    }
}

void Lap::Impl::clear_consent_node() {
    if (world != nullptr) {
        (void)libliui_agency_world_remove_node(world, kConsentNode);
    }
}

void Lap::Impl::mark_agent_activity(int kind) {
    last_activity_kind = kind;
    last_agent_activity = std::chrono::steady_clock::now();
}

libliui_result Lap::Impl::apply_pending_decision(bool allow) {
    if (!pending_active || host == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    const std::uint64_t request_id = pending_request_id;
    const libliui_result decided = libliui_agency_host_decide_authorization(
        host, request_id,
        allow ? LIBLIUI_AGENCY_AUTHORIZATION_ALLOW
              : LIBLIUI_AGENCY_AUTHORIZATION_DENY,
        allow ? pending_capabilities : 0u);
    pending_active = false;
    pending_request_id = 0;
    pending_uid = 0;
    pending_pid = 0;
    pending_capabilities = 0;
    pending_profile.clear();
    clear_consent_node();
    if (decided == LIBLIUI_RESULT_OK) {
        (void)announce(allow ? "Agent 访问已允许" : "Agent 访问已拒绝", false);
    } else if (decided == LIBLIUI_RESULT_INVALID_STATE) {
        (void)announce("Agent 访问请求已过期", false);
    }
    if (ops.authorization_decided) {
        ops.authorization_decided(request_id,
                                  decided == LIBLIUI_RESULT_OK && allow);
    }
    return decided;
}

void Lap::Impl::poll_authorizations() {
    if (host == nullptr || auto_allow || pending_active ||
        !ops.authorization_requested) {
        return;
    }
    libliui_agency_authorization *authorization = nullptr;
    const libliui_result polled =
        libliui_agency_host_next_authorization(host, &authorization);
    if (polled != LIBLIUI_RESULT_OK || authorization == nullptr) {
        if (authorization != nullptr) {
            libliui_agency_authorization_destroy(authorization);
        }
        return;
    }
    PendingAuthorization pending;
    pending.request_id = authorization->request_id;
    pending.uid = authorization->peer.uid;
    pending.pid = authorization->peer.pid;
    pending.profile = std::string(
        authorization->profile,
        strnlen(authorization->profile, sizeof(authorization->profile)));
    pending.capabilities = authorization->requested_capabilities;
    pending.capability_names = capability_names(pending.capabilities);
    libliui_agency_authorization_destroy(authorization);

    pending_active = true;
    pending_request_id = pending.request_id;
    pending_uid = pending.uid;
    pending_pid = pending.pid;
    pending_capabilities = pending.capabilities;
    pending_profile = pending.profile;
    publish_consent_node(pending);
    const std::string message =
        "Agent 访问请求，来自 pid " + std::to_string(pending.pid) +
        "。按 Enter 允许，按 Esc 拒绝。";
    (void)announce(message, true);
    ops.authorization_requested(pending);
}

void Lap::Impl::refresh_agent_status() {
    const auto now = std::chrono::steady_clock::now();
    const bool recent =
        last_activity_kind != 0 &&
        now - last_agent_activity < std::chrono::seconds(2);
    if (server_enabled && host != nullptr &&
        now - last_client_poll > std::chrono::milliseconds(100)) {
        last_client_poll = now;
        libliui_agency_client_info *clients = nullptr;
        std::uint32_t count = 0;
        int active = 0;
        int pending = 0;
        int connected = 0;
        if (libliui_agency_host_list_clients(host, &clients, &count) ==
                LIBLIUI_RESULT_OK &&
            clients != nullptr) {
            connected = static_cast<int>(count);
            for (std::uint32_t i = 0; i < count; ++i) {
                if (clients[i].state ==
                    LIBLIUI_AGENCY_CLIENT_STATE_ACTIVE) {
                    ++active;
                } else if (clients[i].state ==
                           LIBLIUI_AGENCY_CLIENT_STATE_PENDING) {
                    ++pending;
                }
            }
            libliui_agency_client_info_array_destroy(clients);
        }
        cached_active_clients = active;
        cached_connected_clients = connected;
        if (pending_active && pending == 0 &&
            !deferred_decision.has_value()) {
            // The asking client disconnected while the prompt was open.
            const std::uint64_t expired_id = pending_request_id;
            pending_active = false;
            pending_request_id = 0;
            pending_uid = 0;
            pending_pid = 0;
            pending_capabilities = 0;
            pending_profile.clear();
            clear_consent_node();
            (void)announce("Agent 访问请求已过期", false);
            if (ops.authorization_decided) {
                ops.authorization_decided(expired_id, false);
            }
        }
    }
    std::string status;
    if (pending_active) {
        status = "Agent 访问请求（pid " + std::to_string(pending_pid) +
                 "）— Enter 允许 · Esc 拒绝";
    } else if (recent) {
        status = last_activity_kind == 2 ? "Agent 正在演示…"
                                         : "Agent 正在操作…";
    } else if (cached_active_clients > 0) {
        status = "Agent 已连接";
    } else if (server_enabled) {
        status = "Agent 未连接";
    }
    // The bar is hidden normally and auto-appears while an agent is operating
    // or waiting for the user's input (authorization / explicit question).
    const bool show_bar = pending_active || recent;
    if (status != agent_status_text || show_bar != agent_bar_visible) {
        agent_status_text = status;
        agent_bar_visible = show_bar;
        if (ops.agent_status) {
            ops.agent_status(agent_status_text, agent_bar_visible);
        }
    }
}

namespace {

int line_of_offset(const std::string &value, std::uint64_t offset) {
    if (offset > value.size()) {
        offset = value.size();
    }
    int line = 0;
    for (std::size_t i = 0; i < offset; ++i) {
        if (value[i] == '\n') {
            ++line;
        }
    }
    return line;
}

std::uint64_t json_byte_offset(const nlohmann::json &args, const char *name) {
    if (!args.contains(name) || !args[name].is_number()) {
        return 0;
    }
    if (args[name].is_number_unsigned()) {
        return args[name].get<std::uint64_t>();
    }
    const auto raw = args[name].get<std::int64_t>();
    return raw > 0 ? static_cast<std::uint64_t>(raw) : 0;
}

} // namespace

// World action handler. `scroll` is used by AT-SPI text scrolling (which
// sends its own type/start/end/to_point arguments) and by agents (delta /
// to / row). It only moves the viewport; the next frame republishes the
// visible screen through the same terminal node.
libliui_result LIBLIUI_CALL Lap::Impl::handle_action(void *userdata,
                                                     const char *node,
                                                     const char *action,
                                                     const char *args_json) {
    auto *self = static_cast<Impl *>(userdata);
    if (self == nullptr || node == nullptr || action == nullptr ||
        args_json == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (self->world != nullptr) {
        (void)libliui_agency_world_set_error_message(self->world, nullptr);
    }
    const auto fail = [self](libliui_result code, std::string_view message) {
        if (self->world != nullptr && code != LIBLIUI_RESULT_OK &&
            code != LIBLIUI_RESULT_UNSUPPORTED) {
            const std::string text(message);
            (void)libliui_agency_world_set_error_message(self->world,
                                                         text.c_str());
        }
        return code;
    };
    if (std::strcmp(node, kConsentNode) == 0) {
        const bool allow = std::strcmp(action, "allow") == 0;
        const bool deny = std::strcmp(action, "deny") == 0;
        if (!allow && !deny) {
            return LIBLIUI_RESULT_UNSUPPORTED;
        }
        if (!self->pending_active) {
            return fail(LIBLIUI_RESULT_INVALID_STATE,
                        "no authorization request is pending");
        }
        if (!self->deferred_decision.has_value()) {
            self->deferred_decision.emplace(allow);
        }
        return LIBLIUI_RESULT_OK;
    }
    const auto node_it = self->terminal_states.find(node);
    if (node_it == self->terminal_states.end()) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    const TerminalState &state = node_it->second;
    const bool is_scroll = std::strcmp(action, "scroll") == 0;
    const bool is_select =
        std::strcmp(action, "set_text_selection") == 0;
    if (!is_scroll && !is_select) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    if (is_scroll && !self->ops.scroll) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    if (is_select && !self->ops.select) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    try {
        const auto args = nlohmann::json::parse(args_json);
        if (!args.is_object()) {
            return fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                        "arguments must be a JSON object");
        }
        if (is_select) {
            if (!args.contains("caret") || !args.contains("anchor") ||
                !args["caret"].is_number() || !args["anchor"].is_number()) {
                return fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                            "caret and anchor must be integer byte offsets");
            }
            const auto anchor_raw = args["anchor"].get<std::int64_t>();
            const auto caret_raw = args["caret"].get<std::int64_t>();
            if (anchor_raw < 0 || caret_raw < 0) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const std::uint64_t start = static_cast<std::uint64_t>(
                std::min(anchor_raw, caret_raw));
            const std::uint64_t end = static_cast<std::uint64_t>(
                std::max(anchor_raw, caret_raw));
            if (start > state.value.size() ||
                end > state.value.size()) {
                return fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                            "caret/anchor exceed the published text size (" +
                                std::to_string(state.value.size()) + " bytes)");
            }
            if (start == end) {
                LapSelectionCommand command{};
                command.clear = true;
                return self->ops.select(node, command)
                           ? LIBLIUI_RESULT_OK
                           : LIBLIUI_RESULT_INVALID_STATE;
            }
            const auto on_boundary = [&state](std::uint64_t offset) {
                return offset >= state.value.size() ||
                       (static_cast<unsigned char>(state.value[offset]) &
                        0xc0) != 0x80;
            };
            if (!on_boundary(start) || !on_boundary(end)) {
                return fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                            "caret and anchor must be UTF-8 boundaries");
            }
            const std::size_t start_index =
                codepoint_index_at(state.value, start);
            const std::size_t end_index =
                codepoint_index_at(state.value, end);
            if (start_index >= state.positions.size() ||
                end_index == 0 ||
                end_index - 1 >= state.positions.size()) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const CodePointPos &start_pos = state.positions[start_index];
            const CodePointPos &end_pos =
                state.positions[end_index - 1];
            LapSelectionCommand command{};
            command.clear = false;
            command.start_row = start_pos.line;
            command.start_col = start_pos.column;
            command.end_row = end_pos.line;
            command.end_col = static_cast<std::uint16_t>(
                end_pos.span > 0
                    ? static_cast<std::uint32_t>(end_pos.column) +
                          end_pos.span - 1u
                    : end_pos.column);
            if (self->last_geometry.cols > 0) {
                const int max_col =
                    static_cast<int>(self->last_geometry.cols) - 1;
                command.start_col = static_cast<std::uint16_t>(
                    std::min<int>(command.start_col, max_col));
                command.end_col = static_cast<std::uint16_t>(
                    std::min<int>(command.end_col, max_col));
            }
            if (!self->ops.select(node, command)) {
                return fail(LIBLIUI_RESULT_INVALID_STATE,
                            "selection failed (session unavailable)");
            }
            return LIBLIUI_RESULT_OK;
        }
        if (args.empty()) {
            // AT-SPI DoAction on the action node carries no arguments.
            return LIBLIUI_RESULT_OK;
        }
        LapScrollCommand command{};
        if (args.contains("delta")) {
            if (!args["delta"].is_number()) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const auto raw = args["delta"].get<std::int64_t>();
            command.kind = LapScrollKind::delta;
            command.delta =
                static_cast<int>(std::clamp<std::int64_t>(raw, -1000000, 1000000));
        } else if (args.contains("row")) {
            if (!args["row"].is_number()) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const auto raw = args["row"].get<std::int64_t>();
            if (raw < 0) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            command.kind = LapScrollKind::row;
            command.row = static_cast<std::uint64_t>(raw);
        } else if (args.contains("to")) {
            if (!args["to"].is_string()) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const std::string to = args["to"].get<std::string>();
            if (to == "top") {
                command.kind = LapScrollKind::top;
            } else if (to == "bottom") {
                command.kind = LapScrollKind::bottom;
            } else {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
        } else if (args.contains("type")) {
            if (!args["type"].is_number() || self->last_geometry.rows == 0) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const int rows = static_cast<int>(self->last_geometry.rows);
            const int type = static_cast<int>(args["type"].get<std::int64_t>());
            const std::uint64_t start = json_byte_offset(args, "start");
            const std::uint64_t end = json_byte_offset(args, "end");
            const auto clamp_line = [rows](int line) {
                return std::clamp(line, 0, rows - 1);
            };
            const int start_line =
                clamp_line(line_of_offset(state.value, start));
            const int end_line = clamp_line(
                end > start ? line_of_offset(state.value, end - 1)
                            : start_line);
            int target_row = -1;
            const bool to_point = args.value("to_point", false);
            if (to_point && self->last_geometry.cell_height > 0.0f) {
                const double y = args.value("y", 0.0);
                const double offset =
                    (y - self->last_geometry.origin_y) /
                    self->last_geometry.cell_height;
                target_row = clamp_line(static_cast<int>(std::floor(offset)));
            }
            int delta = 0;
            switch (type) {
            case 0: // TOP_LEFT
            case 2: // TOP_EDGE
                delta = start_line - (target_row >= 0 ? target_row : 0);
                break;
            case 1: // BOTTOM_RIGHT
            case 3: // BOTTOM_EDGE
                delta = end_line - (target_row >= 0 ? target_row : rows - 1);
                break;
            case 4: // LEFT_EDGE: no horizontal scrolling
            case 5: // RIGHT_EDGE
                return LIBLIUI_RESULT_OK;
            case 6: // ANYWHERE: only move if the range is outside the viewport
                if (target_row >= 0) {
                    delta = start_line - target_row;
                } else if (end_line < rows) {
                    delta = 0;
                } else {
                    delta = end_line - (rows - 1);
                }
                break;
            default:
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            if (delta == 0) {
                return LIBLIUI_RESULT_OK;
            }
            command.kind = LapScrollKind::delta;
            command.delta = delta;
        } else {
            return fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                        "scroll expects delta, row, to (top|bottom), or AT-SPI type");
        }
        if (!self->ops.scroll(node, command)) {
            return fail(LIBLIUI_RESULT_INVALID_STATE,
                        "scroll failed (session unavailable)");
        }
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &) {
        return fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                    "invalid JSON arguments for action");
    }
}

Lap::Lap() : impl_(std::make_unique<Impl>()) {}

Lap::~Lap() {
    if (impl_ != nullptr) {
        impl_->closing = true;
        if (impl_->host != nullptr) {
            if (libliui_agency_server *server =
                    libliui_agency_host_server(impl_->host);
                server != nullptr) {
                (void)libliui_agency_server_set_fd_listener(server, nullptr,
                                                            nullptr);
            }
        }
        impl_->fd_sources.clear();
        impl_->app_loop = nullptr;
        if (impl_->host != nullptr) {
            libliui_agency_host_destroy(impl_->host);
            impl_->host = nullptr;
            impl_->world = nullptr;
        }
    }
}

bool Lap::start(std::string_view app_version, std::string_view socket_path,
                libliui::core::Window &window,
                libliui::core::Application &application, LapOps ops,
                bool auto_allow) {
    Impl &impl = *impl_;
    if (impl.host != nullptr) {
        return true;
    }
    impl.window = &window;
    impl.app_loop = &application;
    impl.ops = std::move(ops);
    impl.app_version.assign(app_version);
    impl.socket_path.assign(socket_path);
    impl.auto_allow = auto_allow;
    impl.server_enabled = !impl.socket_path.empty();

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
    server.flags =
        auto_allow ? 0u : LIBLIUI_AGENCY_SERVER_AUTHORIZE_AT_HELLO;
    // libliui >= LAP 0.3 server ABI: pending AT_HELLO authorization expires
    // after 60 s, sends authorization_expired, and releases the client slot.
    server.pending_auth_timeout_ms = 60000;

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
    // Bridge server socket readiness onto the application loop (sd_event) so
    // LAP 0.3 requests and subscription push notifications are handled
    // immediately instead of waiting for the next timer tick.
    if (libliui_agency_server *server = libliui_agency_host_server(host);
        server != nullptr) {
        (void)libliui_agency_server_set_fd_listener(server, &Impl::on_fd_watch,
                                                    &impl);
    }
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
    const libliui_result action_handler =
        libliui_agency_world_set_action_handler(
            impl.world, &Impl::handle_action, &impl);
    if (action_handler != LIBLIUI_RESULT_OK) {
        impl.error = "could not register the LAP action handler";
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
        "carriage return is appended\"},\"node\":{\"type\":\"string\","
        "\"description\":\"Target terminal node id (litty.terminal or "
        "litty.terminal.N); default: the active tab\"}},"
        "\"required\":[\"command\"]}";
    static constexpr char kWriteArgs[] =
        "{\"type\":\"object\",\"properties\":{\"data\":"
        "{\"type\":\"string\",\"description\":\"Text written to the PTY "
        "exactly as given; no newline is added\"},\"node\":{\"type\":"
        "\"string\",\"description\":\"Target terminal node id "
        "(litty.terminal or litty.terminal.N); default: the active tab\"}},"
        "\"required\":[\"data\"]}";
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
    static constexpr char kNoArgs[] = "{}";
    libliui_agency_command_desc status_command{};
    status_command.struct_size =
        static_cast<std::uint32_t>(sizeof(status_command));
    status_command.name = "terminal.status";
    status_command.description =
        "Report terminal dimensions, scrollback position, active screen, "
        "mouse tracking mode/format/shift capture, focus reporting, runtime "
        "authorization state, agent status text, keyboard flags, cursor and "
        "title for the active tab (or the node given in args)";
    static constexpr char kStatusArgs[] =
        "{\"type\":\"object\",\"properties\":{\"node\":{\"type\":"
        "\"string\",\"description\":\"Terminal node id (litty.terminal or "
        "litty.terminal.N); default: the active tab\"}}}";
    status_command.arguments_json = kStatusArgs;
    status_command.example_json = kNoArgs;
    static constexpr char kAnnounceArgs[] =
        "{\"type\":\"object\",\"properties\":{\"message\":"
        "{\"type\":\"string\",\"description\":\"Text announced to screen "
        "readers (at most 4096 bytes)\"},\"priority\":{\"type\":\"string\","
        "\"enum\":[\"polite\",\"assertive\"]}},\"required\":[\"message\"]}";
    libliui_agency_command_desc announce_command{};
    announce_command.struct_size =
        static_cast<std::uint32_t>(sizeof(announce_command));
    announce_command.name = "terminal.announce";
    announce_command.description =
        "Announce a message to screen readers through the shared AT-SPI "
        "projection (polite by default; assertive bypasses coalescing)";
    announce_command.arguments_json = kAnnounceArgs;
    announce_command.example_json = "{\"message\":\"Build finished\"}";
    static constexpr char kOpenArgs[] =
        "{\"type\":\"object\",\"properties\":{\"title\":{\"type\":"
        "\"string\",\"description\":\"Tab and window label for the new "
        "session (default: Agent N)\"},\"activate\":{\"type\":\"boolean\","
        "\"description\":\"Make the new tab active (default true)\"}}}";
    libliui_agency_command_desc open_command{};
    open_command.struct_size =
        static_cast<std::uint32_t>(sizeof(open_command));
    open_command.name = "terminal.session.open";
    open_command.description =
        "Open an independent Agent PTY session in a new tab; returns its "
        "World terminal node id for terminal.run/write/status/actions";
    open_command.arguments_json = kOpenArgs;
    open_command.example_json =
        "{\"title\":\"Demo\",\"activate\":true}";
    libliui_agency_command_desc close_command{};
    close_command.struct_size =
        static_cast<std::uint32_t>(sizeof(close_command));
    close_command.name = "terminal.session.close";
    close_command.description =
        "Close a terminal tab by World node id (default: the active tab). "
        "Closing the last tab exits litty; returns remaining tab count";
    static constexpr char kCloseArgs[] =
        "{\"type\":\"object\",\"properties\":{\"node\":{\"type\":\"string\","
        "\"description\":\"Terminal node id to close; default: active tab\"}}}";
    close_command.arguments_json = kCloseArgs;
    close_command.example_json = "{\"node\":\"litty.terminal.2\"}";
    libliui_agency_command_desc activate_command{};
    activate_command.struct_size =
        static_cast<std::uint32_t>(sizeof(activate_command));
    activate_command.name = "terminal.session.activate";
    activate_command.description =
        "Switch the active terminal tab to the given World node id";
    static constexpr char kActivateArgs[] =
        "{\"type\":\"object\",\"required\":[\"node\"],\"properties\":{\"node\":"
        "{\"type\":\"string\",\"description\":\"Terminal node id to activate\"}}}";
    activate_command.arguments_json = kActivateArgs;
    activate_command.example_json = "{\"node\":\"litty.terminal\"}";
    libliui_agency_command_desc tabs_command{};
    tabs_command.struct_size =
        static_cast<std::uint32_t>(sizeof(tabs_command));
    tabs_command.name = "terminal.tabs";
    tabs_command.description =
        "List terminal tabs in tab-strip order (node, label, title, active) "
        "along with the active node id and tab count";
    tabs_command.arguments_json = kNoArgs;
    tabs_command.example_json = "{}";
    libliui_agency_command_desc overlay_command{};
    overlay_command.struct_size =
        static_cast<std::uint32_t>(sizeof(overlay_command));
    overlay_command.name = "terminal.overlay";
    overlay_command.description =
        "Report the currently open chrome overlay (settings, menu, "
        "paste_confirm or none) and clickable control rectangles in window "
        "logical coordinates so agents can click by control id without "
        "guessing pixel offsets";
    overlay_command.arguments_json = kNoArgs;
    overlay_command.example_json = "{}";
    for (const libliui_agency_command_desc *cmd :
         {&run, &write, &status_command, &announce_command, &open_command,
          &close_command, &activate_command, &tabs_command,
          &overlay_command}) {
        if (libliui_agency_world_add_command(impl.world, cmd) !=
                LIBLIUI_RESULT_OK) {
            impl.error = "could not register the terminal commands";
            return false;
        }
    }
    if (libliui_agency_world_add_command_result_handler(
            impl.world, &Impl::handle_command, &impl,
            &impl.command_route) != LIBLIUI_RESULT_OK) {
        impl.error = "could not register the terminal command handler";
        return false;
    }
    impl.refresh_agent_status();
    return true;
}

bool Lap::active() const noexcept {
    return impl_ != nullptr && impl_->host != nullptr;
}

void Lap::set_active_node(std::string_view node_id) {
    if (impl_ != nullptr && !node_id.empty()) {
        impl_->active_node_id.assign(node_id);
    }
}

bool Lap::atspi_available() const noexcept {
    return impl_ != nullptr && impl_->host != nullptr &&
           libliui_agency_host_atspi_available(impl_->host);
}

void Lap::tick() {
    if (impl_ != nullptr) {
        impl_->tick_impl();
    }
}

void Lap::Impl::tick_impl() {
    if (closing || host == nullptr) {
        return;
    }
    if (deferred_decision.has_value()) {
        const bool allow = *deferred_decision;
        deferred_decision.reset();
        (void)apply_pending_decision(allow);
    }
    (void)libliui_agency_host_tick(host);
    poll_authorizations();
    refresh_agent_status();
}

void LIBLIUI_CALL Lap::Impl::on_fd_watch(void *userdata, int fd, bool active,
                                         uint32_t events) {
    auto *self = static_cast<Impl *>(userdata);
    if (self != nullptr) {
        self->on_fd_watch_impl(fd, active, events);
    }
}

void Lap::Impl::on_fd_watch_impl(int fd, bool active, uint32_t events) {
    if (app_loop == nullptr || closing) {
        return;
    }
    const auto it = fd_sources.find(fd);
    if (!active) {
        if (it != fd_sources.end()) {
            (void)it->second.cancel();
            fd_sources.erase(it);
        }
        return;
    }
    auto flags = static_cast<libliui::core::EventFlag>(events & 3u);
    if (static_cast<std::uint32_t>(flags) == 0) {
        flags = libliui::core::EventFlag::read;
    }
    if (it != fd_sources.end()) {
        (void)it->second.cancel();
        fd_sources.erase(it);
    }
    // Note: fd listener callbacks run from inside server_poll (tick). Only
    // post a task from the fd readiness callback; never re-enter tick inline.
    auto source = app_loop->watch_fd(fd, flags, [this](libliui::core::EventFlag) {
        schedule_io_tick();
    });
    if (source.has_value()) {
        fd_sources.insert_or_assign(fd, std::move(*source));
    }
}

void Lap::Impl::schedule_io_tick() {
    if (app_loop == nullptr || closing) {
        return;
    }
    bool expected = false;
    if (io_poll_posted.compare_exchange_strong(expected, true)) {
        if (!app_loop->post(&Impl::io_tick_task, this)) {
            io_poll_posted.store(false);
        }
    }
}

void Lap::Impl::io_tick_task(void *userdata) {
    auto *self = static_cast<Impl *>(userdata);
    if (self == nullptr) {
        return;
    }
    self->io_poll_posted.store(false);
    self->tick_impl();
}

bool Lap::has_pending_authorization() const noexcept {
    return impl_ != nullptr && impl_->pending_active;
}

bool Lap::needs_fast_tick() const noexcept {
    if (impl_ == nullptr || impl_->host == nullptr) {
        return false;
    }
    return impl_->pending_active || impl_->agent_bar_visible ||
           impl_->deferred_decision.has_value() ||
           impl_->cached_connected_clients > 0;
}

libliui_result Lap::decide_authorization(bool allow) {
    if (impl_ == nullptr || !impl_->pending_active) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    return impl_->apply_pending_decision(allow);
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

void Lap::Impl::publish_terminal(const LapSessionView &view,
                                 const LapGeometry &geometry, bool focused) {
    const Snapshot &snap = *view.snapshot;
    if (world == nullptr || snap.cols == 0 || snap.rows == 0) {
        return;
    }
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
            desc.utf8_length = static_cast<std::uint32_t>(cell.text.size());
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
                    ((focused && view.active)
                         ? LIBLIUI_AGENCY_NODE_FOCUSED
                         : 0u);
    surface.id = view.node_id.c_str();
    surface.parent = kWindowNode;
    surface.name = view.name.empty() ? "Terminal" : view.name.c_str();
    surface.description = "Visible terminal screen";
    surface.actions = kTerminalActions;
    surface.action_count = 2;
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
    std::uint64_t anchor = value_length;
    if (snap.cursor.in_viewport && snap.cursor.row < snap.rows &&
        snap.cursor.column < snap.cols) {
        std::uint32_t offset = 0;
        if (libliui_agency_text_surface_offset(
                &surface, snap.cursor.row, snap.cursor.column, &offset) ==
            LIBLIUI_RESULT_OK) {
            caret = offset;
            anchor = offset;
        }
    }
    // An active selection is expressed as caret=end, anchor=start byte
    // offsets (the World/AT-SPI text conventions).
    int first_selected_row = -1;
    int last_selected_row = -1;
    for (std::uint32_t row = 0;
         row < snap.rows && row < snap.selections.size(); ++row) {
        if (!snap.selections[row].empty()) {
            if (first_selected_row < 0) {
                first_selected_row = static_cast<int>(row);
            }
            last_selected_row = static_cast<int>(row);
        }
    }
    if (first_selected_row >= 0) {
        const SelectionRange &first =
            snap.selections[static_cast<std::size_t>(first_selected_row)]
                .front();
        const SelectionRange &last =
            snap.selections[static_cast<std::size_t>(last_selected_row)]
                .back();
        std::uint32_t start_offset = 0;
        std::uint32_t end_offset = 0;
        if (libliui_agency_text_surface_offset(
                &surface, static_cast<std::uint32_t>(first_selected_row),
                first.start, &start_offset) == LIBLIUI_RESULT_OK &&
            libliui_agency_text_surface_offset(
                &surface, static_cast<std::uint32_t>(last_selected_row),
                static_cast<std::uint32_t>(last.end) + 1u, &end_offset) ==
                LIBLIUI_RESULT_OK) {
            anchor = start_offset;
            caret = end_offset;
        }
    }
    surface.caret = caret;
    surface.anchor = anchor;

    // Only rebuild the node when this tab's projected content, selection or
    // geometry changed.
    const BuiltValue built = build_value(snap);
    TerminalState &state = terminal_states[view.node_id];
    state.value = built.value;
    state.positions = built.positions;
    state.end_position = built.end_position;
    std::string signature = state.value;
    signature += "\n#node=";
    signature += view.node_id;
    signature += "\n#name=";
    signature += surface.name;
    signature += view.active ? "\n#active=1" : "\n#active=0";
    signature += focused ? "\n#focus=1" : "\n#focus=0";
    signature += "\n#caret=" + std::to_string(caret);
    signature += "\n#anchor=" + std::to_string(anchor);
    signature += "\n#cells=" + std::to_string(geometry.cols) + "x" +
                 std::to_string(geometry.rows);
    signature += "\n#window=" + std::to_string(geometry.window_width) + "x" +
                 std::to_string(geometry.window_height);
    signature += "\n#origin=" + std::to_string(geometry.origin_x) + "," +
                 std::to_string(geometry.origin_y);
    signature += "\n#cell=" + std::to_string(geometry.cell_width) + "," +
                 std::to_string(geometry.cell_height);
    if (signature == state.signature) {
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
        error = "text surface projection failed";
        return;
    }
    node.action_details = kTerminalActionDetails;
    node.action_detail_count = static_cast<std::uint32_t>(
        sizeof(kTerminalActionDetails) / sizeof(kTerminalActionDetails[0]));
    if (libliui_agency_world_set_node(world, &node) == LIBLIUI_RESULT_OK) {
        state.signature = std::move(signature);
    }
}

void Lap::publish(const std::vector<LapSessionView> &sessions,
                  const LapGeometry &geometry, std::string_view title,
                  bool focused) {
    Impl &impl = *impl_;
    if (impl.world == nullptr) {
        return;
    }
    impl.last_geometry = geometry;

    // Window root.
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
    // AT-SPI consumers (Orca) identify the active window by the "active"
    // state; without it the terminal script is never activated and
    // announcements from this window are ignored.
    window_node.flags =
        LIBLIUI_AGENCY_NODE_FOCUSABLE |
        (focused ? LIBLIUI_AGENCY_NODE_ACTIVE : 0u);
    (void)libliui_agency_world_set_node(impl.world, &window_node);

    std::vector<std::string> published;
    published.reserve(sessions.size());
    std::string active;
    for (const LapSessionView &view : sessions) {
        if (view.node_id.empty() || view.snapshot == nullptr ||
            view.snapshot->cols == 0 || view.snapshot->rows == 0) {
            continue;
        }
        impl.publish_terminal(view, geometry, focused);
        published.push_back(view.node_id);
        if (view.active) {
            active = view.node_id;
        }
    }
    // Remove World nodes for tabs that closed.
    for (auto it = impl.terminal_states.begin();
         it != impl.terminal_states.end();) {
        if (std::find(published.begin(), published.end(), it->first) ==
            published.end()) {
            (void)libliui_agency_world_remove_node(impl.world,
                                                   it->first.c_str());
            it = impl.terminal_states.erase(it);
        } else {
            ++it;
        }
    }
    if (active.empty() && !published.empty()) {
        active = published.front();
    }
    if (std::find(published.begin(), published.end(), active) ==
        published.end()) {
        active = published.empty() ? std::string{} : published.front();
    }
    impl.active_node_id = std::move(active);
}

} // namespace litty
