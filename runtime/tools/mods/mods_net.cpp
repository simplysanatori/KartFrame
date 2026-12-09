#include "mods_net.h"

#include <curl/curl.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <vector>

namespace kf::modstool {
namespace {

namespace fs = std::filesystem;

constexpr const char* kUserAgent = "KartFrame-Mods/1";
const std::set<std::string> kAllowedHosts = {
    "update.rwfc.net", "cdn.update.rwfc.net", "raw.githubusercontent.com", "github.com",
    "objects.githubusercontent.com", "release-assets.githubusercontent.com", "codeload.github.com", "api.github.com",
    "drive.google.com", "drive.usercontent.google.com"};

void GlobalInit() {
    // Here, not at start-up: a job is a forked child, and curl's global state belongs in the process that uses it.
    static const bool done = [] { return curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK; }();
    if (!done) throw ModError("The download library did not start.");
}

std::string Lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

struct UrlParts {
    std::string scheme, host, port;
};

bool Split(const std::string& url, UrlParts& out) {
    CURLU* u = curl_url();
    if (!u) return false;
    bool ok = curl_url_set(u, CURLUPART_URL, url.c_str(), 0) == CURLUE_OK;
    const auto part = [&](CURLUPart which, std::string& dst) {
        char* v = nullptr;
        if (curl_url_get(u, which, &v, 0) == CURLUE_OK && v) {
            dst = v;
            curl_free(v);
        }
    };
    if (ok) {
        part(CURLUPART_SCHEME, out.scheme);
        part(CURLUPART_HOST, out.host);
        part(CURLUPART_PORT, out.port);
        out.scheme = Lower(out.scheme);
        out.host = Lower(out.host);
    }
    curl_url_cleanup(u);
    return ok;
}

bool Loopback(const std::string& host) {
    return host == "127.0.0.1" || host == "localhost" || host == "[::1]" || host == "::1";
}

std::string Host(const std::string& url) {
    UrlParts p;
    return Split(url, p) ? p.host : std::string();
}

void CheckUrl(const std::string& url) {
    if (!UrlAllowed(url)) throw ModError("The download address is not one this list may use.");
}

struct Transfer {
    std::string url;
    FILE* file = nullptr;
    fs::path part;
    std::string memory;
    size_t memoryCap = 0;
    bool decided = false, discard = false, toMemory = false, confirmPage = false, writeFailed = false;
    uint64_t done = 0, total = 0, expect = 0;
    const std::function<void(uint64_t, uint64_t)>* progress = nullptr;
    std::chrono::steady_clock::time_point last{};
    CURL* curl = nullptr;
    std::vector<std::string> sendHeaders;     // extra request headers ("Accept: ...")
    long rateRemaining = -1;                  // x-ratelimit-remaining of the last answer, -1 when it had none
    int64_t rateReset = 0;                    // x-ratelimit-reset (Unix time), 0 when none
};

size_t OnHeader(char* data, size_t size, size_t n, void* user) {
    auto* t = static_cast<Transfer*>(user);
    const size_t bytes = size * n;
    const std::string line = Lower(std::string(data, bytes));
    const auto value = [&line](const char* name) -> const char* {
        const size_t len = std::strlen(name);
        return line.compare(0, len, name) == 0 ? line.c_str() + len : nullptr;
    };
    if (const char* v = value("x-ratelimit-remaining:")) t->rateRemaining = std::strtol(v, nullptr, 10);
    if (const char* v = value("x-ratelimit-reset:")) t->rateReset = std::strtoll(v, nullptr, 10);
    return bytes;
}

size_t OnData(char* data, size_t size, size_t n, void* user) {
    auto* t = static_cast<Transfer*>(user);
    const size_t bytes = size * n;
    if (!t->decided) {
        t->decided = true;
        long code = 0;
        curl_easy_getinfo(t->curl, CURLINFO_RESPONSE_CODE, &code);
        if (code >= 300 && code < 400) {
            t->discard = true; // a redirect's body; the loop follows its Location
        } else if (t->part.empty()) {
            t->toMemory = true;
        } else {
            const char* type = nullptr;
            curl_easy_getinfo(t->curl, CURLINFO_CONTENT_TYPE, &type);
            const std::string host = Host(t->url);
            const bool google = host.size() >= 10 && host.compare(host.size() - 10, 10, "google.com") == 0;
            if (google && type && Lower(type).find("text/html") != std::string::npos) {
                t->toMemory = t->confirmPage = true; // Drive's confirm page, never written to the pack's file
                t->memoryCap = 1 << 20;
            } else {
                t->file = std::fopen(t->part.c_str(), "wb");
                if (!t->file) {
                    t->writeFailed = true;
                    return 0;
                }
                curl_off_t length = -1;
                curl_easy_getinfo(t->curl, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &length);
                t->total = length > 0 ? static_cast<uint64_t>(length) : t->expect;
            }
        }
    }
    if (t->discard) return bytes;
    if (t->toMemory) {
        if (t->memory.size() + bytes > t->memoryCap) {
            if (t->confirmPage) return bytes; // the form is near the top; the rest is not needed
            return 0;
        }
        t->memory.append(data, bytes);
        return bytes;
    }
    if (std::fwrite(data, 1, bytes, t->file) != bytes) {
        t->writeFailed = true;
        return 0;
    }
    t->done += bytes;
    const auto now = std::chrono::steady_clock::now();
    if (t->progress && *t->progress && now - t->last >= std::chrono::milliseconds(250)) {
        t->last = now;
        (*t->progress)(t->done, t->total);
    }
    return bytes;
}

struct CurlDeleter {
    void operator()(CURL* c) const { curl_easy_cleanup(c); }
};

// One request without following redirects. Returns the HTTP code; sets location for a redirect.
long Request(Transfer& t, long totalTimeout, std::string& location) {
    std::unique_ptr<CURL, CurlDeleter> curl(curl_easy_init());
    if (!curl) throw ModError("The download library did not start.");
    t.curl = curl.get();
    CURL* c = curl.get();
    const bool loopbackTest = Loopback(Host(t.url));
    curl_easy_setopt(c, CURLOPT_URL, t.url.c_str());
    curl_easy_setopt(c, CURLOPT_USERAGENT, kUserAgent);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 0L);
    // A text answer's error code is checked here, after its headers are in (GitHub's rate limit is in them).
    curl_easy_setopt(c, CURLOPT_FAILONERROR, t.part.empty() ? 0L : 1L);
    struct SlistDeleter {
        void operator()(curl_slist* l) const { curl_slist_free_all(l); }
    };
    std::unique_ptr<curl_slist, SlistDeleter> headers;
    for (const auto& h : t.sendHeaders) headers.reset(curl_slist_append(headers.release(), h.c_str()));
    if (headers) curl_easy_setopt(c, CURLOPT_HTTPHEADER, headers.get());
    t.rateRemaining = -1;
    t.rateReset = 0;
    curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, OnHeader);
    curl_easy_setopt(c, CURLOPT_HEADERDATA, &t);
    curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, loopbackTest ? "http,https" : "https");
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 30L);
    // No total timeout for a pack (5.6 GB takes a while): a stalled transfer stops after a minute instead.
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 60L);
    if (totalTimeout > 0) curl_easy_setopt(c, CURLOPT_TIMEOUT, totalTimeout);
    if (t.part.empty()) curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, OnData);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &t);
    const CURLcode rc = curl_easy_perform(c);
    long code = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    if (t.file) {
        if (std::fclose(t.file) != 0) t.writeFailed = true;
        t.file = nullptr;
    }
    if (t.writeFailed) throw ModError("Could not save the download (is the disk full?).");
    if (rc == CURLE_HTTP_RETURNED_ERROR || (rc == CURLE_OK && code >= 400)) {
        HttpError e("The download failed: the server answered " + std::to_string(code) + ".");
        e.code = code;
        e.rateLimited = code == 429 || (code == 403 && t.rateRemaining == 0);
        e.resetAt = t.rateReset;
        throw e;
    }
    if (rc == CURLE_COULDNT_RESOLVE_HOST || rc == CURLE_COULDNT_RESOLVE_PROXY || rc == CURLE_COULDNT_CONNECT ||
        rc == CURLE_OPERATION_TIMEDOUT) {
        throw NoConnection(std::string("The download failed: ") + curl_easy_strerror(rc) + ".");
    }
    if (rc != CURLE_OK) throw ModError(std::string("The download failed: ") + curl_easy_strerror(rc) + ".");
    location.clear();
    if (code >= 300 && code < 400) {
        char* next = nullptr;
        curl_easy_getinfo(c, CURLINFO_REDIRECT_URL, &next);
        if (!next) throw ModError("The download failed: a redirect without an address.");
        location = next;
    }
    return code;
}

