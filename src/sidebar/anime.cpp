#include "sidebar/anime.h"

#include <linux/input-event-codes.h>
#include <pango/pangocairo.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <regex>
#include <sstream>

#include "services/http.h"
#include "services/previews.h"
#include "ui/paint.h"

namespace codenamemeep {

namespace {

constexpr double kPadding = 4;              // Anime.padding
constexpr int kTagSuggestionDelayMs = 210;  // tagSuggestionDelay
constexpr double kScrollOnNewResponse = 100;
constexpr double kPullLoadingGap = 80;
constexpr double kListSpacing = 10;
constexpr double kImageSpacing = 5;
constexpr double kResponsePadding = 5;
constexpr double kDragThreshold = 10;  // QStyleHints::startDragDistance
constexpr double kCacheBuffer = 320;   // ListView cacheBuffer: delegates (and downloads) this far off-screen
constexpr size_t kMaxSuggestionsShown = 10;
constexpr int kBlinkMs = 500;                 // QStyleHints::cursorFlashTime / 2
constexpr int kBlinkStopMs = 10000;           // stop waking up for the caret after 10 s idle
constexpr double kWheelStep = 875.0 * 875.0 / (2 * 1500.0);  // Flickable wheel flick: v = maxFlickVelocity / 4

const char* const kCommandNames[] = {"mode", "clear", "next", "safe", "lewd", "key", "favorites"};
const char* const kCommandDescriptions[] = {
    "Set the current API provider",
    "Clear the current list of images",
    "Get the next page of results",
    "Disable NSFW content",
    "Allow NSFW content",
    "Set Gelbooru API key (e.g., &api_key=...&user_id=...)",
    "Show your favourite images",
};

bool isSpace(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

std::string trim(const std::string& s) {
    size_t a = 0;
    size_t b = s.size();
    while (a < b && isSpace(s[a])) ++a;
    while (b > a && isSpace(s[b - 1])) --b;
    return s.substr(a, b - a);
}

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string replaceArg(std::string text, const std::string& marker, const std::string& value) {
    const size_t at = text.find(marker);
    if (at != std::string::npos) text.replace(at, marker.size(), value);
    return text;
}

std::string escapeMarkup(const std::string& text) {
    std::string out;
    for (char c : text) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            case '\'': out += "&#39;"; break;
            default: out.push_back(c);
        }
    }
    return out;
}

bool manualDownloadProvider(const std::string& provider) {
    return provider == "danbooru" || provider == "waifu.im" || provider == "t.alcy.cc" || provider == "gelbooru";
}

}  // namespace

// ------------------------------------------------------------------ helpers

std::vector<AnimeImageRow> packBooruImageRows(const std::vector<BooruImage>& images, double cardWidth,
                                              double minRowHeight, double spacing, double padding) {
    const auto aspect = [&](size_t k) { return images[k].aspectRatio > 0 ? images[k].aspectRatio : 1.0; };
    std::vector<AnimeImageRow> rows;
    const double available = cardWidth - spacing - padding * 2;
    size_t i = 0;
    while (i < images.size()) {
        size_t j = i;
        double combined = 0;
        while (j < images.size()) {
            combined += aspect(j);
            const double imagesInRow = static_cast<double>(j - i + 1);
            const double rowHeight = (available - spacing * (imagesInRow - 1)) / combined;
            if (rowHeight < minRowHeight) {
                combined -= aspect(j);
                break;
            }
            ++j;
        }
        AnimeImageRow row;
        row.first = i;
        if (j == i) {
            row.count = 1;
            row.height = available / aspect(i);
            ++i;
        } else {
            row.count = j - i;
            row.height = (available - spacing * (static_cast<double>(row.count) - 1)) / combined;
            i = j;
        }
        rows.push_back(row);
    }
    return rows;
}

std::vector<std::string> animeWords(const std::string& text) {
    std::vector<std::string> words;
    const std::string t = trim(text);
    size_t pos = 0;
    for (;;) {
        size_t end = pos;
        while (end < t.size() && !isSpace(t[end])) ++end;
        words.push_back(t.substr(pos, end - pos));
        if (end >= t.size()) break;
        pos = end;
        while (pos < t.size() && isSpace(t[pos])) ++pos;
    }
    return words;
}

std::string animeAcceptTag(const std::string& text, const std::string& tag) {
    std::vector<std::string> words = animeWords(text);
    words.back() = tag;
    std::string out;
    for (size_t i = 0; i < words.size(); ++i) out += (i ? " " : "") + words[i];
    return out + " ";
}

std::vector<std::string> animeFuzzyFilter(const std::string& query, const std::vector<std::string>& targets) {
    if (query.empty()) return targets;
    const std::string q = lower(query);
    struct Scored {
        int tier;
        size_t first;
        size_t order;
        const std::string* target;
    };
    std::vector<Scored> matches;
    for (size_t i = 0; i < targets.size(); ++i) {
        const std::string t = lower(targets[i]);
        size_t pos = 0;
        size_t first = std::string::npos;
        bool ok = true;
        for (char c : q) {
            pos = t.find(c, pos);
            if (pos == std::string::npos) {
                ok = false;
                break;
            }
            if (first == std::string::npos) first = pos;
            ++pos;
        }
        if (!ok) continue;
        const int tier = t.rfind(q, 0) == 0 ? 3 : t.find(q) != std::string::npos ? 2 : 1;
        matches.push_back({tier, first, i, &targets[i]});
    }
    std::stable_sort(matches.begin(), matches.end(), [](const Scored& a, const Scored& b) {
        if (a.tier != b.tier) return a.tier > b.tier;
        return a.first < b.first;
    });
    std::vector<std::string> out;
    for (const Scored& m : matches) out.push_back(*m.target);
    return out;
}

AnimeTextChange animeTextChanged(const std::string& text, const Translation& translation) {
    AnimeTextChange change;
    if (text.empty()) return change;  // Clear
    const std::string prefix = "/";
    if (text.rfind(prefix + "mode", 0) == 0) {
        change.action = AnimeTextChange::Action::Set;
        // text.split(" ")[1] ?? ""
        const size_t space = text.find(' ');
        if (space != std::string::npos) {
            const size_t next = text.find(' ', space + 1);
            change.query = text.substr(space + 1, next == std::string::npos ? std::string::npos : next - space - 1);
        }
        // tagInputField.text.trim().split(" ").length == 1
        const std::string trimmed = trim(text);
        const bool oneWord = trimmed.find(' ') == std::string::npos;
        for (const std::string& key : animeFuzzyFilter(change.query, booruProviderList())) {
            const BooruProvider* provider = findBooruProvider(key);
            AnimeSuggestion s;
            s.name = (oneWord ? prefix + "mode " : std::string{}) + key;
            s.displayName = provider ? provider->name : key;
            s.description = provider ? translation.tr(provider->description) : std::string{};
            change.suggestions.push_back(std::move(s));
        }
        return change;
    }
    if (text.rfind(prefix, 0) == 0) {
        change.action = AnimeTextChange::Action::Set;
        change.query = text;
        const std::string typed = text.substr(prefix.size());
        for (size_t i = 0; i < std::size(kCommandNames); ++i) {
            if (std::string(kCommandNames[i]).rfind(typed, 0) != 0) continue;
            AnimeSuggestion s;
            s.name = prefix + kCommandNames[i];
            s.description = translation.tr(kCommandDescriptions[i]);
            change.suggestions.push_back(std::move(s));
        }
        return change;
    }
    change.action = AnimeTextChange::Action::Debounce;
    return change;
}

