#include "notifications/text.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <utility>

namespace codenamemeep {

namespace {

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool isSpace(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

void appendUtf8(std::string& out, unsigned long c) {
    if (c == 0 || c > 0x10FFFF || (c >= 0xD800 && c < 0xE000)) return;
    if (c < 0x80) {
        out += static_cast<char>(c);
    } else if (c < 0x800) {
        out += static_cast<char>(0xC0 | (c >> 6));
        out += static_cast<char>(0x80 | (c & 0x3F));
    } else if (c < 0x10000) {
        out += static_cast<char>(0xE0 | (c >> 12));
        out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (c & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (c >> 18));
        out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (c & 0x3F));
    }
}

// The entity at s[i] == '&'; false (and i unchanged) if it is none.
bool readEntity(const std::string& s, size_t& i, std::string& out) {
    const size_t end = s.find(';', i);
    if (end == std::string::npos || end - i < 2 || end - i > 10) return false;
    const std::string name = s.substr(i + 1, end - i - 1);
    static constexpr std::array<std::pair<const char*, const char*>, 6> kNamed = {{
        {"amp", "&"}, {"lt", "<"}, {"gt", ">"}, {"quot", "\""}, {"apos", "'"}, {"nbsp", "\u00a0"},
    }};
    for (const auto& [key, value] : kNamed) {
        if (name != key) continue;
        out += value;
        i = end + 1;
        return true;
    }
    if (name[0] != '#') return false;
    const bool hex = name.size() > 1 && (name[1] == 'x' || name[1] == 'X');
    char* rest = nullptr;
    const unsigned long code = std::strtoul(name.c_str() + (hex ? 2 : 1), &rest, hex ? 16 : 10);
    if (!rest || *rest != '\0') return false;
    appendUtf8(out, code);
    i = end + 1;
    return true;
}

std::string decodeEntities(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size();) {
        if (s[i] != '&' || !readEntity(s, i, out)) out += s[i++];
    }
    return out;
}

struct Tag {
    std::string name;
    bool closing = false;
    std::string href;
    std::string src;
};

// The tag at s[i] == '<'; false (and i unchanged) if it is none.
bool readTag(const std::string& s, size_t& i, Tag& tag) {
    size_t p = i + 1;
    if (p < s.size() && s[p] == '/') {
        tag.closing = true;
        ++p;
    }
    if (p >= s.size() || !std::isalpha(static_cast<unsigned char>(s[p]))) return false;
    const size_t nameStart = p;
    while (p < s.size() && std::isalnum(static_cast<unsigned char>(s[p]))) ++p;
    tag.name = lower(s.substr(nameStart, p - nameStart));
    while (p < s.size() && s[p] != '>') {
        while (p < s.size() && (isSpace(s[p]) || s[p] == '/')) ++p;
        const size_t keyStart = p;
        while (p < s.size() && !isSpace(s[p]) && s[p] != '=' && s[p] != '>' && s[p] != '/') ++p;
        const std::string key = lower(s.substr(keyStart, p - keyStart));
        while (p < s.size() && isSpace(s[p])) ++p;
        std::string value;
        if (p < s.size() && s[p] == '=') {
            ++p;
            while (p < s.size() && isSpace(s[p])) ++p;
            if (p < s.size() && (s[p] == '"' || s[p] == '\'')) {
                const size_t close = s.find(s[p], p + 1);
                if (close == std::string::npos) return false;
                value = s.substr(p + 1, close - p - 1);
                p = close + 1;
            } else {
                const size_t start = p;
                while (p < s.size() && !isSpace(s[p]) && s[p] != '>') ++p;
                value = s.substr(start, p - start);
            }
        } else if (key.empty() && p < s.size() && s[p] != '>') {
            ++p;  // something unexpected: skip it
        }
        if (key == "href") tag.href = decodeEntities(value);
        else if (key == "src") tag.src = decodeEntities(value);
    }
    if (p >= s.size()) return false;
    i = p + 1;
    return true;
}

// Tags with a Pango counterpart of their own.
const char* pangoTag(const std::string& name) {
    static constexpr std::array<std::pair<const char*, const char*>, 13> kTags = {{
        {"b", "b"}, {"strong", "b"}, {"i", "i"}, {"em", "i"}, {"cite", "i"}, {"u", "u"}, {"ins", "u"},
        {"s", "s"}, {"strike", "s"}, {"del", "s"}, {"tt", "tt"}, {"code", "tt"}, {"small", "small"},
    }};
    for (const auto& [html, pango] : kTags) {
        if (name == html) return pango;
    }
    return nullptr;
}

class Builder {
public:
    explicit Builder(std::string linkColor) : linkColor_(std::move(linkColor)) { blocks_.emplace_back(); }

