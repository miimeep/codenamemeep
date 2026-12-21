#include "notifications/popup.h"

#include <linux/input-event-codes.h>
#include <pango/pangocairo.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>
#include <random>
#include <sstream>

#include "overlay/appicons.h"
#include "ui/image.h"

namespace codenamemeep {

namespace {

// NotificationPopup.qml: the list in its window.
// The popup window's list: elevationMargin * 2 narrower, 4 from the right.
constexpr double kPopupListX = 16;
constexpr double kPopupListTop = 4;
constexpr double kPopupListRight = 4;
constexpr double kListSpacing = 3;
// NotificationGroup.qml
constexpr double kPadding = 10;
constexpr double kRowSpacing = 10;
constexpr double kIconSize = 38;
constexpr double kCollapsedHeight = 80;
constexpr double kDragConfirm = 70;
constexpr double kDismissOvershoot = 20;
constexpr double kRemoveOvershoot = 20;  // StyledListView
constexpr double kTimeMargin = 10;
constexpr double kExpandMinWidth = 30;
// NotificationItem.qml
constexpr double kItemPadding = 8;
constexpr double kColumnSpacing = 3;
constexpr double kLayoutSpacing = 5;  // the Layouts' default
constexpr double kActionHeight = 34;
constexpr double kActionPadding = 15;
constexpr double kSummaryElideRatio = 0.85;
constexpr auto kCopiedFor = std::chrono::milliseconds(1500);
constexpr double kStartDrag = 10;  // Qt's startDragDistance

constexpr double kContentX = kPadding + kIconSize + kRowSpacing;
constexpr double kWheelStep = 875.0 * 875.0 / (2 * 1500.0);  // Qt's wheel flick, as elsewhere
constexpr int kMaxBodyImage = 1200;  // px high

enum Fx : unsigned { kExpandColor, kArrow, kBodyFade, kIconFade, kAction, kFadeLeft, kFadeRight, kTip };

// Qt rounds the ascent of the 15 px main font down where Pango rounds up.
Rect qtLine(Rect box) {
    box.y -= 1;
    return box;
}

double textHeight(const TextMeasurer& m, const TextStyle& style) {
    return std::ceil(m.lineHeight(style));
}

// One or more lines of Pango markup, set as QTextLayout does: lines a font
// height apart. `elide`: a single line, cut at the width.
void drawMarkup(cairo_t* cr, const std::string& markup, const TextStyle& style, double x, double y, double width,
                double lineHeight, const Color& color, bool elide) {
    if (markup.empty() || width <= 0) return;
    PangoLayout* layout = makeWrappedLayout(cr, markup, style, width, true);
    if (elide) pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
    PangoRectangle logical;
    pango_layout_line_get_pixel_extents(pango_layout_get_line_readonly(layout, 0), nullptr, &logical);
    const double top = std::round(y - 1 + (lineHeight - logical.height) / 2.0);  // as qtLine + drawText
    const double baseline = top - logical.y;
    setColor(cr, color);
    const int lines = elide ? 1 : pango_layout_get_line_count(layout);
    for (int i = 0; i < lines; ++i) {
        cairo_move_to(cr, std::round(x), baseline + i * lineHeight);
        pango_cairo_show_layout_line(cr, pango_layout_get_line_readonly(layout, i));
    }
    g_object_unref(layout);
}

// QGridLayoutEngine for items that may shrink to nothing when the row is too narrow.
std::pair<double, double> shrinkPair(double a, double b, double available) {
    const double sum = a + b;
    if (sum <= available || sum <= 0) return {a, std::max(b, available - a)};
    const double ratio = std::max(0.0, available) / sum;
    const double fa = a * std::pow(ratio, a / sum);
    const double fb = b * std::pow(ratio, b / sum);
    const double total = fa + fb;
    return total > 0 ? std::pair{available * fa / total, available * fb / total} : std::pair{0.0, 0.0};
}

void jumpTo(Tween& tween, double target, bool animate, const AnimationSpec& spec, Tween::Clock::time_point now) {
    if (animate) tween.animateTo(target, spec, now);
    else tween.jump(target);
}

std::string localImage(const std::string& source) {
    if (source.rfind("file://", 0) == 0) return localPathFromUrl(source);
    return !source.empty() && source[0] == '/' ? source : std::string{};
}

}  // namespace

NotificationPopup::Motion::Motion() {
    opacity.jump(1);
    scale.jump(1);
}

bool NotificationPopup::Motion::running(Clock::time_point now) const {
    return opacity.running(now) || scale.running(now) || x.running(now) || offset.running(now) || slide.running(now);
}

NotificationPopup::Picture::~Picture() {
    if (surface) cairo_surface_destroy(surface);
}

NotificationPopup::NotificationPopup(Env env) : env_(std::move(env)), now_(Clock::now()) {
    if (!env_.list) {
        listX_ = kPopupListX;
        listTop_ = kPopupListTop;
        listRight_ = kPopupListRight;
    }
}

NotificationPopup::~NotificationPopup() = default;

void NotificationPopup::themeChanged() {
    for (auto& g : groups_) {
        for (auto& item : g->items) item->bodyParsed = false;
    }
    dirty_ = true;
}

void NotificationPopup::setSize(double width, double height) {
    if (width == width_ && height == height_) return;
    width_ = width;
    height_ = height;
    dirty_ = true;
}

void NotificationPopup::setScale(int scale) {
    if (scale == scale_) return;
    scale_ = scale;
    pictures_.clear();
    dirty_ = true;
}

// ---------------------------------------------------------------- the lists

NotificationPopup::Group* NotificationPopup::findGroup(unsigned key) {
    const auto it = std::find_if(groups_.begin(), groups_.end(), [key](const auto& g) { return g->key == key; });
    return it != groups_.end() ? it->get() : nullptr;
}

NotificationPopup::Item* NotificationPopup::findItem(int id) {
    for (auto& g : groups_) {
        for (auto& item : g->items) {
            if (item->data.id == id) return item.get();
        }
    }
    return nullptr;
}

void NotificationPopup::update() {
    now_ = Clock::now();
    layout(now_);  // where everything is before the change
    const std::vector<NotificationGroup> wanted = env_.service.groups(!env_.list);

    std::vector<std::unique_ptr<Group>> before = std::move(groups_);
    groups_.clear();
    std::vector<size_t> oldIndex;
    size_t firstChange = before.size() + wanted.size();
    for (const NotificationGroup& source : wanted) {
        const auto it = std::find_if(before.begin(), before.end(),
                                     [&source](const auto& g) { return g && g->appName == source.appName; });
        std::unique_ptr<Group> g;
        if (it != before.end()) {
            oldIndex.push_back(static_cast<size_t>(it - before.begin()));
            g = std::move(*it);
        } else {
            oldIndex.push_back(SIZE_MAX);
            firstChange = std::min(firstChange, groups_.size());
            g = std::make_unique<Group>();
            g->key = nextKey_++;
            g->appName = source.appName;
            if (shown_) {  // the "add" transition
                g->motion.opacity.jump(0);
                g->motion.scale.jump(0);
                g->motion.opacity.animateTo(1, env_.theme.animation.elementMove, now_);
                g->motion.scale.animateTo(1, env_.theme.animation.elementMove, now_);
            }
        }
        g->appIcon = source.appIcon;
        g->timeText = friendlyNotificationTime(
            source.time, std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::system_clock::now().time_since_epoch()).count());
        std::vector<Notification> notifications;
        for (const Notification* n : source.notifications) notifications.push_back(*n);
        setNotifications(*g, std::move(notifications));
        groups_.push_back(std::move(g));
    }