std::string animeWordWrap(const std::string& text, size_t maxLength) {
    if (text.empty()) return {};
    std::vector<std::string> lines;
    std::string current;
    size_t pos = 0;
    for (;;) {
        const size_t end = text.find(' ', pos);
        const std::string word = text.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
        const std::string candidate = current + (current.empty() ? "" : " ") + word;
        if (candidate.size() > maxLength) {
            if (!current.empty()) lines.push_back(current);
            current = word;
        } else {
            current = candidate;
        }
        if (end == std::string::npos) break;
        pos = end + 1;
    }
    if (!current.empty()) lines.push_back(current);
    std::string out;
    for (size_t i = 0; i < lines.size(); ++i) out += (i ? "\n" : "") + lines[i];
    return out;
}

std::string animeUrlDomain(const std::string& url) {
    static const std::regex kDomain(R"(^(?:https?:\/\/)?(?:www\.)?([^\/]+))");
    std::smatch match;
    if (std::regex_search(url, match, kDomain)) return match[1].str();
    return "null";  // `${null}`
}

std::string animeFileLink(const std::string& fileUrl) {
    if (fileUrl.find("gelbooru.com") == std::string::npos) return fileUrl;
    static const std::regex kVideoCdn(R"(video-?cdn(\d+)\.gelbooru\.com)");
    return std::regex_replace(fileUrl, kVideoCdn, "img$1.gelbooru.com");
}

bool animeIsVideo(const std::string& fileExt) {
    return fileExt == "mp4" || fileExt == "webm" || fileExt == "avi" || fileExt == "mkv" || fileExt == "mov";
}

namespace {

// Inline Markdown → Pango markup, tracking the plain-text byte offset.
void inlineMarkdown(const std::string& text, const std::string& mono, const std::string& linkColor,
                    std::string& out, int& plain, std::vector<AnimeMarkdownLink>& links) {
    bool bold = false;
    bool italic = false;
    const auto emit = [&](const std::string& raw) {
        out += escapeMarkup(raw);
        plain += static_cast<int>(raw.size());
    };
    for (size_t i = 0; i < text.size();) {
        const char c = text[i];
        if (c == '\\' && i + 1 < text.size() && std::ispunct(static_cast<unsigned char>(text[i + 1]))) {
            emit(std::string(1, text[i + 1]));
            i += 2;
            continue;
        }
        if (c == '`') {
            const size_t close = text.find('`', i + 1);
            if (close != std::string::npos) {
                out += "<span font_family=\"" + escapeMarkup(mono) + "\">";
                emit(text.substr(i + 1, close - i - 1));
                out += "</span>";
                i = close + 1;
                continue;
            }
        }
        if (c == '[') {
            const size_t closeText = text.find("](", i + 1);
            const size_t closeUrl = closeText == std::string::npos ? std::string::npos : text.find(')', closeText + 2);
            if (closeUrl != std::string::npos) {
                AnimeMarkdownLink link;
                link.url = text.substr(closeText + 2, closeUrl - closeText - 2);
                link.start = plain;
                out += "<span foreground=\"" + linkColor + "\" underline=\"single\">";
                emit(text.substr(i + 1, closeText - i - 1));
                out += "</span>";
                link.end = plain;
                links.push_back(std::move(link));
                i = closeUrl + 1;
                continue;
            }
        }
        if ((c == '*' || c == '_') && i + 1 < text.size() && text[i + 1] == c) {
            const bool opening = !bold;
            if (!opening || text.find(std::string(2, c), i + 2) != std::string::npos) {
                out += opening ? "<b>" : "</b>";
                bold = opening;
                i += 2;
                continue;
            }
        }
        if (c == '*' || (c == '_' && (i == 0 || isSpace(text[i - 1]) || italic))) {
            const bool opening = !italic;
            if (!opening || text.find(c, i + 1) != std::string::npos) {
                out += opening ? "<i>" : "</i>";
                italic = opening;
                ++i;
                continue;
            }
        }
        emit(std::string(1, c));
        ++i;
    }
    if (italic) out += "</i>";
    if (bold) out += "</b>";
}

}  // namespace

std::vector<AnimeMarkdownBlock> animeMarkdownBlocks(const std::string& markdown, const std::string& monospaceFamily,
                                                    const std::string& linkColor) {
    // Blocks: paragraphs (soft line breaks become spaces) and "- " list items.
    std::vector<std::pair<bool, std::string>> blocks;  // (isListItem, text)
    bool paragraphOpen = false;
    std::istringstream in(markdown);
    std::string line;
    while (std::getline(in, line)) {
        const std::string t = trim(line);
        if (t.empty()) {
            paragraphOpen = false;
            continue;
        }
        if ((t[0] == '-' || t[0] == '*' || t[0] == '+') && t.size() > 1 && t[1] == ' ') {
            blocks.emplace_back(true, trim(t.substr(2)));
            paragraphOpen = false;
            continue;
        }
        if (paragraphOpen && !blocks.empty() && !blocks.back().first) {
            blocks.back().second += " " + t;
        } else if (!blocks.empty() && blocks.back().first && !line.empty() && isSpace(line[0])) {
            blocks.back().second += " " + t;  // continuation of a list item
        } else {
            blocks.emplace_back(false, t);
            paragraphOpen = true;
        }
    }
    std::vector<AnimeMarkdownBlock> out;
    out.reserve(blocks.size());
    for (const auto& [listItem, text] : blocks) {
        AnimeMarkdownBlock block;
        block.listItem = listItem;
        int plain = 0;
        inlineMarkdown(text, monospaceFamily, linkColor, block.markup, plain, block.links);
        out.push_back(std::move(block));
    }
    return out;
}

// ------------------------------------------------------------------ the tab

AnimeTab::AnimeTab(Env env, Host host) : env_(std::move(env)), host_(std::move(host)) {
    loadingActive_ = env_.booru.runningRequests() > 0;
    loadingStart_ = Clock::now();
}

AnimeTab::~AnimeTab() {
    // Nothing decoded outlives the page (PLAN.md memory rules).
    env_.previews.dropDecoded();
}

Color AnimeTab::color(const char* name) const {
    return env_.theme.color(name);
}

Color AnimeTab::m3(const char* name) const {
    return env_.theme.m3(name);
}

TextStyle AnimeTab::textStyle(double pixelSize) const {
    return {env_.theme.fontFamily.main, pixelSize, env_.theme.variableAxes.main};
}

// QtQuick Text metrics: Pango's width, Qt's line height (one line per '\n').
TextSize AnimeTab::measure(const std::string& text, const TextStyle& style) const {
    const double lines = 1 + static_cast<double>(std::count(text.begin(), text.end(), '\n'));
    return {std::ceil(env_.measurer.naturalWidth(text, style) - 1e-6), lines * env_.measurer.lineHeight(style)};
}

TextSize AnimeTab::measureWrapped(const std::string& text, const TextStyle& style, double width, bool markup,
                                  bool wordOnly) const {
    PangoLayout* layout = makeWrappedLayout(env_.measurer.context(), text, style, width, markup, wordOnly);
    PangoRectangle logical;
    pango_layout_get_pixel_extents(layout, nullptr, &logical);
    const int lines = pango_layout_get_line_count(layout);
    g_object_unref(layout);
    return {static_cast<double>(logical.width), lines * env_.measurer.lineHeight(style)};
}

std::string AnimeTab::providerName(const std::string& key) const {
    if (key == "system") return env_.translation.tr("System");
    if (key == "favorites") return env_.translation.tr("Favourites");
    const BooruProvider* provider = findBooruProvider(key);
    return provider ? provider->name : key;
}

void AnimeTab::setPage(const Rect& page, const Rect& window, int scale) {
    page_ = page;
    window_ = window;
    scale_ = std::max(1, scale);
    layout();
    if (restore_) applyRestore();
}

AnimeScroll AnimeTab::scrollState() const {
    if (restore_) return *restore_;  // closed again before it was ever laid out
    return {contentY_, tagScroll_, env_.booru.responses().size()};
}

void AnimeTab::restoreScroll(AnimeScroll state) {
    restore_ = std::move(state);
}

