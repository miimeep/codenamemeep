#include "services/mpris.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace codenamemeep {
namespace {

constexpr const char* kPrefix = "org.mpris.MediaPlayer2";
constexpr const char* kPath = "/org/mpris/MediaPlayer2";
constexpr const char* kPlayerInterface = "org.mpris.MediaPlayer2.Player";
constexpr const char* kPropertiesInterface = "org.freedesktop.DBus.Properties";
constexpr auto kLatePosition = std::chrono::milliseconds(100);

std::string bounded(const char* text) {
    std::string out(text ? text : "", text ? strnlen(text, MprisPlayer::kMaxText + 1) : 0);
    if (out.size() > MprisPlayer::kMaxText) {
        size_t end = MprisPlayer::kMaxText;
        while (end > 0 && (static_cast<unsigned char>(out[end]) & 0xC0) == 0x80) --end;  // whole characters
        out.resize(end);
    }
    return out;
}

// A variant's value read as text, number or flag; other types are skipped.
struct Value {
    std::string text;  // lists joined with ", "
    std::optional<double> number;
    std::optional<int64_t> integer;
    bool flag = false;
    bool isText = false;
};

Value readVariant(sd_bus_message* m) {
    Value value;
    char type = 0;
    const char* contents = nullptr;
    if (sd_bus_message_peek_type(m, &type, &contents) <= 0 || type != SD_BUS_TYPE_VARIANT || !contents) return value;
    const std::string signature = contents;
    static const std::string known = "sogbynqiuxtd";
    if (signature != "as" && (signature.size() != 1 || known.find(signature) == std::string::npos)) {
        sd_bus_message_skip(m, "v");
        return value;
    }
    if (sd_bus_message_enter_container(m, SD_BUS_TYPE_VARIANT, signature.c_str()) < 0) return value;
    if (signature == "as") {
        value.isText = true;
        if (sd_bus_message_enter_container(m, SD_BUS_TYPE_ARRAY, "s") >= 0) {
            const char* item = nullptr;
            bool first = true;
            while (sd_bus_message_read_basic(m, 's', &item) > 0) {
                if (value.text.size() < MprisPlayer::kMaxText) value.text += (first ? "" : ", ") + bounded(item);
                first = false;
            }
            value.text = bounded(value.text.c_str());
            sd_bus_message_exit_container(m);
        }
    } else {
        union {
            const char* s;
            int b;
            uint8_t y;
            int16_t n;
            uint16_t q;
            int32_t i;
            uint32_t u;
            int64_t x;
            uint64_t t;
            double d;
        } v{};
        const char basic = signature[0];
        if (sd_bus_message_read_basic(m, basic, &v) > 0) {
            switch (basic) {
                case 's': case 'o': case 'g':
                    value.text = bounded(v.s);
                    value.isText = true;
                    break;
                case 'b': value.flag = v.b != 0; break;
                case 'y': value.integer = v.y; break;
                case 'n': value.integer = v.n; break;
                case 'q': value.integer = v.q; break;
                case 'i': value.integer = v.i; break;
                case 'u': value.integer = v.u; break;
                case 'x': value.integer = v.x; break;
                case 't': value.integer = static_cast<int64_t>(v.t); break;
                case 'd': value.number = v.d; break;
                default: break;
            }
        }
        if (value.integer) value.number = static_cast<double>(*value.integer);
        else if (value.number && std::abs(*value.number) < 9e18) value.integer = std::llround(*value.number);
    }
    sd_bus_message_exit_container(m);
    return value;
}

// Calls `entry(key)` for each a{sv} entry; it must consume the variant.
template <typename F>
bool readDict(sd_bus_message* m, F&& entry) {
    if (sd_bus_message_enter_container(m, SD_BUS_TYPE_ARRAY, "{sv}") < 0) return false;
    while (sd_bus_message_enter_container(m, SD_BUS_TYPE_DICT_ENTRY, "sv") > 0) {
        const char* key = nullptr;
        if (sd_bus_message_read_basic(m, 's', &key) < 0) return false;
        entry(std::string(key));
        if (sd_bus_message_exit_container(m) < 0) return false;
    }
    return sd_bus_message_exit_container(m) >= 0;
}

// The track fields of a Metadata variant (a{sv} inside).
MprisPlayer readMetadata(sd_bus_message* m) {
    MprisPlayer track;
    char type = 0;
    const char* contents = nullptr;
    if (sd_bus_message_peek_type(m, &type, &contents) <= 0 || !contents || std::strcmp(contents, "a{sv}") != 0) {
        sd_bus_message_skip(m, "v");
        return track;
    }
    if (sd_bus_message_enter_container(m, SD_BUS_TYPE_VARIANT, "a{sv}") < 0) return track;
    readDict(m, [&](const std::string& key) {
        std::string* text = key == "xesam:title"     ? &track.title
                            : key == "xesam:artist"  ? &track.artist
                            : key == "mpris:trackid" ? &track.trackId
                            : key == "xesam:url"     ? &track.url
                                                     : nullptr;
        if (text) {
            *text = readVariant(m).text;
        } else if (key == "mpris:artUrl") {
            track.artUrl = readVariant(m).text;
            if (track.artUrl.size() + 4 > MprisPlayer::kMaxText) track.artUrl.clear();  // cut: useless
        } else if (key == "mpris:length") {
            const Value value = readVariant(m);
            if (value.integer) track.length = *value.integer;
            else if (value.isText) track.length = std::strtoll(value.text.c_str(), nullptr, 10);
        } else {
            sd_bus_message_skip(m, "v");
        }
    });
    sd_bus_message_exit_container(m);
    return track;
}

bool startsWith(const std::string& text, const char* prefix) {
    return text.starts_with(std::string(kPrefix) + prefix);
}

// `^ *OPEN[^CLOSE]*CLOSE *` -> replacement
void stripLeading(std::string& title, const std::string& open, const std::string& close, bool ascii) {
    const size_t start = title.find_first_not_of(' ');
    if (start == std::string::npos || title.compare(start, open.size(), open) != 0) return;
    size_t end = title.find(close, start + open.size());
    if (end == std::string::npos) return;
    end += close.size();
    if (ascii) {  // the trailing spaces too, leaving one
        end = std::min(title.find_first_not_of(' ', end), title.size());
        title.replace(0, end, " ");
    } else {
        title.erase(0, end);
    }
}

// String.prototype.trim
std::string trimmed(const std::string& text) {
    static const std::vector<std::string> spaces = {
        " ", "\t", "\n", "\v", "\f", "\r", "\u00a0", "\u1680", "\u2000", "\u2001", "\u2002", "\u2003", "\u2004",
        "\u2005", "\u2006", "\u2007", "\u2008", "\u2009", "\u200a", "\u2028", "\u2029", "\u202f", "\u205f", "\u3000",
        "\ufeff"};
    size_t from = 0;
    size_t to = text.size();
    for (bool again = true; again;) {
        again = false;
        for (const auto& s : spaces) {
            if (to - from >= s.size() && text.compare(from, s.size(), s) == 0) from += s.size(), again = true;
            if (to - from >= s.size() && text.compare(to - s.size(), s.size(), s) == 0) to -= s.size(), again = true;
        }
    }
    return text.substr(from, to - from);
}

}  // namespace

