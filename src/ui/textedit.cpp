#include "ui/textedit.h"

#include <algorithm>

namespace codenamemeep {
namespace {

bool continuation(char c) {
    return (static_cast<unsigned char>(c) & 0xC0) == 0x80;
}

bool space(char c) {
    return c == ' ' || c == '\t' || c == '\n';
}

}  // namespace

void TextEdit::setText(std::string text) {
    text_ = std::move(text);
    setCursor(cursor_);
}

void TextEdit::setCursor(size_t cursor) {
    cursor_ = std::min(cursor, text_.size());
    while (cursor_ > 0 && cursor_ < text_.size() && continuation(text_[cursor_])) --cursor_;
}

void TextEdit::clear() {
    text_.clear();
    cursor_ = 0;
}

size_t TextEdit::prevBoundary(size_t pos) const {
    if (pos == 0) return 0;
    --pos;
    while (pos > 0 && continuation(text_[pos])) --pos;
    return pos;
}

size_t TextEdit::nextBoundary(size_t pos) const {
    if (pos >= text_.size()) return text_.size();
    ++pos;
    while (pos < text_.size() && continuation(text_[pos])) ++pos;
    return pos;
}

// QTextCursor word moves: skip spaces, then the word.
size_t TextEdit::wordLeft(size_t pos) const {
    while (pos > 0 && space(text_[pos - 1])) --pos;
    while (pos > 0 && !space(text_[pos - 1])) --pos;
    return pos;
}

size_t TextEdit::wordRight(size_t pos) const {
    while (pos < text_.size() && !space(text_[pos])) ++pos;
    while (pos < text_.size() && space(text_[pos])) ++pos;
    return pos;
}

void TextEdit::insert(const std::string& utf8) {
    text_.insert(cursor_, utf8);
    cursor_ += utf8.size();
}

bool TextEdit::backspace() {
    if (cursor_ == 0) return false;
    const size_t start = prevBoundary(cursor_);
    text_.erase(start, cursor_ - start);
    cursor_ = start;
    return true;
}

bool TextEdit::deleteForward() {
    if (cursor_ >= text_.size()) return false;
    text_.erase(cursor_, nextBoundary(cursor_) - cursor_);
    return true;
}

bool TextEdit::deleteWordBackward() {
    if (cursor_ == 0) return false;
    const size_t start = wordLeft(cursor_);
    text_.erase(start, cursor_ - start);
    cursor_ = start;
    return true;
}

bool TextEdit::deleteWordForward() {
    if (cursor_ >= text_.size()) return false;
    text_.erase(cursor_, wordRight(cursor_) - cursor_);
    return true;
}

void TextEdit::moveLeft() {
    cursor_ = prevBoundary(cursor_);
}

void TextEdit::moveRight() {
    cursor_ = nextBoundary(cursor_);
}

void TextEdit::moveWordLeft() {
    cursor_ = wordLeft(cursor_);
}

void TextEdit::moveWordRight() {
    cursor_ = wordRight(cursor_);
}

void TextEdit::moveHome() {
    const size_t nl = cursor_ == 0 ? std::string::npos : text_.rfind('\n', cursor_ - 1);
    cursor_ = nl == std::string::npos ? 0 : nl + 1;
}

void TextEdit::moveEnd() {
    const size_t nl = text_.find('\n', cursor_);
    cursor_ = nl == std::string::npos ? text_.size() : nl;
}

}  // namespace codenamemeep
