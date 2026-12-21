// NotificationPopup.qml with NotificationListView, NotificationGroup,
// NotificationItem, NotificationAppIcon and StyledListView's transitions: the
// column of cards on the right. Exists only while there are popups; it owns
// the decoded icons and pictures, so destroying it frees all of them.
//
// No Wayland here: the owner gives it a surface and pointer events.
#pragma once

#include <cairo/cairo.h>
#include <poll.h>

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "foundation/i18n.h"
#include "foundation/theme.h"
#include "media/coverart.h"
#include "notifications/text.h"
#include "services/notifications.h"
#include "ui/anim.h"
#include "ui/effects.h"
#include "ui/paint.h"
#include "ui/shapes.h"

namespace codenamemeep {

class NotificationPopup {
public:
    using Clock = std::chrono::steady_clock;

    struct Env {
        const Theme& theme;
        const Translation& translation;
        Notifications& service;
        // Quickshell.iconPath: the file for an icon name, at a pixel size.
        std::function<std::optional<std::filesystem::path>(const std::string& name, int size)> iconPath;
        std::function<std::string()> iconStyle;  // colours for scheme-aware SVG icons
        std::filesystem::path iconCache;  // rasterized SVG icons
        std::filesystem::path imageDir;   // the service's own small pictures
        std::function<void(const std::string&)> openUrl;
        std::function<void(const std::string&)> copyText;
        // The right sidebar's NotificationList (popup: false): every group, flat
        // cards, no timeouts, the list filling the size given.
        bool list = false;
    };

    explicit NotificationPopup(Env env);
    ~NotificationPopup();
    NotificationPopup(const NotificationPopup&) = delete;
    NotificationPopup& operator=(const NotificationPopup&) = delete;

    // The service's popups changed.
    void update();
    void themeChanged();
    void setSize(double width, double height);
    void setScale(int scale);

    void draw(cairo_t* cr, Clock::time_point now);
    // List mode: the tooltip goes to `overlay` (not clipped with the list), kept
    // inside `bounds`, both in the list's coordinates.
    void setOverlay(cairo_t* overlay, const Rect& bounds) {
        overlay_ = overlay;
        tipBounds_ = bounds;
    }
    bool needsDraw() const { return dirty_; }
    // listview.contentItem: what the window's input mask covers.
    Rect inputRect() const;
    // What the last draw may have painted, for the damage.
    double paintedBottom() const { return paintedBottom_; }

    void pointerMotion(double x, double y);
    void pointerLeave();
    void press(double x, double y, uint32_t button);
    void release(double x, double y, uint32_t button);
    void wheel(double dx, double dy, bool detents);

    void tick(Clock::time_point now);
    int timeoutMs(Clock::time_point now) const;
    void appendPollFds(std::vector<pollfd>& fds);
    void dispatch(const std::vector<pollfd>& fds, size_t first);

    std::string summary() const;  // for the state command

private:
    // What StyledListView animates about an item, and its drag offset.
    struct Motion {
        Tween opacity;
        Tween scale;
        Tween x;
        Tween offset;  // from its place in the layout: the "displaced" transition
        Tween slide;   // background.anchors.leftMargin
        bool sliding = false;  // destroyAnimation
        double layoutY = 0;
        double y = 0;  // as last laid out, with the offset
        double height = 0;
        Motion();
        bool running(Clock::time_point now) const;
    };
    struct Item {
        Notification data;
        std::string line;  // the body's first line, as markup
        std::vector<BodyBlock> body;
        bool bodyParsed = false;
        Motion motion;
        Tween heightTween;
        Tween margin;
        bool placed = false;
        double scrollX = 0;  // actionsFlickable.contentX
        std::optional<Clock::time_point> copied;  // the copy button's icon until then
        // What the opacity binding depends on, as last evaluated.
        size_t index = 0;
        size_t count = 0;
        bool expanded = false;
        bool bound = false;
    };
    struct Group {
        unsigned key = 0;
        std::string appName;
        std::string appIcon;
        std::string timeText;
        std::vector<Notification> notifications;     // oldest first
        std::vector<std::unique_ptr<Item>> items;    // newest first; two while collapsed
        std::vector<std::unique_ptr<Item>> leaving;  // fading out
        Motion motion;
        bool expanded = false;
        bool animateHeight = true;  // implicitHeightAnim.enabled
        bool placed = false;
        Tween heightTween;
        Tween columnSpacing;
        Tween listSpacing;
        MaterialShapeKind urgentShape = MaterialShapeKind::VerySunny;
        bool urgent = false;
        size_t count() const { return notifications.size(); }
        bool only() const { return notifications.size() == 1; }
        bool multiple() const { return notifications.size() > 1; }
        const Notification* newest() const { return notifications.empty() ? nullptr : &notifications.back(); }
    };
    struct Picture {
        std::string source;
        int size = 0;
        cairo_surface_t* surface = nullptr;
        std::unique_ptr<CoverArtDecoder> decoder;
        std::vector<uint8_t> pixels;
        bool used = false;
        bool polled = false;
        ~Picture();
    };
    enum class Part { None, Group, Expand, Item, Action, Link };
    struct Hit {
        Part part = Part::None;
        unsigned group = 0;
        int item = 0;       // Notification id
        size_t action = 0;  // 0: close, then the actions, then copy
        std::string url;
    };

