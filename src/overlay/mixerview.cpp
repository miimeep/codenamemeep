#include "overlay/mixerview.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>

#include <nlohmann/json.hpp>

#include "bar/process.h"
#include "overlay/util.h"
#include "sidebar/converter.h"
#include "sidebar/convwidgets.h"
#include "ui/shapes.h"

namespace codenamemeep {

namespace {

using nlohmann::json;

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

MixerData readMixerData() {
    if (!commandExists("pactl")) return {};
    return parseMixerData(runCapture({"pactl", "-f", "json", "list"}), runCapture({"pactl", "-f", "json", "info"}));
}

MixerIcons::~MixerIcons() {
    for (auto& [key, surface] : surfaces_) {
        if (surface) cairo_surface_destroy(surface);
    }
}

void MixerIcons::prune(const MixerData& data) {
    for (auto it = surfaces_.begin(); it != surfaces_.end();) {
        bool used = false;
        for (const auto& page : data.streams) {
            for (const MixerStream& s : page) used |= (s.iconName + "|" + s.nodeName) == it->first;
        }
        if (used) {
            ++it;
        } else {
            if (it->second) cairo_surface_destroy(it->second);
            it = surfaces_.erase(it);
        }
    }
    if (data.streams[0].empty() && data.streams[1].empty()) resolver_.reset();
}

cairo_surface_t* MixerIcons::get(const MixerStream& stream) {
    const std::string key = stream.iconName + "|" + stream.nodeName;
    auto it = surfaces_.find(key);
    if (it != surfaces_.end()) return it->second;
    if (!resolver_) {
        const char* xdgConfig = std::getenv("XDG_CONFIG_HOME");
        const std::filesystem::path configHome =
            xdgConfig && *xdgConfig ? std::filesystem::path(xdgConfig) : home_ / ".config";
        resolver_ = std::make_unique<AppIconResolver>(AppIconResolver::fromEnvironment(home_, configHome));
    }
    cairo_surface_t* surface = nullptr;
    if (const auto path = resolver_->streamIcon(stream.iconName, stream.nodeName, static_cast<int>(kMixerIconSize))) {
        surface = loadIconSurface(*path, static_cast<int>(kMixerIconSize), std::filesystem::temp_directory_path() / "codenamemeep-icons",
                                  resolver_->svgStyle());
    }
    surfaces_[key] = surface;
    return surface;
}

void drawMixerEntry(cairo_t* cr, const Theme& theme, const TextMeasurer& m, const MixerEntryRects& e, const MixerStream& stream, cairo_surface_t* icon,
                    int page, double value, bool dragging) {
    // StyledImage (PreserveAspectFit, smooth) through Desaturate.
    if (icon) {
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
        const char* symbol = page == 0 ? "volume_off" : "mic_off";
        const TextStyle style = materialSymbol(theme, 22, 0);
        const double w = qtSymbolWidth(m, symbol, style);
        const double h = m.lineHeight(style);
        drawText(cr, symbol, style,
                 {e.icon.x + qtCenterOffset(e.icon.w, w), e.icon.y + qtCenterOffset(e.icon.h, h), w, h},
                 theme.color("colOnLayer1"), HAlign::Left, false);
    }
    const std::string text = mixerEntryText(stream);
    drawText(cr, text, styledText(theme, text, theme.pixelSize.small), e.text, theme.color("colSubtext"), HAlign::Left,
             true);
    drawXsSlider(cr, theme, e.slider, value, dragging, {1.0}, 18);
}

void drawMixerPlaceholder(cairo_t* cr, const Theme& theme, const TextMeasurer& m, const Rect& list, const std::string& title) {
    // MaterialShapeWrappedMaterialSymbol: padding 12, iconSize 56, Cookie7Sided.
    const TextStyle symbolStyle = materialSymbol(theme, 56, 0);
    const double symbolW = qtSymbolWidth(m, "widgets", symbolStyle);
    const double symbolH = m.lineHeight(symbolStyle);
    const double shapeSize = std::max(symbolW, symbolH) + 24;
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

void drawComboBox(cairo_t* cr, const Theme& theme, const TextMeasurer& m, const Rect& r, const std::string* text, const Color& bg, bool open) {
    fillRounded(cr, r, r.h / 2, bg);
    const Color fg = theme.color("colOnSecondaryContainer");
    const TextStyle iconStyle = materialSymbol(theme, theme.pixelSize.larger, 0);
    const double iconW = qtSymbolWidth(m, "keyboard_arrow_down", iconStyle);
    const double iconH = m.lineHeight(iconStyle);
    if (text) {
        const TextStyle style = styledText(theme, *text, theme.pixelSize.small);
        const double textH = textHeight(m, style);
        // contentItem (width - indicator), RowLayout margins 16.
        drawText(cr, *text, style, {r.x + 16, r.y + qtCenterOffset(r.h, textH), std::max(0.0, r.w - iconW - 32), textH},
                 fg, HAlign::Left, true);
    }
    const Rect ind{r.x + r.w - iconW - 16, r.y + r.h / 2 - iconH / 2, iconW, iconH};
    cairo_save(cr);
    if (open) {
        cairo_translate(cr, ind.cx(), ind.cy());
        cairo_rotate(cr, M_PI);
        cairo_translate(cr, -ind.cx(), -ind.cy());
    }
    drawText(cr, "keyboard_arrow_down", iconStyle, ind, fg, HAlign::Left, false);
    cairo_restore(cr);
}

}  // namespace codenamemeep
