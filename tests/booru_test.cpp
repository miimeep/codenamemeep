// Module 4 verification: Booru.qml request URLs, response/tag mapping,
// user agents, Anime.qml input handling, and the curl helpers. Offline: no
// test spawns a request.
#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>

#include "services/booru.h"
#include "services/http.h"

using namespace codenamemeep;

namespace {

int failures = 0;

#define CHECK(expr)                                                      \
    do {                                                                 \
        if (!(expr)) {                                                   \
            std::cerr << "FAIL line " << __LINE__ << ": " #expr << '\n'; \
            ++failures;                                                  \
        }                                                                \
    } while (false)

void testProviders() {
    const auto list = booruProviderList();
    CHECK(list.size() == 7);  // every provider with an api; "system" excluded
    CHECK(list[0] == "yandere" && list[1] == "konachan" && list[2] == "zerochan" && list[3] == "danbooru"
          && list[4] == "gelbooru" && list[5] == "waifu.im" && list[6] == "t.alcy.cc");
    CHECK(findBooruProvider("t.alcy.cc")->name == "Alcy");
    CHECK(findBooruProvider("t.alcy.cc")->fixedTags.size() == 6);
    CHECK(findBooruProvider("system") == nullptr);
}

void testEncoding() {
    CHECK(encodeUriComponent("a b:c/é") == "a%20b%3Ac%2F%C3%A9");
    CHECK(encodeUriComponent("-_.!~*'()") == "-_.!~*'()");
    CHECK(booruWorkingImageSource("https://i.pximg.net/img-original/img/2024/01/01/00/00/00/12345_p0.png")
          == "https://www.pixiv.net/en/artworks/12345");
    CHECK(booruWorkingImageSource("https://twitter.com/x/status/1") == "https://twitter.com/x/status/1");
    CHECK(booruWorkingImageSource("") == "");
    CHECK(tolerantUrl("https://x/?c=red blue&q=\"a\"") == "https://x/?c=red%20blue&q=%22a%22");
    CHECK(tolerantUrl("https://x/?a=%2F&b=100%") == "https://x/?a=%2F&b=100%25");
    CHECK(tolerantUrl("https://d/tags.json?search[name_matches]=a*") == "https://d/tags.json?search[name_matches]=a*");
}

void testRequestUrls() {
    const std::vector<std::string> tags = {"hatsune_miku", "1girl"};
    CHECK(booruRequestUrl("yandere", tags, true, 20, 2, "")
          == "https://yande.re/post.json?tags=hatsune_miku%201girl&limit=20&page=2");
    CHECK(booruRequestUrl("yandere", tags, false, 20, 1, "")
          == "https://yande.re/post.json?tags=hatsune_miku%201girl%20rating%3Asafe&limit=20&page=1");
    CHECK(booruRequestUrl("konachan", {}, false, 20, 1, "")
          == "https://konachan.net/post.json?tags=%20rating%3Asafe&limit=20&page=1");
    CHECK(booruRequestUrl("danbooru", tags, true, 10, 3, "")
          == "https://danbooru.donmai.us/posts.json?tags=hatsune_miku%201girl&limit=10&page=3");
    CHECK(booruRequestUrl("gelbooru", tags, false, 20, 0, "&api_key=K&user_id=U")
          == "https://gelbooru.com/index.php?page=dapi&s=post&q=index&json=1&tags=hatsune_miku%201girl%20rating%3Ageneral"
             "&limit=20&pid=0&api_key=K&user_id=U");
    // Zerochan: tags are a colour, sent unencoded; no rating tag.
    CHECK(booruRequestUrl("zerochan", {"blue"}, false, 20, 1, "")
          == "https://www.zerochan.net/?json&c=blue&l=20&s=fav&t=1&p=1");
    CHECK(booruRequestUrl("waifu.im", {"maid", "uniform"}, true, 50, 1, "")
          == "https://api.waifu.im/search?included_tags=maid&included_tags=uniform&limit=30&is_nsfw=null");
    CHECK(booruRequestUrl("waifu.im", {}, false, 20, 1, "")
          == "https://api.waifu.im/search?included_tags=&limit=20&is_nsfw=false");
    CHECK(booruRequestUrl("t.alcy.cc", {"ycy"}, false, 20, 1, "") == "https://t.alcy.cc/ycy?json&quantity=20");
    CHECK(booruRequestUrl("nope", tags, true, 20, 1, "").empty());

    CHECK(booruTagSearchUrl("yandere", "miku", "") == "https://yande.re/tag.json?order=count&limit=10&name=miku*");
    CHECK(booruTagSearchUrl("danbooru", "a b", "")
          == "https://danbooru.donmai.us/tags.json?limit=10&search[name_matches]=a%20b*");
    CHECK(booruTagSearchUrl("gelbooru", "mi", "&api_key=K")
          == "https://gelbooru.com/index.php?page=dapi&s=tag&q=index&json=1&orderby=count&limit=10&name_pattern=mi%"
             "&api_key=K");
    CHECK(booruTagSearchUrl("waifu.im", "x", "") == "https://api.waifu.im/tags");
    CHECK(booruTagSearchUrl("zerochan", "x", "").empty());
}

void testResponseMapping() {
    auto r = parseBooruResponse("yandere", R"([{"id": 7, "width": 1000, "height": 500, "tags": "a b", "rating": "s",
        "md5": "m", "preview_url": "p", "sample_url": null, "file_url": "f", "file_ext": "jpg",
        "source": "https://i.pximg.net/x/99_p1.jpg"},
        {"id": 8, "width": 10, "height": 10, "tags": "c", "rating": "q", "md5": "n", "preview_url": "p2",
         "sample_url": "s2", "file_url": "f2", "file_ext": "png", "source": ""}])");
    CHECK(r && r->size() == 2);
    if (r && r->size() == 2) {
        const BooruImage& a = (*r)[0];
        CHECK(a.id == "7" && a.aspectRatio == 2 && !a.isNsfw && a.sampleUrl == "f");
        CHECK(a.source == "https://www.pixiv.net/en/artworks/99");
        CHECK((*r)[1].isNsfw && (*r)[1].sampleUrl == "s2" && (*r)[1].source.empty());
    }
    CHECK(!parseBooruResponse("yandere", R"([{"id": 1, "source": null}])"));  // url.includes throws
    CHECK(!parseBooruResponse("yandere", R"({"error": "x"})"));               // .map on an object
    CHECK(!parseBooruResponse("yandere", "not json"));
    CHECK(parseBooruResponse("yandere", "[]")->empty());

    r = parseBooruResponse("danbooru", R"([{"id": 1, "image_width": 300, "image_height": 600, "tag_string": "t",
        "rating": "g", "md5": "m", "preview_file_url": "pv", "file_url": "fu", "large_file_url": "lf",
        "file_ext": "webp", "source": "s"}])");
    CHECK(r && r->size() == 1 && (*r)[0].width == 300 && (*r)[0].aspectRatio == 0.5);
    CHECK(r && (*r)[0].sampleUrl == "fu" && (*r)[0].fileUrl == "lf" && (*r)[0].isNsfw);

    r = parseBooruResponse("gelbooru", R"({"@attributes": {}, "post": [{"id": 5, "width": 2, "height": 1, "tags": "x",
        "rating": "general", "md5": "m", "preview_url": "p", "sample_url": "", "file_url": "https://g/a/b.c.png",
        "source": "src"}]})");
    CHECK(r && r->size() == 1);
    if (r && r->size() == 1) {
        CHECK((*r)[0].rating == "s");
        CHECK((*r)[0].isNsfw);  // compares the unmapped "general" against 's'
        CHECK((*r)[0].fileExt == "png" && (*r)[0].sampleUrl.empty());
    }
    CHECK(!parseBooruResponse("gelbooru", R"({"@attributes": {"count": 0}})"));  // no "post" key: throws

    r = parseBooruResponse("zerochan", R"({"items": [{"id": 3, "width": 4, "height": 3, "thumbnail": "t.avif",
        "source": "", "tag": "Miku", "tags": ["Miku", "Vocaloid"]}]})");
    CHECK(r && r->size() == 1 && (*r)[0].tags == "Miku Vocaloid" && (*r)[0].rating == "safe");
    CHECK(r && (*r)[0].fileExt == "avif" && (*r)[0].character == "Miku" && (*r)[0].fileUrl == "t.avif");

    r = parseBooruResponse("waifu.im", R"({"images": [{"image_id": 9, "width": 1, "height": 2, "is_nsfw": true,
        "md5": "m", "url": "u.jpg", "extension": ".jpg", "source": "s", "tags": [{"name": "maid"}, {"name": "x"}]}]})");
    CHECK(r && r->size() == 1 && (*r)[0].rating == "e" && (*r)[0].isNsfw && (*r)[0].tags == "maid x");
    CHECK(r && (*r)[0].previewUrl == "u.jpg");

    r = parseBooruResponse("t.alcy.cc", "\nhttps://t.alcy.cc/a.webp\nhttps://t.alcy.cc/b.jpg\n");
    CHECK(r && r->size() == 2);
    if (r && r->size() == 2) {
        CHECK((*r)[0].fileUrl == "https://t.alcy.cc/a.webp" && (*r)[0].fileExt == "webp");
        CHECK((*r)[0].id == "48cdb8f90b04102023f4171d0e529439" && (*r)[0].md5 == (*r)[0].id);  // Qt.md5 hex
        CHECK((*r)[0].tags == "[no tags]" && (*r)[0].width == 1000 && (*r)[0].aspectRatio == 1);
    }
}

