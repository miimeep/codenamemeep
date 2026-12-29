#include "settings/hyprpages.h"
#include "overlay/floatingimage.h"  // shellSingleQuoteEscape

#include <cairo.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>
#include <sstream>

#include "foundation/hyprsettings.h"
#include "foundation/i18n.h"
#include "overlay/util.h"  // cell, textHeight
#include "services/shortcuts.h"
#include "sidebar/converter.h"  // qtCenterOffset

namespace codenamemeep {

namespace {

using Clock = std::chrono::steady_clock;
using Write = std::function<void(const std::string&, const json&)>;

SettingsTr translator(const SettingsEnv& env) {
    return [&env](const char* text) { return env.translation ? env.translation->tr(text) : std::string(text); };
}

std::string fill(std::string text, const std::string& value) {
    if (const size_t at = text.find("%1"); at != std::string::npos) text.replace(at, 2, value);
    return text;
}

bool unset(const SettingsStore& c, const char* key) {
    const json* v = c.find(key);
    return !v || v->is_null();
}

// A line of text worked out when it is drawn (errors, countdowns): hidden
// while empty.
class DynamicText : public FormCustom {
public:
    DynamicText(const SettingsEnv& env, std::function<std::string()> text, bool error)
        : env_(env), text_(std::move(text)), error_(error) {}
    double layout(FormItem& item, double x, double y, double width, const FormContext&) override {
        shown_ = text_();
        const TextStyle style = styledText(env_.theme, shown_, env_.theme.pixelSize.small);
        const double h = shown_.empty() ? 0 : textHeight(env_.measurer, style);
        item.rect = {x, y, width, h};
        return h;
    }
    void draw(cairo_t* cr, const FormItem& item, FormContext&) override {
        if (shown_.empty()) return;
        const TextStyle style = styledText(env_.theme, shown_, env_.theme.pixelSize.small);
        drawTextOnQtBaseline(cr, env_.measurer, shown_, style,
                             {item.rect.x, item.rect.y, env_.measurer.naturalWidth(shown_, style), item.rect.h},
                             error_ ? env_.theme.m3("m3error") : env_.theme.color("colSubtext"));
    }

private:
    const SettingsEnv& env_;
    std::function<std::string()> text_;
    bool error_;
    std::string shown_;
};

FormItem dynamicText(const SettingsEnv& env, std::function<std::string()> text, bool error) {
    std::function<std::string()> copy = text;
    return showIf(formCustom(std::make_shared<DynamicText>(env, std::move(text), error)),
                  [copy](const SettingsStore&) { return !copy().empty(); });
}

// The pages' first item when the Hyprland config does not load settings.lua.
std::vector<FormItem> wiringNotice(const SettingsEnv& env, const SettingsTr& tr) {
    if (env.hyprSettingsWired) return {};
    return {formNotice("warning", tr("Your Hyprland config does not load ~/.config/hypr/codenamemeep/settings.lua "
                                     "yet, so these settings won't apply. Run install.sh again to update it."))};
}

// ------------------------------------------------------------------ keyboard

}  // namespace

FormItem keyboardLayoutItems(const SettingsEnv& env, const SettingsTr& tr) {
    // The names are kept while the page is open, for the check under the fields.
    auto names = std::make_shared<XkbNames>(parseXkbNames(env.xkbBaseLst));
    const std::string liveLayouts = env.kbLayouts;
    const std::string liveVariants = env.kbVariants;
    FormItem layouts = formTextArea(fill(tr("Layouts, e.g. us,ru (now: %1)"), liveLayouts), "hyprland.input.kbLayout",
                                    false);
    const SettingsStore& config = env.config;
    // The other list starts from what Hyprland uses, so editing one keeps the other.
    layouts.select = [liveVariants, &config](const json& v, const Write& write) {
        if (unset(config, "hyprland.input.kbVariant")) write("hyprland.input.kbVariant", liveVariants);
        write("hyprland.input.kbLayout", v);
    };
    layouts.current = [](const SettingsStore& c) { return json(c.getString("hyprland.input.kbLayout")); };
    FormItem variants = formTextArea(fill(tr("Variants, e.g. ,phonetic (now: %1)"), liveVariants),
                                     "hyprland.input.kbVariant", false);
    variants.current = [](const SettingsStore& c) { return json(c.getString("hyprland.input.kbVariant")); };
    variants.select = [liveLayouts, &config](const json& v, const Write& write) {
        if (config.getString("hyprland.input.kbLayout").empty()) write("hyprland.input.kbLayout", liveLayouts);
        write("hyprland.input.kbVariant", v);
    };
    const SettingsTr trCopy = tr;
    std::vector<FormItem> children = wiringNotice(env, tr);
    children.push_back(formRow(true, {layouts, variants}));
    FormItem out = formSubsection(
        tr("Keyboard layouts"),
        {
         dynamicText(
             env,
             [names, &config, trCopy] {
                 const std::string layout = config.getString("hyprland.input.kbLayout");
                 if (layout.empty()) return std::string();
                 const std::string error = checkLayouts(*names, layout, config.getString("hyprland.input.kbVariant"));
                 return error.empty() ? std::string() : error + " " + trCopy("(not applied)");
             },
             true),
         formHint(tr("xkb names, comma-separated; the first layout is the default. Switch keys: Keybinds."))},
        tr("Each layout can have a variant at the same position: \"us,ru\" with \",phonetic\" gives US English and "
           "phonetic Russian. Leave both empty to keep your Hyprland config's own."));
    out.children.insert(out.children.begin(), children.begin(), children.end());
    return out;
}

// ------------------------------------------------------------------ cursor

FormItem cursorItems(const SettingsEnv& env, const SettingsTr& tr, const SettingsHost* host) {
    std::vector<FormOption> themes;
    for (const std::string& name : env.cursorThemes) themes.push_back({"", name, name});
    if (!env.cursorTheme.empty() &&
        std::none_of(themes.begin(), themes.end(), [&](const FormOption& o) { return o.value == env.cursorTheme; })) {
        themes.insert(themes.begin(), {"", env.cursorTheme, env.cursorTheme});
    }
    const std::string liveTheme = env.cursorTheme;
    const int liveSize = env.cursorSize;
    FormItem theme = formComboBox("mouse", "hyprland.cursor.theme", themes);
    theme.current = [liveTheme](const SettingsStore& c) {
        const std::string t = c.getString("hyprland.cursor.theme");
        return json(t.empty() ? liveTheme : t);
    };
    theme.select = [liveSize](const json& v, const Write& write) {
        write("hyprland.cursor.theme", v);
        write("hyprland.cursor.size", liveSize);
    };
    const SettingsStore& config = env.config;
    std::vector<FormOption> sizes;
    for (int s : {16, 20, 24, 28, 32, 36, 40, 48, 56, 64, 72, 96}) sizes.push_back({"", std::to_string(s) + " px", s});
    if (std::none_of(sizes.begin(), sizes.end(), [&](const FormOption& o) { return o.value == liveSize; })) {
        sizes.push_back({"", std::to_string(liveSize) + " px", liveSize});
    }
    FormItem size = formComboBox("format_size", "hyprland.cursor.size", sizes);
    size.current = [liveSize](const SettingsStore& c) {
        const json* v = c.find("hyprland.cursor.size");
        return v && v->is_number() ? *v : json(liveSize);
    };
    size.select = [liveTheme, &config](const json& v, const Write& write) {
        if (config.getString("hyprland.cursor.theme").empty() && validCursorTheme(liveTheme)) {
            write("hyprland.cursor.theme", liveTheme);
        }
        write("hyprland.cursor.size", v);
    };
    std::vector<FormItem> pickers{formSubsection(tr("Theme"), {theme})};
    if (host && host->run && !env.userIconDir.empty()) {
        // A small folder button between the two. The folder is made first: a
        // fresh system may not have it yet.
        const std::string dir = env.userIconDir.string();
        FormItem folder = formButton("folder_open", "",
                                     [run = host->run, dir] {
                                         run({"bash", "-c", "mkdir -p -- \"$1\" && xdg-open \"$1\"", "bash", dir});
                                     },
                                     tr("Open cursor themes folder") + "\n" + dir);
        // Under an empty title, so it lines up with the boxes, not the labels.
        pickers.push_back(notFilling(formSubsection(" ", {std::move(folder)})));
    }
    pickers.push_back(formSubsection(tr("Size"), {size}));
    const bool uniform = pickers.size() == 2;
    FormItem out = formSection(
        "mouse", tr("Cursor"),
        {formRow(uniform, std::move(pickers)),
         formHint(tr("Applied at once. Apps already open may keep the old one until restarted."))});
    if (themes.empty()) out.children.push_back(formNotice("info", tr("No cursor themes found in ~/.icons, "
                                                                    "~/.local/share/icons or /usr/share/icons.")));
    return out;
}

// ------------------------------------------------------------------ accent

std::string accentSourceImage(const SettingsStore& config) {
    std::string path = config.getString("background.wallpaperPath");
    std::string ext = path.substr(path.find_last_of('.') == std::string::npos ? path.size() : path.find_last_of('.'));
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (ext == ".mp4" || ext == ".webm" || ext == ".mkv" || ext == ".avi" || ext == ".mov" || ext == ".gif") {
        const std::string thumb = config.getString("background.thumbnailPath");
        if (!thumb.empty()) return thumb;
    }
    return path;
}

std::vector<std::string> parseSourceColors(const std::string& output) {
    std::vector<std::string> out;
    std::istringstream lines(output);
    std::string line;
    while (std::getline(lines, line) && out.size() < 5) {
        const size_t at = line.find('#');
        if (at == std::string::npos || at + 7 > line.size()) continue;
        std::string hex = line.substr(at, 7);
        bool ok = true;
        for (size_t i = 1; i < 7; ++i) ok = ok && std::isxdigit(static_cast<unsigned char>(hex[i]));
        if (!ok) continue;
        for (char& c : hex) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (std::find(out.begin(), out.end(), hex) == out.end()) out.push_back(hex);
    }
    return out;
}

namespace {

struct AccentState {
    bool custom = false;  // "Custom" chosen (the swatches show)
    std::string image;    // what `colors` were read from
    std::vector<std::string> colors;
    bool loading = false;
    bool failed = false;
};

bool customAccentActive(const SettingsStore& c) {
    const json* a = c.find("appearance.palette.customAccent");
    return a && a->is_object() && a->value("wallpaper", std::string()) == c.getString("background.wallpaperPath");
}

Color parseHex(const std::string& hex) {
    unsigned r = 0, g = 0, b = 0;
    if (std::sscanf(hex.c_str(), "#%02x%02x%02x", &r, &g, &b) != 3) return Color{0, 0, 0, 1};
    return Color{r / 255.0, g / 255.0, b / 255.0, 1};
}

// The wallpaper's colours as matugen ranks them, as round swatches; the one
// driving the scheme is ringed.
class AccentSwatches : public FormCustom {
public:
    static constexpr double kSize = 40;
    static constexpr double kGap = 12;

