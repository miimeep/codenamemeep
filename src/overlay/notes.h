// notes/{Notes,NotesContent}.qml: a plain-text editor over
// Directories.notesPath (state/user/notes.txt) in a ScrollView, saved 500 ms
// after the last edit, with a copy button beside every "- " bullet line and
// the "Saving..." / "Saved" status label.
//
// The StyledTextArea is laid out as the QML does it: NativeRendering with
// full hinting (integral advances, 19 px lines), padding 24 (left 28),
// wrapping at its own width less the padding. That width starts at the
// view's width when the widget is created, then follows the TextArea's
// implicit width (the widest wrapped line, at least the placeholder's
// natural width): it can shrink while editing, never grow.
//
// Memory: the text and one PangoLayout, rebuilt on edits; freed with the
// widget (the widget only exists while the overlay is open or it is pinned).
#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "overlay/overlay.h"

typedef struct _PangoLayout PangoLayout;

namespace codenamemeep {

// updateCopyListEntries' parse: lines matching /^\s*-\s+(.*\S)\s*$/
// (lines split at \r?\n). `start`/`end` are byte offsets of the line text.
struct NotesBullet {
    std::string content;
    size_t start = 0;
    size_t end = 0;
};
std::vector<NotesBullet> parseNotesBullets(const std::string& text);

class NotesWidget : public OverlayWidget {
public:
    NotesWidget(OverlayEnv& env, OverlayHost& host);
    ~NotesWidget() override;

    std::string title() const override;
    Traits traits() const override;
    double minimumWidth() const override { return 300; }   // NotesContent implicitWidth
    double minimumHeight() const override { return 200; }  // implicitHeight
    void drawContent(cairo_t* cr, const OverlayFrame& frame, bool overlayOpen) override;
    void contentHover(double x, double y, bool inside) override;
    bool contentPress(double x, double y, uint32_t button) override;
    void contentMotion(double x, double y) override;
    void contentRelease(double x, double y, uint32_t button) override;
    void contentCancel() override;
    void pressedElsewhere() override;
    bool contentWheel(double x, double y, double steps, bool isWheel) override;
    bool key(uint32_t sym, const std::string& text, KeyModifiers mods) override;
    void focusChanged(bool focused) override;
    void paste(const std::string& text) override;
    int timeoutMs(Clock::time_point now) const override;
    bool tick(Clock::time_point now) override;

    // State for IPC/tests.
    const std::string& text() const { return text_; }
    size_t cursor() const { return cursor_; }
    size_t selectionStart() const { return std::min(cursor_, anchor_); }
    size_t selectionEnd() const { return std::max(cursor_, anchor_); }
    bool editorFocused() const { return focused_; }
    bool saving() const { return saveDue_.has_value(); }
    std::string statusText() const;
    double textAreaWidth() const { return areaWidth_; }
    double contentX() const { return contentX_; }
    double contentY() const { return contentY_; }
    int lineSpacing() const { return lineSpacing_; }

    struct CopyButton {
        std::string content;
        Rect rect;  // overlay coordinates (before the view's clip)
    };
    struct Layout {
        Rect background;
        Rect view;    // the ScrollView
        Rect area;    // the TextArea (scrolled)
        Rect text;    // where the text starts (inside the padding)
        Rect status;  // statusLabel
        double contentWidth = 0;   // Flickable contentWidth (= the TextArea's)
        double contentHeight = 0;  // TextArea implicitHeight
        std::vector<CopyButton> copyButtons;
        Rect verticalBar;
        Rect horizontalBar;
        bool verticalScrollable = false;
        bool horizontalScrollable = false;
    };
    Layout layout(const OverlayFrame& frame) const;
    // The cursor rectangle (TextArea coordinates, like positionToRectangle).
    Rect positionToRectangle(size_t position) const;
    // The text position at a point in overlay coordinates.
    size_t positionAt(double x, double y) const;

