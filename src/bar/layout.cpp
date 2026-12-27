#include "bar/layout.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace codenamemeep {

namespace {

constexpr double kTrayItemWidth = 20;  // SysTrayItem implicitWidth

std::string pad2(int value) {
    std::ostringstream out;
    out << std::setw(2) << std::setfill('0') << value;
    return out.str();
}

// BarGroup: background inset 4 px vertically, GridLayout with 5 px margins
// vertically centred in the group.
Rect groupInner(const Rect& group, double padding) {
    return {group.x + padding, group.y, std::max(0.0, group.w - padding * 2), group.h};
}

}  // namespace

BarLayout computeBarLayout(const SettingsStore& config,
                           const Theme& theme,
                           double width,
                           const BarInputs& in,
                           const TextMeasure& measure,
                           const NaturalWidth& natural) {
    BarLayout l;
    l.width = std::max(0.0, width);
    l.visible = in.barOpen && !in.screenLocked;  // LazyLoader.active

    l.bottom = config.getBool("bar.bottom", false);
    l.cornerStyle = config.getInt("bar.cornerStyle", 0);
    l.borderless = config.getBool("bar.borderless", false);
    l.showBackground = config.getBool("bar.showBackground", true);
    l.verbose = config.getBool("bar.verbose", true);
    l.floatShadow = l.showBackground && l.cornerStyle == 1 && config.getBool("bar.floatStyleShadow", true);
    const bool autoHide = config.getBool("bar.autoHide.enable", false);
    const bool pushWindows = config.getBool("bar.autoHide.pushWindows", false);
    const bool deadPixel = config.getBool("interactions.deadPixelWorkaround.enable", false);
    const int hoverRegionWidth = config.getInt("bar.autoHide.hoverRegionWidth", 2);

    l.barHeight = theme.sizes.barHeight;
    l.baseBarHeight = theme.sizes.baseBarHeight;
    const double screenRounding = theme.rounding.screenRounding;
    l.windowHeight = static_cast<int>(std::ceil(l.barHeight + screenRounding));

    // Bar.qml: mustShow, exclusiveZone (which switches Quickshell to
    // ExclusionMode.Normal), dead-pixel margins.
    const bool mustShow = in.pointerInside || in.superHeld;
    l.exclusiveZone = (autoHide && (!mustShow || !pushWindows))
        ? 0
        : static_cast<int>(l.baseBarHeight + (l.cornerStyle == 1 ? theme.sizes.hyprlandGapsOut : 0));
    l.marginRight = deadPixel ? -1 : 0;
    l.marginBottom = (deadPixel && l.bottom) ? -1 : 0;

    const bool hidden = autoHide && !mustShow;
    l.contentTop = l.bottom ? (l.windowHeight - l.barHeight) + (hidden ? l.barHeight : 0.0)
                            : (hidden ? -l.barHeight : 0.0);
    l.content = {0, l.contentTop, l.width, l.barHeight};
    l.inputRegion = {0, l.contentTop - hoverRegionWidth, l.width, l.barHeight + hoverRegionWidth * 2.0};

    if (l.cornerStyle == 1) {
        const double m = theme.sizes.hyprlandGapsOut;
        l.background = {m, l.contentTop + m, std::max(0.0, l.width - m * 2), std::max(0.0, l.barHeight - m * 2)};
        l.backgroundRadius = theme.rounding.windowRounding;
        l.backgroundBorder = true;
    } else {
        l.background = l.content;
    }
    l.corners = l.showBackground && l.cornerStyle == 0;
    const double cornerY = l.bottom ? l.contentTop - screenRounding : l.contentTop + l.barHeight;
    l.leftCorner = {0, cornerY, screenRounding, screenRounding};
    l.rightCorner = {l.width - screenRounding, cornerY, screenRounding, screenRounding};

    // BarContent.useShortenedForm / centerSideModuleWidth
    l.centerStyle = theme.sizes.barHellaShortenScreenWidthThreshold >= l.width ? 2
                  : theme.sizes.barShortenScreenWidthThreshold >= l.width       ? 1
                                                                                : 0;
    l.centerSideModuleWidth = l.centerStyle == 2 ? theme.sizes.barCenterSideModuleWidthHellaShortened
                            : l.centerStyle == 1 ? theme.sizes.barCenterSideModuleWidthShortened
                                                 : theme.sizes.barCenterSideModuleWidth;
    // QML declares it `readonly property int`.
    l.centerSideModuleWidth = std::trunc(l.centerSideModuleWidth);

    const double groupHeight = l.baseBarHeight;
    const double groupY = l.contentTop + (l.barHeight - groupHeight) / 2.0;
    const double groupPadding = 5;
    const double rowSpacing = 4;

    // ---- Middle section: Row { left, sep, workspaces, sep, right }, spacing 4.
    // VerticalBarSeparator sits in a Row, so its Layout.* hints are ignored:
    // it is 1 px wide and 0 px tall, i.e. it only takes space.
    const int shown = std::max(1, in.workspaces.shownCount);
    // BarContent.qml binds the workspace group's `padding` to
    // workspacesWidget.widgetPadding, which Workspaces.qml never declares: the
    // binding yields undefined and the padding resets to 0 (measured against
    // the running QML bar: the side groups sit 5 px closer to the workspaces).
    const double workspaceGroupPadding = 0;
    const double middleGroupWidth = shown * l.workspaceButtonWidth + workspaceGroupPadding * 2;
    const int separators = l.borderless ? 2 : 0;
    const double middleWidth = l.centerSideModuleWidth * 2 + middleGroupWidth + separators * 1.0
                             + rowSpacing * (2 + separators);
    l.middleSection = {(l.width - middleWidth) / 2.0, l.contentTop, middleWidth, l.barHeight};

    double cursor = l.middleSection.x;
    l.leftCenterGroup = {cursor, groupY, l.centerSideModuleWidth, groupHeight};
    cursor += l.centerSideModuleWidth + rowSpacing + (l.borderless ? 1 + rowSpacing : 0);
    l.middleCenterGroup = {cursor, groupY, middleGroupWidth, groupHeight};
    cursor += middleGroupWidth + rowSpacing + (l.borderless ? 1 + rowSpacing : 0);
    l.rightCenterGroup = {cursor, groupY, l.centerSideModuleWidth, groupHeight};

    // ---- Left centre group: Resources + Media.
    {
        const Rect inner = groupInner(l.leftCenterGroup, groupPadding);
        const double percentWidth = measure("100", styledText(theme, "100", theme.pixelSize.small)).width;
        const bool alwaysShowAll = l.centerStyle == 2;
        const bool noTrack = !in.mediaHasPlayer || in.mediaTitle.empty();
        const struct {
            const char* icon;
            double value;
            bool shown;
            const char* thresholdKey;
            int thresholdDefault;
        } defs[3] = {
            {"memory", in.resources.memoryUsedPercentage, true,
             "bar.resources.memoryWarningThreshold", 95},
            {"swap_horiz", in.resources.swapUsedPercentage,
             (config.getBool("bar.resources.alwaysShowSwap", true) && in.resources.swapUsedPercentage > 0)
                 || !in.mediaHasPlayer || alwaysShowAll,
             "bar.resources.swapWarningThreshold", 85},
            {"planner_review", in.resources.cpuUsage,
             config.getBool("bar.resources.alwaysShowCpu", true) || noTrack || alwaysShowAll,
             "bar.resources.cpuWarningThreshold", 90},
        };
        double resourcesInner = 0;
        for (int i = 0; i < 3; ++i) {
            if (!defs[i].shown) continue;
            resourcesInner += (i > 0 ? 6 : 0) + 20 + 2 + percentWidth;
        }
        const double resourcesImplicit = resourcesInner + 4 + 4;
        l.mediaVisible = l.centerStyle < 2;
        const double resourcesWidth = alwaysShowAll ? inner.w : std::min(inner.w, resourcesImplicit);
        l.resources = {inner.x, l.contentTop + (l.barHeight - l.barHeight) / 2.0, resourcesWidth, l.barHeight};
        double rx = l.resources.x + 4;
        for (int i = 0; i < 3; ++i) {
            ResourceSlot& slot = l.resourceSlots[static_cast<size_t>(i)];
            slot.icon = defs[i].icon;
            slot.percentage = defs[i].value;
            slot.shown = defs[i].shown;
            slot.warning = defs[i].value * 100 >= config.getInt(defs[i].thresholdKey, defs[i].thresholdDefault);
            if (!slot.shown) continue;
            if (i > 0) rx += 6;
            slot.rect = {rx, l.resources.y, 20 + 2 + percentWidth, l.barHeight};
            slot.circle = {rx, l.contentTop + (l.barHeight - 20) / 2.0, 20, 20};
            slot.text = {rx + 22, l.resources.y, percentWidth, l.barHeight};
            rx += slot.rect.w;
        }
        if (l.mediaVisible) {
            const double mx = l.resources.right() + 4;
            l.media = {mx, l.contentTop, std::max(0.0, inner.right() - mx), l.barHeight};
            l.mediaCircle = {l.media.x, l.contentTop + (l.barHeight - 20) / 2.0, 20, 20};
            l.mediaText = {l.media.x + 24, l.contentTop, std::max(0.0, l.media.w - 24 - 4), l.barHeight};
        }
    }

    // ---- Workspaces (Workspaces.qml): 26 px cells, item as tall as the bar.
    l.workspaces = {l.middleCenterGroup.x + workspaceGroupPadding, l.contentTop,
                    shown * l.workspaceButtonWidth, l.barHeight};
    const json* numberMap = config.find("bar.workspaces.numberMap");
    const bool alwaysShowNumbers = config.getBool("bar.workspaces.alwaysShowNumbers", false);
    const bool showAppIcons = config.getBool("bar.workspaces.showAppIcons", true);
    for (int i = 0; i < shown; ++i) {
        l.workspaceCells.push_back({l.workspaces.x + i * l.workspaceButtonWidth, l.contentTop,
                                    l.workspaceButtonWidth, l.barHeight});
        const int wsId = i < static_cast<int>(in.workspaces.ids.size()) ? in.workspaces.ids[static_cast<size_t>(i)]
                                                                        : i + 1;
        // numberMap[wsId - 1] || wsId
        std::string label;
        if (numberMap && numberMap->is_array() && wsId >= 1
            && static_cast<size_t>(wsId - 1) < numberMap->size()) {
            const json& entry = (*numberMap)[static_cast<size_t>(wsId - 1)];
            if (entry.is_string()) label = entry.get<std::string>();
            else if (entry.is_number()) label = entry.dump();
        }
        if (label.empty()) label = std::to_string(wsId);
        l.workspaceLabels.push_back(label);
    }
    // NumberWorkspaceItem.showingNumbers is per cell; the per-cell part is
    // evaluated by the renderer with workspaceHasWindow.
    l.showNumbers = in.superHeld || (!in.screenLocked && alwaysShowNumbers);
    (void)showAppIcons;

    // ---- Right centre group: ClockWidget (fill), UtilButtons, BatteryIndicator.
    {
        const Rect inner = groupInner(l.rightCenterGroup, groupPadding);
        l.showDate = l.verbose && l.centerStyle < 2;
        l.utilVisible = l.verbose && l.centerStyle == 0;
        l.batteryVisible = l.centerStyle < 2 && in.battery.available;

        std::vector<UtilKind> kinds;
        const auto addUtil = [&](const char* key, bool fallback, UtilKind kind) {
            if (config.getBool(std::string("bar.utilButtons.") + key, fallback)) kinds.push_back(kind);
        };
        addUtil("showScreenSnip", true, UtilKind::ScreenSnip);
        addUtil("showScreenRecord", false, UtilKind::ScreenRecord);
        addUtil("showColorPicker", false, UtilKind::ColorPicker);
        addUtil("showKeyboardToggle", true, UtilKind::Keyboard);
        addUtil("showMicToggle", false, UtilKind::Mic);
        addUtil("showDarkModeToggle", true, UtilKind::DarkMode);
        if (in.powerProfiles) addUtil("showPerformanceProfileToggle", false, UtilKind::PerformanceProfile);

        const double buttonSize = 26;
        const double rowWidth = kinds.empty() ? 0 : kinds.size() * buttonSize + (kinds.size() - 1) * 4.0;
        const double utilWidth = rowWidth + 4 * 2;
        const double batteryWidth = 30;

        double right = inner.right();
        if (l.batteryVisible) {
            l.battery = {right - batteryWidth, l.contentTop, batteryWidth, l.barHeight};
            l.batteryBar = centeredIn(l.battery, 30, 18);
            right -= batteryWidth + 4;
        }
        if (l.utilVisible) {
            l.utilButtons = {right - utilWidth, l.contentTop + (l.barHeight - buttonSize) / 2.0, utilWidth, buttonSize};
            double bx = l.utilButtons.x + 4;
            for (UtilKind kind : kinds) {
                l.utilButtonList.push_back({kind, {bx, l.utilButtons.y, buttonSize, buttonSize}});
                bx += buttonSize + 4;
            }
            right -= utilWidth + 4;
        }
        l.clock = {inner.x, l.contentTop, std::max(0.0, right - inner.x), l.barHeight};
    }

    // ---- Left side (FocusedScrollMouseArea up to middleSection.left).
    l.leftSide = {0, l.contentTop, std::max(0.0, l.middleSection.x), l.barHeight};
    l.leftButtonVisible = config.getInt("policies.ai", 1) != 0
                       || config.getBool("sidebar.translator.enable", false)
                       || config.getInt("policies.weeb", 1) != 0;
    {
        const double iconSize = 19.5;
        const double size = iconSize + 5 * 2;
        l.leftButton = {screenRounding, l.contentTop + (l.barHeight - size) / 2.0, size, size};
        l.leftButtonIcon = centeredIn(l.leftButton, iconSize, iconSize);
        const double activeX = (l.leftButtonVisible ? l.leftButton.right() : 0.0) + 10
                             + (l.leftButtonVisible ? 0.0 : screenRounding);
        l.activeWindowVisible = l.centerStyle == 0;
        l.activeWindow = {activeX, l.contentTop, std::max(0.0, l.leftSide.right() - screenRounding - activeX),
                          l.barHeight};
    }

    // ---- Right side: RTL RowLayout, right sidebar button with indicators.
    l.rightSide = {l.middleSection.right(), l.contentTop, std::max(0.0, l.width - l.middleSection.right()),
                   l.barHeight};
    {
        const double realSpacing = 15;
        const TextStyle symbolStyle = materialSymbol(theme, theme.pixelSize.larger, 0);
        struct Pending {
            IndicatorKind kind;
            std::string text;
            TextStyle style;
            double leftMargin;
            double rightMargin;
            bool shown;
        };
        std::vector<Pending> pending;
        pending.push_back({IndicatorKind::VolumeMuted, "volume_off", symbolStyle, 0, realSpacing, in.audio.sinkMuted});
        pending.push_back({IndicatorKind::MicMuted, "mic_off", symbolStyle, 0, realSpacing, in.audio.sourceMuted});
        if (in.layoutCodes.size() > 1) {
            const std::string code = abbreviateLayoutCode(in.layoutCode);
            const double px = code.find('\n') != std::string::npos ? theme.pixelSize.smallie : theme.pixelSize.small;
            pending.push_back({IndicatorKind::Keyboard, code, styledText(theme, code, px), 0, realSpacing, true});
        }
        pending.push_back({IndicatorKind::Notifications,
                           in.notificationsSilent ? "notifications_paused" : "notifications", symbolStyle, 0, realSpacing,
                           in.notificationsSilent || in.notificationsUnread > 0});
        pending.push_back({IndicatorKind::Network, networkMaterialSymbol(in.network), symbolStyle, 0, 0, true});
        if (in.bluetooth.available) {
            pending.push_back({IndicatorKind::Bluetooth, bluetoothMaterialSymbol(in.bluetooth), symbolStyle,
                               realSpacing, 0, true});
        }

        // Revealers keep their height even when collapsed.
        double rowHeight = 0;
        double rowWidth = 0;
        std::vector<TextSize> sizes;
        for (const auto& item : pending) {
            const TextSize size = measure(item.text, item.style);
            sizes.push_back(size);
            rowHeight = std::max(rowHeight, size.height);
            if (item.shown) rowWidth += item.leftMargin + size.width + item.rightMargin;
        }
        const double buttonWidth = rowWidth + 10 * 2;
        const double buttonHeight = rowHeight + 5 * 2;
        l.rightButton = {l.rightSide.right() - screenRounding - buttonWidth,
                         l.contentTop + (l.barHeight - buttonHeight) / 2.0, buttonWidth, buttonHeight};
        double ix = l.rightButton.x + 10;
        const double rowY = l.rightButton.y + 5;
        for (size_t i = 0; i < pending.size(); ++i) {
            const auto& item = pending[i];
            if (!item.shown) continue;
            ix += item.leftMargin;
            l.indicators.push_back({item.kind, item.text, item.style, {ix, rowY, sizes[i].width, rowHeight}});
            if (item.kind == IndicatorKind::Notifications && !in.notificationsSilent) {
                const bool count = config.getBool("bar.indicators.notifications.showUnreadCount", false);
                double side = 8;
                if (count) {
                    l.notificationCount = std::to_string(in.notificationsUnread);
                    const TextSize size = measure(l.notificationCount,
                                                  styledText(theme, l.notificationCount, theme.pixelSize.smallest));
                    side = std::max(size.width, size.height);
                }
                const double edge = count ? 0 : 1;
                l.notificationPing = {ix + sizes[i].width - side - edge, rowY + (count ? 0 : 3), side, side};
            }
            ix += sizes[i].width + item.rightMargin;
        }
    }

    // ---- SysTray: in the same right-to-left row, 5 px left of the button.
    l.trayVisible = l.centerStyle == 0;
    if (l.trayVisible) {
        const double spacing = 15;  // GridLayout columnSpacing
        const TextStyle chevronStyle = materialSymbol(theme, theme.pixelSize.larger, 0);
        const TextStyle separatorStyle = styledText(theme, "•", theme.pixelSize.larger);
        // RippleButton (Basic Button: 8 px horizontal padding, 24 px background).
        // Text's implicitWidth: its unhinted width rounded up.
        const auto implicitWidth = [&](const std::string& text, const TextStyle& style) {
            return natural ? std::ceil(natural(text, style) - 1e-6) : measure(text, style).width;
        };
        const double buttonWidth = std::max(24.0, implicitWidth("expand_more", chevronStyle) + 2 * 8);
        TextSize separator = measure("•", separatorStyle);
        separator.width = implicitWidth("•", separatorStyle);
        separator.height = std::ceil(separator.height);
        l.trayOverflowVisible = !in.trayUnpinned.empty();
        l.traySeparatorVisible = in.trayAny;
        std::vector<double> widths;
        if (l.trayOverflowVisible) widths.push_back(buttonWidth);
        for (size_t i = 0; i < in.trayPinned.size(); ++i) widths.push_back(kTrayItemWidth);
        if (l.traySeparatorVisible) widths.push_back(separator.width);
        double total = 0;
        for (double w : widths) total += w;
        if (widths.size() > 1) total += spacing * static_cast<double>(widths.size() - 1);
        const double right = l.rightButton.x - 5;
        const double width = std::ceil(total - 1e-6);
        l.tray = {right - width, l.contentTop, width, l.barHeight};
        double x = l.tray.x;
        if (l.trayOverflowVisible) {
            l.trayOverflowButton = {x, l.contentTop, buttonWidth, l.barHeight};
            // background.anchors.centerIn: whole pixels (alignWhenCentered).
            l.trayOverflowBackground = {x + std::round((buttonWidth - 24) / 2),
                                        l.contentTop + std::round((l.barHeight - 24) / 2), 24, 24};
            x += buttonWidth + spacing;
        }
        for (size_t i = 0; i < in.trayPinned.size(); ++i) {
            l.trayItems.push_back({x, l.contentTop, kTrayItemWidth, l.barHeight});
            x += kTrayItemWidth + spacing;
        }
        if (l.traySeparatorVisible) {
            l.traySeparator = {x, l.contentTop + std::floor((l.barHeight - separator.height) / 2), separator.width,
                               separator.height};
        }
    }

    // ---- Weather: Loader { Layout.leftMargin: 4; BarGroup { WeatherBar {} } }
    if (in.weatherShown) {
        const TextStyle icon = materialSymbol(theme, theme.pixelSize.large, 0);
        const TextStyle text = styledText(theme, in.weatherTemp, theme.pixelSize.small);
        const TextSize iconSize = measure(in.weatherSymbol, icon);
        const TextSize textSize = measure(in.weatherTemp, text);
        const double rowWidth = iconSize.width + 5 + textSize.width;
        const double buttonWidth = rowWidth + 10 * 2;
        const double groupWidth = buttonWidth + 5 * 2;
        const double x = l.rightSide.x + 4;
        const double limit = l.trayVisible && l.tray.w > 0 ? l.tray.x - 5 : l.rightButton.x - 5;
        l.weatherVisible = x + groupWidth <= limit;
        if (l.weatherVisible) {
            l.weatherGroup = {x, l.contentTop, groupWidth, l.barHeight};
            l.weatherButton = {x + 5, l.contentTop, buttonWidth, l.barHeight};
            const double rx = std::round(l.weatherButton.x + (buttonWidth - rowWidth) / 2);
            const double h = std::max(iconSize.height, textSize.height);
            const double ry = l.contentTop + (l.barHeight - h) / 2;
            l.weatherIcon = {rx, ry + (h - iconSize.height) / 2, iconSize.width, iconSize.height};
            l.weatherText = {rx + iconSize.width + 5, ry + (h - textSize.height) / 2, textSize.width, textSize.height};
        }
    }
    return l;
}