void testTagMapping() {
    auto t = parseBooruTags("yandere", R"([{"name": "miku", "count": 120}, {"name": "mikan", "count": 3}])");
    CHECK(t && t->size() == 2 && (*t)[0].name == "miku" && (*t)[0].count == "120");
    t = parseBooruTags("danbooru", R"([{"name": "a", "post_count": 9}])");
    CHECK(t && t->size() == 1 && (*t)[0].count == "9");
    t = parseBooruTags("gelbooru", R"({"tag": [{"name": "g", "count": 1}]})");
    CHECK(t && t->size() == 1 && (*t)[0].name == "g");
    CHECK(!parseBooruTags("gelbooru", R"({"@attributes": {}})"));
    t = parseBooruTags("waifu.im", R"({"versatile": ["maid"], "nsfw": ["ero"]})");
    CHECK(t && t->size() == 2 && (*t)[1].name == "ero" && (*t)[1].count.empty());
}

void testUserAgents() {
    SettingsStore config;
    CHECK(booruUserAgent("yandere", config, false).empty());  // Qt's implicit Mozilla/5.0
    CHECK(booruUserAgent("danbooru", config, true).find("Chrome/123") != std::string::npos);
    CHECK(booruUserAgent("zerochan", config, false).find("Chrome/123") != std::string::npos);
    config.root() = json::parse(R"({"networking": {"userAgent": "UA"}, "sidebar": {"booru": {"zerochan": {"username": "[unset]"}}}})");
    CHECK(booruUserAgent("danbooru", config, false) == "UA");
    CHECK(booruUserAgent("zerochan", config, false) == "Desktop sidebar booru viewer - username: [unset]");

    const std::vector<std::string> argv = curlArgv("https://x/a b", "");
    CHECK(argv.front() == "curl" && argv.back() == "https://x/a%20b");
    CHECK(std::find(argv.begin(), argv.end(), "Mozilla/5.0") != argv.end());
    HttpResult res = parseCurlOutput("{\"a\":1}200");
    CHECK(res.status == 200 && res.body == "{\"a\":1}");
    CHECK(parseCurlOutput("000").status == 0);
    CHECK(parseCurlOutput("").status == 0);
}