void AnimeTab::applyRestore() {
    if (content_.h <= 0) return;
    const AnimeScroll state = std::move(*restore_);
    restore_.reset();
    const size_t responses = env_.booru.responses().size();
    lastResponseLength_ = responses;
    if (responses < state.responses) return;  // cleared meanwhile: from the top
    for (size_t i = 0; i < state.tagScroll.size() && i < tagScroll_.size(); ++i) tagScroll_[i] = state.tagScroll[i];
    setContentY(state.contentY);
    requestPreviews();  // for the images in view there
}

void AnimeTab::setFocused(bool focused) {
    if (focused_ == focused) return;
    focused_ = focused;
    resetBlink();
}

void AnimeTab::resetBlink() {
    blinkStart_ = Clock::now();
    cursorVisible_ = true;
}

// ------------------------------------------------------------------ layout

AnimeTab::Card AnimeTab::layoutCard(const BooruResponse& response, double width) const {
    const Theme& theme = env_.theme;
    Card card;
    const double colX = kResponsePadding;
    const double colW = width - kResponsePadding * 2;
    double y = kResponsePadding;
    bool first = true;
    const auto advance = [&](double h) {
        y += h;
        first = false;
    };
    const auto gap = [&] {
        if (!first) y += kImageSpacing;
    };

    // Header: provider pill and page number.
    card.providerName = providerName(response.provider);
    const TextSize pill = measure(card.providerName, styledText(theme, card.providerName, theme.pixelSize.large));
    const double pillW = pill.width + 20;
    const double pillH = std::max(pill.height + 10, 30.0);
    card.hasPage = response.page > 0;
    double pageW = 0;
    double pageH = 0;
    if (card.hasPage) {
        card.pageText = replaceArg(env_.translation.tr("Page %1"), "%1", std::to_string(response.page));
        const TextSize t = measure(card.pageText, styledText(theme, card.pageText, theme.pixelSize.smaller));
        pageW = std::max(t.width + 20, 30.0);
        pageH = t.height + 10;
    }
    const double headerH = std::max(pillH, pageH);
    card.pill = {colX, y + (headerH - pillH) / 2, pillW, pillH};
    card.pageLabel = {colX + colW - pageW, y + (headerH - pageH) / 2, pageW, pageH};
    advance(headerH);

    // Tag strip.
    if (!response.tags.empty()) {
        gap();
        double x = 0;
        double h = 0;
        for (const std::string& tag : response.tags) {
            const TextSize t = measure(tag, styledText(theme, tag, theme.pixelSize.small));
            ButtonBox box;
            box.text = tag;
            box.rect = {x, 0, t.width + 16, t.height + 12};
            h = std::max(h, box.rect.h);
            x += box.rect.w + 5;
            card.tags.push_back(std::move(box));
        }
        for (ButtonBox& box : card.tags) box.rect.y = (h - box.rect.h) / 2;
        card.tagStripContent = x - 5;
        card.tagStrip = {colX, y, colW, h};
        advance(h);
    }

    // Message (Layout.margins: 5).
    if (!response.message.empty()) {
        gap();
        const double w = colW - 10;
        double blockY = y + 5;
        for (AnimeMarkdownBlock& block : animeMarkdownBlocks(response.message, theme.fontFamily.monospace,
                                                             m3("m3primary").hex())) {
            if (!card.messageBlocks.empty()) blockY += kAnimeMarkdownBlockGap;
            const double indent = block.listItem ? kAnimeMarkdownListIndent : 0;
            const double bw = std::max(1.0, w - indent);
            const TextSize t = measureWrapped(block.markup, textStyle(theme.pixelSize.small), bw, true, true);
            card.messageBlocks.push_back({{colX + 5 + indent, blockY, bw, t.height}, std::move(block)});
            blockY += t.height;
        }
        const double height = blockY - (y + 5);
        card.message = {colX + 5, y + 5, w, height};
        advance(height + 10);
    }

    // Justified image rows.
    for (const AnimeImageRow& row : packBooruImageRows(response.images, width, 190, kImageSpacing, kResponsePadding)) {
        gap();
        double x = colX;
        const double radius = row.count == 1 ? 50 : theme.rounding.normal;
        for (size_t k = row.first; k < row.first + row.count; ++k) {
            const BooruImage& image = response.images[k];
            const double aspect = image.aspectRatio > 0 ? image.aspectRatio : 1.0;
            ImageBox box;
            box.rect = {x, y, row.height * aspect, row.height};
            box.radius = radius;
            box.fileName = booruPreviewFileName(image.fileUrl.empty() ? image.previewUrl : image.fileUrl);
            x += box.rect.w + kImageSpacing;
            card.images.push_back(std::move(box));
        }
        advance(row.height);
    }

    // Next page button.
    if (card.hasPage) {
        gap();
        const TextSize text = measure("Next page", styledText(theme, "Next page", theme.pixelSize.small));
        const TextSize icon = measure("chevron_right", materialSymbol(theme, theme.pixelSize.larger, 0));
        const double w = text.width + icon.width + 10 + 5;
        card.nextPage = {colX + colW - w, y, w, 30};
        advance(30);
    }
    card.height = y + kResponsePadding;
    return card;
}

void AnimeTab::layoutCards() {
    const auto& responses = env_.booru.responses();
    const double width = content_.w;
    if (width != cardWidth_ || responses.size() < cardCount_) {
        cards_.clear();
        cardWidth_ = width;
    }
    while (cards_.size() < responses.size()) cards_.push_back(layoutCard(responses[cards_.size()], width));
    cardCount_ = responses.size();
    cardTops_.resize(cards_.size());
    tagScroll_.resize(cards_.size(), 0);
    double y = 0;
    for (size_t i = 0; i < cards_.size(); ++i) {
        cardTops_[i] = y;
        y += cards_[i].height + (i + 1 < cards_.size() ? kListSpacing : 0);
    }
    contentHeight_ = y;
}

