#include "services/dbusmenu.h"

#include <algorithm>
#include <cstring>
#include <cstdlib>
#include <ctime>

namespace codenamemeep {

namespace {

constexpr const char* kMenuInterface = "com.canonical.dbusmenu";

std::string cut(const char* text) {
    std::string s = text ? text : "";
    if (s.size() > DbusMenu::kMaxText) s.resize(DbusMenu::kMaxText);
    return s;
}

// One a{sv} entry's value into `e` (the message at the variant).
void readProperty(sd_bus_message* m, const std::string& key, DbusMenuEntry& e) {
    const char* contents = nullptr;
    if (sd_bus_message_peek_type(m, nullptr, &contents) < 0 || !contents) {
        sd_bus_message_skip(m, "v");
        return;
    }
    const std::string type = contents;
    const auto str = [&](std::string& out) {
        const char* s = nullptr;
        if (sd_bus_message_read(m, "v", "s", &s) >= 0) out = cut(s);
    };
    const auto boolean = [&](bool& out) {
        int b = 0;
        if (sd_bus_message_read(m, "v", "b", &b) >= 0) out = b != 0;
    };
    if (key == "label" && type == "s") {
        std::string raw;
        str(raw);
        e.text = dbusMenuLabel(raw);
    } else if (key == "type" && type == "s") {
        std::string t;
        str(t);
        e.separator = t == "separator";
    } else if (key == "enabled" && type == "b") {
        boolean(e.enabled);
    } else if (key == "visible" && type == "b") {
        boolean(e.visible);
    } else if (key == "icon-name" && type == "s") {
        str(e.iconName);
    } else if (key == "icon-data" && type == "ay") {
        const void* data = nullptr;
        size_t size = 0;
        if (sd_bus_message_enter_container(m, 'v', "ay") >= 0) {
            if (sd_bus_message_read_array(m, 'y', &data, &size) >= 0 && size <= DbusMenu::kMaxIconData) {
                e.iconData.assign(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);
            }
            sd_bus_message_exit_container(m);
        }
    } else if (key == "toggle-type" && type == "s") {
        std::string t;
        str(t);
        e.toggle = t == "checkmark" ? MenuToggle::CheckBox : t == "radio" ? MenuToggle::RadioButton : MenuToggle::None;
    } else if (key == "toggle-state" && type == "i") {
        int32_t v = -1;
        if (sd_bus_message_read(m, "v", "i", &v) >= 0) e.toggleState = v;
    } else if (key == "children-display" && type == "s") {
        std::string t;
        str(t);
        e.submenu = t == "submenu";
    } else {
        sd_bus_message_skip(m, "v");
    }
}

// a{sv}, the message at the array.
bool readProperties(sd_bus_message* m, DbusMenuEntry& e) {
    if (sd_bus_message_enter_container(m, 'a', "{sv}") < 0) return false;
    while (sd_bus_message_enter_container(m, 'e', "sv") > 0) {
        const char* key = nullptr;
        if (sd_bus_message_read(m, "s", &key) >= 0 && key) readProperty(m, key, e);
        sd_bus_message_exit_container(m);
    }
    sd_bus_message_exit_container(m);
    return true;
}

// The property's default (ItemsPropertiesUpdated's removed list).
void resetProperty(DbusMenuEntry& e, const std::string& key) {
    const DbusMenuEntry defaults;
    if (key == "label") e.text.clear();
    else if (key == "type") e.separator = false;
    else if (key == "enabled") e.enabled = true;
    else if (key == "visible") e.visible = true;
    else if (key == "icon-name") e.iconName.clear();
    else if (key == "icon-data") e.iconData.clear();
    else if (key == "toggle-type") e.toggle = MenuToggle::None;
    else if (key == "toggle-state") e.toggleState = defaults.toggleState;
    else if (key == "children-display") e.submenu = false;
}

DbusMenuEntry* findMutable(DbusMenuEntry& root, int32_t id) {
    if (root.id == id) return &root;
    for (DbusMenuEntry& child : root.children) {
        if (DbusMenuEntry* found = findMutable(child, id)) return found;
    }
    return nullptr;
}

// (ia{sv}av), the message inside the struct.
bool readNode(sd_bus_message* m, DbusMenuEntry& e, int depth, size_t& count) {
    if (sd_bus_message_read(m, "i", &e.id) < 0) return false;
    if (!readProperties(m, e)) return false;
    if (sd_bus_message_enter_container(m, 'a', "v") < 0) return false;
    while (sd_bus_message_enter_container(m, 'v', "(ia{sv}av)") > 0) {
        if (sd_bus_message_enter_container(m, 'r', "ia{sv}av") > 0) {
            if (depth < DbusMenu::kMaxDepth && count < DbusMenu::kMaxEntries) {
                ++count;
                DbusMenuEntry child;
                if (readNode(m, child, depth + 1, count)) e.children.push_back(std::move(child));
            } else {
                sd_bus_message_skip(m, "ia{sv}av");
            }
            sd_bus_message_exit_container(m);
        }
        sd_bus_message_exit_container(m);
    }
    sd_bus_message_exit_container(m);
    return true;
}

}  // namespace

std::string dbusMenuLabel(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] != '_') {
            out += raw[i];
        } else if (i + 1 < raw.size() && raw[i + 1] == '_') {
            out += '_';
            ++i;
        }
    }
    return out;
}