void testService() {
    SettingsStore config;
    SettingsStore persistent;
    config.root() = json::parse(R"({"sidebar": {"booru": {"limit": 20}}})");
    persistent.root() = json::parse(R"({"booru": {"allowNsfw": false, "provider": "yandere", "gelbooruApiSuffix": ""}})");
    const Translation translation;
    BooruService booru(config, persistent, translation);
    int changes = 0;
    booru.onChanged = [&] { ++changes; };

    booru.handleInput("/mode Danbooru");
    CHECK(persistent.getString("booru.provider") == "danbooru");
    CHECK(booru.responses().back().provider == "system" && booru.responses().back().page == -1);
    CHECK(booru.responses().back().message == "Provider set to Danbooru");
    booru.handleInput("/mode zerochan");
    CHECK(booru.responses().back().message.find(". Notes for Zerochan:") != std::string::npos);
    booru.handleInput("/mode foo");
    CHECK(persistent.getString("booru.provider") == "zerochan");
    CHECK(booru.responses().back().message.rfind("Invalid API provider. Supported: \n- yandere\n- konachan", 0) == 0);
    const size_t before = booru.responses().size();
    booru.handleInput("/mode");  // args[0] undefined: the QML throws, nothing happens
    CHECK(booru.responses().size() == before);
    booru.handleInput("/lewd");
    CHECK(persistent.getBool("booru.allowNsfw"));
    booru.handleInput("/safe");
    CHECK(!persistent.getBool("booru.allowNsfw", true));
    booru.handleInput("/key &api_key=K&user_id=U");
    CHECK(persistent.getString("booru.gelbooruApiSuffix") == "&api_key=K&user_id=U");
    CHECK(booru.responses().back().message == "Gelbooru API key has been set");
    booru.handleInput("/bogus x");
    CHECK(booru.responses().back().message == "Unknown command: bogus");
    booru.handleInput("/clear");
    CHECK(booru.responses().empty());

    // Requests against an unknown provider fail at once, without curl, which
    // exposes the parsed tags and page.
    persistent.set("booru.provider", "offline");
    booru.handleInput("  miku 3 1girl 7 ");
    CHECK(booru.runningRequests() == 0 && booru.responses().size() == 1);
    CHECK(booru.responses()[0].tags == (std::vector<std::string>{"miku", "1girl", "7"}));
    CHECK(booru.responses()[0].page == 3);
    CHECK(booru.responses()[0].message == booru.failMessage());
    booru.handleInput("+");  // "/next": re-enters handleInput("miku 1girl 7 4")
    // ...where the QML takes the first all-digit word as the page again.
    CHECK(booru.responses().back().tags == (std::vector<std::string>{"miku", "1girl", "4"}));
    CHECK(booru.responses().back().page == 7);
    booru.handleInput("/clear");
    booru.handleInput("miku 2");
    booru.handleInput("/next");
    CHECK(booru.responses().back().tags == (std::vector<std::string>{"miku"}));
    CHECK(booru.responses().back().page == 3);
    booru.handleInput("/clear");
    booru.handleInput("/next");  // no responses: handleInput("")
    CHECK(booru.responses().size() == 1 && booru.responses()[0].tags.empty() && booru.responses()[0].page == 1);
    booru.addSystemMessage("hi");
    booru.handleInput("/next");  // the system message: tags [] and page -1 + 1 = 0
    CHECK(booru.responses().back().page == 0 && booru.responses().back().tags.empty());
    CHECK(changes > 0);

    // Fixed tag lists answer synchronously.
    persistent.set("booru.provider", "t.alcy.cc");
    std::string query;
    size_t count = 0;
    booru.onTagSuggestion = [&](const std::string& q, const std::vector<BooruTag>& tags) {
        query = q;
        count = tags.size();
    };
    booru.triggerTagSearch("y");
    CHECK(query == "y" && count == 6 && !booru.tagSearchRunning());
}

}  // namespace

