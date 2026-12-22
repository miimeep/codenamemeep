// SongRec.qml: music recognition through the rice's
// scripts/musicRecognition/recognize-music.sh, then a notification with
// Shazam and YouTube actions (notify-send -A, whose answer opens the page).
// Nothing runs until it is toggled; both children are watched by poll().
#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <poll.h>

#include "bar/process.h"

namespace codenamemeep {

struct RecognizedTrack {
    std::string title;
    std::string subtitle;
    std::string url;
};

// handleRecognition's JSON.parse: nullopt when the text has no track.
std::optional<RecognizedTrack> parseRecognition(const std::string& json);

class SongRec {
public:
    struct Env {
        std::function<void(const std::vector<std::string>&)> spawn;
        std::function<void(const std::string&)> openUrl;
        std::function<std::string(const char*)> tr;
    };

    SongRec(std::filesystem::path scriptDir, Env env) : scriptDir_(std::move(scriptDir)), env_(std::move(env)) {}

    bool running() const { return recognize_ != nullptr; }
    // toggleRunning(): `interval` and `timeout` are musicRecognition's.
    void toggle(int interval, int timeout);
    unsigned generation() const { return generation_; }

    void appendPollFds(std::vector<pollfd>& fds) const;
    void dispatch(const std::vector<pollfd>& fds, size_t& index);
    void stop();

private:
    std::filesystem::path scriptDir_;
    Env env_;
    std::unique_ptr<ChildProcess> recognize_;
    std::unique_ptr<ChildProcess> notify_;
    RecognizedTrack track_;
    bool manuallyStopped_ = false;
    unsigned generation_ = 0;
    mutable unsigned polled_ = 0;
};

}  // namespace codenamemeep
