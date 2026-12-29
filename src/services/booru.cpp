#include "services/booru.h"

#include <algorithm>
#include <utility>
#include <charconv>
#include <climits>
#include <cmath>
#include <regex>

#include <glib.h>
#include <nlohmann/json.hpp>

namespace codenamemeep {

namespace {

using json = nlohmann::json;

// JavaScript would throw a TypeError here; the caller reports a failure.
struct ScriptError {};

const json* field(const json& item, const char* key) {
    if (!item.is_object()) return nullptr;
    const auto it = item.find(key);
    return it == item.end() ? nullptr : &*it;
}

bool nullish(const json* v) {
    return !v || v->is_null();
}

std::string numberString(double value) {
    if (std::isnan(value)) return "NaN";
    if (std::isinf(value)) return value > 0 ? "Infinity" : "-Infinity";
    if (value == std::floor(value) && std::abs(value) < 1e21) return std::to_string(static_cast<long long>(value));
    char buf[64];
    const auto result = std::to_chars(buf, buf + sizeof buf, value);
    return std::string(buf, result.ptr);
}

// String(value), with undefined/null shown as empty text.
std::string text(const json* v) {
    if (nullish(v)) return {};
    if (v->is_string()) return v->get<std::string>();
    if (v->is_boolean()) return v->get<bool>() ? "true" : "false";
    if (v->is_number_integer()) return std::to_string(v->get<long long>());
    if (v->is_number_unsigned()) return std::to_string(v->get<unsigned long long>());
    if (v->is_number_float()) return numberString(v->get<double>());
    return v->dump();
}

// Number(value) as the `/` operator coerces it.
double number(const json* v) {
    if (!v) return std::nan("");
    if (v->is_null()) return 0;
    if (v->is_number()) return v->get<double>();
    if (v->is_boolean()) return v->get<bool>() ? 1 : 0;
    if (v->is_string()) {
        const std::string s = v->get<std::string>();
        const size_t a = s.find_first_not_of(" \t\r\n");
        if (a == std::string::npos) return 0;
        const size_t b = s.find_last_not_of(" \t\r\n");
        const std::string t = s.substr(a, b - a + 1);
        char* end = nullptr;
        const double d = std::strtod(t.c_str(), &end);
        return end && *end == '\0' ? d : std::nan("");
    }
    return std::nan("");
}

bool truthy(const json* v) {
    if (nullish(v)) return false;
    if (v->is_boolean()) return v->get<bool>();
    if (v->is_number()) {
        const double d = v->get<double>();
        return d != 0 && !std::isnan(d);
    }
    if (v->is_string()) return !v->get<std::string>().empty();
    return true;
}

// `a ?? b` over two fields.
std::string either(const json& item, const char* first, const char* second) {
    const json* v = field(item, first);
    return nullish(v) ? text(field(item, second)) : text(v);
}

// String.prototype methods require a string receiver.
const std::string& stringField(const json& item, const char* key, std::string& storage) {
    const json* v = field(item, key);
    if (!v || !v->is_string()) throw ScriptError{};
    storage = v->get<std::string>();
    return storage;
}

// getWorkingImageSource(item.source) ?? fallback: the function either throws
// (url.includes on a non-string) or returns a string, so the fallback never applies.
std::string workingSource(const json& item) {
    const json* v = field(item, "source");
    if (!v || !v->is_string()) throw ScriptError{};
    return booruWorkingImageSource(v->get<std::string>());
}

const json& array(const json& value) {
    if (!value.is_array()) throw ScriptError{};  // .map on a non-array
    return value;
}

std::string lastAfterDot(const std::string& s) {
    const size_t dot = s.rfind('.');
    return dot == std::string::npos ? s : s.substr(dot + 1);
}

std::string md5Hex(const std::string& s) {
    gchar* hex = g_compute_checksum_for_string(G_CHECKSUM_MD5, s.data(), static_cast<gssize>(s.size()));
    std::string out = hex ? hex : "";
    g_free(hex);
    return out;
}

void setSize(BooruImage& image, const json* width, const json* height) {
    image.width = number(width);
    image.height = number(height);
    image.aspectRatio = image.width / image.height;
}

// yande.re and Konachan share the Moebooru format.
BooruImage mapMoebooru(const json& item) {
    BooruImage image;
    image.id = text(field(item, "id"));
    setSize(image, field(item, "width"), field(item, "height"));
    image.tags = text(field(item, "tags"));
    image.rating = text(field(item, "rating"));
    const json* rating = field(item, "rating");
    image.isNsfw = !(rating && rating->is_string() && rating->get<std::string>() == "s");
    image.md5 = text(field(item, "md5"));
    image.previewUrl = text(field(item, "preview_url"));
    image.sampleUrl = either(item, "sample_url", "file_url");
    image.fileUrl = text(field(item, "file_url"));
    image.fileExt = text(field(item, "file_ext"));
    image.source = workingSource(item);
    return image;
}

BooruImage mapZerochan(const json& item) {
    BooruImage image;
    image.id = text(field(item, "id"));
    setSize(image, field(item, "width"), field(item, "height"));
    const json* tags = field(item, "tags");
    if (!tags || !tags->is_array()) throw ScriptError{};  // item.tags.join
    for (size_t i = 0; i < tags->size(); ++i) {
        if (i) image.tags += ' ';
        image.tags += text(&(*tags)[i]);
    }
    image.rating = "safe";  // Zerochan doesn't have nsfw
    image.isNsfw = false;
    image.md5 = text(field(item, "md5"));
    image.previewUrl = image.sampleUrl = image.fileUrl = text(field(item, "thumbnail"));
    image.fileExt = "avif";
    image.source = workingSource(item);
    image.character = text(field(item, "tag"));
    return image;
}

BooruImage mapDanbooru(const json& item) {
    BooruImage image;
    image.id = text(field(item, "id"));
    setSize(image, field(item, "image_width"), field(item, "image_height"));
    image.tags = text(field(item, "tag_string"));
    image.rating = text(field(item, "rating"));
    const json* rating = field(item, "rating");
    image.isNsfw = !(rating && rating->is_string() && rating->get<std::string>() == "s");
    image.md5 = text(field(item, "md5"));
    image.previewUrl = text(field(item, "preview_file_url"));
    image.sampleUrl = either(item, "file_url", "large_file_url");
    image.fileUrl = text(field(item, "large_file_url"));
    image.fileExt = text(field(item, "file_ext"));
    image.source = workingSource(item);
    return image;
}

BooruImage mapGelbooru(const json& item) {
    BooruImage image;
    image.id = text(field(item, "id"));
    setSize(image, field(item, "width"), field(item, "height"));
    image.tags = text(field(item, "tags"));
    std::string rating;
    stringField(item, "rating", rating);
    std::string mapped = rating;
    if (const size_t at = mapped.find("general"); at != std::string::npos) mapped.replace(at, 7, "s");
    image.rating = mapped.substr(0, 1);
    image.isNsfw = rating != "s";  // compares the unmapped rating, as the QML does
    image.md5 = text(field(item, "md5"));
    image.previewUrl = text(field(item, "preview_url"));
    image.sampleUrl = either(item, "sample_url", "file_url");
    std::string fileUrl;
    image.fileUrl = stringField(item, "file_url", fileUrl);
    image.fileExt = lastAfterDot(fileUrl);
    image.source = workingSource(item);
    return image;
}

BooruImage mapWaifuIm(const json& item) {
    BooruImage image;
    image.id = text(field(item, "image_id"));
    setSize(image, field(item, "width"), field(item, "height"));
    const json* tags = field(item, "tags");
    if (!tags || !tags->is_array()) throw ScriptError{};
    for (size_t i = 0; i < tags->size(); ++i) {
        if (i) image.tags += ' ';
        image.tags += text(field((*tags)[i], "name"));
    }
    const bool nsfw = truthy(field(item, "is_nsfw"));
    image.rating = nsfw ? "e" : "s";
    image.isNsfw = nsfw;
    image.md5 = text(field(item, "md5"));
    image.previewUrl = either(item, "sample_url", "url");
    image.sampleUrl = image.fileUrl = text(field(item, "url"));
    image.fileExt = text(field(item, "extension"));
    image.source = workingSource(item);
    return image;
}

// Alcy returns image links, one per line.
std::vector<BooruImage> parseAlcy(const std::string& body) {
    const size_t a = body.find_first_not_of(" \t\r\n\f\v");
    const size_t b = body.find_last_not_of(" \t\r\n\f\v");
    const std::string trimmed = a == std::string::npos ? std::string{} : body.substr(a, b - a + 1);
    std::vector<BooruImage> images;
    size_t pos = 0;
    for (;;) {
        const size_t end = trimmed.find('\n', pos);
        const std::string line = trimmed.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
        BooruImage image;
        image.id = image.md5 = md5Hex(line);
        image.width = image.height = 1000;  // no dimensions provided
        image.aspectRatio = 1;
        image.tags = "[no tags]";
        image.rating = "s";
        image.previewUrl = image.sampleUrl = image.fileUrl = line;
        image.fileExt = lastAfterDot(line);
        images.push_back(std::move(image));
        if (end == std::string::npos) break;
        pos = end + 1;
    }
    return images;
}

std::string join(const std::vector<std::string>& parts, const std::string& separator) {
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i) out += separator;
        out += parts[i];
    }
    return out;
}