std::string cleanMusicTitle(std::string title) {
    stripLeading(title, "(", ")", true);
    stripLeading(title, "[", "]", true);
    stripLeading(title, "{", "}", true);
    stripLeading(title, "【", "】", false);
    stripLeading(title, "《", "》", false);
    stripLeading(title, "「", "」", false);
    stripLeading(title, "『", "』", false);
    return trimmed(title);
}

std::vector<const MprisPlayer*> mergeSamePlayers(const std::vector<const MprisPlayer*>& players,
                                                 MprisPlayer::Clock::time_point now) {
    std::vector<const MprisPlayer*> out;
    std::vector<bool> used(players.size());
    for (size_t i = 0; i < players.size(); ++i) {
        if (used[i]) continue;
        const MprisPlayer& first = *players[i];
        const MprisPlayer* chosen = first.artUrl.empty() ? nullptr : &first;
        for (size_t j = i + 1; j < players.size(); ++j) {
            const MprisPlayer& other = *players[j];
            const bool title = !first.title.empty() && !other.title.empty()
                            && (first.title.find(other.title) != std::string::npos
                                || other.title.find(first.title) != std::string::npos);
            if (!title && !(first.positionSeconds(now) - other.positionSeconds(now) <= 2
                            && first.lengthSeconds(now) - other.lengthSeconds(now) <= 2)) {
                continue;
            }
            used[j] = true;
            if (!chosen && !other.artUrl.empty()) chosen = &other;
        }
        out.push_back(chosen ? chosen : &first);
    }
    return out;
}