std::string Attr(const std::string& tag, const std::string& name) {
    // name="value" (or 'value') inside one tag.
    const std::string low = Lower(tag);
    size_t at = 0;
    while ((at = low.find(name, at)) != std::string::npos) {
        const bool boundary = at == 0 || std::isspace(static_cast<unsigned char>(low[at - 1]));
        size_t p = at + name.size();
        while (p < low.size() && std::isspace(static_cast<unsigned char>(low[p]))) ++p;
        if (boundary && p < low.size() && low[p] == '=') {
            ++p;
            while (p < low.size() && std::isspace(static_cast<unsigned char>(low[p]))) ++p;
            if (p < tag.size() && (tag[p] == '"' || tag[p] == '\'')) {
                const char q = tag[p];
                const size_t end = tag.find(q, p + 1);
                if (end != std::string::npos) return tag.substr(p + 1, end - p - 1);
            }
            return {};
        }
        at += name.size();
    }
    return {};
}

std::string Unescape(std::string s) {
    static const std::pair<const char*, const char*> kEntities[] = {
        {"&amp;", "&"}, {"&quot;", "\""}, {"&#39;", "'"}, {"&lt;", "<"}, {"&gt;", ">"}};
    for (const auto& [from, to] : kEntities) {
        for (size_t at = 0; (at = s.find(from, at)) != std::string::npos; at += std::strlen(to)) {
            s.replace(at, std::strlen(from), to);
        }
    }
    return s;
}

