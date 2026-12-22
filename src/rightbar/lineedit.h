// The editing half of a single-line text input: text, cursor, blinking.
#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <string>

#include "ui/types.h"
#include "ui/textedit.h"

namespace codenamemeep {

class LineEdit {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr int kBlinkMs = 500;  // half of QStyleHints::cursorFlashTime
    static constexpr size_t kMaxBytes = 4096;

    std::function<void()> requestPaste;
    std::function<void()> accepted;  // Return

    const std::string& text() const { return edit_.text(); }
    size_t cursor() const { return edit_.cursor(); }
    // Overwrites what was typed before letting go of it (it may be a password).
    void clear();
    // Replaces the text (cursor at the end), focused or not.
    void setText(const std::string& text);
    void focus(bool on);
    bool focused() const { return focused_; }
    void setCursor(size_t byte);

    // Returns whether the key was used.
    bool key(uint32_t keysym, const std::string& utf8, KeyModifiers mods);
    void paste(const std::string& text);

    bool cursorVisible(Clock::time_point now) const;
    int timeoutMs(Clock::time_point now) const;  // until the cursor blinks, -1 without focus

private:
    void insert(const std::string& text);

    TextEdit edit_;
    bool focused_ = false;
    Clock::time_point blink_{};
};

}  // namespace codenamemeep
