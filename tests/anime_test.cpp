// Module 5 verification: Anime.qml/BooruResponse.qml/BooruImage.qml logic
// (row packing, suggestions, acceptTag, commands, markdown, file names),
// the text editing model, shapes, image fitting, and the AnimeTab
// interaction flow against an offline BooruService. No network.
#include <xkbcommon/xkbcommon-keysyms.h>
#include <linux/input-event-codes.h>

#include <cmath>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>

#include "services/booru.h"
#include "services/http.h"
#include "services/previews.h"
#include "sidebar/anime.h"
#include "ui/image.h"
#include "ui/paint.h"
#include "ui/shapes.h"
#include "ui/textedit.h"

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

BooruImage image(double aspect) {
    BooruImage i;
    i.aspectRatio = aspect;
    i.width = 100 * aspect;
    i.height = 100;
    return i;
}

void testRowPacking() {
    // Card 417 wide: available = 417 - 5 - 10 = 402.
    std::vector<BooruImage> squares(4, image(1));
    auto rows = packBooruImageRows(squares, 417);
    CHECK(rows.size() == 2);
    CHECK(rows[0].first == 0 && rows[0].count == 2 && rows[1].first == 2 && rows[1].count == 2);
    CHECK(std::abs(rows[0].height - 198.5) < 1e-9);  // (402 - 5) / 2

    // Too wide for minRowHeight on its own: still a row of one.
    rows = packBooruImageRows({image(3)}, 417);
    CHECK(rows.size() == 1 && rows[0].count == 1 && std::abs(rows[0].height - 134) < 1e-9);

    // Mixed: tall images pack three to a row.
    rows = packBooruImageRows({image(0.6), image(0.6), image(0.6), image(2)}, 417);
    CHECK(rows[0].count == 3);
    CHECK(packBooruImageRows({}, 417).empty());
}

void testWordsAndTags() {
    CHECK(animeWords("").size() == 1 && animeWords("")[0].empty());
    CHECK((animeWords("  miku   1girl ") == std::vector<std::string>{"miku", "1girl"}));
    CHECK(animeAcceptTag("miku 1g", "1girl") == "miku 1girl ");
    CHECK(animeAcceptTag("", "1girl") == "1girl ");
    CHECK(animeAcceptTag("a  b ", "c") == "a c ");
    CHECK(animeAcceptTag("/mo", "/mode") == "/mode ");
}

void testTextChanged() {
    const Translation translation;
    CHECK(animeTextChanged("", translation).action == AnimeTextChange::Action::Clear);
    auto change = animeTextChanged("miku", translation);
    CHECK(change.action == AnimeTextChange::Action::Debounce);

    change = animeTextChanged("/", translation);
    CHECK(change.action == AnimeTextChange::Action::Set && change.suggestions.size() == 6);
    CHECK(change.suggestions[0].name == "/mode" && change.suggestions[0].description == "Set the current API provider");
    change = animeTextChanged("/c", translation);
    CHECK(change.suggestions.size() == 1 && change.suggestions[0].name == "/clear");
    CHECK(animeTextChanged("/clear x", translation).suggestions.empty());

    change = animeTextChanged("/mode", translation);
    CHECK(change.suggestions.size() == 7 && change.query.empty());
    CHECK(change.suggestions[0].name == "/mode yandere" && change.suggestions[0].displayName == "yande.re");
    CHECK(!change.suggestions[0].description.empty());
    change = animeTextChanged("/mode y", translation);
    CHECK(change.query == "y");
    CHECK(change.suggestions.size() == 2 && change.suggestions[0].name == "yandere"
          && change.suggestions[1].name == "t.alcy.cc");
    CHECK(animeTextChanged("/mode xyzzy", translation).suggestions.empty());

    CHECK((animeFuzzyFilter("", {"a", "b"}) == std::vector<std::string>{"a", "b"}));
    CHECK((animeFuzzyFilter("bo", {"danbooru", "gelbooru", "booru"}) == std::vector<std::string>{"booru", "danbooru", "gelbooru"}));
}