    AccentSwatches(const SettingsEnv& env, SettingsHost& host, std::shared_ptr<AccentState> state,
                   std::function<void()> regenerate, SettingsTr tr)
        : env_(env), host_(host), state_(std::move(state)), regenerate_(std::move(regenerate)), tr_(std::move(tr)) {}

    double layout(FormItem& item, double x, double y, double width, const FormContext&) override {
        const std::string image = accentSourceImage(env_.config);
        if (image != state_->image && !state_->loading) load(image);
        cells_.clear();
        for (size_t i = 0; i < state_->colors.size(); ++i) {
            cells_.push_back({x + i * (kSize + kGap), y + 4, kSize, kSize});
        }
        item.rect = {x, y, width, kSize + 8};
        return kSize + 8;
    }

    int hit(const FormItem&, double x, double y) const override {
        for (size_t i = 0; i < cells_.size(); ++i) {
            if (cells_[i].contains(x, y)) return static_cast<int>(i);
        }
        return -1;
    }

    std::string tooltip(const FormItem&, int part) const override {
        if (part < 0 || part >= static_cast<int>(state_->colors.size())) return {};
        return fill(part == 0 ? tr_("%1 (matugen's own pick)") : tr_("%1"), state_->colors[static_cast<size_t>(part)]);
    }

