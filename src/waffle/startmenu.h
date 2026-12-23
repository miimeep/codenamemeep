// WaffleStartMenu.qml / StartMenuContent.qml: the waffle family's Start
// (GlobalStates.searchOpen): the search bar, then either the start page
// (pinned apps, the "All" categories, the user and power buttons) or the
// search page (category chips, results grouped by type, the preview pane).
// The surface exists only while it is open, and the desktop entries and the
// search with it.
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "overview/launcher.h"
#include "ui/anim.h"
#include "ui/panelview.h"
#include "waffle/kit.h"

namespace codenamemeep {

struct StartApp {
    std::string id;
    std::string name;
    std::string icon;
    std::vector<std::string> categories;
};

// WIcons.fluentFromMaterial / guessIconForName
std::string fluentFromMaterial(const std::string& icon);

class StartMenuView : public PanelView {
public:
    struct Env {
        std::function<std::unique_ptr<LauncherSearch>()> makeSearch;
        std::vector<StartApp> apps;  // DesktopEntries.applications, by name
        std::function<std::vector<std::string>()> pinnedStart;  // launcher.pinnedApps
        std::function<bool(const std::string& id)> pinnedTaskbar;
        std::function<void(const std::string& id)> launch;
        std::function<void(const std::string& id)> togglePinStart;
        std::function<void(const std::string& id)> togglePinTaskbar;
        std::function<void(const std::string& id, int where)> moveStart;  // 0 front, -1 left, 1 right
        std::function<void()> close;  // GlobalStates.searchOpen = false
        std::function<void()> lock, suspend, poweroff, reboot;
        std::string userName;
        std::string initialQuery;  // a prefix (clipboard, emojis)
    };

    StartMenuView(WaffleKit& kit, Env env);
    ~StartMenuView() override;

    void setScreenHeight(double height) { screenH_ = height; }
    void setQuery(const std::string& query);
    const std::string& query() const { return query_; }
    // The open animation runs backwards; done() once it has.
    void beginClose();
    bool closing() const { return closing_; }
    bool done(Clock::time_point now) const { return closing_ && !slide_.running(now); }

    PanelLayer layer() const override;
    void setSize(double width, double height) override;
    void draw(cairo_t* cr, Clock::time_point now) override;
    int timeoutMs(Clock::time_point now) const override;
    void pointerMotion(double x, double y) override;
    void pointerLeave() override;
    void press(double x, double y, uint32_t button) override;
    void release(double x, double y, uint32_t button) override;
    void scroll(double dx, double dy, double steps) override;
    bool key(uint32_t keysym, const std::string& utf8, KeyModifiers mods) override;
    void focusLost() override;
    void appendPollFds(std::vector<pollfd>& fds) const override;
    void dispatch(const std::vector<pollfd>& fds, size_t index, Clock::time_point now) override;

    // Tests.
    struct Entry {
        const LauncherResult* result = nullptr;
        std::string section;  // non-empty: a section header comes first
    };
    std::vector<Entry> entries() const;  // the result list's model
    int currentIndex() const { return current_; }
    double paneWidth() const { return 834; }
    double paneHeight() const;
    bool searching() const { return !query_.empty(); }

private:
    // One clickable thing, found again by hit testing the last layout.
    struct Target {
        enum class Kind { None, Pinned, CategoryApp, CategoryOpen, FolderApp, Chip, Result, Section, PreviewAction, User,
                          Power, MenuItem, FolderBackdrop };
        Kind kind = Kind::None;
        int index = -1;
        std::string id;
        Rect rect;
    };
    struct MenuItem {
        std::string icon;
        std::string text;
        std::function<void()> action;
    };
    Rect paneRect(Clock::time_point now) const;
    double pageHeight() const;
    void drawSearchBar(cairo_t* cr, const Rect& r);
    void drawStartPage(cairo_t* cr, const Rect& r);
    void drawSearchPage(cairo_t* cr, const Rect& r);
    void drawFolder(cairo_t* cr, const Rect& body);
    void drawMenu(cairo_t* cr);
    void drawAppButton(cairo_t* cr, const Rect& r, const StartApp& app, Target::Kind kind, int index);
    void drawResultIcon(cairo_t* cr, const LauncherResult& r, const Rect& box);
    double drawClipImage(cairo_t* cr, const ClipImage& image, bool blur, const Rect& box, bool centred);
    const StartApp* appById(const std::string& id) const;
    std::vector<const StartApp*> categoryApps(size_t category) const;
    const Target* targetAt(double x, double y) const;
    bool isHovered(const Target& t) const;
    bool isDown(const Target& t) const;
    void activate(const Target& t, uint32_t button);
    void openAppMenu(const std::string& id, const Rect& anchor, bool pinnedStart);
    void request(std::function<void()> action);  // run, then close the menu
    void typed(const std::string& text);
    void selectCategory(const std::string& prefix);
    std::vector<MenuItem> previewActions(const LauncherResult& r) const;

    WaffleKit& kit_;
    Effects fx_;  // this view's animations
    Env env_;
    std::unique_ptr<LauncherSearch> search_;
    std::string query_;
    int current_ = 0;
    double screenH_ = 1080;
    double width_ = 0, height_ = 0;
    Tween slide_;
    bool closing_ = false;
    bool inside_ = false;
    double px_ = -1, py_ = -1;
    double downX_ = -1, downY_ = -1;
    uint32_t downButton_ = 0;
    bool pressed_ = false;
    std::vector<Target> targets_;  // from the last draw, topmost last
    int folder_ = -1;              // the open category folder
    double folderScroll_ = 0;
    double resultScroll_ = 0;
    std::vector<MenuItem> menu_;   // the power menu or an app's menu
    Rect menuRect_;
    Rect menuAnchor_;
    bool menuDown_ = false;        // opens downwards (downDirection)
};

}  // namespace codenamemeep