void testStrings() {
    CHECK(animeWordWrap("a b c", 3) == "a b\nc");
    CHECK(animeWordWrap("", 50).empty());
    CHECK(animeWordWrap("averyveryverylongword x", 5) == "averyveryverylongword\nx");
    CHECK(animeUrlDomain("https://www.pixiv.net/en/artworks/1") == "pixiv.net");
    CHECK(animeUrlDomain("twitter.com/x") == "twitter.com");
    CHECK(animeFileLink("https://video-cdn3.gelbooru.com/images/a/b.mp4") == "https://img3.gelbooru.com/images/a/b.mp4");
    CHECK(animeFileLink("https://videocdn12.gelbooru.com/x.webm") == "https://img12.gelbooru.com/x.webm");
    CHECK(animeFileLink("https://files.yande.re/x.mp4") == "https://files.yande.re/x.mp4");
    CHECK(animeIsVideo("webm") && !animeIsVideo("png"));

    CHECK(booruPreviewFileName("https://x.org/a/b%20c.jpg") == "b c.jpg");
    CHECK(booruPreviewFileName("https://x.org/..%2F..%2Fetc") == ".._.._etc");
    CHECK(booruPreviewFileName("https://x.org/") == "_");
    CHECK(booruPreviewFileName("https://x.org/%zz.png") == "%zz.png");
}

void testMarkdown() {
    std::vector<AnimeMarkdownBlock> b =
        animeMarkdownBlocks("Invalid API provider. Supported: \n- yandere\n- konachan", "Mono", "#FF0000");
    CHECK(b.size() == 3);
    CHECK(!b[0].listItem && b[0].markup == "Invalid API provider. Supported:");
    CHECK(b[1].listItem && b[1].markup == "yandere" && b[2].listItem && b[2].markup == "konachan");
    CHECK(b[0].links.empty());

    b = animeMarkdownBlocks("Set `a.b` option. You [might be banned](https://z.net/api)!", "Mono", "#FF0000");
    CHECK(b.size() == 1);
    CHECK(b[0].markup.find("<span font_family=\"Mono\">a.b</span>") != std::string::npos);
    CHECK(b[0].links.size() == 1 && b[0].links[0].url == "https://z.net/api");
    // Plain text: "Set a.b option. You might be banned!"
    CHECK(b[0].links[0].start == 20 && b[0].links[0].end == 35);

    b = animeMarkdownBlocks("That didn't work. Tips:\n- Check <tags> & **NSFW**", "Mono", "#FF0000");
    CHECK(b.size() == 2 && b[0].markup == "That didn&#39;t work. Tips:");
    CHECK(b[1].listItem && b[1].markup == "Check &lt;tags&gt; &amp; <b>NSFW</b>");
    b = animeMarkdownBlocks("line one\nline two\n\nnext", "Mono", "#FF0000");
    CHECK(b.size() == 2 && b[0].markup == "line one line two" && b[1].markup == "next");
    b = animeMarkdownBlocks("- item\n  continued", "Mono", "#FF0000");
    CHECK(b.size() == 1 && b[0].listItem && b[0].markup == "item continued");
}

void testTextEdit() {
    TextEdit edit;
    edit.insert("ab");
    edit.insert("é");
    CHECK(edit.text() == "abé" && edit.cursor() == 4);
    CHECK(edit.backspace() && edit.text() == "ab" && edit.cursor() == 2);
    edit.moveLeft();
    edit.insert("€");
    CHECK(edit.text() == "a€b" && edit.cursor() == 4);
    edit.moveLeft();
    CHECK(edit.cursor() == 1);
    CHECK(edit.deleteForward() && edit.text() == "ab");
    edit.setText("miku hatsune 1girl");
    edit.setCursor(edit.text().size());
    CHECK(edit.deleteWordBackward() && edit.text() == "miku hatsune ");
    edit.moveWordLeft();
    CHECK(edit.cursor() == 5);
    edit.moveWordRight();
    CHECK(edit.cursor() == 13);
    edit.setText("a\nbc");
    edit.setCursor(3);
    edit.moveHome();
    CHECK(edit.cursor() == 2);
    edit.moveEnd();
    CHECK(edit.cursor() == 4);
    edit.setCursor(2);
    edit.setText("é");  // cursor 2 is end of "é" (2 bytes)
    CHECK(edit.cursor() == 2);
    edit.setCursor(1);  // inside the code point: snapped back
    CHECK(edit.cursor() == 0);
    edit.clear();
    CHECK(edit.empty() && edit.cursor() == 0 && !edit.backspace());
}

