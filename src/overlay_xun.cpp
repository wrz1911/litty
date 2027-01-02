#include "overlay_xun.hpp"
#include "settings.hpp"

#include <algorithm>
#include <cstdio>

#include <libliui/core/canvas.h>
#include <libliui/xun_json.hpp>
#include <nlohmann/json.hpp>

namespace litty {
namespace {

using nlohmann::json;

json size_fill() {
    return json{{"mode", "fill"}};
}

json size_hug() {
    return json{{"mode", "hug"}};
}

json size_fixed(float value) {
    return json{{"mode", "fixed"}, {"value", value}};
}

json make_text(const std::string &id, const std::string &text,
               const std::string &role, const std::string &color,
               bool fill_width = false) {
    json layout = {{"width", fill_width ? size_fill() : size_hug()},
                   {"height", size_hug()},
                   {"overflow", "ellipsis"}};
    return json{{"id", id},
                {"kind", "text"},
                {"role", role},
                {"layout", std::move(layout)},
                {"text", text},
                {"style", json{{"text_color", color}}}};
}

json make_row_item(const OverlayMenuItem &item, const std::string &node_id,
                   const std::string &hover_id) {
    const std::string state =
        !item.enabled ? "disabled" : (node_id == hover_id ? "hover" : "none");
    json layout = {{"width", size_fill()},
                   {"height", size_fixed(32.0f)},
                   {"padding", {{"left", 10}, {"right", 10}}},
                   {"align_y", "center"}};
    json lbl = make_text("lbl:" + node_id, item.label, "body",
                         item.enabled ? "text" : "text_dim", true);
    json children = json::array({lbl});
    if (!item.shortcut.empty()) {
        children.push_back(make_text("key:" + node_id, item.shortcut,
                                     "caption", "text_dim", false));
    }
    return json{{"id", node_id},
                {"kind", "row"},
                {"layout", std::move(layout)},
                {"style", json{{"radius", 6.0}}},
                {"state", state},
                {"state_style", json{{"hover", json{{"custom_fill", "menu_hover"}}}}},
                {"children", std::move(children)}};
}

json make_separator(const std::string &id) {
    json line = {{"id", "line:" + id},
                 {"kind", "custom"},
                 {"leaf", "litty.hline"},
                 {"layout", {{"width", size_fill()}, {"height", size_fixed(1.0f)}}}};
    return json{{"id", "sep:" + id},
                {"kind", "column"},
                {"layout", {{"width", size_fill()},
                            {"height", size_hug()},
                            {"padding", {{"top", 4}, {"bottom", 4}}}}},
                {"children", json::array({std::move(line)})}};
}

json make_theme_seg_button(int index, const char *label, const OverlayInputs &in) {
    const bool selected = in.theme_mode == index;
    const std::string id = "theme:" + std::to_string(index);
    const std::string state =
        selected ? "selected" : (in.hover_id == id ? "hover" : "none");
    json text = make_text("tseg_lbl:" + std::to_string(index), label, "caption",
                          selected ? "on_accent" : "text", false);
    return json{{"id", id},
                {"kind", "row"},
                {"layout", {{"width", size_fixed(82.0f)},
                            {"height", size_fixed(30.0f)},
                            {"align_x", "center"},
                            {"align_y", "center"}}},
                {"style", json{{"radius", 7.0}}},
                {"state", state},
                {"state_style", json{{"selected", json{{"fill", "accent"}}},
                                     {"hover", json{{"custom_fill", "menu_hover"}}}}},
                {"children", json::array({std::move(text)})}};
}

json make_switch_row(const std::string &row_id, const std::string &label,
                     const std::string &sw_id) {
    json lbl = make_text("lbl:" + sw_id, label, "body", "text", true);
    json sw = {{"id", sw_id},
               {"kind", "custom"},
               {"leaf", "litty.switch"},
               {"layout", {{"width", size_fixed(42.0f)}, {"height", size_fixed(24.0f)}}}};
    return json{{"id", row_id},
                {"kind", "row"},
                {"layout", {{"width", size_fill()},
                            {"height", size_fixed(30.0f)},
                            {"align_y", "center"}}},
                {"children", json::array({std::move(lbl), std::move(sw)})}};
}

json make_step_button(const std::string &id, const char *symbol, bool enabled,
                      const std::string &hover_id) {
    const std::string state =
        !enabled ? "disabled" : (id == hover_id ? "hover" : "none");
    return json{{"id", id},
                {"kind", "row"},
                {"layout", {{"width", size_fixed(30.0f)},
                            {"height", size_fixed(28.0f)},
                            {"align_x", "center"},
                            {"align_y", "center"}}},
                {"style", json{{"radius", 7.0}, {"fill", "surface"}}},
                {"state", state},
                {"state_style", json{{"hover", json{{"custom_fill", "menu_hover"}}}}},
                {"children", json::array({make_text("lbl:" + id, symbol, "body",
                                                    enabled ? "text" : "text_dim")})}};
}

libliui_result draw_slider_leaf(libliui_core_canvas *canvas,
                               const libliui::xun::SolvedNode &node,
                               int value, bool light, bool active_knob) {
    constexpr float pad = 7.0f;
    const float w = node.box.width;
    const float h = node.box.height;
    const float track_w = std::max(1.0f, w - 2.0f * pad);
    const float t = std::clamp(
        static_cast<float>(value - litty::min_bg_opacity) /
            static_cast<float>(litty::max_bg_opacity - litty::min_bg_opacity),
        0.0f, 1.0f);
    const float cy = node.box.y + h * 0.5f;

    const libliui_color track_bg = light
        ? libliui_color{0.16f, 0.20f, 0.28f, 0.15f}
        : libliui_color{0.86f, 0.90f, 1.0f, 0.24f};
    if (libliui_core_canvas_fill_rect(
            canvas, libliui_rect{node.box.x + pad, cy - 2.0f, track_w, 4.0f},
            track_bg, 2.0f) != LIBLIUI_RESULT_OK) {
        return LIBLIUI_RESULT_INTERNAL;
    }
    const libliui_color accent = light
        ? libliui_color{0.18f, 0.45f, 0.88f, 1.0f}
        : libliui_color{0.35f, 0.62f, 0.96f, 1.0f};
    const float fill_w = std::max(4.0f, t * track_w);
    (void)libliui_core_canvas_fill_rect(
        canvas, libliui_rect{node.box.x + pad, cy - 2.0f, fill_w, 4.0f},
        accent, 2.0f);

    const float cx = node.box.x + pad + t * track_w;
    const float ks = active_knob ? 16.0f : 14.0f;
    // Subtle halo behind the white knob for crisp contrast on any desktop.
    const libliui_color halo = light
        ? libliui_color{0.10f, 0.16f, 0.26f, active_knob ? 0.28f : 0.18f}
        : libliui_color{0.0f, 0.0f, 0.0f, active_knob ? 0.50f : 0.34f};
    (void)libliui_core_canvas_fill_rect(
        canvas, libliui_rect{cx - ks * 0.5f - 1.5f, cy - ks * 0.5f - 1.5f,
                             ks + 3.0f, ks + 3.0f},
        halo, (ks + 3.0f) * 0.5f);
    const libliui_color white{0.98f, 0.99f, 1.0f, 1.0f};
    return libliui_core_canvas_fill_rect(
        canvas, libliui_rect{cx - ks * 0.5f, cy - ks * 0.5f, ks, ks},
        white, ks * 0.5f);
}

std::optional<libliui::ui::Theme> make_xun_theme(bool light) {
    auto base = libliui::ui::Theme::create(
        light ? libliui::ui::ThemeKind::light : libliui::ui::ThemeKind::dark);
    if (!base) {
        return std::nullopt;
    }
    auto t1 = base->with_custom_color(
        "menu_glass",
        light ? libliui::core::Color{0.965f, 0.972f, 0.98f, 0.98f}
              : libliui::core::Color{0.115f, 0.13f, 0.155f, 0.97f});
    if (!t1) return std::nullopt;
    auto t2 = t1->with_custom_color(
        "menu_hover",
        light ? libliui::core::Color{0.12f, 0.35f, 0.78f, 0.10f}
              : libliui::core::Color{0.56f, 0.71f, 1.0f, 0.22f});
    if (!t2) return std::nullopt;
    auto t3 = t2->with_color(
        libliui::ui::ThemeColor::accent,
        light ? libliui::core::Color{0.16f, 0.41f, 0.77f, 1.0f}
              : libliui::core::Color{0.36f, 0.58f, 0.94f, 1.0f});
    if (!t3) return std::nullopt;
    auto t4 = t3->with_color(libliui::ui::ThemeColor::on_accent,
                             libliui::core::Color{1.0f, 1.0f, 1.0f, 1.0f});
    if (!t4) return std::nullopt;
    auto t5 = t4->with_color(
        libliui::ui::ThemeColor::surface,
        light ? libliui::core::Color{0.90f, 0.92f, 0.95f, 1.0f}
              : libliui::core::Color{0.17f, 0.195f, 0.23f, 1.0f});
    if (!t5) return std::nullopt;
    return std::move(*t5);
}

libliui_result draw_switch_leaf(libliui_core_canvas *canvas,
                                const libliui::xun::SolvedNode &node,
                                bool on, float anim) {
    const float w = node.box.width;
    const float h = node.box.height;
    const float r = h * 0.5f;
    libliui_color track{};
    track.r = on ? 0.35f + 0.3f * (1.0f - anim) : 0.32f;
    track.g = on ? 0.55f : 0.36f;
    track.b = on ? 0.92f : 0.42f;
    track.a = 1.0f;
    if (!on) {
        // Off track uses a neutral fill independent of on/off blend.
        track.r = 0.34f; track.g = 0.37f; track.b = 0.42f; track.a = 0.85f;
    } else {
        // Smooth blend between off and accent (blue-ish cyan matching litty cursor).
        const float a = anim;
        track.r = (0.34f + (0.30f - 0.34f) * a);
        track.g = (0.37f + (0.55f - 0.37f) * a);
        track.b = (0.42f + (0.92f - 0.42f) * a);
        track.a = 1.0f;
    }
    if (libliui_core_canvas_fill_rect(
            canvas, libliui_rect{node.box.x, node.box.y, w, h}, track, r) !=
        LIBLIUI_RESULT_OK) {
        return LIBLIUI_RESULT_INTERNAL;
    }
    const float knob = h - 6.0f;
    const float kx = node.box.x + 3.0f + anim * (w - knob - 6.0f);
    const libliui_color white{0.98f, 0.98f, 1.0f, 1.0f};
    return libliui_core_canvas_fill_rect(
        canvas, libliui_rect{kx, node.box.y + 3.0f, knob, knob}, white,
        knob * 0.5f);
}

} // namespace

struct OverlayXun::Impl {
    std::optional<libliui::xun::Engine> engine;
};

OverlayXun::OverlayXun() : impl_(std::make_unique<Impl>()) {
    auto engine = libliui::xun::Engine::create();
    if (engine) {
        impl_->engine.emplace(std::move(*engine));
    }
}

OverlayXun::~OverlayXun() = default;

bool OverlayXun::set_fonts(const libliui_core_font_desc &fonts) {
    if (!impl_->engine) {
        return false;
    }
    return impl_->engine->set_fonts(&fonts).has_value();
}

float OverlayXun::width() const noexcept {
    return plan_ ? plan_->root.box.width : 0.0f;
}

float OverlayXun::height() const noexcept {
    return plan_ ? plan_->root.box.height : 0.0f;
}

bool OverlayXun::solve_menu(const std::vector<OverlayMenuItem> &items,
                            const OverlayInputs &in, float max_w, float max_h) {
    plan_.reset();
    if (!impl_->engine) {
        return false;
    }
    json children = json::array();
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (items[i].separator) {
            children.push_back(make_separator(std::to_string(i)));
        } else {
            children.push_back(
                make_row_item(items[i], "item:" + items[i].id, in.hover_id));
        }
    }
    json root = {{"id", "menu_root"},
                 {"kind", "column"},
                 {"role", "panel"},
                 {"layout",
                  {{"width", size_fixed(262.0f)},
                   {"height", size_hug()},
                   {"padding",
                    {{"left", 6}, {"right", 6}, {"top", 6}, {"bottom", 6}}},
                   {"gap", 2}}},
                 {"style",
                  {{"custom_fill", "menu_glass"},
                   {"custom_border", "line"},
                   {"border_width", 1.0},
                   {"radius", 11.0}}}};
    root["children"] = std::move(children);
    const json scene_json = {{"revision", 1}, {"root", root}};
    auto scene = libliui::xun::json::scene_from_json(scene_json.dump());
    if (!scene) {
        std::fprintf(stderr, "litty: xun menu JSON parse failed: %s (%s)\n",
                     scene.error().message.c_str(), scene.error().path.c_str());
        return false;
    }
    auto theme = make_xun_theme(in.light_theme);
    if (!theme) {
        return false;
    }
    auto plan = impl_->engine->solve(*theme, *scene, {max_w, max_h});
    if (!plan) {
        return false;
    }
    plan_.emplace(std::move(*plan));
    return true;
}