    size_t firstRemoved = before.size();
    for (size_t i = 0; i < before.size(); ++i) {
        if (!before[i]) continue;
        firstRemoved = std::min(firstRemoved, i);
        if (!shown_) continue;
        // The "remove" transition; what it showed is already gone.
        Group& g = *before[i];
        g.appIcon.clear();
        g.appName.clear();
        g.timeText.clear();
        setNotifications(g, {});
        g.motion.x.animateTo(width_ - listX_ - listRight_ + kRemoveOvershoot, env_.theme.animation.elementMove, now_);
        g.motion.opacity.animateTo(0, env_.theme.animation.elementMove, now_);
        leaving_.push_back(std::move(before[i]));
    }

    // "addDisplaced" and "removeDisplaced": what follows the change glides
    // to its new place. A mere change of order does not animate.
    std::vector<double> lastY;
    for (const auto& g : groups_) lastY.push_back(g->motion.y);
    if (shown_) {
        for (auto& g : groups_) g->motion.offset.jump(0);
        layout(now_);
        for (size_t i = 0; i < groups_.size(); ++i) {
            if (oldIndex[i] == SIZE_MAX || (i <= firstChange && oldIndex[i] <= firstRemoved)) continue;
            Motion& m = groups_[i]->motion;
            m.offset.jump(lastY[i] - m.layoutY);
            m.offset.animateTo(0, env_.theme.animation.elementMove, now_);
            m.opacity.animateTo(1, env_.theme.animation.elementMove, now_);
            m.scale.animateTo(1, env_.theme.animation.elementMove, now_);
        }
    }
    dirty_ = true;
}

void NotificationPopup::setNotifications(Group& g, std::vector<Notification> notifications) {
    g.notifications = std::move(notifications);
    const bool urgent = std::any_of(g.notifications.begin(), g.notifications.end(),
                                    [](const Notification& n) { return n.critical(); });
    if (urgent && !g.urgent) {
        static std::minstd_rand random(std::random_device{}());
        g.urgentShape = random() % 2 ? MaterialShapeKind::VerySunny : MaterialShapeKind::SoftBurst;
    }
    g.urgent = urgent;
    syncItems(g, true);
}

// The ScriptModel of notificationsColumn: all, or the two newest while
// collapsed. `animate`: a notification came or went; otherwise the group was
// expanded or collapsed, which shows and hides the rest at once.
void NotificationPopup::syncItems(Group& g, bool animate) {
    std::vector<std::unique_ptr<Item>> before = std::move(g.items);
    g.items.clear();
    const size_t shown = g.expanded ? g.count() : std::min<size_t>(2, g.count());
    std::vector<size_t> oldIndex;
    bool inserted = false;
    for (size_t i = 0; i < shown; ++i) {
        const Notification& n = g.notifications[g.count() - 1 - i];
        const auto it = std::find_if(before.begin(), before.end(),
                                     [&n](const auto& item) { return item && item->data.id == n.id; });
        std::unique_ptr<Item> item;
        if (it != before.end()) {
            oldIndex.push_back(static_cast<size_t>(it - before.begin()));
            item = std::move(*it);
        } else {
            oldIndex.push_back(SIZE_MAX);
            item = std::make_unique<Item>();
        }
        if (item->data.body != n.body || item->data.appName != n.appName || item->data.summary != n.summary) {
            item->bodyParsed = false;
        }
        item->data = n;
        // opacity: (!expanded && index == 1 && notificationCount > 2) ? 0.5 : 1
        if (!item->bound || item->index != i || item->count != g.count() || item->expanded != g.expanded) {
            item->motion.opacity.jump(!g.expanded && i == 1 && g.count() > 2 ? 0.5 : 1);
            item->bound = true;
            item->index = i;
            item->count = g.count();
            item->expanded = g.expanded;
        }
        if (oldIndex.back() == SIZE_MAX && animate && shown_ && g.placed && i == 0) {
            inserted = true;
            item->motion.opacity.jump(0);
            item->motion.scale.jump(0);
            item->motion.opacity.animateTo(1, env_.theme.animation.elementMove, now_);
            item->motion.scale.animateTo(1, env_.theme.animation.elementMove, now_);
        }
        g.items.push_back(std::move(item));
    }
    size_t firstRemoved = before.size();
    for (size_t i = 0; i < before.size(); ++i) {
        if (!before[i]) continue;
        firstRemoved = std::min(firstRemoved, i);
        if (!animate || !shown_) continue;
        before[i]->motion.opacity.animateTo(0, env_.theme.animation.elementMove, now_);
        g.leaving.push_back(std::move(before[i]));
    }
    if (!animate || !shown_ || !g.placed) return;
    std::vector<double> lastY;
    for (const auto& item : g.items) lastY.push_back(item->motion.y);
    for (auto& item : g.items) item->motion.offset.jump(0);
    layoutGroup(g, now_);
    for (size_t i = 0; i < g.items.size(); ++i) {
        if (oldIndex[i] == SIZE_MAX || !(inserted || oldIndex[i] > firstRemoved)) continue;
        Motion& m = g.items[i]->motion;
        m.offset.jump(lastY[i] - m.layoutY);
        m.offset.animateTo(0, env_.theme.animation.elementMove, now_);
        m.opacity.animateTo(1, env_.theme.animation.elementMove, now_);
    }
}

void NotificationPopup::toggleExpanded(Group& g) {
    g.animateHeight = g.expanded;
    g.expanded = !g.expanded;
    now_ = Clock::now();
    syncItems(g, false);
    dirty_ = true;
}

// ---------------------------------------------------------------- layout

double NotificationPopup::bodyHeight(Item& item, double width) {
    const TextStyle style = styledText(env_.theme, "a", env_.theme.pixelSize.small);
    const double lineHeight = textHeight(measurer_, style);
    if (!item.bodyParsed) {
        const std::string html =
            processNotificationBody(item.data.body, item.data.appName.empty() ? item.data.summary : item.data.appName);
        const std::string link = env_.theme.m3("m3primary").hex();
        item.line = firstBodyLine(html, link);
        item.body = parseNotificationBody(html, "#308cc6");  // QPalette's link: RichText ignores linkColor
        item.bodyParsed = true;
    }
    double height = 0;
    for (const BodyBlock& block : item.body) {
        if (!block.image.empty()) {
            const cairo_surface_t* image = picture(block.image, -static_cast<int>(width * scale_));
            if (!image) continue;
            const double w = cairo_image_surface_get_width(const_cast<cairo_surface_t*>(image));
            const double h = cairo_image_surface_get_height(const_cast<cairo_surface_t*>(image));
            height += std::ceil(h * std::min(1.0, width / w));
            continue;
        }
        PangoLayout* layout = makeWrappedLayout(measurer_.context(), block.markup, style, width, true);
        height += pango_layout_get_line_count(layout) * lineHeight;
        g_object_unref(layout);
    }
    return std::max(height, lineHeight);
}

double NotificationPopup::contentHeight(const Group& g, Item& item) {
    const double line = textHeight(measurer_, styledText(env_.theme, "a", env_.theme.pixelSize.small));
    const double padding = g.multiple() ? kItemPadding : 0;
    const double width = width_ - listX_ - listRight_ - kContentX - kPadding - padding * 2;
    return (g.multiple() ? line + kColumnSpacing : 0) + bodyHeight(item, width) + kLayoutSpacing + kActionHeight;
}

