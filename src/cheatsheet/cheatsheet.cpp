#include "cheatsheet/cheatsheet.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <regex>

#include <nlohmann/json.hpp>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace codenamemeep {

namespace {

constexpr double kPadding = 20;      // cheatsheetBackground.padding
constexpr double kColumnGap = 40;    // columnSpacing (after each comment)
constexpr double kTitleGap = 7;      // titleSpacing
constexpr double kLineGap = 4;
constexpr double kFlowGap = 10;      // Flow spacing
constexpr double kToolbarHeight = 56;

std::string replaceFirst(std::string s, const std::string& from, const std::string& to) {
    const size_t at = s.find(from);
    if (at != std::string::npos) s.replace(at, from.size(), to);
    return s;
}

bool hasDigit(const std::string& s) {
    return std::any_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c); });
}

std::string lowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// containsNonFirstRepetitive: binds 2..9 and right/up/down are folded into
// the "1" / "left" one.
bool nonFirstRepetitive(const std::string& key) {
    const std::string lower = lowerAscii(key);
    if (lower.find("mouse") != std::string::npos || lower.find("page") != std::string::npos) return false;
    if (hasDigit(key) && key.find('1') == std::string::npos) return true;
    static const std::regex kDirections("^(right|up|down)\\b", std::regex::icase);
    return std::regex_search(key, kDirections);
}

bool firstRepetitive(const std::string& key) {
    return key.find('1') != std::string::npos || lowerAscii(key).find("left") != std::string::npos;
}

std::vector<std::string> modMaskToStringList(int mask) {
    std::vector<std::string> list;
    if (mask & (1 << 2)) list.emplace_back("Ctrl");
    if (mask & (1 << 6)) list.emplace_back("Super");
    if (mask & (1 << 0)) list.emplace_back("Shift");
    if (mask & (1 << 3)) list.emplace_back("Alt");
    if (mask & (1 << 1)) list.emplace_back("Caps");
    if (mask & (1 << 4)) list.emplace_back("Mod2");
    if (mask & (1 << 5)) list.emplace_back("Mod3");
    if (mask & (1 << 7)) list.emplace_back("Mod5");
    return list;
}

}  // namespace

std::vector<HyprBind> parseBindsJson(const std::string& text) {
    std::vector<HyprBind> binds;
    const nlohmann::json j = nlohmann::json::parse(text, nullptr, false);
    if (!j.is_array()) return binds;
    for (const auto& b : j) {
        if (!b.is_object()) continue;
        HyprBind bind;
        // value() throws on a wrong-typed field.
        if (const auto it = b.find("modmask"); it != b.end() && it->is_number_integer()) bind.modmask = it->get<int>();
        if (const auto it = b.find("key"); it != b.end() && it->is_string()) bind.key = it->get<std::string>();
        if (const auto it = b.find("description"); it != b.end() && it->is_string()) {
            bind.description = it->get<std::string>();
        }
        binds.push_back(std::move(bind));
    }
    return binds;
}

std::vector<std::string> bindCategories(const std::vector<HyprBind>& binds) {
    std::vector<std::string> groups;
    for (const HyprBind& bind : binds) {
        const size_t colon = bind.description.find(':');
        if (colon == std::string::npos || colon == 0) continue;
        std::string group = bind.description.substr(0, colon);
        if (std::find(groups.begin(), groups.end(), group) == groups.end()) groups.push_back(std::move(group));
    }
    return groups;
}

CheatsheetOptions cheatsheetOptions(const SettingsStore& config) {
    CheatsheetOptions o;
    o.superKey = config.getString("cheatsheet.superKey");
    o.splitButtons = config.getBool("cheatsheet.splitButtons", false);
    o.keySize = config.getDouble("cheatsheet.fontSize.key", 12);
    o.commentSize = config.getDouble("cheatsheet.fontSize.comment", 12);
    if (o.commentSize <= 0) o.commentSize = 12;
    return o;
}

