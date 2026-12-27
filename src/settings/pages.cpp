// The Settings pages other than Interface and About, from modules/settings/
// QuickConfig, GeneralConfig, BarConfig, BackgroundConfig, ServicesConfig and
// AdvancedConfig.qml. The AI/Gemini parts are left out, as dot-changes'
// ai-removal.txt removed them from the rice: General's "Generate translation
// with Gemini" and AI policy, Services' system prompt, Background's "Auto
// styling with Gemini" (and Interface's translator toggle).
#include "settings/pages.h"
#include "overlay/floatingimage.h"  // shellSingleQuoteEscape

#include <cairo.h>

#include <algorithm>
#include <cmath>

#include "foundation/i18n.h"
#include "settings/hyprpages.h"
#include "overlay/util.h"  // cell, textHeight
#include "sidebar/converter.h"
#include "ui/image.h"

namespace codenamemeep {

namespace {

using Tr = std::function<std::string(const char*)>;
using Write = std::function<void(const std::string&, const json&)>;

FormPredicate isTrue(std::string key) {
    return [key = std::move(key)](const SettingsStore& c) { return c.getBool(key); };
}

FormItem withTooltip(FormItem item, std::string tooltip) {
    item.tooltip = std::move(tooltip);
    return item;
}

FormItem filling(FormItem item, bool fill) {
    item.fillWidth = fill;
    return item;
}

// (bar.bottom ? 1 : 0) | (bar.vertical ? 2 : 0), written back bit by bit.
FormItem barPosition(const Tr& tr) {
    FormItem item = formSelection("bar.bottom", {{"arrow_upward", tr("Top"), 0},
                                                 {"arrow_back", tr("Left"), 2},
                                                 {"arrow_downward", tr("Bottom"), 1},
                                                 {"arrow_forward", tr("Right"), 3}});
    item.current = [](const SettingsStore& c) {
        return json((c.getBool("bar.bottom") ? 1 : 0) | (c.getBool("bar.vertical") ? 2 : 0));
    };
    item.select = [](const json& v, const Write& write) {
        const int bits = v.get<int>();
        write("bar.bottom", (bits & 1) != 0);
        write("bar.vertical", (bits & 2) != 0);
    };
    return item;
}

FormItem cornerStyle(const Tr& tr) {
    return formSelection("bar.cornerStyle",
                         {{"line_curve", tr("Hug"), 0}, {"page_header", tr("Float"), 1}, {"toolbar", tr("Rect"), 2}});
}

// ------------------------------------------------------------------ Quick

// The "Wallpaper & Colors" row: the 340 x 200 wallpaper preview, and beside
// it the random wallpaper buttons (weeb policy 1), "Choose file" with its
// Ctrl Super + T keys, and the Light/Dark buttons filling the rest.
class WallpaperRow : public FormCustom {
public:
    WallpaperRow(const SettingsEnv& env, SettingsHost& host, Tr tr) : env_(env), host_(host), tr_(std::move(tr)) {}
    ~WallpaperRow() override {
        if (image_) cairo_surface_destroy(image_);
    }

    double layout(FormItem& item, double x, double y, double width, const FormContext&) override {
        preview_ = {x, y, 340, 200};
        const double cx = x + 340 + 5;  // RowLayout spacing
        const double cw = width - 340 - 5;
        buttons_.clear();
        double by = y;
        if (env_.config.getInt("policies.weeb") == 1) {
            buttons_.push_back({{cx, by, cw, 35}, 0});
            by += 40;
            buttons_.push_back({{cx, by, cw, 35}, 1});
            by += 40;
        }
        buttons_.push_back({{cx, by, cw, 35}, 2});
        by += 40;
        // The Light/Dark row fills what is left of the 200 px.
        const double h = std::max(0.0, y + 200 - by);
        const double half = (cw - 5) / 2;
        light_ = {cx, by, half, h};
        dark_ = {cx + half + 5, by, half, h};
        item.rect = {x, y, width, 200};
        return 200;
    }

    int hit(const FormItem&, double x, double y) const override {
        for (const auto& b : buttons_) {
            if (b.rect.contains(x, y)) return b.kind;
        }
        if (light_.contains(x, y)) return 3;
        if (dark_.contains(x, y)) return 4;
        return -1;
    }

    std::string tooltip(const FormItem&, int part) const override {
        if (part == 0) return tr_("Random SFW Anime wallpaper from Konachan\nImage is saved to ~/Pictures/Wallpapers");
        if (part == 1) return tr_("Random osu! seasonal background\nImage is saved to ~/Pictures/Wallpapers");
        if (part == 2) return tr_("Pick wallpaper image on your system");
        return {};
    }