    void click(FormItem&, int part, FormContext& ctx) override {
        if (part < 0 || part >= static_cast<int>(state_->colors.size()) || !ctx.host.setValue) return;
        ctx.host.setValue("appearance.palette.customAccent",
                          json{{"wallpaper", env_.config.getString("background.wallpaperPath")},
                               {"index", part},
                               {"color", state_->colors[static_cast<size_t>(part)]}});
        regenerate_();
    }

    void draw(cairo_t* cr, const FormItem& item, FormContext& ctx) override {
        const Theme& theme = env_.theme;
        if (state_->colors.empty()) {
            const std::string text = state_->loading ? tr_("Reading the wallpaper's colours\u2026")
                                     : state_->failed ? tr_("matugen found no colours in this wallpaper")
                                                      : std::string();
            const TextStyle style = styledText(theme, text, theme.pixelSize.small);
            const double h = textHeight(env_.measurer, style);
            drawTextOnQtBaseline(cr, env_.measurer, text, style,
                                 {item.rect.x, item.rect.y + qtCenterOffset(item.rect.h, h),
                                  env_.measurer.naturalWidth(text, style), h},
                                 theme.color("colSubtext"));
            return;
        }
        int selected = -1;
        if (customAccentActive(env_.config)) {
            const json* a = env_.config.find("appearance.palette.customAccent");
            const std::string color = a->value("color", std::string());
            for (size_t i = 0; i < state_->colors.size(); ++i) {
                if (state_->colors[i] == color) selected = static_cast<int>(i);
            }
        }
        for (size_t i = 0; i < cells_.size(); ++i) {
            const Rect& r = cells_[i];
            const bool hov = ctx.hoveredPart == static_cast<int>(i);
            if (static_cast<int>(i) == selected || hov) {
                const Rect ring{r.x - 3, r.y - 3, r.w + 6, r.h + 6};
                fillRounded(cr, ring, ring.w / 2,
                            static_cast<int>(i) == selected ? theme.color("colPrimary") : theme.color("colLayer2"));
                fillRounded(cr, {r.x - 1, r.y - 1, r.w + 2, r.h + 2}, (r.w + 2) / 2, theme.m3("m3background"));
            }
            fillRounded(cr, r, r.w / 2, parseHex(state_->colors[i]));
            if (static_cast<int>(i) == selected) {
                drawSymbol(cr, "check", theme, 22, r, Color{1, 1, 1, 0.95});
            }
        }
    }

private:
    void load(const std::string& image) {
        state_->image = image;
        state_->colors.clear();
        state_->failed = false;
        if (image.empty() || !host_.capture) {
            state_->failed = true;
            return;
        }
        state_->loading = true;
        std::weak_ptr<AccentState> weak = state_;
        host_.capture({"matugen", "image", image, "--show-source-colors"}, [weak, image](int, const std::string& out) {
            const std::shared_ptr<AccentState> state = weak.lock();
            if (!state || state->image != image) return;  // the page went, or the wallpaper changed
            state->loading = false;
            state->colors = parseSourceColors(out);
            state->failed = state->colors.empty();
        });
    }

