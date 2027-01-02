#pragma once

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <libliui/core/font.h>
#include <libliui/ui/theme.hpp>
#include <libliui/xun.hpp>

namespace litty {

struct OverlayMenuItem {
    std::string id;
    std::string label;
    std::string shortcut;
    bool enabled = true;
    bool separator = false;
};

// Pure value input describing what the menu / settings panel should show.
// All geometry, typography, hover and selected styling are solved by Xun
// (巽为风): JSON Scene -> scene_from_json -> Engine::solve -> hit_test / draw_plan.
struct OverlayInputs {
    bool light_theme = false;
    std::string hover_id;
    int theme_mode = 0;
    bool blur = true;
    float blur_anim = 1.0f;
    bool cursor_blink = true;
    float blink_anim = 1.0f;
    float font_size = 15.0f;
    bool auto_primary = true;
    float auto_primary_anim = 1.0f;
    bool paste_confirm = true;
    float paste_confirm_anim = 1.0f;
    std::string shell_label = "自动";
    int scrollback_mb = 10;
    int background_opacity = 88;
    bool opacity_dragging = false;
};

class OverlayXun {
public:
    OverlayXun();
    ~OverlayXun();
    OverlayXun(const OverlayXun &) = delete;
    OverlayXun &operator=(const OverlayXun &) = delete;

    bool set_fonts(const libliui_core_font_desc &fonts);

    // Solve a context menu Scene parsed from JSON via scene_from_json.
    bool solve_menu(const std::vector<OverlayMenuItem> &items,
                    const OverlayInputs &in, float max_w, float max_h);
    // Solve the settings panel Scene parsed from JSON via scene_from_json.
    bool solve_settings(const OverlayInputs &in, float max_w, float max_h);
    bool solve_paste_confirm(int line_count, const std::string &preview,
                             const OverlayInputs &in, float max_w, float max_h);

    [[nodiscard]] float width() const noexcept;
    [[nodiscard]] float height() const noexcept;
    [[nodiscard]] bool valid() const noexcept { return plan_.has_value(); }
    // Returns local (panel-origin-relative) boxes for business controls.
    [[nodiscard]] std::vector<std::pair<std::string, libliui::xun::Box>>
    control_boxes() const;

    // Draw last solved plan with its origin placed at (ox, oy) on screen.
    void draw(libliui_core_canvas *canvas, float ox, float oy,
              const OverlayInputs &in) const;

    // Hit test screen point (sx, sy) given panel origin (ox, oy). Returns a
    // business id such as "item:paste", "theme:1", "sw:blur", "fs:inc", or "".
    [[nodiscard]] std::string hit_id(float sx, float sy, float ox, float oy,
                                    bool &inside_panel) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    std::optional<libliui::xun::Plan> plan_;
};

} // namespace litty