std::vector<CheatCategory> cheatsheetCategories(const std::vector<HyprBind>& binds, const CheatsheetOptions& options) {
    std::map<std::string, std::string> subs{{"Super", ""},          {"mouse_up", "Scroll ↓"}, {"mouse_down", "Scroll ↑"},
                                            {"mouse:272", "LMB"},   {"mouse:273", "RMB"},     {"mouse:275", "MouseBack"},
                                            {"Slash", "/"},         {"Hash", "#"},            {"Return", "Enter"}};
    if (!options.superKey.empty()) subs["Super"] = options.superKey;
    auto sub = [&](const std::string& key) {
        const auto it = subs.find(key);
        return it != subs.end() && !it->second.empty() ? it->second : key;
    };
    auto transformKey = [&](const std::string& key) {
        return replaceFirst(replaceFirst(sub(key), "1", "<Number>"), "Left", "<Direction>");
    };
    auto transformDescription = [&](const HyprBind& bind, const std::string& category) {
        std::string d = bind.description;
        if (!category.empty()) {
            const std::regex prefix("\\s*" + std::regex_replace(category, std::regex(R"([.^$|()\[\]{}*+?\\])"), R"(\$&)")
                                    + "\\s*:\\s*");
            d = std::regex_replace(d, prefix, "", std::regex_constants::format_first_only);
        }
        if (!firstRepetitive(bind.key)) return d;
        d = replaceFirst(d, "1", "<Number>");
        static const std::regex kDirection(" \\b(left|right|up|down)\\b", std::regex::icase);
        return std::regex_replace(d, kDirection, " <Direction>", std::regex_constants::format_first_only);
    };

    std::vector<std::string> names = bindCategories(binds);
    names.emplace_back();  // the uncategorized ones
    std::vector<CheatCategory> out;
    for (const std::string& name : names) {
        CheatCategory category;
        category.title = name.empty() ? "Uncategorized" : name;
        for (const HyprBind& bind : binds) {
            if (bind.description.empty() || nonFirstRepetitive(bind.key)) continue;
            const size_t colon = bind.description.find(':');
            const bool matches = name.empty() ? colon == std::string::npos
                                              : colon != std::string::npos && bind.description.substr(0, colon) == name;
            if (!matches) continue;
            CheatLine line;
            std::vector<std::string> mods;
            for (const std::string& mod : modMaskToStringList(bind.modmask)) mods.push_back(sub(mod));
            if (!mods.empty()) {
                if (options.splitButtons) {
                    line.mods = mods;
                } else {
                    std::string joined;
                    for (size_t i = 0; i < mods.size(); ++i) joined += (i ? " " : "") + mods[i];
                    line.mods = {joined};
                }
                for (std::string& m : line.mods) m = transformKey(m);
            }
            if (bind.key != "SUPER_L" && bind.key != "SUPER_R") line.key = transformKey(bind.key);
            line.comment = transformDescription(bind, name);
            category.lines.push_back(std::move(line));
        }
        if (!category.lines.empty()) out.push_back(std::move(category));
    }
    return out;
}

CheatsheetView::CheatsheetView(const Theme& theme, const Translation& tr, const TextMeasurer& measurer,
                               std::vector<CheatCategory> categories, CheatsheetOptions options, Env env)
    : theme_(theme), tr_(tr), measurer_(measurer), categories_(std::move(categories)), options_(std::move(options)),
      env_(std::move(env)) {}

double CheatsheetView::keyWidth(const std::string& text) const {
    const TextStyle style{theme_.fontFamily.monospace, options_.keySize, {}};
    return std::ceil(measurer_.naturalWidth(text, style)) + 6 * 2 + 1 * 2;
}

double CheatsheetView::keyHeight() const {
    const TextStyle style{theme_.fontFamily.monospace, options_.keySize, {}};
    return std::ceil(measurer_.lineHeight(style)) + 1 * 2 + 1 * 2 + 2;
}