// ---------------------------------------------------------------- player

double MprisPlayer::positionSeconds(Clock::time_point now) const {
    if (!position || state == PlaybackState::Stopped) return 0;
    double ms = static_cast<double>(*position / 1000);
    if (state == PlaybackState::Playing) {
        const auto since = std::chrono::duration_cast<std::chrono::milliseconds>(now - positionAt).count();
        ms += std::trunc(static_cast<double>(since) * std::trunc(rate * 1000) / 1000);
    }
    return ms / 1000;
}

double MprisPlayer::lengthSeconds(Clock::time_point now) const {
    if (length == -1) return positionSeconds(now);
    return static_cast<double>(length / 1000) / 1000;
}

double MprisPlayer::progress(Clock::time_point now) const {
    return positionSeconds(now) / lengthSeconds(now);
}

struct Mpris::Player : MprisPlayer {
    Mpris* mpris = nullptr;
    bool ready = false;
    bool trackChangedBeforeState = false;
    std::optional<Clock::time_point> positionDue;
    BusSlot ownerCall;
    BusSlot allCall;
    BusSlot positionCall;
    BusSlot metadataCall;
};

// ---------------------------------------------------------------- service

Mpris::Mpris(SessionBus& bus, std::function<void()> changed) : bus_(bus), changed_(std::move(changed)) {}

Mpris::~Mpris() = default;

void Mpris::start() {
    sd_bus* bus = bus_.get();
    if (!bus || ownerMatch_) return;
    const std::string owners = std::string("type='signal',sender='org.freedesktop.DBus',path='/org/freedesktop/DBus',"
                                           "interface='org.freedesktop.DBus',member='NameOwnerChanged',"
                                           "arg0namespace='") + kPrefix + "'";
    const std::string properties = std::string("type='signal',path='") + kPath + "',interface='" + kPropertiesInterface
                                 + "',member='PropertiesChanged',arg0='" + kPlayerInterface + "'";
    const std::string seeked =
        std::string("type='signal',path='") + kPath + "',interface='" + kPlayerInterface + "',member='Seeked'";
    // Matches first: whatever changes after a reply below is then seen.
    sd_bus_add_match_async(bus, ownerMatch_.out(), owners.c_str(), onOwnerChanged, nullptr, this);
    sd_bus_add_match_async(bus, propertiesMatch_.out(), properties.c_str(), onProperties, nullptr, this);
    sd_bus_add_match_async(bus, seekedMatch_.out(), seeked.c_str(), onSeeked, nullptr, this);
    sd_bus_call_method_async(bus, names_.out(), "org.freedesktop.DBus", "/org/freedesktop/DBus",
                             "org.freedesktop.DBus", "ListNames", onNames, this, nullptr);
}

void Mpris::clear() {
    names_.reset();
    ownerMatch_.reset();
    propertiesMatch_.reset();
    seekedMatch_.reset();
    tracked_ = nullptr;
    ready_.clear();
    players_.clear();
    changed_();
}

int Mpris::onNames(sd_bus_message* m, void* data, sd_bus_error*) {
    auto& self = *static_cast<Mpris*>(data);
    if (sd_bus_message_is_method_error(m, nullptr)) return 0;
    if (sd_bus_message_enter_container(m, SD_BUS_TYPE_ARRAY, "s") < 0) return 0;
    const char* name = nullptr;
    while (sd_bus_message_read_basic(m, 's', &name) > 0) {
        if (std::strncmp(name, kPrefix, std::strlen(kPrefix)) == 0) self.add(name, {});
    }
    return 0;
}

int Mpris::onOwnerChanged(sd_bus_message* m, void* data, sd_bus_error*) {
    auto& self = *static_cast<Mpris*>(data);
    const char* name = nullptr;
    const char* before = nullptr;
    const char* after = nullptr;
    if (sd_bus_message_read(m, "sss", &name, &before, &after) < 0) return 0;
    if (!*after) {
        self.remove(name);
        return 0;
    }
    for (auto& player : self.players_) {
        if (player->name != name) continue;
        player->owner = after;  // another process took the name over
        self.requestAll(*player);
        return 0;
    }
    self.add(name, after);
    return 0;
}

