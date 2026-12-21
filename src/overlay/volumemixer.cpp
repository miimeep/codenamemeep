#include "overlay/volumemixer.h"

#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <filesystem>

#include <nlohmann/json.hpp>

#include "bar/process.h"
#include "foundation/i18n.h"
#include "sidebar/converter.h"
#include "sidebar/convwidgets.h"
#include "ui/shapes.h"

namespace codenamemeep {

namespace {

enum MixerFx : unsigned { kFxCombo, kFxPopupItem };  // a: item

using nlohmann::json;

constexpr double kPadding = 6;        // OverlayBackground padding
constexpr double kSpacing = 8;        // ColumnLayout spacing
constexpr double kPagePadding = 12;   // PaddedVolumeDialogContent
constexpr double kDialogSpacing = 16; // VolumeDialogContent
constexpr double kComboHeight = 40;
constexpr double kComboBottomMargin = 6;
constexpr double kListTopMargin = 14;     // ListView topMargin
constexpr double kListBottomMargin = 12;
constexpr double kListSideMargin = 20;
constexpr double kEntrySpacing = 4;
constexpr double kIconSize = 36;
constexpr double kRowSpacing = 6;
constexpr double kSliderHeight = 45;   // StyledSlider (Basic style)
constexpr double kSliderTrack = 18;    // Configuration.S
constexpr double kPopupItemHeight = 40;
constexpr double kWheelStep = 875.0 * 875.0 / (2 * 1500.0);  // Flickable wheel flick (maximumFlickVelocity 3500)

std::string jsonString(const json& j, const char* key) {
    auto it = j.find(key);
    return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
}

double meanVolume(const json& entry) {
    auto it = entry.find("volume");
    if (it == entry.end() || !it->is_object() || it->empty()) return 0;
    double sum = 0;
    int n = 0;
    for (const auto& [channel, v] : it->items()) {
        if (!v.is_object() || !v.contains("value") || !v["value"].is_number()) continue;
        sum += v["value"].get<double>() / 65536.0;
        ++n;
    }
    return n ? sum / n : 0;
}

MixerStream parseStream(const json& entry) {
    MixerStream s;
    s.index = entry.value("index", 0u);
    s.muted = entry.value("mute", false);
    s.volume = meanVolume(entry);
    const json props = entry.contains("properties") && entry["properties"].is_object() ? entry["properties"] : json::object();
    s.iconName = jsonString(props, "application.icon-name");
    s.nodeName = jsonString(props, "node.name");
    // application.name || description || name
    s.displayName = jsonString(props, "application.name");
    if (s.displayName.empty()) s.displayName = jsonString(props, "node.description");
    if (s.displayName.empty()) s.displayName = s.nodeName;
    if (props.contains("media.name") && props["media.name"].is_string()) s.mediaName = props["media.name"].get<std::string>();
    return s;
}

MixerDevice parseDevice(const json& entry) {
    MixerDevice d;
    d.name = jsonString(entry, "name");
    const json props = entry.contains("properties") && entry["properties"].is_object() ? entry["properties"] : json::object();
    // nickname || description || "Unknown"
    d.friendly = jsonString(props, "node.nick");
    if (d.friendly.empty()) d.friendly = jsonString(entry, "description");
    if (d.friendly.empty()) d.friendly = "Unknown";
    return d;
}

}  // namespace

int MixerData::currentDevice(int page) const {
    const auto& list = devices[page];
    for (size_t i = 0; i < list.size(); ++i) {
        if (list[i].name == defaults[page]) return static_cast<int>(i);
    }
    return -1;
}

MixerData parseMixerData(const std::string& list, const std::string& info) {
    MixerData data;
    const json l = json::parse(list, nullptr, false);
    if (l.is_object()) {
        const auto each = [&l](const char* key, auto&& fn) {
            auto it = l.find(key);
            if (it == l.end() || !it->is_array()) return;
            for (const json& e : *it) {
                if (e.is_object()) fn(e);
            }
        };
        each("sink_inputs", [&](const json& e) { data.streams[0].push_back(parseStream(e)); });
        each("source_outputs", [&](const json& e) { data.streams[1].push_back(parseStream(e)); });
        each("sinks", [&](const json& e) { data.devices[0].push_back(parseDevice(e)); });
        each("sources", [&](const json& e) {
            const json props = e.contains("properties") && e["properties"].is_object() ? e["properties"] : json::object();
            if (jsonString(props, "device.class") == "monitor") return;
            data.devices[1].push_back(parseDevice(e));
        });
    }
    const json i = json::parse(info, nullptr, false);
    if (i.is_object()) {
        data.defaults[0] = jsonString(i, "default_sink_name");
        data.defaults[1] = jsonString(i, "default_source_name");
    }
    return data;
}

std::string mixerEntryText(const MixerStream& stream) {
    return stream.mediaName ? stream.displayName + " \u2022 " + *stream.mediaName : stream.displayName;
}

// ------------------------------------------------------------------ widget

VolumeMixerWidget::VolumeMixerWidget(OverlayEnv& env, OverlayHost& host) : OverlayWidget(env, host, "volumeMixer") {
    refresh();
}

VolumeMixerWidget::~VolumeMixerWidget() {
    for (auto& [key, surface] : iconSurfaces_) {
        if (surface) cairo_surface_destroy(surface);
    }
}

std::string VolumeMixerWidget::tr(const char* text) const {
    return env_.translation ? env_.translation->tr(text) : std::string(text);
}

std::vector<SecondaryTab> VolumeMixerWidget::tabs() const {
    return {{"media_output", tr("Output")}, {"mic", tr("Input")}};
}

int VolumeMixerWidget::tabIndex() const {
    const double index = persistentNumber("tabIndex", 0);
    return std::isfinite(index) && index >= 1 ? 1 : 0;
}

void VolumeMixerWidget::setTabIndex(int index) {
    if (index == tabIndex()) return;
    setPersistent("tabIndex", index);
    popupOpen_ = false;
    scroll_ = 0;
    requestRedraw();
}

void VolumeMixerWidget::refresh() {
    if (env_.testSpawn) return;  // tests feed setData()
    if (!commandExists("pactl")) return;
    setData(parseMixerData(runCapture({"pactl", "-f", "json", "list"}), runCapture({"pactl", "-f", "json", "info"})));
}

void VolumeMixerWidget::setData(MixerData data) {
    data_ = std::move(data);
    // Drop the icons of streams that went away.
    for (auto it = iconSurfaces_.begin(); it != iconSurfaces_.end();) {
        bool used = false;
        for (const auto& page : data_.streams) {
            for (const MixerStream& s : page) used |= (s.iconName + "|" + s.nodeName) == it->first;
        }
        if (used) {
            ++it;
        } else {
            if (it->second) cairo_surface_destroy(it->second);
            it = iconSurfaces_.erase(it);
        }
    }
    if (data_.streams[0].empty() && data_.streams[1].empty()) icons_.reset();
    setScroll(scroll_);
    requestRedraw();
}

void VolumeMixerWidget::run(const std::vector<std::string>& argv) {
    if (env_.testSpawn) env_.testSpawn(argv);
    else if (host_.spawn) host_.spawn(argv);
}

void VolumeMixerWidget::audioChanged() {
    refresh();
}

VolumeMixerWidget::Layout VolumeMixerWidget::layout(const OverlayFrame& f) const {
    const Theme& theme = env_.theme;
    Layout l;
    l.background = f.content;
    const Rect column{l.background.x + kPadding, l.background.y + kPadding, l.background.w - kPadding * 2,
                      l.background.h - kPadding * 2};
    l.tabs = layoutSecondaryTabBar(theme, env_.measurer, {column.x, column.y, column.w, kSecondaryTabBarHeight}, tabs());
    const double swipeY = column.y + kSecondaryTabBarHeight + kSpacing;
    const Rect swipe{column.x, swipeY, column.w, std::max(0.0, column.bottom() - swipeY)};
    l.page = {swipe.x + kPagePadding, swipe.y + kPagePadding, std::max(0.0, swipe.w - kPagePadding * 2),
              std::max(0.0, swipe.h - kPagePadding * 2)};
    l.combo = {l.page.x, l.page.bottom() - kComboBottomMargin - kComboHeight, l.page.w, kComboHeight};
    // Layout margins: top -22, bottom -16 (against the spacing), sides -rounding.large.
    const double large = theme.rounding.large;
    const double listTop = l.page.y - 22;
    l.list = {l.page.x - large, listTop, l.page.w + large * 2,
              std::max(0.0, l.combo.y - kDialogSpacing + 16 - listTop)};
    l.scrollBar = {l.list.right() - 8, l.list.y, 8, l.list.h};

    const auto& streams = data_.streams[tabIndex()];
    const TextStyle textStyle = styledText(theme, "", theme.pixelSize.small);
    const double textH = textHeight(env_.measurer, textStyle);
    const double rowH = std::max(kIconSize, textH + kSliderHeight - 4);
    const double x = l.list.x + kListSideMargin;
    const double w = std::max(0.0, l.list.w - kListSideMargin * 2);
    double y = l.list.y + kListTopMargin - scroll_;
    for (size_t i = 0; i < streams.size(); ++i) {
        Entry e;
        e.row = {x, y, w, rowH};
        e.icon = {x, y + qtCenterOffset(rowH, kIconSize), kIconSize, kIconSize};
        const double colX = x + kIconSize + kRowSpacing;
        const double colW = std::max(0.0, w - kIconSize - kRowSpacing);
        e.text = {colX, y, colW, textH};
        e.slider = {colX, y + textH - 4, colW, kSliderHeight};
        l.entries.push_back(e);
        y += rowH + kEntrySpacing;
    }
    l.contentHeight = streams.empty() ? 0 : streams.size() * (rowH + kEntrySpacing) - kEntrySpacing;
    return l;
}

double VolumeMixerWidget::maxScroll(const Layout& l) const {
    return std::max(0.0, l.contentHeight + kListTopMargin + kListBottomMargin - l.list.h);
}

void VolumeMixerWidget::setScroll(double value) {
    const double clamped = std::clamp(value, 0.0, maxScroll(layout(frame)));
    if (clamped == scroll_) return;
    scroll_ = clamped;
    requestRedraw();
}

Rect VolumeMixerWidget::popupItemRect(size_t index) const {
    const std::optional<Rect> popup = popupRect();
    if (!popup) return {};
    return {popup->x + 8, popup->y + 8 + index * (kPopupItemHeight + 2), popup->w - 16, kPopupItemHeight};
}

std::optional<Rect> VolumeMixerWidget::popupRect() const {
    if (!popupOpen_) return std::nullopt;
    const Rect combo = layout(frame).combo;
    const size_t n = data_.devices[tabIndex()].size();
    const double listH = n * kPopupItemHeight + (n > 0 ? (n - 1) * 2.0 : 0.0);
    return Rect{combo.x, combo.bottom() + 4, combo.w, std::min(listH + 16, 300.0)};
}

VolumeMixerWidget::HitResult VolumeMixerWidget::hitTest(double x, double y) const {
    if (const std::optional<Rect> popup = popupRect(); popup && popup->contains(x, y)) {
        const size_t n = data_.devices[tabIndex()].size();
        for (size_t i = 0; i < n; ++i) {
            const Rect item = popupItemRect(i);
            if (item.contains(x, y)) {
                return {Hit::PopupItem, static_cast<int>(i)};
            }
        }
        return {Hit::Popup, -1};
    }
    if (!frame.content.contains(x, y)) return {};
    const Layout l = layout(frame);
    if (const int tab = secondaryTabAt(l.tabs, x, y); tab >= 0) return {Hit::Tab, tab};
    if (l.combo.contains(x, y)) return {Hit::Combo, -1};
    if (!l.list.contains(x, y)) return {};
    if (maxScroll(l) > 0 && l.scrollBar.contains(x, y)) return {Hit::ScrollBar, -1};
    for (size_t i = 0; i < l.entries.size(); ++i) {
        const Entry& e = l.entries[i];
        if (e.icon.contains(x, y)) return {Hit::Icon, static_cast<int>(i)};
        if (e.slider.contains(x, y)) return {Hit::Slider, static_cast<int>(i)};
    }
    return {};
}

// ------------------------------------------------------------------ drawing

cairo_surface_t* VolumeMixerWidget::iconFor(const MixerStream& stream) {
    const std::string key = stream.iconName + "|" + stream.nodeName;
    auto it = iconSurfaces_.find(key);
    if (it != iconSurfaces_.end()) return it->second;
    if (!icons_) {
        const char* xdgConfig = std::getenv("XDG_CONFIG_HOME");
        const std::filesystem::path configHome =
            xdgConfig && *xdgConfig ? std::filesystem::path(xdgConfig) : env_.home / ".config";
        icons_ = std::make_unique<AppIconResolver>(AppIconResolver::fromEnvironment(env_.home, configHome));
    }
    cairo_surface_t* surface = nullptr;
    if (const auto path = icons_->streamIcon(stream.iconName, stream.nodeName, static_cast<int>(kIconSize))) {
        surface = loadIconSurface(*path, static_cast<int>(kIconSize), std::filesystem::temp_directory_path() / "codenamemeep-icons",
                                  icons_->svgStyle());
    }
    iconSurfaces_[key] = surface;
    return surface;
}

void VolumeMixerWidget::drawEntry(cairo_t* cr, const Entry& e, const MixerStream& stream, int index) {
    const Theme& theme = env_.theme;
    // StyledImage (PreserveAspectFit, smooth) through Desaturate.
    if (cairo_surface_t* icon = iconFor(stream)) {
        const double iw = cairo_image_surface_get_width(icon);
        const double ih = cairo_image_surface_get_height(icon);
        const double scale = std::min(e.icon.w / iw, e.icon.h / ih);
        cairo_save(cr);
        cairo_push_group(cr);
        cairo_translate(cr, e.icon.x + (e.icon.w - iw * scale) / 2, e.icon.y + (e.icon.h - ih * scale) / 2);
        cairo_scale(cr, scale, scale);
        cairo_set_source_surface(cr, icon, 0, 0);
        cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
        cairo_paint(cr);
        if (stream.muted) {
            // desaturation 1: keep the luminosity, drop the saturation.
            cairo_set_operator(cr, CAIRO_OPERATOR_HSL_SATURATION);
            cairo_set_source_rgb(cr, 0.5, 0.5, 0.5);
            cairo_mask_surface(cr, icon, 0, 0);
        }
        cairo_pop_group_to_source(cr);
        cairo_paint_with_alpha(cr, stream.muted ? 0.4 : 1.0);
        cairo_restore(cr);
    }
    if (stream.muted) {
        const char* symbol = tabIndex() == 0 ? "volume_off" : "mic_off";
        const TextStyle style = materialSymbol(theme, 22, 0);
        const double w = qtSymbolWidth(env_.measurer, symbol, style);
        const double h = env_.measurer.lineHeight(style);
        drawText(cr, symbol, style,
                 {e.icon.x + qtCenterOffset(e.icon.w, w), e.icon.y + qtCenterOffset(e.icon.h, h), w, h},
                 theme.color("colOnLayer1"), HAlign::Left, false);
    }
    const std::string text = mixerEntryText(stream);
    drawText(cr, text, styledText(theme, text, theme.pixelSize.small), e.text, theme.color("colSubtext"), HAlign::Left,
             true);
    const bool dragging = pressed_.kind == Hit::Slider && pressed_.index == index;
    const double value = dragging ? sliderValue_ : std::clamp(stream.volume, 0.0, 1.0);
    drawXsSlider(cr, theme, e.slider, value, dragging, {1.0}, kSliderTrack);
}

void VolumeMixerWidget::drawPlaceholder(cairo_t* cr, const Rect& list) {
    const Theme& theme = env_.theme;
    const TextMeasurer& m = env_.measurer;
    // MaterialShapeWrappedMaterialSymbol: padding 12, iconSize 56, Cookie7Sided.
    const TextStyle symbolStyle = materialSymbol(theme, 56, 0);
    const double symbolW = qtSymbolWidth(m, "widgets", symbolStyle);
    const double symbolH = m.lineHeight(symbolStyle);
    const double shapeSize = std::max(symbolW, symbolH) + 24;
    const std::string title = tr("No applications");
    const TextStyle titleStyle{theme.fontFamily.title, static_cast<double>(theme.pixelSize.larger), theme.variableAxes.title};
    const double titleW = m.naturalWidth(title, titleStyle);
    const double titleH = textHeight(m, titleStyle);
    const double colW = std::max(shapeSize, std::ceil(titleW));
    const double colH = shapeSize + 5 + titleH;
    const double cx = list.x + qtCenterOffset(list.w, colW);
    const double cy = list.y + qtCenterOffset(list.h, colH);
    const Rect shape{cx + qtCenterOffset(colW, shapeSize), cy, shapeSize, shapeSize};
    cairo_save(cr);
    appendMaterialShape(cr, MaterialShapeKind::Cookie7Sided, shape);
    setColor(cr, theme.color("colSecondaryContainer"));
    cairo_fill(cr);
    cairo_restore(cr);
    drawText(cr, "widgets", symbolStyle,
             {shape.x + qtCenterOffset(shape.w, symbolW), shape.y + qtCenterOffset(shape.h, symbolH), symbolW, symbolH},
             theme.color("colOnSecondaryContainer"), HAlign::Left, false);
    drawText(cr, title, titleStyle, {cx + qtCenterOffset(colW, std::ceil(titleW)), cy + shapeSize + 5, std::ceil(titleW), titleH},
             theme.m3("m3outline"), HAlign::Center, false);
}

void VolumeMixerWidget::drawCombo(cairo_t* cr, const Rect& r) {
    const Theme& theme = env_.theme;
    const HitResult hover = pointerInside_ ? hitTest(pointerX_, pointerY_) : HitResult{};
    const bool hovered = hover.kind == Hit::Combo;
    const bool down = pressed_.kind == Hit::Combo && hovered;
    const Color bg = theme.color((down && !popupOpen_) ? "colSecondaryContainerActive"
                                 : hovered            ? "colSecondaryContainerHover"
                                                      : "colSecondaryContainer");
    fillRounded(cr, r, r.h / 2,
                contentFx.color(fxKey(kFxCombo), theme.color("colSecondaryContainer"), bg,
                                theme.animation.elementMoveFast));
    const Color fg = theme.color("colOnSecondaryContainer");
    const TextStyle iconStyle = materialSymbol(theme, theme.pixelSize.larger, 0);
    const double iconW = qtSymbolWidth(env_.measurer, "keyboard_arrow_down", iconStyle);
    const double iconH = env_.measurer.lineHeight(iconStyle);
    const int page = tabIndex();
    const int current = data_.currentDevice(page);
    if (current >= 0) {
        const std::string& text = data_.devices[page][static_cast<size_t>(current)].friendly;
        const TextStyle style = styledText(theme, text, theme.pixelSize.small);
        const double textH = textHeight(env_.measurer, style);
        // contentItem (width - indicator), RowLayout margins 16.
        drawText(cr, text, style, {r.x + 16, r.y + qtCenterOffset(r.h, textH), std::max(0.0, r.w - iconW - 32), textH},
                 fg, HAlign::Left, true);
    }
    const Rect ind{r.x + r.w - iconW - 16, r.y + r.h / 2 - iconH / 2, iconW, iconH};
    cairo_save(cr);
    if (popupOpen_) {
        cairo_translate(cr, ind.cx(), ind.cy());
        cairo_rotate(cr, M_PI);
        cairo_translate(cr, -ind.cx(), -ind.cy());
    }
    drawText(cr, "keyboard_arrow_down", iconStyle, ind, fg, HAlign::Left, false);
    cairo_restore(cr);
}

void VolumeMixerWidget::drawContent(cairo_t* cr, const OverlayFrame& f, bool) {
    const Theme& theme = env_.theme;
    const Layout l = layout(f);
    fillRounded(cr, l.background, theme.rounding.windowRounding - kOverlayPadding, theme.m3("m3surfaceContainer"));
    const HitResult hover = pointerInside_ ? hitTest(pointerX_, pointerY_) : HitResult{};
    drawSecondaryTabBar(cr, theme, l.tabs, tabs(), tabIndex(), hover.kind == Hit::Tab ? hover.index : -1,
                        pressed_.kind == Hit::Tab ? pressed_.index : -1, contentFx, tabIndicator_, pressX, pressY);

    // SwipeView { clip: true } and the ListView's own clip.
    const auto& streams = data_.streams[tabIndex()];
    cairo_save(cr);
    cairo_rectangle(cr, l.list.x, l.list.y, l.list.w, l.list.h);
    cairo_clip(cr);
    for (size_t i = 0; i < l.entries.size(); ++i) {
        const Entry& e = l.entries[i];
        if (e.row.bottom() < l.list.y || e.row.y > l.list.bottom()) continue;
        drawEntry(cr, e, streams[i], static_cast<int>(i));
    }
    if (streams.empty()) drawPlaceholder(cr, l.list);
    // StyledScrollBar: shown (0.5) while hovered or pressed.
    const double range = maxScroll(l);
    if (range > 0 && (hover.kind == Hit::ScrollBar || pressed_.kind == Hit::ScrollBar)) {
        const double total = l.contentHeight + kListTopMargin + kListBottomMargin;
        const double trackY = l.scrollBar.y + theme.rounding.normal;
        const double trackH = std::max(0.0, l.scrollBar.h - theme.rounding.normal * 2);
        const double size = l.list.h / total;
        const Rect handle{l.scrollBar.x + 2, trackY + trackH * (scroll_ / total), 4, trackH * size};
        fillRounded(cr, handle, 2, withAlpha(theme.color("colOnSurfaceVariant"), 0.5));
    }
    cairo_restore(cr);

    drawCombo(cr, l.combo);

    // The slider's StyledToolTip while pressed (a popup: not clipped).
    if (pressed_.kind == Hit::Slider && pressed_.index >= 0 && static_cast<size_t>(pressed_.index) < l.entries.size()) {
        drawXsSliderTooltip(cr, theme, l.entries[static_cast<size_t>(pressed_.index)].slider, sliderValue_,
                            std::to_string(static_cast<int>(std::lround(sliderValue_ * 100))) + "%");
    }
}

void VolumeMixerWidget::drawPopup(cairo_t* cr) {
    const std::optional<Rect> popup = popupRect();
    if (!popup) return;
    const Theme& theme = env_.theme;
    drawShadow(cr, *popup, theme.rounding.normal, theme.color("colShadow"), 0.9 * theme.sizes.elevationMargin);
    fillRounded(cr, *popup, theme.rounding.normal, theme.m3("m3surfaceContainerHigh"));
    const int page = tabIndex();
    const int current = data_.currentDevice(page);
    const HitResult hover = pointerInside_ ? hitTest(pointerX_, pointerY_) : HitResult{};
    cairo_save(cr);
    cairo_rectangle(cr, popup->x + 8, popup->y + 8, popup->w - 16, popup->h - 16);  // ListView clip
    cairo_clip(cr);
    const auto& devices = data_.devices[page];
    for (size_t i = 0; i < devices.size(); ++i) {
        const Rect item = popupItemRect(i);
        const bool isCurrent = static_cast<int>(i) == current;
        const bool hovered = hover.kind == Hit::PopupItem && hover.index == static_cast<int>(i);
        const bool down = hovered && pressed_.kind == Hit::PopupItem && pressed_.index == static_cast<int>(i);
        Color bg;
        if (isCurrent) {
            bg = theme.color(down ? "colSecondaryContainerActive" : hovered ? "colSecondaryContainerHover"
                                                                            : "colSecondaryContainer");
        } else if (down || hovered) {
            bg = theme.color(down ? "colLayer3Active" : "colLayer3Hover");
        } else {
            bg = withAlpha(theme.color("colLayer3"), 0);
        }
        fillRounded(cr, item, theme.rounding.small,
                    contentFx.color(fxKey(kFxPopupItem, i), bg, theme.animation.elementMoveFast));
        const Color fg = theme.color(isCurrent ? "colOnSecondaryContainer" : "colOnLayer3");
        const TextStyle style = styledText(theme, devices[i].friendly, theme.pixelSize.small);
        drawText(cr, devices[i].friendly, style, {item.x + 12, item.y + 12, item.w - 24, 19}, fg, HAlign::Left, true);
    }
    cairo_restore(cr);
}

std::optional<OverlayToolTip> VolumeMixerWidget::contentToolTip() const {
    if (!pointerInside_ || pressed_.kind != Hit::None) return std::nullopt;
    const HitResult hover = hitTest(pointerX_, pointerY_);
    if (hover.kind != Hit::Icon) return std::nullopt;
    const Layout l = layout(frame);
    const auto& streams = data_.streams[tabIndex()];
    if (hover.index < 0 || static_cast<size_t>(hover.index) >= streams.size()) return std::nullopt;
    const bool muted = streams[static_cast<size_t>(hover.index)].muted;
    return OverlayToolTip{muted ? tr("Click to unmute") : tr("Click to mute"), l.entries[static_cast<size_t>(hover.index)].icon};
}

// ------------------------------------------------------------------ input

void VolumeMixerWidget::contentHover(double x, double y, bool inside) {
    pointerInside_ = inside;
    pointerX_ = x;
    pointerY_ = y;
    requestRedraw();
}

bool VolumeMixerWidget::contentPress(double x, double y, uint32_t button) {
    if (button != kOverlayLeftButton) return false;
    pointerInside_ = true;
    pointerX_ = x;
    pointerY_ = y;
    const HitResult hit = hitTest(x, y);
    if (popupOpen_ && hit.kind != Hit::PopupItem && hit.kind != Hit::Popup) {
        // CloseOnPressOutsideParent; a press on the combo box only closes it.
        popupOpen_ = false;
        requestRedraw();
        if (hit.kind == Hit::Combo) {
            pressed_ = {Hit::Popup, -1};  // swallow the release
            return true;
        }
    }
    pressed_ = hit;
    switch (hit.kind) {
        case Hit::None:
            return false;
        case Hit::Tab:
            setTabIndex(hit.index);  // SecondaryTabButton clicks on press
            break;
        case Hit::Slider: {
            sentPercent_ = -1;
            dragSlider(x);
            break;
        }
        case Hit::ScrollBar: {
            const Layout l = layout(frame);
            const double total = l.contentHeight + kListTopMargin + kListBottomMargin;
            const double trackY = l.scrollBar.y + env_.theme.rounding.normal;
            const double trackH = std::max(1.0, l.scrollBar.h - env_.theme.rounding.normal * 2);
            const double handleY = trackY + trackH * (scroll_ / total);
            const double handleH = trackH * (l.list.h / total);
            // On the handle: drag it; on the track: jump so it is centred.
            scrollGrab_ = (y >= handleY && y <= handleY + handleH) ? y - handleY : handleH / 2;
            dragScrollBar(y);
            break;
        }
        default:
            break;
    }
    requestRedraw();
    return true;
}

void VolumeMixerWidget::dragSlider(double x) {
    const Layout l = layout(frame);
    const auto& streams = data_.streams[tabIndex()];
    if (pressed_.index < 0 || static_cast<size_t>(pressed_.index) >= l.entries.size()) return;
    sliderValue_ = xsSliderPositionAt(l.entries[static_cast<size_t>(pressed_.index)].slider, x, 1.5);
    // onMoved: node.audio.volume = value (one pactl per percent step).
    const int percent = static_cast<int>(std::lround(sliderValue_ * 100));
    if (percent == sentPercent_) return;
    sentPercent_ = percent;
    const MixerStream& s = streams[static_cast<size_t>(pressed_.index)];
    const std::string raw = std::to_string(std::lround(sliderValue_ * 65536));
    run({"pactl", tabIndex() == 0 ? "set-sink-input-volume" : "set-source-output-volume",
                 std::to_string(s.index), raw});
    data_.streams[tabIndex()][static_cast<size_t>(pressed_.index)].volume = sliderValue_;
}

void VolumeMixerWidget::dragScrollBar(double y) {
    const Layout l = layout(frame);
    const double total = l.contentHeight + kListTopMargin + kListBottomMargin;
    const double trackY = l.scrollBar.y + env_.theme.rounding.normal;
    const double trackH = std::max(1.0, l.scrollBar.h - env_.theme.rounding.normal * 2);
    setScroll((y - scrollGrab_ - trackY) / trackH * total);
}

void VolumeMixerWidget::contentMotion(double x, double y) {
    pointerX_ = x;
    pointerY_ = y;
    if (pressed_.kind == Hit::Slider) dragSlider(x);
    if (pressed_.kind == Hit::ScrollBar) dragScrollBar(y);
    requestRedraw();
}

void VolumeMixerWidget::contentRelease(double x, double y, uint32_t) {
    const HitResult pressed = pressed_;
    pressed_ = {};
    const HitResult hit = hitTest(x, y);
    const int page = tabIndex();
    if (pressed.kind == Hit::Icon && hit.kind == Hit::Icon && hit.index == pressed.index) {
        // onClicked: node.audio.muted = !node.audio.muted
        MixerStream& s = data_.streams[page][static_cast<size_t>(hit.index)];
        s.muted = !s.muted;
        run({"pactl", page == 0 ? "set-sink-input-mute" : "set-source-output-mute", std::to_string(s.index),
                     s.muted ? "1" : "0"});
    } else if (pressed.kind == Hit::Combo && hit.kind == Hit::Combo) {
        popupOpen_ = true;
    } else if (pressed.kind == Hit::PopupItem && hit.kind == Hit::PopupItem && hit.index == pressed.index) {
        // onActivated: Audio.setDefaultSink / setDefaultSource
        const MixerDevice& d = data_.devices[page][static_cast<size_t>(hit.index)];
        run({"pactl", page == 0 ? "set-default-sink" : "set-default-source", d.name});
        data_.defaults[page] = d.name;
        popupOpen_ = false;
    }
    requestRedraw();
}

void VolumeMixerWidget::contentCancel() {
    pressed_ = {};
    pointerInside_ = false;
    requestRedraw();
}

bool VolumeMixerWidget::contentWheel(double x, double y, double steps, bool isWheel) {
    const Layout l = layout(frame);
    if (l.tabs.bar.contains(x, y)) {
        setTabIndex(secondaryTabWheel(tabIndex(), static_cast<int>(l.tabs.buttons.size()), steps));
        return true;
    }
    if (popupOpen_ || !l.list.contains(x, y) || maxScroll(l) <= 0) return false;
    setScroll(scroll_ - (isWheel ? steps * kWheelStep : steps));
    return true;
}

void VolumeMixerWidget::pressedElsewhere() {
    if (!popupOpen_) return;
    popupOpen_ = false;
    requestRedraw();
}

}  // namespace codenamemeep