BarHit hitTestBar(const BarLayout& l, double x, double y) {
    if (!l.visible || !l.content.contains(x, y)) return {};

    if (l.leftSide.contains(x, y)) {
        if (l.leftButtonVisible && l.leftButton.contains(x, y)) return {BarRegion::LeftSidebarButton, -1};
        return {BarRegion::LeftSide, -1};
    }
    if (l.rightSide.contains(x, y)) {
        if (l.rightButton.contains(x, y)) {
            for (const Indicator& indicator : l.indicators) {
                if (indicator.kind == IndicatorKind::Keyboard && indicator.rect.contains(x, y)) {
                    return {BarRegion::KeyboardLayout, -1};
                }
            }
            return {BarRegion::RightSidebarButton, -1};
        }
        if (l.weatherVisible && l.weatherButton.contains(x, y)) return {BarRegion::Weather, -1};
        if (l.trayVisible) {
            if (l.trayOverflowVisible && l.trayOverflowButton.contains(x, y)) return {BarRegion::TrayOverflow, -1};
            for (size_t i = 0; i < l.trayItems.size(); ++i) {
                if (l.trayItems[i].contains(x, y)) return {BarRegion::TrayItem, static_cast<int>(i)};
            }
        }
        return {BarRegion::RightSide, -1};
    }
    // Middle section: the groups are centred and 40 px tall; the remaining
    // strip of a taller (float) bar belongs to no MouseArea.
    if (l.middleCenterGroup.x <= x && x < l.middleCenterGroup.right() && l.workspaces.contains(x, y)) {
        const int index = workspaceHoverIndex(l, x);
        if (index >= 0) return {BarRegion::Workspaces, index};
    }
    // Group children are barHeight tall and overflow a taller (float) bar's
    // 40 px groups; Qt delivers presses to them outside the parent's bounds.
    if (l.leftCenterGroup.x <= x && x < l.leftCenterGroup.right()) {
        if (l.mediaVisible && l.media.contains(x, y)) return {BarRegion::Media, -1};
        if (l.resources.contains(x, y)) return {BarRegion::Resources, -1};
        return {};
    }
    if (l.rightCenterGroup.x <= x && x < l.rightCenterGroup.right()) {
        for (size_t i = 0; i < l.utilButtonList.size(); ++i) {
            if (l.utilVisible && l.utilButtonList[i].rect.contains(x, y)) return {BarRegion::UtilButton, static_cast<int>(i)};
        }
        if (l.batteryVisible && l.battery.contains(x, y)) return {BarRegion::Battery, -1};
        if (l.clock.contains(x, y)) return {BarRegion::Clock, -1};
        if (l.rightCenterGroup.contains(x, y)) return {BarRegion::RightCenterGroup, -1};
        return {};
    }
    return {};
}

