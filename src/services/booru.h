// Module 4: port of services/Booru.qml + BooruResponseData.qml, plus the
// input handling of Anime.qml (handleInput and its commands), which only
// talks to this service. HTTP goes through short-lived curl children
// (services/http); the UI arrives with the Anime tab (Module 5).
#pragma once

#include <poll.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "foundation/i18n.h"
#include "foundation/store.h"
#include "services/http.h"

namespace codenamemeep {

// One mapped post (the objects the providers' mapFunc returns).
struct BooruImage {
    std::string id;
    double width = 0;
    double height = 0;
    double aspectRatio = 0;
    std::string tags;  // space separated
    std::string rating;
    bool isNsfw = false;
    std::string md5;
    std::string previewUrl;
    std::string sampleUrl;
    std::string fileUrl;
    std::string fileExt;
    std::string source;
    std::string character;  // Zerochan only
    std::string provider;   // favourites only: where the post came from
};

// BooruResponseData.
struct BooruResponse {
    std::string provider;  // provider key, or "system"
    std::vector<std::string> tags;
    int page = 1;
    std::vector<BooruImage> images;
    std::string message;
};

struct BooruTag {
    std::string name;
    std::string count;  // post count, or a label for fixed tags; may be empty
};

struct BooruProvider {
    std::string key;
    std::string name;
    std::string url;
    std::string api;
    std::string description;  // untranslated source string
    std::string tagSearchTemplate;
    std::vector<BooruTag> fixedTags;  // t.alcy.cc (descriptions untranslated)
};

// Booru.providers without "system", in providerList order.
const std::vector<BooruProvider>& booruProviders();
const BooruProvider* findBooruProvider(const std::string& key);
std::vector<std::string> booruProviderList();

std::string encodeUriComponent(const std::string& text);
// getWorkingImageSource(): pixiv image URLs become artwork pages.
std::string booruWorkingImageSource(const std::string& url);

// constructRequestUrl()
std::string booruRequestUrl(const std::string& provider, const std::vector<std::string>& tags, bool nsfw, int limit,
                            int page, const std::string& gelbooruApiSuffix);
// The tag suggestion URL, or empty when the provider has none.
std::string booruTagSearchUrl(const std::string& provider, const std::string& query,
                              const std::string& gelbooruApiSuffix);
// mapFunc / manualParseFunc. nullopt where the JavaScript would throw.
std::optional<std::vector<BooruImage>> parseBooruResponse(const std::string& provider, const std::string& body);
// tagMapFunc. nullopt where the JavaScript would throw.
std::optional<std::vector<BooruTag>> parseBooruTags(const std::string& provider, const std::string& body);
// User-Agent per provider: Danbooru needs a browser one, Zerochan wants the
// configured username; others send Qt's default.
std::string booruUserAgent(const std::string& provider, const SettingsStore& config, bool tagSearch);

class BooruService {
public:
    BooruService(const SettingsStore& config, SettingsStore& persistent, const Translation& translation);

    // Booru.qml API.
    std::string currentProvider() const;
    std::string gelbooruApiSuffix() const;
    void setProvider(std::string provider);
    void setGelbooruApiKey(const std::string& keyString);
    void clearResponses();
    void addSystemMessage(const std::string& message);
    // Favourites: kept in the persistent state (booru.favorites), newest first,
    // told apart by their file URL. /favorites lists them.
    bool isFavorite(const std::string& fileUrl) const;
    void toggleFavorite(const std::string& provider, const BooruImage& image);
    void showFavorites();
    void makeRequest(const std::vector<std::string>& tags, bool nsfw, int limit, int page);
    void triggerTagSearch(const std::string& query);
    std::string failMessage() const;

    // Anime.qml handleInput(): "/command args", "+", or tags with an
    // optional page number.
    void handleInput(const std::string& text);

    const std::vector<BooruResponse>& responses() const { return responses_; }
    int runningRequests() const { return static_cast<int>(pending_.size()); }
    bool tagSearchRunning() const { return tagFetch_ && tagFetch_->active(); }

    // signal responseFinished / responses changed.
    std::function<void()> onChanged;
    // signal tagSuggestion(query, suggestions).
    std::function<void(const std::string& query, const std::vector<BooruTag>& suggestions)> onTagSuggestion;

    // Main-loop integration: one fd per running curl child.
    void appendPollFds(std::vector<pollfd>& fds) const;
    void dispatch(const std::vector<pollfd>& fds, size_t first);

private:
    struct Pending {
        std::unique_ptr<HttpFetch> fetch;
        BooruResponse response;
    };

    void finishRequest(Pending& pending);
    void finishTagSearch();
    void changed();

    const SettingsStore& config_;
    SettingsStore& persistent_;
    const Translation& translation_;
    std::vector<BooruResponse> responses_;
    std::vector<Pending> pending_;
    std::unique_ptr<HttpFetch> tagFetch_;  // currentTagRequest
    std::string tagQuery_;
    std::string tagProvider_;
};

}  // namespace codenamemeep
