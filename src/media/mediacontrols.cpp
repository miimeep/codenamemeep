#include "media/mediacontrols.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>

#include <linux/input-event-codes.h>
#include <unistd.h>

#include "bar/hyprland.h"

namespace codenamemeep {
namespace {

namespace fs = std::filesystem;

constexpr double kPi = 3.14159265358979323846;
constexpr double kPadding = 13;
constexpr double kSpacing = 15;
constexpr double kSideButton = 24;
constexpr double kPlayButton = 44;
constexpr double kRowSpacing = 5;
constexpr double kSliderRow = 36;  // the handle (24) and Slider's own padding (6 + 6)
constexpr double kHandleMargin = 4;
constexpr double kHandleHeight = 24;
constexpr double kTrack = 4;

enum FxKind : unsigned { kPlayColor = 1, kPlayIcon, kPlayRipple, kSideColor, kSideRipple, kSideIcon, kHandle, kDot, kTip };

double wallClockMs() {
    return static_cast<double>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                   std::chrono::system_clock::now().time_since_epoch()).count());
}

// MultiEffect { saturation: 0.2 }
Color saturated(const Color& c) {
    const double gray = 0.299 * c.r + 0.587 * c.g + 0.114 * c.b;
    const auto f = [gray](double v) { return clamp01(gray + (v - gray) * 1.2); };
    return {f(c.r), f(c.g), f(c.b), c.a};
}

// Qt rounds the font's ascent, Pango's hinted metrics round it up: at 15 and
// 17 px (not at 12) that puts the line 1 px lower than in the QML.
Rect qtLine(Rect box) {
    box.y -= 1;
    return box;
}

// WavyLine.qml from `x`, `width` wide, around `cy`.
void drawWave(cairo_t* cr, double x, double cy, double width, double fullLength, const Color& color) {
    const double phase = animationsEnabled() ? std::fmod(wallClockMs() / 400.0, 2 * kPi) : 0;
    cairo_new_path(cr);
    for (double at = kTrack / 2; at <= width - kTrack / 2; at += 1) {
        cairo_line_to(cr, x + at, cy + kTrack * 0.5 * std::sin(6 * 2 * kPi * at / fullLength + phase));
    }
    setColor(cr, color);
    cairo_set_line_width(cr, kTrack);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_stroke(cr);
}

// FNV-1a: a file name for a URL.
std::string coverFileName(const std::string& url) {
    uint64_t hash = 1469598103934665603ULL;
    for (const char c : url) hash = (hash ^ static_cast<unsigned char>(c)) * 1099511628211ULL;
    char name[24];
    std::snprintf(name, sizeof name, "%016llx", static_cast<unsigned long long>(hash));
    return name;
}

// Keeps the newest covers only.
void pruneCovers(const fs::path& dir, size_t keep) {
    std::error_code ec;
    std::vector<std::pair<fs::file_time_type, fs::path>> files;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        std::error_code ignored;
        files.emplace_back(entry.last_write_time(ignored), entry.path());
    }
    if (files.size() <= keep) return;
    std::sort(files.begin(), files.end());
    for (size_t i = 0; i + keep < files.size(); ++i) fs::remove(files[i].second, ec);
}

}  // namespace

AdaptedScheme::AdaptedScheme(const Theme& theme, const Color& color) {
    const bool dark = color.hslLightness() < 0.5;
    const auto c = [&theme](const char* name) { return theme.color(name); };
    const auto accent = [&color](const Color& from) { return Color::adaptToAccent(from, color); };
    layer0 = Color::mix(c("colLayer0"), color, dark && theme.m3colors.darkmode ? 0.6 : 0.5);
    layer1 = Color::mix(c("colLayer1"), color, 0.5);
    onLayer0 = Color::mix(c("colOnLayer0"), color, 0.5);
    subtext = Color::mix(c("colOnLayer1"), color, 0.5);
    primary = Color::mix(accent(c("colPrimary")), color, 0.5);
    primaryHover = Color::mix(accent(c("colPrimaryHover")), color, 0.3);
    primaryActive = Color::mix(accent(c("colPrimaryActive")), color, 0.3);
    secondaryContainer = Color::mix(theme.m3("m3secondaryContainer"), color, 0.15);
    secondaryContainerHover = Color::mix(c("colSecondaryContainerHover"), color, 0.3);
    secondaryContainerActive = Color::mix(c("colSecondaryContainerActive"), color, 0.5);
    onPrimary = Color::mix(accent(theme.m3("m3onPrimary")), color, 0.5);
    onSecondaryContainer = Color::mix(theme.m3("m3onSecondaryContainer"), color, 0.5);
}

