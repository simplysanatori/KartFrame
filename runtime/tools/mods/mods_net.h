#pragma once
// The Mods helper's downloads (and the app updater's), on the system's libcurl: https only, to the hosts the
// catalogue and GitHub's releases use, every redirect checked before it is followed, Google Drive's confirm page
// followed once or twice.

#include <cstdint>
#include <filesystem>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

namespace kf::modstool {

/// A failure the Mods page shows as it is: one plain sentence.
struct ModError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

/// The server answered with an error code. rateLimited: GitHub's limit for requests without a token (429, or 403
/// with x-ratelimit-remaining 0); resetAt: when it lifts (Unix time, 0 when the answer did not say).
struct HttpError : ModError {
    using ModError::ModError;
    long code = 0;
    bool rateLimited = false;
    int64_t resetAt = 0;
};

/// No answer at all: the name did not resolve, the connection was refused, or it timed out.
struct NoConnection : ModError {
    using ModError::ModError;
};

/// https and one of the allowed hosts. KARTFRAME_MODS_TEST_ORIGIN (tests only) adds one loopback
/// origin, http allowed ("http://127.0.0.1:8765").
bool UrlAllowed(const std::string& url);

/// A small text file (the catalogue, Retro Rewind's feed, GitHub's release list), at most 4 MiB. headers: extra
/// request headers ("Accept: application/vnd.github+json").
std::string FetchText(const std::string& url, long timeoutSeconds = 20, const std::vector<std::string>& headers = {});

/// Downloads url to dest (via dest.part). progress(done, total) runs a few times a second; total is the
/// server's length, else expectSize, else 0.
void Download(std::string url, const std::filesystem::path& dest,
              const std::function<void(uint64_t, uint64_t)>& progress, uint64_t expectSize = 0);

/// The download address in Google Drive's "can't scan this file" page; throws ModError when there is none.
std::string DriveConfirm(const std::string& html);

} // namespace kf::modstool
