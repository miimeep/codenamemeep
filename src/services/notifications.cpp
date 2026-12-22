#include "services/notifications.h"

#include <cairo/cairo.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <system_error>

#include <nlohmann/json.hpp>

#include "ui/cover.h"

namespace codenamemeep {

namespace fs = std::filesystem;

namespace {

constexpr const char* kName = "org.freedesktop.Notifications";
constexpr const char* kPath = "/org/freedesktop/Notifications";
constexpr const char* kFilePrefix = "file://";

// NotificationClosed's reasons.
constexpr uint32_t kDismissed = 2;
constexpr uint32_t kClosedByCall = 3;

// After another daemon gives the name up: a restarting one goes first.
constexpr auto kNameGrace = std::chrono::milliseconds(2000);

constexpr int kMaxImageSide = 8192;

int64_t nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
        .count();
}

// At most `limit` bytes, on a UTF-8 boundary.
std::string cut(const char* text, size_t limit) {
    const size_t length = strnlen(text, limit + 1);
    size_t n = std::min(length, limit);
    if (n < length) {
        while (n > 0 && (static_cast<unsigned char>(text[n]) & 0xC0) == 0x80) --n;
    }
    return std::string(text, n);
}

// Reads a variant holding `type`; other contents are skipped.
template <typename T>
bool readVariant(sd_bus_message* m, char type, T& out) {
    const char* contents = nullptr;
    if (sd_bus_message_peek_type(m, nullptr, &contents) < 0 || !contents) return false;
    if (contents[0] != type || contents[1] != '\0') {
        sd_bus_message_skip(m, "v");
        return false;
    }
    return sd_bus_message_read(m, "v", contents, &out) >= 0;
}

}  // namespace

// ---------------------------------------------------------------- history file

std::string notificationsToJson(const std::vector<Notification>& list) {
    using Json = nlohmann::ordered_json;
    Json out = Json::array();
    for (const Notification& n : list) {
        Json actions = Json::array();
        for (const NotificationAction& a : n.actions) actions.push_back(Json{{"identifier", a.identifier}, {"text", a.text}});
        out.push_back(Json{{"notificationId", n.id},
                           {"actions", std::move(actions)},
                           {"appIcon", n.appIcon},
                           {"appName", n.appName},
                           {"body", n.body},
                           {"image", n.image},
                           {"summary", n.summary},
                           {"time", n.time},
                           {"urgency", std::to_string(n.urgency)}});
    }
    return out.dump(2, ' ', false, Json::error_handler_t::replace);
}

std::vector<Notification> notificationsFromJson(const std::string& text) {
    std::vector<Notification> out;
    const auto json = nlohmann::json::parse(text, nullptr, false);
    if (!json.is_array()) return out;
    // The newest ones, when there are too many.
    size_t skip = json.size() > Notifications::kMaxHistory ? json.size() - Notifications::kMaxHistory : 0;
    for (const auto& item : json) {
        if (skip > 0) {
            --skip;
            continue;
        }
        if (!item.is_object()) continue;
        const auto str = [&item](const char* key, size_t limit) {
            const auto it = item.find(key);
            return it != item.end() && it->is_string() ? cut(it->get_ref<const std::string&>().c_str(), limit)
                                                       : std::string{};
        };
        const auto number = [&item](const char* key) {
            const auto it = item.find(key);
            return it != item.end() && it->is_number() ? it->get<double>() : 0.0;
        };
        Notification n;
        n.id = static_cast<int>(std::clamp(number("notificationId"), 0.0, 1e9));
        n.appIcon = str("appIcon", Notifications::kMaxText);
        n.appName = str("appName", Notifications::kMaxText);
        n.body = str("body", Notifications::kMaxBody);
        n.image = str("image", Notifications::kMaxText);
        n.summary = str("summary", Notifications::kMaxText);
        n.time = static_cast<int64_t>(std::clamp(number("time"), 0.0, 9e15));
        const std::string urgency = str("urgency", 8);
        n.urgency = urgency == "2" ? 2 : urgency == "0" ? 0 : 1;
        // The actions mean nothing without their sender.
        out.push_back(std::move(n));
    }
    return out;
}