    void text(const std::string& s) {
        BodyBlock& block = blocks_.back();
        for (char c : s) {
            if (c == '&') block.markup += "&amp;";
            else if (c == '<') block.markup += "&lt;";
            else if (c == '>') block.markup += "&gt;";
            else block.markup += c;
        }
        length_ += s.size();
        if (!s.empty()) last_ = s.back();
    }
    void space() {
        if (length_ > 0 && last_ != ' ' && last_ != '\n') text(" ");
    }
    void lineBreak() { text("\n"); }
    void paragraph() {
        if (length_ > 0 && last_ != '\n') text("\n");
    }
    void open(const std::string& html, const char* tag) {
        open_.push_back({html, tag, {}});
        blocks_.back().markup += startOf(tag);
    }
    void openLink(const std::string& url) {
        open_.push_back({"a", "span", url});
        startLink(open_.back());
    }
    void close(const std::string& html) {
        const auto it = std::find_if(open_.rbegin(), open_.rend(), [&html](const Open& o) { return o.html == html; });
        if (it == open_.rend()) return;
        // Whatever was opened inside closes with it, and goes on after it.
        const size_t index = static_cast<size_t>(open_.rend() - it) - 1;
        closeDownTo(index);
        open_.erase(open_.begin() + static_cast<long>(index));
        reopenFrom(index);
    }
    void image(const std::string& src) {
        closeDownTo(0);
        std::string& before = blocks_.back().markup;
        if (!before.empty() && before.back() == '\n') before.pop_back();  // the break that ends the line
        BodyBlock picture;
        picture.image = src;
        if (before.empty() && blocks_.back().image.empty()) blocks_.pop_back();
        blocks_.push_back(std::move(picture));
        blocks_.emplace_back();
        length_ = 0;
        last_ = '\0';
        reopenFrom(0);
    }
    std::vector<BodyBlock> finish() {
        closeDownTo(0);
        if (blocks_.size() > 1 && length_ == 0) blocks_.pop_back();
        return std::move(blocks_);
    }

private:
    struct Open {
        std::string html;
        std::string tag;
        std::string url;  // links
    };
    // The text style pins the weight axis, which wins over <b>; the other
    // axis is fonts.main's. Qt emboldens without widening, hence the spacing.
    static std::string startOf(const std::string& tag) {
        return tag == "b" ? "<span font=\"@wght=700,wdth=100\" letter_spacing=\"-1100\">" : "<" + tag + ">";
    }
    void startLink(const Open& o) {
        blocks_.back().markup += "<span foreground=\"" + linkColor_ + "\" underline=\"single\">";
        blocks_.back().links.push_back({length_, length_, o.url});
    }
    void closeDownTo(size_t index) {
        for (size_t i = open_.size(); i-- > index;) {
            blocks_.back().markup += open_[i].tag == "b" ? "</span>" : "</" + open_[i].tag + ">";
            if (open_[i].html == "a" && !blocks_.back().links.empty()) blocks_.back().links.back().end = length_;
        }
    }
    void reopenFrom(size_t index) {
        for (size_t i = index; i < open_.size(); ++i) {
            if (open_[i].html == "a") startLink(open_[i]);
            else blocks_.back().markup += startOf(open_[i].tag);
        }
    }

    std::string linkColor_;
    std::vector<BodyBlock> blocks_;
    std::vector<Open> open_;
    size_t length_ = 0;  // plain bytes of the current block
    char last_ = '\0';
};

}  // namespace

std::string notificationSymbol(const std::string& summary) {
    static constexpr std::array<std::pair<const char*, const char*>, 18> kKeywords = {{
        {"reboot", "restart_alt"},
        {"record", "screen_record"},
        {"battery", "power"},
        {"power", "power"},
        {"screenshot", "screenshot_monitor"},
        {"welcome", "waving_hand"},
        {"time", "scheduleb"},  // as the QML has it
        {"installed", "download"},
        {"configuration reloaded", "reset_wrench"},
        {"unable", "question_mark"},
        {"couldn't", "question_mark"},
        {"config", "reset_wrench"},
        {"update", "update"},
        {"control", "settings"},
        {"upsca", "compare"},
        {"music", "queue_music"},
        {"install", "deployed_code_update"},
        {"input", "keyboard_alt"},
    }};
    const std::string text = lower(summary);
    for (const auto& [keyword, symbol] : kKeywords) {
        if (text.find(keyword) != std::string::npos) return symbol;
    }
    if (text.find("preedit") != std::string::npos) return "keyboard_alt";
    if (text.rfind("file", 0) == 0) return "folder_copy";
    return "chat";
}