void testShapesAndImages() {
    for (auto kind : {MaterialShapeKind::Bun, MaterialShapeKind::SoftBurst, MaterialShapeKind::Cookie9Sided,
                      MaterialShapeKind::Pentagon, MaterialShapeKind::Pill, MaterialShapeKind::Sunny,
                      MaterialShapeKind::Cookie4Sided, MaterialShapeKind::Oval, MaterialShapeKind::Circle}) {
        const auto& cubics = materialShapeCubics(kind);
        CHECK(cubics.size() >= 4);
        bool inside = true;
        for (const auto& c : cubics) {
            for (int i = 0; i < 8; ++i) inside = inside && c[i] > -0.05 && c[i] < 1.05;
        }
        CHECK(inside);
        // A closed outline: the last cubic ends where the first starts.
        CHECK(std::abs(cubics.back()[6] - cubics.front()[0]) < 1e-6
              && std::abs(cubics.back()[7] - cubics.front()[1]) < 1e-6);
    }
    int w = 0;
    int h = 0;
    fitImageSize(300, 150, 100, 100, w, h);
    CHECK(w == 100 && h == 50);
    fitImageSize(100, 400, 300, 200, w, h);
    CHECK(w == 50 && h == 200);
    CHECK(decodeImageFile("/nonexistent.jpg", 10, 10) == nullptr);

    // PNG round trip through the bounded decoder.
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "codenamemeep-anime-test";
    std::filesystem::create_directories(dir);
    cairo_surface_t* src = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 64, 32);
    cairo_t* cr = cairo_create(src);
    cairo_set_source_rgb(cr, 1, 0, 0);
    cairo_paint(cr);
    cairo_destroy(cr);
    cairo_surface_write_to_png(src, (dir / "a.png").c_str());
    cairo_surface_destroy(src);
    cairo_surface_t* decoded = decodeImageFile((dir / "a.png").string(), 32, 32);
    CHECK(decoded && cairo_image_surface_get_width(decoded) == 32 && cairo_image_surface_get_height(decoded) == 16);
    if (decoded) cairo_surface_destroy(decoded);

    // PreviewStore: a file already on disk is Ready without a download, and
    // decoded bitmaps beyond the idle budget are evicted.
    std::filesystem::create_directories(dir / "previews");
    std::filesystem::copy_file(dir / "a.png", dir / "previews" / "a.png",
                               std::filesystem::copy_options::overwrite_existing);
    PreviewStore store(dir / "previews");
    CHECK(store.request("a.png", {{"https://example.invalid/a.png"}, "", ""}) == PreviewStore::State::Ready);
    CHECK(store.activeDownloads() == 0);
    store.beginFrame();
    cairo_surface_t* bitmap = store.bitmap("a.png", 20, 20);
    CHECK(bitmap && cairo_image_surface_get_width(bitmap) == 20 && cairo_image_surface_get_height(bitmap) == 10);
    CHECK(store.bitmap("a.png", 20, 20) == bitmap);  // cached
    store.endFrame();
    CHECK(store.decodedCount() == 1);
    store.dropDecoded();
    CHECK(store.decodedCount() == 0 && store.decodedBytes() == 0);
    CHECK(store.bitmap("missing.png", 20, 20) == nullptr);
    // Remote URLs are only ever fetched over http(s): no file:, gopher: or option-looking values.
    PreviewStore guarded(dir / "guarded");
    CHECK(guarded.request("a.png", {{"file:///etc/passwd"}, "", ""}) == PreviewStore::State::Failed);
    CHECK(guarded.request("b.png", {{"-K/tmp/evil.conf"}, "", ""}) == PreviewStore::State::Failed);
    CHECK(guarded.request("c.png", {{"gopher://127.0.0.1:6379/_x"}, "", ""}) == PreviewStore::State::Failed);
    CHECK(guarded.activeDownloads() == 0);
    const auto argv = previewCurlArgv("https://img3.gelbooru.com/a b.jpg", "https://gelbooru.com", "", "/tmp/x");
    CHECK(argv.back() == "https://img3.gelbooru.com/a%20b.jpg");
    CHECK(std::find(argv.begin(), argv.end(), "Referer: https://gelbooru.com") != argv.end());
    CHECK(std::find(argv.begin(), argv.end(), "120") != argv.end());
    CHECK(std::find(argv.begin(), argv.end(), "=http,https") != argv.end());
    CHECK(std::find(argv.begin(), argv.end(), "=https") != argv.end());
    // Web URLs only: no file: or option-looking values reach curl/mpv/xdg-open.
    CHECK(isWebUrl("https://example.com/a.png"));
    CHECK(isWebUrl("http://example.com/a.png"));
    CHECK(!isWebUrl("file:///etc/passwd"));
    CHECK(!isWebUrl("gopher://127.0.0.1:6379/_x"));
    CHECK(!isWebUrl("-K/tmp/evil.conf"));
    CHECK(!isWebUrl("https://"));
    CHECK(!isWebUrl("https://example.com/a b.png"));
    CHECK(!isWebUrl("javascript:alert(1)"));
    std::filesystem::remove_all(dir);
}

