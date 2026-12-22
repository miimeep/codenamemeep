// SearchWidget.qml with SearchBar.qml and SearchItem.qml: the overview's
// search bar and its results, drawn with Cairo through a PanelUi. Positions
// are the root Item's (SearchWidget) from its top-left.
#pragma once

#include <cairo/cairo.h>

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "overview/launcher.h"
#include "rightbar/panelui.h"
#include "ui/anim.h"
#include "ui/shapes.h"
#include "ui/textedit.h"

namespace codenamemeep {

enum SearchFx : unsigned {
    kSearchNone = 0x40,
    kSearchField,
    kSearchLens,
    kSearchMusic,
    kSearchRow,
    kSearchAction,
    kSearchList,
    kSearchHeight,
    kSearchMusicColor,
};

class SearchView {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr int kTypingDebounceMs = 200;  // typingDebounceInterval
    static constexpr size_t kTypingResultLimit = 15;
    static constexpr double kBarHeight = 48;       // the SearchBar row
    static constexpr double kVerticalPadding = 4;  // searchBar.verticalPadding
    static constexpr double kListMax = 600;

    struct Env {
        std::function<void()> close;         // GlobalStates.overviewOpen = false
        std::function<void()> regionSearch;  // the Google Lens button
        std::function<bool()> songRecRunning;
        std::function<void()> toggleSongRec;
        std::function<void()> requestPaste;
        // Quickshell.iconPath(name, "image-missing") at `px` device pixels;
        // owned by the window (a small cache), nullptr for nothing.
        std::function<cairo_surface_t*(const std::string& name, int px, bool fallback)> icon;
        // Favicon.qml: the domain's cached icon, fetched when missing (nullptr
        // until it is there).
        std::function<cairo_surface_t*(const std::string& domain, int px)> favicon;
        int scale = 1;
    };

    SearchView(PanelUi& ui, Env env, std::unique_ptr<LauncherSearch> search);

    // onOverviewOpenChanged(true): cancelSearch() unless the text was set.
    void opened(bool cancel, Clock::time_point now);
    void setSearchingText(const std::string& text, Clock::time_point now);
    const std::string& searchingText() const { return search_->query(); }
    // The field's own text (it outlives the window: the next open selects it).
    const std::string& fieldText() const { return edit_.text(); }
    void restoreFieldText(const std::string& text) {
        edit_.setText(text);
        edit_.setCursor(text.size());
    }
    // disableExpandAnimation()
    void closed() { animateWidth_ = false; }
    bool showResults() const { return !search_->query().empty(); }

    // The root Item's implicit size at `now`.
    double width(Clock::time_point now) const;
    double height(Clock::time_point now) const;
    // Its size once the animations are over (the window is made that big).
    double targetHeight() const;

    void draw(double x, double y, Clock::time_point now);
    bool key(uint32_t keysym, const std::string& text, KeyModifiers mods, Clock::time_point now);
    void paste(const std::string& text, Clock::time_point now);
    void setFocused(bool focused);

    void tick(Clock::time_point now);
    int timeoutMs(Clock::time_point now) const;
    bool animating(Clock::time_point now) const;
    bool cursorChanged(Clock::time_point now) const;

    LauncherSearch& search() { return *search_; }
    int currentIndex() const { return current_; }  // tests
    bool listFocused() const { return listFocused_; }
    size_t shownCount() const;

private:
    struct RowGeometry {
        double y = 0;  // from the list's content top
        double h = 0;
    };

    double fieldWidth(Clock::time_point now) const;
    double contentWidth(Clock::time_point now) const;
    double listHeight() const;
    double rowHeight(const LauncherResult& r, bool selected) const;
    void layoutRows();
    void textEdited(Clock::time_point now);
    void resultsChanged(Clock::time_point now);
    void activate(size_t index);
    bool listKey(uint32_t keysym, const std::string& text, KeyModifiers mods, Clock::time_point now);
    void ensureVisible(size_t index);

    void drawBar(const Rect& bar, Clock::time_point now);
    void drawField(const Rect& r, Clock::time_point now);
    void drawRow(size_t index, const Rect& r, double listTop, double listBottom);

    PanelUi& ui_;
    Env env_;
    std::unique_ptr<LauncherSearch> search_;

    TextEdit edit_;
    bool selectAll_ = false;
    bool listFocused_ = false;  // appResults has the focus (after Down)
    bool focused_ = true;
    Clock::time_point blink_{};
    mutable bool cursorDrawn_ = false;

    bool animateWidth_ = false;
    Tween width_;  // the text field's implicitWidth
    bool placed_ = false;

    // The search icon's shape and its morph (ShapeCanvas.onRoundedPolygonChanged).
    MaterialShapeKind shape_ = MaterialShapeKind::Cookie7Sided;
    std::optional<ShapeMorph> morph_;
    Tween morphProgress_;
    // The music button's MaterialShape.
    MaterialShapeKind musicShape_ = MaterialShapeKind::Circle;
    std::optional<ShapeMorph> musicMorph_;
    Tween musicProgress_;
    double musicAngle_ = 0;
    Clock::time_point musicSpin_{};

    unsigned seen_ = 0;  // the search's generation drawn
    size_t limit_ = kTypingResultLimit;
    std::optional<Clock::time_point> debounceDue_;
    int current_ = 0;
    std::vector<RowGeometry> rows_;
    double contentHeight_ = 0;
    ScrollState scroll_;
    bool keyboardDown_ = false;
};

// The prefix's shape and symbol (SearchBar.searchPrefixType).
struct SearchPrefixLook {
    MaterialShapeKind shape;
    const char* symbol;
};
SearchPrefixLook searchPrefixLook(const std::string& text, const LauncherPrefixes& prefix);

}  // namespace codenamemeep