double NotificationPopup::expandWidth(const Group& g) const {
    double content = env_.theme.pixelSize.normal;
    if (g.multiple()) {
        const std::string count = std::to_string(g.count());
        content += 4 + std::ceil(measurer_.naturalWidth(count, styledText(env_.theme, count, env_.theme.pixelSize.smaller)))
                 + 3;
    }
    return std::max(content + 5 * 2, kExpandMinWidth);
}

Rect NotificationPopup::expandRect(const Group& g) const {
    const double w = expandWidth(g);
    return {width_ - listX_ - listRight_ - kPadding - w, kPadding, w, env_.theme.pixelSize.smaller + 4.0 * 2};
}

Rect NotificationPopup::itemRect(const Item& item) const {
    return {kContentX, item.motion.y, width_ - listX_ - listRight_ - kContentX - kPadding, item.motion.height};
}

void NotificationPopup::layoutGroup(Group& g, Clock::time_point now) {
    const Theme::Animation& anim = env_.theme.animation;
    const double line = textHeight(measurer_, styledText(env_.theme, "a", env_.theme.pixelSize.small));
    const double header = env_.theme.pixelSize.smaller + 4.0 * 2;
    const Notification* newest = g.newest();
    const double spacing = !g.expanded || !g.multiple() ? 0 : newest && !newest->image.empty() ? 35 : 5;
    jumpTo(g.columnSpacing, spacing, g.placed, anim.elementMoveFast, now);
    jumpTo(g.listSpacing, g.expanded ? 5 : 3, g.placed, anim.elementMoveFast, now);

    const double top = kPadding + header + g.columnSpacing.value(now);
    double listHeight = 0;
    for (auto& item : g.items) {
        const double padding = g.multiple() ? kItemPadding : 0;
        const double wanted = g.expanded ? contentHeight(g, *item) + padding * 2 : line;
        jumpTo(item->heightTween, wanted, item->placed, anim.elementMove, now);
        jumpTo(item->margin, g.expanded ? padding : 0, item->placed, anim.elementMoveFast, now);
        item->placed = true;
        if (!item->bodyParsed) bodyHeight(*item, 1);
        if (listHeight > 0) listHeight += g.listSpacing.value(now);
        item->motion.height = std::max(0.0, item->heightTween.value(now));
        item->motion.layoutY = top + listHeight;
        item->motion.y = item->motion.layoutY + item->motion.offset.value(now);
        listHeight += item->motion.height;
    }
    const double row = std::max(kIconSize, top - kPadding + listHeight) + kPadding * 2;
    const double wanted = g.expanded ? row : std::min(kCollapsedHeight, row);
    jumpTo(g.heightTween, wanted, g.placed && g.animateHeight, anim.elementMoveFast, now);
    g.motion.height = std::max(0.0, g.heightTween.value(now));
    g.placed = true;
}

void NotificationPopup::layout(Clock::time_point now) {
    double y = 0;
    for (auto& g : groups_) {
        layoutGroup(*g, now);
        if (y > 0) y += kListSpacing;
        g->motion.layoutY = y;
        g->motion.y = y + g->motion.offset.value(now);
        y += g->motion.height;
    }
    for (auto& g : leaving_) layoutGroup(*g, now);
    contentHeight_ = y;
    if (contentY_.to > maxScroll()) contentY_.jump(maxScroll());
}

double NotificationPopup::maxScroll() const {
    return std::max(0.0, contentHeight_ - (height_ - listTop_));
}

Rect NotificationPopup::inputRect() const {
    return {listX_, listTop_ - contentY_.value(now_), width_ - listX_ - listRight_, contentHeight_};
}

std::vector<Rect> NotificationPopup::actionRects(const Item& item, double width, double& contentWidth) const {
    const TextStyle icon = materialSymbol(env_.theme, env_.theme.pixelSize.larger, 0);
    const bool none = item.data.actions.empty();
    const auto iconButton = [&](const char* name) {
        return none ? std::ceil((width - kLayoutSpacing) / 2)
                    : std::ceil(measurer_.naturalWidth(name, icon)) + kActionPadding * 2;
    };
    std::vector<double> widths = {iconButton("close")};
    for (const NotificationAction& a : item.data.actions) {
        const TextStyle style = styledText(env_.theme, a.text, env_.theme.pixelSize.small);
        widths.push_back(std::ceil(measurer_.naturalWidth(a.text, style)) + kActionPadding * 2);
    }
    widths.push_back(iconButton("content_copy"));
    std::vector<Rect> rects;
    double x = 0;
    for (double w : widths) {
        rects.push_back({x, 0, w, kActionHeight});
        x += w + kLayoutSpacing;
    }
    contentWidth = x - kLayoutSpacing;
    return rects;
}

Rect NotificationPopup::bodyRect(const Group& g, const Item& item) const {
    const double line = textHeight(measurer_, styledText(env_.theme, "a", env_.theme.pixelSize.small));
    const double margin = item.margin.value(now_);
    const double y = margin + (g.multiple() ? line + kColumnSpacing : 0);
    return {margin, y, itemRect(item).w - margin * 2, 0};
}

Rect NotificationPopup::actionRow(const Group& g, Item& item) {
    const Rect body = bodyRect(g, item);
    const double padding = g.multiple() ? kItemPadding : 0;
    return {body.x, body.y + bodyHeight(item, itemRect(item).w - padding * 2) + kLayoutSpacing, body.w, kActionHeight};
}

// ---------------------------------------------------------------- pictures

cairo_surface_t* NotificationPopup::picture(const std::string& source, int size) {
    if (source.empty() || size == 0) return nullptr;
    for (auto& p : pictures_) {
        if (p->source != source || p->size != size) continue;
        p->used = true;
        return p->surface;
    }
    auto p = std::make_unique<Picture>();
    p->source = source;
    p->size = size;
    p->used = true;
    constexpr const char* kIcon = "image://icon/";
    if (size < 0) {
        const std::string file = localImage(source);
        if (!file.empty()) p->surface = decodeImageFile(file, -size, kMaxBodyImage * scale_);
    } else if (source.rfind(kIcon, 0) == 0) {
        const std::string name = source.substr(std::strlen(kIcon));
        std::optional<std::filesystem::path> file;
        if (!name.empty() && name[0] == '/') file = name;
        else if (!name.empty() && env_.iconPath) file = env_.iconPath(name, size);
        if (file) p->surface = loadIconSurface(*file, size, env_.iconCache, env_.iconStyle ? env_.iconStyle() : std::string{});
        if (!p->surface && env_.iconPath && (file = env_.iconPath("image-missing", size))) {
            p->surface = loadIconSurface(*file, size, env_.iconCache, env_.iconStyle ? env_.iconStyle() : std::string{});
        }
    } else if (const std::string file = localImage(source); !file.empty()) {
        if (std::filesystem::path(file).parent_path() == env_.imageDir) {
            p->surface = decodeImageFile(file, Notifications::kImageSize, Notifications::kImageSize);
        } else {  // a picture of any size: decoded by a helper process
            p->decoder = std::make_unique<CoverArtDecoder>();
            if (!p->decoder->start(file, size)) p->decoder.reset();
        }
    }
    pictures_.push_back(std::move(p));
    return pictures_.back()->surface;
}