    void click(FormItem&, int part, FormContext&) override {
        if (!host_.run) return;
        const std::string scripts = (env_.shellDir / "scripts").string();
        const std::string switchwall = scripts + "/colors/switchwall.sh";
        if (part == 0 || part == 1) {
            if (running_) return;  // enabled: !randomWallProc.running
            host_.run({"bash", "-c", "'" + shellSingleQuoteEscape(scripts + (part == 0 ? "/colors/random/random_konachan_wall.sh"
                                                                 : "/colors/random/random_osu_wall.sh")) + "'"});
        } else if (part == 2) {
            host_.run({switchwall});
        } else if (part == 3 || part == 4) {
            host_.run({"bash", "-c", "'" + shellSingleQuoteEscape(switchwall) + "' --mode " + (part == 4 ? "dark" : "light") + " --noswitch"});
        }
    }

    void draw(cairo_t* cr, const FormItem&, FormContext& ctx) override {
        const Theme& theme = env_.theme;
        const TextMeasurer& m = env_.measurer;
        drawPreview(cr);
        const Color onSecondary = theme.color("colOnSecondaryContainer");
        for (const auto& b : buttons_) {
            const bool hov = ctx.hoveredPart == b.kind;
            const bool down = ctx.pressedPart == b.kind;
            const Color rest = theme.color("colLayer2");
            ctx.fx.rippleButton(cr, ctx.key + b.kind * 4, b.rect, theme.rounding.small, rest,
                                hov ? theme.color("colLayer1Hover") : rest, theme.color("colLayer1Active"), down,
                                ctx.pressX, ctx.pressY, theme);
            const char* icon = b.kind == 2 ? "wallpaper" : "ifl";
            const TextStyle symbol = materialSymbol(theme, theme.pixelSize.larger, 1);
            const double sw = qtSymbolWidth(m, icon, symbol);
            const double sh = textHeight(m, symbol);
            drawTextOnQtBaseline(cr, m, icon, symbol, {b.rect.x + 10, b.rect.y + qtCenterOffset(35, sh), sw, sh},
                                 onSecondary);
            double tx = b.rect.x + 10 + cell(sw) + 5;
            const std::string text = b.kind == 0   ? tr_("Random: Konachan")
                                     : b.kind == 1 ? tr_("Random: osu! seasonal")
                                                   : tr_("Choose file");
            const TextStyle style = styledText(theme, text, theme.pixelSize.small);
            const double th = textHeight(m, style);
            drawTextOnQtBaseline(cr, m, text, style, {tx, b.rect.y + qtCenterOffset(35, th), m.naturalWidth(text, style), th},
                                 onSecondary);
            if (b.kind == 2) {
                // RowLayout { spacing: 10; text; RowLayout { spacing: 3; Ctrl, Super, "+", T } }
                tx += cell(m.naturalWidth(text, style)) + 10;
                const std::string superKey = env_.config.getString("cheatsheet.superKey", "\U000F05B3");
                tx = drawKey(cr, "Ctrl", tx, b.rect) + 3;
                tx = drawKey(cr, superKey, tx, b.rect) + 3;
                const TextStyle plus = styledText(theme, "+", theme.pixelSize.small);
                drawTextOnQtBaseline(cr, m, "+", plus, {tx, b.rect.y + qtCenterOffset(35, th), m.naturalWidth("+", plus), th},
                                     theme.m3("m3onBackground"));
                tx += cell(m.naturalWidth("+", plus)) + 3;
                drawKey(cr, "T", tx, b.rect);
            }
        }
        // SmallLightDarkPreferenceButton: toggled when it is the current mode.
        for (int i = 0; i < 2; ++i) {
            const bool dark = i == 1;
            const Rect& r = dark ? dark_ : light_;
            const bool toggled = theme.m3colors.darkmode == dark;
            const bool hov = ctx.hoveredPart == 3 + i;
            const bool down = ctx.pressedPart == 3 + i;
            const Color rest = toggled ? theme.color("colPrimary") : theme.color("colLayer2");
            const Color hover = toggled ? theme.color("colPrimaryHover") : theme.color("colLayer1Hover");
            ctx.fx.rippleButton(cr, ctx.key + 20 + i * 4, r, theme.rounding.small, rest, hov ? hover : rest,
                                toggled ? theme.color("colPrimaryActive") : theme.color("colLayer1Active"), down, ctx.pressX,
                                ctx.pressY, theme);
            const Color fg = toggled ? theme.color("colOnPrimary") : theme.color("colOnLayer2");
            const TextStyle symbol = materialSymbol(theme, 30, 0);
            const char* icon = dark ? "dark_mode" : "light_mode";
            const std::string text = dark ? tr_("Dark") : tr_("Light");
            const TextStyle style = styledText(theme, text, theme.pixelSize.smaller);
            const double sw = qtSymbolWidth(m, icon, symbol);
            const double sh = textHeight(m, symbol);
            const double tw = m.naturalWidth(text, style);
            const double th = textHeight(m, style);
            const double top = r.y + qtCenterOffset(r.h, sh + th);
            drawTextOnQtBaseline(cr, m, icon, symbol, {r.x + qtCenterOffset(r.w, sw), top, sw, sh}, fg);
            drawTextOnQtBaseline(cr, m, text, style, {r.x + qtCenterOffset(r.w, cell(tw)), top + sh, tw, th}, fg);
        }
    }

private:
    struct Button {
        Rect rect;
        int kind;  // 0 Konachan, 1 osu!, 2 choose file
    };