void CheatsheetView::setSize(double width, double height) {
    // CheatsheetKeybinds: 70% of the screen, the Flickable inset by rounding.small.
    const double pageWidth = std::round(width * 0.7);
    const double pageHeight = std::round(height * 0.7);
    const double contentHeight = kToolbarHeight + 10 + 5 + pageHeight;
    background_ = {std::round((width - pageWidth - kPadding * 2) / 2), std::round((height - contentHeight - kPadding * 2) / 2),
                   pageWidth + kPadding * 2, contentHeight + kPadding * 2};
    toolbar_ = {0, background_.y + kPadding, 0, kToolbarHeight};
    const TextStyle tabStyle = styledText(theme_, tr_.tr("Keybinds"), theme_.pixelSize.small);
    const double tabWidth = 12 + theme_.pixelSize.larger + 6 + std::ceil(measurer_.naturalWidth(tr_.tr("Keybinds"), tabStyle)) + 16;
    toolbar_.w = tabWidth + 16;
    toolbar_.x = std::round(width / 2 - toolbar_.w / 2);
    tab_ = {toolbar_.x + 8, toolbar_.y + 8, tabWidth, toolbar_.h - 16};
    const double pageTop = toolbar_.y + toolbar_.h + 10 + 5;
    const double margin = theme_.rounding.small;
    content_ = {background_.x + kPadding + margin, pageTop + margin, pageWidth - margin * 2, pageHeight - margin * 2};
    close_ = {background_.x + background_.w - 20 - 40, background_.y + 20, 40, 40};

    // Flow { flow: TopToBottom; spacing: 10 } in the page's height.
    const TextStyle titleStyle = styledText(theme_, "Aa", theme_.pixelSize.title);
    const double titleHeight = std::ceil(measurer_.lineHeight(titleStyle));
    const double lineHeight = std::max(keyHeight(), std::ceil(measurer_.lineHeight(
                                                        styledText(theme_, "Aa", options_.commentSize))));
    placed_.clear();
    double x = 0;
    double y = 0;
    double columnWidth = 0;
    for (size_t i = 0; i < categories_.size(); ++i) {
        const CheatCategory& c = categories_[i];
        double bindWidth = 0;
        double commentWidth = 0;
        for (const CheatLine& line : c.lines) {
            double w = 0;
            for (const std::string& mod : line.mods) w += keyWidth(mod) + 4;
            if (!line.key.empty()) {
                if (!line.mods.empty()) {
                    w += std::ceil(measurer_.naturalWidth("+", styledText(theme_, "+", theme_.pixelSize.small))) + 4;
                }
                w += keyWidth(line.key);
            } else if (w > 0) {
                w -= 4;
            }
            bindWidth = std::max(bindWidth, w);
            commentWidth = std::max(
                commentWidth, std::ceil(measurer_.naturalWidth(line.comment, styledText(theme_, line.comment, options_.commentSize))));
        }
        const double titleWidth = std::ceil(measurer_.naturalWidth(c.title, titleStyle));
        const double w = std::max(titleWidth, bindWidth + 16 + commentWidth + kColumnGap);
        const double h = titleHeight + kTitleGap + static_cast<double>(c.lines.size()) * (lineHeight + kLineGap) - kLineGap;
        if (y > 0 && y + h > content_.h) {
            x += columnWidth + kFlowGap;
            y = 0;
            columnWidth = 0;
        }
        placed_.push_back({i, {x, y, w, h}, bindWidth});
        y += h + kFlowGap;
        columnWidth = std::max(columnWidth, w);
    }
    contentWidth_ = x + columnWidth;
    scrollX_ = std::clamp(scrollX_, 0.0, std::max(0.0, contentWidth_ - content_.w));
    needsDraw = true;
}

void CheatsheetView::drawKey(cairo_t* cr, const std::string& text, double x, double centerY) const {
    // KeyboardKey: a colOnLayer0 "border" rectangle with the face inset 1 px
    // (3 px at the bottom).
    const double w = keyWidth(text);
    const double h = keyHeight();
    const Rect outer{x, std::round(centerY - h / 2), w, h};
    fillRounded(cr, outer, 5, theme_.color("colOnLayer0"));
    const Rect face{outer.x + 1, outer.y + 1, outer.w - 2, outer.h - 2 - 2};
    fillRounded(cr, face, 4, theme_.m3("m3surfaceContainerLow"));
    drawText(cr, text, TextStyle{theme_.fontFamily.monospace, options_.keySize, {}}, face, theme_.color("colOnLayer0"),
             HAlign::Center, false);
}