void testTab() {
    SettingsStore config;
    SettingsStore persistent;
    persistent.set("booru.provider", "offline");  // no URL: requests fail without curl
    const Translation translation;
    Theme theme;
    BooruService booru(config, persistent, translation);
    PreviewStore previews(std::filesystem::temp_directory_path() / "codenamemeep-anime-tab-test");
    TextMeasurer measurer;
    int redraws = 0;
    std::vector<std::vector<std::string>> spawned;
    bool closed = false;
    AnimeTab tab({theme, translation, config, persistent, booru, previews, measurer, "/d", "/n"},
                 {[&] { ++redraws; }, [&] { closed = true; },
                  [&](const std::vector<std::string>& argv) { spawned.push_back(argv); }, nullptr});
    booru.onChanged = [&] { tab.responsesChanged(); };
    const Rect page{15, 67, 425, 958};
    tab.setPage(page, {0, 0, 470, 1040}, 1);
    tab.setFocused(true);

    // Geometry: padding 4, the input box at the bottom, content above it.
    const Rect input = tab.inputRect();
    CHECK(std::abs(input.x - 19) < 1e-9 && std::abs(input.w - 417) < 1e-9);
    CHECK(std::abs(input.bottom() - (page.bottom() - 4)) < 1e-9);
    CHECK(input.h >= 45);
    CHECK(std::abs(tab.contentRect().y - 71) < 1e-9 && std::abs(tab.contentRect().bottom() - (input.y - 4)) < 1e-9);

    // Typing a command shows suggestions; Down/Tab accept them.
    KeyModifiers none;
    for (char c : std::string("/")) tab.key(c, std::string(1, c), none);
    CHECK(tab.input().text() == "/" && tab.suggestions().size() == 6);
    CHECK(tab.contentRect().bottom() < input.y - 4);  // description + suggestions take room
    CHECK(tab.key(XKB_KEY_Down, "", none) && tab.selectedSuggestion() == 1);
    CHECK(tab.key(XKB_KEY_Up, "", none) && tab.selectedSuggestion() == 0);
    CHECK(tab.key(XKB_KEY_Tab, "\t", none) && tab.input().text() == "/mode ");
    CHECK(tab.suggestions().size() == 7);  // providers for "/mode "
    CHECK(tab.key(XKB_KEY_Tab, "\t", none) && tab.input().text() == "/mode yandere ");

    // Editing keys.
    CHECK(tab.key(XKB_KEY_BackSpace, "\b", none) && tab.input().text() == "/mode yandere");
    KeyModifiers ctrl;
    ctrl.ctrl = true;
    CHECK(tab.key(XKB_KEY_BackSpace, "", ctrl) && tab.input().text() == "/mode ");

    // Enter sends: "/clear" through the service; the text clears.
    tab.setText("/lewd");
    CHECK(tab.key(XKB_KEY_Return, "\r", none) && tab.input().text().empty());
    CHECK(persistent.getBool("booru.allowNsfw", false));
    tab.setText("/safe");
    tab.accept();
    CHECK(!persistent.getBool("booru.allowNsfw", true));

    // Shift+Enter inserts a newline.
    KeyModifiers shift;
    shift.shift = true;
    tab.setText("a");
    CHECK(tab.key(XKB_KEY_Return, "\r", shift) && tab.input().text() == "a\n");
    tab.setText("");

    // Tag search is debounced by 210 ms and only fires from tick().
    tab.setText("miku");
    const auto now = AnimeTab::Clock::now();
    CHECK(tab.timeoutMs(now) > 0 && tab.timeoutMs(now) <= 211);
    tab.setText("");

    // Messages produce cards; the list scrolls and PageUp/PageDown move it.
    for (int i = 0; i < 12; ++i) booru.addSystemMessage("message " + std::to_string(i) + "\n- a\n- b\n- c");
    CHECK(tab.contentHeight() > tab.contentRect().h);
    const double before = tab.contentY();
    CHECK(tab.key(XKB_KEY_Page_Down, "", none) && tab.contentY() > before);
    CHECK(tab.key(XKB_KEY_Page_Up, "", none) && tab.contentY() == before);
    CHECK(!tab.key(XKB_KEY_Page_Up, "", none));  // at the beginning: passes through

    // Wheel: one notch flicks ~255 px; clamped at the ends.
    const Rect content = tab.contentRect();
    tab.pointerMotion(content.cx(), content.cy());
    tab.scroll(0, 1, true);
    CHECK(std::abs(tab.contentY() - 255.208) < 0.01);
    tab.scroll(0, -100, true);
    CHECK(tab.contentY() == 0);

    // Pull to load: a mouse drag past the end by more than 80 px runs /next.
    tab.scroll(0, 1e6, true);
    const double end = tab.contentY();
    CHECK(end > 0);
    tab.pointerButton(content.cx(), content.cy(), BTN_LEFT, true);
    tab.pointerMotion(content.cx(), content.cy() - 20);
    tab.pointerMotion(content.cx(), content.cy() - 20 - 200);  // 200 px past the end -> 100 px overshoot
    CHECK(tab.contentY() > end + 90);
    const size_t responsesBefore = booru.responses().size();
    tab.pointerButton(content.cx(), content.cy() - 220, BTN_LEFT, false);
    CHECK(booru.responses().size() == responsesBefore + 1);  // /next -> the offline request fails immediately
    CHECK(!tab.pullLoading());  // nothing running any more
    CHECK(std::abs(tab.contentY() - std::max(0.0, tab.contentHeight() - content.h)) < 1e-6);

    // A short drag does not load.
    tab.scroll(0, 1e6, true);
    tab.pointerButton(content.cx(), content.cy(), BTN_LEFT, true);
    tab.pointerMotion(content.cx(), content.cy() - 60);
    const size_t count = booru.responses().size();
    tab.pointerButton(content.cx(), content.cy() - 60, BTN_LEFT, false);
    CHECK(booru.responses().size() == count);

    // Command buttons act on press: /clear empties the list.
    tab.scroll(0, -1e6, true);
    tab.setText("x");
    bool foundClear = false;
    for (double x = input.x; x < input.right() && !foundClear; x += 2) {
        const double y = input.bottom() - 20;
        const AnimeTab::Hit hit = tab.hitTest(x, y);
        if (hit.kind == AnimeTab::HitKind::CommandButton && hit.index == 1) {
            tab.pointerButton(x, y, BTN_LEFT, true);
            tab.pointerButton(x, y, BTN_LEFT, false);
            foundClear = true;
        }
    }
    CHECK(foundClear);
    CHECK(booru.responses().empty() && tab.input().text().empty());

    // Ctrl+Shift+O clears too.
    booru.addSystemMessage("hi");
    KeyModifiers ctrlShift;
    ctrlShift.ctrl = ctrlShift.shift = true;
    CHECK(tab.key(XKB_KEY_O, "", ctrlShift) && booru.responses().empty());

    // Links in messages open externally and close the sidebar.
    booru.addSystemMessage("[link text here](https://example.org/x)");
    const Rect msgArea = tab.contentRect();
    bool opened = false;
    for (double y = msgArea.y; y < msgArea.y + 120 && !opened; y += 2) {
        for (double x = msgArea.x; x < msgArea.x + 120 && !opened; x += 4) {
            if (tab.hitTest(x, y).kind != AnimeTab::HitKind::Message) continue;
            tab.pointerButton(x, y, BTN_LEFT, true);
            tab.pointerButton(x, y, BTN_LEFT, false);
            opened = closed;
        }
    }
    CHECK(opened);
    CHECK(!spawned.empty() && spawned.back().size() == 3 && spawned.back()[1] == "--"
          && spawned.back()[2] == "https://example.org/x");
    CHECK(redraws > 0);
    booru.clearResponses();
    std::filesystem::remove_all(std::filesystem::temp_directory_path() / "codenamemeep-anime-tab-test");
}