void NotificationPopup::appendPollFds(std::vector<pollfd>& fds) {
    for (auto& p : pictures_) {
        p->polled = p->decoder != nullptr;
        if (p->decoder) p->decoder->appendPollFds(fds);
    }
}

void NotificationPopup::dispatch(const std::vector<pollfd>& fds, size_t first) {
    size_t index = first;
    for (auto& p : pictures_) {
        if (!p->polled || !p->decoder || !p->decoder->dispatch(fds, index)) continue;
        if (auto& art = p->decoder->result()) {
            p->pixels = std::move(art->thumb);
            p->surface = cairo_image_surface_create_for_data(p->pixels.data(), CAIRO_FORMAT_ARGB32, art->thumbSize,
                                                             art->thumbSize, art->thumbSize * 4);
        }
        p->decoder.reset();
        dirty_ = true;
    }
}

void NotificationPopup::drawPicture(cairo_t* cr, const std::string& source, const Rect& box, bool round) {
    cairo_surface_t* image = picture(source, static_cast<int>(std::ceil(box.w * scale_ - 1e-6)));
    if (!image || cairo_surface_status(image) != CAIRO_STATUS_SUCCESS) return;
    const double w = cairo_image_surface_get_width(image);
    const double h = cairo_image_surface_get_height(image);
    if (w <= 0 || h <= 0) return;
    // Pictures fill the circle (PreserveAspectCrop), icons fit their box.
    const double factor = round ? std::max(box.w / w, box.h / h) : std::min(box.w / w, box.h / h);
    cairo_save(cr);
    if (round) {
        cairo_arc(cr, box.cx(), box.cy(), box.w / 2, 0, 2 * G_PI);
        cairo_clip(cr);
    }
    cairo_translate(cr, box.cx() - w * factor / 2, box.cy() - h * factor / 2);
    cairo_scale(cr, factor, factor);
    cairo_set_source_surface(cr, image, 0, 0);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
    cairo_paint(cr);
    cairo_restore(cr);
}

// ---------------------------------------------------------------- drawing

void NotificationPopup::drawAppIcon(cairo_t* cr, double x, double y, const std::string& image,
                                    const std::string& appIcon, const std::string* summary, bool urgent,
                                    MaterialShapeKind shape) {
    const Theme& theme = env_.theme;
    const Rect box{x, y, kIconSize, kIconSize};
    cairo_new_path(cr);
    if (urgent) appendMaterialShape(cr, shape, box);
    else cairo_arc(cr, box.cx(), box.cy(), kIconSize / 2, 0, 2 * G_PI);
    setColor(cr, theme.color(urgent ? "colPrimaryContainer" : "colSecondaryContainer"));
    cairo_fill(cr);
    if (image.empty() && appIcon.empty()) {
        if (!summary) return;
        std::string symbol = notificationSymbol(*summary);
        if (urgent && symbol == "chat") symbol = "priority_high";
        drawSymbol(cr, symbol, theme, std::round(kIconSize * 0.57), box,
                   theme.color(urgent ? "colOnPrimaryContainer" : "colOnSecondaryContainer"));
        return;
    }
    if (image.empty()) {
        drawPicture(cr, "image://icon/" + appIcon, centeredIn(box, kIconSize * 0.8, kIconSize * 0.8), false);
        return;
    }
    drawPicture(cr, image, box, true);
    if (appIcon.empty()) return;
    const double small = kIconSize * 0.49;
    drawPicture(cr, "image://icon/" + appIcon, {box.right() - small, box.bottom() - small, small, small}, false);
}

void NotificationPopup::draw(cairo_t* cr, Clock::time_point now) {
    now_ = now;
    leaving_.erase(std::remove_if(leaving_.begin(), leaving_.end(),
                                  [now](const auto& g) { return !g->motion.x.running(now); }),
                   leaving_.end());
    for (auto& p : pictures_) p->used = false;
    fx_.begin(now);
    layout(now);

    cairo_save(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_rgba(cr, 0, 0, 0, 0);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);

    const Hit hover = inside_ && !dragging_ ? hitTest(x_, y_) : Hit{};
    const double top = listTop_ - contentY_.value(now);
    paintedBottom_ = 0;
    const auto drawAt = [&](Group& g) {
        const double y = top + g.motion.y;
        const double margin = env_.theme.sizes.elevationMargin + 2;
        if (y > height_ + margin || y + g.motion.height < -margin) return;
        paintedBottom_ = std::max(paintedBottom_, y + g.motion.height * 1.1 + margin);
        cairo_save(cr);
        cairo_translate(cr, listX_ + g.motion.x.value(now), y);
        drawGroup(cr, g, now, hover);
        cairo_restore(cr);
    };
    for (auto& g : leaving_) drawAt(*g);
    for (auto& g : groups_) drawAt(*g);
    if (hover.part == Part::Expand) {
        if (const Group* g = findGroup(hover.group)) drawToolTip(overlay_ ? overlay_ : cr, *g);
    }
    cairo_restore(cr);
    fx_.end();

    pictures_.erase(std::remove_if(pictures_.begin(), pictures_.end(), [](const auto& p) { return !p->used; }),
                    pictures_.end());
    dirty_ = fx_.running() || contentY_.running(now);
    const auto check = [&](const Group& g) {
        dirty_ = dirty_ || g.motion.running(now) || g.heightTween.running(now) || g.columnSpacing.running(now)
              || g.listSpacing.running(now) || !g.leaving.empty();
        for (const auto& item : g.items) {
            dirty_ = dirty_ || item->motion.running(now) || item->heightTween.running(now) || item->margin.running(now);
        }
    };
    for (const auto& g : groups_) check(*g);
    dirty_ = dirty_ || !leaving_.empty();
    shown_ = true;
}

// The popping-in card or row is drawn at its full size and the picture scaled:
// text at a new size on every frame would leave a font per frame in Pango's
// and cairo's caches (about 1 MB each time).
void NotificationPopup::drawScaled(cairo_t* cr, const Rect& area, double scale, const std::function<void(cairo_t*)>& paint) {
    const int w = static_cast<int>(std::ceil(area.w * scale_));
    const int h = static_cast<int>(std::ceil(area.h * scale_));
    if (w <= 0 || h <= 0) return;
    cairo_surface_t* flat = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    cairo_surface_set_device_scale(flat, scale_, scale_);
    cairo_t* on = cairo_create(flat);
    cairo_translate(on, -area.x, -area.y);
    paint(on);
    cairo_destroy(on);
    cairo_save(cr);
    cairo_translate(cr, area.cx(), area.cy());
    cairo_scale(cr, scale, scale);
    cairo_set_source_surface(cr, flat, -area.w / 2, -area.h / 2);
    cairo_paint(cr);
    cairo_restore(cr);
    cairo_surface_destroy(flat);
}

void NotificationPopup::drawGroup(cairo_t* cr, Group& g, Clock::time_point now, const Hit& hover) {
    const double scale = g.motion.scale.value(now);
    if (g.motion.opacity.value(now) <= 0 || scale <= 0) return;
    if (scale == 1) {
        paintGroup(cr, g, now, hover);
        return;
    }
    const double margin = env_.theme.sizes.elevationMargin + 2;
    const Rect area{-margin, -margin, width_ - listX_ - listRight_ + margin * 2, g.motion.height + margin * 2};
    drawScaled(cr, area, scale, [&](cairo_t* on) { paintGroup(on, g, now, hover); });
}

