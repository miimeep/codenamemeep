// MediaControls.qml and PlayerControl.qml: the popup under the bar's media
// widget. Exists only while the popup is open, with everything it needs (the
// covers, `cava`, downloads); destroying it frees all of that.
//
// No Wayland here: the owner gives it a surface of size() and pointer events.
#pragma once

#include <cairo/cairo.h>
#include <poll.h>

#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "bar/process.h"
#include "foundation/config.h"
#include "foundation/i18n.h"
#include "foundation/theme.h"
#include "media/coverart.h"
#include "services/mpris.h"
#include "ui/anim.h"
#include "ui/effects.h"
#include "ui/paint.h"

namespace codenamemeep {

// AdaptedMaterialScheme.qml
struct AdaptedScheme {
    Color layer0, layer1, onLayer0, subtext, primary, primaryHover, primaryActive, secondaryContainer,
        secondaryContainerHover, secondaryContainerActive, onPrimary, onSecondaryContainer;
    AdaptedScheme() = default;
    AdaptedScheme(const Theme& theme, const Color& color);
};

// StringUtils.friendlyTimeForSeconds
std::string friendlyTime(double seconds);

// WaveVisualizer.qml: cava's `;`-separated line, and the points it draws (a
// moving average over two neighbours on each side).
std::vector<double> parseVisualizerLine(const std::string& line);
std::vector<double> smoothVisualizer(const std::vector<double>& points);

// Where the PanelWindow goes: layer-shell anchors and margins.
struct MediaPlacement {
    bool top = true, bottom = false, left = true, right = false;
    double marginTop = 0, marginRight = 0, marginBottom = 0, marginLeft = 0;
};
MediaPlacement mediaPlacement(const SettingsStore& config, const Theme& theme, double screenW, double screenH);

// StyledText { animateChange: true; animationDistanceX: 6 }: slides out to
// the left while fading, swaps, slides in from the right.
class TextSwap {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr int kHalfMs = 150;
    void set(const std::string& text, Clock::time_point now);
    struct Frame {
        std::string text;
        double x = 0;
        double opacity = 1;
    };
    Frame frame(Clock::time_point now);
    bool running() const { return running_; }

private:
    std::string shown_;
    std::string target_;
    bool placed_ = false;
    bool running_ = false;
    bool swapped_ = false;
    Clock::time_point start_{};
};

struct MediaCardLayout {
    Rect background;  // the card without its shadow margin
    Rect art;
    Rect title;
    Rect artist;
    Rect time;
    Rect previous;
    Rect bar;  // progressBarContainer
    Rect next;
    Rect play;
};
// `sliderRow`: the row is as tall as a slider (36), else as its buttons (24).
MediaCardLayout mediaCardLayout(const Theme& theme, const TextMeasurer& measurer, double y, bool sliderRow);

class MediaControls {
public:
    using Clock = std::chrono::steady_clock;

    struct Env {
        const Theme& theme;
        const Config& config;
        const Translation& translation;
        Mpris& mpris;
        std::filesystem::path coverDir;  // downloaded covers
        std::filesystem::path cavaConfig;
    };

    explicit MediaControls(Env env);
    ~MediaControls();
    MediaControls(const MediaControls&) = delete;
    MediaControls& operator=(const MediaControls&) = delete;

    // The players' state or, at resources.updateInterval, their position.
    void update();
    void themeChanged();
    void setScale(int scale);

    TextSize size() const;
    void draw(cairo_t* cr, Clock::time_point now);
    // Something changed since the last draw, or is moving.
    bool needsDraw() const { return dirty_; }

    void pointerMotion(double x, double y);
    void pointerLeave();
    void press(double x, double y, uint32_t button);
    void release(double x, double y, uint32_t button);

    void appendPollFds(std::vector<pollfd>& fds);
    void dispatch(const std::vector<pollfd>& fds, size_t first);

    std::string summary() const;

    static constexpr size_t kMaxCoverFiles = 32;

private:
    enum class Part { None, Previous, Play, Next, Slider };
    struct Card {
        unsigned id = 0;
        MprisPlayer player;  // a copy, as of the last update()
        double position = 0;
        double length = 0;
        double value = 0;  // 0..1
        TextSwap title;
        TextSwap artist;
        bool sliderSeen = false;

        // The cover: `artUrl` as last handled, its file, and what is shown.
        bool artKnown = false;
        std::string artUrl;
        std::filesystem::path artFile;
        std::filesystem::path artTemp;
        std::unique_ptr<ChildProcess> download;
        std::unique_ptr<CoverArtDecoder> decoder;
        std::optional<CoverArt> art;
        std::optional<Color> quantized;  // kept until the next cover is known
        Tween artOpacity;
        Tween progress;  // StyledProgressBar's Behavior on value
        bool progressPlaced = false;

        // Shadow, background and blurred cover, redrawn only on a change.
        cairo_surface_t* base = nullptr;
        double baseOpacity = -1;

        AdaptedScheme scheme;
        ~Card();
        void dropBase();
    };

    Card* find(unsigned id);
    void setArtUrl(Card& card, const std::string& url);
    void decode(Card& card);
    void updateScheme(Card& card);
    MediaCardLayout layoutOf(size_t index) const;
    void drawBase(Card& card, double opacity);
    void drawCard(cairo_t* cr, size_t index, Clock::time_point now);
    void drawSlider(cairo_t* cr, Card& card, const Rect& box, Clock::time_point now);
    void drawProgress(cairo_t* cr, Card& card, const Rect& box, Clock::time_point now);
    void drawPlaceholder(cairo_t* cr);
    void drawVisualizer(cairo_t* cr, const Card& card, const Rect& box);
    void readVisualizer();
    Part partAt(double x, double y, size_t& index) const;
    void seekTo(unsigned id, double x);

    Env env_;
    TextMeasurer measurer_;
    std::vector<std::unique_ptr<Card>> cards_;
    unsigned nextId_ = 1;
    int scale_ = 1;
    bool dirty_ = true;
    Effects fx_;

    StreamProcess cava_;
    std::string cavaBuffer_;
    std::vector<double> points_;
    cairo_surface_t* wave_ = nullptr;  // the filled curve, A8
    bool waveDirty_ = false;

    bool inside_ = false;
    double x_ = -1;
    double y_ = -1;
    unsigned pressedId_ = 0;
    Part pressedPart_ = Part::None;
    double pressX_ = 0;
    double pressY_ = 0;

    struct Polled {
        unsigned id;
        bool decoder;
        size_t index;
    };
    std::vector<Polled> polled_;
};

}  // namespace codenamemeep