void Notifications::load() {
    std::ifstream in(env_.historyFile);
    if (!in) return;
    std::ostringstream text;
    text << in.rdbuf();
    std::vector<Notification> saved = notificationsFromJson(text.str());
    int largest = 0;
    for (const Notification& n : saved) largest = std::max(largest, n.id);
    // Taking the name (again) while there are notifications of this run: they stay.
    if (list_.empty()) {
        idOffset_ = largest;
        list_ = std::move(saved);
    }
    // Pictures nothing refers to any more.
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(env_.imageDir, ec)) {
        const std::string url = kFilePrefix + entry.path().string();
        const bool used = std::any_of(list_.begin(), list_.end(), [&url](const Notification& n) { return n.image == url; });
        if (!used && entry.is_regular_file(ec)) fs::remove(entry.path(), ec);
    }
}

void Notifications::flush() {
    if (dirty_ && owned_) save();
    dirty_ = false;
}

void Notifications::save() {
    std::error_code ec;
    fs::create_directories(env_.historyFile.parent_path(), ec);
    const fs::path temp = env_.historyFile.string() + ".codenamemeep";
    bool written = false;
    {
        std::ofstream out(temp, std::ios::trunc);
        out << notificationsToJson(list_);
        written = static_cast<bool>(out.flush());
    }
    if (written) fs::rename(temp, env_.historyFile, ec);
    if (!written || ec) {
        std::fprintf(stderr, "codenamemeep: could not write the notification history\n");
        fs::remove(temp, ec);
    }
}

// ---------------------------------------------------------------- service