void NotificationPopup::paintGroup(cairo_t* cr, Group& g, Clock::time_point now, const Hit& hover) {
    const Theme& theme = env_.theme;
    const double opacity = std::clamp(g.motion.opacity.value(now), 0.0, 1.0);
    const double width = width_ - listX_ - listRight_;
    cairo_translate(cr, g.motion.slide.value(now), 0);
    const Rect card{0, 0, width, g.motion.height};
    const double margin = theme.sizes.elevationMargin + 2;
    if (opacity < 1) {
        cairo_rectangle(cr, -margin, -margin, card.w + margin * 2, card.h + margin * 2);
        cairo_clip(cr);
        cairo_push_group(cr);
    }
    const double radius = theme.rounding.normal;
    if (!env_.list) drawShadow(cr, card, radius, theme.color("colShadow"), theme.sizes.elevationMargin * 0.9);
    fillRounded(cr, card, radius, theme.color(env_.list ? "colLayer2" : "colBackgroundSurfaceContainer"));
    cairo_save(cr);
    cairo_rectangle(cr, 0, 0, card.w, card.h);
    cairo_clip(cr);

    const Notification* newest = g.newest();
    static const std::string kNone;
    drawAppIcon(cr, kPadding, kPadding, g.only() ? newest->image : kNone, g.appIcon, newest ? &newest->summary : nullptr,
                g.urgent, g.urgentShape);

    // topRow
    const Rect expand = expandRect(g);
    const TextStyle small = styledText(theme, g.timeText, theme.pixelSize.smaller);
    const Color subtext = theme.color("colSubtext");
    const double timeW = std::ceil(measurer_.naturalWidth(g.timeText, small));
    const double timeX = expand.x - kTimeMargin - timeW;
    const std::string& title = g.multiple() ? g.appName : newest ? newest->summary : kNone;
    const TextStyle titleStyle = styledText(theme, title, g.multiple() ? theme.pixelSize.smaller : theme.pixelSize.small);
    const Rect titleBox{kContentX, expand.y, timeX - kLayoutSpacing - kContentX, expand.h};
    drawText(cr, title, titleStyle, g.multiple() ? titleBox : qtLine(titleBox),
             g.multiple() ? subtext : theme.color("colOnLayer2"), HAlign::Left, true);
    drawText(cr, g.timeText, small, {timeX, expand.y, timeW + 1, expand.h}, subtext, HAlign::Left, false);

    // NotificationGroupExpandButton
    const bool over = hover.group == g.key && hover.part == Part::Expand;
    const bool down = button_ == BTN_LEFT && pressed_.group == g.key && pressed_.part == Part::Expand;
    const Color restColor = Color::mix(theme.color("colLayer2"), theme.color("colLayer2Hover"), 0.5);
    fx_.rippleButton(cr, fxKey(kExpandColor, g.key), expand, expand.h / 2, restColor,
                     over ? theme.color("colLayer2Hover") : restColor, theme.color("colLayer2Active"), down,
                     pressX_ - listX_, pressY_ - (listTop_ - contentY_.value(now) + g.motion.y), theme);
    const double arrow = theme.pixelSize.normal;
    const double contentW = expandWidth(g) - 5 * 2;
    double arrowX = expand.cx() - arrow / 2;
    if (g.multiple()) {
        const std::string count = std::to_string(g.count());
        const TextStyle digits = styledText(theme, count, theme.pixelSize.smaller);
        const double left = expand.cx() - contentW / 2;
        drawText(cr, count, digits, {left + 4, expand.y + 1, expand.w, expand.h}, theme.m3("m3onBackground"), HAlign::Left, false);
        arrowX = left + contentW - arrow;
    }
    const double turn = fx_.value(fxKey(kArrow, g.key), 0, g.expanded ? 180 : 0, theme.animation.elementMoveFast);
    drawSymbol(cr, "keyboard_arrow_down", theme, arrow, {arrowX, expand.y - 0.5 * turn / 180, arrow, expand.h},
               theme.color("colOnLayer2"), turn);

    g.leaving.erase(std::remove_if(g.leaving.begin(), g.leaving.end(),
                                   [now](const auto& item) { return !item->motion.opacity.running(now); }),
                    g.leaving.end());
    for (auto& item : g.leaving) drawItem(cr, g, *item, now, hover);
    for (auto& item : g.items) drawItem(cr, g, *item, now, hover);
    cairo_restore(cr);
    if (opacity < 1) {
        cairo_pop_group_to_source(cr);
        cairo_paint_with_alpha(cr, opacity);
    }
}

void NotificationPopup::drawItem(cairo_t* cr, Group& g, Item& item, Clock::time_point now, const Hit& hover) {
    const double scale = item.motion.scale.value(now);
    if (item.motion.opacity.value(now) <= 0 || scale <= 0) return;
    if (scale == 1) {
        paintItem(cr, g, item, now, hover);
        return;
    }
    // As wide as the card, about the row's centre: the picture is left of the row.
    const Rect box = itemRect(item);
    const double left = box.cx();
    const double height = std::max(box.h, item.expanded ? contentHeight(g, item) + kItemPadding * 2 : 0);
    const double half = std::max(box.h / 2, height - box.h / 2) + 4;
    drawScaled(cr, {0, box.cy() - half, left * 2, half * 2}, scale,
               [&](cairo_t* on) { paintItem(on, g, item, now, hover); });
}

