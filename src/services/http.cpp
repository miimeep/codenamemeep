#include "services/http.h"

#include <cctype>

namespace codenamemeep {

std::vector<std::string> curlArgv(const std::string& url, const std::string& userAgent) {
    return {
        "curl", "--silent", "--location", "--proto-redir", "=https", "--compressed", "--globoff",
        "--max-time", "120",  // XHR has no timeout; this only stops a stuck child from lingering
        "--user-agent", userAgent.empty() ? std::string("Mozilla/5.0") : userAgent,
        "--write-out", "%{http_code}", "--url", tolerantUrl(url),
    };
}

HttpResult parseCurlOutput(std::string output) {
    HttpResult result;
    if (output.size() < 3) return result;
    const std::string code = output.substr(output.size() - 3);
    for (char c : code) {
        if (!std::isdigit(static_cast<unsigned char>(c))) return result;
    }
    result.status = std::stoi(code);
    output.resize(output.size() - 3);
    result.body = std::move(output);
    return result;
}

std::string tolerantUrl(const std::string& url) {
    static const char* const kHex = "0123456789ABCDEF";
    const auto isHex = [](char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; };
    std::string out;
    out.reserve(url.size());
    for (size_t i = 0; i < url.size(); ++i) {
        const auto c = static_cast<unsigned char>(url[i]);
        const bool validPercent = c == '%' && i + 2 < url.size() && isHex(url[i + 1]) && isHex(url[i + 2]);
        const bool unsafe = c <= 0x20 || c >= 0x7f || c == '"' || c == '<' || c == '>' || c == '\\' || c == '^'
                         || c == '`' || c == '{' || c == '|' || c == '}' || (c == '%' && !validPercent);
        if (unsafe) {
            out += '%';
            out += kHex[c >> 4];
            out += kHex[c & 0xf];
        } else {
            out += static_cast<char>(c);
        }
    }
    return out;
}

bool isWebUrl(const std::string& url) {
    const size_t prefix = url.rfind("https://", 0) == 0 ? 8 : url.rfind("http://", 0) == 0 ? 7 : 0;
    if (prefix == 0 || url.size() == prefix) return false;
    for (const unsigned char c : url) {
        if (c <= 0x20 || c == 0x7f) return false;
    }
    return true;
}

bool HttpFetch::start(const std::string& url, const std::string& userAgent) {
    abort();
    output_.clear();
    result_ = HttpResult{};
    return process_.start(curlArgv(url, userAgent));
}

void HttpFetch::abort() {
    process_.stop();
    output_.clear();
}

bool HttpFetch::poll() {
    if (!process_.running()) return true;
    if (process_.readAvailable(output_)) {
        if (output_.size() <= kMaxBody) return false;
        process_.stop();  // oversized: fail the request
        output_.clear();
        result_ = HttpResult{};
        return true;
    }
    // EOF: curl exited and was reaped.
    result_ = parseCurlOutput(std::move(output_));
    output_.clear();
    output_.shrink_to_fit();
    return true;
}

}  // namespace codenamemeep