const sd_bus_vtable Notifications::kVtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("Notify", "susssasa{sv}i", "u", &Notifications::onNotify, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("CloseNotification", "u", "", &Notifications::onClose, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetCapabilities", "", "as", &Notifications::onCapabilities, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetServerInformation", "", "ssss", &Notifications::onServerInformation, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_SIGNAL("NotificationClosed", "uu", 0),
    SD_BUS_SIGNAL("ActionInvoked", "us", 0),
    SD_BUS_VTABLE_END,
};

Notifications::Notifications(SessionBus& bus, Env env) : bus_(bus), env_(std::move(env)) {}

Notifications::~Notifications() {
    flush();
    if (owned_ && bus_.get()) sd_bus_release_name(bus_.get(), kName);
}

void Notifications::start() {
    if (!bus_.get()) {
        status_ = "no session bus";
        return;
    }
    int r = sd_bus_add_object_vtable(bus_.get(), object_.out(), kPath, kName, kVtable, this);
    if (r >= 0) {
        const std::string rule = std::string("type='signal',sender='org.freedesktop.DBus',path='/org/freedesktop/DBus',"
                                             "interface='org.freedesktop.DBus',member='NameOwnerChanged',arg0='") + kName + "'";
        r = sd_bus_add_match_async(bus_.get(), ownerMatch_.out(), rule.c_str(), &Notifications::onOwnerChanged, nullptr, this);
    }
    if (r < 0) {
        status_ = std::string("failed: ") + std::strerror(-r);
        std::fprintf(stderr, "codenamemeep: notification service: %s\n", std::strerror(-r));
        return;
    }
    requestName();
}

void Notifications::stop() {
    object_.reset();
    ownerMatch_.reset();
    owned_ = false;
    retry_.reset();
    status_ = "no session bus";
}

void Notifications::requestName() {
    retry_.reset();
    if (owned_ || !bus_.get()) return;
    const int r = sd_bus_request_name(bus_.get(), kName, 0);
    if (r >= 0) {
        owned_ = true;
        status_ = "running";
        load();
        changed(false);
        return;
    }
    if (r == -EEXIST) {
        // Name the holder: a D-Bus-activated plasma/mako/dunst/swaync shows
        // its own, unthemed popups instead of the shell's.
        std::string holder = "another notification daemon";
        sd_bus_creds* creds = nullptr;
        pid_t pid = 0;
        if (sd_bus_get_name_creds(bus_.get(), kName, SD_BUS_CREDS_PID, &creds) >= 0 && sd_bus_creds_get_pid(creds, &pid) >= 0) {
            std::ifstream comm("/proc/" + std::to_string(pid) + "/comm");
            std::string name;
            if (std::getline(comm, name) && !name.empty()) holder = name + " (pid " + std::to_string(pid) + ")";
        }
        sd_bus_creds_unref(creds);
        status_ = holder + " is the notification daemon";
        std::fprintf(stderr,
                     "codenamemeep: %s holds %s; leaving it alone. Stop it (and its D-Bus activation file) "
                     "to get the shell's popups; codenamemeep takes the name as soon as it is free.\n",
                     holder.c_str(), kName);
    } else {
        status_ = std::string("failed: ") + std::strerror(-r);
        std::fprintf(stderr, "codenamemeep: could not take %s: %s\n", kName, std::strerror(-r));
    }
}

int Notifications::onOwnerChanged(sd_bus_message* m, void* data, sd_bus_error*) {
    auto& self = *static_cast<Notifications*>(data);
    const char* name = nullptr;
    const char* before = nullptr;
    const char* after = nullptr;
    if (sd_bus_message_read(m, "sss", &name, &before, &after) < 0 || std::strcmp(name, kName) != 0) return 0;
    if (*after == '\0') self.retry_ = Clock::now() + kNameGrace;
    else self.retry_.reset();
    return 0;
}

int Notifications::onCapabilities(sd_bus_message* m, void*, sd_bus_error*) {
    // As the QML's NotificationServer announces them.
    return sd_bus_reply_method_return(m, "as", 7, "persistence", "body", "body-markup", "body-hyperlinks",
                                      "body-images", "actions", "icon-static");
}

int Notifications::onServerInformation(sd_bus_message* m, void*, sd_bus_error*) {
    return sd_bus_reply_method_return(m, "ssss", "codenamemeep", "codenamemeep", "0.1.0", "1.2");
}

int Notifications::onNotify(sd_bus_message* m, void* data, sd_bus_error*) {
    return static_cast<Notifications*>(data)->notify(m);
}

int Notifications::notify(sd_bus_message* m) {
    const char* appName = "";
    uint32_t replaces = 0;
    const char* appIcon = "";
    const char* summary = "";
    const char* body = "";
    int r = sd_bus_message_read(m, "susss", &appName, &replaces, &appIcon, &summary, &body);
    if (r < 0) return r;

    Notification n;
    n.appName = cut(appName, kMaxText);
    n.appIcon = cut(appIcon, kMaxText);
    n.summary = cut(summary, kMaxText);
    n.body = cut(body, kMaxBody);

    std::vector<std::string> words;
    r = sd_bus_message_enter_container(m, 'a', "s");
    if (r < 0) return r;
    const char* word = nullptr;
    size_t count = 0;
    while ((r = sd_bus_message_read(m, "s", &word)) > 0) {
        if (++count <= kMaxActions * 2) words.push_back(cut(word, kMaxText));
    }
    if (r < 0) return r;
    sd_bus_message_exit_container(m);
    if (count % 2 == 0) {  // an odd list is ignored as a whole
        for (size_t i = 0; i + 1 < words.size(); i += 2) n.actions.push_back({words[i], words[i + 1]});
    }

    std::string desktopEntry;
    std::string imagePath;
    std::string imageData;
    r = readHints(m, n, desktopEntry, imagePath, imageData);
    if (r < 0) return r;
    if (n.appIcon.empty() && !desktopEntry.empty() && env_.desktopIcon) n.appIcon = env_.desktopIcon(desktopEntry);
    if (!imageData.empty()) n.image = imageData;
    else if (!imagePath.empty()) n.image = imagePath.rfind("file:", 0) == 0 ? imagePath : "image://icon/" + imagePath;

    int32_t expire = -1;
    r = sd_bus_message_read(m, "i", &expire);
    if (r < 0) return r;

    const auto old = replaces == 0 ? list_.end() : std::find_if(list_.begin(), list_.end(), [replaces](const auto& e) {
        return e.busId == replaces;
    });
    uint32_t busId = 0;
    if (old != list_.end()) {
        // Only the content changes: not the time, the popup, its timer or the file.
        busId = replaces;
        if (old->image != n.image) dropImage(old->image);
        n.id = old->id;
        n.busId = busId;
        n.time = old->time;
        n.popup = old->popup;
        n.deadline = old->deadline;
        *old = std::move(n);
        changed(false);
    } else {
        busId = nextBusId_++;
        n.busId = busId;
        n.id = static_cast<int>(busId) + idOffset_;
        n.time = nowMs();
        if (!silent_ && !sidebarOpen_) {
            n.popup = true;
            if (expire != 0) {
                const int ms = expire < 0 ? std::max(0, env_.defaultTimeout ? env_.defaultTimeout() : 7000) : expire;
                n.deadline = Clock::now() + std::chrono::milliseconds(ms);
            }
            ++unread_;
        }
        list_.push_back(std::move(n));
        if (list_.size() > kMaxHistory) remove(0, kDismissed);
        changed(true);
    }
    return sd_bus_reply_method_return(m, "u", busId);
}

int Notifications::readHints(sd_bus_message* m, Notification& n, std::string& desktopEntry, std::string& imagePath,
                             std::string& imageData) {
    int r = sd_bus_message_enter_container(m, 'a', "{sv}");
    if (r < 0) return r;
    int imageRank = 0;  // image-data, then image_data, then icon_data
    bool pathFound = false;
    while ((r = sd_bus_message_enter_container(m, 'e', "sv")) > 0) {
        const char* key = nullptr;
        if ((r = sd_bus_message_read(m, "s", &key)) < 0) return r;
        const std::string_view name(key);
        const int rank = name == "image-data" ? 3 : name == "image_data" ? 2 : name == "icon_data" ? 1 : 0;
        if (rank > imageRank) {
            const std::string stored = storeImage(m);
            if (!stored.empty()) {
                if (!imageData.empty()) dropImage(imageData);
                imageData = stored;
                imageRank = rank;
            }
        } else if (name == "urgency") {
            uint8_t value = 1;
            if (readVariant(m, 'y', value)) n.urgency = value <= 2 ? value : 1;
        } else if (name == "transient" || name == "resident") {
            int value = 0;
            if (readVariant(m, 'b', value)) (name == "transient" ? n.transient : n.resident) = value != 0;
        } else if (name == "desktop-entry" || name == "image-path" || (name == "image_path" && !pathFound)) {
            const char* value = "";
            if (readVariant(m, 's', value)) {
                if (name == "desktop-entry") desktopEntry = cut(value, kMaxText);
                else imagePath = cut(value, kMaxText);
                pathFound = pathFound || name == "image-path";
            }
        } else if ((r = sd_bus_message_skip(m, "v")) < 0) {
            return r;
        }
        if ((r = sd_bus_message_exit_container(m)) < 0) return r;
    }
    if (r < 0) return r;
    return sd_bus_message_exit_container(m);
}

// A picture in a hint, scaled to what the popup and the list show and put into
// a file: the daemon keeps no pixels of notifications that are not on screen.
std::string Notifications::storeImage(sd_bus_message* m) {
    const char* contents = nullptr;
    if (sd_bus_message_peek_type(m, nullptr, &contents) < 0 || !contents || std::strcmp(contents, "(iiibiiay)") != 0) {
        sd_bus_message_skip(m, "v");
        return {};
    }
    if (sd_bus_message_enter_container(m, 'v', contents) < 0) return {};
    int32_t width = 0, height = 0, stride = 0, bits = 0, channels = 0;
    int alpha = 0;
    const void* data = nullptr;
    size_t size = 0;
    const bool read = sd_bus_message_enter_container(m, 'r', "iiibiiay") >= 0
                   && sd_bus_message_read(m, "iiibii", &width, &height, &stride, &alpha, &bits, &channels) >= 0
                   && sd_bus_message_read_array(m, 'y', &data, &size) >= 0;
    sd_bus_message_exit_container(m);
    sd_bus_message_exit_container(m);
    if (!read || width <= 0 || height <= 0 || width > kMaxImageSide || height > kMaxImageSide || bits != 8
        || channels != (alpha ? 4 : 3) || stride < width * channels
        || size < static_cast<size_t>(stride) * static_cast<size_t>(height - 1) + static_cast<size_t>(width * channels)) {
        return {};
    }

    const int side = std::min({kImageSize, width, height});
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, side, side);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) return {};
    CoverScaler scaler(width, height, coverPlacement(width, height, side, side, 1), cairo_image_surface_get_data(surface),
                       cairo_image_surface_get_stride(surface), side, side);
    std::vector<uint8_t> row(static_cast<size_t>(width) * 4);
    for (int y = 0; y < height; ++y) {
        const auto* in = static_cast<const uint8_t*>(data) + static_cast<size_t>(y) * static_cast<size_t>(stride);
        for (int x = 0; x < width; ++x, in += channels) {
            uint8_t* px = &row[static_cast<size_t>(x) * 4];
            const unsigned a = alpha ? in[3] : 255;
            px[0] = static_cast<uint8_t>((in[2] * a + 127) / 255);
            px[1] = static_cast<uint8_t>((in[1] * a + 127) / 255);
            px[2] = static_cast<uint8_t>((in[0] * a + 127) / 255);
            px[3] = static_cast<uint8_t>(a);
        }
        scaler.row(row.data());
    }
    cairo_surface_mark_dirty(surface);
    std::error_code ec;
    fs::create_directories(env_.imageDir, ec);
    fs::path file;
    do {  // files of an earlier run may still be in the history
        file = env_.imageDir / (std::to_string(getpid()) + "-" + std::to_string(++imageSerial_) + ".png");
    } while (fs::exists(file, ec));
    const bool written = cairo_surface_write_to_png(surface, file.c_str()) == CAIRO_STATUS_SUCCESS;
    cairo_surface_destroy(surface);
    if (!written) {
        fs::remove(file, ec);
        return {};
    }
    return kFilePrefix + file.string();
}

