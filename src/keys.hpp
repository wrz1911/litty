#pragma once

#include <cstdint>

#include <ghostty/vt.h>

namespace litty {

// Translate an XKB keysym (as delivered by libliui::core::KeyEvent::keysym)
// into the logical W3C key that libghostty-vt's key encoder expects.
GhosttyKey map_keysym(std::uint32_t keysym) noexcept;

// The codepoint the physical key produces without Shift (for example 'a' for
// both XKB_KEY_a and XKB_KEY_A), or 0 for keys without a printable ASCII
// character. libghostty-vt needs this to encode Kitty keyboard events.
std::uint32_t unshifted_codepoint(std::uint32_t keysym) noexcept;

} // namespace litty