std::string friendlyTime(double seconds) {
    if (!(seconds >= 0)) return "0:00";
    const long long total = static_cast<long long>(std::min(seconds, 1e12));
    const int h = static_cast<int>(total / 3600);
    const int m = static_cast<int>(total % 3600 / 60);
    const int s = static_cast<int>(total % 60);
    char text[40];
    if (h > 0) std::snprintf(text, sizeof text, "%d:%02d:%02d", h, m, s);
    else std::snprintf(text, sizeof text, "%d:%02d", m, s);
    return text;
}

std::vector<double> parseVisualizerLine(const std::string& line) {
    std::vector<double> points;
    size_t from = 0;
    while (from < line.size() && points.size() < 512) {
        const size_t to = std::min(line.find(';', from), line.size());
        const std::string part = line.substr(from, to - from);
        char* end = nullptr;
        const double value = std::strtod(part.c_str(), &end);
        if (end != part.c_str() && std::isfinite(value)) points.push_back(value);
        from = to + 1;
    }
    return points;
}

std::vector<double> smoothVisualizer(const std::vector<double>& points) {
    const int n = static_cast<int>(points.size());
    std::vector<double> out(points.size());
    for (int i = 0; i < n; ++i) {
        double sum = 0;
        for (int j = i - 2; j <= i + 2; ++j) sum += points[static_cast<size_t>(std::clamp(j, 0, n - 1))];
        out[static_cast<size_t>(i)] = sum / 5;
    }
    return out;
}

MediaPlacement mediaPlacement(const SettingsStore& config, const Theme& theme, double screenW, double screenH) {
    const bool bottom = config.getBool("bar.bottom", false);
    const bool vertical = config.getBool("bar.vertical", false);
    MediaPlacement p;
    p.top = !bottom || vertical;
    p.bottom = bottom && !vertical;
    p.left = !(vertical && bottom);
    p.right = vertical && bottom;
    const double bar = theme.sizes.barHeight;
    p.marginTop = vertical ? screenH / 2 - theme.sizes.mediaControlsHeight * 1.5 : bar;
    p.marginBottom = p.marginRight = bar;
    p.marginLeft = vertical ? bar : screenW / 2 - theme.sizes.osdWidth / 2 - theme.sizes.mediaControlsWidth;
    return p;
}

// ---------------------------------------------------------------- text

void TextSwap::set(const std::string& text, Clock::time_point now) {
    if (!placed_) {
        shown_ = target_ = text;
        placed_ = true;
        return;
    }
    if (text == target_) return;
    target_ = text;
    if (!animationsEnabled()) {
        shown_ = target_;
        running_ = false;
        return;
    }
    if (running_) return;  // alwaysRunToEnd
    running_ = true;
    swapped_ = false;
    start_ = now;
}

TextSwap::Frame TextSwap::frame(Clock::time_point now) {
    if (!running_) return {shown_, 0, 1};
    double t = std::chrono::duration<double, std::milli>(now - start_).count() / kHalfMs;
    if (t < 1) return {shown_, -6 * (1 - std::cos(t * kPi / 2)), std::cos(t * kPi / 2)};
    if (!swapped_) {
        swapped_ = true;
        shown_ = target_;
    }
    if (t >= 2) {
        running_ = false;
        if (shown_ != target_) {  // changed again on the way in
            running_ = true;
            swapped_ = false;
            start_ = now;
        }
        return {shown_, 0, 1};
    }
    const double in = std::sin((t - 1) * kPi / 2);
    return {shown_, 6 * (1 - in), in};
}

// ---------------------------------------------------------------- layout

MediaCardLayout mediaCardLayout(const Theme& theme, const TextMeasurer& measurer, double y, bool sliderRow) {
    const auto height = [&](double pixelSize) {
        return std::ceil(measurer.lineHeight(styledText(theme, "a", pixelSize)));
    };
    const double margin = theme.sizes.elevationMargin;
    MediaCardLayout l;
    l.background = {margin, y + margin, theme.sizes.mediaControlsWidth - margin * 2,
                    theme.sizes.mediaControlsHeight - margin * 2};
    const Rect inner{l.background.x + kPadding, l.background.y + kPadding, l.background.w - kPadding * 2,
                     l.background.h - kPadding * 2};
    l.art = {inner.x, inner.y, inner.h, inner.h};
    const double x = l.art.right() + kSpacing;
    const double w = inner.right() - x;
    l.title = {x, inner.y, w, height(theme.pixelSize.large)};
    l.artist = {x, l.title.bottom() + 2, w, height(theme.pixelSize.smaller)};
    const double rowH = sliderRow ? kSliderRow : kSideButton;
    const double rowY = inner.bottom() - rowH;
    const double timeH = height(theme.pixelSize.small);
    l.time = {x, rowY - 5 - timeH, w, timeH};
    l.previous = {x, rowY + (rowH - kSideButton) / 2, kSideButton, kSideButton};
    l.next = {inner.right() - kSideButton, l.previous.y, kSideButton, kSideButton};
    l.bar = {l.previous.right() + kRowSpacing, rowY, w - (kSideButton + kRowSpacing) * 2, rowH};
    l.play = {inner.right() - kPlayButton, rowY - 5 - kPlayButton, kPlayButton, kPlayButton};
    return l;
}