void Notifications::dropImage(const std::string& image) {
    // Only files this class made.
    const std::string own = kFilePrefix + env_.imageDir.string() + "/";
    if (image.rfind(own, 0) != 0) return;
    // Senders choose image-path: nothing outside the directory by way of "..".
    if (image.find('/', own.size()) != std::string::npos) return;
    std::error_code ec;
    fs::remove(image.substr(std::strlen(kFilePrefix)), ec);
}

int Notifications::onClose(sd_bus_message* m, void* data, sd_bus_error*) {
    auto& self = *static_cast<Notifications*>(data);
    uint32_t busId = 0;
    const int r = sd_bus_message_read(m, "u", &busId);
    if (r < 0) return r;
    for (size_t i = 0; busId != 0 && i < self.list_.size(); ++i) {
        if (self.list_[i].busId != busId) continue;
        self.remove(i, kClosedByCall);
        self.changed(true);
        break;
    }
    return sd_bus_reply_method_return(m, "");
}

void Notifications::emitClosed(uint32_t busId, uint32_t reason) {
    if (busId == 0 || !owned_ || !bus_.get()) return;
    sd_bus_emit_signal(bus_.get(), kPath, kName, "NotificationClosed", "uu", busId, reason);
}

// ---------------------------------------------------------------- list