bool OverlayXun::solve_settings(const OverlayInputs &in, float max_w,
                                float max_h) {
    plan_.reset();
    if (!impl_->engine) {
        return false;
    }
    json seg = {{"id", "seg_theme"},
                {"kind", "row"},
                {"layout",
                 {{"width", size_hug()},
                  {"height", size_hug()},
                  {"gap", 4},
                  {"padding", 3}}},
                {"style", json{{"radius", 9.0}, {"fill", "surface"}}},
                {"children",
                 json::array({make_theme_seg_button(0, "深色", in),
                              make_theme_seg_button(1, "浅色", in),
                              make_theme_seg_button(2, "跟随系统", in)})}};
    json header_close =
        {{"id", "st:close"},
         {"kind", "row"},
         {"layout", {{"width", size_fixed(32.0f)},
                     {"height", size_fixed(30.0f)},
                     {"align_x", "center"},
                     {"align_y", "center"}}},
         {"style", json{{"radius", 8.0}}},
         {"state", in.hover_id == "st:close" ? "hover" : "none"},
         {"state_style", json{{"hover", json{{"custom_fill", "menu_hover"}}}}},
         {"children", json::array({[]() {
             json t = make_text("lbl:st_close", "×", "title", "text_dim");
             t["layout"]["width"] = size_fill();
             t["style"]["text_align"] = "center";
             t["style"]["text_scale"] = 1.35f;
             return t;
         }()})}};

    json title_row = {{"id", "st_header"},
                      {"kind", "row"},
                      {"layout", {{"width", size_fill()},
                                  {"height", size_hug()},
                                  {"align_y", "center"}}},
                      {"children",
                       json::array({make_text("st_title", "设置", "title", "text", true),
                                    header_close})}};

    json theme_lbl = make_text("lbl_theme", "主题外观", "body", "text", true);
    json theme_row = {{"id", "row:theme"},
                      {"kind", "row"},
                      {"layout", {{"width", size_fill()},
                                  {"height", size_hug()},
                                  {"align_y", "center"}}},
                      {"children", json::array({theme_lbl, seg})}};

    json fs_val = make_text("fs:val", std::to_string(static_cast<int>(in.font_size)),
                            "body", "text");
    fs_val["layout"]["width"] = size_fixed(44.0f);
    fs_val["style"]["text_align"] = "center";
    json fs_row = {
        {"id", "fs_row"},
        {"kind", "row"},
        {"layout", {{"width", size_hug()}, {"height", size_hug()}, {"gap", 6}, {"align_y", "center"}}},
        {"children", json::array({
            make_step_button("fs:dec", "−", in.font_size > 11.0f + 0.01f, in.hover_id),
            fs_val,
            make_step_button("fs:inc", "+", in.font_size < 22.0f - 0.01f, in.hover_id)
        })}};
    json font_lbl = make_text("lbl_font", "终端字号", "body", "text", true);
    json font_row = {{"id", "row:font"},
                     {"kind", "row"},
                     {"layout", {{"width", size_fill()},
                                 {"height", size_fixed(34.0f)},
                                 {"align_y", "center"}}},
                     {"children", json::array({font_lbl, fs_row})}};

    json op_val = make_text("op:val", std::to_string(in.background_opacity) + "%",
                            "body", "text");
    op_val["layout"]["width"] = size_fixed(42.0f);
    op_val["style"]["text_align"] = "center";
    json op_slider = {{"id", "op:slider"},
                      {"kind", "custom"},
                      {"leaf", "litty.slider"},
                      {"layout", {{"width", size_fixed(100.0f)}, {"height", size_fixed(28.0f)}}}};
    json op_combo = {
        {"id", "op_combo"},
        {"kind", "row"},
        {"layout", {{"width", size_hug()}, {"height", size_hug()}, {"gap", 5}, {"align_y", "center"}}},
        {"children", json::array({
            make_step_button("op:dec", "−", in.background_opacity > min_bg_opacity, in.hover_id),
            op_slider,
            op_val,
            make_step_button("op:inc", "+", in.background_opacity < max_bg_opacity, in.hover_id)
        })}};
    json opacity_row = {{"id", "row:opacity"},
                        {"kind", "row"},
                        {"layout", {{"width", size_fill()}, {"height", size_fixed(34.0f)},
                                    {"align_y", "center"}}},
                        {"children", json::array({make_text("lbl_opacity", "背景不透明度", "body", "text", true),
                                                  op_combo})}};

    json primary_sw = make_switch_row(
        "row:primary", "选中自动复制 (PRIMARY)", "sw:auto_primary");
    json paste_sw = make_switch_row(
        "row:paste_confirm", "多行粘贴确认", "sw:paste_confirm");

    json sh_lbl = make_text("lbl_shell", "新标签 Shell", "body", "text", true);
    json sh_btn = {
        {"id", "sh:cycle"},
        {"kind", "row"},
        {"layout", {{"width", size_fixed(124.0f)}, {"height", size_fixed(28.0f)},
                    {"align_x", "center"}, {"align_y", "center"}}},
        {"style", {{"radius", 7.0}, {"fill", "surface"}}},
        {"state", in.hover_id == "sh:cycle" ? "hover" : "none"},
        {"state_style", {{"hover", {{"custom_fill", "menu_hover"}}}}},
        {"children", json::array({make_text("lbl:sh_cycle", in.shell_label, "body", "text")})}};
    sh_btn["children"][0]["layout"]["width"] = size_fill();
    sh_btn["children"][0]["style"]["text_align"] = "center";
    json shell_row = {{"id", "row:shell"},
                      {"kind", "row"},
                      {"layout", {{"width", size_fill()}, {"height", size_fixed(34.0f)},
                                  {"align_y", "center"}}},
                      {"children", json::array({sh_lbl, sh_btn})}};

    json rb_val = make_text("rb:val", std::to_string(in.scrollback_mb) + " MiB", "body", "text");
    rb_val["layout"]["width"] = size_fixed(72.0f);
    rb_val["style"]["text_align"] = "center";
    json rb_stepper = {
        {"id", "rb_stepper"},
        {"kind", "row"},
        {"layout", {{"width", size_hug()}, {"height", size_hug()}, {"gap", 6}, {"align_y", "center"}}},
        {"children", json::array({
            make_step_button("rb:dec", "−", in.scrollback_mb > min_scrollback_mb, in.hover_id),
            rb_val,
            make_step_button("rb:inc", "+", in.scrollback_mb < max_scrollback_mb, in.hover_id)
        })}};
    json rb_row = {{"id", "row:rb"},
                   {"kind", "row"},
                   {"layout", {{"width", size_fill()}, {"height", size_fixed(34.0f)},
                               {"align_y", "center"}}},
                   {"children", json::array({make_text("lbl_rb", "回滚缓冲", "body", "text", true),
                                             rb_stepper})}};

    json footer = make_text("st_footer", "自动保存 · Shell 用于新标签 · Esc 关闭",
                            "caption", "text_dim", true);

    json root = {{"id", "settings_root"},
                 {"kind", "column"},
                 {"role", "panel"},
                 {"layout",
                  {{"width", size_fixed(468.0f)},
                   {"height", size_hug()},
                   {"padding",
                    {{"left", 22}, {"right", 22}, {"top", 14}, {"bottom", 14}}},
                   {"gap", 9}}},
                 {"style",
                  {{"custom_fill", "menu_glass"},
                   {"border", "line"},
                   {"border_width", 1.0},
                   {"radius", 14.0}}},
                 {"children", json::array({title_row, theme_row, font_row,
                                          make_switch_row("row:blur", "窗口背景模糊", "sw:blur"),
                                          opacity_row,
                                          make_switch_row("row:blink", "光标闪烁", "sw:blink"),
                                          primary_sw, paste_sw, shell_row, rb_row, footer})}};
    auto scene = libliui::xun::json::scene_from_json(
        json{{"revision", 2}, {"root", root}}.dump());
    if (!scene) {
        std::fprintf(stderr, "litty: xun settings JSON parse failed: %s (%s)\n",
                     scene.error().message.c_str(), scene.error().path.c_str());
        return false;
    }
    auto theme = make_xun_theme(in.light_theme);
    if (!theme) {
        return false;
    }
    auto plan = impl_->engine->solve(*theme, *scene, {max_w, max_h});
    if (!plan) {
        return false;
    }
    plan_.emplace(std::move(*plan));
    return true;
}