void AnimeTab::layout() {
    const Theme& theme = env_.theme;
    column_ = {page_.x + kPadding, page_.y + kPadding, page_.w - kPadding * 2, page_.h - kPadding * 2};
    const double w = column_.w;

    // Input container, bottom-up.
    const TextStyle inputStyle = textStyle(theme.pixelSize.small);
    textArea_.w = w - 40 - 5;
    placeholder_ = replaceArg(env_.translation.tr("Enter tags, or \"%1\" for commands"), "%1", "/");
    const double wrapWidth = textArea_.w - 14 - 10;
    const double textH = input_.empty() ? 0 : measureWrapped(input_.text(), inputStyle, wrapWidth).height;
    const double placeholderH = measure(placeholder_, inputStyle).height;
    textHeight_ = std::max(textH, placeholderH);
    textArea_.h = textHeight_ + 20;
    const double rowH = std::max(textArea_.h, 40.0);

    // Controls row.
    const TextSize iconSize = measure("api", materialSymbol(theme, theme.pixelSize.normal, 0));
    const std::string provider = providerName(env_.booru.currentProvider());
    const TextSize nameSize = measure(provider, styledText(theme, provider, theme.pixelSize.smaller));
    const double indicatorW = iconSize.width + 5 + nameSize.width + 8;
    const double indicatorH = std::max(iconSize.height, nameSize.height) + 8;
    const TextSize bulletSize = measure("•", styledText(theme, "•", theme.pixelSize.large));
    const std::string nsfwLabel = env_.translation.tr("Allow NSFW");
    const TextSize nsfwSize = measure(nsfwLabel, styledText(theme, nsfwLabel, theme.pixelSize.smaller));
    const double switchW = 52 * 0.6;
    const double switchH = 32 * 0.6;
    const double nsfwW = 10 + nsfwSize.width + 5 + switchW;
    std::vector<double> commandWidths;
    double commandH = 0;
    for (const char* command : {"/mode", "/clear"}) {
        const TextSize t = measure(command, styledText(theme, command, theme.pixelSize.small));
        commandWidths.push_back(t.width + 16);
        commandH = std::max(commandH, t.height + 12);
    }
    const double controlsH = std::max({indicatorH, bulletSize.height, commandH, switchH});
    const double inputH = std::max(rowH + 5 + controlsH + 5 + 5, 45.0);
    inputBox_ = {column_.x, column_.bottom() - inputH, w, inputH};
    textArea_.x = inputBox_.x;
    textArea_.y = inputBox_.y + 5;
    sendButton_ = {inputBox_.right() - 5 - 40, inputBox_.y + 5, 40, 40};
    const double controlsY = inputBox_.bottom() - 5 - controlsH;
    double x = inputBox_.x + 5;
    indicator_ = {x, controlsY + (controlsH - indicatorH) / 2, indicatorW, indicatorH};
    x += indicatorW + 5;
    bullet_ = {x, controlsY + (controlsH - bulletSize.height) / 2, bulletSize.width, bulletSize.height};
    x += bulletSize.width + 5;
    nsfwArea_ = {x, controlsY, nsfwW, controlsH};
    nsfwText_ = {x + 10, controlsY + (controlsH - nsfwSize.height) / 2, nsfwSize.width, nsfwSize.height};
    nsfwSwitch_ = {x + 10 + nsfwSize.width + 5, controlsY + (controlsH - switchH) / 2, switchW, switchH};
    commandButtons_.clear();
    double right = inputBox_.right() - 5;
    // ButtonGroup.contentWidth also counts the Repeater as a child, adding one
    // more 5 px spacing; the first button (Layout.fillWidth while clickIndex
    // is -1) takes it.
    commandWidths[0] += 5;
    const double groupW = commandWidths[0] + 5 + commandWidths[1];
    double cx = right - groupW;
    for (double cw : commandWidths) {
        commandButtons_.push_back({cx, controlsY + (controlsH - commandH) / 2, cw, commandH});
        cx += cw + 5;
    }

    double bottom = inputBox_.y;

    // Tag suggestions (FlowButtonGroup).
    suggestionRects_.clear();
    suggestionsBox_ = {};
    if (!suggestions_.empty() && !input_.empty()) {
        struct Item {
            double w;
            double h;
        };
        std::vector<Item> items;
        for (size_t i = 0; i < suggestions_.size() && i < kMaxSuggestionsShown; ++i) {
            const AnimeSuggestion& s = suggestions_[i];
            const std::string& label = s.displayName.empty() ? s.name : s.displayName;
            const TextSize n = measure(label, styledText(theme, label, theme.pixelSize.small));
            double cw = n.width;
            double ch = n.height;
            if (!s.count.empty()) {
                const TextSize c = measure(s.count, styledText(theme, s.count, theme.pixelSize.smaller));
                cw += 5 + c.width;
                ch = std::max(ch, c.height);
            }
            items.push_back({cw + 16, ch + 12});
        }
        // Flow: wrap at the column width.
        std::vector<Rect> rects;
        double fx = 0;
        double fy = 0;
        double lineH = 0;
        for (const Item& item : items) {
            if (fx > 0 && fx + item.w > w) {
                fx = 0;
                fy += lineH + 5;
                lineH = 0;
            }
            rects.push_back({fx, fy, item.w, item.h});
            fx += item.w + 5;
            lineH = std::max(lineH, item.h);
        }
        const double flowH = fy + lineH;
        suggestionsBox_ = {column_.x, bottom - kPadding - flowH, w, flowH};
        for (Rect r : rects) {
            r.x += suggestionsBox_.x;
            r.y += suggestionsBox_.y;
            suggestionRects_.push_back(r);
        }
        bottom = suggestionsBox_.y;
    }

    // DescriptionBox.
    description_ = {};
    descriptionText_.clear();
    if (selectedSuggestion_ >= 0 && selectedSuggestion_ < static_cast<int>(suggestions_.size())) {
        descriptionText_ = suggestions_[static_cast<size_t>(selectedSuggestion_)].description;
    }
    if (!descriptionText_.empty()) {
        const bool arrows = suggestions_.size() > 1;
        const TextStyle keyStyle{theme.fontFamily.monospace, static_cast<double>(theme.pixelSize.smaller), ""};
        double keysW = 0;
        double keysH = 0;
        std::vector<std::string> keys;
        if (arrows) keys = {"↑", "↓"};
        keys.push_back("Tab");
        for (const std::string& k : keys) {
            const TextSize t = measure(k, keyStyle);
            keysW += t.width + 12 + 2 + 4;
            keysH = std::max(keysH, t.height + 2 + 2 + 2);
        }
        if (arrows) {
            const std::string orText = env_.translation.tr("or");
            const TextSize t = measure(orText, styledText(theme, orText, theme.pixelSize.smaller));
            keysW += t.width + 4;
            keysH = std::max(keysH, t.height);
        }
        const double textW = std::max(1.0, w - 20 - keysW);
        const TextSize t = measureWrapped(descriptionText_, textStyle(theme.pixelSize.smaller), textW);
        const double h = std::max(t.height, keysH) + 10;
        description_ = {column_.x, bottom - kPadding - h, w, h};
        bottom = description_.y;
    }

    content_ = {column_.x, column_.y, w, std::max(0.0, bottom - kPadding - column_.y)};
    layoutCards();
    setContentY(contentY_);
}

double AnimeTab::maxContentY() const {
    return std::max(0.0, contentHeight_ - content_.h);
}

bool AnimeTab::atYBeginning() const {
    return contentY_ <= 0.5;
}

bool AnimeTab::atYEnd() const {
    return contentY_ >= maxContentY() - 0.5;
}

void AnimeTab::setContentY(double y) {
    contentY_ = std::clamp(y, 0.0, maxContentY());
}

void AnimeTab::scrollTo(double y) {
    const double before = contentY_;
    setContentY(y);
    if (contentY_ != before) {
        requestPreviews();
        host_.redraw();
    }
}

Rect AnimeTab::cardRect(size_t response) const {
    return {content_.x, content_.y + cardTops_[response] - contentY_, content_.w, cards_[response].height};
}

Rect AnimeTab::imageRect(size_t response, size_t image) const {
    const Rect card = cardRect(response);
    Rect r = cards_[response].images[image].rect;
    r.x += card.x;
    r.y += card.y;
    return r;
}

std::optional<AnimeTab::MenuGeometry> AnimeTab::menuFor(size_t response, size_t image) const {
    const auto& responses = env_.booru.responses();
    if (response >= responses.size() || image >= responses[response].images.size()) return std::nullopt;
    const BooruImage& data = responses[response].images[image];
    const Theme& theme = env_.theme;
    MenuGeometry menu;
    menu.items.push_back(env_.translation.tr("Open file link"));
    menu.actions.push_back(0);
    if (!data.source.empty()) {
        menu.items.push_back(replaceArg(env_.translation.tr("Go to source (%1)"), "%1", animeUrlDomain(data.source)));
        menu.actions.push_back(1);
    }
    menu.items.push_back(env_.translation.tr("Download"));
    menu.actions.push_back(2);
    double width = 0;
    for (const std::string& item : menu.items) {
        width = std::max(width, measure(item, styledText(theme, item, theme.pixelSize.small)).width + 28);
    }
    const Rect img = imageRect(response, image);
    const double radius = cards_[response].images[image].radius;
    const double margin = std::max(radius - 15, 8.0);
    const double buttonBottom = img.y + margin + 30;
    const double h = static_cast<double>(menu.items.size()) * 36 + theme.rounding.small * 2;
    menu.rect = {img.right() - 8 - width, buttonBottom + 8, width, h};
    return menu;
}

