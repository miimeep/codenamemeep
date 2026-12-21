// NotificationUtils.qml, and the HTML of notification bodies as Pango markup.
#pragma once

#include <cstdint>
#include <ctime>
#include <string>
#include <vector>

namespace codenamemeep {

// findSuitableMaterialSymbol
std::string notificationSymbol(const std::string& summary);
// getFriendlyNotifTimeString: milliseconds since the epoch, local time.
std::string friendlyNotificationTime(int64_t time, int64_t now);
// processNotificationBody
std::string processNotificationBody(const std::string& body, const std::string& appName);

// A run of text, or a picture on a line of its own.
struct BodyBlock {
    struct Link {
        size_t start = 0;  // bytes of the text without markup
        size_t end = 0;
        std::string url;
    };
    std::string markup;
    std::vector<Link> links;
    std::string image;  // <img src>: a local path
};

// The subset of HTML that notifications carry (b, i, u, s, a, br, p, img, …);
// other tags are dropped and stray `<` and `&` kept as text.
std::vector<BodyBlock> parseNotificationBody(const std::string& html, const std::string& linkColor);
// Text.StyledText with maximumLineCount 1: the first line.
std::string firstBodyLine(const std::string& html, const std::string& linkColor);

}  // namespace codenamemeep
