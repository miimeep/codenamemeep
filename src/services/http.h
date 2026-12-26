// One HTTP GET through a short-lived `curl` child whose stdout is read from
// the main poll loop. Nothing stays resident between requests (no libcurl,
// no TLS state, no threads); a child lives only while its request runs.
#pragma once

#include <string>
#include <vector>

#include "bar/process.h"

namespace codenamemeep {

struct HttpResult {
    int status = 0;  // HTTP status; 0 when the transfer failed
    std::string body;
};

// The curl argv for `url`. Mirrors what Qt's XMLHttpRequest sends: follows
// redirects that stay on https, accepts compressed bodies, and uses
// QNetworkAccessManager's implicit "Mozilla/5.0" when no agent is given.
// The status code is appended to stdout by --write-out.
std::vector<std::string> curlArgv(const std::string& url, const std::string& userAgent);

// Splits curl output into the body and the trailing 3-digit status.
HttpResult parseCurlOutput(std::string output);

// QUrl TolerantMode: percent-encode bytes that cannot appear in a URL
// (spaces, quotes, non-ASCII, ...) and stray '%' signs, keep everything else.
std::string tolerantUrl(const std::string& url);

// True for an absolute http:// or https:// URL with a host and no spaces or
// control characters. Use before handing remote data to curl, mpv or xdg-open.
bool isWebUrl(const std::string& url);

class HttpFetch {
public:
    // Upper bound on a response body; larger responses fail.
    static constexpr size_t kMaxBody = 16 * 1024 * 1024;

    HttpFetch() = default;
    HttpFetch(const HttpFetch&) = delete;
    HttpFetch& operator=(const HttpFetch&) = delete;

    bool start(const std::string& url, const std::string& userAgent);
    void abort();
    int fd() const { return process_.fd(); }
    bool active() const { return process_.running(); }
    // Reads what is available. Returns true once the request has finished;
    // `result()` is then valid.
    bool poll();
    const HttpResult& result() const { return result_; }

private:
    StreamProcess process_;
    std::string output_;
    HttpResult result_;
};

}  // namespace codenamemeep
