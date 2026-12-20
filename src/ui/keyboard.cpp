#include "ui/keyboard.h"

#include <sys/mman.h>
#include <unistd.h>

#include <xkbcommon/xkbcommon.h>

#include "ui/types.h"

namespace codenamemeep {

XkbKeyboard::~XkbKeyboard() {
    reset();
    if (context_) xkb_context_unref(context_);
}

void XkbKeyboard::reset() {
    if (state_) xkb_state_unref(state_);
    if (keymap_) xkb_keymap_unref(keymap_);
    state_ = nullptr;
    keymap_ = nullptr;
}

bool XkbKeyboard::setKeymap(int fd, uint32_t size) {
    reset();
    if (size == 0) {
        close(fd);
        return false;
    }
    void* map = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (map == MAP_FAILED) return false;
    if (!context_) context_ = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    if (context_) {
        keymap_ = xkb_keymap_new_from_buffer(context_, static_cast<const char*>(map), size - 1,
                                             XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS);
    }
    munmap(map, size);
    if (keymap_) state_ = xkb_state_new(keymap_);
    return state_ != nullptr;
}

void XkbKeyboard::updateModifiers(uint32_t depressed, uint32_t latched, uint32_t locked, uint32_t group) {
    if (state_) xkb_state_update_mask(state_, depressed, latched, locked, 0, 0, group);
}

std::string XkbKeyboard::utf8(uint32_t evdevKey) const {
    if (!state_) return {};
    char buf[64];
    const int n = xkb_state_key_get_utf8(state_, evdevKey + 8, buf, sizeof buf);
    return n > 0 && static_cast<size_t>(n) < sizeof buf ? std::string(buf, static_cast<size_t>(n)) : std::string{};
}

bool XkbKeyboard::repeats(uint32_t evdevKey) const {
    return keymap_ && xkb_keymap_key_repeats(keymap_, evdevKey + 8);
}

uint32_t XkbKeyboard::keysym(uint32_t evdevKey) const {
    return state_ ? xkb_state_key_get_one_sym(state_, evdevKey + 8) : 0;
}

KeyModifiers XkbKeyboard::modifiers() const {
    KeyModifiers mods;
    if (!state_) return mods;
    const auto active = [this](const char* name) {
        return xkb_state_mod_name_is_active(state_, name, XKB_STATE_MODS_EFFECTIVE) > 0;
    };
    mods.ctrl = active(XKB_MOD_NAME_CTRL);
    mods.shift = active(XKB_MOD_NAME_SHIFT);
    mods.alt = active(XKB_MOD_NAME_ALT);
    mods.super = active(XKB_MOD_NAME_LOGO);
    return mods;
}

}  // namespace codenamemeep