void CheatsheetView::draw(cairo_t* cr) const {
    const double radius = theme_.rounding.windowRounding;
    drawShadow(cr, background_, radius, theme_.color("colShadow"), 0.9 * theme_.sizes.elevationMargin);
    fillRounded(cr, background_, radius, theme_.color("colLayer0"));
    strokeRoundedBorder(cr, background_, radius, theme_.color("colLayer0Border"));

    // Toolbar with its one tab (the Elements page is not ported).
    fillRounded(cr, toolbar_, toolbar_.h / 2, theme_.m3("m3surfaceContainer"));
    fillRounded(cr, tab_, tab_.h / 2, theme_.color("colSecondaryContainer"));
    const Color onTab = theme_.color("colOnSecondaryContainer");
    drawSymbol(cr, "keyboard", theme_, theme_.pixelSize.larger,
               {tab_.x + 12, tab_.y, static_cast<double>(theme_.pixelSize.larger), tab_.h}, onTab, 0, 1);
    const std::string tabText = tr_.tr("Keybinds");
    const double textX = tab_.x + 12 + theme_.pixelSize.larger + 6;
    drawText(cr, tabText, styledText(theme_, tabText, theme_.pixelSize.small), {textX, tab_.y, tab_.x + tab_.w - textX, tab_.h},
             onTab, HAlign::Left, false);

    // Close button (RippleButton, rounding.full)
    if (closeHovered_ || closePressed_) {
        fillRounded(cr, close_, 20, theme_.color(closePressed_ ? "colLayer1Active" : "colLayer1Hover"));
    }
    drawSymbol(cr, "close", theme_, theme_.pixelSize.title, close_, theme_.color("colOnLayer0"));

    cairo_save(cr);
    roundedRect(cr, content_, theme_.rounding.small);
    cairo_clip(cr);
    const Color text = theme_.color("colOnLayer0");
    const TextStyle titleStyle = styledText(theme_, "Aa", theme_.pixelSize.title);
    const double titleHeight = std::ceil(measurer_.lineHeight(titleStyle));
    const double lineHeight = std::max(keyHeight(), std::ceil(measurer_.lineHeight(
                                                        styledText(theme_, "Aa", options_.commentSize))));
    for (const Placed& p : placed_) {
        const double left = content_.x + p.rect.x - scrollX_;
        if (left > content_.x + content_.w || left + p.rect.w < content_.x) continue;
        const double top = content_.y + p.rect.y;
        const CheatCategory& c = categories_[p.category];
        drawText(cr, c.title, styledText(theme_, c.title, theme_.pixelSize.title), {left, top, p.rect.w, titleHeight}, text,
                 HAlign::Left, false);
        double y = top + titleHeight + kTitleGap;
        for (const CheatLine& line : c.lines) {
            const double cy = y + lineHeight / 2;
            double x = left;
            for (const std::string& mod : line.mods) {
                drawKey(cr, mod, x, cy);
                x += keyWidth(mod) + 4;
            }
            if (!line.key.empty()) {
                if (!line.mods.empty()) {
                    const double plus = std::ceil(measurer_.naturalWidth("+", styledText(theme_, "+", theme_.pixelSize.small)));
                    drawText(cr, "+", styledText(theme_, "+", theme_.pixelSize.small), {x, y, plus, lineHeight}, text,
                             HAlign::Left, false);
                    x += plus + 4;
                }
                drawKey(cr, line.key, x, cy);
            }
            const double commentX = left + p.bindWidth + 16;
            drawText(cr, line.comment, styledText(theme_, line.comment, options_.commentSize),
                     {commentX, y, p.rect.w - (commentX - left), lineHeight}, text, HAlign::Left, false);
            y += lineHeight + kLineGap;
        }
    }
    cairo_restore(cr);
}

void CheatsheetView::pointerMotion(double x, double y) {
    const bool over = close_.contains(x, y);
    if (over != closeHovered_) needsDraw = true;
    closeHovered_ = over;
}

void CheatsheetView::pointerLeave() {
    if (closeHovered_) needsDraw = true;
    closeHovered_ = false;
}

void CheatsheetView::press(double x, double y) {
    closePressed_ = close_.contains(x, y);
    pressedOutside_ = !background_.contains(x, y);
    needsDraw = true;
}

void CheatsheetView::release(double x, double y) {
    const bool close = closePressed_ && close_.contains(x, y);
    const bool outside = pressedOutside_ && !background_.contains(x, y);
    closePressed_ = pressedOutside_ = false;
    needsDraw = true;
    // The close button; a click outside dismisses it (GlobalFocusGrab.addDismissable).
    if ((close || outside) && env_.hide) env_.hide();
}

void CheatsheetView::scroll(double delta) {
    const double before = scrollX_;
    scrollX_ = std::clamp(scrollX_ + delta, 0.0, std::max(0.0, contentWidth_ - content_.w));
    if (scrollX_ != before) needsDraw = true;
}

bool CheatsheetView::key(uint32_t sym) {
    if (sym == XKB_KEY_Escape) {
        if (env_.hide) env_.hide();
        return true;
    }
    if (sym == XKB_KEY_Right || sym == XKB_KEY_Page_Down) {
        scroll(content_.w / 2);
        return true;
    }
    if (sym == XKB_KEY_Left || sym == XKB_KEY_Page_Up) {
        scroll(-content_.w / 2);
        return true;
    }
    return false;
}

}  // namespace codenamemeep