void NotificationPopup::paintItem(cairo_t* cr, Group& g, Item& item, Clock::time_point now, const Hit& hover) {
    const Theme& theme = env_.theme;
    const double opacity = std::clamp(item.motion.opacity.value(now), 0.0, 1.0);
    const bool expanded = item.expanded;
    const bool only = item.count <= 1;
    Rect box = itemRect(item);
    cairo_save(cr);
    if (opacity < 1) {
        cairo_rectangle(cr, 0, box.y - 2, width_, box.h + 4);
        if (expanded || box.h > 30) {
            cairo_new_path(cr);
            cairo_rectangle(cr, 0, box.y - 2, width_, std::max(box.h, contentHeight(g, item) + kItemPadding * 2) + 4);
        }
        cairo_clip(cr);
        cairo_push_group(cr);
    }
    box.x += item.motion.slide.value(now);

    const double iconOpacity = fx_.value(fxKey(kIconFade, static_cast<size_t>(item.data.id)),
                                         !only && !item.data.image.empty() && expanded ? 1 : 0,
                                         theme.animation.elementMoveFast);
    if (iconOpacity > 0) {
        cairo_push_group(cr);
        drawAppIcon(cr, box.x - 10 - kIconSize, box.y, item.data.image, {}, nullptr, false, MaterialShapeKind::Circle);
        cairo_pop_group_to_source(cr);
        cairo_paint_with_alpha(cr, std::min(1.0, iconOpacity));
    }
    if (expanded && !only) {
        const Color fill = item.data.critical()
                               ? Color::mix(theme.color("colSecondaryContainer"), theme.color("colLayer2"), 0.35)
                               : theme.color("colLayer3");
        fillRounded(cr, box, theme.rounding.small, fill);
    }

    const Color subtext = theme.color("colSubtext");
    const TextStyle style = styledText(theme, "a", theme.pixelSize.small);
    const double line = textHeight(measurer_, style);
    const double margin = item.margin.value(now);
    const double width = box.w - margin * 2;
    // The collapsed body fades; everything else switches at once.
    const double fade = std::clamp(fx_.value(fxKey(kBodyFade, static_cast<size_t>(item.data.id)), expanded ? 0 : 1,
                                             theme.animation.elementMoveFast), 0.0, 1.0);
    if (!only || !expanded) {
        const double y = expanded ? box.y + margin : box.y + (box.h - line) / 2;
        const double x = box.x + margin;
        double summaryW = 0;
        double bodyX = x;
        const TextStyle summaryStyle = styledText(theme, item.data.summary, theme.pixelSize.small);
        PangoLayout* measure = makeLayout(cr, {}, style);
        pango_layout_set_markup(measure, item.line.c_str(), -1);
        int bodyPx = 0;
        pango_layout_get_pixel_size(measure, &bodyPx, nullptr);
        g_object_unref(measure);
        double bodyW = width;
        if (!only) {
            const double natural = std::ceil(measurer_.naturalWidth(item.data.summary, summaryStyle));
            const bool fill = natural >= box.w * kSummaryElideRatio;
            if (fade <= 0) {
                summaryW = fill ? width : std::min(natural, width);
            } else if (fill) {
                std::tie(summaryW, bodyW) = shrinkPair(natural, bodyPx, width - kLayoutSpacing);
            } else {
                summaryW = natural;
                bodyW = width - kLayoutSpacing - natural;
            }
            bodyX = x + summaryW + kLayoutSpacing;
            drawText(cr, item.data.summary, summaryStyle, qtLine({x, y, summaryW + (fill ? 0 : 1), line}),
                     theme.color("colOnLayer3"), HAlign::Left, fill);
        }
        if (fade > 0) drawMarkup(cr, item.line, style, bodyX, y, bodyW, line, withAlpha(subtext, fade), true);
    }
    if (expanded) {
        Rect body = bodyRect(g, item);
        if (item.count != g.count()) body.y = margin + (only ? 0 : line + kColumnSpacing);
        body.x += box.x;
        body.y += box.y;
        body.h = bodyHeight(item, itemRect(item).w - (only ? 0 : kItemPadding) * 2);
        drawBody(cr, item, body, subtext);
        drawActions(cr, item, {body.x, body.bottom() + kLayoutSpacing, body.w, kActionHeight}, hover);
    }
    if (opacity < 1) {
        cairo_pop_group_to_source(cr);
        cairo_paint_with_alpha(cr, opacity);
    }
    cairo_restore(cr);
}

void NotificationPopup::drawBody(cairo_t* cr, Item& item, const Rect& box, const Color& color) {
    const TextStyle style = styledText(env_.theme, "a", env_.theme.pixelSize.small);
    const double line = textHeight(measurer_, style);
    double y = box.y;
    for (const BodyBlock& block : item.body) {
        if (!block.image.empty()) {
            cairo_surface_t* image = picture(block.image, -static_cast<int>(box.w * scale_));
            if (!image) continue;
            const double w = cairo_image_surface_get_width(image);
            const double factor = std::min(1.0, box.w / w);
            cairo_save(cr);
            cairo_translate(cr, box.x, y);
            cairo_scale(cr, factor, factor);
            cairo_set_source_surface(cr, image, 0, 0);
            cairo_paint(cr);
            cairo_restore(cr);
            y += std::ceil(cairo_image_surface_get_height(image) * factor);
            continue;
        }
        PangoLayout* layout = makeWrappedLayout(cr, block.markup, style, box.w, true);
        const int lines = pango_layout_get_line_count(layout);
        g_object_unref(layout);
        drawMarkup(cr, block.markup, style, box.x, y, box.w, line, color, false);
        y += lines * line;
    }
}

void NotificationPopup::drawActions(cairo_t* cr, Item& item, const Rect& box, const Hit& hover) {
    const Theme& theme = env_.theme;
    double contentW = 0;
    const std::vector<Rect> rects = actionRects(item, box.w, contentW);
    item.scrollX = std::clamp(item.scrollX, 0.0, std::max(0.0, contentW - box.w));
    const bool critical = item.data.critical();
    const Color rest = theme.color(critical ? "colSecondaryContainer" : "colLayer4");
    const Color hovered = theme.color(critical ? "colSecondaryContainerHover" : "colLayer4Hover");
    const Color rippled = theme.color(critical ? "colSecondaryContainerActive" : "colLayer4Active");
    const Color text = theme.m3(critical ? "m3onSurfaceVariant" : "m3onSurface");
    const auto id = static_cast<size_t>(item.data.id);
    const double radius = theme.rounding.small;

    cairo_save(cr);
    roundedRect(cr, box, radius);  // the OpacityMask
    cairo_clip(cr);
    for (size_t i = 0; i < rects.size(); ++i) {
        Rect r = rects[i];
        r.x += box.x - item.scrollX;
        r.y += box.y;
        const bool over = hover.part == Part::Action && hover.item == item.data.id && hover.action == i;
        const bool down = button_ == BTN_LEFT && !scrolling_ && pressed_.part == Part::Action
                       && pressed_.item == item.data.id && pressed_.action == i;
        double px = pressX_;
        double py = pressY_;
        cairo_matrix_t matrix;
        cairo_get_matrix(cr, &matrix);
        px = (px * scale_ - matrix.x0) / matrix.xx;
        py = (py * scale_ - matrix.y0) / matrix.yy;
        fx_.rippleButton(cr, fxKey(kAction, id, i), r, radius, rest, over ? hovered : rest, rippled, down, px, py, theme);
        if (i == 0 || i + 1 == rects.size()) {
            const char* icon = i == 0 ? "close" : item.copied ? "inventory" : "content_copy";
            drawSymbol(cr, icon, theme, theme.pixelSize.larger, r, text);
        } else {
            const std::string& label = item.data.actions[i - 1].text;
            drawText(cr, label, styledText(theme, label, theme.pixelSize.small), r, text, HAlign::Center, false);
        }
    }
    // ScrollEdgeFade
    const double fadeW = theme.m3colors.darkmode ? 40 : 20;
    const Color edge = theme.color("colLayer1Base");
    const auto fade = [&](Fx kind, bool shown, double x0, double x1) {
        const double alpha = std::clamp(fx_.value(fxKey(kind, id), shown ? 1 : 0, theme.animation.elementMoveFast), 0.0, 1.0);
        if (alpha <= 0) return;
        cairo_pattern_t* gradient = cairo_pattern_create_linear(x0, 0, x1, 0);
        cairo_pattern_add_color_stop_rgba(gradient, 0, edge.r, edge.g, edge.b, edge.a * alpha);
        cairo_pattern_add_color_stop_rgba(gradient, 1, edge.r, edge.g, edge.b, 0);
        cairo_rectangle(cr, std::min(x0, x1), box.y, fadeW, box.h);
        cairo_set_source(cr, gradient);
        cairo_fill(cr);
        cairo_pattern_destroy(gradient);
    };
    fade(kFadeLeft, item.scrollX > 0, box.x, box.x + fadeW);
    fade(kFadeRight, item.scrollX < contentW - box.w, box.right(), box.right() - fadeW);
    cairo_restore(cr);
}

