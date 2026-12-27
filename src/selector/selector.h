// WallpaperSelector.qml with WallpaperSelectorContent.qml,
// WallpaperDirectoryItem.qml and services/Wallpapers.qml: the panel under the
// bar with the quick folders, the address bar, a grid of pictures and the
// toolbar. It exists only while open; thumbnails are decoded by helper
// processes (services/wallpaper.h) for the cells on screen. Videos are not
// listed, as in the QML.
#pragma once

#include <cairo/cairo.h>

#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "bar/process.h"
#include "rightbar/panelui.h"
#include "services/wallpaper.h"
#include "ui/panelview.h"
#include "ui/textedit.h"

namespace codenamemeep {

struct WallpaperEntry {
    std::filesystem::path path;
    bool directory = false;
};

// The folder's subfolders and pictures, newest first. `query`: its words must
// appear in that order in a picture's name (folders always show).
std::vector<WallpaperEntry> listWallpapers(const std::filesystem::path& folder, const std::string& query = {});

class WallpaperSelectorView : public PanelView {
public:
    static constexpr int kColumns = 4;
    static constexpr size_t kDecoders = 4;
    static constexpr size_t kMaxThumbnails = 64;

    struct QuickDir {
        std::string icon;  // "": a separator
        std::string name;
        std::filesystem::path path;
    };
    struct Env {
        std::function<void()> close;
        std::function<void(const std::filesystem::path& file, bool dark)> apply;  // switchwall.sh --image
        // switchwall.sh's own file dialog; `always`: from now on.
        std::function<void(bool dark, bool always)> systemPicker;
        std::function<void(const std::filesystem::path& folder)> folderChanged;
        std::vector<QuickDir> quickDirs;
        std::string current;  // background.wallpaperPath
        bool dark = true;
        int marginTop = 0;
        double maxWidth = 1200;
        double maxHeight = 690;
        int scale = 1;
    };

    WallpaperSelectorView(const Theme& theme, const Translation& translation, Env env, std::filesystem::path folder);
    ~WallpaperSelectorView() override;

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
    void focusLost() override { env_.close(); }
    void appendPollFds(std::vector<pollfd>& fds) const override;
    void dispatch(const std::vector<pollfd>& fds, size_t index, Clock::time_point now) override;

    // Navigation. A file's path goes to its folder; anything else is ignored.
    void setFolder(const std::filesystem::path& path);
    void back();
    void forward();
    void up();
    const std::filesystem::path& folder() const { return folder_; }
    const std::vector<WallpaperEntry>& entries() const { return entries_; }
    const std::string& query() const { return search_.text(); }
    size_t current() const { return current_; }
    bool decoding() const { return !jobs_.empty(); }
    size_t thumbnails() const { return thumbs_.size(); }

private:
    struct Thumb {
        cairo_surface_t* surface = nullptr;  // null: it could not be read
        uint64_t used = 0;
    };
    struct Job {
        std::string path;
        int width = 0;
        int height = 0;
        std::unique_ptr<WallpaperDecoder> decoder;
    };

    void show(const std::filesystem::path& folder);
    void reload();
    void activate(size_t index);
    void random();
    void move(long delta);
    void paste();
    void startThumbnails();
    void dropThumbnails();
    double gridRows() const;

    void drawQuickDirs(const Rect& r);
    void drawAddressBar(const Rect& r);
    void drawGrid(const Rect& r);
    void drawCell(size_t index, const Rect& cell, const Rect& grid);
    void drawToolbar(const Rect& grid);
    void iconButton(FxKey id, const Rect& r, const char* icon, const std::string& tooltip, std::function<void()> click,
                    std::function<void()> alt = {});

    PanelUi ui_;
    Env env_;
    std::filesystem::path folder_;
    std::vector<std::filesystem::path> backStack_;
    std::vector<std::filesystem::path> forwardStack_;
    std::vector<WallpaperEntry> entries_;
    TextEdit search_;
    TextEdit address_;
    bool editingAddress_ = false;
    size_t current_ = 0;
    bool reveal_ = false;  // scroll the current cell into view on the next frame
    ScrollState scroll_;
    Rect gridRect_;
    double cellH_ = 1;
    double width_ = 0;
    double height_ = 0;

    std::map<std::string, Thumb> thumbs_;
    std::vector<Job> jobs_;
    std::vector<std::string> wanted_;  // on screen and not yet decoded
    int thumbW_ = 0;
    int thumbH_ = 0;
    uint64_t frame_ = 0;
    mutable size_t polled_ = 0;
    mutable bool polledPaste_ = false;  // a key press can start paste_ after the poll
    std::unique_ptr<ChildProcess> paste_;
};

}  // namespace codenamemeep