void testFavorites() {
    SettingsStore config, persistent;
    Translation translation;
    BooruService booru(config, persistent, translation);
    BooruImage safe;
    safe.fileUrl = "https://example.org/a.png";
    safe.tags = "one two";
    safe.rating = "s";
    safe.isNsfw = true;  // as Gelbooru's general posts arrive
    BooruImage lewd;
    lewd.fileUrl = "https://example.org/b.png";
    lewd.isNsfw = true;
    booru.toggleFavorite("gelbooru", safe);
    booru.toggleFavorite("yandere", lewd);
    CHECK(booru.isFavorite(safe.fileUrl) && booru.isFavorite(lewd.fileUrl));
    booru.handleInput("/favorites");
    const BooruResponse& shown = booru.responses().back();
    CHECK(shown.provider == "favorites" && shown.images.size() == 1);  // NSFW is off
    CHECK(shown.images[0].provider == "gelbooru" && shown.images[0].tags == "one two");
    persistent.set("booru.allowNsfw", true);
    booru.showFavorites();
    CHECK(booru.responses().back().images.size() == 2);
    CHECK(booru.responses().back().images[0].fileUrl == lewd.fileUrl);  // newest first
    booru.toggleFavorite("favorites", booru.responses().back().images[1]);
    CHECK(!booru.isFavorite(safe.fileUrl) && booru.isFavorite(lewd.fileUrl));
}

int main() {
    testFavorites();
    testProviders();
    testEncoding();
    testRequestUrls();
    testResponseMapping();
    testTagMapping();
    testUserAgents();
    testService();
    if (failures == 0) std::cout << "booru tests passed\n";
    return failures == 0 ? 0 : 1;
}