std::string friendlyNotificationTime(int64_t time, int64_t now) {
    if (time == 0) return {};
    const int64_t diff = now - time;
    if (diff < 60000) return "Now";
    const auto local = [](int64_t ms) {
        const std::time_t seconds = static_cast<std::time_t>(ms / 1000);
        std::tm tm{};
        localtime_r(&seconds, &tm);
        return tm;
    };
    const auto sameDay = [](const std::tm& a, const std::tm& b) {
        return a.tm_year == b.tm_year && a.tm_yday == b.tm_yday;
    };
    const std::tm at = local(time);
    if (sameDay(at, local(now))) {
        const int64_t hours = diff / 3600000;
        return hours > 0 ? std::to_string(hours) + "h" : std::to_string(diff / 60000) + "m";
    }
    if (sameDay(at, local(now - 86400000))) return "Yesterday";
    char text[64];
    const size_t n = std::strftime(text, sizeof text, "%B %d", &at);
    return std::string(text, n);
}

std::string processNotificationBody(const std::string& body, const std::string& appName) {
    std::string text = body;
    // Chromium-based browsers put a link to the site first.
    static constexpr std::array<const char*, 6> kBrowsers = {"brave", "chrome", "chromium", "vivaldi", "opera",
                                                             "microsoft edge"};
    const std::string app = lower(appName);
    const bool chromium = std::any_of(kBrowsers.begin(), kBrowsers.end(),
                                      [&app](const char* name) { return app.find(name) != std::string::npos; });
    if (chromium) {
        const size_t end = text.find("\n\n");
        if (end != std::string::npos && text.rfind("<a", 0) == 0) text = text.substr(end + 2);
    }
    const std::string search = lower(text);
    std::string out;
    size_t from = 0;
    for (size_t at; (at = search.find("<img", from)) != std::string::npos; from = at + 4) {
        out += text.substr(from, at - from) + "\n\n" + text.substr(at, 4);
    }
    return out + text.substr(from);
}

std::vector<BodyBlock> parseNotificationBody(const std::string& html, const std::string& linkColor) {
    Builder out(linkColor);
    std::string run;
    const auto flush = [&] {
        out.text(run);
        run.clear();
    };
    for (size_t i = 0; i < html.size();) {
        const char c = html[i];
        if (c == '\n') {  // .replace(/\n/g, "<br/>")
            flush();
            out.lineBreak();
            ++i;
        } else if (isSpace(c)) {
            flush();
            out.space();
            ++i;
        } else if (c == '&') {
            if (!readEntity(html, i, run)) run += html[i++];
        } else if (c == '<') {
            Tag tag;
            if (!readTag(html, i, tag)) {
                run += html[i++];
                continue;
            }
            flush();
            if (tag.name == "br") out.lineBreak();
            else if (tag.name == "p" || tag.name == "div" || tag.name == "li" || tag.name == "tr") out.paragraph();
            else if (tag.name == "img" && !tag.src.empty()) out.image(tag.src);
            else if (tag.name == "a") tag.closing ? out.close("a") : out.openLink(tag.href);
            else if (const char* pango = pangoTag(tag.name)) tag.closing ? out.close(tag.name) : out.open(tag.name, pango);
        } else {
            run += c;
            ++i;
        }
    }
    flush();
    return out.finish();
}

std::string firstBodyLine(const std::string& html, const std::string& linkColor) {
    // Cut the source at the first break, so that open tags still get closed.
    size_t end = html.find('\n');
    const std::string search = lower(html);
    for (const char* tag : {"<br", "<p", "</p", "<img"}) {
        const size_t at = search.find(tag, search.rfind("<p", 0) == 0 ? 2 : 0);
        if (at != std::string::npos) end = std::min(end, at);
    }
    std::vector<BodyBlock> blocks = parseNotificationBody(html.substr(0, end), linkColor);
    return blocks.empty() ? std::string{} : blocks.front().markup;
}

}  // namespace codenamemeep