MediaCardLayout MediaControls::layoutOf(size_t index) const {
    const double step = env_.theme.sizes.mediaControlsHeight - env_.theme.sizes.elevationMargin;
    return mediaCardLayout(env_.theme, measurer_, static_cast<double>(index) * step, cards_[index]->sliderSeen);
}

namespace {

struct PlaceholderLayout {
    Rect box;
    Rect title;
    Rect text;
    TextSize window;
};

const char* kPlaceholderText =
    "Make sure your player has MPRIS support\nor try turning off duplicate player filtering";

PlaceholderLayout placeholderLayout(const Theme& theme, const Translation& tr, const TextMeasurer& measurer) {
    const TextStyle large = styledText(theme, "a", theme.pixelSize.large);
    const TextStyle small = styledText(theme, "a", theme.pixelSize.small);
    const std::string text = tr.tr(kPlaceholderText);
    double width = measurer.naturalWidth(tr.tr("No active player"), large);
    int lines = 0;
    for (size_t from = 0; from <= text.size();) {
        const size_t to = std::min(text.find('\n', from), text.size());
        width = std::max(width, measurer.naturalWidth(text.substr(from, to - from), small));
        ++lines;
        from = to + 1;
    }
    width = std::ceil(width);
    const double titleH = std::ceil(measurer.lineHeight(large));
    const double textH = std::ceil(measurer.lineHeight(small) * lines);
    const double margin = theme.sizes.elevationMargin;
    PlaceholderLayout l;
    l.box = {theme.sizes.hyprlandGapsOut + margin / 2, margin / 2, width + 40, titleH + 5 + textH + 40};
    l.title = {l.box.x + 20, l.box.y + 20, width, titleH};
    l.text = {l.title.x, l.title.bottom() + 5, width, textH};
    l.window = {theme.sizes.mediaControlsWidth, l.box.h + margin};
    return l;
}

}  // namespace

TextSize MediaControls::size() const {
    const auto& sizes = env_.theme.sizes;
    if (cards_.empty()) {
        const TextSize window = placeholderLayout(env_.theme, env_.translation, measurer_).window;
        return {window.width, std::ceil(window.height)};
    }
    const auto n = static_cast<double>(cards_.size());
    return {sizes.mediaControlsWidth, n * sizes.mediaControlsHeight - (n - 1) * sizes.elevationMargin};
}

// ---------------------------------------------------------------- state

MediaControls::Card::~Card() {
    dropBase();
    if (!artTemp.empty()) {
        download.reset();
        std::error_code ec;
        fs::remove(artTemp, ec);
    }
}

void MediaControls::Card::dropBase() {
    if (base) cairo_surface_destroy(base);
    base = nullptr;
}

MediaControls::MediaControls(Env env) : env_(std::move(env)) {
    if (commandExists("cava")) cava_.start({"cava", "-p", env_.cavaConfig.string()});
    update();
}

MediaControls::~MediaControls() {
    if (wave_) cairo_surface_destroy(wave_);
}

MediaControls::Card* MediaControls::find(unsigned id) {
    for (auto& card : cards_) {
        if (card->id == id) return card.get();
    }
    return nullptr;
}

void MediaControls::update() {
    const auto now = Clock::now();
    const auto players =
        mergeSamePlayers(env_.mpris.players(env_.config.getBool("media.filterDuplicatePlayers", true)), now);
    // ScriptModel: a player keeps its card while it is listed.
    std::vector<std::unique_ptr<Card>> cards;
    for (const MprisPlayer* player : players) {
        const auto it = std::find_if(cards_.begin(), cards_.end(),
                                     [&](const auto& c) { return c && c->player.name == player->name; });
        std::unique_ptr<Card> card;
        if (it != cards_.end()) {
            card = std::move(*it);
        } else {
            card = std::make_unique<Card>();
            card->id = nextId_++;
        }
        card->player = *player;
        card->position = player->positionSeconds(now);
        card->length = player->lengthSeconds(now);
        const double value = card->position / card->length;
        card->value = std::isfinite(value) ? clamp01(value) : 0;
        card->sliderSeen = card->sliderSeen || player->canSeek();
        const std::string title = cleanMusicTitle(player->title);
        card->title.set(title.empty() ? "Untitled" : title, now);
        card->artist.set(player->artist, now);
        if (!card->artKnown || card->artUrl != player->artUrl) setArtUrl(*card, player->artUrl);
        cards.push_back(std::move(card));
    }
    cards_ = std::move(cards);
    if (pressedId_ && !find(pressedId_)) pressedId_ = 0;
    dirty_ = true;
}