    void layout(Clock::time_point now);
    void layoutGroup(Group& g, Clock::time_point now);
    double contentHeight(const Group& g, Item& item);  // contentColumn, expanded
    double bodyHeight(Item& item, double width);
    std::vector<Rect> actionRects(const Item& item, double width, double& contentWidth) const;
    double expandWidth(const Group& g) const;
    Rect expandRect(const Group& g) const;  // in the card
    Rect itemRect(const Item& item) const;  // in the card, without the slide
    Rect bodyRect(const Group& g, const Item& item) const;     // in the item
    Rect actionRow(const Group& g, Item& item);  // in the item
    double maxScroll() const;

    void drawScaled(cairo_t* cr, const Rect& area, double scale, const std::function<void(cairo_t*)>& paint);
    void drawGroup(cairo_t* cr, Group& g, Clock::time_point now, const Hit& hover);
    void paintGroup(cairo_t* cr, Group& g, Clock::time_point now, const Hit& hover);
    void drawItem(cairo_t* cr, Group& g, Item& item, Clock::time_point now, const Hit& hover);
    void paintItem(cairo_t* cr, Group& g, Item& item, Clock::time_point now, const Hit& hover);
    void drawActions(cairo_t* cr, Item& item, const Rect& box, const Hit& hover);
    void drawBody(cairo_t* cr, Item& item, const Rect& box, const Color& color);
    void drawAppIcon(cairo_t* cr, double x, double y, const std::string& image, const std::string& appIcon,
                     const std::string* summary, bool urgent, MaterialShapeKind shape);
    void drawPicture(cairo_t* cr, const std::string& source, const Rect& box, bool round);
    void drawToolTip(cairo_t* cr, const Group& g);
    // `size`: a square of that many pixels, or (when negative) at most that wide.
    cairo_surface_t* picture(const std::string& source, int size);

    Hit hitTest(double x, double y);
    void syncHover();
    Group* findGroup(unsigned key);
    Item* findItem(int id);
    void setNotifications(Group& g, std::vector<Notification> notifications);
    void syncItems(Group& g, bool animate);
    void toggleExpanded(Group& g);
    void slideTo(Motion& motion, double target, Clock::time_point now) const;
    void drag(double distance);
    void destroyCard(Motion& motion, double distance, bool left);

    Env env_;
    TextMeasurer measurer_;
    Effects fx_;
    std::vector<std::unique_ptr<Group>> groups_;
    std::vector<std::unique_ptr<Group>> leaving_;
    unsigned nextKey_ = 1;
    double width_ = 0;
    double height_ = 0;
    int scale_ = 1;
    bool shown_ = false;  // drawn once: before that nothing animates
    bool dirty_ = true;
    double listX_ = 0;
    cairo_t* overlay_ = nullptr;
    std::optional<Rect> tipBounds_;
    double listTop_ = 0;
    double listRight_ = 0;
    Clock::time_point now_{};
    double contentHeight_ = 0;
    double paintedBottom_ = 0;
    Tween contentY_;
    std::vector<std::unique_ptr<Picture>> pictures_;

    bool inside_ = false;
    double x_ = -1;
    double y_ = -1;
    unsigned hovered_ = 0;  // group with containsMouse
    Hit pressed_;
    uint32_t button_ = 0;
    double pressX_ = 0;
    double pressY_ = 0;
    bool dragging_ = false;    // DragManager
    bool scrolling_ = false;   // the action row took the press over
    double scrollStart_ = 0;
};

}  // namespace codenamemeep