    const SettingsEnv& env_;
    SettingsHost& host_;
    std::shared_ptr<AccentState> state_;
    std::function<void()> regenerate_;
    SettingsTr tr_;
    std::vector<Rect> cells_;
};

}  // namespace

FormItem accentItems(const SettingsEnv& env, SettingsHost& host, const SettingsTr& tr) {
    auto state = std::make_shared<AccentState>();
    state->custom = customAccentActive(env.config);
    const std::string switchwall = (env.shellDir / "scripts/colors/switchwall.sh").string();
    SettingsHost* hostPtr = &host;
    auto regenerate = [hostPtr, switchwall] {
        if (hostPtr->run) hostPtr->run({"bash", "-c", "'" + shellSingleQuoteEscape(switchwall) + "' --noswitch"});
    };
    FormItem mode = formSelection("appearance.palette.customAccent",
                                  {{"auto_awesome", tr("From the wallpaper"), "auto"}, {"palette", tr("Custom"), "custom"}});
    mode.current = [state](const SettingsStore&) { return json(state->custom ? "custom" : "auto"); };
    mode.select = [state, regenerate](const json& v, const Write& write) {
        const bool custom = v == "custom";
        if (custom == state->custom) return;
        state->custom = custom;
        if (!custom) {
            write("appearance.palette.customAccent", nullptr);
            regenerate();
        }
    };
    return formSubsection(
        tr("Accent colour"),
        {mode,
         showIf(formCustom(std::make_shared<AccentSwatches>(env, host, state, regenerate, tr)),
                [state](const SettingsStore&) { return state->custom; }),
         showIf(formHint(tr("The wallpaper's colours, most dominant first; kept until the wallpaper changes.")),
                [state](const SettingsStore&) { return state->custom; })},
        tr("When matugen picks the wrong colour from your wallpaper (red instead of yellow, say), choose Custom and "
           "click the one you want."));
}

// ------------------------------------------------------------------ Displays

namespace {

struct ModeSize {
    int w = 0;
    int h = 0;
};

ModeSize modeSize(const std::string& mode, const MonitorInfo& info) {
    int w = 0, h = 0;
    if (std::sscanf(mode.c_str(), "%dx%d", &w, &h) == 2 && w > 0 && h > 0) return {w, h};
    return {info.width, info.height};
}

std::pair<int, int> parsePosition(const std::string& position, const MonitorInfo& info) {
    int x = 0, y = 0;
    if (std::sscanf(position.c_str(), "%dx%d", &x, &y) == 2) return {x, y};
    return {info.x, info.y};
}

std::string modeLabel(const std::string& mode) {
    int w = 0, h = 0;
    double r = 0;
    if (std::sscanf(mode.c_str(), "%dx%d@%lf", &w, &h, &r) == 3) {
        char buf[64];
        std::snprintf(buf, sizeof buf, "%d \u00d7 %d \u00b7 %.2f Hz", w, h, r);
        return buf;
    }
    return mode;
}

class DisplaysPage;

// The monitors as they would be placed, scaled into a strip.
class Arrangement : public FormCustom {
public:
    Arrangement(const SettingsEnv& env, const std::vector<MonitorInfo>& monitors, const std::vector<MonitorRule>& draft)
        : env_(env), monitors_(monitors), draft_(draft) {}
    double layout(FormItem& item, double x, double y, double width, const FormContext&) override {
        item.rect = {x, y, width, 170};
        return 170;
    }
    void draw(cairo_t* cr, const FormItem& item, FormContext&) override;

private:
    const SettingsEnv& env_;
    const std::vector<MonitorInfo>& monitors_;
    const std::vector<MonitorRule>& draft_;
};

struct Box {
    double x, y, w, h;
};

Box logicalBox(const MonitorRule& rule, const MonitorInfo& info) {
    const ModeSize size = modeSize(rule.mode, info);
    const double scale = rule.scale > 0 ? rule.scale : 1;
    double w = size.w / scale, h = size.h / scale;
    if (rule.transform % 2 == 1) std::swap(w, h);
    const auto [x, y] = parsePosition(rule.position, info);
    return {static_cast<double>(x), static_cast<double>(y), w, h};
}

void Arrangement::draw(cairo_t* cr, const FormItem& item, FormContext&) {
    const Theme& theme = env_.theme;
    fillRounded(cr, item.rect, theme.rounding.normal, theme.color("colLayer2"));
    double minX = 1e9, minY = 1e9, maxX = -1e9, maxY = -1e9;
    for (size_t i = 0; i < draft_.size(); ++i) {
        if (draft_[i].disabled || !draft_[i].mirror.empty()) continue;
        const Box b = logicalBox(draft_[i], monitors_[i]);
        minX = std::min(minX, b.x);
        minY = std::min(minY, b.y);
        maxX = std::max(maxX, b.x + b.w);
        maxY = std::max(maxY, b.y + b.h);
    }
    if (maxX <= minX || maxY <= minY) return;
    const Rect area{item.rect.x + 16, item.rect.y + 16, item.rect.w - 32, item.rect.h - 32};
    const double s = std::min(area.w / (maxX - minX), area.h / (maxY - minY));
    const double ox = area.x + (area.w - (maxX - minX) * s) / 2;
    const double oy = area.y + (area.h - (maxY - minY) * s) / 2;
    for (size_t i = 0; i < draft_.size(); ++i) {
        if (draft_[i].disabled || !draft_[i].mirror.empty()) continue;
        const Box b = logicalBox(draft_[i], monitors_[i]);
        const Rect r{ox + (b.x - minX) * s + 2, oy + (b.y - minY) * s + 2, b.w * s - 4, b.h * s - 4};
        fillRounded(cr, r, theme.rounding.small, theme.color("colSecondaryContainer"));
        const std::string& name = monitors_[i].name;
        const TextStyle style = styledText(theme, name, theme.pixelSize.small);
        const double tw = env_.measurer.naturalWidth(name, style);
        const double th = textHeight(env_.measurer, style);
        drawTextOnQtBaseline(cr, env_.measurer, name, style,
                             {r.x + qtCenterOffset(r.w, tw), r.y + qtCenterOffset(r.h, th), tw, th},
                             theme.color("colOnSecondaryContainer"));
    }
}

class DisplaysPage : public FormPage {
public:
    static constexpr int kConfirmSeconds = 15;

    DisplaysPage(const SettingsEnv& env, SettingsHost& host) : FormPage(env, host, {}), tr_(translator(env)) {
        monitors_ = parseMonitorsJson(host.hyprRequest ? host.hyprRequest("j/monitors all") : std::string());
        if (monitors_.size() > 16) monitors_.resize(16);
        resetDraft(env.config.find("hyprland.monitors"));
        setItems(build());
    }

    ~DisplaysPage() override {
        // Unconfirmed settings do not outlive the page.
        if (deadline_) revert();
    }

    int timeoutMs(Clock::time_point now) const override {
        int t = FormPage::timeoutMs(now);
        if (deadline_) {
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(*deadline_ - now).count();
            const int next = static_cast<int>(std::max<long long>(0, left % 1000)) + 1;
            t = t < 0 ? next : std::min(t, next);
        }
        return t;
    }

    bool tick(Clock::time_point now) override {
        bool redraw = FormPage::tick(now);
        if (deadline_) {
            if (now >= *deadline_) {
                revert();
                message_ = tr_("Not confirmed: the previous display settings are back.");
            }
            redraw = true;
        }
        return redraw;
    }

    bool animating() const override { return FormPage::animating(); }

private:
    void resetDraft(const json* rules) {
        draft_.clear();
        for (const MonitorInfo& m : monitors_) {
            MonitorRule r{m.name, m.currentMode(), std::to_string(m.x) + "x" + std::to_string(m.y), m.scale, m.transform,
                          m.disabled, m.mirrorOf};
            if (rules && rules->is_array()) {
                for (const json& entry : *rules) {
                    if (!entry.is_object() || entry.value("output", std::string()) != m.name) continue;
                    SettingsStore tmp;
                    tmp.root() = json{{"hyprland", {{"monitors", json::array({entry})}}}};
                    const std::vector<MonitorRule> parsed = monitorRules(tmp);
                    if (!parsed.empty()) r = parsed[0];
                }
            }
            draft_.push_back(r);
        }
    }

    json draftJson() const {
        json list = json::array();
        for (const MonitorRule& r : draft_) list.push_back(monitorRuleJson(r));
        return list;
    }