bool OverlayXun::solve_paste_confirm(int line_count, const std::string &preview,
                                     const OverlayInputs &in, float max_w,
                                     float max_h) {
    plan_.reset();
    if (!impl_->engine) {
        return false;
    }
    json title = make_text("pc_title", "粘贴多行内容？", "title", "text", true);
    json desc = make_text("pc_desc",
                          "将发送 " + std::to_string(line_count) +
                              " 行内容到当前终端。",
                          "body", "text_dim", true);
    json prev_text = make_text("pc_preview_text", preview, "caption", "text", true);
    prev_text["layout"]["wrap"] = true;
    json preview_box = {
        {"id", "pc_preview_box"},
        {"kind", "column"},
        {"layout", {{"width", size_fill()}, {"height", size_hug()}, {"padding", 10}}},
        {"style", {{"radius", 8.0}, {"fill", "surface"}}},
        {"children", json::array({prev_text})}};
    json ok_lbl = make_text("lbl:paste:ok", "粘贴", "body", "on_accent", true);
    ok_lbl["style"]["text_align"] = "center";
    json ok_btn = {
        {"id", "paste:ok"},
        {"kind", "row"},
        {"layout", {{"width", size_fixed(78.0f)}, {"height", size_fixed(32.0f)},
                    {"align_y", "center"}}},
        {"style", {{"radius", 8.0}, {"fill", "accent"}}},
        {"children", json::array({ok_lbl})}};
    json cancel_lbl = make_text("lbl:paste:cancel", "取消", "body", "text", true);
    cancel_lbl["style"]["text_align"] = "center";
    json cancel_btn = {
        {"id", "paste:cancel"},
        {"kind", "row"},
        {"layout", {{"width", size_fixed(78.0f)}, {"height", size_fixed(32.0f)},
                    {"align_y", "center"}}},
        {"style", {{"radius", 8.0}, {"fill", "surface"}}},
        {"state", in.hover_id == "paste:cancel" ? "hover" : "none"},
        {"state_style", {{"hover", {{"custom_fill", "menu_hover"}}}}},
        {"children", json::array({cancel_lbl})}};
    json hint = make_text("pc_hint", "Enter 粘贴 · Esc 取消", "caption", "text_dim", true);
    json bottom_row = {
        {"id", "pc_buttons"},
        {"kind", "row"},
        {"layout", {{"width", size_fill()}, {"height", size_hug()},
                    {"gap", 8}, {"align_y", "center"}}},
        {"children", json::array({hint, cancel_btn, ok_btn})}};
    json root = {{"id", "paste_confirm_root"},
                 {"kind", "column"},
                 {"role", "panel"},
                 {"layout", {{"width", size_fixed(440.0f)}, {"height", size_hug()},
                             {"padding", {{"left", 20}, {"right", 20}, {"top", 18}, {"bottom", 18}}},
                             {"gap", 12}}},
                 {"style", {{"custom_fill", "menu_glass"}, {"border", "line"},
                            {"border_width", 1.0}, {"radius", 14.0}}},
                 {"children", json::array({title, desc, preview_box, bottom_row})}};
    auto scene = libliui::xun::json::scene_from_json(
        json{{"revision", 3}, {"root", root}}.dump());
    if (!scene) {
        std::fprintf(stderr, "litty: xun paste-confirm JSON parse failed: %s (%s)\n",
                     scene.error().message.c_str(), scene.error().path.c_str());
        return false;
    }
    auto theme = make_xun_theme(in.light_theme);
    if (!theme) {
        return false;
    }
    auto plan = impl_->engine->solve(*theme, *scene, {max_w, max_h});
    if (!plan) {
        return false;
    }
    plan_.emplace(std::move(*plan));
    return true;
}

