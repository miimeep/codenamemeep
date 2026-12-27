#include "settings/about.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <system_error>
#include <vector>

#include "foundation/store.h"
#include "overlay/appicons.h"
#include "overlay/floatingimage.h"  // shellSingleQuoteEscape
#include "overlay/util.h"
#include "sidebar/converter.h"  // qtCenterOffset, qtSymbolWidth

namespace codenamemeep {

namespace {

constexpr double kLogoSize = 80;      // IconImage.implicitSize
constexpr double kButtonHeight = 35;  // RippleButtonWithIcon.implicitHeight
constexpr double kButtonPadding = 10;  // horizontalPadding
constexpr double kFlowSpacing = 5;
constexpr double kSectionSpacing = 30;  // ContentPage's ColumnLayout

Rect offset(const Rect& r, double dx, double dy) {
    return {r.x + dx, r.y + dy, r.w, r.h};
}

// iconFolder + "/" + SystemInfo.logo + ".svg" exists only for the names the
// rice ships (*-symbolic). os-release's LOGO is an icon-theme name
// (archlinux-logo, fedora-logo-icon, ...), so it is looked up where distros
// install it, and the distro's symbolic icon is the last resort.
std::filesystem::path findDistroLogo(const std::filesystem::path& iconsDir, const SystemInfo& info) {
    namespace fs = std::filesystem;
    std::error_code ec;
    std::vector<fs::path> candidates{iconsDir / (info.logo + ".svg")};
    if (!info.logo.empty() && info.logo.find('/') == std::string::npos) {
        for (const char* dir : {"/usr/share/icons/hicolor/scalable/apps", "/usr/share/pixmaps",
                                "/usr/share/icons/hicolor/256x256/apps", "/usr/share/icons/hicolor/128x128/apps",
                                "/usr/share/icons/hicolor/96x96/apps", "/usr/share/icons/hicolor/64x64/apps",
                                "/usr/share/icons/hicolor/48x48/apps"}) {
            for (const char* ext : {".svg", ".png"}) candidates.push_back(fs::path(dir) / (info.logo + ext));
        }
    }
    candidates.push_back(iconsDir / (info.distroIcon + ".svg"));
    candidates.push_back(iconsDir / "linux-symbolic.svg");
    for (const fs::path& file : candidates) {
        if (fs::is_regular_file(file, ec)) return file;
    }
    return {};
}

}  // namespace

std::vector<std::string> systemUpdateCommand(const SettingsEnv& env) {
    std::string terminal = env.config.getString("apps.terminal", "kitty -1");
    if (terminal.find_first_not_of(' ') == std::string::npos) terminal = "kitty -1";
    const auto quoted = [](const std::string& s) { return " '" + shellSingleQuoteEscape(s) + "'"; };
    return {"bash", "-c",
            terminal + " -e bash" + quoted((env.dataDir / "scripts" / "update.sh").string()) + quoted("system")};
}

std::vector<std::string> shellUpdateCommand(const SettingsEnv& env, const std::string& mode) {
    std::vector<std::string> argv = {"bash", (env.dataDir / "scripts" / "update.sh").string(), mode,
                                     env.sourceRoot.string(), env.installPrefix.string()};
    if (mode == "apply") argv.push_back(env.updateStatus.string());
    return argv;
}

AboutPage::AboutPage(const SettingsEnv& env, SettingsHost& host) : SettingsPage(env, host) {
    const SystemInfo& info = env_.systemInfo;
    AboutSection distro;
    distro.symbol = "box";
    distro.title = tr("Distro");
    distro.nameText = info.distroName;
    distro.linkText = info.homeUrl;
    distro.buttons = {
        {{}, {}, {}, "auto_stories", tr("Documentation"), true, info.documentationUrl},
        {{}, {}, {}, "support", tr("Help & Support"), true, info.supportUrl},
        {{}, {}, {}, "bug_report", tr("Report a Bug"), true, info.bugReportUrl},
        {{}, {}, {}, "policy", tr("Privacy Policy"), false, info.privacyPolicyUrl},
    };
    AboutSection dotfiles;
    dotfiles.symbol = "folder_managed";
    dotfiles.title = tr("Dotfiles");
    dotfiles.nameText = "miipium";  // the rice's display name
    dotfiles.linkText = "https://github.com/miimeep/codenamemeep";
    dotfiles.buttons = {
        {{}, {}, {}, "auto_stories", tr("Documentation"), true, "https://github.com/miimeep/codenamemeep#readme"},
        {{}, {}, {}, "adjust", tr("Issues"), false, "https://github.com/miimeep/codenamemeep/issues"},
        {{}, {}, {}, "code", tr("Source code"), true, "https://github.com/miimeep/codenamemeep"},
        {{}, {}, {}, "history", tr("Changes"), true, "https://github.com/miimeep/codenamemeep/commits/master"},
    };
    AboutSection updates;
    updates.symbol = "update";
    updates.title = tr("Updates");
    updates.buttons = {
        {{}, {}, {}, "deployed_code_update", tr("Check for updates"), true, {}, "check"},
        {{}, {}, {}, "system_update_alt", tr("Update System"), true, {}, "system"},
    };
    relative_ = {distro, dotfiles, updates};
    setUpdate(Update::Idle);
    // An update started before this page was opened keeps its bar.
    update_ = Update::Updating;
    if (!readStatus() || update_ != Update::Updating) setUpdate(Update::Idle);

    // iconFolder + "/" + SystemInfo.logo + ".svg", then the dotfiles picture.
    logoFiles_.push_back(findDistroLogo(env_.iconsDir, info));
    // The dotfiles row shows miipium's own picture (data/miipium.png, 160 px:
    // the 80 px logo at scale 2) instead of the rice icon.
    logoFiles_.push_back(env_.dataDir / "miipium.png");
    logos_.assign(logoFiles_.size(), nullptr);
    logoScales_.assign(logoFiles_.size(), 0);
}

AboutPage::~AboutPage() {
    for (cairo_surface_t* surface : logos_) {
        if (surface) cairo_surface_destroy(surface);
    }
}

void AboutPage::setUpdate(Update state, int percent) {
    update_ = state;
    percent_ = percent;
    builtWidth_ = -1;  // the note, its buttons and the bar move
    AboutSection& section = relative_.back();
    std::erase_if(section.buttons, [](const AboutButton& b) { return b.below; });
    section.percent = state == Update::Updating || state == Update::Done ? percent : -1;
    switch (state) {
        case Update::Idle:
            section.noteText = tr("Update System opens a terminal, where you can follow along and enter your password.");
            break;
        case Update::Checking: section.noteText = tr("Checking for updates..."); break;
        case Update::Current: section.noteText = tr("codenamemeep is up to date."); break;
        case Update::CheckFailed: section.noteText = tr("Could not check for updates."); break;
        case Update::Available:
            section.noteText = tr("An update is available. Would you like to update?");
            section.buttons.push_back({{}, {}, {}, "check", tr("Yes"), true, {}, "yes", true});
            section.buttons.push_back({{}, {}, {}, "close", tr("No"), true, {}, "no", true});
            break;
        case Update::Declined: section.noteText = tr("Update not installed."); break;
        case Update::Updating: section.noteText = tr("Updating codenamemeep..."); break;
        case Update::Done: section.noteText = tr("Update complete. Restarting codenamemeep..."); break;
        case Update::Failed:
            section.noteText = tr("The update failed. See ~/.local/state/codenamemeep/update.log");
            break;
    }
}

void AboutPage::updateClicked(const std::string& action) {
    if (action == "system") {
        host_.run(systemUpdateCommand(env_));
    } else if (action == "check" && update_ != Update::Checking && update_ != Update::Updating) {
        setUpdate(Update::Checking);
        if (!host_.capture) return;
        host_.capture(shellUpdateCommand(env_, "check"),
                      [this, alive = std::weak_ptr<bool>(alive_)](int code, const std::string& out) {
                          if (alive.expired() || update_ != Update::Checking) return;
                          if (code == 0 && out.starts_with("available")) setUpdate(Update::Available);
                          else if (code == 0 && out.starts_with("current")) setUpdate(Update::Current);
                          else setUpdate(Update::CheckFailed);
                      });
    } else if (action == "no") {
        setUpdate(Update::Declined);
    } else if (action == "yes") {
        std::error_code ec;
        std::filesystem::remove(env_.updateStatus, ec);  // an earlier run's
        startedAt_ = pollAt_ = Clock::now();
        setUpdate(Update::Updating);
        host_.run(shellUpdateCommand(env_, "apply"));
    }
}

bool AboutPage::readStatus() {
    std::ifstream file(env_.updateStatus);
    int percent = 0;
    int pid = 0;
    std::string state;
    if (!(file >> percent >> state >> pid)) return false;
    percent = std::clamp(percent, 0, 100);
    Update next = Update::Updating;
    std::error_code ec;
    if (state == "done") next = Update::Done;
    else if (state == "failed" || !std::filesystem::exists("/proc/" + std::to_string(pid), ec)) next = Update::Failed;
    if (next == update_ && percent == percent_) return true;
    setUpdate(next, percent);
    return true;
}

int AboutPage::timeoutMs(Clock::time_point now) const {
    if (update_ != Update::Updating) return -1;
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(pollAt_ - now).count();
    return static_cast<int>(std::max<long long>(0, ms));
}

bool AboutPage::tick(Clock::time_point now) {
    if (update_ != Update::Updating || now < pollAt_) return false;
    pollAt_ = now + std::chrono::milliseconds(300);
    const int before = percent_;
    if (!readStatus() && now - startedAt_ > std::chrono::seconds(10)) setUpdate(Update::Failed);  // never started
    return update_ != Update::Updating || percent_ != before;
}

void AboutPage::build(double width) {
    if (width == builtWidth_) return;
    builtWidth_ = width;
    const Theme& theme = env_.theme;
    const TextMeasurer& m = env_.measurer;

    double y = 0;
    for (size_t s = 0; s < relative_.size(); ++s) {
        AboutSection& section = relative_[s];
        const double top = y;
        // Header RowLayout (spacing 6): OptionalMaterialSymbol (hugeass) and the larger, Medium title.
        // font.weight: Font.Medium loses to StyledText's variableAxes (wght 450): Qt draws it at 450.
        const TextStyle titleStyle = styledText(theme, section.title, theme.pixelSize.larger);
        const double headerH = textHeight(m, titleStyle);
        const TextStyle headerSymbol = materialSymbol(theme, theme.pixelSize.hugeass, 0);
        const double symbolW = qtSymbolWidth(m, section.symbol, headerSymbol);
        const double symbolH = textHeight(m, headerSymbol);
        section.headerIcon = {0, top + qtCenterOffset(headerH, symbolH), symbolW, symbolH};
        section.headerText = {cell(symbolW) + 6, top, m.naturalWidth(section.title, titleStyle), headerH};

        // The logo RowLayout: centred, 10 px top and bottom margins, spacing 20.
        const double contentTop = top + headerH + 6;
        const double rowY = contentTop + 10;
        const TextStyle nameStyle = styledText(theme, section.nameText, theme.pixelSize.title);
        const TextStyle linkStyle = styledText(theme, section.linkText, theme.pixelSize.normal);
        const double nameW = m.naturalWidth(section.nameText, nameStyle);
        const double linkW = m.naturalWidth(section.linkText, linkStyle);
        const double nameH = textHeight(m, nameStyle);
        // textFormat: Text.MarkdownText lays out as a QTextDocument: one pixel taller than plain text.
        const double linkH = textHeight(m, linkStyle) + 1;
        const double columnW = std::max(cell(nameW), cell(linkW));
        const double columnH = nameH + 5 + linkH;
        const double rowW = kLogoSize + 20 + columnW;
        const double rowX = jsRound((width - rowW) / 2);
        section.logo = {rowX, rowY, kLogoSize, kLogoSize};
        const double columnY = rowY + jsRound((kLogoSize - columnH) / 2);
        section.name = {rowX + kLogoSize + 20, columnY, nameW, nameH};
        section.link = {rowX + kLogoSize + 20, columnY + nameH + 5, linkW, linkH};

        // Flow { spacing: 5 } of RippleButtonWithIcon.
        const bool logoRow = !section.nameText.empty();
        if (!logoRow) section.logo = section.name = section.link = {};
        const double flowTop = logoRow ? rowY + kLogoSize + 10 + 4 : contentTop + 4;
        const TextStyle labelStyle = styledText(theme, "Abc", theme.pixelSize.small);
        const double labelH = textHeight(m, labelStyle);
        // Buttons wrap like a Flow; returns the bottom of the row(s) started at `rowTop`.
        const auto flow = [&](bool below, double rowTop) {
            double x = 0;
            double by = rowTop;
            bool any = false;
            for (AboutButton& b : section.buttons) {
                if (b.below != below) continue;
                any = true;
                const TextStyle iconStyle = materialSymbol(theme, theme.pixelSize.larger, b.fill ? 1 : 0);
                const double iconW = qtSymbolWidth(m, b.symbol, iconStyle);
                const double iconH = textHeight(m, iconStyle);
                const double labelW = m.naturalWidth(b.label, styledText(theme, b.label, theme.pixelSize.small));
                const double buttonW = cell(iconW + 5 + labelW) + 2 * kButtonPadding;
                if (x > 0 && x + buttonW > width) {
                    x = 0;
                    by += kButtonHeight + kFlowSpacing;
                }
                b.rect = {x, by, buttonW, kButtonHeight};
                const double rowH = std::max(iconH, labelH);
                const double contentY = by + qtCenterOffset(kButtonHeight, rowH);
                const double iconCell = cell(iconW);
                b.icon = {x + kButtonPadding + qtCenterOffset(iconCell, iconW), contentY, iconW, iconH};
                b.text = {x + kButtonPadding + iconCell + 5, contentY + qtCenterOffset(rowH, labelH), labelW, labelH};
                x += buttonW + kFlowSpacing;
            }
            return any ? by + kButtonHeight : rowTop;
        };
        double flowBottom = flow(false, flowTop);
        if (!section.noteText.empty()) {
            const TextStyle noteStyle = styledText(theme, section.noteText, theme.pixelSize.smaller);
            const double noteH = textHeight(m, noteStyle);
            section.note = {0, flowBottom + 6, std::min(width, cell(m.naturalWidth(section.noteText, noteStyle)) + 2), noteH};
            flowBottom += 6 + noteH;
        }
        if (std::any_of(section.buttons.begin(), section.buttons.end(), [](const AboutButton& b) { return b.below; })) {
            flowBottom = flow(true, flowBottom + 6);
        }
        section.bar = section.barText = {};
        if (section.percent >= 0) {
            const double textH = textHeight(m, styledText(theme, "100%", theme.pixelSize.smaller));
            const double barW = std::max(0.0, std::min(width - 50, 360.0));
            section.bar = {0, flowBottom + 6 + (textH - 8) / 2, barW, 8};
            section.barText = {barW + 10, flowBottom + 6, 40, textH};
            flowBottom += 6 + textH;
        }
        section.height = flowBottom - top;
        y = flowBottom + kSectionSpacing;
    }
    columnHeight_ = relative_.empty() ? 0 : y - kSectionSpacing;
}

double AboutPage::layoutColumn(double x, double y, double width) {
    build(width);
    placed_ = relative_;
    for (AboutSection& s : placed_) {
        s.headerIcon = offset(s.headerIcon, x, y);
        s.headerText = offset(s.headerText, x, y);
        s.logo = offset(s.logo, x, y);
        s.name = offset(s.name, x, y);
        s.link = offset(s.link, x, y);
        s.note = offset(s.note, x, y);
        s.bar = offset(s.bar, x, y);
        s.barText = offset(s.barText, x, y);
        for (AboutButton& b : s.buttons) {
            b.rect = offset(b.rect, x, y);
            b.icon = offset(b.icon, x, y);
            b.text = offset(b.text, x, y);
        }
    }
    return columnHeight_;
}

const std::vector<AboutSection>& AboutPage::sections() {
    maxContentY();  // lays the column out at the current viewport
    return placed_;
}

AboutPage::Target AboutPage::targetAt(double x, double y) const {
    if (!viewport().contains(x, y)) return {};
    for (size_t s = 0; s < placed_.size(); ++s) {
        const AboutSection& section = placed_[s];
        if (!section.linkText.empty() && section.link.contains(x, y)) return {static_cast<int>(s), -1};
        for (size_t b = 0; b < section.buttons.size(); ++b) {
            if (section.buttons[b].rect.contains(x, y)) return {static_cast<int>(s), static_cast<int>(b)};
        }
    }
    return {};
}

cairo_surface_t* AboutPage::logo(size_t section, int scale) {
    if (section >= logos_.size()) return nullptr;
    if (logoScales_[section] == scale) return logos_[section];
    if (logos_[section]) cairo_surface_destroy(logos_[section]);
    logos_[section] = nullptr;
    logoScales_[section] = scale;  // a missing file is not retried every frame
    std::error_code ec;
    const std::filesystem::path& file = logoFiles_[section];
    if (!file.empty() && std::filesystem::exists(file, ec)) {
        logos_[section] = loadIconSurface(file, static_cast<int>(kLogoSize) * scale, env_.iconCacheDir);
    }
    return logos_[section];
}

void AboutPage::drawColumn(cairo_t* cr, int scale) {
    const Theme& theme = env_.theme;
    const Color onSecondary = theme.color("colOnSecondaryContainer");
    for (size_t s = 0; s < placed_.size(); ++s) {
        const AboutSection& section = placed_[s];
        const TextStyle titleStyle = styledText(theme, section.title, theme.pixelSize.larger);
        // ContentSection's header: glyphs on Qt's baselines.
        drawTextOnQtBaseline(cr, env_.measurer, section.symbol, materialSymbol(theme, theme.pixelSize.hugeass, 0),
                             section.headerIcon, onSecondary);
        drawTextOnQtBaseline(cr, env_.measurer, section.title, titleStyle, section.headerText, onSecondary);

        if (cairo_surface_t* image = section.nameText.empty() ? nullptr : logo(s, scale)) {
            const double iw = cairo_image_surface_get_width(image);
            const double ih = cairo_image_surface_get_height(image);
            if (iw > 0 && ih > 0) {
                const double fit = std::min(section.logo.w / iw, section.logo.h / ih);
                cairo_save(cr);
                if (s == 1) {
                    // miipium's picture is shown as a circle (the Teto avatar).
                    cairo_new_path(cr);
                    cairo_arc(cr, section.logo.cx(), section.logo.cy(), std::min(section.logo.w, section.logo.h) / 2, 0,
                              2 * M_PI);
                    cairo_clip(cr);
                }
                cairo_translate(cr, section.logo.x + (section.logo.w - iw * fit) / 2,
                                section.logo.y + (section.logo.h - ih * fit) / 2);
                cairo_scale(cr, fit, fit);
                cairo_set_source_surface(cr, image, 0, 0);
                cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
                cairo_paint(cr);
                cairo_restore(cr);
            }
        }
        drawText(cr, section.nameText, styledText(theme, section.nameText, theme.pixelSize.title), section.name,
                 theme.color("colOnLayer0"), HAlign::Left, false);
        // textFormat: Text.MarkdownText turns the URL into a link in the palette's Link colour.
        drawText(cr, section.linkText, styledText(theme, section.linkText, theme.pixelSize.normal), section.link,
                 env_.linkColor, HAlign::Left, false);

        if (!section.noteText.empty()) {
            drawText(cr, section.noteText, styledText(theme, section.noteText, theme.pixelSize.smaller), section.note,
                     theme.color("colSubtext"), HAlign::Left, true);
        }

        if (section.percent >= 0) {
            fillRounded(cr, section.bar, section.bar.h / 2, theme.color("colSecondaryContainer"));
            Rect done = section.bar;
            done.w *= section.percent / 100.0;
            if (done.w > 0) fillRounded(cr, done, done.h / 2, theme.color("colPrimary"));
            const std::string percent = std::to_string(section.percent) + "%";
            drawText(cr, percent, styledText(theme, percent, theme.pixelSize.smaller), section.barText,
                     theme.color("colSubtext"), HAlign::Left, false);
        }

        for (size_t b = 0; b < section.buttons.size(); ++b) {
            const AboutButton& button = section.buttons[b];
            const bool hovered = hovered_.section == static_cast<int>(s) && hovered_.button == static_cast<int>(b);
            const bool down = pressed_.section == static_cast<int>(s) && pressed_.button == static_cast<int>(b);
            const Color rest = theme.color("colLayer2");
            fx_.rippleButton(cr, fxKey(0, s, b), button.rect, theme.rounding.small, rest,
                             hovered ? theme.color("colLayer1Hover") : rest, theme.color("colLayer1Active"), down,
                             pressX_, pressY_, theme);
            drawText(cr, button.symbol, materialSymbol(theme, theme.pixelSize.larger, button.fill ? 1 : 0),
                     button.icon, onSecondary, HAlign::Left, false);
            drawText(cr, button.label, styledText(theme, button.label, theme.pixelSize.small), button.text,
                     onSecondary, HAlign::Left, false);
        }
    }
}

void AboutPage::columnHover(double x, double y) {
    hovered_ = targetAt(x, y);
}

void AboutPage::columnPress(double x, double y, uint32_t button) {
    if (button != kSettingsLeftButton) return;
    pressed_ = targetAt(x, y);
    pressX_ = x;
    pressY_ = y;
}

void AboutPage::columnRelease(double x, double y, uint32_t button) {
    if (button != kSettingsLeftButton) return;
    const Target was = pressed_;
    pressed_ = {};
    if (was.section < 0) return;
    if (was.button >= static_cast<int>(placed_[static_cast<size_t>(was.section)].buttons.size())) return;
    const AboutSection& section = placed_[static_cast<size_t>(was.section)];
    if (was.button < 0) {
        // onLinkActivated: released over the link that was pressed.
        const Target now = targetAt(x, y);
        if (now.section == was.section && now.button < 0) host_.openUrl(section.linkText);
        return;
    }
    // An update only starts when released on its own button.
    const std::string& update = section.buttons[static_cast<size_t>(was.button)].update;
    if (!update.empty()) {
        const Target now = targetAt(x, y);
        if (now.section == was.section && now.button == was.button) updateClicked(std::string(update));
        return;
    }
    // RippleButton clicks on release wherever the pointer is; an empty URL opens nothing.
    const std::string& url = section.buttons[static_cast<size_t>(was.button)].url;
    if (!url.empty()) host_.openUrl(url);
}

}  // namespace codenamemeep