void Mpris::add(const std::string& name, const std::string& owner) {
    if (players_.size() >= kMaxPlayers) return;
    if (std::any_of(players_.begin(), players_.end(), [&](const auto& p) { return p->name == name; })) return;
    auto player = std::make_unique<Player>();
    player->mpris = this;
    player->name = name;
    player->owner = owner;
    if (owner.empty()) {  // asked before GetAll, so it is known before any signal that matters
        sd_bus_call_method_async(bus_.get(), player->ownerCall.out(), "org.freedesktop.DBus", "/org/freedesktop/DBus",
                                 "org.freedesktop.DBus", "GetNameOwner", onOwner, player.get(), "s", name.c_str());
    }
    requestAll(*player);
    players_.push_back(std::move(player));
}

void Mpris::remove(const std::string& name) {
    const auto it = std::find_if(players_.begin(), players_.end(), [&](const auto& p) { return p->name == name; });
    if (it == players_.end()) return;
    Player* player = it->get();
    const bool wasReady = std::erase(ready_, player) > 0;
    if (tracked_ == player) tracked_ = nullptr;
    players_.erase(it);
    if (!wasReady) return;
    if (!tracked_ && !ready_.empty()) tracked_ = ready_.front();
    changed_();
}

int Mpris::onOwner(sd_bus_message* m, void* data, sd_bus_error*) {
    auto& player = *static_cast<Player*>(data);
    const char* owner = nullptr;
    if (!sd_bus_message_is_method_error(m, nullptr) && sd_bus_message_read(m, "s", &owner) >= 0) player.owner = owner;
    return 0;
}

namespace {

// Never starts an activatable name (playerctld) just by asking.
int callPlayer(sd_bus* bus, sd_bus_slot** slot, const std::string& name, const char* interface, const char* method,
               sd_bus_message_handler_t handler, void* data, const char* first, const char* second) {
    sd_bus_message* m = nullptr;
    int r = sd_bus_message_new_method_call(bus, &m, name.c_str(), kPath, interface, method);
    if (r >= 0) r = sd_bus_message_set_auto_start(m, 0);
    if (r >= 0 && first) r = sd_bus_message_append_basic(m, 's', first);
    if (r >= 0 && second) r = sd_bus_message_append_basic(m, 's', second);
    if (r >= 0) {
        if (handler) {
            r = sd_bus_call_async(bus, slot, m, handler, data, 0);
        } else {
            sd_bus_message_set_expect_reply(m, 0);
            r = sd_bus_send(bus, m, nullptr);
        }
    }
    sd_bus_message_unref(m);
    return r;
}

}  // namespace

void Mpris::requestAll(Player& player) {
    callPlayer(bus_.get(), player.allCall.out(), player.name, kPropertiesInterface, "GetAll", onAll, &player,
               kPlayerInterface, nullptr);
}

void Mpris::request(Player& player, const char* property, BusSlot& slot, sd_bus_message_handler_t handler) {
    callPlayer(bus_.get(), slot.out(), player.name, kPropertiesInterface, "Get", handler, &player, kPlayerInterface,
               property);
}

int Mpris::onAll(sd_bus_message* m, void* data, sd_bus_error*) {
    auto& player = *static_cast<Player*>(data);
    Mpris& self = *player.mpris;
    if (sd_bus_message_is_method_error(m, nullptr) || !self.apply(player, m, true)) return 0;
    if (!player.ready) {
        player.ready = true;
        self.ready_.push_back(&player);
        if (!self.tracked_ || player.isPlaying()) self.tracked_ = &player;
    }
    self.changed_();
    return 0;
}

int Mpris::onProperties(sd_bus_message* m, void* data, sd_bus_error*) {
    auto& self = *static_cast<Mpris*>(data);
    const char* sender = sd_bus_message_get_sender(m);
    bool any = false;
    for (auto& player : self.players_) {
        if (!sender || player->owner != sender) continue;
        // One process can own several names: read the message again for each.
        sd_bus_message_rewind(m, 1);
        if (sd_bus_message_skip(m, "s") < 0) return 0;
        if (!self.apply(*player, m, false)) continue;
        any = any || player->ready;
        // Values that changed without being sent.
        if (sd_bus_message_enter_container(m, SD_BUS_TYPE_ARRAY, "s") < 0) continue;
        const char* name = nullptr;
        if (sd_bus_message_read_basic(m, 's', &name) > 0) self.requestAll(*player);
    }
    if (any) self.changed_();
    return 0;
}