std::vector<AnimeTab::VisibleImage> AnimeTab::visibleImages() const {
    std::vector<VisibleImage> out;
    for (size_t r = 0; r < cards_.size(); ++r) {
        const Rect card = cardRect(r);
        if (card.bottom() < content_.y || card.y > content_.bottom()) continue;
        for (size_t i = 0; i < cards_[r].images.size(); ++i) {
            const Rect img = imageRect(r, i);
            if (img.bottom() < content_.y || img.y > content_.bottom()) continue;
            out.push_back({r, i, img});
        }
    }
    return out;
}

// ------------------------------------------------------------------ previews

void AnimeTab::requestPreviews() {
    const auto& responses = env_.booru.responses();
    const double top = content_.y - kCacheBuffer;
    const double bottom = content_.bottom() + kCacheBuffer;
    for (size_t r = 0; r < cards_.size() && r < responses.size(); ++r) {
        const Rect card = cardRect(r);
        if (card.bottom() < top || card.y > bottom) continue;
        const BooruResponse& response = responses[r];
        for (size_t i = 0; i < cards_[r].images.size() && i < response.images.size(); ++i) {
            const Rect img = imageRect(r, i);
            if (img.bottom() < top || img.y > bottom) continue;
            const BooruImage& image = response.images[i];
            const std::string& origin = image.provider.empty() ? response.provider : image.provider;
            PreviewStore::Source source;
            if (origin == "gelbooru") {  // curlDownload
                const BooruProvider* p = findBooruProvider(origin);
                source.referer = p ? p->url : std::string{};
            }
            // BooruImage's own curl for the manual providers; Qt's network stack otherwise.
            source.userAgent = manualDownloadProvider(origin) ? std::string{} : std::string("Mozilla/5.0");
            if (!image.previewUrl.empty()) source.urls.push_back(image.previewUrl);
            if (!image.sampleUrl.empty() && image.sampleUrl != image.previewUrl) source.urls.push_back(image.sampleUrl);
            env_.previews.request(cards_[r].images[i].fileName, source);
        }
    }
}

// ------------------------------------------------------------------ input

void AnimeTab::setSuggestions(std::vector<AnimeSuggestion> list) {
    suggestions_ = std::move(list);
    selectedSuggestion_ = 0;  // the Repeater model resets selectedIndex
}

void AnimeTab::textChanged() {
    resetBlink();
    const AnimeTextChange change = animeTextChanged(input_.text(), env_.translation);
    switch (change.action) {
        case AnimeTextChange::Action::Clear:
            suggestionQuery_.clear();
            setSuggestions({});
            searchDue_.reset();
            break;
        case AnimeTextChange::Action::Set:
            suggestionQuery_ = change.query;
            setSuggestions(change.suggestions);
            searchDue_.reset();
            break;
        case AnimeTextChange::Action::Debounce:
            searchDue_ = Clock::now() + std::chrono::milliseconds(kTagSuggestionDelayMs);
            break;
    }
    layout();
    host_.redraw();
}

void AnimeTab::setText(const std::string& text) {
    input_.setText(text);
    input_.setCursor(text.size());
    textChanged();
}

void AnimeTab::tagSuggestion(const std::string& query, const std::vector<BooruTag>& tags) {
    suggestionQuery_ = query;
    std::vector<AnimeSuggestion> list;
    for (const BooruTag& tag : tags) {
        AnimeSuggestion s;
        s.name = tag.name;
        s.count = tag.count;
        list.push_back(std::move(s));
    }
    setSuggestions(std::move(list));
    layout();
    host_.redraw();
}

void AnimeTab::acceptSelectedTag() {
    const size_t shown = std::min(suggestions_.size(), kMaxSuggestionsShown);
    if (selectedSuggestion_ < 0 || static_cast<size_t>(selectedSuggestion_) >= shown) return;
    setText(animeAcceptTag(input_.text(), suggestions_[static_cast<size_t>(selectedSuggestion_)].name));
}

void AnimeTab::appendTag(const std::string& tag) {
    std::string text = input_.text();
    if (!text.empty()) text += " ";
    setText(text + tag);
}

void AnimeTab::handleInput(const std::string& text) {
    env_.booru.handleInput(text);
    runningRequestsChanged();
}

void AnimeTab::accept() {
    const std::string text = input_.text();
    input_.clear();
    textChanged();
    handleInput(text);
}

void AnimeTab::clearResponses() {
    env_.booru.clearResponses();
}

void AnimeTab::paste(const std::string& text) {
    std::string clean;
    for (char c : text) {
        if (c != '\r') clean.push_back(c);
    }
    if (clean.empty()) return;
    input_.insert(clean);
    textChanged();
}

bool AnimeTab::key(uint32_t keysym, const std::string& utf8, KeyModifiers mods) {
    // tagInputField Keys.onPressed.
    switch (keysym) {
        case XKB_KEY_Tab:
            acceptSelectedTag();
            return true;
        case XKB_KEY_Up:
            selectedSuggestion_ = std::max(0, selectedSuggestion_ - 1);
            layout();
            host_.redraw();
            return true;
        case XKB_KEY_Down:
            selectedSuggestion_ = std::min(static_cast<int>(suggestions_.size()) - 1, selectedSuggestion_ + 1);
            layout();
            host_.redraw();
            return true;
        case XKB_KEY_Return:
        case XKB_KEY_KP_Enter:
            if (mods.shift) {
                input_.insert("\n");
                textChanged();
            } else {
                accept();
            }
            return true;
        default:
            break;
    }

    // The TextArea's own editing keys.
    bool edited = false;
    bool moved = false;
    switch (keysym) {
        case XKB_KEY_BackSpace:
            edited = mods.ctrl ? input_.deleteWordBackward() : input_.backspace();
            moved = true;
            break;
        case XKB_KEY_Delete:
        case XKB_KEY_KP_Delete:
            edited = mods.ctrl ? input_.deleteWordForward() : input_.deleteForward();
            moved = true;
            break;
        case XKB_KEY_Left:
        case XKB_KEY_KP_Left:
            mods.ctrl ? input_.moveWordLeft() : input_.moveLeft();
            moved = true;
            break;
        case XKB_KEY_Right:
        case XKB_KEY_KP_Right:
            mods.ctrl ? input_.moveWordRight() : input_.moveRight();
            moved = true;
            break;
        case XKB_KEY_Home:
        case XKB_KEY_KP_Home:
            mods.ctrl ? input_.setCursor(0) : input_.moveHome();
            moved = true;
            break;
        case XKB_KEY_End:
        case XKB_KEY_KP_End:
            mods.ctrl ? input_.setCursor(input_.text().size()) : input_.moveEnd();
            moved = true;
            break;
        default:
            break;
    }
    if (edited) {
        textChanged();
        return true;
    }
    if (moved) {
        resetBlink();
        host_.redraw();
        return true;
    }
    if (mods.ctrl && !mods.shift && !mods.alt && (keysym == XKB_KEY_v || keysym == XKB_KEY_V)) {
        if (host_.requestPaste) host_.requestPaste();
        return true;
    }
    if (mods.shift && !mods.ctrl && !mods.alt && keysym == XKB_KEY_Insert) {
        if (host_.requestPaste) host_.requestPaste();
        return true;
    }
    if (!mods.ctrl && !mods.alt && !utf8.empty() && static_cast<unsigned char>(utf8[0]) >= 0x20 && utf8[0] != 0x7f) {
        input_.insert(utf8);
        textChanged();
        return true;
    }

    // Anime root Keys.onPressed.
    const bool noModifier = !mods.ctrl && !mods.shift && !mods.alt && !mods.super;
    if (noModifier && keysym == XKB_KEY_Page_Up) {
        if (atYBeginning()) return false;
        scrollTo(std::max(0.0, contentY_ - content_.h / 2));
        return true;
    }
    if (noModifier && keysym == XKB_KEY_Page_Down) {
        if (atYEnd()) return false;
        scrollTo(std::min(contentHeight_, contentY_ + content_.h / 2));
        return true;
    }
    if (mods.ctrl && mods.shift && (keysym == XKB_KEY_O || keysym == XKB_KEY_o)) {
        clearResponses();
        return true;
    }
    return false;
}