// Closing the sidebar destroys the tab (and its decoded previews); the next
// one, given what the first left, shows the same place.
void testReopenKeepsScroll() {
    SettingsStore config;
    SettingsStore persistent;
    persistent.set("booru.provider", "offline");
    const Translation translation;
    Theme theme;
    BooruService booru(config, persistent, translation);
    const auto dir = std::filesystem::temp_directory_path() / "codenamemeep-anime-reopen-test";
    PreviewStore previews(dir);
    TextMeasurer measurer;
    AnimeTab* open = nullptr;
    booru.onChanged = [&] {
        if (open) open->responsesChanged();
    };
    const Rect page{15, 67, 425, 958};
    const Rect window{0, 0, 470, 1040};
    const auto makeTab = [&] {
        return std::make_unique<AnimeTab>(AnimeTab::Env{theme, translation, config, persistent, booru, previews,
                                                        measurer, "/d", "/n"},
                                          AnimeTab::Host{[] {}, [] {}, [](const std::vector<std::string>&) {}, nullptr});
    };
    const auto message = [&] { booru.addSystemMessage("message\n- a\n- b\n- c"); };

    auto tab = makeTab();
    open = tab.get();
    tab->setPage(page, window, 1);
    for (int i = 0; i < 40; ++i) message();
    const auto pointAtList = [&] { tab->pointerMotion(tab->contentRect().cx(), tab->contentRect().cy()); };
    pointAtList();
    tab->scroll(0, 700, false);
    CHECK(tab->contentY() == 700);

    AnimeScroll saved = tab->scrollState();
    open = nullptr;
    tab.reset();
    CHECK(previews.decodedCount() == 0);

    tab = makeTab();
    open = tab.get();
    tab->restoreScroll(saved);
    CHECK(tab->scrollState().contentY == 700);  // closed again before a frame: kept
    tab->setPage(page, window, 1);
    CHECK(tab->contentY() == 700);
    tab->setPage(page, window, 1);  // every frame: applied only once
    pointAtList();
    tab->scroll(0, -100, false);
    tab->setPage(page, window, 1);
    CHECK(tab->contentY() == 600);

    // Messages that arrive while closed go below; the place stays.
    saved = tab->scrollState();
    open = nullptr;
    tab.reset();
    message();
    tab = makeTab();
    open = tab.get();
    tab->restoreScroll(saved);
    tab->setPage(page, window, 1);
    CHECK(tab->contentY() == 600);

    // Cleared while closed: the old offset means nothing.
    saved = tab->scrollState();
    open = nullptr;
    tab.reset();
    booru.clearResponses();
    message();
    tab = makeTab();
    open = tab.get();
    tab->restoreScroll(saved);
    tab->setPage(page, window, 1);
    CHECK(tab->contentY() == 0);
    open = nullptr;
    std::filesystem::remove_all(dir);
}

}  // namespace

int main() {
    testReopenKeepsScroll();
    testRowPacking();
    testWordsAndTags();
    testTextChanged();
    testStrings();
    testMarkdown();
    testTextEdit();
    testShapesAndImages();
    testTab();
    if (failures) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "anime: all checks passed\n";
    return 0;
}
