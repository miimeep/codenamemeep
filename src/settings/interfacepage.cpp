// modules/settings/InterfaceConfig.qml (identical in the dot-changes arch and
// gentoo copies and the live ii/ file), section by section.
#include "settings/interfacepage.h"

#include "foundation/i18n.h"
#include "settings/hyprpages.h"

namespace codenamemeep {

namespace {

FormPredicate isTrue(std::string key) {
    return [key = std::move(key)](const SettingsStore& c) { return c.getBool(key); };
}

FormPredicate isFalse(std::string key) {
    return [key = std::move(key)](const SettingsStore& c) { return !c.getBool(key); };
}

}  // namespace

std::vector<FormItem> interfaceItems(const std::function<std::string(const char*)>& tr, const SettingsEnv* env,
                                     const SettingsHost* host) {
    std::vector<FormItem> page;
    if (env) page.push_back(cursorItems(*env, tr, host));

    // Cheat sheet. The Super key options are nerd font glyphs shown as text.
    std::vector<FormOption> superKeys;
    for (const char* glyph : {"\U000F05B3", "\uE8E5", "\U000F0A21", "\uEBC6", "\U000F033D", "\U000F08C7", "\uF322",
                              "\uF312", "\uE7E6", "\uE77D", "\uEF72", "\U000F111B", "\uE7D9", "\uF1B6", "\uE711",
                              "\u2318", "\U000F0032", "\U000F07CD", "\uF268"}) {
        superKeys.push_back({"", glyph, glyph});
    }
    page.push_back(formSection(
        "keyboard", tr("Cheat sheet"),
        {formSubsection(tr("Super key symbol"), {formSelection("cheatsheet.superKey", superKeys)},
                        tr("You can also manually edit cheatsheet.superKey")),
         formSwitch("\U000F0635", tr("Use macOS-like symbols for mods keys"), "cheatsheet.useMacSymbol",
                    tr("e.g. \U000F0634  for Ctrl, \U000F0635  for Alt, \U000F0636  for Shift, etc")),
         formSwitch("\U000F12B6", tr("Use symbols for function keys"), "cheatsheet.useFnSymbol",
                    tr("e.g. \U000F12AB for F1, \U000F12B6  for F12")),
         formSwitch("\U000F037D", tr("Use symbols for mouse"), "cheatsheet.useMouseSymbol",
                    tr("Replace \U000F1550   for \"Scroll \u2193\", \U000F1551   \"Scroll \u2191\", L\U000F037D   "
                       "\"LMB\", R\U000F037D   \"RMB\", \U000F1552   \"Scroll \u2191/\u2193\" and \u21DE/\u21DF for "
                       "\"Page_\u2191/\u2193\"")),
         formSwitch("highlight_keyboard_focus", tr("Split buttons"), "cheatsheet.splitButtons",
                    tr("Display modifiers and keys in multiple keycap (e.g., \"Ctrl + A\" instead of \"Ctrl A\" or "
                       "\"\U000F0634 + A\" instead of \"\U000F0634 A\")")),
         formSpin("", tr("Keybind font size"), "cheatsheet.fontSize.key", 8, 30, 1),
         formSpin("", tr("Description font size"), "cheatsheet.fontSize.comment", 8, 30, 1)}));

    // shell.qml's panel families (Ctrl + Super + P cycles them).
    const FormPredicate waffle = [](const SettingsStore& c) { return c.getString("panelFamily", "ii") == "waffle"; };
    page.push_back(formSection(
        "dashboard", tr("Panel style"),
        {formSelection("panelFamily", {{"widgets", tr("Material (ii)"), "ii"}, {"window", tr("Windows-like (waffle)"), "waffle"}}),
         when(formRow(true, {formSwitch("vertical_align_bottom", tr("Taskbar at the bottom"), "waffles.bar.bottom"),
                             formSwitch("format_align_left", tr("Left-align taskbar apps"), "waffles.bar.leftAlignApps")}),
              waffle),
         when(formSwitch("calendar_month", tr("Two-letter weekday names"), "waffles.calendar.force2CharDayOfWeek"), waffle),
         formNotice("info", tr("Ctrl + Super + P switches between the two styles."))}));

    page.push_back(formSection(
        "call_to_action", tr("Dock"),
        {formSwitch("check", tr("Enable"), "dock.enable"),
         formRow(true, {formSwitch("highlight_mouse_cursor", tr("Hover to reveal"), "dock.hoverToReveal"),
                        formSwitch("keep", tr("Pinned on startup"), "dock.pinnedOnStartup")}),
         formSwitch("colors", tr("Tint app icons"), "dock.monochromeIcons")}));

    page.push_back(formSection(
        "lock", tr("Lock screen"),
        {formSwitch("water_drop", tr("Use Hyprlock (instead of Quickshell)"), "lock.useHyprlock",
                    tr("If you want to somehow use fingerprint unlock...")),
         formSwitch("account_circle", tr("Launch on startup"), "lock.launchOnStartup"),
         formSubsection(tr("Security"),
                        {formSwitch("settings_power", tr("Require password to power off/restart"),
                                    "lock.security.requirePasswordToPower",
                                    tr("Remember that on most devices one can always hold the power button to force "
                                       "shutdown\nThis only makes it a tiny bit harder for accidents to happen")),
                         formSwitch("key_vertical", tr("Also unlock keyring"), "lock.security.unlockKeyring")}),
         formSubsection(tr("Style: general"),
                        {formSwitch("center_focus_weak", tr("Center clock"), "lock.centerClock"),
                         formSwitch("info", tr("Show \"Locked\" text"), "lock.showLockedText"),
                         formSwitch("shapes", tr("Use varying shapes for password characters"),
                                    "lock.materialShapeChars")}),
         formSubsection(tr("Style: Blurred"),
                        {formSwitch("blur_on", tr("Enable blur"), "lock.blur.enable"),
                         formSpin("loupe", tr("Extra wallpaper zoom (%)"), "lock.blur.extraZoom", 100, 150, 2, 100)})}));

    page.push_back(formSection(
        "notifications", tr("Notifications"),
        {formSpin("av_timer", tr("Timeout duration (if not defined by notification) (ms)"), "notifications.timeout", 1000,
                  60000, 1000),
         formSwitch("monitor", tr("Force specific monitor"), "notifications.forceMonitor.enable",
                    tr("If you have multiple monitors and want notifications to only show on one of them, enable this "
                       "and enter the monitor name below (e.g., eDP-1)")),
         when(formRow(false, {formTextArea(tr("Monitor name to show notifications on (e.g., eDP-1)"),
                                           "notifications.forceMonitor.name")}),
              isTrue("notifications.forceMonitor.enable"))}));

    page.push_back(formSection(
        "select_window", tr("Overlay: General"),
        {formSwitch("high_density", tr("Enable opening zoom animation"), "overlay.openingZoomAnimation"),
         formSwitch("texture", tr("Darken screen"), "overlay.darkenScreen")}));

    FormItem crosshairHint = formHint(tr("Press Super+G to open the overlay and pin the crosshair"));
    crosshairHint.buttonIcon = "open_in_new";
    crosshairHint.buttonText = tr("Open editor");
    crosshairHint.buttonTooltip = "www.vcrdb.net";
    crosshairHint.url = [](const SettingsStore& c) {
        return "https://www.vcrdb.net/builder?c=" + c.getString("crosshair.code");
    };
    page.push_back(formSection("point_scan", tr("Overlay: Crosshair"),
                               {formTextArea(tr("Crosshair code (in Valorant's format)"), "crosshair.code"),
                                crosshairHint}));

    page.push_back(formSection(
        "point_scan", tr("Overlay: Floating Image"),
        {formSwitch("folder_open", tr("Use a local file"), "overlay.floatingImage.useLocalFile",
                    tr("Switch between showing an image from a web link or a file on your system")),
         showIf(formTextArea(tr("Image source (web link)"), "overlay.floatingImage.imageSource"),
                isFalse("overlay.floatingImage.useLocalFile")),
         showIf(formTextArea(tr("Local image path, e.g. ~/Pictures/foo.gif"), "overlay.floatingImage.localImagePath"),
                isTrue("overlay.floatingImage.useLocalFile"))}));

    FormItem lens = formSelection("search.imageSearch.useCircleSelection",
                                  {{"activity_zone", tr("Rectangular selection"), "rectangles"},
                                   {"gesture", tr("Circle to Search"), "circle"}});
    lens.current = [](const SettingsStore& c) {
        return json(c.getBool("search.imageSearch.useCircleSelection") ? "circle" : "rectangles");
    };
    lens.select = [](const json& v, const std::function<void(const std::string&, const json&)>& write) {
        write("search.imageSearch.useCircleSelection", v == "circle");
    };
    page.push_back(formSection(
        "screenshot_frame_2", tr("Region selector (screen snipping/Google Lens)"),
        {formSubsection(tr("Hint target regions"),
                        {formRow(false,
                                 {formSwitch("select_window", tr("Windows"), "regionSelector.targetRegions.windows"),
                                  formSwitch("right_panel_open", tr("Layers"), "regionSelector.targetRegions.layers"),
                                  formSwitch("nearby", tr("Content"), "regionSelector.targetRegions.content",
                                             tr("Could be images or parts of the screen that have some containment.\n"
                                                "Might not always be accurate.\nThis is done with an image processing "
                                                "algorithm run locally and no AI is used."))})}),
         formSubsection(tr("Google Lens"), {lens}),
         formSubsection(tr("Rectangular selection"),
                        {formSwitch("point_scan", tr("Show aim lines"), "regionSelector.rect.showAimLines")}),
         formSubsection(tr("Circle selection"),
                        {formSpin("eraser_size_3", tr("Stroke width"), "regionSelector.circle.strokeWidth", 1, 20, 1),
                         formSpin("screenshot_frame_2", tr("Padding"), "regionSelector.circle.padding", 0, 100, 5)})}));

    const auto androidToggles = [](const SettingsStore& c) {
        return c.getString("sidebar.quickToggles.style") == "android";
    };
    FormItem verticalOffset = formSpin("arrow_cool_down", tr("with vertical offset"),
                                       "sidebar.cornerOpen.clicklessCornerVerticalOffset", 0, 20, 1);
    verticalOffset.tooltip = tr(
        "Why this is cool:\nFor non-0 values, it won't trigger when you reach the\nscreen corner along the horizontal "
        "edge, but it will when\nyou do along the vertical edge");
    page.push_back(formSection(
        "side_navigation", tr("Sidebars"),
        {formSwitch("memory", tr("Keep right sidebar loaded"), "sidebar.keepRightSidebarLoaded",
                    tr("When enabled keeps the content of the right sidebar loaded to reduce the delay when opening,\nat "
                       "the cost of around 15MB of consistent RAM usage. Delay significance depends on your system's "
                       "performance.\nUsing a custom kernel like linux-cachyos might help")),
         // "Enable translator" is left out (dot-changes ai-removal.txt).
         formSubsection(tr("Quick toggles"),
                        {notFilling(formSelection("sidebar.quickToggles.style",
                                                  {{"password_2", tr("Classic"), "classic"},
                                                   {"action_key", tr("Android"), "android"}})),
                         when(formSpin("splitscreen_left", tr("Columns"), "sidebar.quickToggles.android.columns", 1, 8, 1),
                              androidToggles)}),
         formSubsection(tr("Sliders"),
                        {formSwitch("check", tr("Enable"), "sidebar.quickSliders.enable"),
                         when(formSwitch("brightness_6", tr("Brightness"), "sidebar.quickSliders.showBrightness"),
                              isTrue("sidebar.quickSliders.enable")),
                         when(formSwitch("volume_up", tr("Volume"), "sidebar.quickSliders.showVolume"),
                              isTrue("sidebar.quickSliders.enable")),
                         when(formSwitch("mic", tr("Microphone"), "sidebar.quickSliders.showMic"),
                              isTrue("sidebar.quickSliders.enable"))}),
         formSubsection(
             tr("Corner open"),
             {formRow(true, {formSwitch("check", tr("Enable"), "sidebar.cornerOpen.enable")}),
              formSwitch("highlight_mouse_cursor", tr("Hover to trigger"), "sidebar.cornerOpen.clickless",
                         tr("When this is off you'll have to click")),
              formPlainRow({when(formSwitch("", tr("Force hover open at absolute corner"),
                                            "sidebar.cornerOpen.clicklessCornerEnd",
                                            tr("When the previous option is off and this is on,\nyou can still hover the "
                                               "corner's end to open sidebar,\nand the remaining area can be used for "
                                               "volume/brightness scroll")),
                                 isFalse("sidebar.cornerOpen.clickless")),
                            verticalOffset}),
              formRow(true, {formSwitch("vertical_align_bottom", tr("Place at bottom"), "sidebar.cornerOpen.bottom",
                                        tr("Place the corners to trigger at the bottom")),
                             formSwitch("unfold_more_double", tr("Value scroll"), "sidebar.cornerOpen.valueScroll",
                                        tr("Brightness and volume"))}),
              formSwitch("visibility", tr("Visualize region"), "sidebar.cornerOpen.visualize"),
              formRow(false, {formSpin("arrow_range", tr("Region width"), "sidebar.cornerOpen.cornerRegionWidth", 1, 300, 1),
                              formSpin("height", tr("Region height"), "sidebar.cornerOpen.cornerRegionHeight", 1, 300, 1)})},
             tr("Allows you to open sidebars by clicking or hovering screen corners regardless of bar position"))}));

    page.push_back(formSection("voting_chip", tr("On-screen display"),
                               {formSpin("av_timer", tr("Timeout (ms)"), "osd.timeout", 100, 3000, 100)}));

    page.push_back(formSection(
        "overview_key", tr("Overview"),
        {formSwitch("check", tr("Enable"), "overview.enable"),
         formSwitch("center_focus_strong", tr("Center icons"), "overview.centerIcons"),
         formSpin("loupe", tr("Scale (%)"), "overview.scale", 1, 100, 1, 100),
         formRow(true, {formSpin("splitscreen_bottom", tr("Rows"), "overview.rows", 1, 20, 1),
                        formSpin("splitscreen_right", tr("Columns"), "overview.columns", 1, 20, 1)}),
         formRow(true, {formSelection("overview.orderRightLeft",
                                      {{"arrow_forward", tr("Left to right"), 0}, {"arrow_back", tr("Right to left"), 1}}),
                        formSelection("overview.orderBottomUp",
                                      {{"arrow_downward", tr("Top-down"), 0}, {"arrow_upward", tr("Bottom-up"), 1}})})}));

    page.push_back(formSection("wallpaper_slideshow", tr("Wallpaper selector"),
                               {formSwitch("ad", tr("Use system file picker"), "wallpaperSelector.useSystemFileDialog")}));

    const auto font = [&](const char* title, const char* tooltip, const char* placeholder, const char* key) {
        return formSubsection(tr(title), {formTextArea(tr(placeholder), key, false)}, tr(tooltip));
    };
    page.push_back(formSection(
        "text_format", tr("Fonts"),
        {font("Main font", "Used for general UI text", "Font family name (e.g., Google Sans Flex)", "appearance.fonts.main"),
         font("Numbers font", "Used for displaying numbers", "Font family name", "appearance.fonts.numbers"),
         font("Title font", "Used for headings and titles", "Font family name", "appearance.fonts.title"),
         font("Monospace font", "Used for code and terminal", "Font family name (e.g., JetBrains Mono NF)",
              "appearance.fonts.monospace"),
         font("Nerd font icons", "Font used for Nerd Font icons", "Font family name (e.g., JetBrains Mono NF)",
              "appearance.fonts.iconNerd"),
         font("Reading font", "Used for reading large blocks of text", "Font family name (e.g., Readex Pro)",
              "appearance.fonts.reading"),
         font("Expressive font", "Used for decorative/expressive text", "Font family name (e.g., Space Grotesk)",
              "appearance.fonts.expressive")}));
    return page;
}

std::unique_ptr<SettingsPage> makeInterfacePage(const SettingsEnv& env, SettingsHost& host) {
    const auto tr = [&env](const char* text) {
        return env.translation ? env.translation->tr(text) : std::string(text);
    };
    return std::make_unique<FormPage>(env, host, interfaceItems(tr, &env, &host));
}

}  // namespace codenamemeep