// ------------------------------------------------------------------ service events

void AnimeTab::responsesChanged() {
    const auto& responses = env_.booru.responses();
    layoutCards();
    // booruResponseListView.onResponsesChanged
    if (responses.size() > lastResponseLength_) {
        if (lastResponseLength_ > 0 && responses[lastResponseLength_].provider != "system") {
            contentY_ += kScrollOnNewResponse;
        }
        lastResponseLength_ = responses.size();
    }
    if (responses.empty()) {
        openMenus_.clear();
        tagsShown_.reset();
        tagScroll_.clear();
        env_.previews.cancelDownloads();
        env_.previews.dropDecoded();  // /clear frees every decoded preview
    }
    for (auto it = openMenus_.begin(); it != openMenus_.end();) {
        it = it->first >= responses.size() ? openMenus_.erase(it) : std::next(it);
    }
    layout();
    runningRequestsChanged();
    requestPreviews();
    host_.redraw();
}

void AnimeTab::runningRequestsChanged() {
    if (env_.booru.runningRequests() == 0) pullLoading_ = false;
    const bool loading = pullLoading_ || env_.booru.runningRequests() > 0;
    if (loading && !loadingActive_) loadingStart_ = Clock::now();
    loadingActive_ = loading;
}

// ------------------------------------------------------------------ timers

bool AnimeTab::animating() const {
    if (fx_.running()) return true;
    if (!loadingActive_) return false;
    const double norm = drag_ == Drag::List ? std::max(0.0, 1 - std::exp(-overshoot_ / 50)) : 0;
    return pullLoading_ || norm > 0;
}

int AnimeTab::timeoutMs(Clock::time_point now) const {
    int timeout = -1;
    const auto consider = [&](Clock::time_point due) {
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(due - now).count();
        const int value = static_cast<int>(std::max<long long>(0, ms) + 1);
        if (timeout < 0 || value < timeout) timeout = value;
    };
    if (searchDue_) consider(*searchDue_);
    if (focused_) {
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - blinkStart_).count();
        if (elapsed < kBlinkStopMs) consider(blinkStart_ + std::chrono::milliseconds((elapsed / kBlinkMs + 1) * kBlinkMs));
    }
    return timeout;
}

void AnimeTab::tick(Clock::time_point now) {
    if (searchDue_ && now >= *searchDue_) {
        searchDue_.reset();
        const std::vector<std::string> words = animeWords(input_.text());
        env_.booru.triggerTagSearch(words.back());
    }
    if (focused_) {
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - blinkStart_).count();
        const bool visible = elapsed >= kBlinkStopMs || (elapsed / kBlinkMs) % 2 == 0;
        if (visible != cursorVisible_) {
            cursorVisible_ = visible;
            host_.redraw();
        }
    }
}

// ------------------------------------------------------------------ pointer

AnimeTab::Hit AnimeTab::hitTest(double x, double y) const {
    Hit hit;
    if (content_.contains(x, y)) {
        // ScrollToBottomButton (z 3).
        if (!atYEnd() && !cards_.empty()) {
            const Theme& theme = env_.theme;
            const TextSize icon = measure("arrow_downward", materialSymbol(theme, theme.pixelSize.larger, 0));
            const std::string label = env_.translation.tr("Scroll to Bottom");
            const TextSize text = measure(label, styledText(theme, label, theme.pixelSize.smallie));
            const double w = icon.width + 4 + text.width + 16;
            const double h = std::max(icon.height, text.height) + 8;
            const Rect button{content_.cx() - w / 2, content_.bottom() - 10 - h, w, h};
            if (button.contains(x, y)) return {HitKind::ScrollToBottom};
        }
        if (contentHeight_ > content_.h && x >= content_.right() - 8) return {HitKind::ScrollBar};
        // Open context menus sit above their image.
        for (const auto& [r, i] : openMenus_) {
            const auto menu = menuFor(r, i);
            if (!menu || !menu->rect.contains(x, y)) continue;
            const double top = menu->rect.y + env_.theme.rounding.small;
            const int item = static_cast<int>(std::floor((y - top) / 36));
            if (item >= 0 && item < static_cast<int>(menu->items.size())) {
                return {HitKind::MenuItem, r, i, static_cast<size_t>(menu->actions[static_cast<size_t>(item)])};
            }
            return {HitKind::List};
        }
        for (size_t r = 0; r < cards_.size(); ++r) {
            const Rect card = cardRect(r);
            if (!card.contains(x, y)) continue;
            const Card& c = cards_[r];
            const double lx = x - card.x;
            const double ly = y - card.y;
            if (c.tagStrip.contains(lx, ly)) {
                const double sx = lx - c.tagStrip.x + tagScroll_[r];
                for (size_t t = 0; t < c.tags.size(); ++t) {
                    const Rect& b = c.tags[t].rect;
                    if (sx >= b.x && sx < b.right() && ly - c.tagStrip.y >= b.y && ly - c.tagStrip.y < b.bottom()) {
                        return {HitKind::TagButton, r, t};
                    }
                }
                return {HitKind::List, r};
            }
            if (c.message.contains(lx, ly)) return {HitKind::Message, r};
            for (size_t i = 0; i < c.images.size(); ++i) {
                const ImageBox& box = c.images[i];
                if (!box.rect.contains(lx, ly)) continue;
                const double margin = std::max(box.radius - 15, 8.0);
                const Rect menuButton{box.rect.right() - margin - 30, box.rect.y + margin, 30, 30};
                if (menuButton.contains(lx, ly)) return {HitKind::ImageMenuButton, r, i};
                const Rect heart{menuButton.x - 34, menuButton.y, 30, 30};
                if (heart.contains(lx, ly)) return {HitKind::FavoriteButton, r, i};
                return {HitKind::Image, r, i};
            }
            if (c.hasPage && c.nextPage.contains(lx, ly)) return {HitKind::NextPage, r};
            return {HitKind::List, r};
        }
        return {HitKind::List};
    }
    for (size_t i = 0; i < suggestionRects_.size(); ++i) {
        if (suggestionRects_[i].contains(x, y)) return {HitKind::Suggestion, 0, i};
    }
    if (inputBox_.contains(x, y)) {
        if (sendButton_.contains(x, y)) return {HitKind::SendButton};
        for (size_t i = 0; i < commandButtons_.size(); ++i) {
            if (commandButtons_[i].contains(x, y)) return {HitKind::CommandButton, 0, i};
        }
        if (nsfwArea_.contains(x, y)) return {HitKind::NsfwToggle};
        if (indicator_.contains(x, y)) return {HitKind::Indicator};
        if (x < sendButton_.x && y < textArea_.bottom()) return {HitKind::TextArea};
    }
    return hit;
}

bool AnimeTab::hovered(HitKind kind, size_t response, size_t index) const {
    return pointerInside_ && drag_ == Drag::None && hover_.kind == kind && hover_.response == response
        && hover_.index == index;
}

bool AnimeTab::pressedOn(HitKind kind, size_t response, size_t index) const {
    return pressActive_ && drag_ == Drag::None && pressed_.kind == kind && pressed_.response == response
        && pressed_.index == index && hover_ == pressed_;
}

bool AnimeTab::heldOn(HitKind kind, size_t response, size_t index) const {
    return pressActive_ && drag_ == Drag::None && pressed_.kind == kind && pressed_.response == response
        && pressed_.index == index;
}