void MediaControls::updateScheme(Card& card) {
    const Theme& theme = env_.theme;
    const Color accent = card.artUrl.empty()
        ? theme.m3("m3secondaryContainer")
        : Color::mix(card.quantized.value_or(theme.color("colPrimary")), theme.color("colPrimaryContainer"), 0.8);
    card.scheme = AdaptedScheme(theme, accent);
    card.dropBase();
}

void MediaControls::themeChanged() {
    for (auto& card : cards_) updateScheme(*card);
    dirty_ = true;
}

void MediaControls::setScale(int scale) {
    if (scale == scale_) return;
    scale_ = scale;
    for (auto& card : cards_) {
        card->dropBase();
        if (!card->artFile.empty() && !card->download) decode(*card);  // a thumbnail of the new size
    }
    dirty_ = true;
}

void MediaControls::setArtUrl(Card& card, const std::string& url) {
    card.artKnown = true;
    card.artUrl = url;
    card.decoder.reset();
    card.download.reset();
    std::error_code ec;
    if (!card.artTemp.empty()) fs::remove(card.artTemp, ec);
    card.artTemp.clear();
    card.artFile.clear();
    card.art.reset();  // Image { source: "" }
    card.artOpacity.animateTo(0, env_.theme.animation.elementMoveEnter, Clock::now());
    updateScheme(card);
    if (url.starts_with("file://")) {
        card.artFile = localPathFromUrl(url);
        decode(card);
    } else if (url.starts_with("http://") || url.starts_with("https://")) {
        card.artFile = env_.coverDir / coverFileName(url);
        if (fs::exists(card.artFile, ec)) {
            decode(card);
            return;
        }
        fs::create_directories(env_.coverDir, ec);
        card.artTemp = card.artFile;
        card.artTemp += ".part" + std::to_string(card.id);
        card.download = std::make_unique<ChildProcess>();
        const bool started = card.download->start(
            {"curl", "-4", "-fsSL", "--proto", "=http,https", "--max-time", "60", "--max-filesize", "33554432", "-o",
             card.artTemp.string(), "--", url});
        if (!started) card.download.reset();
    }
}

void MediaControls::decode(Card& card) {
    const int size = static_cast<int>(std::lround(mediaCardLayout(env_.theme, measurer_, 0, false).art.h)) * scale_;
    card.decoder = std::make_unique<CoverArtDecoder>();
    if (!card.decoder->start(card.artFile.string(), size)) card.decoder.reset();
}

// ---------------------------------------------------------------- fds

void MediaControls::appendPollFds(std::vector<pollfd>& fds) {
    polled_.clear();
    fds.push_back({cava_.fd(), POLLIN, 0});
    for (const auto& card : cards_) {
        if (card->download) {
            polled_.push_back({card->id, false, fds.size()});
            card->download->appendPollFds(fds);
        }
        if (card->decoder) {
            polled_.push_back({card->id, true, fds.size()});
            card->decoder->appendPollFds(fds);
        }
    }
}

void MediaControls::dispatch(const std::vector<pollfd>& fds, size_t first) {
    if (cava_.fd() >= 0 && fds[first].fd == cava_.fd() && (fds[first].revents & (POLLIN | POLLHUP | POLLERR))) {
        readVisualizer();
    }
    const std::vector<Polled> polled = std::move(polled_);
    polled_.clear();
    for (const Polled& p : polled) {
        Card* card = find(p.id);
        if (!card) continue;
        size_t index = p.index;
        if (!p.decoder) {
            if (!card->download || !card->download->dispatch(fds, index)) continue;
            const bool ok = card->download->exitCode() == 0;
            card->download.reset();
            std::error_code ec;
            if (ok) fs::rename(card->artTemp, card->artFile, ec);
            else fs::remove(card->artTemp, ec);
            card->artTemp.clear();
            if (!ok || ec) continue;
            pruneCovers(env_.coverDir, kMaxCoverFiles);
            decode(*card);
        } else if (card->decoder && card->decoder->dispatch(fds, index)) {
            if (card->decoder->result()) {
                card->art = std::move(card->decoder->result());
                if (card->art->average) card->quantized = card->art->average;
                card->artOpacity.animateTo(1, env_.theme.animation.elementMoveEnter, Clock::now());
                updateScheme(*card);
            }
            card->decoder.reset();
            dirty_ = true;
        }
    }
}

void MediaControls::readVisualizer() {
    if (!cava_.readAvailable(cavaBuffer_)) {
        cavaBuffer_.clear();
        cava_.stop();
        points_.clear();
    }
    if (cavaBuffer_.size() > 65536) cavaBuffer_.clear();
    const std::vector<std::string> lines = takeEventLines(cavaBuffer_);
    if (lines.empty()) return;
    std::vector<double> points = parseVisualizerLine(lines.back());
    if (points == points_) return;
    points_ = std::move(points);
    waveDirty_ = true;
    if (std::any_of(cards_.begin(), cards_.end(), [](const auto& c) { return c->player.isPlaying(); })) dirty_ = true;
}