// StyledToolTip: above the button, or below it where that does not fit;
// pushed inside the window's edges.
void NotificationPopup::drawToolTip(cairo_t* cr, const Group& g) {
    const Theme& theme = env_.theme;
    const std::string text = env_.translation.tr("Tip: right-clicking a group\nalso expands it");
    const TextStyle style{theme.fontFamily.main, static_cast<double>(theme.pixelSize.smaller), theme.variableAxes.main};
    double w = 0;
    size_t lines = 0;
    for (size_t from = 0; from != std::string::npos; ++lines) {
        const size_t end = text.find('\n', from);
        w = std::max(w, measurer_.naturalWidth(text.substr(from, end - from), style));
        from = end == std::string::npos ? end : end + 1;
    }
    const double paddingX = 10;
    const double paddingY = 5;
    const double boxW = std::ceil(w) + paddingX * 2;
    const double boxH = std::ceil(measurer_.lineHeight(style)) * static_cast<double>(lines) + paddingY * 2;
    constexpr double kGap = 3;     // ToolTip's distance to its parent
    constexpr double kMargin = 6;  // and to the window's edges
    Rect button = expandRect(g);
    button.x += listX_ + g.motion.slide.value(now_);
    button.y += listTop_ - contentY_.value(now_) + g.motion.y;
    double x = button.cx() - boxW / 2;
    const Rect bounds = tipBounds_ ? *tipBounds_ : Rect{0, 0, width_, height_};
    x = std::clamp(x, bounds.x + kMargin + paddingX, bounds.right() - kMargin - paddingX - boxW);
    double y = button.y - kGap - paddingY - boxH;
    if (y - paddingY < bounds.y + kMargin) y = button.bottom() + kGap + paddingY;
    const double shown = fx_.value(fxKey(kTip, g.key), 0, 1, theme.animation.elementMoveFast);
    const Rect box{x + boxW * (1 - shown) / 2, y + boxH * (1 - shown), boxW * shown, boxH * shown};
    paintedBottom_ = std::max(paintedBottom_, y + boxH + 1);
    cairo_save(cr);
    cairo_rectangle(cr, box.x, box.y, box.w, box.h);
    cairo_clip(cr);
    fillRounded(cr, box, theme.rounding.verysmall, withAlpha(theme.color("colTooltip"), shown));
    drawText(cr, text, style, {box.cx() - (boxW - paddingX * 2) / 2, box.cy() - boxH / 2, boxW, boxH},
             withAlpha(theme.color("colOnTooltip"), shown), HAlign::Left, false);
    cairo_restore(cr);
}

// ---------------------------------------------------------------- pointer

NotificationPopup::Hit NotificationPopup::hitTest(double x, double y) {
    Hit hit;
    const double cardW = width_ - listX_ - listRight_;
    if (x < listX_ || x >= listX_ + cardW) return hit;
    const double listY = y - listTop_ + contentY_.value(now_);
    for (auto it = groups_.rbegin(); it != groups_.rend(); ++it) {  // the last is on top
        Group& g = **it;
        if (listY < g.motion.y || listY >= g.motion.y + g.motion.height) continue;
        hit.part = Part::Group;
        hit.group = g.key;
        const double cy = listY - g.motion.y;
        const double cx = x - listX_;
        const double inX = cx - g.motion.slide.value(now_);  // things on the background move with it
        if (expandRect(g).contains(inX, cy)) {
            hit.part = Part::Expand;
            return hit;
        }
        for (auto& item : g.items) {
            Rect area = itemRect(*item);
            const Rect box{area.x + item->motion.slide.value(now_), area.y, area.w, area.h};
            if (g.expanded) {
                area.x -= kIconSize;
                area.w += kIconSize;
            }
            if (!area.contains(inX, cy) && !box.contains(inX, cy)) continue;
            hit.part = Part::Item;
            hit.item = item->data.id;
            if (!g.expanded) return hit;
            const Rect row = actionRow(g, *item);
            const double ix = inX - box.x;
            const double iy = cy - box.y;
            if (row.contains(ix, iy)) {
                double contentW = 0;
                const std::vector<Rect> rects = actionRects(*item, row.w, contentW);
                for (size_t i = 0; i < rects.size(); ++i) {
                    if (!rects[i].contains(ix - row.x + item->scrollX, iy - row.y)) continue;
                    hit.part = Part::Action;
                    hit.action = i;
                }
                return hit;
            }
            // Links in the body.
            const Rect body = bodyRect(g, *item);
            if (iy < body.y || iy >= row.y - kLayoutSpacing || ix < body.x) return hit;
            const TextStyle style = styledText(env_.theme, "a", env_.theme.pixelSize.small);
            const double line = textHeight(measurer_, style);
            double top = body.y;
            for (const BodyBlock& block : item->body) {
                if (!block.image.empty()) {
                    if (cairo_surface_t* image = picture(block.image, -static_cast<int>(row.w * scale_))) {
                        top += std::ceil(cairo_image_surface_get_height(image)
                                         * std::min(1.0, row.w / cairo_image_surface_get_width(image)));
                    }
                    continue;
                }
                PangoLayout* layout = makeWrappedLayout(measurer_.context(), block.markup, style, row.w, true);
                const int count = pango_layout_get_line_count(layout);
                const int at = static_cast<int>(std::floor((iy - top) / line));
                int index = 0;
                int trailing = 0;
                if (at >= 0 && at < count
                    && pango_layout_line_x_to_index(pango_layout_get_line_readonly(layout, at),
                                                    static_cast<int>((ix - body.x) * PANGO_SCALE), &index, &trailing)) {
                    for (const BodyBlock::Link& link : block.links) {
                        const auto i = static_cast<size_t>(index);
                        if (i < link.start || i >= link.end) continue;
                        hit.part = Part::Link;
                        hit.url = link.url;
                    }
                }
                g_object_unref(layout);
                top += count * line;
            }
            return hit;
        }
        return hit;
    }
    return hit;
}

// onContainsMouseChanged: pointing at a group stops its timers; leaving it
// ends its popups.
void NotificationPopup::syncHover() {
    if (button_ != 0 && inside_) return;  // the pressed area keeps the pointer
    const unsigned over = inside_ ? hitTest(x_, y_).group : 0;
    if (over == hovered_) return;
    std::vector<int> ended;
    std::vector<int> held;
    if (const Group* g = findGroup(hovered_)) {
        for (const Notification& n : g->notifications) ended.push_back(n.id);
    }
    if (const Group* g = findGroup(over)) {
        for (const Notification& n : g->notifications) held.push_back(n.id);
    }
    hovered_ = over;
    dirty_ = true;
    if (env_.list) return;  // only popups have timeouts
    // These call back into update().
    for (int id : held) env_.service.cancelTimeout(id);
    for (int id : ended) env_.service.timeout(id);
}

void NotificationPopup::slideTo(Motion& motion, double target, Clock::time_point now) const {
    if (motion.sliding) return;
    motion.slide.animateTo(target, env_.theme.animation.elementMove.duration,
                           env_.theme.animationCurves.expressiveFastSpatial, now);
}

// xOffset: the dragged card follows the pointer, its neighbours a little.
void NotificationPopup::drag(double distance) {
    const auto apply = [&](auto& cards, const auto& isDragged) {
        size_t index = cards.size();
        for (size_t i = 0; i < cards.size(); ++i) {
            if (isDragged(*cards[i])) index = i;
        }
        if (index == cards.size()) return;
        for (size_t i = 0; i < cards.size(); ++i) {
            Motion& m = cards[i]->motion;
            const size_t apart = i > index ? i - index : index - i;
            if (apart == 0) {
                if (dragging_ && !m.sliding) m.slide.jump(distance);
                else slideTo(m, distance, now_);
            } else {
                const double factor = apart == 1 ? 0.3 : apart == 2 ? 0.1 : 0;
                slideTo(m, std::abs(distance) > kDragConfirm ? 0 : distance * factor, now_);
            }
        }
    };
    Group* g = findGroup(pressed_.group);
    if (!g) return;
    if (pressed_.part == Part::Item && g->expanded) {
        apply(g->items, [this](const Item& item) { return item.data.id == pressed_.item; });
    } else {
        apply(groups_, [this](const Group& other) { return other.key == pressed_.group; });
    }
    dirty_ = true;
}