void AnimeTab::pointerMotion(double x, double y) {
    pointerX_ = x;
    pointerY_ = y;
    pointerInside_ = true;
    if (pressActive_ && drag_ == Drag::None && (pressed_.kind == HitKind::List || pressed_.kind == HitKind::TagButton
                                                || pressed_.kind == HitKind::Image || pressed_.kind == HitKind::Message
                                                || pressed_.kind == HitKind::NextPage
                                                || pressed_.kind == HitKind::ImageMenuButton
                                                || pressed_.kind == HitKind::FavoriteButton)) {
        // Flickable steals the press once it moves past the drag threshold.
        const double dx = x - pressX_;
        const double dy = y - pressY_;
        const bool inStrip = pressed_.kind == HitKind::TagButton
                          || (pressed_.kind == HitKind::List && pressed_.response < cards_.size() && [&] {
                                 const Rect card = cardRect(pressed_.response);
                                 Rect strip = cards_[pressed_.response].tagStrip;
                                 strip.x += card.x;
                                 strip.y += card.y;
                                 return strip.contains(pressX_, pressY_);
                             }());
        if (inStrip && std::abs(dx) > kDragThreshold && std::abs(dx) > std::abs(dy)) {
            drag_ = Drag::Tags;
        } else if (std::abs(dy) > kDragThreshold) {
            drag_ = Drag::List;
            pressY_ = y;  // the drag starts here
            pressContentY_ = contentY_;
        }
    }
    if (drag_ == Drag::List) {
        // DragOverBounds: past either end the content follows at half rate.
        double target = pressContentY_ - (y - pressY_);
        const double maxY = maxContentY();
        if (target < 0) target /= 2;
        if (target > maxY) target = maxY + (target - maxY) / 2;
        overshoot_ = target > maxY ? target - maxY : (target < 0 ? target : 0);
        contentY_ = target;
        requestPreviews();
        host_.redraw();
        return;
    }
    if (drag_ == Drag::Tags) {
        const Card& card = cards_[pressed_.response];
        const double maxScroll = std::max(0.0, card.tagStripContent - card.tagStrip.w);
        tagScroll_[pressed_.response] = std::clamp(pressTagScroll_ - (x - pressX_), 0.0, maxScroll);
        host_.redraw();
        return;
    }
    if (drag_ == Drag::ScrollBar) {
        const double track = content_.h - env_.theme.rounding.normal * 2;
        if (track > 0 && contentHeight_ > 0) scrollTo(pressContentY_ + (y - pressY_) * contentHeight_ / track);
        return;
    }
    const Hit hit = hitTest(x, y);
    const bool scrollbarWas = hover_.kind == HitKind::ScrollBar;
    if (hit != hover_) {
        hover_ = hit;
        // QML: hovering a suggestion selects it.
        if (hit.kind == HitKind::Suggestion && selectedSuggestion_ != static_cast<int>(hit.index)) {
            selectedSuggestion_ = static_cast<int>(hit.index);
            layout();
        }
        host_.redraw();
    } else if (scrollbarWas) {
        host_.redraw();
    }
}

void AnimeTab::pointerLeave() {
    pointerInside_ = false;
    pointerX_ = pointerY_ = -1;
    if (drag_ == Drag::None) pressActive_ = false;
    if (hover_.kind != HitKind::None) {
        hover_ = {};
        host_.redraw();
    }
}

void AnimeTab::pointerButton(double x, double y, uint32_t button, bool pressed) {
    if (pressed) {
        if (button == BTN_RIGHT) {
            pointerMotion(x, y);
            const Hit hit = hitTest(x, y);
            const bool onImage = hit.kind == HitKind::Image || hit.kind == HitKind::ImageMenuButton
                              || hit.kind == HitKind::FavoriteButton;
            const auto key = std::make_pair(hit.response, hit.index);
            if (onImage && tagsShown_ != key) tagsShown_ = key;
            else tagsShown_.reset();
            host_.redraw();
            return;
        }
        if (button != BTN_LEFT) return;
        tagsShown_.reset();
        pointerMotion(x, y);
        pressed_ = hitTest(x, y);
        pressActive_ = true;
        pressX_ = x;
        pressY_ = y;
        pressContentY_ = contentY_;
        pressTagScroll_ = pressed_.response < tagScroll_.size() ? tagScroll_[pressed_.response] : 0;
        drag_ = Drag::None;
        overshoot_ = 0;
        switch (pressed_.kind) {
            // downAction / onPressed handlers act on press.
            case HitKind::ScrollToBottom:
                scrollTo(maxContentY());
                break;
            case HitKind::ScrollBar:
                drag_ = Drag::ScrollBar;
                break;
            case HitKind::NsfwToggle:
                if (env_.booru.currentProvider() != "zerochan") {
                    env_.persistent.set("booru.allowNsfw", !env_.persistent.getBool("booru.allowNsfw", false));
                }
                break;
            case HitKind::CommandButton:
                if (pressed_.index == 0) {
                    setText("/mode ");
                } else {
                    handleInput("/clear");
                    input_.clear();
                    textChanged();
                }
                break;
            case HitKind::TextArea:
                setCursorFromPoint(x, y);
                break;
            default:
                break;
        }
        host_.redraw();
        return;
    }
    if (button != BTN_LEFT || !pressActive_) return;
    pressActive_ = false;
    const Drag drag = drag_;
    drag_ = Drag::None;
    if (drag == Drag::List) {
        // onDragEnded: pull to load more.
        if (overshoot_ > kPullLoadingGap) {
            pullLoading_ = true;
            handleInput("/next");
        }
        overshoot_ = 0;
        setContentY(contentY_);  // rebound
        runningRequestsChanged();
        requestPreviews();
        host_.redraw();
        return;
    }
    if (drag != Drag::None) {
        host_.redraw();
        return;
    }
    const Hit release = hitTest(x, y);
    if (release == pressed_) activate(release, x, y);
    host_.redraw();
}

void AnimeTab::scroll(double dx, double dy, bool wheel) {
    if (!content_.contains(pointerX_, pointerY_) || drag_ != Drag::None) return;
    tagsShown_.reset();
    const Hit hit = hitTest(pointerX_, pointerY_);
    if (dx != 0 && hit.response < cards_.size() && (hit.kind == HitKind::TagButton || hit.kind == HitKind::List)) {
        const Card& card = cards_[hit.response];
        const Rect cr = cardRect(hit.response);
        Rect strip = card.tagStrip;
        strip.x += cr.x;
        strip.y += cr.y;
        if (strip.contains(pointerX_, pointerY_)) {
            const double maxScroll = std::max(0.0, card.tagStripContent - card.tagStrip.w);
            tagScroll_[hit.response] =
                std::clamp(tagScroll_[hit.response] + (wheel ? dx * kWheelStep : dx), 0.0, maxScroll);
            host_.redraw();
        }
    }
    if (dy != 0) scrollTo(contentY_ + (wheel ? dy * kWheelStep : dy));
}

void AnimeTab::setCursorFromPoint(double x, double y) {
    const TextStyle style = textStyle(env_.theme.pixelSize.small);
    PangoLayout* layout = makeWrappedLayout(env_.measurer.context(), input_.text(), style, textArea_.w - 14 - 10);
    int index = 0;
    int trailing = 0;
    pango_layout_xy_to_index(layout, static_cast<int>((x - textArea_.x - 14) * PANGO_SCALE),
                             static_cast<int>((y - textArea_.y - 10) * PANGO_SCALE), &index, &trailing);
    const char* text = pango_layout_get_text(layout);
    const char* at = text + index;
    for (int t = 0; t < trailing && *at; ++t) at = g_utf8_next_char(at);
    input_.setCursor(static_cast<size_t>(at - text));
    g_object_unref(layout);
    resetBlink();
}