// ---------------------------------------------------------------- pointer

MediaControls::Part MediaControls::partAt(double x, double y, size_t& index) const {
    for (size_t i = cards_.size(); i-- > 0;) {
        const MediaCardLayout l = layoutOf(i);
        if (!l.background.contains(x, y)) continue;
        index = i;
        if (l.previous.contains(x, y)) return Part::Previous;
        if (l.next.contains(x, y)) return Part::Next;
        if (l.play.contains(x, y)) return Part::Play;
        if (cards_[i]->player.canSeek() && l.bar.contains(x, y)) return Part::Slider;
        return Part::None;
    }
    return Part::None;
}

void MediaControls::pointerMotion(double x, double y) {
    const bool moved = !inside_ || x != x_;  // a press comes with a motion to the same place
    inside_ = true;
    x_ = x;
    y_ = y;
    dirty_ = true;
    if (moved && pressedPart_ == Part::Slider && pressedId_) seekTo(pressedId_, x);
}

void MediaControls::pointerLeave() {
    inside_ = false;
    pressedId_ = 0;
    pressedPart_ = Part::None;
    x_ = y_ = -1;
    dirty_ = true;
}

void MediaControls::press(double x, double y, uint32_t button) {
    if (button != BTN_LEFT) return;
    size_t index = 0;
    pressedPart_ = partAt(x, y, index);
    if (pressedPart_ == Part::None) return;
    pressedId_ = cards_[index]->id;
    pressX_ = x;
    pressY_ = y;
    dirty_ = true;
    // RippleButton.downAction: on press. The player's reply can change cards_.
    const std::string name = cards_[index]->player.name;
    if (pressedPart_ == Part::Previous) env_.mpris.previous(name);
    else if (pressedPart_ == Part::Next) env_.mpris.next(name);
    else if (pressedPart_ == Part::Play) env_.mpris.togglePlaying(name);
    else seekTo(pressedId_, x);
}

void MediaControls::release(double x, double, uint32_t button) {
    if (button != BTN_LEFT) return;
    if (pressedPart_ == Part::Slider && pressedId_) seekTo(pressedId_, x);
    pressedId_ = 0;
    pressedPart_ = Part::None;
    dirty_ = true;
}

// QQuickSlider::positionAt, then onMoved (only when the position changed).
void MediaControls::seekTo(unsigned id, double x) {
    for (size_t i = 0; i < cards_.size(); ++i) {
        Card& card = *cards_[i];
        if (card.id != id) continue;
        const Rect box = layoutOf(i).bar;
        const double handle = 3;
        const double value = clamp01((x - box.x - kHandleMargin - handle / 2) / (box.w - kHandleMargin * 2 - handle));
        if (std::abs(value - card.value) < 1e-9) return;
        card.value = value;
        const std::string name = card.player.name;
        env_.mpris.setPosition(name, value * card.length);  // comes back through update()
        return;
    }
}

// ---------------------------------------------------------------- drawing

void MediaControls::drawBase(Card& card, double opacity) {
    if (card.base && card.baseOpacity == opacity) return;
    const Theme& theme = env_.theme;
    const int w = static_cast<int>(theme.sizes.mediaControlsWidth);
    const int h = static_cast<int>(theme.sizes.mediaControlsHeight);
    if (!card.base) card.base = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w * scale_, h * scale_);
    card.baseOpacity = opacity;
    cairo_t* cr = cairo_create(card.base);
    cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    cairo_scale(cr, scale_, scale_);
    const double margin = theme.sizes.elevationMargin;
    const Rect box{margin, margin, w - margin * 2, h - margin * 2};
    const double radius = theme.rounding.screenRounding - theme.sizes.hyprlandGapsOut + 1;
    drawShadow(cr, box, radius, theme.color("colShadow"), margin * 0.9);
    Color background = card.scheme.layer0;
    background.a = 1;
    fillRounded(cr, box, radius, background);
    if (card.art && opacity > 0) {
        cairo_surface_t* glow = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, kGlowWidth, kGlowHeight);
        cairo_surface_flush(glow);
        uint8_t* pixels = cairo_image_surface_get_data(glow);
        const int stride = cairo_image_surface_get_stride(glow);
        const Color& over = card.scheme.layer0;
        const double alpha = over.a;  // of colLayer0 itself, with transparency on
        const double tint[4] = {over.b * alpha, over.g * alpha, over.r * alpha, alpha};
        for (int y = 0; y < kGlowHeight; ++y) {
            for (int x = 0; x < kGlowWidth; ++x) {
                const auto i = static_cast<size_t>(y * kGlowWidth + x);
                double v[4];
                for (size_t c = 0; c < 4; ++c) v[c] = card.art->glow[i * 4 + c] + tint[c] * card.art->scrim[i];
                const double gray = 0.114 * v[0] + 0.587 * v[1] + 0.299 * v[2];
                uint8_t* out = pixels + y * stride + x * 4;
                const double a = std::min(v[3], 255.0);
                for (size_t c = 0; c < 3; ++c) {
                    out[c] = static_cast<uint8_t>(std::clamp(gray + (v[c] - gray) * 1.2 + 0.5, 0.0, a));
                }
                out[3] = static_cast<uint8_t>(a + 0.5 > 255 ? 255 : a + 0.5);
            }
        }
        cairo_surface_mark_dirty(glow);
        cairo_save(cr);
        roundedRect(cr, box, radius);
        cairo_clip(cr);
        cairo_translate(cr, box.x, box.y);
        cairo_scale(cr, kGlowScale, kGlowScale);
        cairo_set_source_surface(cr, glow, 0, 0);
        cairo_pattern_set_extend(cairo_get_source(cr), CAIRO_EXTEND_PAD);
        cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BILINEAR);
        cairo_paint_with_alpha(cr, opacity);
        cairo_restore(cr);
        cairo_surface_destroy(glow);
    }
    cairo_destroy(cr);
    cairo_surface_flush(card.base);
}

