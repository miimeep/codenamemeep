// Module 5: the Anime tab, a port of modules/ii/sidebarLeft/Anime.qml with
// anime/BooruResponse.qml, anime/BooruImage.qml and the widgets they use
// (ApiCommandButton, ApiInputBoxIndicator, DescriptionBox, PagePlaceholder,
// ScrollEdgeFade, ScrollToBottomButton, MaterialLoadingIndicator, StyledSwitch,
// StyledToolTip, MenuButton).
//
// AnimeTab lives only while the sidebar window exists (the QML page is
// destroyed with the window); the responses live in BooruService. Decoded
// previews belong to PreviewStore and are dropped when the tab goes away.
#pragma once

#include <cairo/cairo.h>

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "foundation/i18n.h"
#include "foundation/store.h"
#include "foundation/theme.h"
#include "services/booru.h"
#include "ui/effects.h"
#include "ui/textedit.h"
#include "ui/types.h"

namespace codenamemeep {

class PreviewStore;
class TextMeasurer;

// ------------------------------------------------------------------ helpers

// A tag suggestion, command or provider (the objects in suggestionList).
struct AnimeSuggestion {
    std::string name;
    std::string displayName;  // shown instead of name when set
    std::string count;        // shown when set
    std::string description;
};

struct AnimeImageRow {
    double height = 0;
    size_t first = 0;
    size_t count = 0;
};

// BooruResponse.qml's greedy justified rows: add images while the row stays
// at least `minRowHeight` tall. `cardWidth` is the response's width.
std::vector<AnimeImageRow> packBooruImageRows(const std::vector<BooruImage>& images, double cardWidth,
                                              double minRowHeight = 190, double spacing = 5, double padding = 5);

// `text.trim().split(/\s+/)` (JavaScript: "" gives one empty word).
std::vector<std::string> animeWords(const std::string& text);

// tagSuggestions.acceptTag(): the last word becomes `tag`, plus a space.
std::string animeAcceptTag(const std::string& text, const std::string& tag);

// tagInputField.onTextChanged.
struct AnimeTextChange {
    enum class Action { Clear, Set, Debounce } action = Action::Clear;
    std::string query;
    std::vector<AnimeSuggestion> suggestions;
};
AnimeTextChange animeTextChanged(const std::string& text, const Translation& translation);

// Fuzzy.go(query, targets, {all: true}): every target for an empty query,
// otherwise the (case-insensitive, in-order) matches, best first.
std::vector<std::string> animeFuzzyFilter(const std::string& query, const std::vector<std::string>& targets);

// StringUtils.wordWrap / getDomain.
std::string animeWordWrap(const std::string& text, size_t maxLength);
std::string animeUrlDomain(const std::string& url);

// "Open file link": Gelbooru video CDN hosts are rewritten to image hosts.
std::string animeFileLink(const std::string& fileUrl);
bool animeIsVideo(const std::string& fileExt);

// Text.MarkdownText subset used by the booru messages: paragraphs, "- "
// lists, **bold**, *italic*, `code` and [links](url). One Pango markup block
// per Qt text block; link byte ranges refer to that block's plain text.
struct AnimeMarkdownLink {
    std::string url;
    int start = 0;
    int end = 0;
};
struct AnimeMarkdownBlock {
    bool listItem = false;
    std::string markup;
    std::vector<AnimeMarkdownLink> links;
};
std::vector<AnimeMarkdownBlock> animeMarkdownBlocks(const std::string& markdown, const std::string& monospaceFamily,
                                                    const std::string& linkColor);
// QTextDocument block geometry (measured from Qt 6): blocks are 7px apart
// at the 15px message font, list items hang 40px in with the disc bullet one
// space advance before the text.
inline constexpr double kAnimeMarkdownBlockGap = 7;
inline constexpr double kAnimeMarkdownListIndent = 40;

// ------------------------------------------------------------------ the tab

// Where the list was scrolled to: a few numbers that outlive the tab, so
// reopening the sidebar shows the same place (the previews are decoded again).
struct AnimeScroll {
    double contentY = 0;
    std::vector<double> tagScroll;  // per response
    size_t responses = 0;           // how many there were
};

class AnimeTab {
public:
    using Clock = std::chrono::steady_clock;

