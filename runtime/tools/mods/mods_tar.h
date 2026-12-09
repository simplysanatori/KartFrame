#pragma once
// The tar.gz reader the app updater unpacks a release with (kartframe-<version>-linux-arm64.tar.gz, made by
// frame/release.sh with GNU tar): ustar and GNU headers, GNU long names (L, K), pax path and linkpath (x),
// base-256 sizes. Files and folders get their modes (no set-id bits) and times, as GNU tar sets them. Symbolic links are kept only when they stay inside the
// destination (the toolchain has relative ones); a hard link becomes a copy of a file already written. Nothing
// is ever written outside the destination, and the destination must be a new, empty folder.

#include <cstdint>
#include <filesystem>
#include <functional>
#include <stdexcept>

namespace kf::modstool {

/// An archive the reader cannot use (not a tar.gz, damaged, cut short, an entry it will not write).
struct TarError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct TarCounts {
    uint64_t files = 0, dirs = 0, links = 0, bytes = 0;
};

/// Unpacks archive into dest (created; it must not exist or be empty). progress(compressed bytes read, archive
/// size) runs a few times a second. Throws TarError, or std::filesystem::filesystem_error when writing fails.
TarCounts ExtractTarGz(const std::filesystem::path& archive, const std::filesystem::path& dest,
                       const std::function<void(uint64_t, uint64_t)>& progress = {});

/// The link target a symbolic link at member may have: relative, and inside the archive's root once resolved
/// from the member's folder. Returns false for anything else.
bool SafeLinkTarget(const std::string& member, const std::string& target);

} // namespace kf::modstool