    // KeyboardKey: a 1 px border (colOnLayer0) with 2 px more at the bottom,
    // the monospace key on surfaceContainerLow; returns its right edge.
    double drawKey(cairo_t* cr, const std::string& key, double x, const Rect& button) const {
        const Theme& theme = env_.theme;
        const TextMeasurer& m = env_.measurer;
        TextStyle style{theme.fontFamily.monospace, static_cast<double>(theme.pixelSize.smaller), ""};
        const double tw = cell(m.naturalWidth(key, style));
        const double th = textHeight(m, style);
        const double w = tw + 12 + 2;
        const double h = th + 2 + 2 + 2;
        const Rect r{x, button.y + qtCenterOffset(button.h, h), w, h};
        fillRounded(cr, r, 5, theme.color("colOnLayer0"));
        const Rect face{r.x + 1, r.y + 1, r.w - 2, r.h - 4};
        fillRounded(cr, face, 4, theme.m3("m3surfaceContainerLow"));
        drawTextOnQtBaseline(cr, m, key, style, {face.x + qtCenterOffset(face.w, tw), face.y + qtCenterOffset(face.h, th), tw, th},
                             theme.m3("m3onBackground"));
        return r.right();
    }

    // StyledImage (PreserveAspectCrop) under a rounded mask; decoded once per
    // path, at the size shown.
    void drawPreview(cairo_t* cr) {
        const std::string path = env_.config.getString("background.wallpaperPath");
        cairo_matrix_t mtx;
        cairo_get_matrix(cr, &mtx);
        const double scale = std::max(1.0, mtx.xx);
        if (path != imagePath_ || scale != imageScale_) {
            if (image_) cairo_surface_destroy(image_);
            image_ = nullptr;
            imagePath_ = path;
            imageScale_ = scale;
            if (!path.empty()) image_ = cropped(path, scale);
        }
        if (!image_) return;
        cairo_save(cr);
        roundedRect(cr, preview_, env_.theme.rounding.normal);
        cairo_clip(cr);
        cairo_translate(cr, preview_.x, preview_.y);
        cairo_scale(cr, 1 / scale, 1 / scale);
        cairo_set_source_surface(cr, image_, 0, 0);
        cairo_paint(cr);
        cairo_restore(cr);
    }

    cairo_surface_t* cropped(const std::string& path, double scale) const {
        const int w = static_cast<int>(std::ceil(340 * scale));
        const int h = static_cast<int>(std::ceil(200 * scale));
        // Decoded to fit 4 times the box (enough to cover it at any common aspect).
        cairo_surface_t* full = decodeImageFile(path, w * 4, h * 4);
        if (!full) return nullptr;
        const double iw = cairo_image_surface_get_width(full);
        const double ih = cairo_image_surface_get_height(full);
        cairo_surface_t* out = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
        cairo_t* c = cairo_create(out);
        const double s = std::max(w / iw, h / ih);
        cairo_translate(c, (w - iw * s) / 2, (h - ih * s) / 2);
        cairo_scale(c, s, s);
        cairo_set_source_surface(c, full, 0, 0);
        cairo_pattern_set_filter(cairo_get_source(c), CAIRO_FILTER_GOOD);
        cairo_paint(c);
        cairo_destroy(c);
        cairo_surface_destroy(full);
        return out;
    }