void NotificationPopup::destroyCard(Motion& motion, double distance, bool left) {
    if (motion.sliding) return;
    motion.sliding = true;
    motion.slide.animateTo(left ? -distance : distance, env_.theme.animation.elementMove, now_);
    dirty_ = true;
}

void NotificationPopup::pointerMotion(double x, double y) {
    inside_ = true;
    x_ = x;
    y_ = y;
    now_ = Clock::now();
    dirty_ = true;
    if (button_ == BTN_LEFT) {
        const double dx = x - pressX_;
        if (pressed_.part == Part::Action) {
            Item* item = findItem(pressed_.item);
            if (item && !scrolling_ && std::abs(dx) > kStartDrag) {
                scrolling_ = true;
                scrollStart_ = item->scrollX + dx;
            }
            if (item && scrolling_) item->scrollX = scrollStart_ - dx;  // clamped when drawn
        } else if (pressed_.part == Part::Group || pressed_.part == Part::Item) {
            const Group* g = findGroup(pressed_.group);
            if (g && (!g->expanded || pressed_.part == Part::Item)) {
                dragging_ = true;
                drag(dx);
            }
        }
        return;
    }
    syncHover();
}

void NotificationPopup::pointerLeave() {
    inside_ = false;
    x_ = y_ = -1;
    button_ = 0;
    if (dragging_) {
        dragging_ = false;
        now_ = Clock::now();
        drag(0);
    }
    dirty_ = true;
    syncHover();
}

void NotificationPopup::press(double x, double y, uint32_t button) {
    if (button != BTN_LEFT && button != BTN_RIGHT && button != BTN_MIDDLE) return;
    x_ = x;
    y_ = y;
    now_ = Clock::now();
    if (button_ != 0) return;
    const Hit hit = hitTest(x, y);
    if (hit.part == Part::None) return;
    dirty_ = true;
    if (button == BTN_RIGHT) {
        // The action buttons take the press and do nothing with it.
        if (Group* g = hit.part != Part::Action ? findGroup(hit.group) : nullptr) toggleExpanded(*g);
        return;
    }
    pressed_ = hit;
    button_ = button;
    pressX_ = x;
    pressY_ = y;
    dragging_ = scrolling_ = false;
}

void NotificationPopup::release(double x, double y, uint32_t button) {
    if (button_ == 0 || button != button_) return;
    x_ = x;
    y_ = y;
    now_ = Clock::now();
    dirty_ = true;
    button_ = 0;
    const Hit hit = pressed_;
    const bool dragged = dragging_;
    const bool scrolled = scrolling_;
    dragging_ = scrolling_ = false;
    Group* g = findGroup(hit.group);
    if (!g) return syncHover();
    Item* item = findItem(hit.item);
    const double cardW = width_ - listX_ - listRight_;
    const double itemW = cardW - kContentX - kPadding;
    const bool onItem = item && hit.part != Part::Group;

    if (button == BTN_MIDDLE) {
        const Hit now = hitTest(x, y);
        if (hit.part == Part::Action || hit.part == Part::Expand || now.group != hit.group || now.item != hit.item) {
            // consumed, or not a click
        } else if (onItem) {
            destroyCard(item->motion, itemW + kIconSize + kDismissOvershoot, false);
        } else {
            destroyCard(g->motion, cardW + kDismissOvershoot, false);
        }
    } else if (dragged) {
        const double dx = x - pressX_;
        const bool itemDrag = g->expanded && onItem;
        drag(0);  // the neighbours, or all of them, go back
        if (std::abs(dx) > kDragConfirm) {
            Motion& m = itemDrag ? item->motion : g->motion;
            m.slide.jump(dx);
            destroyCard(m, itemDrag ? itemW + kIconSize + kDismissOvershoot : cardW + kDismissOvershoot, dx < 0);
        }
    } else if (hit.part == Part::Expand) {
        toggleExpanded(*g);
    } else if (hit.part == Part::Link) {
        const Hit now = hitTest(x, y);
        if (now.part == Part::Link && now.url == hit.url && env_.openUrl) env_.openUrl(hit.url);
    } else if (hit.part == Part::Action && item && !scrolled) {
        const size_t actions = item->data.actions.size();
        if (hit.action == 0) {
            destroyCard(item->motion, itemW + kIconSize + kDismissOvershoot, false);
        } else if (hit.action <= actions) {
            const int id = item->data.id;
            const std::string identifier = item->data.actions[hit.action - 1].identifier;
            env_.service.invokeAction(id, identifier);  // calls back into update()
        } else {
            if (env_.copyText) env_.copyText(item->data.body);
            item->copied = now_ + kCopiedFor;
        }
    }
    syncHover();
}

void NotificationPopup::wheel(double dx, double dy, bool detents) {
    now_ = Clock::now();
    if (dx != 0) {
        const Hit hit = hitTest(x_, y_);
        if (Item* item = hit.part == Part::Action ? findItem(hit.item) : nullptr) {
            item->scrollX = std::max(0.0, item->scrollX + (detents ? dx * kWheelStep : dx));  // clamped when drawn
            dirty_ = true;
        }
    }
    if (dy == 0 || maxScroll() <= 0) return;
    contentY_.jump(std::clamp(contentY_.to + (detents ? dy * kWheelStep : dy), 0.0, maxScroll()));
    dirty_ = true;
    syncHover();
}

// ---------------------------------------------------------------- time

void NotificationPopup::tick(Clock::time_point now) {
    now_ = now;
    std::vector<int> discarded;
    for (auto& g : groups_) {
        if (g->motion.sliding && !g->motion.slide.running(now)) {
            for (const Notification& n : g->notifications) discarded.push_back(n.id);
            continue;
        }
        for (auto& item : g->items) {
            if (item->motion.sliding && !item->motion.slide.running(now)) discarded.push_back(item->data.id);
            if (item->copied && now >= *item->copied) {
                item->copied.reset();
                dirty_ = true;
            }
        }
    }
    for (int id : discarded) env_.service.discard(id);  // calls back into update()
    if (dirty_ && shown_) {  // cards may have moved under the pointer
        layout(now);
        syncHover();
    }
}

int NotificationPopup::timeoutMs(Clock::time_point now) const {
    int next = -1;
    for (const auto& g : groups_) {
        for (const auto& item : g->items) {
            if (!item->copied) continue;
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(*item->copied - now).count();
            const int wait = static_cast<int>(std::clamp<long long>(ms + 1, 0, 60000));
            next = next < 0 ? wait : std::min(next, wait);
        }
    }
    return next;
}

std::string NotificationPopup::summary() const {
    std::ostringstream out;
    for (const auto& g : groups_) {
        out << "group " << g->appName << " y=" << g->motion.y << " h=" << g->motion.height << " count=" << g->count()
            << (g->expanded ? " expanded" : "") << (g->key == hovered_ ? " hovered" : "") << "\n";
    }
    out << "pictures=" << pictures_.size() << " content=" << contentHeight_ << "\n";
    return out.str();
}

}  // namespace codenamemeep
