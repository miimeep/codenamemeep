#include "overview/clipthumbs.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <regex>
#include <utility>

#include "ui/image.h"
#include "ui/paint.h"

namespace codenamemeep {

std::string ClipImage::label() const {
    std::string upper = format;
    for (char& c : upper) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return upper + " \xC2\xB7 " + std::to_string(width) + "\xC3\x97" + std::to_string(height) + " \xC2\xB7 " + size;
}

void ClipImage::fit(double maxW, double maxH, double& outW, double& outH) const {
    const double scale = std::min({1.0, maxW / std::max(1, width), maxH / std::max(1, height)});
    outW = std::max(1.0, std::round(width * scale));
    outH = std::max(1.0, std::round(height * scale));
}

bool parseClipImage(const std::string& entry, ClipImage& out) {
    static const std::regex re(R"(^(\d+)\t\[\[ binary data (\d+(?:\.\d+)? \w+) (\w+) (\d{1,5})x(\d{1,5}) \]\]$)");
    std::smatch m;
    if (entry.size() > 160 || !std::regex_match(entry, m, re)) return false;
    out = {m[1].str(), m[2].str(), m[3].str(), std::stoi(m[4].str()), std::stoi(m[5].str())};
    return out.width > 0 && out.height > 0;
}

void drawThumbnail(cairo_t* cr, cairo_surface_t* picture, const Rect& box, double radius) {
    const double w = cairo_image_surface_get_width(picture);
    const double h = cairo_image_surface_get_height(picture);
    if (w <= 0 || h <= 0 || box.w <= 0 || box.h <= 0) return;
    cairo_save(cr);
    cairo_new_path(cr);
    roundedRect(cr, box, radius);
    cairo_clip(cr);
    cairo_translate(cr, box.x, box.y);
    cairo_scale(cr, box.w / w, box.h / h);
    cairo_set_source_surface(cr, picture, 0, 0);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BILINEAR);
    cairo_pattern_set_extend(cairo_get_source(cr), CAIRO_EXTEND_PAD);
    cairo_paint(cr);
    cairo_restore(cr);
}

ClipThumbnails::~ClipThumbnails() {
    jobs_.clear();  // ChildProcess ends and reaps its child
    for (Entry& e : entries_) {
        if (e.surface) cairo_surface_destroy(e.surface);
    }
}

cairo_surface_t* ClipThumbnails::get(const std::string& id, int maxW, int maxH) {
    if (maxW <= 0 || maxH <= 0) return nullptr;
    const std::string key = id + " " + std::to_string(maxW) + "x" + std::to_string(maxH);
    for (auto it = entries_.begin(); it != entries_.end(); ++it) {
        if (it->key != key) continue;
        entries_.splice(entries_.begin(), entries_, it);
        return entries_.front().surface;
    }
    const auto same = [&key](const auto& w) { return w.key == key; };
    if (std::any_of(queue_.begin(), queue_.end(), same) ||
        std::any_of(jobs_.begin(), jobs_.end(), [&key](const auto& j) { return j->key == key; })) {
        return nullptr;
    }
    queue_.push_back({key, id, maxW, maxH});
    // Rows scrolled past long ago drop out; they ask again if they come back.
    if (queue_.size() > kMaxQueued) queue_.pop_front();
    startQueued();
    return nullptr;
}

void ClipThumbnails::startQueued() {
    while (jobs_.size() < kMaxJobs && !queue_.empty()) {
        const Wanted next = queue_.front();
        queue_.pop_front();
        auto job = std::make_unique<Job>();
        job->key = next.key;
        job->id = next.id;
        job->maxW = next.maxW;
        job->maxH = next.maxH;
        job->process = std::make_unique<ChildProcess>();
        Job* raw = job.get();
        job->process->onOutput = [raw](std::string_view chunk) {
            if (raw->tooBig) return;
            if (raw->data.size() + chunk.size() > kMaxImageFileBytes) {
                raw->tooBig = true;
                raw->data = {};
                return;
            }
            raw->data.insert(raw->data.end(), chunk.begin(), chunk.end());
        };
        if (!job->process->start({"cliphist", "decode", next.id}, true)) {
            store(next.key, nullptr);
            continue;
        }
        jobs_.push_back(std::move(job));
    }
}

void ClipThumbnails::store(const std::string& key, cairo_surface_t* surface) {
    const size_t size = surface ? static_cast<size_t>(cairo_image_surface_get_stride(surface)) *
                                      static_cast<size_t>(cairo_image_surface_get_height(surface))
                                : 0;
    entries_.push_front({key, surface, size});
    bytes_ += size;
    while (entries_.size() > 1 && (entries_.size() > kMaxEntries || bytes_ > kMaxBytes)) {
        Entry& last = entries_.back();
        bytes_ -= last.bytes;
        if (last.surface) cairo_surface_destroy(last.surface);
        entries_.pop_back();
    }
}

void ClipThumbnails::appendPollFds(std::vector<pollfd>& fds) const {
    polled_ = jobs_.size();
    for (const auto& job : jobs_) job->process->appendPollFds(fds);
}

bool ClipThumbnails::dispatch(const std::vector<pollfd>& fds, size_t& index) {
    const size_t polled = std::exchange(polled_, 0);
    bool arrived = false;
    for (size_t i = 0, slot = 0; slot < polled && i < jobs_.size(); ++slot) {
        Job& job = *jobs_[i];
        if (!job.process->dispatch(fds, index)) {
            ++i;
            continue;
        }
        cairo_surface_t* surface = nullptr;
        if (job.process->exitCode() == 0 && !job.tooBig && !job.data.empty()) {
            surface = decodeImageBytes(job.data, job.maxW, job.maxH);
        }
        store(job.key, surface);
        jobs_.erase(jobs_.begin() + static_cast<long>(i));
        arrived = true;
    }
    if (arrived) startQueued();
    return arrived;
}

}  // namespace codenamemeep