const DbusMenuEntry* findMenuEntry(const DbusMenuEntry& root, int32_t id) {
    return findMutable(const_cast<DbusMenuEntry&>(root), id);
}

bool DbusMenu::readLayout(sd_bus_message* m, DbusMenuEntry& out) {
    if (sd_bus_message_enter_container(m, 'r', "ia{sv}av") < 0) return false;
    size_t count = 0;
    DbusMenuEntry root;
    const bool ok = readNode(m, root, 0, count);
    sd_bus_message_exit_container(m);
    if (ok) out = std::move(root);
    return ok;
}

DbusMenu::DbusMenu(SessionBus& bus, std::string destination, std::string path, std::function<void()> changed)
    : bus_(bus), destination_(std::move(destination)), path_(std::move(path)), changed_(std::move(changed)) {}

DbusMenu::~DbusMenu() {
    // The stack pops first, then the menu itself goes.
    for (auto it = openSubmenus_.rbegin(); it != openSubmenus_.rend(); ++it) event(*it, "closed");
    if (openedSent_) event(0, "closed");
}

void DbusMenu::open() {
    sd_bus* bus = bus_.get();
    if (!bus) return;
    const std::string signal = "type='signal',sender='" + destination_ + "',path='" + path_ + "',interface='"
                               + kMenuInterface + "',member=";
    sd_bus_add_match_async(bus, layoutUpdatedMatch_.out(), (signal + "'LayoutUpdated'").c_str(),
                           &DbusMenu::onLayoutUpdated, nullptr, this);
    sd_bus_add_match_async(bus, propertiesMatch_.out(), (signal + "'ItemsPropertiesUpdated'").c_str(),
                           &DbusMenu::onPropertiesUpdated, nullptr, this);
    // AboutToShow first; the layout is asked for once it has answered (or failed).
    if (sd_bus_call_method_async(bus, aboutToShowCall_.out(), destination_.c_str(), path_.c_str(), kMenuInterface,
                                 "AboutToShow", &DbusMenu::onAboutToShow, this, "i", 0)
        < 0) {
        fetchLayout();
    }
}

void DbusMenu::fetchLayout() {
    sd_bus* bus = bus_.get();
    if (!bus) return;
    sd_bus_message* call = nullptr;
    if (sd_bus_message_new_method_call(bus, &call, destination_.c_str(), path_.c_str(), kMenuInterface, "GetLayout") < 0) {
        return;
    }
    sd_bus_message_append(call, "ii", 0, -1);
    sd_bus_message_append_strv(call, nullptr);  // every property
    sd_bus_call_async(bus, layoutCall_.out(), call, &DbusMenu::onLayout, this, 0);
    sd_bus_message_unref(call);
}