void OverlayXun::draw(libliui_core_canvas *canvas, float ox, float oy,
                      const OverlayInputs &in) const {
    if (!canvas || !plan_) {
        return;
    }
    // Shadow behind the panel.
    const libliui_color shadow{0.0f, 0.0f, 0.0f, 0.42f};
    (void)libliui_core_canvas_draw_shadow(
        canvas, libliui_rect{ox, oy, width(), height()}, shadow, 14.0f, 22.0f);

    // Note: libliui draw_text_runs draws at absolute coordinates passed in and
    // does not apply canvas translate, whereas fill_rect does. Therefore place
    // every solved node box/content at absolute screen coordinates explicitly.
    libliui::xun::Plan placed = *plan_;
    const auto offset_tree = [](auto &self, libliui::xun::SolvedNode &n,
                                float dx, float dy) -> void {
        n.box.x += dx;
        n.box.y += dy;
        n.content.x += dx;
        n.content.y += dy;
        for (auto &child : n.children) {
            self(self, child, dx, dy);
        }
    };
    offset_tree(offset_tree, placed.root, ox, oy);

    // Custom leaf drawer (hline + animated switch track/knob).
    const libliui::xun::LeafDrawFn leaf_draw =
        [&in](libliui_core_canvas *target,
              const libliui::xun::SolvedNode &node) -> libliui_result {
        if (node.leaf == "litty.hline") {
            const libliui_color color = in.light_theme
                ? libliui_color{0.12f, 0.15f, 0.2f, 0.13f}
                : libliui_color{0.86f, 0.9f, 1.0f, 0.14f};
            return libliui_core_canvas_fill_rect(
                target,
                libliui_rect{node.box.x, node.box.y, node.box.width, node.box.height},
                color, 0.0f);
        }
        if (node.leaf == "litty.switch") {
            bool on = in.cursor_blink;
            float anim = in.blink_anim;
            if (node.id == "sw:blur") {
                on = in.blur;
                anim = in.blur_anim;
            } else if (node.id == "sw:auto_primary") {
                on = in.auto_primary;
                anim = in.auto_primary_anim;
            } else if (node.id == "sw:paste_confirm") {
                on = in.paste_confirm;
                anim = in.paste_confirm_anim;
            }
            return draw_switch_leaf(target, node, on, anim);
        }
        if (node.leaf == "litty.slider") {
            return draw_slider_leaf(target, node, in.background_opacity,
                                    in.light_theme,
                                    in.opacity_dragging || in.hover_id == "op:slider");
        }
        return LIBLIUI_RESULT_UNSUPPORTED;
    };
    (void)libliui::xun::draw_plan(canvas, placed, leaf_draw, nullptr);
}