int Mpris::onSeeked(sd_bus_message* m, void* data, sd_bus_error*) {
    auto& self = *static_cast<Mpris*>(data);
    const char* sender = sd_bus_message_get_sender(m);
    int64_t position = 0;
    if (!sender || sd_bus_message_read(m, "x", &position) < 0) return 0;
    for (auto& player : self.players_) {
        if (player->owner != sender) continue;
        player->position = position;
        player->positionAt = Clock::now();
        if (player->ready) self.changed_();
    }
    return 0;
}

int Mpris::onPosition(sd_bus_message* m, void* data, sd_bus_error*) {
    auto& player = *static_cast<Player*>(data);
    if (sd_bus_message_is_method_error(m, nullptr)) return 0;
    if (const Value value = readVariant(m); value.integer) {
        player.position = value.integer;
        player.positionAt = Clock::now();
        if (player.ready) player.mpris->changed_();
    }
    return 0;
}

int Mpris::onMetadata(sd_bus_message* m, void* data, sd_bus_error*) {
    auto& player = *static_cast<Player*>(data);
    if (sd_bus_message_is_method_error(m, nullptr)) return 0;
    player.mpris->metadataChanged(player, readMetadata(m), false);
    if (player.ready) player.mpris->changed_();
    return 0;
}

bool Mpris::apply(Player& player, sd_bus_message* m, bool initial) {
    std::optional<MprisPlayer> track;
    std::optional<PlaybackState> state;
    const bool ok = readDict(m, [&](const std::string& key) {
        if (key == "Metadata") {
            track = readMetadata(m);
            return;
        }
        const Value value = readVariant(m);
        if (key == "PlaybackStatus") {
            if (value.text == "Playing") state = PlaybackState::Playing;
            else if (value.text == "Paused") state = PlaybackState::Paused;
            else if (value.text == "Stopped") state = PlaybackState::Stopped;
        } else if (key == "Position" && value.integer) {
            player.position = value.integer;
            player.positionAt = Clock::now();
        } else if (key == "Rate" && value.number) {
            player.rate = *value.number;
        } else if (key == "CanControl") {
            player.canControl = value.flag;
        } else if (key == "CanPlay") {
            player.playable = value.flag;
        } else if (key == "CanPause") {
            player.pausable = value.flag;
        } else if (key == "CanGoNext") {
            player.nextable = value.flag;
        } else if (key == "CanGoPrevious") {
            player.previousable = value.flag;
        } else if (key == "CanSeek") {
            player.seekable = value.flag;
        }
    });
    if (!ok) return false;
    if (track) metadataChanged(player, std::move(*track), initial);
    if (state) stateUpdated(player, *state, initial);
    return true;
}

void Mpris::metadataChanged(Player& player, MprisPlayer&& track, bool initial) {
    // Players without a track id, or with one that never changes.
    const bool changed = track.trackId != player.trackId || (!track.url.empty() && track.url != player.url)
                      || (!track.title.empty() && track.title != player.title);
    player.title = std::move(track.title);
    player.artist = std::move(track.artist);
    player.trackId = std::move(track.trackId);
    player.url = std::move(track.url);
    player.artUrl = std::move(track.artUrl);
    player.length = track.length;
    if (!changed || initial) return;  // GetAll brought the position along
    player.trackChangedBeforeState = true;
    request(player, "Position", player.positionCall, onPosition);
}

void Mpris::stateUpdated(Player& player, PlaybackState state, bool initial) {
    const bool changed = state != player.state;
    player.state = state;
    if (changed && player.ready) tracked_ = &player;  // onPlaybackStateChanged
    // Players that settle their position only after the state (YouTube).
    player.positionDue = Clock::now() + kLatePosition;
    if (initial) return;
    request(player, "Position", player.positionCall, onPosition);
    // Players that complete the metadata only once a track starts (Jellyfin).
    if (player.trackChangedBeforeState) {
        player.trackChangedBeforeState = false;
        request(player, "Metadata", player.metadataCall, onMetadata);
    }
}

Mpris::Player* Mpris::activePlayer() const {
    return tracked_ ? tracked_ : ready_.empty() ? nullptr : ready_.front();
}