    void apply() {
        if (std::all_of(draft_.begin(), draft_.end(), [](const MonitorRule& r) { return r.disabled; })) {
            message_ = tr_("At least one display has to stay on.");
            return;
        }
        // A clone needs a source that is on and shows its own picture.
        for (const MonitorRule& r : draft_) {
            if (r.disabled || r.mirror.empty()) continue;
            for (const MonitorRule& source : draft_) {
                if (source.output != r.mirror || (!source.disabled && source.mirror.empty())) continue;
                message_ = fill(tr_("%1 has to be on, and not a clone itself, to be cloned."), source.output);
                return;
            }
        }
        if (!host_.setValue) return;
        if (!deadline_) {
            const json* before = env_.config.find("hyprland.monitors");
            previous_ = before ? *before : json();
        }
        host_.setValue("hyprland.monitors", draftJson());
        deadline_ = Clock::now() + std::chrono::seconds(kConfirmSeconds);
        message_.clear();
    }

    void keep() {
        deadline_.reset();
        message_ = tr_("Display settings kept.");
    }

    void revert() {
        deadline_.reset();
        if (host_.setValue) host_.setValue("hyprland.monitors", previous_);
        resetDraft(previous_.is_array() ? &previous_ : nullptr);
        if (!previous_.is_array()) {
            // No rules before: back to what Hyprland reported when the page opened.
            resetDraft(nullptr);
        }
    }

    std::string countdown() const {
        if (!deadline_) return message_;
        const auto left = std::chrono::duration_cast<std::chrono::seconds>(*deadline_ - Clock::now()).count() + 1;
        return fill(tr_("Keep these display settings? Going back in %1 s."), std::to_string(std::max<long long>(0, left)));
    }