// JavaScript String.split(" ").
std::vector<std::string> splitOnSpace(const std::string& s) {
    std::vector<std::string> out;
    size_t pos = 0;
    for (;;) {
        const size_t end = s.find(' ', pos);
        out.push_back(s.substr(pos, end == std::string::npos ? std::string::npos : end - pos));
        if (end == std::string::npos) return out;
        pos = end + 1;
    }
}

bool isWhitespace(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

}  // namespace

const std::vector<BooruProvider>& booruProviders() {
    static const std::vector<BooruProvider> providers = {
        {"yandere", "yande.re", "https://yande.re", "https://yande.re/post.json",
         "All-rounder | Good quality, decent quantity",
         "https://yande.re/tag.json?order=count&limit=10&name={{query}}*", {}},
        {"konachan", "Konachan", "https://konachan.net", "https://konachan.net/post.json",
         "For desktop wallpapers | Good quality",
         "https://konachan.net/tag.json?order=count&limit=10&name={{query}}*", {}},
        {"zerochan", "Zerochan", "https://www.zerochan.net", "https://www.zerochan.net/?json",
         "Clean stuff | Excellent quality, no NSFW", "", {}},
        {"danbooru", "Danbooru", "https://danbooru.donmai.us", "https://danbooru.donmai.us/posts.json",
         "The popular one | Best quantity, but quality can vary wildly",
         "https://danbooru.donmai.us/tags.json?limit=10&search[name_matches]={{query}}*", {}},
        {"gelbooru", "Gelbooru", "https://gelbooru.com", "https://gelbooru.com/index.php?page=dapi&s=post&q=index&json=1",
         "The hentai one | Great quantity, a lot of NSFW, quality varies wildly",
         "https://gelbooru.com/index.php?page=dapi&s=tag&q=index&json=1&orderby=count&limit=10&name_pattern={{query}}%",
         {}},
        {"waifu.im", "waifu.im", "https://waifu.im", "https://api.waifu.im/search",
         "Waifus only | Excellent quality, limited quantity", "https://api.waifu.im/tags", {}},
        {"t.alcy.cc", "Alcy", "https://t.alcy.cc", "https://t.alcy.cc/", "Large images | God tier quality, no NSFW.", "",
         {{"ycy", "General"},
          {"moez", "Moe"},
          {"ysz", "Genshin Impact"},
          {"fj", "Landscape"},
          {"bd", "Girl on white background"},
          {"xhl", "Shiggy"}}},
    };
    return providers;
}

