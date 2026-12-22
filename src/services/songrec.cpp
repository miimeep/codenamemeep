#include "services/songrec.h"

#include <optional>
#include <utility>

#include <nlohmann/json.hpp>

namespace codenamemeep {

std::optional<RecognizedTrack> parseRecognition(const std::string& text) {
    const nlohmann::json doc = nlohmann::json::parse(text, nullptr, false);
    if (!doc.is_object()) return std::nullopt;
    const auto track = doc.find("track");
    if (track == doc.end() || !track->is_object()) return std::nullopt;
    const auto field = [&](const char* key) {
        const auto it = track->find(key);
        // String(undefined) in the QML's string properties.
        return it != track->end() && it->is_string() ? it->get<std::string>() : std::string("undefined");
    };
    return RecognizedTrack{field("title"), field("subtitle"), field("url")};
}

void SongRec::toggle(int interval, int timeout) {
    if (notify_) notify_->terminate();  // musicReconizedProc.running = false
    if (recognize_) {
        manuallyStopped_ = true;
        recognize_->terminate();  // the exit still arrives through dispatch()
        return;
    }
    auto proc = std::make_unique<ChildProcess>();
    const std::string script = (scriptDir_ / "musicRecognition/recognize-music.sh").string();
    if (proc->start({script, "-i", std::to_string(interval), "-t", std::to_string(timeout), "-s", "monitor"}, true)) {
        recognize_ = std::move(proc);
        ++generation_;
    }
}

void SongRec::stop() {
    recognize_.reset();
    notify_.reset();
}

void SongRec::appendPollFds(std::vector<pollfd>& fds) const {
    polled_ = 0;
    if (recognize_) {
        recognize_->appendPollFds(fds);
        polled_ |= 1;
    }
    if (notify_) {
        notify_->appendPollFds(fds);
        polled_ |= 2;
    }
}

void SongRec::dispatch(const std::vector<pollfd>& fds, size_t& index) {
    const unsigned polled = std::exchange(polled_, 0);
    if ((polled & 1) && recognize_ && recognize_->dispatch(fds, index)) {
        const int code = recognize_->exitCode();
        const std::string out = recognize_->takeOutput();
        recognize_.reset();
        ++generation_;
        if (manuallyStopped_) {
            manuallyStopped_ = false;
        } else if (auto track = parseRecognition(out)) {
            track_ = *track;
            auto proc = std::make_unique<ChildProcess>();
            if (proc->start({"notify-send", env_.tr("Music Recognized"), track_.title + " - " + track_.subtitle, "-A",
                             "Shazam", "-A", "YouTube", "-a", "Shell"},
                            true)) {
                notify_ = std::move(proc);
            }
        } else {
            env_.spawn({"notify-send", env_.tr("Couldn't recognize music"),
                        env_.tr("Perhaps what you're listening to is too niche"), "-a", "Shell"});
        }
        if (code == 1) {
            env_.spawn({"notify-send", env_.tr("Couldn't recognize music"),
                        env_.tr("Make sure you have songrec installed"), "-a", "Shell"});
        }
    }
    if ((polled & 2) && notify_ && notify_->dispatch(fds, index)) {
        std::string text = notify_->takeOutput();
        notify_.reset();
        while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
        if (text.empty()) return;
        // `this.text == 0`: the first action ("Shazam") answers 0.
        if (text == "0") {
            env_.openUrl(track_.url);
        } else {
            env_.openUrl("https://www.youtube.com/results?search_query=" + track_.title + " - " + track_.subtitle);
        }
    }
}

}  // namespace codenamemeep