    std::vector<FormItem> build() {
        std::vector<FormItem> page = wiringNotice(env_, tr_);
        if (monitors_.empty()) {
            page.push_back(formNotice("info", tr_("Hyprland reported no displays.")));
            return page;
        }
        page.push_back(formSection("monitor", tr_("Arrangement"),
                                   {formCustom(std::make_shared<Arrangement>(env_, monitors_, draft_))}));
        std::vector<FormOption> scales;
        for (double s : {0.5, 0.75, 1.0, 1.25, 1.333333, 1.5, 1.6, 1.666667, 1.75, 2.0, 2.5, 3.0}) {
            char buf[16];
            std::snprintf(buf, sizeof buf, "%g", std::round(s * 100) / 100);
            scales.push_back({"", std::string(buf) + "\u00d7", s});
        }
        const std::vector<FormOption> rotations{{"", tr_("Normal"), 0},       {"", tr_("90\u00b0"), 1},
                                                {"", tr_("180\u00b0"), 2},    {"", tr_("270\u00b0"), 3},
                                                {"", tr_("Flipped"), 4},      {"", tr_("Flipped, 90\u00b0"), 5},
                                                {"", tr_("Flipped, 180\u00b0"), 6}, {"", tr_("Flipped, 270\u00b0"), 7}};
        for (size_t i = 0; i < monitors_.size(); ++i) {
            const MonitorInfo& m = monitors_[i];
            MonitorRule* rule = &draft_[i];
            auto setter = [this, i](auto fn) {
                return [this, i, fn](const json& v, const Write&) {
                    fn(draft_[i], v);
                    message_.clear();
                };
            };
            FormItem enabled = formSwitch("power_settings_new", tr_("On"), "");
            enabled.current = [rule](const SettingsStore&) { return json(!rule->disabled); };
            enabled.select = setter([](MonitorRule& r, const json& v) { r.disabled = !v.get<bool>(); });

            std::vector<FormOption> modes;
            for (const std::string& mode : m.modes) modes.push_back({"", modeLabel(mode), mode});
            if (std::none_of(modes.begin(), modes.end(), [&](const FormOption& o) { return o.value == rule->mode; })) {
                modes.insert(modes.begin(), {"", modeLabel(rule->mode), rule->mode});
            }
            FormItem mode = formComboBox("aspect_ratio", "", modes);
            mode.current = [rule](const SettingsStore&) { return json(rule->mode); };
            mode.select = setter([](MonitorRule& r, const json& v) { r.mode = v.get<std::string>(); });

            std::vector<FormOption> scaleOptions = scales;
            if (std::none_of(scaleOptions.begin(), scaleOptions.end(),
                             [&](const FormOption& o) { return std::abs(o.value.get<double>() - rule->scale) < 0.005; })) {
                char buf[16];
                std::snprintf(buf, sizeof buf, "%g", rule->scale);
                scaleOptions.push_back({"", std::string(buf) + "\u00d7", rule->scale});
            }
            FormItem scale = formComboBox("zoom_in", "", scaleOptions);
            scale.current = [rule, scaleOptions](const SettingsStore&) {
                for (const FormOption& o : scaleOptions) {
                    if (std::abs(o.value.get<double>() - rule->scale) < 0.005) return o.value;
                }
                return json(rule->scale);
            };
            scale.select = setter([](MonitorRule& r, const json& v) { r.scale = v.get<double>(); });

            FormItem rotation = formComboBox("screen_rotation", "", rotations);
            rotation.current = [rule](const SettingsStore&) { return json(rule->transform); };
            rotation.select = setter([](MonitorRule& r, const json& v) { r.transform = v.get<int>(); });

            const MonitorInfo* info = &m;
            FormItem x = formSpin("arrow_range", tr_("X"), "", -32768, 32768, 10);
            x.current = [rule, info](const SettingsStore&) { return json(parsePosition(rule->position, *info).first); };
            x.select = [this, i](const json& v, const Write&) {
                const auto pos = parsePosition(draft_[i].position, monitors_[i]);
                draft_[i].position = std::to_string(static_cast<int>(v.get<double>())) + "x" + std::to_string(pos.second);
                message_.clear();
            };
            FormItem y = formSpin("height", tr_("Y"), "", -32768, 32768, 10);
            y.current = [rule, info](const SettingsStore&) { return json(parsePosition(rule->position, *info).second); };
            y.select = [this, i](const json& v, const Write&) {
                const auto pos = parsePosition(draft_[i].position, monitors_[i]);
                draft_[i].position = std::to_string(pos.first) + "x" + std::to_string(static_cast<int>(v.get<double>()));
                message_.clear();
            };

            std::vector<FormOption> sources{{"", tr_("Own picture"), ""}};
            for (const MonitorInfo& other : monitors_) {
                if (other.name != m.name) sources.push_back({"", fill(tr_("Copy of %1"), other.name), other.name});
            }
            // A source that is not plugged in right now still shows as chosen.
            if (std::none_of(sources.begin(), sources.end(), [&](const FormOption& o) { return o.value == rule->mirror; })) {
                sources.push_back({"", fill(tr_("Copy of %1"), rule->mirror), rule->mirror});
            }
            FormItem clone = formComboBox("content_copy", "", sources);
            clone.current = [rule](const SettingsStore&) { return json(rule->mirror); };
            clone.select = setter([](MonitorRule& r, const json& v) { r.mirror = v.get<std::string>(); });
            const auto ownPicture = [rule](const SettingsStore&) { return !rule->disabled && rule->mirror.empty(); };

            std::vector<FormItem> body{
                enabled,
                when(formSubsection(tr_("Clone screen"), {clone}),
                     [rule, many = monitors_.size() > 1](const SettingsStore&) {
                         return !rule->disabled && (many || !rule->mirror.empty());
                     }),
                when(formSubsection(tr_("Resolution and refresh rate"), {mode}),
                     [rule](const SettingsStore&) { return !rule->disabled; }),
                when(formRow(true, {formSubsection(tr_("Scale"), {scale}), formSubsection(tr_("Rotation"), {rotation})}),
                     [rule](const SettingsStore&) { return !rule->disabled; }),
            };
            if (monitors_.size() > 1) {
                // Next to another display: the first other one that is on.
                const size_t other = i == 0 ? 1 : 0;
                const std::string otherName = monitors_[other].name;
                FormItem place = formSelection("", {{"west", fill(tr_("Left of %1"), otherName), "left"},
                                                    {"east", fill(tr_("Right of %1"), otherName), "right"},
                                                    {"north", fill(tr_("Above %1"), otherName), "above"},
                                                    {"south", fill(tr_("Below %1"), otherName), "below"}});
                place.current = [this, i, other](const SettingsStore&) {
                    const Box a = logicalBox(draft_[i], monitors_[i]);
                    const Box b = logicalBox(draft_[other], monitors_[other]);
                    if (a.x == b.x - a.w && a.y == b.y) return json("left");
                    if (a.x == b.x + b.w && a.y == b.y) return json("right");
                    if (a.y == b.y - a.h && a.x == b.x) return json("above");
                    if (a.y == b.y + b.h && a.x == b.x) return json("below");
                    return json();
                };
                place.select = [this, i, other](const json& v, const Write&) {
                    const Box a = logicalBox(draft_[i], monitors_[i]);
                    const Box b = logicalBox(draft_[other], monitors_[other]);
                    double nx = b.x, ny = b.y;
                    if (v == "left") nx = b.x - a.w;
                    else if (v == "right") nx = b.x + b.w;
                    else if (v == "above") ny = b.y - a.h;
                    else ny = b.y + b.h;
                    draft_[i].position = std::to_string(static_cast<int>(std::lround(nx))) + "x" +
                                         std::to_string(static_cast<int>(std::lround(ny)));
                    message_.clear();
                };
                body.push_back(when(formSubsection(tr_("Position"), {place, formRow(true, {x, y})}), ownPicture));
            } else {
                body.push_back(when(formSubsection(tr_("Position"), {formRow(true, {x, y})}), ownPicture));
            }
            std::string title = m.name;
            if (!m.description.empty()) title += " \u00b7 " + m.description;
            page.push_back(formSection(m.focused ? "desktop_windows" : "monitor", title, std::move(body)));
        }
        const auto pending = [this](const SettingsStore&) { return deadline_.has_value(); };
        const auto idle = [this](const SettingsStore&) { return !deadline_.has_value(); };
        FormItem applyButton = formButton("check", tr_("Apply"), [this] { apply(); });
        FormItem resetButton = formButton("undo", tr_("Discard changes"), [this] {
            resetDraft(env_.config.find("hyprland.monitors"));
            message_.clear();
        });
        FormItem defaultsButton = formButton("restart_alt", tr_("Use Hyprland's own"), [this] {
            // Drop codenamemeep's rules: monitors.lua and Hyprland's defaults decide again.
            if (!host_.setValue) return;
            if (!deadline_) {
                const json* before = env_.config.find("hyprland.monitors");
                previous_ = before ? *before : json();
            }
            host_.setValue("hyprland.monitors", nullptr);
            deadline_ = Clock::now() + std::chrono::seconds(kConfirmSeconds);
        });
        FormItem keepButton = formButton("done_all", tr_("Keep"), [this] { keep(); });
        keepButton.notice = true;
        FormItem revertButton = formButton("history", tr_("Go back now"), [this] {
            revert();
            message_ = tr_("The previous display settings are back.");
        });
        page.push_back(formSection(
            "tune", tr_("Changes"),
            {showIf(formPlainRow({applyButton, resetButton, defaultsButton}), idle),
             showIf(formPlainRow({keepButton, revertButton}), pending),
             dynamicText(env_, [this] { return countdown(); }, false),
             formHint(tr_("Unless kept within 15 s, applied settings go back on their own.")),
             formHint(tr_("A clone runs at the rate of the faster of the two displays.")),
             formHint(tr_("Saved in ~/.config/hypr/codenamemeep/settings.lua (after monitors.lua)."))}));
        return page;
    }