const BooruProvider* findBooruProvider(const std::string& key) {
    for (const BooruProvider& provider : booruProviders()) {
        if (provider.key == key) return &provider;
    }
    return nullptr;
}

std::vector<std::string> booruProviderList() {
    std::vector<std::string> keys;
    for (const BooruProvider& provider : booruProviders()) keys.push_back(provider.key);
    return keys;
}

std::string encodeUriComponent(const std::string& text) {
    static const char* const kHex = "0123456789ABCDEF";
    std::string out;
    for (const char ch : text) {
        const auto c = static_cast<unsigned char>(ch);
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '!' || c == '~' || c == '*' || c == '\''
            || c == '(' || c == ')') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += kHex[c >> 4];
            out += kHex[c & 0xf];
        }
    }
    return out;
}

std::string booruWorkingImageSource(const std::string& url) {
    if (url.find("pximg.net") == std::string::npos) return url;
    static const std::regex kPage(R"(_p\d+\.(png|jpg|jpeg|gif)$)");
    const std::string name = url.substr(url.rfind('/') + 1);
    return "https://www.pixiv.net/en/artworks/" + std::regex_replace(name, kPage, "", std::regex_constants::format_first_only);
}

std::string booruRequestUrl(const std::string& provider, const std::vector<std::string>& tags, bool nsfw, int limit,
                            int page, const std::string& gelbooruApiSuffix) {
    const BooruProvider* p = findBooruProvider(provider);
    if (!p) return {};
    const std::string& baseUrl = p->api;
    std::string url = baseUrl;
    std::string tagString = join(tags, " ");
    if (!nsfw && provider != "zerochan" && provider != "waifu.im" && provider != "t.alcy.cc") {
        tagString += provider == "gelbooru" ? " rating:general" : " rating:safe";
    }
    std::vector<std::string> params;
    if (provider == "zerochan") {
        params.push_back("c=" + tagString);  // no search in the API, so a colour; not encoded
        params.push_back("l=" + std::to_string(limit));
        params.push_back("s=fav");
        params.push_back("t=1");
        params.push_back("p=" + std::to_string(page));
    } else if (provider == "waifu.im") {
        for (const std::string& tag : splitOnSpace(tagString)) params.push_back("included_tags=" + encodeUriComponent(tag));
        params.push_back("limit=" + std::to_string(std::min(limit, 30)));  // only admins can do > 30
        params.push_back(std::string("is_nsfw=") + (nsfw ? "null" : "false"));
    } else if (provider == "t.alcy.cc") {
        url += tagString;
        params.push_back("json");
        params.push_back("quantity=" + std::to_string(limit));
    } else {
        params.push_back("tags=" + encodeUriComponent(tagString));
        params.push_back("limit=" + std::to_string(limit));
        params.push_back((provider == "gelbooru" ? "pid=" : "page=") + std::to_string(page));
    }
    url += (baseUrl.find('?') == std::string::npos ? "?" : "&") + join(params, "&");
    if (provider == "gelbooru" && !gelbooruApiSuffix.empty()) url += gelbooruApiSuffix;
    return url;
}

