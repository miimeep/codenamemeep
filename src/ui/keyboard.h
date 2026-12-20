// xkbcommon keymap/state for one wl_keyboard. Only alive while a
// keyboard-interactive surface (the sidebar) exists.
#pragma once

#include <cstdint>
#include <string>

struct xkb_context;
struct xkb_keymap;
struct xkb_state;

namespace codenamemeep {

struct KeyModifiers;

class XkbKeyboard {
public:
    XkbKeyboard() = default;
    ~XkbKeyboard();
    XkbKeyboard(const XkbKeyboard&) = delete;
    XkbKeyboard& operator=(const XkbKeyboard&) = delete;

    // wl_keyboard.keymap with format xkb_v1. Takes ownership of `fd`.
    bool setKeymap(int fd, uint32_t size);
    void updateModifiers(uint32_t depressed, uint32_t latched, uint32_t locked, uint32_t group);
    // Keysym for an evdev key code, or 0 without a keymap.
    uint32_t keysym(uint32_t evdevKey) const;
    KeyModifiers modifiers() const;
    // Text the key produces (UTF-8), empty for none.
    std::string utf8(uint32_t evdevKey) const;
    // Whether the keymap marks the key as repeating.
    bool repeats(uint32_t evdevKey) const;
    bool ready() const { return state_ != nullptr; }

private:
    void reset();

    xkb_context* context_ = nullptr;
    xkb_keymap* keymap_ = nullptr;
    xkb_state* state_ = nullptr;
};

}  // namespace codenamemeep