void MediaControls::drawVisualizer(cairo_t* cr, const Card& card, const Rect& box) {
    if (!card.player.isPlaying() || points_.size() < 2) return;  // `live`: flat
    // Clipped to the card and at its size, so a frame only has to blend it.
    const double radius = env_.theme.rounding.screenRounding - env_.theme.sizes.hyprlandGapsOut + 1;
    if (!wave_ || waveDirty_) {
        waveDirty_ = false;
        if (!wave_) wave_ = cairo_image_surface_create(CAIRO_FORMAT_A8, kCardWidth, kCardHeight);
        cairo_t* w = cairo_create(wave_);
        cairo_set_operator(w, CAIRO_OPERATOR_CLEAR);
        cairo_paint(w);
        cairo_set_operator(w, CAIRO_OPERATOR_OVER);
        roundedRect(w, {0, 0, kCardWidth, kCardHeight}, radius);
        cairo_clip(w);
        const std::vector<double> smooth = smoothVisualizer(points_);
        cairo_move_to(w, 0, kCardHeight);
        for (size_t i = 0; i < smooth.size(); ++i) {
            cairo_line_to(w, static_cast<double>(i) * kCardWidth / static_cast<double>(smooth.size() - 1),
                          kCardHeight - smooth[i] / 1000 * kCardHeight);
        }
        cairo_line_to(w, kCardWidth, kCardHeight);
        cairo_close_path(w);
        cairo_fill(w);
        cairo_destroy(w);
        cairo_surface_flush(wave_);
    }
    Color color = saturated(card.scheme.primary);
    color.a = 0.15;
    setColor(cr, color);
    cairo_mask_surface(cr, wave_, box.x, box.y);
}

void MediaControls::drawSlider(cairo_t* cr, Card& card, const Rect& box, Clock::time_point) {
    const Theme& theme = env_.theme;
    const AnimationSpec& fast = theme.animation.elementMoveFast;
    const bool pressed = pressedId_ == card.id && pressedPart_ == Part::Slider;
    const double handle = fx_.value(fxKey(kHandle, card.id), 3, pressed ? 1.5 : 3, fast);
    const double travel = box.w - kHandleMargin * 2;
    const double at = card.value * travel;
    const double cy = box.cy();
    drawWave(cr, box.x, cy, at - handle / 2, box.w, card.scheme.primary);
    const Rect rest{box.x + at + kHandleMargin * 2 + handle / 2, cy - kTrack / 2,
                    travel - at - handle / 2, kTrack};
    fillRounded(cr, rest, 2, card.scheme.secondaryContainer);
    const Color dot = fx_.color(fxKey(kDot, card.id),
                                theme.m3(1 > card.value ? "m3onSecondaryContainer" : "m3onPrimary"), fast);
    fillRounded(cr, {box.x + kHandleMargin + travel - 1.5, cy - 1.5, 3, 3}, 1.5, dot);
    fillRounded(cr, {box.x + kHandleMargin + at - handle / 2, cy - kHandleHeight / 2, handle, kHandleHeight},
                handle / 2, card.scheme.primary);
}