    struct Env {
        const Theme& theme;
        const Translation& translation;
        const SettingsStore& config;
        SettingsStore& persistent;
        BooruService& booru;
        PreviewStore& previews;
        const TextMeasurer& measurer;
        std::string downloadDir;      // Directories.booruDownloads
        std::string nsfwDownloadDir;  // Directories.booruDownloadsNsfw
    };
    struct Host {
        std::function<void()> redraw;
        std::function<void()> closeSidebar;
        std::function<void(const std::vector<std::string>&)> spawn;  // execDetached
        std::function<void()> requestPaste;                          // Ctrl+V: clipboard text -> paste()
    };

    AnimeTab(Env env, Host host);
    ~AnimeTab();
    AnimeTab(const AnimeTab&) = delete;
    AnimeTab& operator=(const AnimeTab&) = delete;

    AnimeScroll scrollState() const;
    // Applied at the first setPage(), when the list has its height again.
    void restoreScroll(AnimeScroll state);

    // The SwipeView page rect and the window (surface coordinates; popups
    // are kept inside the window), and the buffer scale.
    void setPage(const Rect& page, const Rect& window, int scale);
    void setFocused(bool focused);
    void draw(cairo_t* cr, Clock::time_point now = Clock::now());

    // Pointer, in surface coordinates. Return true when a redraw is needed.
    void pointerMotion(double x, double y);
    void pointerLeave();
    void pointerButton(double x, double y, uint32_t button, bool pressed);
    // `wheel`: discrete steps (value120 / 120); otherwise pixels.
    void scroll(double dx, double dy, bool wheel);
    bool contains(double x, double y) const { return page_.contains(x, y); }

    // Returns true when the key was used (it does not reach the sidebar).
    bool key(uint32_t keysym, const std::string& utf8, KeyModifiers mods);
    void paste(const std::string& text);

    void responsesChanged();
    void tagSuggestion(const std::string& query, const std::vector<BooruTag>& suggestions);
    void runningRequestsChanged();

    // Timers (tag search debounce, cursor blink, loading animation).
    int timeoutMs(Clock::time_point now) const;
    void tick(Clock::time_point now);
    bool animating() const;

    // Introspection (IPC/tests).
    const TextEdit& input() const { return input_; }
    void setText(const std::string& text);
    const std::vector<AnimeSuggestion>& suggestions() const { return suggestions_; }
    int selectedSuggestion() const { return selectedSuggestion_; }
    double contentY() const { return contentY_; }
    double contentHeight() const { return contentHeight_; }
    Rect contentRect() const { return content_; }
    Rect inputRect() const { return inputBox_; }
    bool pullLoading() const { return pullLoading_; }
    std::string summary() const;
    // The image rects currently visible (response, image, rect).
    struct VisibleImage {
        size_t response;
        size_t image;
        Rect rect;
    };
    std::vector<VisibleImage> visibleImages() const;

    // Anime.qml handleInput() on top of the service (/next etc.).
    void handleInput(const std::string& text);
    void accept();  // send the input text
    void clearResponses();

    enum class HitKind {
        None,
        List,
        TagButton,
        Message,
        Image,
        ImageMenuButton,
        FavoriteButton,
        MenuItem,
        NextPage,
        ScrollToBottom,
        ScrollBar,
        Suggestion,
        TextArea,
        SendButton,
        Indicator,
        NsfwToggle,
        CommandButton,
    };
    struct Hit {
        HitKind kind = HitKind::None;
        size_t response = 0;
        size_t index = 0;  // image, tag, suggestion, menu item or command index
        size_t sub = 0;    // menu item within the image's menu
        bool operator==(const Hit&) const = default;
    };
    Hit hitTest(double x, double y) const;

private:
    // Per-response layout, relative to the card's top-left.
    struct ButtonBox {
        Rect rect;
        std::string text;
    };
    struct ImageBox {
        Rect rect;
        double radius = 0;
        std::string fileName;
    };
    struct Card {
        double height = 0;
        Rect pill;
        std::string providerName;
        Rect pageLabel;
        std::string pageText;
        bool hasPage = false;
        Rect tagStrip;
        double tagStripContent = 0;
        std::vector<ButtonBox> tags;
        Rect message;  // bounds of all blocks
        struct MessageBlock {
            Rect rect;  // text rect (list items: after the indent)
            AnimeMarkdownBlock block;
        };
        std::vector<MessageBlock> messageBlocks;
        std::vector<ImageBox> images;
        Rect nextPage;
    };
    struct MenuGeometry {
        Rect rect;
        std::vector<std::string> items;  // Open file link, Go to source, Download
        std::vector<int> actions;
    };