int DbusMenu::onAboutToShow(sd_bus_message*, void* data, sd_bus_error*) {
    auto* self = static_cast<DbusMenu*>(data);
    self->aboutToShowCall_.reset();
    self->fetchLayout();
    return 0;
}

int DbusMenu::onLayout(sd_bus_message* m, void* data, sd_bus_error*) {
    auto* self = static_cast<DbusMenu*>(data);
    self->layoutCall_.reset();
    if (sd_bus_message_is_method_error(m, nullptr)) return 0;
    uint32_t revision = 0;
    DbusMenuEntry root;
    if (sd_bus_message_read(m, "u", &revision) < 0 || !readLayout(m, root)) return 0;
    self->root_ = std::move(root);
    self->loaded_ = true;
    if (!self->openedSent_) {
        self->openedSent_ = true;
        self->event(0, "opened");
    }
    if (self->changed_) self->changed_();
    return 0;
}

int DbusMenu::onLayoutUpdated(sd_bus_message*, void* data, sd_bus_error*) {
    auto* self = static_cast<DbusMenu*>(data);
    if (!self->layoutCall_) self->fetchLayout();
    return 0;
}

int DbusMenu::onPropertiesUpdated(sd_bus_message* m, void* data, sd_bus_error*) {
    auto* self = static_cast<DbusMenu*>(data);
    bool any = false;
    // a(ia{sv}): updated
    if (sd_bus_message_enter_container(m, 'a', "(ia{sv})") >= 0) {
        while (sd_bus_message_enter_container(m, 'r', "ia{sv}") > 0) {
            int32_t id = 0;
            if (sd_bus_message_read(m, "i", &id) >= 0) {
                if (DbusMenuEntry* e = findMutable(self->root_, id)) {
                    readProperties(m, *e);
                    any = true;
                } else {
                    sd_bus_message_skip(m, "a{sv}");
                }
            }
            sd_bus_message_exit_container(m);
        }
        sd_bus_message_exit_container(m);
    }
    // a(ias): removed
    if (sd_bus_message_enter_container(m, 'a', "(ias)") >= 0) {
        while (sd_bus_message_enter_container(m, 'r', "ias") > 0) {
            int32_t id = 0;
            char** names = nullptr;
            if (sd_bus_message_read(m, "i", &id) >= 0 && sd_bus_message_read_strv(m, &names) >= 0 && names) {
                if (DbusMenuEntry* e = findMutable(self->root_, id)) {
                    for (char** n = names; *n; ++n) resetProperty(*e, *n);
                    any = true;
                }
            }
            if (names) {
                for (char** n = names; *n; ++n) free(*n);
                free(names);
            }
            sd_bus_message_exit_container(m);
        }
        sd_bus_message_exit_container(m);
    }
    if (any && self->changed_) self->changed_();
    return 0;
}

void DbusMenu::event(int32_t id, const char* name) {
    sd_bus* bus = bus_.get();
    if (!bus) return;
    // No reply wanted: no slot, no handler.
    sd_bus_call_method_async(bus, nullptr, destination_.c_str(), path_.c_str(), kMenuInterface, "Event", nullptr,
                             nullptr, "isvu", id, name, "i", 0, static_cast<uint32_t>(std::time(nullptr)));
}

void DbusMenu::submenuOpened(int32_t id) {
    openSubmenus_.push_back(id);
    event(id, "opened");
}

void DbusMenu::submenuClosed(int32_t id) {
    auto it = std::find(openSubmenus_.begin(), openSubmenus_.end(), id);
    if (it == openSubmenus_.end()) return;
    openSubmenus_.erase(it);
    event(id, "closed");
}

void DbusMenu::triggered(int32_t id) {
    event(id, "clicked");
}

}  // namespace codenamemeep
