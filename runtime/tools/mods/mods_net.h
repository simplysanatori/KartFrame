#pragma once
// The Mods helper's downloads, on the system's libcurl: https only, to the hosts the catalogue may use,
// every redirect checked before it is followed, Google Drive's confirm page followed once or twice.

#include <cstdint>
#include <filesystem>
#include <functional>
#include <stdexcept>
#include <string>

namespace kf::modstool {

/// A failure the Mods page shows as it is: one plain sentence.
struct ModError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

/// https and one of the catalogue's hosts. KARTFRAME_MODS_TEST_ORIGIN (tests only) adds one loopback
/// origin, http allowed ("http://127.0.0.1:8765").
bool UrlAllowed(const std::string& url);

/// A small text file (the catalogue, Retro Rewind's feed), at most 4 MiB.
std::string FetchText(const std::string& url, long timeoutSeconds = 20);

/// Downloads url to dest (via dest.part). progress(done, total) runs a few times a second; total is the
/// server's length, else expectSize, else 0.
void Download(std::string url, const std::filesystem::path& dest,
              const std::function<void(uint64_t, uint64_t)>& progress, uint64_t expectSize = 0);

/// The download address in Google Drive's "can't scan this file" page; throws ModError when there is none.
std::string DriveConfirm(const std::string& html);

} // namespace kf::modstool
