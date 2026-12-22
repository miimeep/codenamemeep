#include "osk/osk.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <map>

#include <nlohmann/json.hpp>

#include "ui/paint.h"

namespace codenamemeep {

namespace {

constexpr double kBase = 45;       // OskKey baseWidth / baseHeight
constexpr double kSpacing = 5;     // key rows and RowLayout spacing
constexpr double kPadding = 10;    // oskBackground.padding
constexpr double kControl = 40;    // OskControlButton
constexpr std::chrono::milliseconds kCapsWindow{300};

double widthFactor(const std::string& shape) {
    static const std::map<std::string, double> kWidths{{"normal", 1}, {"fn", 1},      {"tab", 1.6},
                                                       {"caps", 1.9},  {"shift", 2.5}, {"control", 1.3}};
    const auto it = kWidths.find(shape);
    return it == kWidths.end() ? 1 : it->second;
}

double heightFactor(const std::string& shape) { return shape == "fn" ? 0.7 : 1; }

bool fills(const std::string& shape) { return shape == "space" || shape == "expand"; }

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

}  // namespace

OskLayoutData loadOskLayout(const std::filesystem::path& file, const std::string& name) {
    OskLayoutData data;
    std::ifstream in(file);
    const nlohmann::json root = nlohmann::json::parse(in, nullptr, false);
    if (root.is_discarded() || !root.contains("byName")) return data;
    const auto& layouts = root["byName"];
    std::string chosen = layouts.contains(name) ? name : root.value("defaultLayout", std::string());
    if (!layouts.contains(chosen)) {
        if (layouts.empty()) return data;
        chosen = layouts.begin().key();
    }
    data.name = chosen;
    for (const auto& row : layouts[chosen].value("keys", nlohmann::json::array())) {
        std::vector<OskKey> keys;
        for (const auto& k : row) {
            OskKey key;
            key.label = k.value("label", std::string());
            key.labelShift = k.value("labelShift", std::string());
            key.labelCaps = k.value("labelCaps", std::string());
            key.shape = k.value("shape", std::string("normal"));
            key.keytype = k.value("keytype", std::string("normal"));
            key.keycode = k.value("keycode", 0);
            keys.push_back(std::move(key));
        }
        data.rows.push_back(std::move(keys));
    }
    return data;
}

OskView::OskView(const Theme& theme, OskLayoutData layout, bool pinned, Env env)
    : theme_(theme), data_(std::move(layout)), pinned_(pinned), env_(std::move(env)) {}

void OskView::setWidth(double outputWidth) {
    // OskContent: a ColumnLayout of RowLayouts; every row is as wide as the
    // widest one, and its space/expand keys share what is left.
    std::vector<double> rowWidths;
    std::vector<double> rowHeights;
    double contentWidth = 0;
    for (const auto& row : data_.rows) {
        double w = 0;
        double h = 0;
        for (const OskKey& key : row) {
            w += kBase * widthFactor(key.shape);
            h = std::max(h, kBase * heightFactor(key.shape));
        }
        w += kSpacing * static_cast<double>(row.empty() ? 0 : row.size() - 1);
        rowWidths.push_back(w);
        rowHeights.push_back(h);
        contentWidth = std::max(contentWidth, w);
    }
    double contentHeight = 0;
    for (size_t i = 0; i < rowHeights.size(); ++i) contentHeight += rowHeights[i] + (i ? kSpacing : 0);

    // RowLayout: [buttons column] 5 [separator 1] 5 [content]
    const double controlsHeight = kControl * 2 + kSpacing;
    const double innerWidth = kControl + kSpacing + 1 + kSpacing + contentWidth;
    const double innerHeight = std::max(controlsHeight, contentHeight);
    const double margin = theme_.sizes.elevationMargin;
    const double bgWidth = innerWidth + kPadding * 2;
    const double bgHeight = innerHeight + kPadding * 2;
    windowHeight_ = std::ceil(bgHeight + margin * 2);
    background_ = {std::round((outputWidth - bgWidth) / 2), margin, bgWidth, bgHeight};

    const double left = background_.x + kPadding;
    const double top = background_.y + kPadding;
    const double controlsTop = top + (innerHeight - controlsHeight) / 2;
    pinButton_ = {left, controlsTop, kControl, kControl};
    hideButton_ = {left, controlsTop + kControl + kSpacing, kControl, kControl};
    separator_ = {left + kControl + kSpacing, top + 20, 1, std::max(0.0, innerHeight - 40)};

    keys_.clear();
    const double contentLeft = separator_.x + 1 + kSpacing;
    double y = top + (innerHeight - contentHeight) / 2;
    for (size_t r = 0; r < data_.rows.size(); ++r) {
        const auto& row = data_.rows[r];
        size_t fillCount = 0;
        for (const OskKey& key : row) fillCount += fills(key.shape) ? 1 : 0;
        const double extra = fillCount ? (contentWidth - rowWidths[r]) / static_cast<double>(fillCount) : 0;
        double x = contentLeft;
        for (const OskKey& key : row) {
            const double w = kBase * widthFactor(key.shape) + (fills(key.shape) ? extra : 0);
            const double h = kBase * heightFactor(key.shape);
            keys_.push_back({{x, y + (rowHeights[r] - h) / 2, w, h}, &key, false});
            x += w + kSpacing;
        }
        y += rowHeights[r] + kSpacing;
    }
    hovered_ = pressed_ = -1;
    needsDraw = true;
}

std::string OskView::label(const OskKey& key) const {
    const std::string name = lower(key.label);
    if (name == "backspace") return "backspace";
    if (name == "enter" || name == "return") return "subdirectory_arrow_left";
    if (shiftMode_ == 2) {
        return !key.labelCaps.empty() ? key.labelCaps : !key.labelShift.empty() ? key.labelShift : key.label;
    }
    if (shiftMode_ == 1) return !key.labelShift.empty() ? key.labelShift : key.label;
    return key.label;
}

void OskView::draw(cairo_t* cr) const {
    const double radius = theme_.rounding.windowRounding;
    drawShadow(cr, background_, radius, theme_.color("colShadow"), 0.9 * theme_.sizes.elevationMargin);
    fillRounded(cr, background_, radius, theme_.color("colLayer0"));

    // GroupButtons: transparent until hovered; the pin is toggled while pinned.
    auto control = [&](const Rect& r, Control which, const char* icon, bool toggled) {
        const bool hover = hoveredControl_ == which;
        const bool down = pressedControl_ == which;
        Color bg = toggled ? theme_.color(down ? "colPrimaryActive" : hover ? "colPrimaryHover" : "colPrimary")
                           : withAlpha(theme_.color(down ? "colLayer1Active" : "colLayer1Hover"), down || hover ? 1 : 0);
        fillRounded(cr, r, theme_.rounding.normal, bg);
        drawSymbol(cr, icon, theme_, theme_.pixelSize.larger, r,
                   toggled ? theme_.m3("m3onPrimary") : theme_.color("colOnLayer0"));
    };
    control(pinButton_, Control::Pin, "keep", pinned_);
    control(hideButton_, Control::Hide, "keyboard_hide", false);
    cairo_rectangle(cr, separator_.x, separator_.y, separator_.w, separator_.h);
    setColor(cr, theme_.color("colOutlineVariant"));
    cairo_fill(cr);

    for (size_t i = 0; i < keys_.size(); ++i) {
        const KeyBox& box = keys_[i];
        const OskKey& key = *box.key;
        if (key.shape == "empty") continue;  // transparent and disabled
        const bool toggled = isShift(key) ? shiftMode_ != 0 : box.toggled;
        const bool hover = hovered_ == static_cast<int>(i);
        const bool down = pressed_ == static_cast<int>(i);
        const Color bg = toggled ? theme_.color(down ? "colPrimaryActive" : hover ? "colPrimaryHover" : "colPrimary")
                                 : theme_.color(down ? "colLayer1Active" : hover ? "colLayer1Hover" : "colLayer1");
        fillRounded(cr, box.rect, theme_.rounding.small, bg);
        const Color fg = toggled ? theme_.m3("m3onPrimary") : theme_.color("colOnLayer1");
        const std::string name = lower(key.label);
        if (name == "backspace" || name == "enter" || name == "return") {
            drawSymbol(cr, label(key), theme_, theme_.pixelSize.huge, box.rect, fg);
        } else {
            const double size = key.shape == "fn" ? theme_.pixelSize.small : theme_.pixelSize.large;
            const std::string text = label(key);
            drawText(cr, text, styledText(theme_, text, size), box.rect, fg, HAlign::Center, false);
        }
    }
}

int OskView::hit(double x, double y) const {
    for (size_t i = 0; i < keys_.size(); ++i) {
        if (keys_[i].key->shape != "empty" && keys_[i].rect.contains(x, y)) return static_cast<int>(i);
    }
    return -1;
}

OskView::Control OskView::controlAt(double x, double y) const {
    if (pinButton_.contains(x, y)) return Control::Pin;
    if (hideButton_.contains(x, y)) return Control::Hide;
    return Control::None;
}

void OskView::pointerMotion(double x, double y) {
    const int h = hit(x, y);
    const Control c = controlAt(x, y);
    if (h != hovered_ || c != hoveredControl_) needsDraw = true;
    hovered_ = h;
    hoveredControl_ = c;
}

void OskView::pointerLeave() {
    if (hovered_ >= 0 || hoveredControl_ != Control::None) needsDraw = true;
    hovered_ = -1;
    hoveredControl_ = Control::None;
}

void OskView::releaseShiftKeys() {
    for (int code : {42, 54}) {
        env_.key(code, false);
        std::erase(down_, code);
    }
    shiftMode_ = 0;
    capsTimerStarted_ = false;  // onShiftModeChanged: back to 0
}

void OskView::press(double x, double y) {
    const Control c = controlAt(x, y);
    if (c != Control::None) {
        pressedControl_ = c;
        if (c == Control::Pin) pinned_ = !pinned_;  // downAction
        needsDraw = true;
        return;
    }
    pressed_ = hit(x, y);
    if (pressed_ < 0) return;
    const OskKey& key = *keys_[static_cast<size_t>(pressed_)].key;
    // downAction: Ydotool.press(keycode); a first Shift turns shift mode on.
    env_.key(key.keycode, true);
    if (std::find(down_.begin(), down_.end(), key.keycode) == down_.end()) down_.push_back(key.keycode);
    if (isShift(key) && shiftMode_ == 0) shiftMode_ = 1;
    needsDraw = true;
}

void OskView::release() {
    if (pressedControl_ != Control::None) {
        const Control c = pressedControl_;
        pressedControl_ = Control::None;
        needsDraw = true;
        if (c == Control::Hide && hoveredControl_ == Control::Hide && env_.hide) env_.hide();  // onClicked
        return;
    }
    if (pressed_ < 0) return;
    KeyBox& box = keys_[static_cast<size_t>(pressed_)];
    const OskKey& key = *box.key;
    pressed_ = -1;
    needsDraw = true;
    if (key.keytype == "normal") {
        env_.key(key.keycode, false);
        std::erase(down_, key.keycode);
        if (shiftMode_ == 1) releaseShiftKeys();
    } else if (isShift(key)) {
        if (shiftMode_ == 1) {
            const auto now = std::chrono::steady_clock::now();
            if (!capsTimerStarted_) {
                capsTimerStarted_ = true;  // capsLockTimer.startWaiting()
                capsTimerAt_ = now;
            } else if (now - capsTimerAt_ < kCapsWindow) {
                shiftMode_ = 2;  // a second Shift within 300 ms: caps lock
            } else {
                releaseShiftKeys();
            }
        } else if (shiftMode_ == 2) {
            releaseShiftKeys();
        }
    } else if (key.keytype == "modkey") {
        box.toggled = !box.toggled;
        if (!box.toggled) {
            env_.key(key.keycode, false);
            std::erase(down_, key.keycode);
        }
    }
}

void OskView::releaseAll() {
    for (int code : down_) env_.key(code, false);
    down_.clear();
    for (KeyBox& box : keys_) box.toggled = false;
    shiftMode_ = 0;
    capsTimerStarted_ = false;
    pressed_ = -1;
    needsDraw = true;
}

}  // namespace codenamemeep