    const SettingsEnv& env_;
    SettingsHost& host_;
    Tr tr_;
    Rect preview_;
    std::vector<Button> buttons_;
    Rect light_;
    Rect dark_;
    bool running_ = false;
    std::string imagePath_;
    double imageScale_ = 0;
    cairo_surface_t* image_ = nullptr;
};

std::vector<FormItem> quickItems(const SettingsEnv& env, SettingsHost& host, const Tr& tr) {
    std::vector<FormItem> page;
    const auto paletteRun = [&host, &env] {
        if (host.run) host.run({"bash", "-c", "'" + shellSingleQuoteEscape((env.shellDir / "scripts/colors/switchwall.sh").string()) + "' --noswitch"});
    };
    FormItem palette = formSelection("appearance.palette.type", {{"", tr("Auto"), "auto"},
                                                                {"", tr("Content"), "scheme-content"},
                                                                {"", tr("Expressive"), "scheme-expressive"},
                                                                {"", tr("Fidelity"), "scheme-fidelity"},
                                                                {"", tr("Fruit Salad"), "scheme-fruit-salad"},
                                                                {"", tr("Monochrome"), "scheme-monochrome"},
                                                                {"", tr("Neutral"), "scheme-neutral"},
                                                                {"", tr("Rainbow"), "scheme-rainbow"},
                                                                {"", tr("Tonal Spot"), "scheme-tonal-spot"}});
    palette.select = [paletteRun](const json& v, const Write& write) {
        write("appearance.palette.type", v);
        paletteRun();
    };
    page.push_back(formSection("format_paint", tr("Wallpaper & Colors"),
                               {formCustom(std::make_shared<WallpaperRow>(env, host, tr)), palette,
                                accentItems(env, host, tr),
                                formSwitch("ev_shadow", tr("Transparency"), "appearance.transparency.enable")}));
    page.push_back(formSection(
        "screenshot_monitor", tr("Bar & screen"),
        {formRow(false, {formSubsection(tr("Bar position"), {barPosition(tr)}),
                         formSubsection(tr("Bar style"), {cornerStyle(tr)})}),
         formRow(false, {formSubsection(tr("Screen round corner"),
                                        {formSelection("appearance.fakeScreenRounding",
                                                       {{"close", tr("No"), 0},
                                                        {"check", tr("Yes"), 1},
                                                        {"fullscreen_exit", tr("When not fullscreen"), 2}})})})}));
    std::string notice = tr("Not all options are available in this app. You should also check the config file by hitting "
                            "the \"Config file\" button on the topleft corner or opening %1 manually.");
    const std::string shellConfig = env.configFile.string();
    if (const size_t at = notice.find("%1"); at != std::string::npos) notice.replace(at, 2, shellConfig);
    FormItem copy = formButton("content_copy", tr("Copy path"), [&host, shellConfig] {
        if (host.copyText) host.copyText(shellConfig);
    });
    copy.doneIcon = "check";
    copy.doneText = tr("Path copied");
    copy.notice = true;
    FormItem box = formNotice("info", notice);
    box.children = {formSpacer(), copy};
    page.push_back(box);
    return page;
}

// ------------------------------------------------------------------ General

std::vector<FormItem> generalItems(const SettingsEnv& env, SettingsHost& host, const Tr& tr) {
    std::vector<FormItem> page;
    page.push_back(formSection(
        "volume_up", tr("Audio"),
        {formSwitch("hearing", tr("Earbang protection"), "audio.protection.enable",
                    tr("Prevents abrupt increments and restricts volume limit")),
         when(formRow(false, {formSpin("arrow_warm_up", tr("Max allowed increase"), "audio.protection.maxAllowedIncrease",
                                       0, 100, 2),
                              formSpin("vertical_align_top", tr("Volume limit"), "audio.protection.maxAllowed", 0, 154, 2)}),
              isTrue("audio.protection.enable"))}));
    page.push_back(formSection(
        "battery_android_full", tr("Battery"),
        {formRow(true, {formSpin("warning", tr("Low warning"), "battery.low", 0, 100, 5),
                        formSpin("dangerous", tr("Critical warning"), "battery.critical", 0, 100, 5)}),
         filling(formRow(false, {withTooltip(filling(formSwitch("pause", tr("Automatic suspend"), "battery.automaticSuspend"), false),
                                             tr("Automatically suspends the system when battery is low")),
                                 when(formSpin("", tr("at"), "battery.suspend", 0, 100, 5), isTrue("battery.automaticSuspend"))}),
                 false),
         formRow(true, {formSpin("charger", tr("Full warning"), "battery.full", 0, 101, 5)})}));
    if (env.laptop) {
        page.push_back(formSection(
            "speed", tr("Power profile"),
            {formSelection("power.profile", {{"energy_savings_leaf", tr("Energy Saver"), "saver"},
                                             {"airwave", tr("Balanced"), "balanced"},
                                             {"local_fire_department", tr("Performance"), "performance"}}),
             formHint(tr("Energy Saver uses the integrated GPU, Performance the discrete one, Balanced lets each "
                         "app have its usual one. Open apps keep theirs; the desktop switches at the next login."))}));
    }

    std::vector<FormOption> languages{{"", tr("Auto (System)"), "auto"}};
    for (const std::string& lang : env.languages) languages.push_back({"", lang, lang});
    page.push_back(formSection(
        "language", tr("Language"),
        {formSubsection(tr("Interface Language"), {formComboBox("language", "language.ui", languages)},
                        tr("Select the language for the user interface.\n\"Auto\" will use your system's locale.")),
         keyboardLayoutItems(env, tr)}));

    page.push_back(formSection(
        "rule", tr("Policies"),
        {formRow(false, {formColumn({formLabel(tr("Weeb")),
                                     formSelection("policies.weeb", {{"close", tr("No"), 0},
                                                                     {"check", tr("Yes"), 1},
                                                                     {"ev_shadow", tr("Closet"), 2}})})})}));
    page.push_back(formSection("notification_sound", tr("Sounds"),
                               {formRow(true, {formSwitch("battery_android_full", tr("Battery"), "sounds.battery"),
                                               formSwitch("av_timer", tr("Pomodoro"), "sounds.pomodoro")})}));

    // The format also switches hyprlock.conf's $TIME and $TIME12, as the QML does.
    FormItem format = formSelection("time.format", {{"", tr("24h"), "hh:mm"},
                                                    {"", tr("12h am/pm"), "h:mm ap"},
                                                    {"", tr("12h AM/PM"), "h:mm AP"}});
    const std::string hyprlock = (env.configHome / "hypr/hyprlock.conf").string();
    format.select = [&host, hyprlock](const json& v, const Write& write) {
        if (host.run) {
            const std::string sed = v == "hh:mm" ? "s/\\TIME12\\b/TIME/" : "s/\\TIME\\b/TIME12/";
            host.run({"bash", "-c", "sed -i '" + sed + "' '" + hyprlock + "'"});
        }
        write("time.format", v);
    };
    page.push_back(formSection(
        "nest_clock_farsight_analog", tr("Time"),
        {formSwitch("pace", tr("Second precision"), "time.secondPrecision",
                    tr("Enable if you want clocks to show seconds accurately")),
         formSubsection(tr("Format"), {format})}));
    page.push_back(formSection(
        "work_alert", tr("Work safety"),
        {formSwitch("assignment", tr("Hide clipboard images copied from sussy sources"), "workSafety.enable.clipboard"),
         formSwitch("wallpaper", tr("Hide sussy/anime wallpapers"), "workSafety.enable.wallpaper")}));
    return page;
}

// ------------------------------------------------------------------ Bar

std::vector<FormItem> barItems(const Tr& tr, bool laptop) {
    std::vector<FormItem> page;
    // The profile switch exists on laptops only; on a desktop Record takes its place.
    const FormItem record = formSwitch("videocam", tr("Record"), "bar.utilButtons.showScreenRecord");
    const FormItem profile = formSwitch("speed", tr("Performance Profile toggle"),
                                        "bar.utilButtons.showPerformanceProfileToggle");
    std::vector<FormItem> utility = {
        formRow(true, {formSwitch("content_cut", tr("Screen snip"), "bar.utilButtons.showScreenSnip"),
                       formSwitch("colorize", tr("Color picker"), "bar.utilButtons.showColorPicker")}),
        formRow(true, {formSwitch("keyboard", tr("Keyboard toggle"), "bar.utilButtons.showKeyboardToggle"),
                       formSwitch("mic", tr("Mic toggle"), "bar.utilButtons.showMicToggle")}),
        formRow(true, {formSwitch("dark_mode", tr("Dark/Light toggle"), "bar.utilButtons.showDarkModeToggle"),
                       laptop ? profile : record})};
    if (laptop) utility.push_back(formRow(true, {record}));
    page.push_back(formSection("notifications", tr("Notifications"),
                               {formSwitch("counter_2", tr("Unread indicator: show count"),
                                           "bar.indicators.notifications.showUnreadCount")}));
    page.push_back(formSection(
        "spoke", tr("Positioning"),
        {formRow(false, {formSubsection(tr("Bar position"), {barPosition(tr)}),
                         filling(formSubsection(tr("Automatically hide"),
                                                {formSelection("bar.autoHide.enable",
                                                               {{"close", tr("No"), false}, {"check", tr("Yes"), true}})}),
                                 false)}),
         formRow(false, {formSubsection(tr("Corner style"), {cornerStyle(tr)}),
                         filling(formSubsection(tr("Group style"),
                                                {formSelection("bar.borderless", {{"location_chip", tr("Pills"), false},
                                                                                  {"split_scene", tr("Line-separated"), true}})}),
                                 false)})}));
    page.push_back(formSection("shelf_auto_hide", tr("Tray"),
                               {formSwitch("keep", tr("Make icons pinned by default"), "tray.invertPinnedItems"),
                                formSwitch("colors", tr("Tint icons"), "tray.monochromeIcons")}));
    page.push_back(formSection("widgets", tr("Utility buttons"), std::move(utility)));
    page.push_back(formSection("cloud", tr("Weather"), {formSwitch("check", tr("Enable"), "bar.weather.enable")}));

    // currentValue: JSON.stringify(numberMap); onSelected: JSON.parse.
    FormItem numbers = formSelection(
        "bar.workspaces.numberMap",
        {{"timer_10", tr("Normal"), "[]"},
         {"square_dot", tr("Han chars"),
          "[\"一\",\"二\",\"三\",\"四\",\"五\",\"六\",\"七\",\"八\",\"九\",\"十\",\"十一\",\"十二\",\"十三\",\"十四\","
          "\"十五\",\"十六\",\"十七\",\"十八\",\"十九\",\"二十\"]"},
         {"account_balance", tr("Roman"),
          "[\"I\",\"II\",\"III\",\"IV\",\"V\",\"VI\",\"VII\",\"VIII\",\"IX\",\"X\",\"XI\",\"XII\",\"XIII\",\"XIV\","
          "\"XV\",\"XVI\",\"XVII\",\"XVIII\",\"XIX\",\"XX\"]"}});
    numbers.current = [](const SettingsStore& c) {
        const json* map = c.find("bar.workspaces.numberMap");
        return json(map ? map->dump() : "null");
    };
    numbers.select = [](const json& v, const Write& write) {
        write("bar.workspaces.numberMap", json::parse(v.get<std::string>(), nullptr, false));
    };
    page.push_back(formSection(
        "workspaces", tr("Workspaces"),
        {formSwitch("counter_1", tr("Always show numbers"), "bar.workspaces.alwaysShowNumbers"),
         formSwitch("award_star", tr("Show app icons"), "bar.workspaces.showAppIcons"),
         formSwitch("colors", tr("Tint app icons"), "bar.workspaces.monochromeIcons"),
         formSpin("view_column", tr("Workspaces shown"), "bar.workspaces.shown", 1, 30, 1),
         formSpin("touch_long", tr("Number show delay when pressing Super (ms)"), "bar.workspaces.showNumberDelay", 0, 1000,
                  50),
         formSubsection(tr("Number style"), {numbers})}));
    page.push_back(formSection("tooltip", tr("Tooltips"),
                               {formSwitch("ads_click", tr("Click to show"), "bar.tooltips.clickToShow")}));
    return page;
}

// ------------------------------------------------------------------ Background

std::vector<FormItem> backgroundItems(const Tr& tr) {
    std::vector<FormItem> page;
    page.push_back(formSection(
        "sync_alt", tr("Parallax"),
        {formSwitch("unfold_more_double", tr("Vertical"), "background.parallax.vertical"),
         formRow(true, {formSwitch("counter_1", tr("Depends on workspace"), "background.parallax.enableWorkspace"),
                        formSwitch("side_navigation", tr("Depends on sidebars"), "background.parallax.enableSidebar")}),
         formSpin("loupe", tr("Preferred wallpaper zoom (%)"), "background.parallax.workspaceZoom", 10, 200, 1, 100)}));

    const std::string clock = "background.widgets.clock.";
    // settingsClock.stylePresent(): the style shown unlocked (unless only when
    // locked) or the locked one.
    const auto stylePresent = [clock](const char* style) {
        return [clock, style = std::string(style)](const SettingsStore& c) {
            if (!c.getBool(clock + "showOnlyWhenLocked") && c.getString(clock + "style") == style) return true;
            return c.getString(clock + "styleLocked") == style;
        };
    };
    const auto placement = [&](const std::string& key) {
        return notFilling(formSelection(key, {{"drag_pan", tr("Draggable"), "free"},
                                              {"category", tr("Least busy"), "leastBusy"},
                                              {"shapes", tr("Most busy"), "mostBusy"}}));
    };
    const auto styles = [&](const std::string& key) {
        return formSelection(key, {{"timer_10", tr("Digital"), "digital"}, {"cookie", tr("Cookie"), "cookie"}});
    };
    FormItem dial = formSelection(clock + "cookie.dialNumberStyle", {{"block", "", "none"},
                                                                    {"graph_6", tr("Dots"), "dots"},
                                                                    {"history_toggle_off", tr("Full"), "full"},
                                                                    {"counter_1", tr("Numbers"), "numbers"}});
    dial.select = [clock](const json& v, const Write& write) {
        write(clock + "cookie.dialNumberStyle", v);
        if (v != "dots" && v != "full") write(clock + "cookie.hourMarks", false);
        if (v == "numbers") write(clock + "cookie.timeIndicators", false);
    };
    const auto cookie = stylePresent("cookie");
    page.push_back(formSection(
        "clock_loader_40", tr("Widget: Clock"),
        {formRow(false, {filling(formSwitch("check", tr("Enable"), clock + "enable"), false), formSpacer(),
                         placement(clock + "placementStrategy")}),
         formSwitch("lock_clock", tr("Show only when locked"), clock + "showOnlyWhenLocked"),
         formRow(false, {showIf(formSubsection(tr("Clock style"), {styles(clock + "style")}),
                                [clock](const SettingsStore& c) { return !c.getBool(clock + "showOnlyWhenLocked"); }),
                         filling(formSubsection(tr("Clock style (locked)"), {styles(clock + "styleLocked")}), false)}),
         showIf(formSubsection(
                    tr("Digital clock settings"),
                    {formRow(true, {formSwitch("vertical_distribute", tr("Vertical"), clock + "digital.vertical"),
                                    formSwitch("animation", tr("Animate time change"), clock + "digital.animateChange")}),
                     formRow(true, {formSwitch("date_range", tr("Show date"), clock + "digital.showDate"),
                                    formSwitch("activity_zone", tr("Use adaptive alignment"),
                                               clock + "digital.adaptiveAlignment",
                                               tr("Aligns the date and quote to left, center or right depending on its "
                                                  "position on the screen."))}),
                     formTextArea(tr("Font family"), clock + "digital.font.family"),
                     formSlider("format_bold", tr("Font weight"), clock + "digital.font.weight", 1, 1000, {350}),
                     formSlider("format_size", tr("Font size"), clock + "digital.font.size", 50, 700, {90}),
                     formSlider("fit_width", tr("Font width"), clock + "digital.font.width", 25, 125, {100}),
                     formSlider("line_curve", tr("Font roundness"), clock + "digital.font.roundness", 0, 100, {1})},
                    tr("Font width and roundness settings are only available for some fonts like Google Sans Flex")),
                stylePresent("digital")),
         showIf(formSubsection(
                    tr("Cookie clock settings"),
                    {formSwitch("airwave", tr("Use old sine wave cookie implementation"), clock + "cookie.useSineCookie",
                                tr("Looks a bit softer and more consistent with different number of sides,\nbut has less "
                                   "impressive morphing")),
                     formSpin("add_triangle", tr("Sides"), clock + "cookie.sides", 0, 40, 1),
                     formSwitch("autoplay", tr("Constantly rotate"), clock + "cookie.constantlyRotate",
                                tr("Makes the clock always rotate. This is extremely expensive\n(expect 50% usage on Intel "
                                   "UHD Graphics) and thus impractical.")),
                     formRow(false,
                             {when(formSwitch("brightness_7", tr("Hour marks"), clock + "cookie.hourMarks",
                                              tr("Can only be turned on using the 'Dots' or 'Full' dial style for aesthetic "
                                                 "reasons")),
                                   [clock](const SettingsStore& c) {
                                       const std::string style = c.getString(clock + "cookie.dialNumberStyle");
                                       return style == "dots" || style == "full";
                                   }),
                              when(formSwitch("timer_10", tr("Digits in the middle"), clock + "cookie.timeIndicators",
                                              tr("Can't be turned on when using 'Numbers' dial style for aesthetic reasons")),
                                   [clock](const SettingsStore& c) {
                                       return c.getString(clock + "cookie.dialNumberStyle") != "numbers";
                                   })})}),
                cookie),
         showIf(formSubsection(tr("Dial style"), {dial}), cookie),
         showIf(formSubsection(tr("Hour hand"), {formSelection(clock + "cookie.hourHandStyle",
                                                               {{"block", "", "hide"},
                                                                {"radio", tr("Classic"), "classic"},
                                                                {"circle", tr("Hollow"), "hollow"},
                                                                {"eraser_size_5", tr("Fill"), "fill"}})}),
                cookie),
         showIf(formSubsection(tr("Minute hand"), {formSelection(clock + "cookie.minuteHandStyle",
                                                                 {{"block", "", "hide"},
                                                                  {"radio", tr("Classic"), "classic"},
                                                                  {"line_end", tr("Thin"), "thin"},
                                                                  {"eraser_size_2", tr("Medium"), "medium"},
                                                                  {"eraser_size_4", tr("Bold"), "bold"}})}),
                cookie),
         showIf(formSubsection(tr("Second hand"), {formSelection(clock + "cookie.secondHandStyle",
                                                                 {{"block", "", "hide"},
                                                                  {"radio", tr("Classic"), "classic"},
                                                                  {"line_end", tr("Line"), "line"},
                                                                  {"adjust", tr("Dot"), "dot"}})}),
                cookie),
         showIf(formSubsection(tr("Date style"), {formSelection(clock + "cookie.dateStyle",
                                                                {{"block", "", "hide"},
                                                                 {"bubble_chart", tr("Bubble"), "bubble"},
                                                                 {"rotate_right", tr("Border"), "border"},
                                                                 {"rectangle", tr("Rect"), "rect"}})}),
                cookie),
         formSubsection(tr("Quote"), {formSwitch("check", tr("Enable"), clock + "quote.enable"),
                                      formTextArea(tr("Quote"), clock + "quote.text")})}));
    const std::string weather = "background.widgets.weather.";
    page.push_back(formSection("weather_mix", tr("Widget: Weather"),
                               {formRow(false, {filling(formSwitch("check", tr("Enable"), weather + "enable"), false),
                                                formSpacer(), placement(weather + "placementStrategy")})}));
    return page;
}

// ------------------------------------------------------------------ Services, Advanced

std::vector<FormItem> servicesItems(const Tr& tr) {
    std::vector<FormItem> page;
    page.push_back(formSection(
        "music_cast", tr("Music Recognition"),
        {formSpin("timer_off", tr("Total duration timeout (s)"), "musicRecognition.timeout", 10, 100, 2),
         formSpin("av_timer", tr("Polling interval (s)"), "musicRecognition.interval", 2, 10, 1)}));
    page.push_back(formSection("cell_tower", tr("Networking"),
                               {formTextArea(tr("User agent (for services that require it)"), "networking.userAgent")}));
    page.push_back(formSection("memory", tr("Resources"),
                               {formSpin("av_timer", tr("Polling interval (ms)"), "resources.updateInterval", 100, 10000,
                                         100)}));
    page.push_back(formSection("file_open", tr("Save paths"),
                               {formTextArea(tr("Video Recording Path"), "screenRecord.savePath"),
                                formTextArea(tr("Screenshot Path (leave empty to just copy)"), "screenSnip.savePath")}));
    page.push_back(formSection(
        "search", tr("Search"),
        {formSwitch("", tr("Use Levenshtein distance-based algorithm instead of fuzzy"), "search.sloppy",
                    tr("Could be better if you make a ton of typos,\nbut results can be weird and might not work with "
                       "acronyms\n(e.g. \"GIMP\" might not give you the paint program)")),
         formSubsection(tr("Prefixes"),
                        {formRow(true, {formTextArea(tr("Action"), "search.prefix.action"),
                                        formTextArea(tr("Clipboard"), "search.prefix.clipboard"),
                                        formTextArea(tr("Emojis"), "search.prefix.emojis")}),
                         formRow(true, {formTextArea(tr("Math"), "search.prefix.math"),
                                        formTextArea(tr("Shell command"), "search.prefix.shellCommand"),
                                        formTextArea(tr("Web search"), "search.prefix.webSearch")})}),
         formSubsection(tr("Web search"), {formTextArea(tr("Base URL"), "search.engineBaseUrl")})}));
    page.push_back(formSection(
        "weather_mix", tr("Weather"),
        {formRow(false, {formSwitch("assistant_navigation", tr("Enable GPS based location"), "bar.weather.enableGPS"),
                         formSwitch("thermometer", tr("Fahrenheit unit"), "bar.weather.useUSCS",
                                    tr("It may take a few seconds to update"))}),
         formTextArea(tr("City name"), "bar.weather.city"),
         formSpin("av_timer", tr("Polling interval (m)"), "bar.weather.fetchInterval", 5, 50, 5)}));
    return page;
}

std::vector<FormItem> advancedItems(const Tr& tr) {
    const std::string theming = "appearance.wallpaperTheming.";
    std::vector<FormItem> page;
    page.push_back(formSection(
        "colors", tr("Color generation"),
        {formSwitch("hardware", tr("Shell & utilities"), theming + "enableAppsAndShell"),
         formSwitch("tv_options_input_settings", tr("Qt apps"), theming + "enableQtApps",
                    tr("Shell & utilities theming must also be enabled")),
         formSwitch("terminal", tr("Terminal"), theming + "enableTerminal",
                    tr("Shell & utilities theming must also be enabled")),
         formRow(true, {formSwitch("dark_mode", tr("Force dark mode in terminal"),
                                   theming + "terminalGenerationProps.forceDarkMode",
                                   tr("Ignored if terminal theming is not enabled"))}),
         formSpin("invert_colors", tr("Terminal: Harmony (%)"), theming + "terminalGenerationProps.harmony", 0, 100, 10, 100),
         formSpin("gradient", tr("Terminal: Harmonize threshold"), theming + "terminalGenerationProps.harmonizeThreshold", 0,
                  100, 10),
         formSpin("format_color_text", tr("Terminal: Foreground boost (%)"), theming + "terminalGenerationProps.termFgBoost",
                  0, 100, 10, 100)}));
    return page;
}

Tr translator(const SettingsEnv& env) {
    return [&env](const char* text) { return env.translation ? env.translation->tr(text) : std::string(text); };
}

}  // namespace

std::unique_ptr<SettingsPage> makeFormPage(int index, const SettingsEnv& env, SettingsHost& host) {
    const Tr tr = translator(env);
    switch (index) {
        case 0:
            return std::make_unique<FormPage>(env, host, quickItems(env, host, tr));
        case 1:
            return std::make_unique<FormPage>(env, host, generalItems(env, host, tr));
        case 2:
            return std::make_unique<FormPage>(env, host, barItems(tr, env.laptop));
        case 3:
            return std::make_unique<FormPage>(env, host, backgroundItems(tr));
        case 5:
            return std::make_unique<FormPage>(env, host, servicesItems(tr));
        case 6:
            return std::make_unique<FormPage>(env, host, advancedItems(tr));
        default:
            return nullptr;
    }
}

}  // namespace codenamemeep