void MediaControls::drawProgress(cairo_t* cr, Card& card, const Rect& box, Clock::time_point now) {
    if (!card.progressPlaced) card.progress.jump(card.value);
    card.progressPlaced = true;
    card.progress.animateTo(card.value, env_.theme.animation.elementMoveEnter, now);
    const double value = card.progress.value(now);
    const double cy = box.cy();
    if (card.player.isPlaying()) drawWave(cr, box.x, cy, box.w * value, box.w, card.scheme.primary);
    else fillRounded(cr, {box.x, cy - kTrack / 2, box.w * value, kTrack}, kTrack / 2, card.scheme.primary);
    const double rest = (1 - value) * box.w - kTrack;
    fillRounded(cr, {box.right() - rest, cy - kTrack / 2, rest, kTrack}, kTrack / 2, card.scheme.secondaryContainer);
    fillRounded(cr, {box.right() - kTrack, cy - kTrack / 2, kTrack, kTrack}, kTrack / 2, card.scheme.primary);
}

void MediaControls::drawCard(cairo_t* cr, size_t index, Clock::time_point now) {
    Card& card = *cards_[index];
    const Theme& theme = env_.theme;
    const AdaptedScheme& scheme = card.scheme;
    const AnimationSpec& fast = theme.animation.elementMoveFast;
    const MediaCardLayout l = layoutOf(index);
    const double opacity = card.artOpacity.value(now);

    drawBase(card, card.art ? opacity : 0);
    cairo_save(cr);
    cairo_translate(cr, 0, l.background.y - theme.sizes.elevationMargin);
    cairo_scale(cr, 1.0 / scale_, 1.0 / scale_);
    cairo_set_source_surface(cr, card.base, 0, 0);
    cairo_paint(cr);
    cairo_restore(cr);
    drawVisualizer(cr, card, l.background);

    fillRounded(cr, l.art, theme.rounding.verysmall, Color::transparentize(scheme.layer1, 0.5));
    if (card.art && opacity > 0) {
        const int size = card.art->thumbSize;
        cairo_surface_t* thumb = cairo_image_surface_create_for_data(card.art->thumb.data(), CAIRO_FORMAT_ARGB32, size,
                                                                     size, size * 4);
        cairo_save(cr);
        roundedRect(cr, l.art, theme.rounding.verysmall);
        cairo_clip(cr);
        cairo_translate(cr, l.art.x, l.art.y);
        cairo_scale(cr, l.art.w / size, l.art.h / size);
        cairo_set_source_surface(cr, thumb, 0, 0);
        cairo_paint_with_alpha(cr, opacity);
        cairo_restore(cr);
        cairo_surface_destroy(thumb);
    }

    const auto swapText = [&](TextSwap& swap, const Rect& box, double pixelSize, const Color& color) {
        const TextSwap::Frame f = swap.frame(now);
        if (f.opacity <= 0) return;
        drawText(cr, f.text, styledText(theme, f.text, pixelSize), {box.x + f.x, box.y, box.w, box.h},
                 withAlpha(color, f.opacity), HAlign::Left, true);
    };
    swapText(card.title, qtLine(l.title), theme.pixelSize.large, scheme.onLayer0);
    swapText(card.artist, l.artist, theme.pixelSize.smaller, scheme.subtext);
    const std::string time = friendlyTime(card.position) + " / " + friendlyTime(card.length);
    drawText(cr, time, styledText(theme, time, theme.pixelSize.small), qtLine(l.time), scheme.subtext, HAlign::Left, false);

    const TextStyle icon = materialSymbol(theme, theme.pixelSize.huge, 1);
    const auto pressed = [&](Part part) { return pressedId_ == card.id && pressedPart_ == part; };
    const auto hovered = [&](const Rect& r) { return inside_ && r.contains(x_, y_); };
    const auto sideButton = [&](const Rect& r, Part part, size_t side, const char* name) {
        const Color target = hovered(r) ? scheme.secondaryContainerHover
                                        : Color::transparentize(scheme.secondaryContainer, 1);
        fillRounded(cr, r, theme.rounding.small, fx_.color(fxKey(kSideColor, card.id, side), target, fast));
        fx_.ripple(cr, fxKey(kSideRipple, card.id, side), r, theme.rounding.small, scheme.secondaryContainerActive,
                   pressed(part), pressX_, pressY_, theme);
        drawText(cr, name, icon, r, fx_.color(fxKey(kSideIcon, card.id, side), scheme.onSecondaryContainer, fast),
                 HAlign::Center, false);
    };
    sideButton(l.previous, Part::Previous, 0, "skip_previous");
    sideButton(l.next, Part::Next, 1, "skip_next");
    if (card.player.canSeek()) {
        drawSlider(cr, card, l.bar, now);
        card.progressPlaced = false;
    } else {
        drawProgress(cr, card, l.bar, now);
    }

    const bool playing = card.player.isPlaying();
    const bool over = hovered(l.play);
    const double radius = playing ? theme.rounding.normal : l.play.w / 2;
    const Color play = playing ? (over ? scheme.primaryHover : scheme.primary)
                               : (over ? scheme.secondaryContainerHover : scheme.secondaryContainer);
    fillRounded(cr, l.play, radius, fx_.color(fxKey(kPlayColor, card.id), play, fast));
    fx_.ripple(cr, fxKey(kPlayRipple, card.id), l.play, radius,
               playing ? scheme.primaryActive : scheme.secondaryContainerActive, pressed(Part::Play), pressX_, pressY_,
               theme);
    drawText(cr, playing ? "pause" : "play_arrow", icon, l.play,
             fx_.color(fxKey(kPlayIcon, card.id), playing ? scheme.onPrimary : scheme.onSecondaryContainer, fast),
             HAlign::Center, false);

    // StyledToolTip on the handle while it is held.
    if (pressed(Part::Slider)) {
        const double shown = fx_.value(fxKey(kTip, card.id), 0, 1, fast);
        const std::string text = std::to_string(std::lround(card.value * 100)) + "%";
        const TextStyle style{theme.fontFamily.numbers, static_cast<double>(theme.pixelSize.smaller),
                              theme.variableAxes.numbers};
        const double w = std::ceil(measurer_.naturalWidth(text, style)) + 20;
        const double h = std::ceil(measurer_.lineHeight(style)) + 10;
        const double handleX = l.bar.x + kHandleMargin + card.value * (l.bar.w - kHandleMargin * 2);
        // The ToolTip's own padding is around the content's; 3 px above the handle.
        const double bottom = l.bar.cy() - kHandleHeight / 2 - 3 - 5;
        const double cx = std::clamp(handleX, 16 + w / 2, theme.sizes.mediaControlsWidth - 16 - w / 2);
        const Rect box{cx - w * shown / 2, bottom - h * shown, w * shown, h * shown};
        cairo_save(cr);
        cairo_rectangle(cr, box.x, box.y, box.w, box.h);
        cairo_clip(cr);
        fillRounded(cr, box, theme.rounding.verysmall, withAlpha(theme.color("colTooltip"), shown));
        drawText(cr, text, style, {cx - w / 2, box.cy() - h / 2, w, h},
                 withAlpha(theme.color("colOnTooltip"), shown), HAlign::Center, false);
        cairo_restore(cr);
    }
}