const MprisPlayer* Mpris::active() const {
    return activePlayer();
}

std::vector<const MprisPlayer*> Mpris::players(bool filter) const {
    const bool plasma = std::any_of(ready_.begin(), ready_.end(),
                                    [](const Player* p) { return startsWith(p->name, ".plasma-browser-integration"); });
    std::vector<const MprisPlayer*> out;
    for (const Player* p : ready_) {
        if (filter) {  // isRealPlayer
            if (plasma && (startsWith(p->name, ".firefox") || startsWith(p->name, ".chromium"))) continue;
            if (startsWith(p->name, ".playerctld")) continue;
            if (p->name.ends_with(".mpd") && !p->name.ends_with("MediaPlayer2.mpd")) continue;
        }
        out.push_back(p);
    }
    return out;
}

void Mpris::call(const Player& player, const char* method) {
    callPlayer(bus_.get(), nullptr, player.name, kPlayerInterface, method, nullptr, nullptr, nullptr, nullptr);
}

void Mpris::togglePlaying() {
    if (const Player* player = activePlayer()) toggle(*player);
}

void Mpris::toggle(const Player& player) {
    if (player.canTogglePlaying()) call(player, player.isPlaying() ? "Pause" : "Play");
}

Mpris::Player* Mpris::findReady(const std::string& name) const {
    const auto it = std::find_if(ready_.begin(), ready_.end(), [&](const Player* p) { return p->name == name; });
    return it == ready_.end() ? nullptr : *it;
}

void Mpris::togglePlaying(const std::string& name) {
    if (const Player* player = findReady(name)) toggle(*player);
}

void Mpris::previous(const std::string& name) {
    if (const Player* player = findReady(name); player && player->canGoPrevious()) call(*player, "Previous");
}

void Mpris::next(const std::string& name) {
    if (const Player* player = findReady(name); player && player->canGoNext()) call(*player, "Next");
}

void Mpris::setPosition(const std::string& name, double seconds) {
    Player* player = findReady(name);
    if (!player || !player->canSeek() || !player->position || !std::isfinite(seconds)) return;
    const auto now = Clock::now();
    const int64_t target = static_cast<int64_t>(std::clamp(seconds, 0.0, 1e9) * 1000) * 1000;
    sd_bus_message* m = nullptr;
    const bool absolute = sd_bus_object_path_is_valid(player->trackId.c_str()) > 0;
    if (sd_bus_message_new_method_call(bus_.get(), &m, player->name.c_str(), kPath, kPlayerInterface,
                                       absolute ? "SetPosition" : "Seek") < 0) {
        return;
    }
    sd_bus_message_set_auto_start(m, 0);
    sd_bus_message_set_expect_reply(m, 0);
    const int64_t offset = target - static_cast<int64_t>(player->positionSeconds(now) * 1e6);
    const int r = absolute ? sd_bus_message_append(m, "ox", player->trackId.c_str(), target)
                           : sd_bus_message_append(m, "x", offset);
    if (r >= 0) sd_bus_send(bus_.get(), m, nullptr);
    sd_bus_message_unref(m);
    player->position = target;
    player->positionAt = now;
    changed_();
}

void Mpris::previous() {
    if (const Player* player = activePlayer(); player && player->canGoPrevious()) call(*player, "Previous");
}

void Mpris::next() {
    if (const Player* player = activePlayer(); player && player->canGoNext()) call(*player, "Next");
}

void Mpris::pauseAll() {
    for (const Player* player : ready_) {
        if (player->canPause() && player->state != PlaybackState::Paused) call(*player, "Pause");
    }
}

void Mpris::tick(Clock::time_point now) {
    for (auto& player : players_) {
        if (!player->positionDue || now < *player->positionDue) continue;
        player->positionDue.reset();
        request(*player, "Position", player->positionCall, onPosition);
    }
}

int Mpris::timeoutMs(Clock::time_point now) const {
    int timeout = -1;
    for (const auto& player : players_) {
        if (!player->positionDue) continue;
        const auto left = std::chrono::ceil<std::chrono::milliseconds>(*player->positionDue - now).count();
        const int ms = static_cast<int>(std::max<long long>(0, left));
        if (timeout < 0 || ms < timeout) timeout = ms;
    }
    return timeout;
}

}  // namespace codenamemeep
