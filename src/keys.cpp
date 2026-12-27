#include "keys.hpp"

#include <xkbcommon/xkbcommon-keysyms.h>

namespace litty {
namespace {

// The unshifted keysym behind a shifted keysym. xkb_state_key_get_one_sym()
// reports the effective (shifted) keysym, while the Ghostty key encoder wants
// the logical key plus the Shift modifier.
std::uint32_t base_keysym(std::uint32_t keysym) noexcept {
    if (keysym >= XKB_KEY_A && keysym <= XKB_KEY_Z) {
        return keysym + (XKB_KEY_a - XKB_KEY_A);
    }
    switch (keysym) {
    case XKB_KEY_exclam:
        return XKB_KEY_1;
    case XKB_KEY_at:
        return XKB_KEY_2;
    case XKB_KEY_numbersign:
        return XKB_KEY_3;
    case XKB_KEY_dollar:
        return XKB_KEY_4;
    case XKB_KEY_percent:
        return XKB_KEY_5;
    case XKB_KEY_asciicircum:
        return XKB_KEY_6;
    case XKB_KEY_ampersand:
        return XKB_KEY_7;
    case XKB_KEY_asterisk:
        return XKB_KEY_8;
    case XKB_KEY_parenleft:
        return XKB_KEY_9;
    case XKB_KEY_parenright:
        return XKB_KEY_0;
    case XKB_KEY_underscore:
        return XKB_KEY_minus;
    case XKB_KEY_plus:
        return XKB_KEY_equal;
    case XKB_KEY_braceleft:
        return XKB_KEY_bracketleft;
    case XKB_KEY_braceright:
        return XKB_KEY_bracketright;
    case XKB_KEY_bar:
        return XKB_KEY_backslash;
    case XKB_KEY_colon:
        return XKB_KEY_semicolon;
    case XKB_KEY_quotedbl:
        return XKB_KEY_apostrophe;
    case XKB_KEY_less:
        return XKB_KEY_comma;
    case XKB_KEY_greater:
        return XKB_KEY_period;
    case XKB_KEY_question:
        return XKB_KEY_slash;
    case XKB_KEY_asciitilde:
        return XKB_KEY_grave;
    default:
        return keysym;
    }
}

} // namespace

GhosttyKey map_keysym(std::uint32_t keysym) noexcept {
    if (keysym >= XKB_KEY_a && keysym <= XKB_KEY_z) {
        return static_cast<GhosttyKey>(GHOSTTY_KEY_A + (keysym - XKB_KEY_a));
    }
    if (keysym >= XKB_KEY_A && keysym <= XKB_KEY_Z) {
        return static_cast<GhosttyKey>(GHOSTTY_KEY_A + (keysym - XKB_KEY_A));
    }
    if (keysym >= XKB_KEY_0 && keysym <= XKB_KEY_9) {
        return static_cast<GhosttyKey>(GHOSTTY_KEY_DIGIT_0 +
                                       (keysym - XKB_KEY_0));
    }
    if (keysym >= XKB_KEY_F1 && keysym <= XKB_KEY_F24) {
        return static_cast<GhosttyKey>(GHOSTTY_KEY_F1 + (keysym - XKB_KEY_F1));
    }
    if (keysym >= XKB_KEY_KP_0 && keysym <= XKB_KEY_KP_9) {
        return static_cast<GhosttyKey>(GHOSTTY_KEY_NUMPAD_0 +
                                       (keysym - XKB_KEY_KP_0));
    }
    switch (keysym) {
    // Shifted punctuation maps to its physical key; Shift stays in the mods.
    case XKB_KEY_exclam:
        return GHOSTTY_KEY_DIGIT_1;
    case XKB_KEY_at:
        return GHOSTTY_KEY_DIGIT_2;
    case XKB_KEY_numbersign:
        return GHOSTTY_KEY_DIGIT_3;
    case XKB_KEY_dollar:
        return GHOSTTY_KEY_DIGIT_4;
    case XKB_KEY_percent:
        return GHOSTTY_KEY_DIGIT_5;
    case XKB_KEY_asciicircum:
        return GHOSTTY_KEY_DIGIT_6;
    case XKB_KEY_ampersand:
        return GHOSTTY_KEY_DIGIT_7;
    case XKB_KEY_asterisk:
        return GHOSTTY_KEY_DIGIT_8;
    case XKB_KEY_parenleft:
        return GHOSTTY_KEY_DIGIT_9;
    case XKB_KEY_parenright:
        return GHOSTTY_KEY_DIGIT_0;
    case XKB_KEY_minus:
    case XKB_KEY_underscore:
        return GHOSTTY_KEY_MINUS;
    case XKB_KEY_equal:
    case XKB_KEY_plus:
        return GHOSTTY_KEY_EQUAL;
    case XKB_KEY_bracketleft:
    case XKB_KEY_braceleft:
        return GHOSTTY_KEY_BRACKET_LEFT;
    case XKB_KEY_bracketright:
    case XKB_KEY_braceright:
        return GHOSTTY_KEY_BRACKET_RIGHT;
    case XKB_KEY_backslash:
    case XKB_KEY_bar:
        return GHOSTTY_KEY_BACKSLASH;
    case XKB_KEY_semicolon:
    case XKB_KEY_colon:
        return GHOSTTY_KEY_SEMICOLON;
    case XKB_KEY_apostrophe:
    case XKB_KEY_quotedbl:
        return GHOSTTY_KEY_QUOTE;
    case XKB_KEY_comma:
    case XKB_KEY_less:
        return GHOSTTY_KEY_COMMA;
    case XKB_KEY_period:
    case XKB_KEY_greater:
        return GHOSTTY_KEY_PERIOD;
    case XKB_KEY_slash:
    case XKB_KEY_question:
        return GHOSTTY_KEY_SLASH;
    case XKB_KEY_grave:
    case XKB_KEY_asciitilde:
        return GHOSTTY_KEY_BACKQUOTE;
    case XKB_KEY_BackSpace:
        return GHOSTTY_KEY_BACKSPACE;
    case XKB_KEY_Tab:
    case XKB_KEY_ISO_Left_Tab:
        return GHOSTTY_KEY_TAB;
    case XKB_KEY_Return:
        return GHOSTTY_KEY_ENTER;
    case XKB_KEY_KP_Enter:
        return GHOSTTY_KEY_NUMPAD_ENTER;
    case XKB_KEY_Escape:
        return GHOSTTY_KEY_ESCAPE;
    case XKB_KEY_Delete:
        return GHOSTTY_KEY_DELETE;
    case XKB_KEY_Insert:
        return GHOSTTY_KEY_INSERT;
    case XKB_KEY_Home:
        return GHOSTTY_KEY_HOME;
    case XKB_KEY_End:
        return GHOSTTY_KEY_END;
    case XKB_KEY_Prior:
        return GHOSTTY_KEY_PAGE_UP;
    case XKB_KEY_Next:
        return GHOSTTY_KEY_PAGE_DOWN;
    case XKB_KEY_Left:
        return GHOSTTY_KEY_ARROW_LEFT;
    case XKB_KEY_Right:
        return GHOSTTY_KEY_ARROW_RIGHT;
    case XKB_KEY_Up:
        return GHOSTTY_KEY_ARROW_UP;
    case XKB_KEY_Down:
        return GHOSTTY_KEY_ARROW_DOWN;
    case XKB_KEY_space:
        return GHOSTTY_KEY_SPACE;
    case XKB_KEY_Shift_L:
        return GHOSTTY_KEY_SHIFT_LEFT;
    case XKB_KEY_Shift_R:
        return GHOSTTY_KEY_SHIFT_RIGHT;
    case XKB_KEY_Control_L:
        return GHOSTTY_KEY_CONTROL_LEFT;
    case XKB_KEY_Control_R:
        return GHOSTTY_KEY_CONTROL_RIGHT;
    case XKB_KEY_Alt_L:
        return GHOSTTY_KEY_ALT_LEFT;
    case XKB_KEY_Alt_R:
        return GHOSTTY_KEY_ALT_RIGHT;
    case XKB_KEY_Super_L:
    case XKB_KEY_Meta_L:
        return GHOSTTY_KEY_META_LEFT;
    case XKB_KEY_Super_R:
    case XKB_KEY_Meta_R:
        return GHOSTTY_KEY_META_RIGHT;
    case XKB_KEY_Caps_Lock:
        return GHOSTTY_KEY_CAPS_LOCK;
    case XKB_KEY_Num_Lock:
        return GHOSTTY_KEY_NUM_LOCK;
    case XKB_KEY_Menu:
        return GHOSTTY_KEY_CONTEXT_MENU;
    case XKB_KEY_KP_Add:
        return GHOSTTY_KEY_NUMPAD_ADD;
    case XKB_KEY_KP_Subtract:
        return GHOSTTY_KEY_NUMPAD_SUBTRACT;
    case XKB_KEY_KP_Multiply:
        return GHOSTTY_KEY_NUMPAD_MULTIPLY;
    case XKB_KEY_KP_Divide:
        return GHOSTTY_KEY_NUMPAD_DIVIDE;
    case XKB_KEY_KP_Decimal:
        return GHOSTTY_KEY_NUMPAD_DECIMAL;
    case XKB_KEY_KP_Separator:
        return GHOSTTY_KEY_NUMPAD_COMMA;
    case XKB_KEY_KP_Equal:
        return GHOSTTY_KEY_NUMPAD_EQUAL;
    case XKB_KEY_KP_Home:
        return GHOSTTY_KEY_NUMPAD_HOME;
    case XKB_KEY_KP_End:
        return GHOSTTY_KEY_NUMPAD_END;
    case XKB_KEY_KP_Insert:
        return GHOSTTY_KEY_NUMPAD_INSERT;
    case XKB_KEY_KP_Delete:
        return GHOSTTY_KEY_NUMPAD_DELETE;
    case XKB_KEY_KP_Prior:
        return GHOSTTY_KEY_NUMPAD_PAGE_UP;
    case XKB_KEY_KP_Next:
        return GHOSTTY_KEY_NUMPAD_PAGE_DOWN;
    case XKB_KEY_KP_Up:
        return GHOSTTY_KEY_NUMPAD_UP;
    case XKB_KEY_KP_Down:
        return GHOSTTY_KEY_NUMPAD_DOWN;
    case XKB_KEY_KP_Left:
        return GHOSTTY_KEY_NUMPAD_LEFT;
    case XKB_KEY_KP_Right:
        return GHOSTTY_KEY_NUMPAD_RIGHT;
    case XKB_KEY_KP_Begin:
        return GHOSTTY_KEY_NUMPAD_BEGIN;
    case XKB_KEY_Print:
        return GHOSTTY_KEY_PRINT_SCREEN;
    case XKB_KEY_Scroll_Lock:
        return GHOSTTY_KEY_SCROLL_LOCK;
    case XKB_KEY_Pause:
        return GHOSTTY_KEY_PAUSE;
    default:
        return GHOSTTY_KEY_UNIDENTIFIED;
    }
}

std::uint32_t unshifted_codepoint(std::uint32_t keysym) noexcept {
    const std::uint32_t base = base_keysym(keysym);
    return (base >= 0x20 && base < 0x7f) ? base : 0;
}

} // namespace litty