void MediaControls::drawPlaceholder(cairo_t* cr) {
    const Theme& theme = env_.theme;
    const PlaceholderLayout l = placeholderLayout(theme, env_.translation, measurer_);
    const double radius = theme.rounding.screenRounding - theme.sizes.hyprlandGapsOut + 1;
    drawShadow(cr, l.box, radius, theme.color("colShadow"), theme.sizes.elevationMargin * 0.9);
    fillRounded(cr, l.box, radius, theme.color("colLayer0"));
    const std::string title = env_.translation.tr("No active player");
    drawText(cr, title, styledText(theme, title, theme.pixelSize.large), qtLine(l.title), theme.m3("m3onBackground"),
             HAlign::Left, false);
    const std::string text = env_.translation.tr(kPlaceholderText);
    const TextStyle style = styledText(theme, "a", theme.pixelSize.small);
    const double lineH = measurer_.lineHeight(style);
    double y = l.text.y;
    for (size_t from = 0; from <= text.size(); y += lineH) {
        const size_t to = std::min(text.find('\n', from), text.size());
        drawText(cr, text.substr(from, to - from), style, qtLine({l.text.x, y, l.text.w, lineH}), theme.color("colSubtext"),
                 HAlign::Left, false);
        from = to + 1;
    }
}

void MediaControls::draw(cairo_t* cr, Clock::time_point now) {
    cairo_save(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
    cairo_paint(cr);
    cairo_restore(cr);
    fx_.begin(now);
    dirty_ = false;
    if (cards_.empty()) drawPlaceholder(cr);
    for (size_t i = 0; i < cards_.size(); ++i) {
        drawCard(cr, i, now);
        const Card& card = *cards_[i];
        // The slider's wave never rests (as in the QML); the progress bar's
        // is there only while playing.
        const bool wave = animationsEnabled() && (card.player.canSeek() ? card.value > 0 : card.player.isPlaying());
        dirty_ = dirty_ || wave || card.title.running() || card.artist.running() || card.artOpacity.running(now)
              || (!card.player.canSeek() && card.progress.running(now));
    }
    fx_.end();
    dirty_ = dirty_ || fx_.running();
}

std::string MediaControls::summary() const {
    std::string out = "cards=" + std::to_string(cards_.size()) + "\nvisualizer=" + (cava_.running() ? "running" : "off")
                    + " points=" + std::to_string(points_.size()) + "\n";
    for (const auto& card : cards_) {
        out += card->player.name + " value=" + std::to_string(card->value) + " seek="
             + (card->player.canSeek() ? "1" : "0") + " cover="
             + (card->art ? "shown" : card->download ? "downloading" : card->decoder ? "decoding" : "none") + "\n";
    }
    return out;
}

}  // namespace codenamemeep