std::string booruTagSearchUrl(const std::string& provider, const std::string& query,
                              const std::string& gelbooruApiSuffix) {
    const BooruProvider* p = findBooruProvider(provider);
    if (!p || p->tagSearchTemplate.empty()) return {};
    std::string url = p->tagSearchTemplate;
    if (const size_t at = url.find("{{query}}"); at != std::string::npos) {
        url.replace(at, 9, encodeUriComponent(query));  // String.replace: first match only
    }
    if (provider == "gelbooru" && !gelbooruApiSuffix.empty()) url += gelbooruApiSuffix;
    return url;
}

std::optional<std::vector<BooruImage>> parseBooruResponse(const std::string& provider, const std::string& body) {
    if (provider == "t.alcy.cc") return parseAlcy(body);
    const json response = json::parse(body, nullptr, false);
    if (response.is_discarded()) return std::nullopt;
    try {
        std::vector<BooruImage> images;
        const auto mapAll = [&](const json& list, BooruImage (*mapper)(const json&)) {
            for (const json& item : array(list)) images.push_back(mapper(item));
        };
        const auto member = [&](const char* key) -> const json& {
            const json* v = field(response, key);
            if (!v) throw ScriptError{};
            return *v;
        };
        if (provider == "yandere" || provider == "konachan") mapAll(response, mapMoebooru);
        else if (provider == "zerochan") mapAll(member("items"), mapZerochan);
        else if (provider == "danbooru") mapAll(response, mapDanbooru);
        else if (provider == "gelbooru") mapAll(member("post"), mapGelbooru);
        else if (provider == "waifu.im") mapAll(member("images"), mapWaifuIm);
        else return std::nullopt;
        return images;
    } catch (const ScriptError&) {
        return std::nullopt;
    } catch (const json::exception&) {
        return std::nullopt;
    }
}