void AnimeTab::openLink(size_t response, double x, double y) {
    const Card& card = cards_[response];
    const Rect cr = cardRect(response);
    const Card::MessageBlock* hit = nullptr;
    for (const Card::MessageBlock& mb : card.messageBlocks) {
        if (!mb.block.links.empty() && mb.rect.contains(x - cr.x, y - cr.y)) hit = &mb;
    }
    if (!hit) return;
    PangoLayout* layout = makeWrappedLayout(env_.measurer.context(), hit->block.markup,
                                            textStyle(env_.theme.pixelSize.small), hit->rect.w, true, true);
    int index = 0;
    int trailing = 0;
    const bool inside = pango_layout_xy_to_index(layout, static_cast<int>((x - cr.x - hit->rect.x) * PANGO_SCALE),
                                                 static_cast<int>((y - cr.y - hit->rect.y) * PANGO_SCALE), &index,
                                                 &trailing);
    g_object_unref(layout);
    if (!inside) return;
    for (const AnimeMarkdownLink& link : hit->block.links) {
        if (index >= link.start && index < link.end) {
            if (isWebUrl(link.url)) host_.spawn({"xdg-open", link.url});  // Qt.openUrlExternally
            host_.closeSidebar();
            return;
        }
    }
}

void AnimeTab::activate(const Hit& hit, double x, double y) {
    switch (hit.kind) {
        case HitKind::SendButton:
            if (!input_.empty()) accept();
            break;
        case HitKind::Suggestion:
            if (hit.index < suggestions_.size()) setText(animeAcceptTag(input_.text(), suggestions_[hit.index].name));
            break;
        case HitKind::TagButton: {
            const auto& responses = env_.booru.responses();
            if (hit.response < responses.size() && hit.index < responses[hit.response].tags.size()) {
                appendTag(responses[hit.response].tags[hit.index]);
            }
            break;
        }
        case HitKind::NextPage: {
            const auto& responses = env_.booru.responses();
            if (hit.response >= responses.size()) break;
            const BooruResponse& r = responses[hit.response];
            std::string text;
            for (size_t i = 0; i < r.tags.size(); ++i) text += (i ? " " : "") + r.tags[i];
            setText(text + " " + std::to_string(r.page + 1));
            accept();
            break;
        }
        case HitKind::ImageMenuButton: {
            const auto key = std::make_pair(hit.response, hit.index);
            if (!openMenus_.erase(key)) openMenus_.insert(key);
            break;
        }
        case HitKind::FavoriteButton: {
            const auto& responses = env_.booru.responses();
            if (hit.response < responses.size() && hit.index < responses[hit.response].images.size()) {
                env_.booru.toggleFavorite(responses[hit.response].provider, responses[hit.response].images[hit.index]);
            }
            break;
        }
        case HitKind::MenuItem:
            openMenus_.erase({hit.response, hit.index});
            menuAction(hit.response, hit.index, static_cast<int>(hit.sub));
            break;
        case HitKind::Image:
            imageClicked(hit.response, hit.index);
            break;
        case HitKind::Message:
            openLink(hit.response, x, y);
            break;
        default:
            break;
    }
}

// Hyprland.dispatch("keyword cursor:no_warps ...") around these is dropped:
// `keyword` is not a dispatcher with the Lua config (see PLAN.md).
void AnimeTab::imageClicked(size_t response, size_t image) {
    const auto& responses = env_.booru.responses();
    if (response >= responses.size() || image >= responses[response].images.size()) return;
    const BooruResponse& r = responses[response];
    const BooruImage& data = r.images[image];
    const std::string& origin = data.provider.empty() ? r.provider : data.provider;
    if (!isWebUrl(data.fileUrl)) return;
    if (animeIsVideo(data.fileExt)) {
        std::string url = data.fileUrl;
        if (url.find("gelbooru.com") != std::string::npos) {
            url = "https://gelbooru.com/index.php?page=post&s=view&id=" + data.id;
        }
        host_.spawn({"mpv", url});
        return;
    }
    const BooruProvider* provider = findBooruProvider(origin);
    const std::string referer = origin == "gelbooru" && provider ? provider->url : std::string{};
    // curl -sSL file_url [-H Referer] | swappy -f -   (arguments passed positionally, never spliced)
    std::string script = "curl -sSL --proto '=http,https' --proto-redir '=http,https' "
                         "--max-time 120 --max-filesize 268435456 \"$1\"";
    if (!referer.empty()) script += " -H \"Referer: $2\"";
    script += " | swappy -f -";
    host_.spawn({"bash", "-c", script, "bash", data.fileUrl, referer});
}

void AnimeTab::menuAction(size_t response, size_t image, int action) {
    const auto& responses = env_.booru.responses();
    if (response >= responses.size() || image >= responses[response].images.size()) return;
    const BooruResponse& r = responses[response];
    const BooruImage& data = r.images[image];
    switch (action) {
        case 0:
            if (isWebUrl(data.fileUrl)) host_.spawn({"xdg-open", animeFileLink(data.fileUrl)});
            break;
        case 1:
            if (isWebUrl(data.source)) host_.spawn({"xdg-open", data.source});
            break;
        case 2: {
            if (!isWebUrl(data.fileUrl)) break;
            const BooruProvider* provider = findBooruProvider(data.provider.empty() ? r.provider : data.provider);
            const std::string target = data.isNsfw ? env_.nsfwDownloadDir : env_.downloadDir;
            const std::string fileName = booruPreviewFileName(data.fileUrl);
            // mkdir -p target && curl file_url -H Referer -o target/fileName && notify-send ...
            // (the QML's notification names downloadPath even for NSFW files; kept)
            host_.spawn({"bash", "-c",
                         "mkdir -p \"$1\" && curl -sSL --proto '=http,https' --proto-redir '=http,https' "
                         "--max-time 120 --max-filesize 536870912 \"$2\" "
                         "-H \"Referer: $3\" -o \"$1/$4\" && notify-send \"$5\" \"$6/$4\" -a 'Shell'",
                         "bash", target, data.fileUrl, provider ? provider->url : std::string{}, fileName,
                         env_.translation.tr("Download complete"), env_.downloadDir});
            break;
        }
        default:
            break;
    }
}

// ------------------------------------------------------------------ introspection

std::string AnimeTab::summary() const {
    std::ostringstream out;
    out << "text=" << input_.text() << "\n"
        << "cursor=" << input_.cursor() << "\n"
        << "suggestions=" << suggestions_.size() << " selected=" << selectedSuggestion_ << "\n";
    for (size_t i = 0; i < suggestions_.size() && i < kMaxSuggestionsShown; ++i) {
        out << "- " << suggestions_[i].name;
        if (!suggestions_[i].count.empty()) out << " (" << suggestions_[i].count << ")";
        out << "\n";
    }
    out << "content=" << static_cast<int>(content_.x) << "," << static_cast<int>(content_.y) << " "
        << static_cast<int>(content_.w) << "x" << static_cast<int>(content_.h) << "\n"
        << "input=" << static_cast<int>(inputBox_.x) << "," << static_cast<int>(inputBox_.y) << " "
        << static_cast<int>(inputBox_.w) << "x" << static_cast<int>(inputBox_.h) << "\n"
        << "contentY=" << static_cast<int>(contentY_) << " contentHeight=" << static_cast<int>(contentHeight_) << "\n"
        << "pullLoading=" << (pullLoading_ ? "true" : "false") << "\n"
        << "visibleImages=" << visibleImages().size() << "\n"
        << "decodedPreviews=" << env_.previews.decodedCount() << " bytes=" << env_.previews.decodedBytes() << "\n"
        << "downloads active=" << env_.previews.activeDownloads() << " queued=" << env_.previews.queuedDownloads()
        << "\n";
    for (const VisibleImage& v : visibleImages()) {
        out << "image " << v.response << ":" << v.image << " " << static_cast<int>(v.rect.x) << ","
            << static_cast<int>(v.rect.y) << " " << static_cast<int>(v.rect.w) << "x" << static_cast<int>(v.rect.h)
            << (openMenus_.count({v.response, v.image}) ? " menu" : "") << "\n";
    }
    return out.str();
}

}  // namespace codenamemeep
