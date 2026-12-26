#include "services/previews.h"

#include <algorithm>
#include <system_error>

#include "services/http.h"
#include "ui/image.h"

namespace codenamemeep {
namespace fs = std::filesystem;

namespace {

int hexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

}  // namespace

std::string booruPreviewFileName(const std::string& fileUrl) {
    const std::string segment = fileUrl.substr(fileUrl.rfind('/') + 1);
    std::string out;
    for (size_t i = 0; i < segment.size(); ++i) {
        if (segment[i] == '%' && i + 2 < segment.size()) {
            const int hi = hexValue(segment[i + 1]);
            const int lo = hexValue(segment[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>(hi * 16 + lo));
                i += 2;
                continue;
            }
        }
        out.push_back(segment[i]);
    }
    // Never let a name escape the previews directory.
    std::replace(out.begin(), out.end(), '/', '_');
    if (out.empty() || out == "." || out == "..") out = "_" + out;
    return out;
}

std::vector<std::string> previewCurlArgv(const std::string& url, const std::string& referer,
                                         const std::string& userAgent, const std::string& tmp) {
    std::vector<std::string> argv = {
        "curl", "--silent", "--location", "--globoff", "--proto", "=http,https", "--proto-redir", "=http,https",
        "--max-time", "120",
        "--max-filesize", std::to_string(PreviewStore::kMaxFileBytes),
        "--write-out", "%{http_code}", "--output", tmp,
    };
    if (!userAgent.empty()) {
        argv.push_back("--user-agent");
        argv.push_back(userAgent);
    }
    if (!referer.empty()) {
        argv.push_back("--header");
        argv.push_back("Referer: " + referer);
    }
    argv.push_back("--url");
    argv.push_back(tolerantUrl(url));
    return argv;
}

PreviewStore::PreviewStore(fs::path dir) : dir_(std::move(dir)) {}

PreviewStore::~PreviewStore() {
    cancelDownloads();
    dropDecoded();
}

fs::path PreviewStore::tmpPath(const std::string& fileName) const {
    return dir_ / (".part-" + fileName);
}

PreviewStore::State PreviewStore::state(const std::string& fileName) const {
    const auto it = states_.find(fileName);
    return it == states_.end() ? State::Missing : it->second;
}

PreviewStore::State PreviewStore::request(const std::string& fileName, const Source& source) {
    auto it = states_.find(fileName);
    if (it != states_.end() && it->second != State::Missing) return it->second;
    std::error_code ec;
    // `if [ ! -f filePath ]`: an earlier download in this session is reused.
    if (fs::is_regular_file(dir_ / fileName, ec) && fs::file_size(dir_ / fileName, ec) > 0) {
        states_[fileName] = State::Ready;
        return State::Ready;
    }
    if (source.urls.empty()) {
        states_[fileName] = State::Failed;
        return State::Failed;
    }
    Job job;
    job.fileName = fileName;
    job.source = source;
    queue_.push_back(std::move(job));
    states_[fileName] = State::Queued;
    pump();
    return states_[fileName];
}

bool PreviewStore::startJob(Job& job) {
    std::error_code ec;
    fs::create_directories(dir_, ec);
    while (job.urlIndex < job.source.urls.size()) {
        const std::string& url = job.source.urls[job.urlIndex];
        if (!url.empty()) {
            job.process = std::make_unique<StreamProcess>();
            job.output.clear();
            if (job.process->start(previewCurlArgv(url, job.source.referer, job.source.userAgent,
                                                   tmpPath(job.fileName).string()))) {
                states_[job.fileName] = State::Downloading;
                return true;
            }
        }
        ++job.urlIndex;
    }
    return false;
}

void PreviewStore::pump() {
    while (static_cast<int>(active_.size()) < kMaxConcurrent && !queue_.empty()) {
        active_.splice(active_.end(), queue_, queue_.begin());
        Job& job = active_.back();
        if (!startJob(job)) {
            states_[job.fileName] = State::Failed;
            active_.pop_back();
        }
    }
}

void PreviewStore::finishJob(Job& job) {
    std::error_code ec;
    const fs::path tmp = tmpPath(job.fileName);
    const HttpResult result = parseCurlOutput(job.output);
    const bool ok = result.status >= 200 && result.status < 300 && fs::is_regular_file(tmp, ec)
                 && fs::file_size(tmp, ec) > 0;
    if (ok) {
        fs::rename(tmp, dir_ / job.fileName, ec);
        states_[job.fileName] = ec ? State::Failed : State::Ready;
        return;
    }
    fs::remove(tmp, ec);
    ++job.urlIndex;  // StyledImage fallbacks: preview_url, then sample_url
    if (!startJob(job)) states_[job.fileName] = State::Failed;
}

void PreviewStore::cancelDownloads() {
    std::error_code ec;
    for (Job& job : active_) {
        if (job.process) job.process->stop();
        fs::remove(tmpPath(job.fileName), ec);
        states_.erase(job.fileName);
    }
    for (Job& job : queue_) states_.erase(job.fileName);
    active_.clear();
    queue_.clear();
}

void PreviewStore::appendPollFds(std::vector<pollfd>& fds) const {
    polled_ = active_.size();
    for (const Job& job : active_) fds.push_back({job.process ? job.process->fd() : -1, POLLIN, 0});
}

void PreviewStore::dispatch(const std::vector<pollfd>& fds, size_t first) {
    bool changed = false;
    size_t index = first;
    const size_t end = std::min(fds.size(), first + polled_);
    for (auto it = active_.begin(); it != active_.end() && index < end; ++index) {
        Job& job = *it;
        if (!(fds[index].revents & (POLLIN | POLLHUP | POLLERR)) || !job.process) {
            ++it;
            continue;
        }
        if (job.process->readAvailable(job.output)) {
            if (job.output.size() > 64) job.output.erase(0, job.output.size() - 64);  // only the status matters
            ++it;
            continue;
        }
        finishJob(job);
        changed = true;
        if (job.process && job.process->running()) {
            ++it;  // retrying with the next URL
        } else {
            it = active_.erase(it);
        }
    }
    if (changed) {
        pump();
        if (onChanged) onChanged();
    }
}

cairo_surface_t* PreviewStore::bitmap(const std::string& fileName, int w, int h) {
    if (w <= 0 || h <= 0 || state(fileName) != State::Ready) return nullptr;
    const std::string key = fileName + '\n' + std::to_string(w) + 'x' + std::to_string(h);
    for (auto it = decoded_.begin(); it != decoded_.end(); ++it) {
        if (it->key != key) continue;
        it->frame = frame_;
        decoded_.splice(decoded_.begin(), decoded_, it);
        return decoded_.front().surface;
    }
    cairo_surface_t* surface = decodeImageFile((dir_ / fileName).string(), w, h);
    if (!surface) {
        states_[fileName] = State::Failed;  // undecodable: show the placeholder background
        return nullptr;
    }
    Decoded entry;
    entry.key = key;
    entry.surface = surface;
    entry.bytes = static_cast<size_t>(cairo_image_surface_get_stride(surface))
                * static_cast<size_t>(cairo_image_surface_get_height(surface));
    entry.frame = frame_;
    decodedBytes_ += entry.bytes;
    decoded_.push_front(std::move(entry));
    return decoded_.front().surface;
}

void PreviewStore::beginFrame() {
    ++frame_;
}

void PreviewStore::evict(size_t budget) {
    // Bitmaps drawn this frame stay; older ones go, least recent first.
    size_t idle = 0;
    for (const Decoded& d : decoded_) {
        if (d.frame != frame_) idle += d.bytes;
    }
    for (auto it = decoded_.end(); idle > budget && it != decoded_.begin();) {
        --it;
        if (it->frame == frame_) continue;
        idle -= it->bytes;
        decodedBytes_ -= it->bytes;
        cairo_surface_destroy(it->surface);
        it = decoded_.erase(it);
    }
}

void PreviewStore::endFrame() {
    evict(kIdleDecodedBudget);
}

void PreviewStore::dropDecoded() {
    for (Decoded& d : decoded_) cairo_surface_destroy(d.surface);
    decoded_.clear();
    decodedBytes_ = 0;
}

}  // namespace codenamemeep