std::string OverlayXun::hit_id(float sx, float sy, float ox, float oy,
                               bool &inside_panel) const {
    inside_panel = false;
    if (!plan_) {
        return {};
    }
    const float lx = sx - ox;
    const float ly = sy - oy;
    inside_panel = lx >= 0.0f && ly >= 0.0f && lx <= width() && ly <= height();
    if (!inside_panel || !impl_->engine) {
        return {};
    }
    const auto hit = impl_->engine->hit_test(*plan_, lx, ly);
    if (!hit.hit) {
        return {};
    }
    // hit.chain is deepest-first ([label, row, root]); find the business id.
    static constexpr const char *prefixes[] = {
        "item:", "theme:", "sw:", "fs:", "st:", "paste:", "sh:", "rb:", "op:"};
    for (const std::string &id : hit.chain) {
        for (const char *p : prefixes) {
            const std::size_t len = std::char_traits<char>::length(p);
            if (id.rfind(p, 0) == 0) {
                return id;
            }
        }
    }
    return {};
}


std::vector<std::pair<std::string, libliui::xun::Box>>
OverlayXun::control_boxes() const {
    std::vector<std::pair<std::string, libliui::xun::Box>> out;
    if (!plan_) {
        return out;
    }
    std::function<void(const libliui::xun::SolvedNode &)> visit =
        [&](const libliui::xun::SolvedNode &n) {
            static constexpr const char *prefixes[] = {
                "item:", "theme:", "sw:", "fs:", "st:", "paste:", "sh:", "rb:", "op:"};
            for (const char *p : prefixes) {
                if (n.id.rfind(p, 0) == 0) {
                    // Skip inner label/value subtexts that share fs:val-like ids?
                    // Keep only interactive ids.
                    if (n.id != "fs:val" && n.id != "rb:val" && n.id != "op:val") {
                        out.emplace_back(n.id, n.box);
                    }
                    break;
                }
            }
            for (const auto &ch : n.children) {
                visit(ch);
            }
        };
    visit(plan_->root);
    return out;
}

} // namespace litty
