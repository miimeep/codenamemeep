// The editing model behind a single TextArea: UTF-8 text plus a cursor
// (byte offset, always on a code point boundary). No selection yet.
#pragma once

#include <cstddef>
#include <string>

namespace codenamemeep {

class TextEdit {
public:
    const std::string& text() const { return text_; }
    size_t cursor() const { return cursor_; }
    bool empty() const { return text_.empty(); }

    // `text = ...` in QML: the cursor stays where it was, clamped.
    void setText(std::string text);
    void setCursor(size_t cursor);
    void clear();

    void insert(const std::string& utf8);
    bool backspace();
    bool deleteForward();
    bool deleteWordBackward();  // Ctrl+Backspace
    bool deleteWordForward();   // Ctrl+Delete
    void moveLeft();
    void moveRight();
    void moveWordLeft();
    void moveWordRight();
    void moveHome();  // start of the current line
    void moveEnd();   // end of the current line

private:
    size_t prevBoundary(size_t pos) const;
    size_t nextBoundary(size_t pos) const;
    size_t wordLeft(size_t pos) const;
    size_t wordRight(size_t pos) const;

    std::string text_;
    size_t cursor_ = 0;
};

}  // namespace codenamemeep