std::optional<std::vector<BooruTag>> parseBooruTags(const std::string& provider, const std::string& body) {
    const json response = json::parse(body, nullptr, false);
    if (response.is_discarded()) return std::nullopt;
    try {
        std::vector<BooruTag> tags;
        if (provider == "yandere" || provider == "konachan" || provider == "danbooru") {
            const char* countKey = provider == "danbooru" ? "post_count" : "count";
            for (const json& item : array(response)) tags.push_back({text(field(item, "name")), text(field(item, countKey))});
        } else if (provider == "gelbooru") {
            const json* list = field(response, "tag");
            if (!list) throw ScriptError{};
            for (const json& item : array(*list)) tags.push_back({text(field(item, "name")), text(field(item, "count"))});
        } else if (provider == "waifu.im") {
            const json* versatile = field(response, "versatile");
            const json* nsfw = field(response, "nsfw");
            if (!versatile || !nsfw) throw ScriptError{};
            for (const json& item : array(*versatile)) tags.push_back({text(&item), {}});
            for (const json& item : array(*nsfw)) tags.push_back({text(&item), {}});
        } else {
            return std::nullopt;
        }
        return tags;
    } catch (const ScriptError&) {
        return std::nullopt;
    }
}

std::string booruUserAgent(const std::string& provider, const SettingsStore& config, bool tagSearch) {
    // Config.options?.networking?.userAgent || "<Chrome UA>"
    std::string defaultAgent = config.getString("networking.userAgent", "");
    if (defaultAgent.empty()) {
        defaultAgent =
            "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/123.0.0.0 "
            "Safari/537.36";
    }
    if (provider == "danbooru") return defaultAgent;
    if (provider == "zerochan" && !tagSearch) {
        // Truthiness test: the default "[unset]" counts as a username.
        const std::string username = config.getString("sidebar.booru.zerochan.username", "");
        return username.empty() ? defaultAgent : "Desktop sidebar booru viewer - username: " + username;
    }
    return {};  // curl then sends Qt's implicit "Mozilla/5.0"
}

// ---------------------------------------------------------------- service

BooruService::BooruService(const SettingsStore& config, SettingsStore& persistent, const Translation& translation)
    : config_(config), persistent_(persistent), translation_(translation) {}

std::string BooruService::currentProvider() const {
    return persistent_.getString("booru.provider", "yandere");
}

std::string BooruService::gelbooruApiSuffix() const {
    return persistent_.getString("booru.gelbooruApiSuffix", "");
}

std::string BooruService::failMessage() const {
    return translation_.tr(
        "That didn't work. Tips:\n- Check your tags and NSFW settings\n- If you don't have a tag in mind, type a page "
        "number");
}

void BooruService::changed() {
    if (onChanged) onChanged();
}