    // Edits as the TextArea does them (tests use these too).
    void insertText(const std::string& text);
    void setCursor(size_t position, bool keepAnchor);
    void selectAll();
    std::string selectedText() const;

private:
    struct Edit {
        size_t position = 0;
        std::string removed;
        std::string inserted;
        size_t cursorBefore = 0;
        size_t anchorBefore = 0;
        size_t cursorAfter = 0;
        bool typing = false;  // merges with the next typed character
        bool deleting = false;
    };
    enum class Drag { None, Text, VerticalBar, HorizontalBar, CopyButton };

    void load();
    void save();
    void replaceRange(size_t start, size_t end, const std::string& text, bool typing, bool deleting);
    bool deleteSelection();
    void textChanged();
    void cursorMoved(bool immediateCopyList);
    void ensureCursorVisible();
    void clampScroll();
    void setContentY(double y);
    void setContentX(double x);
    void resetBlink();
    void showScrollBars();
    void undo();
    void redo();
    void moveVertical(int lines, bool keepAnchor);
    size_t lineStartOf(size_t position) const;
    size_t lineEndOf(size_t position) const;
    size_t prevChar(size_t position) const;
    size_t nextChar(size_t position) const;
    size_t wordLeft(size_t position) const;
    size_t wordRight(size_t position) const;
    void updateCopyList();
    int copyButtonAt(double x, double y) const;

    // The PangoLayout of the text (or the placeholder) and the width
    // fixed point; rebuilt when the text changes.
    void relayout(bool fromViewWidth);
    PangoLayout* makeTextLayout(const std::string& text, double wrapWidth) const;
    double widestLine(PangoLayout* layout) const;
    void freeLayouts();

    std::string text_;
    size_t cursor_ = 0;
    size_t anchor_ = 0;
    std::optional<double> desiredX_;  // kept across Up/Down
    bool focused_ = false;            // the TextArea's activeFocus (with the window's)
    bool windowFocused_ = false;

    PangoLayout* layout_ = nullptr;       // the text
    PangoLayout* placeholder_ = nullptr;  // shown while the text is empty
    std::string placeholderText_;
    int ascent_ = 14;
    int descent_ = 4;
    int lineSpacing_ = 19;
    double placeholderWidth_ = 0;  // natural (unwrapped) width
    double areaWidth_ = 0;         // TextArea width
    double contentTextWidth_ = 0;  // TextEdit contentWidth
    double contentTextHeight_ = 0;
    double placeholderHeight_ = 0;
    double viewWidth_ = -1;  // the width the layout was made for
    bool layoutFromView_ = true;

    double contentX_ = 0;
    double contentY_ = 0;

    // Copy list (copyListEntries) with its 100 ms position debounce.
    std::vector<NotesBullet> bullets_;
    std::vector<NotesBullet> shownBullets_;
    std::optional<Clock::time_point> copyListDue_;
    std::string justCopied_;  // content of the button showing "check"
    size_t justCopiedIndex_ = 0;
    std::optional<Clock::time_point> justCopiedUntil_;

    std::optional<Clock::time_point> saveDue_;  // saveDebounce running
    Clock::time_point blinkStart_{};
    bool cursorVisible_ = true;
    bool scrollShown_ = false;
    Clock::time_point scrollShownAt_{};

    // Pointer.
    double pointerX_ = -1;
    double pointerY_ = -1;
    bool pointerInside_ = false;
    int hoveredCopy_ = -1;
    int pressedCopy_ = -1;
    Drag drag_ = Drag::None;
    double dragGrab_ = 0;  // scrollbar: pointer offset into the handle
    Clock::time_point lastClick_{};
    double lastClickX_ = 0;
    double lastClickY_ = 0;
    int clickCount_ = 0;
    size_t selectionOriginStart_ = 0;  // word/line selection while dragging
    size_t selectionOriginEnd_ = 0;

    std::vector<Edit> undo_;
    std::vector<Edit> redo_;
};

}  // namespace codenamemeep