    SettingsTr tr_;
    std::vector<MonitorInfo> monitors_;
    std::vector<MonitorRule> draft_;
    json previous_;
    std::optional<Clock::time_point> deadline_;
    std::string message_;
};

// ------------------------------------------------------------------ Keybinds

// Every bind Hyprland has: keys and what they do, filtered as you type.
class BindTable : public FormCustom {
public:
    static constexpr double kRow = 30;
    static constexpr size_t kMaxRows = 500;

    BindTable(const SettingsEnv& env, const std::vector<BindInfo>& binds, const std::string& filter)
        : env_(env), binds_(binds), filter_(filter) {}

    double layout(FormItem& item, double x, double y, double width, const FormContext&) override {
        shown_.clear();
        std::string needle = filter_;
        for (char& c : needle) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        for (const BindInfo& b : binds_) {
            if (!needle.empty()) {
                std::string hay = b.keys + " " + b.description + " " + b.dispatcher;
                for (char& c : hay) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (hay.find(needle) == std::string::npos) continue;
            }
            shown_.push_back(&b);
            if (shown_.size() >= kMaxRows) break;
        }
        const double h = std::max<double>(kRow, shown_.size() * kRow);
        item.rect = {x, y, width, h};
        return h;
    }

    void draw(cairo_t* cr, const FormItem& item, FormContext&) override {
        const Theme& theme = env_.theme;
        const TextMeasurer& m = env_.measurer;
        double clipY1 = 0, clipY2 = 0, cx1 = 0, cx2 = 0;
        cairo_clip_extents(cr, &cx1, &clipY1, &cx2, &clipY2);
        const double keysW = std::min(300.0, item.rect.w * 0.42);
        if (shown_.empty()) {
            const std::string text = "\u2014";
            const TextStyle style = styledText(theme, text, theme.pixelSize.small);
            drawTextOnQtBaseline(cr, m, text, style, {item.rect.x + 8, item.rect.y, m.naturalWidth(text, style), kRow},
                                 theme.color("colSubtext"));
            return;
        }
        for (size_t i = 0; i < shown_.size(); ++i) {
            const Rect row{item.rect.x, item.rect.y + i * kRow, item.rect.w, kRow};
            if (row.bottom() < clipY1 || row.y > clipY2) continue;
            if (i % 2 == 0) fillRounded(cr, row, theme.rounding.small, theme.color("colLayer2"));
            const BindInfo& b = *shown_[i];
            TextStyle keyStyle{theme.fontFamily.monospace, static_cast<double>(theme.pixelSize.smaller), ""};
            const double kh = textHeight(m, keyStyle);
            drawTextOnQtBaseline(cr, m, b.keys, keyStyle,
                                 {row.x + 10, row.y + qtCenterOffset(kRow, kh), std::min(keysW - 16, m.naturalWidth(b.keys, keyStyle)), kh},
                                 theme.color("colOnLayer1"));
            std::string what = b.description;
            if (what.empty()) what = b.dispatcher.empty() ? std::string("\u2014") : b.dispatcher;
            const TextStyle style = styledText(theme, what, theme.pixelSize.small);
            const double th = textHeight(m, style);
            cairo_save(cr);
            cairo_rectangle(cr, row.x + keysW, row.y, row.w - keysW - 8, kRow);
            cairo_clip(cr);
            drawTextOnQtBaseline(cr, m, what, style, {row.x + keysW, row.y + qtCenterOffset(kRow, th), m.naturalWidth(what, style), th},
                                 theme.color("colSubtext"));
            cairo_restore(cr);
        }
    }

private:
    const SettingsEnv& env_;
    const std::vector<BindInfo>& binds_;
    const std::string& filter_;
    std::vector<const BindInfo*> shown_;
};

class KeybindsPage : public FormPage {
public:
    KeybindsPage(const SettingsEnv& env, SettingsHost& host) : FormPage(env, host, {}), tr_(translator(env)) {
        loadBinds();
        setItems(build());
    }

protected:
    double layoutColumn(double x, double y, double width) override {
        if (rebuild_) {
            rebuild_ = false;
            setItems(build());
        }
        return FormPage::layoutColumn(x, y, width);
    }

private:
    struct Draft {
        std::string keys;
        std::string action = "exec";
        std::string command;
        std::string shell = "overviewWorkspacesToggle";
        std::string description;
    };

    void loadBinds() {
        binds_ = parseBindList(host_.hyprRequest ? host_.hyprRequest("j/binds") : std::string());
        if (binds_.size() > 2000) binds_.resize(2000);
        std::stable_sort(binds_.begin(), binds_.end(), [](const BindInfo& a, const BindInfo& b) {
            return a.description.empty() < b.description.empty();
        });
    }

    void add() {
        UserBind bind{normalizeBindKeys(draft_.keys), draft_.action,
                      draft_.action == "exec" ? draft_.command : draft_.action == "shell" ? draft_.shell : "",
                      draft_.description};
        const std::string why = checkUserBind(bind);
        if (!why.empty()) {
            error_ = tr_(why.c_str());
            return;
        }
        json list = json::array();
        if (const json* current = env_.config.find("hyprland.binds"); current && current->is_array()) list = *current;
        if (list.size() >= 200) {
            error_ = tr_("That is a lot of keybinds: remove some first.");
            return;
        }
        list.push_back(userBindJson(bind));
        if (host_.setValue) host_.setValue("hyprland.binds", list);
        error_.clear();
        added_ = fill(tr_("Added %1. Hyprland picks it up in a moment."), bind.keys);
        draft_ = Draft{};
        rebuild_ = true;
    }

    void remove(size_t index) {
        const json* current = env_.config.find("hyprland.binds");
        if (!current || !current->is_array() || index >= current->size()) return;
        json list = *current;
        list.erase(list.begin() + static_cast<long>(index));
        if (host_.setValue) host_.setValue("hyprland.binds", list);
        added_.clear();
        rebuild_ = true;
    }