    void layout();
    void layoutCards();
    void applyRestore();
    Card layoutCard(const BooruResponse& response, double width) const;
    double maxContentY() const;
    bool atYBeginning() const;
    bool atYEnd() const;
    void setContentY(double y);
    void scrollTo(double y);
    std::optional<MenuGeometry> menuFor(size_t response, size_t image) const;
    Rect imageRect(size_t response, size_t image) const;  // surface coordinates
    Rect cardRect(size_t response) const;
    std::string tooltipText() const;
    Rect tooltipAnchor() const;

    void textChanged();
    void setSuggestions(std::vector<AnimeSuggestion> list);
    void acceptSelectedTag();
    void appendTag(const std::string& tag);
    void requestPreviews();
    void activate(const Hit& hit, double x, double y);
    void imageClicked(size_t response, size_t image);
    void menuAction(size_t response, size_t image, int action);
    void openLink(size_t response, double x, double y);
    void setCursorFromPoint(double x, double y);
    void resetBlink();

    void drawList(cairo_t* cr);
    void drawCard(cairo_t* cr, size_t index, double top);
    void drawImage(cairo_t* cr, size_t response, size_t image, const Rect& rect, double radius);
    void drawMenus(cairo_t* cr);
    void drawPlaceholder(cairo_t* cr);
    void drawLoadingIndicator(cairo_t* cr);
    void drawInput(cairo_t* cr);
    void drawSuggestions(cairo_t* cr);
    void drawDescription(cairo_t* cr);
    void drawTooltip(cairo_t* cr);
    void drawCommandButton(cairo_t* cr, const Rect& r, const std::string& text, const Color& bg);

    TextStyle textStyle(double pixelSize) const;
    TextSize measure(const std::string& text, const TextStyle& style) const;
    TextSize measureWrapped(const std::string& text, const TextStyle& style, double width, bool markup = false,
                            bool wordOnly = false) const;
    Color color(const char* name) const;
    Color m3(const char* name) const;
    std::string providerName(const std::string& key) const;
    bool hovered(HitKind kind, size_t response = 0, size_t index = 0) const;
    bool pressedOn(HitKind kind, size_t response = 0, size_t index = 0) const;
    // The same without the pointer having to stay on it (RippleButton.down).
    bool heldOn(HitKind kind, size_t response = 0, size_t index = 0) const;

    Env env_;
    Host host_;
    Rect page_;
    Rect window_;
    int scale_ = 1;
    bool focused_ = false;

    // Column geometry (surface coordinates).
    Rect column_;
    Rect content_;  // animeContent
    Rect description_;
    std::string descriptionText_;
    Rect suggestionsBox_;
    std::vector<Rect> suggestionRects_;
    Rect inputBox_;
    Rect textArea_;
    std::string placeholder_;
    double textHeight_ = 0;
    Rect sendButton_;
    Rect indicator_;
    Rect bullet_;
    Rect nsfwArea_;
    Rect nsfwSwitch_;
    Rect nsfwText_;
    std::vector<Rect> commandButtons_;

    // The list.
    std::vector<Card> cards_;
    std::vector<double> cardTops_;
    double cardWidth_ = -1;
    size_t cardCount_ = 0;
    double contentHeight_ = 0;
    double contentY_ = 0;
    size_t lastResponseLength_ = 0;
    std::optional<AnimeScroll> restore_;  // until the first layout
    std::vector<double> tagScroll_;  // per response
    std::set<std::pair<size_t, size_t>> openMenus_;
    std::optional<std::pair<size_t, size_t>> tagsShown_;  // right-clicked image: its tags

    // Input and suggestions.
    TextEdit input_;
    std::vector<AnimeSuggestion> suggestions_;
    std::string suggestionQuery_;
    int selectedSuggestion_ = 0;
    std::optional<Clock::time_point> searchDue_;
    Clock::time_point blinkStart_ = Clock::now();
    bool cursorVisible_ = true;

    Effects fx_;  // button colours and ripples

    // Pointer.
    double pointerX_ = -1;
    double pointerY_ = -1;
    bool pointerInside_ = false;
    Hit hover_;
    Hit pressed_;
    bool pressActive_ = false;
    double pressX_ = 0;
    double pressY_ = 0;
    double pressContentY_ = 0;
    double pressTagScroll_ = 0;
    enum class Drag { None, List, Tags, ScrollBar } drag_ = Drag::None;
    double overshoot_ = 0;  // verticalOvershoot while dragging

    // MaterialLoadingIndicator.
    bool pullLoading_ = false;
    bool loadingActive_ = false;
    Clock::time_point loadingStart_{};
};

}  // namespace codenamemeep