std::string Escape(const std::string& s) {
    std::string out;
    for (const unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            char buf[4];
            std::snprintf(buf, sizeof(buf), "%%%02X", c);
            out += buf;
        }
    }
    return out;
}

} // namespace

bool UrlAllowed(const std::string& url) {
    UrlParts p;
    if (!Split(url, p)) return false;
    if (p.scheme == "https" && kAllowedHosts.count(p.host)) return true;
    // The desktop tests' own server, never anything off this machine.
    const char* origin = std::getenv("KARTFRAME_MODS_TEST_ORIGIN");
    UrlParts o;
    if (origin && *origin && Split(origin, o) && Loopback(o.host) && Loopback(p.host)) {
        return (p.scheme == "http" || p.scheme == "https") && p.scheme == o.scheme && p.host == o.host && p.port == o.port;
    }
    return false;
}

std::string DriveConfirm(const std::string& html) {
    const std::string low = Lower(html);
    for (size_t at = 0; (at = low.find("<form", at)) != std::string::npos;) {
        const size_t tagEnd = low.find('>', at);
        if (tagEnd == std::string::npos) break;
        const size_t formEnd = low.find("</form>", tagEnd);
        if (formEnd == std::string::npos) break;
        std::string action = Unescape(Attr(html.substr(at, tagEnd - at), "action"));
        const std::string body = html.substr(tagEnd + 1, formEnd - tagEnd - 1);
        at = formEnd;
        if (action.find("/download") == std::string::npos) continue;
        std::string query;
        const std::string bodyLow = Lower(body);
        for (size_t in = 0; (in = bodyLow.find("<input", in)) != std::string::npos;) {
            const size_t end = bodyLow.find('>', in);
            if (end == std::string::npos) break;
            const std::string tag = body.substr(in, end - in);
            in = end;
            if (Lower(Attr(tag, "type")) != "hidden") continue;
            const std::string name = Unescape(Attr(tag, "name"));
            if (name.empty()) continue;
            query += (query.empty() ? "" : "&") + Escape(name) + "=" + Escape(Unescape(Attr(tag, "value")));
        }
        if (action.rfind("/", 0) == 0) action = "https://drive.usercontent.google.com" + action;
        if (!query.empty()) return action + "?" + query;
    }
    if (low.find("quota") != std::string::npos || low.find("too many users") != std::string::npos) {
        throw ModError("Google Drive is limiting downloads of this file today.");
    }
    throw ModError("Google Drive did not offer the file.");
}

std::string FetchText(const std::string& url, long timeoutSeconds, const std::vector<std::string>& headers) {
    GlobalInit();
    Transfer t;
    t.url = url;
    t.memoryCap = 4 << 20;
    t.sendHeaders = headers;
    for (int hop = 0; hop < 10; ++hop) {
        CheckUrl(t.url);
        std::string next;
        t.decided = t.discard = false;
        t.memory.clear();
        Request(t, timeoutSeconds, next);
        if (next.empty()) return t.memory;
        t.url = next;
    }
    throw ModError("The download failed: too many redirects.");
}

void Download(std::string url, const fs::path& dest, const std::function<void(uint64_t, uint64_t)>& progress,
              uint64_t expectSize) {
    GlobalInit();
    const fs::path part = dest.string() + ".part";
    for (int page = 0; page < 3; ++page) {
        Transfer t;
        t.url = std::move(url);
        t.part = part;
        t.expect = expectSize;
        t.progress = &progress;
        int hop = 0;
        while (true) {
            CheckUrl(t.url);
            std::string next;
            t.decided = t.discard = t.toMemory = t.confirmPage = false;
            Request(t, 0, next);
            if (next.empty()) break;
            if (++hop >= 10) throw ModError("The download failed: too many redirects.");
            t.url = next;
        }
        if (t.confirmPage) {
            url = DriveConfirm(t.memory);
            continue;
        }
        if (progress) progress(t.done, t.total ? t.total : t.done);
        std::error_code ec;
        fs::rename(part, dest, ec);
        if (ec) throw ModError("Could not save the download (is the disk full?).");
        return;
    }
    throw ModError("Google Drive did not start the download.");
}

} // namespace kf::modstool