Notification* Notifications::findMutable(int id) {
    const auto it = std::find_if(list_.begin(), list_.end(), [id](const Notification& n) { return n.id == id; });
    return it != list_.end() ? &*it : nullptr;
}

const Notification* Notifications::find(int id) const {
    return const_cast<Notifications*>(this)->findMutable(id);
}

size_t Notifications::popupCount() const {
    return static_cast<size_t>(std::count_if(list_.begin(), list_.end(), [](const Notification& n) { return n.popup; }));
}

std::vector<NotificationGroup> Notifications::groups(bool popupsOnly) const {
    std::vector<NotificationGroup> out;
    const auto groupOf = [&out](const std::string& appName) {
        return std::find_if(out.begin(), out.end(), [&appName](const auto& g) { return g.appName == appName; });
    };
    for (const Notification& n : list_) {
        if (popupsOnly && !n.popup) continue;
        auto it = groupOf(n.appName);
        if (it == out.end()) it = out.insert(out.end(), {n.appName, n.appIcon, 0, {}});
        it->notifications.push_back(&n);
    }
    for (const Notification& n : list_) {  // latestTimeForApp: popups or not
        const auto it = groupOf(n.appName);
        if (it != out.end()) it->time = std::max(it->time, n.time);
    }
    std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.time > b.time; });
    return out;
}

