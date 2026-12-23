#include "waffle/startmenu.h"

#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <optional>

namespace codenamemeep {

namespace {

constexpr double kVisualMargin = 12;
constexpr double kSearchBarHeight = 64;
constexpr double kFooterHeight = 63;
constexpr double kPaneContentWidth = 832;
constexpr int kPinnedColumns = 8;
constexpr int kPinnedMaxRows = 3;
constexpr double kAppW = 96;
constexpr double kAppH = 84;
constexpr double kTile = 156;
constexpr int kResultLimit = 20;
constexpr int kMaxPerCategory = 4;

enum StartFx : unsigned { kFxTarget = 1 };

struct Category {
    const char* name;
    std::vector<std::string> categories;
};

const std::vector<Category>& aggregatedCategories() {
    static const std::vector<Category> list = {
        {"Productivity", {"Development", "Education", "Network", "Office"}},
        {"Utilities & Tools", {"Utility", "Science"}},
        {"Creativity", {"AudioVideo", "Graphics"}},
        {"System", {"Settings", "System"}},
        {"Other", {"Game"}},
    };
    return list;
}

std::string lowerCase(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// The last UTF-8 character (or word, with Ctrl) of `s` removed.
void eraseBack(std::string& s, bool word) {
    if (s.empty()) return;
    if (word) {
        size_t end = s.size();
        while (end > 0 && std::isspace(static_cast<unsigned char>(s[end - 1]))) --end;
        while (end > 0 && !std::isspace(static_cast<unsigned char>(s[end - 1]))) --end;
        s.erase(end);
        return;
    }
    size_t cut = s.size() - 1;
    while (cut > 0 && (static_cast<unsigned char>(s[cut]) & 0xC0) == 0x80) --cut;
    s.erase(cut);
}

}  // namespace

std::string fluentFromMaterial(const std::string& icon) {
    if (icon == "calculate") return "calculator";
    if (icon == "keyboard_return") return "arrow-enter-left";
    if (icon == "open_in_new") return "open";
    if (icon == "settings_suggest") return "wand";
    if (icon == "terminal") return "app-generic";
    if (icon == "travel_explore") return "globe-search";
    if (icon == "keep") return "pin";
    if (icon == "keep_off") return "pin-off";
    return "apps";
}

StartMenuView::StartMenuView(WaffleKit& kit, Env env) : kit_(kit), env_(std::move(env)) {
    if (env_.makeSearch) search_ = env_.makeSearch();
    slide_.jump(0);
    slide_.animateTo(1, waffleTransitions().open, Clock::now());
    if (!env_.initialQuery.empty()) setQuery(env_.initialQuery);
}

StartMenuView::~StartMenuView() {
    kit_.release(fx_);
}

void StartMenuView::setQuery(const std::string& query) {
    query_ = query;
    current_ = 0;
    resultScroll_ = 0;
    if (search_) search_->setQuery(query_, Clock::now());
    needsDraw = true;
}

void StartMenuView::beginClose() {
    if (closing_) return;
    closing_ = true;
    menu_.clear();
    slide_.animateTo(0, waffleTransitions().close, Clock::now());
    needsDraw = true;
}

double StartMenuView::pageHeight() const {
    // 800 in the QML; less on a short screen (the bar and the margins stay visible).
    return std::max(300.0, std::min(800.0, screenH_ - 48 - kVisualMargin * 2 - kSearchBarHeight - 2));
}

double StartMenuView::paneHeight() const {
    return kSearchBarHeight + pageHeight() + 2;
}

PanelLayer StartMenuView::layer() const {
    PanelLayer l;
    l.layer = PanelLayer::Layer::Top;
    const bool bottom = kit_.barAtBottom();
    l.anchor = bottom ? 2u : 1u;
    if (kit_.leftAlignApps()) l.anchor |= 4u;
    l.width = static_cast<int>(paneWidth() + kVisualMargin * 2);
    l.height = static_cast<int>(std::ceil(paneHeight() + kVisualMargin * 2));
    l.exclusiveZone = 0;
    l.keyboard = PanelLayer::Keyboard::OnDemand;
    l.inputEverywhere = true;
    l.focusGrab = !closing_;
    return l;
}

void StartMenuView::setSize(double width, double height) {
    width_ = width;
    height_ = height;
    needsDraw = true;
}

Rect StartMenuView::paneRect(Clock::time_point now) const {
    const double h = paneHeight();
    const double hidden = h + kVisualMargin;
    const double p = slide_.value(now);
    const bool bottom = kit_.barAtBottom();
    const double y = bottom ? kVisualMargin + (1 - p) * hidden : kVisualMargin - (1 - p) * hidden;
    return {kVisualMargin, y, paneWidth(), h};
}

const StartApp* StartMenuView::appById(const std::string& id) const {
    for (const StartApp& app : env_.apps) {
        if (app.id == id) return &app;
    }
    return nullptr;
}

std::vector<const StartApp*> StartMenuView::categoryApps(size_t category) const {
    std::vector<const StartApp*> out;
    if (category >= aggregatedCategories().size()) return out;
    const auto& wanted = aggregatedCategories()[category].categories;
    for (const StartApp& app : env_.apps) {
        const bool match = std::any_of(app.categories.begin(), app.categories.end(), [&](const std::string& c) {
            return std::find(wanted.begin(), wanted.end(), c) != wanted.end();
        });
        if (match) out.push_back(&app);
    }
    return out;
}

std::vector<StartMenuView::Entry> StartMenuView::entries() const {
    std::vector<Entry> out;
    if (!search_) return out;
    const auto& all = search_->results();
    // Clipboard entries are typed by their number ("#7"): one group, not one
    // header each, and not cut to a category's four.
    const std::string clipboard = kit_.t("Clipboard");
    const auto categoryOf = [&clipboard](const LauncherResult& r) {
        return !r.type.empty() && r.type[0] == '#' ? clipboard : r.type;
    };
    std::vector<std::string> categories;
    for (const LauncherResult& r : all) {
        const std::string c = categoryOf(r);
        if (std::find(categories.begin(), categories.end(), c) == categories.end()) categories.push_back(c);
    }
    int total = 0;
    std::string lastSection;
    for (const std::string& category : categories) {
        int count = 0;
        for (const LauncherResult& r : all) {
            if (categoryOf(r) != category) continue;
            if (total >= kResultLimit) break;
            const std::string section = out.empty() ? kit_.t("Best match") : category;
            Entry e{&r, section != lastSection ? section : std::string()};
            lastSection = section;
            out.push_back(e);
            ++total;
            if (++count >= kMaxPerCategory && category != clipboard) break;
        }
        if (total >= kResultLimit) break;
    }
    return out;
}

bool StartMenuView::isHovered(const Target& t) const {
    return inside_ && t.rect.contains(px_, py_) && targetAt(px_, py_) == &t;
}

bool StartMenuView::isDown(const Target& t) const {
    return pressed_ && downButton_ == BTN_LEFT && t.rect.contains(downX_, downY_) && isHovered(t);
}

const StartMenuView::Target* StartMenuView::targetAt(double x, double y) const {
    for (auto it = targets_.rbegin(); it != targets_.rend(); ++it) {
        if (it->rect.contains(x, y)) return &*it;
    }
    return nullptr;
}

void StartMenuView::drawAppButton(cairo_t* cr, const Rect& r, const StartApp& app, Target::Kind kind, int index) {
    targets_.push_back({kind, index, app.id, r});
    const Target& t = targets_.back();
    const WButtonState st = isDown(t) ? WButtonState::Down : isHovered(t) ? WButtonState::Hover : WButtonState::Rest;
    const Color col = kit_.fx().color(fxKey(kFxTarget, static_cast<size_t>(kind), static_cast<size_t>(index + 1)),
                                      kit_.buttonColor(st, false, Color::transparentize(kit_.c().bg1, 1)),
                                      waffleTransitions().color);
    fillRounded(cr, r, WaffleLooks::radiusMedium, col);
    kit_.appIcon(cr, app.icon.empty() ? app.id : app.icon, {r.cx() - 17, r.y + 12, 34, 34});
    kit_.drawWrapped(cr, app.name, kit_.text(), {r.x + 8, r.y + 12 + 34 + 3, r.w - 16, r.h - 49}, 2, kit_.c().fg, true);
}

void StartMenuView::drawSearchBar(cairo_t* cr, const Rect& r) {
    const WaffleColors& c = kit_.c();
    cairo_rectangle(cr, r.x, r.y, r.w, r.h);
    setColor(cr, searching() ? c.bgPanelBody : c.bgPanelFooter);
    cairo_fill(cr);
    const Rect outline{r.x + 32, r.cy() - 16, r.w - 64, 32};
    strokeRoundedBorder(cr, outline, 16, c.bg2Border);
    const Rect input{outline.x + 1, outline.y + 1, outline.w - 2, outline.h - 2};
    fillRounded(cr, input, input.h / 2, c.inputBg);
    kit_.fluentColored(cr, "system-search-checked", {input.x + 14, input.cy() - 9, 18, 18}, true);
    const double tx = input.x + 14 + 18 + 11;
    const TextStyle style = kit_.text(WaffleLooks::fontLarge);
    if (query_.empty()) {
        kit_.drawText(cr, kit_.t("Search for apps"), style, {tx, input.y, input.right() - tx - 14, input.h}, c.accentUnfocused);
    } else {
        kit_.drawText(cr, query_, style, {tx, input.y, input.right() - tx - 14, input.h}, c.fg);
        // The cursor at the end.
        const double w = std::min(kit_.measure(query_, style).width, input.right() - tx - 16);
        cairo_rectangle(cr, tx + w + 1, input.cy() - 8, 1, 16);
        setColor(cr, c.fg);
        cairo_fill(cr);
    }
}

void StartMenuView::drawStartPage(cairo_t* cr, const Rect& page) {
    const WaffleColors& c = kit_.c();
    kit_.separator(cr, page.x, page.y, page.w);
    const Rect body{page.x, page.y + 1, page.w, page.h - 1 - 1 - kFooterHeight};
    cairo_rectangle(cr, body.x, body.y, body.w, body.h);
    setColor(cr, c.bgPanelBody);
    cairo_fill(cr);
    cairo_save(cr);
    cairo_rectangle(cr, body.x, body.y, body.w, body.h);
    cairo_clip(cr);
    const TextStyle title = kit_.text(WaffleLooks::fontLarge, WaffleLooks::weightStronger);
    double y = body.y + 25;
    // Pinned
    const double titleH = kit_.measure("Pinned", title).height;
    kit_.drawText(cr, kit_.t("Pinned"), title, {body.x + 64, y, 300, titleH}, c.fg);
    y += titleH + 16;
    std::vector<const StartApp*> pinned;
    if (env_.pinnedStart) {
        for (const std::string& id : env_.pinnedStart()) {
            if (const StartApp* app = appById(id)) pinned.push_back(app);
        }
    }
    const size_t shown = std::min(pinned.size(), static_cast<size_t>(kPinnedColumns * kPinnedMaxRows));
    for (size_t i = 0; i < shown; ++i) {
        const Rect r{body.x + 32 + static_cast<double>(i % kPinnedColumns) * kAppW,
                     y + static_cast<double>(i / kPinnedColumns) * kAppH, kAppW, kAppH};
        drawAppButton(cr, r, *pinned[i], Target::Kind::Pinned, static_cast<int>(i));
    }
    const size_t rows = std::max<size_t>(1, (shown + kPinnedColumns - 1) / kPinnedColumns);
    y += static_cast<double>(rows) * kAppH + 26;
    // All
    kit_.drawText(cr, kit_.t("All"), title, {body.x + 64, y, 300, titleH}, c.fg);
    y += titleH + 16;
    for (size_t k = 0; k < aggregatedCategories().size(); ++k) {
        const double tx = body.x + 64 + static_cast<double>(k % 4) * (kTile + 27);
        const double ty = y + static_cast<double>(k / 4) * (kTile + 4 + 32 + 12);
        const Rect tile{tx, ty, kTile, kTile};
        fillRounded(cr, tile, WaffleLooks::radiusLarge, c.bg1);
        strokeRoundedBorder(cr, tile, WaffleLooks::radiusLarge, Color::transparentize(c.ambientShadow, 0.7));
        const std::vector<const StartApp*> apps = categoryApps(k);
        const double cell = (kTile - 20) / 2;
        for (size_t i = 0; i < std::min<size_t>(3, apps.size()); ++i) {
            const Rect cr2{tile.x + 10 + static_cast<double>(i % 2) * cell, tile.y + 10 + static_cast<double>(i / 2) * cell,
                           cell, cell};
            targets_.push_back({Target::Kind::CategoryApp, static_cast<int>(k * 16 + i), apps[i]->id, cr2});
            if (isHovered(targets_.back())) fillRounded(cr, cr2, WaffleLooks::radiusMedium, c.bg2Hover);
            kit_.appIcon(cr, apps[i]->icon.empty() ? apps[i]->id : apps[i]->icon, {cr2.cx() - 16, cr2.cy() - 16, 32, 32});
        }
        if (apps.size() > 3) {
            const Rect open{tile.x + 10 + cell, tile.y + 10 + cell, cell, cell};
            targets_.push_back({Target::Kind::CategoryOpen, static_cast<int>(k), {}, open});
            if (isHovered(targets_.back())) fillRounded(cr, open, WaffleLooks::radiusMedium, c.bg2Hover);
            // The folder's next four, small.
            for (size_t i = 0; i < 4 && 3 + i < apps.size(); ++i) {
                const StartApp* app = apps[3 + i];
                kit_.appIcon(cr, app->icon.empty() ? app->id : app->icon,
                             {open.cx() - 17 + static_cast<double>(i % 2) * 18, open.cy() - 17 + static_cast<double>(i / 2) * 18, 16,
                              16});
            }
        }
        const Rect label{tx, ty + kTile + 4, kTile, 32};
        targets_.push_back({Target::Kind::CategoryOpen, static_cast<int>(k), {}, label});
        const Target& lt = targets_.back();
        const WButtonState st = isDown(lt) ? WButtonState::Down : isHovered(lt) ? WButtonState::Hover : WButtonState::Rest;
        fillRounded(cr, label, WaffleLooks::radiusMedium, kit_.buttonColor(st, false, Color::transparentize(c.bg1, 1)));
        kit_.drawText(cr, kit_.t(aggregatedCategories()[k].name), kit_.text(), label, c.fg, HAlign::Center);
    }
    cairo_restore(cr);
    if (folder_ >= 0) drawFolder(cr, body);
    // Footer
    kit_.separator(cr, page.x, body.bottom(), page.w);
    const Rect footer{page.x, body.bottom() + 1, page.w, kFooterHeight};
    cairo_rectangle(cr, footer.x, footer.y, footer.w, footer.h);
    setColor(cr, c.bgPanelFooter);
    cairo_fill(cr);
    {
        const TextStyle style = kit_.text();
        const double nameW = kit_.measure(env_.userName, style).width;
        const Rect user{footer.x + 52, footer.bottom() - 12 - 40, 32 + 12 + nameW + 24, 40};
        targets_.push_back({Target::Kind::User, 0, {}, user});
        const Target& t = targets_.back();
        const WButtonState st = isDown(t) ? WButtonState::Down : isHovered(t) ? WButtonState::Hover : WButtonState::Rest;
        fillRounded(cr, user, WaffleLooks::radiusMedium, kit_.buttonColor(st, false, Color::transparentize(c.bg1, 1)));
        const Rect avatar{user.x + 12, user.cy() - 16, 32, 32};
        fillRounded(cr, avatar, 16, c.bg2);
        kit_.fluent(cr, "people", {avatar.cx() - 9, avatar.cy() - 9, 18, 18}, c.fg);
        kit_.drawText(cr, env_.userName, style, {avatar.right() + 12, user.y, nameW + 2, user.h}, c.fg);
    }
    {
        const Rect power{footer.right() - 52 - 40, footer.bottom() - 12 - 40, 40, 40};
        targets_.push_back({Target::Kind::Power, 0, {}, power});
        const Target& t = targets_.back();
        const WButtonState st = isDown(t) ? WButtonState::Down : isHovered(t) ? WButtonState::Hover : WButtonState::Rest;
        fillRounded(cr, power, WaffleLooks::radiusMedium, kit_.buttonColor(st, false, Color::transparentize(c.bg1, 1)));
        kit_.fluent(cr, "power", {power.cx() - 10, power.cy() - 10, 20, 20}, c.fg);
    }
}

void StartMenuView::drawFolder(cairo_t* cr, const Rect& body) {
    const WaffleColors& c = kit_.c();
    targets_.push_back({Target::Kind::FolderBackdrop, -1, {}, body});
    const std::vector<const StartApp*> apps = categoryApps(static_cast<size_t>(folder_));
    const int cols = 6;
    const double w = cols * kAppW + 48;
    const int rowsFit = std::max(1, static_cast<int>((body.h - 120) / kAppH));
    const int rows = std::min(rowsFit, std::max(1, static_cast<int>((apps.size() + cols - 1) / cols)));
    const double h = rows * kAppH + 24 + 40 + 16;
    const Rect box{std::round(body.cx() - w / 2), std::round(body.cy() - h / 2), w, h};
    kit_.shadow(cr, box, WaffleLooks::radiusXLarge);
    fillRounded(cr, box, WaffleLooks::radiusXLarge, c.bg1Base);
    strokeRoundedBorder(cr, box, WaffleLooks::radiusXLarge, c.bg2Border);
    targets_.push_back({Target::Kind::None, -1, {}, box});  // swallows clicks between apps
    kit_.drawText(cr, kit_.t(aggregatedCategories()[static_cast<size_t>(folder_)].name),
                  kit_.text(WaffleLooks::fontXLarger, WaffleLooks::weightStrong), {box.x + 24, box.y + 16, box.w - 48, 32}, c.fg);
    const double gridY = box.y + 24 + 40;
    const double gridH = rows * kAppH;
    const int totalRows = static_cast<int>((apps.size() + cols - 1) / cols);
    folderScroll_ = std::clamp(folderScroll_, 0.0, std::max(0.0, totalRows * kAppH - gridH));
    cairo_save(cr);
    cairo_rectangle(cr, box.x, gridY, box.w, gridH);
    cairo_clip(cr);
    for (size_t i = 0; i < apps.size(); ++i) {
        const Rect r{box.x + 24 + static_cast<double>(i % cols) * kAppW, gridY - folderScroll_ + static_cast<double>(i / cols) * kAppH,
                     kAppW, kAppH};
        if (r.bottom() < gridY || r.y > gridY + gridH) continue;
        Rect visible = r;
        drawAppButton(cr, visible, *apps[i], Target::Kind::FolderApp, static_cast<int>(i));
        // Partly scrolled-out buttons take clicks only where they show.
        Target& t = targets_.back();
        const double top = std::max(t.rect.y, gridY);
        const double bottom = std::min(t.rect.bottom(), gridY + gridH);
        t.rect = {t.rect.x, top, t.rect.w, std::max(0.0, bottom - top)};
    }
    cairo_restore(cr);
}

void StartMenuView::drawResultIcon(cairo_t* cr, const LauncherResult& r, const Rect& box) {
    const WaffleColors& c = kit_.c();
    switch (r.iconType) {
    case ResultIcon::System:
        kit_.appIcon(cr, r.iconName, box);
        break;
    case ResultIcon::Text: {
        const TextStyle style{"Noto Sans", box.h * 0.8, ""};
        kit_.drawText(cr, r.iconName, style, box, c.fg, HAlign::Center, false);
        break;
    }
    case ResultIcon::Material:
        kit_.fluent(cr, fluentFromMaterial(r.iconName), box, c.fg);
        break;
    case ResultIcon::None:
        kit_.fluent(cr, "apps", box, c.fg);
        break;
    }
}

// A clipboard picture fitted into `box` (centred, or at its left), with a
// plain placeholder until it is decoded. Returns the width it takes.
double StartMenuView::drawClipImage(cairo_t* cr, const ClipImage& image, bool blur, const Rect& box, bool centred) {
    double w = 0, h = 0;
    image.fit(box.w, box.h, w, h);
    const Rect r{centred ? std::round(box.cx() - w / 2) : box.x, std::round(box.cy() - h / 2), w, h};
    const double radius = std::min<double>(WaffleLooks::radiusMedium, std::min(w, h) / 2);
    fillRounded(cr, r, radius, kit_.c().bg2Hover);
    cairo_matrix_t device;  // the output's scale
    cairo_get_matrix(cr, &device);
    const double scale = std::max(1.0, device.xx);
    const int maxW = blur ? 12 : static_cast<int>(std::ceil(w * scale));
    const int maxH = blur ? 12 : static_cast<int>(std::ceil(h * scale));
    if (search_) {
        if (cairo_surface_t* s = search_->thumbnail(image, maxW, maxH)) drawThumbnail(cr, s, r, radius);
    }
    return w;
}

std::vector<StartMenuView::MenuItem> StartMenuView::previewActions(const LauncherResult& r) const {
    std::vector<MenuItem> out;
    const bool app = r.type == "App" || r.type == kit_.t("App");
    out.push_back({app ? "open" : "arrow-enter-left", r.verb.empty() ? kit_.t("Open") : r.verb, r.execute});
    if (app && !r.id.empty()) {
        const std::string id = r.id;
        std::vector<std::string> pinned = env_.pinnedStart ? env_.pinnedStart() : std::vector<std::string>{};
        const bool startPinned = std::find(pinned.begin(), pinned.end(), id) != pinned.end();
        out.push_back({startPinned ? "pin-off" : "pin", startPinned ? kit_.t("Unpin from Start") : kit_.t("Pin to Start"),
                       [this, id] { if (env_.togglePinStart) env_.togglePinStart(id); }});
        const bool taskbar = env_.pinnedTaskbar && env_.pinnedTaskbar(id);
        out.push_back({taskbar ? "pin-off" : "pin", taskbar ? kit_.t("Unpin from taskbar") : kit_.t("Pin to taskbar"),
                       [this, id] { if (env_.togglePinTaskbar) env_.togglePinTaskbar(id); }});
    }
    for (const LauncherResult& a : r.actions) out.push_back({"", a.name, a.execute});
    return out;
}

void StartMenuView::drawSearchPage(cairo_t* cr, const Rect& page) {
    const WaffleColors& c = kit_.c();
    cairo_rectangle(cr, page.x, page.y, page.w, page.h);
    setColor(cr, c.bgPanelBody);
    cairo_fill(cr);
    const Rect inner{page.x + 24, page.y + 2, page.w - 48, page.h - 2};
    // TagStrip
    const LauncherPrefixes& prefix = search_ ? search_->config().prefix : LauncherPrefixes{};
    const std::vector<std::pair<std::string, std::string>> chips = {
        {kit_.t("All"), ""},          {kit_.t("Apps"), prefix.app},       {kit_.t("Actions"), prefix.action},
        {kit_.t("Clipboard"), prefix.clipboard}, {kit_.t("Emojis"), prefix.emojis}, {kit_.t("Math"), prefix.math},
        {kit_.t("Commands"), prefix.shellCommand}, {kit_.t("Web"), prefix.webSearch},
    };
    std::string active;
    for (const auto& [name, p] : chips) {
        if (!p.empty() && query_.rfind(p, 0) == 0) active = p;
    }
    double x = inner.x;
    const TextStyle chipStyle = kit_.text(WaffleLooks::fontLarge);
    for (size_t i = 0; i < chips.size(); ++i) {
        const double w = kit_.measure(chips[i].first, chipStyle).width + 24;
        const Rect r{x, inner.y + 6, w, 32};
        targets_.push_back({Target::Kind::Chip, static_cast<int>(i), chips[i].second, r});
        const Target& t = targets_.back();
        const bool checked = chips[i].second == active;
        const WButtonState st = isDown(t) ? WButtonState::Down : isHovered(t) ? WButtonState::Hover : WButtonState::Rest;
        fillRounded(cr, r, 16, kit_.buttonColor(st, checked, c.bg2));
        if (!checked) strokeRoundedBorder(cr, r, 16, c.bg2Border);
        kit_.drawText(cr, chips[i].first, chipStyle, r, checked ? c.accentFg : c.fg, HAlign::Center);
        x += w + 8;
    }
    const double top = inner.y + 6 + 32 + 12;
    const Rect preview{inner.right() - 1 - 386, top, 386, inner.bottom() - top - 12};
    const Rect list{inner.x, top, preview.x - 1 - inner.x - 12, preview.h};
    const std::vector<Entry> model = entries();
    current_ = std::clamp(current_, 0, std::max(0, static_cast<int>(model.size()) - 1));
    // The list, scrolled to keep the current entry in view.
    std::vector<double> ys;
    std::vector<double> hs;
    std::vector<std::optional<ClipImage>> pictures;
    double total = 0;
    for (size_t i = 0; i < model.size(); ++i) {
        if (!model[i].section.empty()) total += 38 + 4;
        ys.push_back(total);
        ClipImage image;
        const bool picture = parseClipImage(model[i].result->rawValue, image);
        pictures.push_back(picture ? std::optional<ClipImage>(image) : std::nullopt);
        hs.push_back(picture ? (i == 0 ? 88 : 72) : (i == 0 ? 64 : 40));
        total += hs.back() + 4;
    }
    if (!ys.empty()) {
        const double curTop = ys[static_cast<size_t>(current_)];
        const double curBottom = curTop + hs[static_cast<size_t>(current_)];
        if (curTop - (model[static_cast<size_t>(current_)].section.empty() ? 0 : 42) < resultScroll_) {
            resultScroll_ = curTop - (model[static_cast<size_t>(current_)].section.empty() ? 0 : 42);
        }
        if (curBottom > resultScroll_ + list.h) resultScroll_ = curBottom - list.h;
    }
    resultScroll_ = std::clamp(resultScroll_, 0.0, std::max(0.0, total - list.h));
    cairo_save(cr);
    cairo_rectangle(cr, list.x, list.y, list.w, list.h);
    cairo_clip(cr);
    for (size_t i = 0; i < model.size(); ++i) {
        const LauncherResult& r = *model[i].result;
        double y = list.y + ys[i] - resultScroll_;
        if (!model[i].section.empty()) {
            const Rect sr{list.x, y - 42, list.w, 38};
            targets_.push_back({Target::Kind::Section, static_cast<int>(i), r.type, sr});
            const Target& t = targets_.back();
            if (isHovered(t)) fillRounded(cr, sr, WaffleLooks::radiusMedium, c.bg2Hover);
            kit_.drawText(cr, model[i].section, kit_.text(WaffleLooks::fontLarge, WaffleLooks::weightStrong),
                          {sr.x + 12, sr.y, sr.w - 24, sr.h}, c.fg);
        }
        const Rect rr{list.x, y, list.w, hs[i]};
        targets_.push_back({Target::Kind::Result, static_cast<int>(i), {}, rr});
        const Target& t = targets_.back();
        const bool checked = static_cast<int>(i) == current_;
        Color bg = Color::transparentize(c.bg2, 1);
        if (checked) bg = c.bg2;
        if (isHovered(t)) bg = c.bg2Hover;
        if (isDown(t)) bg = c.bg2Active;
        fillRounded(cr, rr, WaffleLooks::radiusMedium, bg);
        if (checked) fillRounded(cr, {rr.x, rr.cy() - 8, 3, 16}, 1.5, c.accent);
        if (pictures[i]) {
            const double thumbH = drawClipImage(cr, *pictures[i], r.blurImage, {rr.x + 14, rr.y + 8, 140, rr.h - 16}, false);
            const double tx = rr.x + 14 + thumbH + 12;
            kit_.drawText(cr, pictures[i]->label(), kit_.text(), {tx, rr.y, rr.right() - tx - 12, rr.h}, c.subfg);
            continue;
        }
        const double icon = i == 0 ? 32 : 20;
        drawResultIcon(cr, r, {rr.x + 14, rr.cy() - icon / 2, icon, icon});
        const double tx = rr.x + 14 + icon + 12;
        if (i == 0) {
            kit_.drawText(cr, r.name, kit_.text(WaffleLooks::fontLarge), {tx, rr.y + 12, rr.right() - tx - 12, 20}, c.fg);
            kit_.drawText(cr, r.type, kit_.text(), {tx, rr.y + 34, rr.right() - tx - 12, 16}, c.subfg);
        } else {
            kit_.drawText(cr, r.name, kit_.text(WaffleLooks::fontLarge), {tx, rr.y, rr.right() - tx - 12, rr.h}, c.fg);
        }
    }
    cairo_restore(cr);
    // ResultPreview
    fillRounded(cr, preview, WaffleLooks::radiusLarge, c.bg1);
    if (!model.empty()) {
        const LauncherResult& r = *model[static_cast<size_t>(current_)].result;
        double y = preview.y + 22 + 10;
        const std::optional<ClipImage>& picture = pictures[static_cast<size_t>(current_)];
        if (picture) {
            // The picture large, its metadata below.
            drawClipImage(cr, *picture, r.blurImage, {preview.x + 22, y, preview.w - 44, 180}, true);
            y += 180 + 10;
            kit_.drawText(cr, picture->label(), kit_.text(), {preview.x + 22, y, preview.w - 44, 16}, c.subfg, HAlign::Center);
            y += 16 + 4;
        } else {
            drawResultIcon(cr, r, {preview.cx() - 32, y, 64, 64});
            y += 64 + 12;
            kit_.drawWrapped(cr, r.name, kit_.text(WaffleLooks::fontXLarger), {preview.x + 22, y, preview.w - 44, 48}, 2, c.fg, true);
            y += 50;
        }
        kit_.drawText(cr, r.type, kit_.text(), {preview.x + 22, y, preview.w - 44, 16}, c.accentUnfocused, HAlign::Center);
        y += 16 + 13 + 16;
        cairo_rectangle(cr, preview.x + 22, y, preview.w - 44, 2);
        setColor(cr, c.bg2Hover);
        cairo_fill(cr);
        y += 2 + 13;
        const std::vector<MenuItem> actions = previewActions(r);
        for (size_t i = 0; i < actions.size() && y + 36 <= preview.bottom() - 22; ++i) {
            const Rect ar{preview.x + 22, y, preview.w - 44, 36};
            targets_.push_back({Target::Kind::PreviewAction, static_cast<int>(i), {}, ar});
            const Target& t = targets_.back();
            const WButtonState st = isDown(t) ? WButtonState::Down : isHovered(t) ? WButtonState::Hover : WButtonState::Rest;
            fillRounded(cr, ar, WaffleLooks::radiusMedium, kit_.buttonColor(st, false, Color::transparentize(c.bg1, 1)));
            if (!actions[i].icon.empty()) kit_.fluent(cr, actions[i].icon, {ar.x + 10, ar.cy() - 9, 18, 18}, c.fg);
            kit_.drawText(cr, actions[i].text, kit_.text(WaffleLooks::fontLarge), {ar.x + 40, ar.y, ar.w - 50, ar.h}, c.fg);
            y += 36 + 2;
        }
    }
}

void StartMenuView::drawMenu(cairo_t* cr) {
    if (menu_.empty()) return;
    const WaffleColors& c = kit_.c();
    const TextStyle style = kit_.text(WaffleLooks::fontLarge);
    double w = 0;
    for (const MenuItem& item : menu_) w = std::max(w, kit_.measure(item.text, style).width + 20 + 32 + 22 + 4);
    const double h = static_cast<double>(menu_.size()) * 32 + 6;
    double x = std::round(menuAnchor_.cx() - w / 2);
    x = std::clamp(x, 4.0, std::max(4.0, width_ - w - 4));
    const double y = menuDown_ ? menuAnchor_.bottom() + 4 : menuAnchor_.y - h - 4;
    menuRect_ = {x, std::max(2.0, y), w, h};
    kit_.shadow(cr, menuRect_, WaffleLooks::radiusLarge);
    fillRounded(cr, menuRect_, WaffleLooks::radiusLarge, c.bg1Base);
    strokeRoundedBorder(cr, menuRect_, WaffleLooks::radiusLarge, c.bg2Border);
    targets_.push_back({Target::Kind::None, -1, {}, menuRect_});
    for (size_t i = 0; i < menu_.size(); ++i) {
        const Rect r{menuRect_.x + 5, menuRect_.y + 3 + 2 + static_cast<double>(i) * 32, menuRect_.w - 10, 28};
        targets_.push_back({Target::Kind::MenuItem, static_cast<int>(i), {}, r});
        const Target& t = targets_.back();
        const WButtonState st = isDown(t) ? WButtonState::Down : isHovered(t) ? WButtonState::Hover : WButtonState::Rest;
        fillRounded(cr, r, WaffleLooks::radiusMedium, kit_.buttonColor(st, false, Color::transparentize(c.bg1, 1)));
        if (!menu_[i].icon.empty()) kit_.fluent(cr, menu_[i].icon, {r.x + 11, r.cy() - 10, 20, 20}, c.fg);
        kit_.drawText(cr, menu_[i].text, style, {r.x + 11 + 20 + 12, r.y, r.w - 43 - 11, r.h}, c.fg);
    }
}

void StartMenuView::draw(cairo_t* cr, Clock::time_point now) {
    kit_.use(fx_);
    if (search_) search_->tick(now);
    kit_.fx().begin(now);
    targets_.clear();
    const Rect pane = paneRect(now);
    cairo_save(cr);
    // Clipped at the surface's edge towards the bar: it slides out from there.
    kit_.paneBegin(cr, pane);
    drawSearchBar(cr, {pane.x + 1, pane.y + 1, kPaneContentWidth, kSearchBarHeight});
    const Rect page{pane.x + 1, pane.y + 1 + kSearchBarHeight, kPaneContentWidth, pageHeight()};
    if (searching()) drawSearchPage(cr, page);
    else drawStartPage(cr, page);
    kit_.paneEnd(cr);
    strokeRoundedBorder(cr, pane, WaffleLooks::radiusLarge, kit_.c().bg2Border);
    drawMenu(cr);
    cairo_restore(cr);
    kit_.fx().end();
}

int StartMenuView::timeoutMs(Clock::time_point now) const {
    if (slide_.running(now) || fx_.running()) return 0;
    return search_ ? search_->timeoutMs(now) : -1;
}

void StartMenuView::pointerMotion(double x, double y) {
    inside_ = true;
    px_ = x;
    py_ = y;
    needsDraw = true;
}

void StartMenuView::pointerLeave() {
    inside_ = false;
    px_ = py_ = -1;
    pressed_ = false;
    needsDraw = true;
}

void StartMenuView::press(double x, double y, uint32_t button) {
    pressed_ = true;
    downX_ = x;
    downY_ = y;
    downButton_ = button;
    needsDraw = true;
}

void StartMenuView::release(double x, double y, uint32_t button) {
    const bool was = pressed_ && button == downButton_;
    pressed_ = false;
    needsDraw = true;
    if (!was) return;
    const Target* down = targetAt(downX_, downY_);
    const Target* up = targetAt(x, y);
    // A click outside an open menu closes it.
    if (!menu_.empty() && !menuRect_.contains(x, y)) {
        menu_.clear();
        if (!up || (up->kind != Target::Kind::Power && up->kind != Target::Kind::User)) return;
        if (up->kind == Target::Kind::Power) return;  // toggles it closed
    }
    if (!up || up != down) {
        // Outside the pane (the transparent margin): Start closes.
        if (!paneRect(Clock::now()).contains(x, y) && env_.close) env_.close();
        return;
    }
    activate(*up, button);
}

void StartMenuView::request(std::function<void()> action) {
    menu_.clear();
    if (action) action();
}

void StartMenuView::openAppMenu(const std::string& id, const Rect& anchor, bool pinnedStart) {
    menu_.clear();
    if (pinnedStart) {
        menu_.push_back({"arrow-up-left", kit_.t("Move to front"), [this, id] { if (env_.moveStart) env_.moveStart(id, 0); }});
        menu_.push_back({"arrow-left", kit_.t("Move left"), [this, id] { if (env_.moveStart) env_.moveStart(id, -1); }});
        menu_.push_back({"arrow-right", kit_.t("Move right"), [this, id] { if (env_.moveStart) env_.moveStart(id, 1); }});
    }
    menu_.push_back({pinnedStart ? "pin-off" : "pin", pinnedStart ? kit_.t("Unpin from Start") : kit_.t("Pin to Start"),
                     [this, id] { if (env_.togglePinStart) env_.togglePinStart(id); }});
    const bool taskbar = env_.pinnedTaskbar && env_.pinnedTaskbar(id);
    menu_.push_back({taskbar ? "pin-off" : "pin", taskbar ? kit_.t("Unpin from taskbar") : kit_.t("Pin to taskbar"),
                     [this, id] { if (env_.togglePinTaskbar) env_.togglePinTaskbar(id); }});
    menuAnchor_ = anchor;
    menuDown_ = true;
}

void StartMenuView::activate(const Target& t, uint32_t button) {
    const bool left = button == BTN_LEFT;
    const auto launch = [this](const std::string& id) {
        if (env_.launch) env_.launch(id);
        if (env_.close) env_.close();
    };
    switch (t.kind) {
    case Target::Kind::Pinned:
        if (left) launch(t.id);
        else if (button == BTN_RIGHT) openAppMenu(t.id, t.rect, true);
        break;
    case Target::Kind::CategoryApp:
    case Target::Kind::FolderApp:
        if (left) launch(t.id);
        else if (button == BTN_RIGHT) {
            std::vector<std::string> pinned = env_.pinnedStart ? env_.pinnedStart() : std::vector<std::string>{};
            openAppMenu(t.id, t.rect, std::find(pinned.begin(), pinned.end(), t.id) != pinned.end());
        }
        break;
    case Target::Kind::CategoryOpen:
        if (left) {
            folder_ = t.index;
            folderScroll_ = 0;
        }
        break;
    case Target::Kind::FolderBackdrop:
        folder_ = -1;
        break;
    case Target::Kind::Chip:
        if (left) selectCategory(t.id);
        break;
    case Target::Kind::Section: {
        if (!left || !search_) break;
        const LauncherPrefixes& p = search_->config().prefix;
        const std::string type = lowerCase(t.id);
        if (type.find("app") != std::string::npos) selectCategory(p.app);
        else if (type.find("action") != std::string::npos) selectCategory(p.action);
        else if (type.find("clip") != std::string::npos) selectCategory(p.clipboard);
        else if (type.find("emoji") != std::string::npos) selectCategory(p.emojis);
        else if (type.find("math") != std::string::npos) selectCategory(p.math);
        else if (type.find("command") != std::string::npos) selectCategory(p.shellCommand);
        else if (type.find("web") != std::string::npos || type.find("search") != std::string::npos) selectCategory(p.webSearch);
        break;
    }
    case Target::Kind::Result: {
        const std::vector<Entry> model = entries();
        if (t.index < 0 || t.index >= static_cast<int>(model.size())) break;
        if (left) {
            const auto execute = model[static_cast<size_t>(t.index)].result->execute;
            if (env_.close) env_.close();
            if (execute) execute();
        } else if (button == BTN_RIGHT) {
            current_ = t.index;
        }
        break;
    }
    case Target::Kind::PreviewAction: {
        if (!left) break;
        const std::vector<Entry> model = entries();
        if (model.empty()) break;
        const std::vector<MenuItem> actions = previewActions(*model[static_cast<size_t>(current_)].result);
        if (t.index < 0 || t.index >= static_cast<int>(actions.size())) break;
        const auto action = actions[static_cast<size_t>(t.index)].action;
        // Opening something closes Start; pinning does not.
        const bool closes = actions[static_cast<size_t>(t.index)].icon != "pin" && actions[static_cast<size_t>(t.index)].icon != "pin-off";
        if (closes && env_.close) env_.close();
        if (action) action();
        break;
    }
    case Target::Kind::Power:
        if (!left) break;
        menu_ = {
            {"lock-closed", kit_.t("Lock"), env_.lock},
            {"weather-moon", kit_.t("Sleep"), env_.suspend},
            {"power", kit_.t("Shut down"), env_.poweroff},
            {"arrow-counterclockwise", kit_.t("Restart"), env_.reboot},
        };
        menuAnchor_ = t.rect;
        menuDown_ = false;
        break;
    case Target::Kind::MenuItem:
        if (left && t.index >= 0 && t.index < static_cast<int>(menu_.size())) {
            const auto action = menu_[static_cast<size_t>(t.index)].action;
            const bool power = menuAnchor_.w == 40;  // the power button's menu closes Start
            request(action);
            if (power && env_.close) env_.close();
        }
        break;
    case Target::Kind::User:
    case Target::Kind::None:
        break;
    }
    needsDraw = true;
}

void StartMenuView::scroll(double, double dy, double steps) {
    const double delta = steps != 0 ? steps * 40 : dy;
    if (folder_ >= 0) folderScroll_ += delta;
    else if (searching()) resultScroll_ += delta;
    needsDraw = true;
}

void StartMenuView::selectCategory(const std::string& prefix) {
    // LauncherSearch.ensurePrefix: the query without any other prefix, after this one.
    std::string rest = query_;
    if (search_) {
        const LauncherPrefixes& p = search_->config().prefix;
        for (const std::string& other : {p.action, p.app, p.clipboard, p.emojis, p.math, p.shellCommand, p.webSearch}) {
            if (!other.empty() && rest.rfind(other, 0) == 0) {
                rest = rest.substr(other.size());
                break;
            }
        }
    }
    setQuery(prefix + rest);
}

void StartMenuView::typed(const std::string& text) {
    setQuery(query_ + text);
}

bool StartMenuView::key(uint32_t keysym, const std::string& utf8, KeyModifiers mods) {
    needsDraw = true;
    if (keysym == XKB_KEY_Escape) {
        if (!menu_.empty()) menu_.clear();
        else if (folder_ >= 0) folder_ = -1;
        else if (env_.close) env_.close();
        return true;
    }
    if (keysym == XKB_KEY_BackSpace) {
        std::string q = query_;
        eraseBack(q, mods.ctrl);
        setQuery(q);
        return true;
    }
    if (keysym == XKB_KEY_Down) {
        const int max = std::max(0, static_cast<int>(entries().size()) - 1);
        current_ = std::min(current_ + 1, max);
        return true;
    }
    if (keysym == XKB_KEY_Up) {
        current_ = std::max(current_ - 1, 0);
        return true;
    }
    if (keysym == XKB_KEY_Return || keysym == XKB_KEY_KP_Enter) {
        const std::vector<Entry> model = entries();
        if (searching() && !model.empty()) {
            const auto execute = model[static_cast<size_t>(std::clamp(current_, 0, static_cast<int>(model.size()) - 1))].result->execute;
            if (env_.close) env_.close();
            if (execute) execute();
        }
        return true;
    }
    if (!utf8.empty() && static_cast<unsigned char>(utf8[0]) >= 0x20 && utf8 != "\x7f" && !mods.ctrl) {
        typed(utf8);
        current_ = 0;
        return true;
    }
    return false;
}

void StartMenuView::focusLost() {
    if (env_.close) env_.close();
}

void StartMenuView::appendPollFds(std::vector<pollfd>& fds) const {
    if (search_) search_->appendPollFds(fds);
}

void StartMenuView::dispatch(const std::vector<pollfd>& fds, size_t index, Clock::time_point now) {
    if (!search_) return;
    const unsigned before = search_->generation();
    const unsigned thumbnails = search_->thumbnailGeneration();
    search_->dispatch(fds, index, now);
    if (search_->generation() != before || search_->thumbnailGeneration() != thumbnails) needsDraw = true;
}

}  // namespace codenamemeep
