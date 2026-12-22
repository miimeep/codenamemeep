#include "rightbar/lineedit.h"

#include <xkbcommon/xkbcommon-keysyms.h>

namespace codenamemeep {

void LineEdit::clear() {
    const std::string blank(edit_.text().size(), ' ');
    edit_.setText(blank);  // same size: written over the old text
    edit_.clear();
}

void LineEdit::setText(const std::string& text) {
    edit_.setText(text.substr(0, kMaxBytes));
    edit_.setCursor(edit_.text().size());
}

void LineEdit::focus(bool on) {
    focused_ = on;
    blink_ = Clock::now();
}

void LineEdit::setCursor(size_t byte) {
    edit_.setCursor(byte);
    blink_ = Clock::now();
}

void LineEdit::insert(const std::string& text) {
    std::string line;
    for (char c : text) line += c == '\n' || c == '\r' || c == '\t' ? ' ' : c;
    if (edit_.text().size() + line.size() > kMaxBytes) return;
    edit_.insert(line);
    blink_ = Clock::now();
}

void LineEdit::paste(const std::string& text) {
    if (!focused_) return;
    std::string line = text;
    while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.pop_back();
    insert(line);
}

bool LineEdit::key(uint32_t keysym, const std::string& utf8, KeyModifiers mods) {
    if (!focused_) return false;
    blink_ = Clock::now();
    switch (keysym) {
        case XKB_KEY_Return:
        case XKB_KEY_KP_Enter:
            if (accepted) accepted();
            return true;
        case XKB_KEY_BackSpace:
            mods.ctrl ? edit_.deleteWordBackward() : edit_.backspace();
            return true;
        case XKB_KEY_Delete:
        case XKB_KEY_KP_Delete:
            mods.ctrl ? edit_.deleteWordForward() : edit_.deleteForward();
            return true;
        case XKB_KEY_Left:
        case XKB_KEY_KP_Left:
            mods.ctrl ? edit_.moveWordLeft() : edit_.moveLeft();
            return true;
        case XKB_KEY_Right:
        case XKB_KEY_KP_Right:
            mods.ctrl ? edit_.moveWordRight() : edit_.moveRight();
            return true;
        case XKB_KEY_Home:
        case XKB_KEY_KP_Home:
            edit_.moveHome();
            return true;
        case XKB_KEY_End:
        case XKB_KEY_KP_End:
            edit_.moveEnd();
            return true;
        case XKB_KEY_Insert:
            if (!mods.shift) return false;
            if (requestPaste) requestPaste();
            return true;
        case XKB_KEY_v:
        case XKB_KEY_V:
            if (mods.ctrl && !mods.alt) {
                if (requestPaste) requestPaste();
                return true;
            }
            break;
        default:
            break;
    }
    if (mods.ctrl || mods.alt || mods.super || utf8.empty()) return false;
    if (static_cast<unsigned char>(utf8[0]) < 0x20 || utf8[0] == 0x7f) return false;
    insert(utf8);
    return true;
}

bool LineEdit::cursorVisible(Clock::time_point now) const {
    if (!focused_) return false;
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - blink_).count();
    return ms < 0 || ms / kBlinkMs % 2 == 0;
}

int LineEdit::timeoutMs(Clock::time_point now) const {
    if (!focused_) return -1;
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - blink_).count();
    return ms < 0 ? kBlinkMs : static_cast<int>(kBlinkMs - ms % kBlinkMs) + 1;
}

}  // namespace codenamemeep