void BooruService::setProvider(std::string provider) {
    std::transform(provider.begin(), provider.end(), provider.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (const BooruProvider* p = findBooruProvider(provider)) {
        persistent_.set("booru.provider", provider);
        std::string message = translation_.tr("Provider set to ") + p->name;
        if (provider == "zerochan") {
            message += translation_.tr(
                ". Notes for Zerochan:\n- You must enter a color\n- Set your zerochan username in "
                "`sidebar.booru.zerochan.username` config option. You [might be banned for not doing "
                "so](https://www.zerochan.net/api#:~:text=The%20request%20may%20still%20be%20completed%20successfully%"
                "20without%20this%20custom%20header%2C%20but%20your%20project%20may%20be%20banned%20for%20being%"
                "20anonymous.)!");
        }
        addSystemMessage(message);
    } else {
        addSystemMessage(translation_.tr("Invalid API provider. Supported: \n- ") + join(booruProviderList(), "\n- "));
    }
}

void BooruService::setGelbooruApiKey(const std::string& keyString) {
    persistent_.set("booru.gelbooruApiSuffix", keyString);
    addSystemMessage(translation_.tr("Gelbooru API key has been set"));
}

void BooruService::clearResponses() {
    responses_.clear();
    responses_.shrink_to_fit();
    changed();
}

void BooruService::addSystemMessage(const std::string& message) {
    responses_.push_back({"system", {}, -1, {}, message});
    changed();
}

bool BooruService::isFavorite(const std::string& fileUrl) const {
    const json* list = std::as_const(persistent_).find("booru.favorites");
    if (!list || !list->is_array() || fileUrl.empty()) return false;
    return std::any_of(list->begin(), list->end(), [&](const json& entry) {
        return entry.is_object() && entry.value("fileUrl", std::string()) == fileUrl;
    });
}

void BooruService::toggleFavorite(const std::string& provider, const BooruImage& image) {
    if (image.fileUrl.empty()) return;
    const bool remove = isFavorite(image.fileUrl);
    json next = json::array();
    if (!remove) {
        next.push_back({{"provider", image.provider.empty() ? provider : image.provider}, {"id", image.id},
                        {"width", image.width}, {"height", image.height}, {"aspectRatio", image.aspectRatio},
                        {"tags", image.tags}, {"rating", image.rating}, {"isNsfw", image.isNsfw}, {"md5", image.md5},
                        {"previewUrl", image.previewUrl}, {"sampleUrl", image.sampleUrl}, {"fileUrl", image.fileUrl},
                        {"fileExt", image.fileExt}, {"source", image.source}});
    }
    if (const json* list = std::as_const(persistent_).find("booru.favorites"); list && list->is_array()) {
        for (const json& entry : *list) {
            if (!entry.is_object() || entry.value("fileUrl", std::string()) == image.fileUrl) continue;
            next.push_back(entry);
        }
    }
    persistent_.set("booru.favorites", next);
}

void BooruService::showFavorites() {
    const bool nsfw = persistent_.getBool("booru.allowNsfw", false);
    BooruResponse response{"favorites", {}, -1, {}, ""};
    size_t hidden = 0;
    if (const json* list = std::as_const(persistent_).find("booru.favorites"); list && list->is_array()) {
        for (const json& entry : *list) {
            if (!entry.is_object()) continue;
            const auto text = [&](const char* key) {
                const auto it = entry.find(key);
                return it != entry.end() && it->is_string() ? it->get<std::string>() : std::string();
            };
            const auto number = [&](const char* key) {
                const auto it = entry.find(key);
                return it != entry.end() && it->is_number() ? it->get<double>() : 0.0;
            };
            BooruImage image;
            image.id = text("id");
            image.width = number("width");
            image.height = number("height");
            image.aspectRatio = number("aspectRatio");
            image.tags = text("tags");
            image.rating = text("rating");
            image.isNsfw = entry.value("isNsfw", false);
            image.md5 = text("md5");
            image.previewUrl = text("previewUrl");
            image.sampleUrl = text("sampleUrl");
            image.fileUrl = text("fileUrl");
            image.fileExt = text("fileExt");
            image.source = text("source");
            image.provider = text("provider");
            // Gelbooru's mapping flags even its "general" posts (rating "s") as
            // NSFW, so the rating has the last word.
            if (image.isNsfw && image.rating != "s" && !nsfw) ++hidden;
            else response.images.push_back(std::move(image));
        }
    }
    if (hidden) response.message = translation_.tr("NSFW favourites are hidden while NSFW is off.");
    else if (response.images.empty()) response.message = translation_.tr("No favourites yet. Press the heart on an image.");
    responses_.push_back(std::move(response));
    changed();
}

void BooruService::makeRequest(const std::vector<std::string>& tags, bool nsfw, int limit, int page) {
    const std::string provider = currentProvider();
    Pending pending;
    pending.response = {provider, tags, page, {}, ""};
    pending.fetch = std::make_unique<HttpFetch>();
    const std::string url = booruRequestUrl(provider, tags, nsfw, limit, page, gelbooruApiSuffix());
    if (url.empty() || !pending.fetch->start(url, booruUserAgent(provider, config_, false))) {
        pending.response.message = failMessage();
        responses_.push_back(std::move(pending.response));
        changed();
        return;
    }
    pending_.push_back(std::move(pending));
    changed();  // runningRequests
}

void BooruService::finishRequest(Pending& pending) {
    const HttpResult& result = pending.fetch->result();
    BooruResponse& response = pending.response;
    if (result.status == 200) {
        // The QML maps with providers[currentProvider] at completion time.
        if (auto images = parseBooruResponse(currentProvider(), result.body)) {
            response.images = std::move(*images);
            response.message = response.images.empty() ? failMessage() : "";
        } else {
            response.message = failMessage();
        }
    } else {
        response.message = failMessage();
    }
    responses_.push_back(std::move(response));
}

void BooruService::triggerTagSearch(const std::string& query) {
    if (tagFetch_) tagFetch_->abort();
    const std::string provider = currentProvider();
    const BooruProvider* p = findBooruProvider(provider);
    if (!p) return;
    if (!p->fixedTags.empty()) {
        if (onTagSuggestion) onTagSuggestion(query, p->fixedTags);
        return;
    }
    const std::string url = booruTagSearchUrl(provider, query, gelbooruApiSuffix());
    if (url.empty()) return;
    if (!tagFetch_) tagFetch_ = std::make_unique<HttpFetch>();
    tagQuery_ = query;
    tagProvider_ = provider;
    if (!tagFetch_->start(url, booruUserAgent(provider, config_, true))) tagFetch_.reset();
}

void BooruService::finishTagSearch() {
    const HttpResult result = tagFetch_->result();
    tagFetch_.reset();  // no child or buffer kept between searches
    if (result.status != 200) return;
    if (auto tags = parseBooruTags(tagProvider_, result.body)) {
        if (onTagSuggestion) onTagSuggestion(tagQuery_, *tags);
    }
}

void BooruService::handleInput(const std::string& text) {
    static const std::string kPrefix = "/";
    if (text.compare(0, kPrefix.size(), kPrefix) == 0) {
        const std::vector<std::string> words = splitOnSpace(text);
        const std::string command = words.front().substr(kPrefix.size());
        const std::vector<std::string> args(words.begin() + 1, words.end());
        if (command == "mode") {
            if (!args.empty()) setProvider(args[0]);  // undefined.toLowerCase() throws: nothing happens
        } else if (command == "clear") {
            clearResponses();
        } else if (command == "favorites") {
            showFavorites();
        } else if (command == "next") {
            if (!responses_.empty()) {
                const BooruResponse& last = responses_.back();
                handleInput(join(last.tags, " ") + " " + std::to_string(last.page + 1));
            } else {
                handleInput("");
            }
        } else if (command == "safe" || command == "lewd") {
            persistent_.set("booru.allowNsfw", command == "lewd");
            changed();
        } else if (command == "key") {
            setGelbooruApiKey(args.empty() ? std::string{} : args[0]);
        } else {
            addSystemMessage(translation_.tr("Unknown command: ") + command);
        }
        return;
    }
    std::string trimmed = text;
    while (!trimmed.empty() && isWhitespace(trimmed.front())) trimmed.erase(trimmed.begin());
    while (!trimmed.empty() && isWhitespace(trimmed.back())) trimmed.pop_back();
    if (trimmed == "+") {
        handleInput(kPrefix + "next");
        return;
    }
    std::vector<std::string> tags;
    std::string current;
    for (const char c : text) {
        if (isWhitespace(c)) {
            if (!current.empty()) tags.push_back(std::move(current));
            current.clear();
        } else {
            current += c;
        }
    }
    if (!current.empty()) tags.push_back(std::move(current));
    int page = 1;
    for (auto it = tags.begin(); it != tags.end(); ++it) {  // the first all-digit word is the page
        if (std::all_of(it->begin(), it->end(), [](char c) { return c >= '0' && c <= '9'; })) {
            const long long value = std::strtoll(it->c_str(), nullptr, 10);
            page = static_cast<int>(std::min<long long>(value, INT_MAX));
            tags.erase(it);
            break;
        }
    }
    makeRequest(tags, persistent_.getBool("booru.allowNsfw", false), config_.getInt("sidebar.booru.limit", 20), page);
}

void BooruService::appendPollFds(std::vector<pollfd>& fds) const {
    for (const Pending& pending : pending_) fds.push_back({pending.fetch->fd(), POLLIN, 0});
    if (tagFetch_) fds.push_back({tagFetch_->fd(), POLLIN, 0});
}

void BooruService::dispatch(const std::vector<pollfd>& fds, size_t first) {
    bool finished = false;
    size_t index = first;
    for (auto it = pending_.begin(); it != pending_.end() && index < fds.size(); ++index) {
        if (fds[index].revents && it->fetch->poll()) {
            finishRequest(*it);
            it = pending_.erase(it);
            finished = true;
        } else {
            ++it;
        }
    }
    if (tagFetch_ && index < fds.size() && fds[index].revents && tagFetch_->poll()) finishTagSearch();
    if (finished) {
        if (pending_.empty()) pending_.shrink_to_fit();
        changed();  // responseFinished
    }
}

}  // namespace codenamemeep