void Notifications::changed(bool save) {
    dirty_ = dirty_ || save;
    if (env_.changed) env_.changed();
}

void Notifications::remove(size_t index, uint32_t reason) {
    const Notification n = std::move(list_[index]);
    list_.erase(list_.begin() + static_cast<long>(index));
    dropImage(n.image);
    emitClosed(n.busId, reason);
}

void Notifications::setSilent(bool silent) {
    if (silent_ == silent) return;
    silent_ = silent;
    changed(false);
}

void Notifications::markAllRead() {
    if (unread_ == 0) return;
    unread_ = 0;
    changed(false);
}

void Notifications::setSidebarOpen(bool open) {
    if (sidebarOpen_ == open) return;
    sidebarOpen_ = open;
    if (!open) return;
    timeoutAll();
    markAllRead();
}

void Notifications::discard(int id) {
    const Notification* n = find(id);
    if (!n) return;
    remove(static_cast<size_t>(n - list_.data()), kDismissed);
    changed(true);
}

void Notifications::discardAll() {
    if (list_.empty()) return;
    while (!list_.empty()) remove(list_.size() - 1, kDismissed);
    changed(true);
}

void Notifications::cancelTimeout(int id) {
    if (Notification* n = findMutable(id)) n->deadline.reset();
}

void Notifications::timeout(int id) {
    Notification* n = findMutable(id);
    if (!n || !n->popup) return;
    n->popup = false;
    n->deadline.reset();
    changed(false);
}

void Notifications::timeoutAll() {
    bool any = false;
    for (Notification& n : list_) {
        any = any || n.popup;
        n.popup = false;
        n.deadline.reset();
    }
    if (any) changed(false);
}

void Notifications::invokeAction(int id, const std::string& identifier) {
    const Notification* n = find(id);
    if (!n) return;
    const bool known = std::any_of(n->actions.begin(), n->actions.end(),
                                   [&identifier](const NotificationAction& a) { return a.identifier == identifier; });
    if (known && n->busId != 0 && owned_ && bus_.get()) {
        sd_bus_emit_signal(bus_.get(), kPath, kName, "ActionInvoked", "us", n->busId, identifier.c_str());
    }
    discard(id);
}

void Notifications::tick(Clock::time_point now) {
    if (retry_ && now >= *retry_) requestName();
    // One at a time: each may change the list.
    for (;;) {
        const Notification* due = nullptr;
        for (const Notification& n : list_) {
            if (n.deadline && *n.deadline <= now && (!due || *n.deadline < *due->deadline)) due = &n;
        }
        if (!due) break;
        const int id = due->id;
        if (due->transient) discard(id);
        else timeout(id);
        cancelTimeout(id);
    }
    flush();
}

int Notifications::timeoutMs(Clock::time_point now) const {
    std::optional<Clock::time_point> next = retry_;
    for (const Notification& n : list_) {
        if (n.deadline && (!next || *n.deadline < *next)) next = n.deadline;
    }
    if (dirty_) return 0;
    if (!next) return -1;
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(*next - now).count();
    return static_cast<int>(std::clamp<long long>(ms + 1, 0, 60000));
}

}  // namespace codenamemeep