    std::vector<FormItem> build() {
        std::vector<FormItem> page = wiringNotice(env_, tr_);
        const SettingsStore& config = env_.config;

        // Layout switching.
        std::vector<FormOption> switches;
        for (const LayoutSwitchOption& o : layoutSwitchOptions()) switches.push_back({"", tr_(o.label), o.value});
        std::string liveSwitch;
        for (const std::string& opt : splitList(env_.kbOptions)) {
            if (opt.compare(0, 4, "grp:") == 0) liveSwitch = opt;
        }
        if (!liveSwitch.empty() && std::none_of(switches.begin(), switches.end(),
                                                [&](const FormOption& o) { return o.value == liveSwitch; })) {
            switches.push_back({"", liveSwitch, liveSwitch});
        }
        FormItem layoutSwitch = formComboBox("swap_horiz", "hyprland.input.layoutSwitch", switches);
        layoutSwitch.current = [liveSwitch](const SettingsStore& c) {
            const json* v = c.find("hyprland.input.layoutSwitch");
            return v && v->is_string() ? *v : json(liveSwitch);
        };
        const std::string liveOptions = env_.kbOptions;
        layoutSwitch.select = [liveOptions, &config](const json& v, const Write& write) {
            // The other xkb options (caps:escape, ...) stay as they are.
            if (unset(config, "hyprland.input.kbOptions")) write("hyprland.input.kbOptions", mergeKbOptions(liveOptions, ""));
            write("hyprland.input.layoutSwitch", v);
        };
        page.push_back(formSection(
            "keyboard", tr_("Keyboard layouts"),
            {formSubsection(tr_("Keys that switch the layout"), {layoutSwitch}),
             formHint(tr_("The layouts themselves are set in General \u2192 Language. You can also click the layout "
                          "in the bar."))}));

        // Adding.
        std::vector<FormOption> actions;
        for (const BindActionInfo& a : bindActions()) actions.push_back({"", tr_(a.label), a.action});
        std::vector<FormOption> shells;
        for (const ShortcutSpec& s : portedShortcuts()) {
            const std::string name = s.name;
            if (name.find("Interrupt") != std::string::npos) continue;
            shells.push_back({"", name + " \u2014 " + s.description, name});
        }
        FormItem keys = formTextArea(tr_("Keys, e.g. SUPER + SHIFT + E"), "", false);
        keys.current = [this](const SettingsStore&) { return json(draft_.keys); };
        keys.select = [this](const json& v, const Write&) { draft_.keys = v.get<std::string>(); };
        FormItem action = formComboBox("bolt", "", actions);
        action.current = [this](const SettingsStore&) { return json(draft_.action); };
        action.select = [this](const json& v, const Write&) { draft_.action = v.get<std::string>(); };
        FormItem command = formTextArea(tr_("Command to run, e.g. kitty -1 btop"), "", false);
        command.current = [this](const SettingsStore&) { return json(draft_.command); };
        command.select = [this](const json& v, const Write&) { draft_.command = v.get<std::string>(); };
        FormItem shell = formComboBox("widgets", "", shells);
        shell.current = [this](const SettingsStore&) { return json(draft_.shell); };
        shell.select = [this](const json& v, const Write&) { draft_.shell = v.get<std::string>(); };
        FormItem description = formTextArea(tr_("Description (shown in the cheat sheet; optional)"), "", false);
        description.current = [this](const SettingsStore&) { return json(draft_.description); };
        description.select = [this](const json& v, const Write&) { draft_.description = v.get<std::string>(); };
        page.push_back(formSection(
            "add_circle", tr_("Add a keybind"),
            {keys, formSubsection(tr_("Action"), {action}),
             showIf(command, [this](const SettingsStore&) { return draft_.action == "exec"; }),
             showIf(formSubsection(tr_("Shell shortcut"), {shell}),
                    [this](const SettingsStore&) { return draft_.action == "shell"; }),
             description, dynamicText(env_, [this] { return error_; }, true),
             dynamicText(env_, [this] { return added_; }, false),
             formPlainRow({formButton("add", tr_("Add keybind"), [this] { add(); })}),
             formHint(tr_("Modifiers: SUPER, SHIFT, CTRL, ALT. Keys: E, Return, Space, F5, XF86AudioPlay\u2026"))}));

        // The user's own.
        std::vector<FormItem> mine;
        const std::vector<UserBind> binds = userBinds(config);
        for (size_t i = 0; i < binds.size(); ++i) {
            const UserBind& b = binds[i];
            std::string what = b.description;
            if (what.empty()) what = b.action == "exec" ? b.arg : b.action == "shell" ? b.arg : b.action;
            FormItem label = formLabel(b.keys + "  \u2192  " + what);
            mine.push_back(formRow(false, {label, formSpacer(),
                                           notFilling(formButton("delete", tr_("Remove"), [this, i] { remove(i); }))}));
        }
        if (mine.empty()) mine.push_back(formHint(tr_("None yet.")));
        page.push_back(formSection("person", tr_("Your keybinds"), std::move(mine)));

        // Everything Hyprland has.
        FormItem search = formTextArea(tr_("Search keybinds"), "", false);
        search.current = [this](const SettingsStore&) { return json(filter_); };
        search.select = [this](const json& v, const Write&) { filter_ = v.get<std::string>(); };
        page.push_back(formSection(
            "list", fill(tr_("All keybinds (%1)"), std::to_string(binds_.size())),
            {search, formCustom(std::make_shared<BindTable>(env_, binds_, filter_)),
             formHint(tr_("Built-in ones are in codenamemeep/keybinds.lua; hl.unbind one in user.lua to change it."))}));
        return page;
    }

    SettingsTr tr_;
    std::vector<BindInfo> binds_;
    Draft draft_;
    std::string error_;
    std::string added_;
    std::string filter_;
    bool rebuild_ = false;
};

}  // namespace

std::unique_ptr<SettingsPage> makeDisplaysPage(const SettingsEnv& env, SettingsHost& host) {
    return std::make_unique<DisplaysPage>(env, host);
}

std::unique_ptr<SettingsPage> makeKeybindsPage(const SettingsEnv& env, SettingsHost& host) {
    return std::make_unique<KeybindsPage>(env, host);
}

}  // namespace codenamemeep