int workspaceHoverIndex(const BarLayout& l, double x) {
    if (!(x >= l.workspaces.x && x < l.workspaces.right())) return -1;
    return static_cast<int>(std::floor((x - l.workspaces.x) / l.workspaceButtonWidth));
}

std::string formatDateTime(std::time_t time, const std::string& pattern) {
    std::tm tm{};
    localtime_r(&time, &tm);
    static const char* const kDays[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
    static const char* const kMonths[] = {"January", "February", "March", "April", "May", "June", "July",
                                          "August", "September", "October", "November", "December"};

    // Qt: h/hh are 12-hour when an AM/PM marker is present.
    bool twelveHour = false;
    {
        bool quoted = false;
        for (size_t i = 0; i < pattern.size(); ++i) {
            if (pattern[i] == '\'') quoted = !quoted;
            else if (!quoted && (pattern[i] == 'A' || pattern[i] == 'a')
                     && i + 1 < pattern.size() && (pattern[i + 1] == 'P' || pattern[i + 1] == 'p')) {
                twelveHour = true;
            }
        }
    }

    std::string out;
    size_t i = 0;
    const auto run = [&](char c) {
        size_t n = 0;
        while (i + n < pattern.size() && pattern[i + n] == c) ++n;
        return n;
    };
    while (i < pattern.size()) {
        const char c = pattern[i];
        if (c == '\'') {
            if (i + 1 < pattern.size() && pattern[i + 1] == '\'') {
                out += '\'';
                i += 2;
                continue;
            }
            const size_t end = pattern.find('\'', i + 1);
            out += pattern.substr(i + 1, end == std::string::npos ? std::string::npos : end - i - 1);
            i = end == std::string::npos ? pattern.size() : end + 1;
            continue;
        }
        if ((c == 'A' || c == 'a') && i + 1 < pattern.size() && (pattern[i + 1] == 'P' || pattern[i + 1] == 'p')) {
            const bool pm = tm.tm_hour >= 12;
            out += c == 'A' ? (pm ? "PM" : "AM") : (pm ? "pm" : "am");
            i += 2;
            continue;
        }
        size_t n = run(c);
        switch (c) {
            case 'd':
                if (n >= 4) { out += kDays[tm.tm_wday]; n = 4; }
                else if (n == 3) out += std::string(kDays[tm.tm_wday]).substr(0, 3);
                else if (n == 2) out += pad2(tm.tm_mday);
                else out += std::to_string(tm.tm_mday);
                break;
            case 'M':
                if (n >= 4) { out += kMonths[tm.tm_mon]; n = 4; }
                else if (n == 3) out += std::string(kMonths[tm.tm_mon]).substr(0, 3);
                else if (n == 2) out += pad2(tm.tm_mon + 1);
                else out += std::to_string(tm.tm_mon + 1);
                break;
            case 'y':
                if (n >= 4) { out += std::to_string(tm.tm_year + 1900); n = 4; }
                else if (n >= 2) { out += pad2((tm.tm_year + 1900) % 100); n = 2; }
                else out += c;
                break;
            case 'h':
            case 'H': {
                int hour = tm.tm_hour;
                if (c == 'h' && twelveHour) {
                    hour %= 12;
                    if (hour == 0) hour = 12;
                }
                if (n >= 2) { out += pad2(hour); n = 2; }
                else out += std::to_string(hour);
                break;
            }
            case 'm':
                if (n >= 2) { out += pad2(tm.tm_min); n = 2; }
                else out += std::to_string(tm.tm_min);
                break;
            case 's':
                if (n >= 2) { out += pad2(tm.tm_sec); n = 2; }
                else out += std::to_string(tm.tm_sec);
                break;
            default:
                out += c;
                n = 1;
                break;
        }
        i += n;
    }
    return out;
}

}  // namespace codenamemeep
