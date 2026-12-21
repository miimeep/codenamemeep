// Quickshell.Services.Mpris and MprisController.qml: the media players on the
// session bus and the one the bar shows. Driven by signals only; nothing is
// asked while a track plays (the position is extrapolated, as in Quickshell).
#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "services/dbus.h"

namespace codenamemeep {

enum class PlaybackState { Stopped, Playing, Paused };

struct MprisPlayer {
    using Clock = std::chrono::steady_clock;

    std::string name;   // org.mpris.MediaPlayer2.*
    std::string owner;  // unique name, the sender of its signals
    PlaybackState state = PlaybackState::Stopped;

    // Metadata, each cut to kMaxText.
    std::string title;
    std::string artist;  // xesam:artist joined with ", "
    std::string trackId;
    std::string url;
    std::string artUrl;  // empty if longer than kMaxText (an embedded picture)
    int64_t length = -1;  // microseconds; -1: not given

    std::optional<int64_t> position;  // microseconds, as of positionAt
    Clock::time_point positionAt{};
    double rate = 1;

    bool canControl = false;
    bool playable = false;  // CanPlay and so on, before CanControl
    bool pausable = false;
    bool nextable = false;
    bool previousable = false;
    bool seekable = false;

    bool isPlaying() const { return state == PlaybackState::Playing; }
    bool canPlay() const { return canControl && playable; }
    bool canPause() const { return canControl && pausable; }
    bool canGoNext() const { return canControl && nextable; }
    bool canGoPrevious() const { return canControl && previousable; }
    bool canSeek() const { return canControl && seekable; }
    bool canTogglePlaying() const { return isPlaying() ? canPause() : canPlay(); }

    double positionSeconds(Clock::time_point now) const;
    double lengthSeconds(Clock::time_point now) const;  // the position when unknown
    // position / length: NaN or infinite when there is nothing to show.
    double progress(Clock::time_point now) const;

    static constexpr size_t kMaxText = 1024;
};

// StringUtils.cleanMusicTitle
std::string cleanMusicTitle(std::string title);

// MediaControls.qml's filterDuplicatePlayers: one player per group of the
// same title or, as written there, of positions and lengths within 2 s
// (signed, so an earlier player that is behind counts too). Prefers one with
// a cover.
std::vector<const MprisPlayer*> mergeSamePlayers(const std::vector<const MprisPlayer*>& players,
                                                 MprisPlayer::Clock::time_point now);

class Mpris {
public:
    using Clock = MprisPlayer::Clock;
    static constexpr size_t kMaxPlayers = 32;

    // `changed` runs when something shown may have changed.
    Mpris(SessionBus& bus, std::function<void()> changed);
    ~Mpris();
    Mpris(const Mpris&) = delete;
    Mpris& operator=(const Mpris&) = delete;

    void start();
    // The bus is gone: forget every player.
    void clear();

    const MprisPlayer* active() const;
    // MprisController.players: without the duplicates when `filter` is set
    // (media.filterDuplicatePlayers).
    std::vector<const MprisPlayer*> players(bool filter) const;

    void togglePlaying();
    void previous();
    void next();
    void pauseAll();

    // The same for one player (nothing if it is gone or does not allow it).
    void togglePlaying(const std::string& name);
    void previous(const std::string& name);
    void next(const std::string& name);
    void setPosition(const std::string& name, double seconds);

    void tick(Clock::time_point now);
    int timeoutMs(Clock::time_point now) const;

private:
    struct Player;
    static int onNames(sd_bus_message* m, void* data, sd_bus_error*);
    static int onOwnerChanged(sd_bus_message* m, void* data, sd_bus_error*);
    static int onProperties(sd_bus_message* m, void* data, sd_bus_error*);
    static int onSeeked(sd_bus_message* m, void* data, sd_bus_error*);
    static int onOwner(sd_bus_message* m, void* data, sd_bus_error*);
    static int onAll(sd_bus_message* m, void* data, sd_bus_error*);
    static int onPosition(sd_bus_message* m, void* data, sd_bus_error*);
    static int onMetadata(sd_bus_message* m, void* data, sd_bus_error*);

    void add(const std::string& name, const std::string& owner);
    void remove(const std::string& name);
    void requestAll(Player& player);
    void request(Player& player, const char* property, BusSlot& slot, sd_bus_message_handler_t handler);
    // Reads an a{sv} of Player properties.
    bool apply(Player& player, sd_bus_message* m, bool initial);
    void metadataChanged(Player& player, MprisPlayer&& track, bool initial);
    void stateUpdated(Player& player, PlaybackState state, bool initial);
    void call(const Player& player, const char* method);
    Player* activePlayer() const;
    Player* findReady(const std::string& name) const;
    void toggle(const Player& player);

    SessionBus& bus_;
    std::function<void()> changed_;
    BusSlot names_;
    BusSlot ownerMatch_;
    BusSlot propertiesMatch_;
    BusSlot seekedMatch_;
    std::vector<std::unique_ptr<Player>> players_;
    std::vector<Player*> ready_;  // Mpris.players.values: in the order they answered
    Player* tracked_ = nullptr;   // MprisController.trackedPlayer
};

}  // namespace codenamemeep
