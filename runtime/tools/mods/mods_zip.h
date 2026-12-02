#pragma once
// The zip reader the Mods helper unpacks packs with: zip64 (the Deluxe zip is 5.6 GB), stored and deflate
// members, CRC checked. Sizes and offsets come from the central directory, never the local headers.

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace kf::modstool {

/// A zip the reader cannot use (not a zip, damaged, encrypted, an unknown compression).
struct ZipError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct ZipEntry {
    std::string name;   ///< as stored ('\\' kept)
    uint64_t compressed = 0, size = 0, localOffset = 0;
    uint32_t crc = 0, externalAttr = 0;
    uint16_t method = 0, flags = 0;
    bool IsDir() const { return !name.empty() && name.back() == '/'; }
    bool IsSymlink() const { return ((externalAttr >> 16) & 0170000) == 0120000; }
};

class ZipReader {
public:
    explicit ZipReader(const std::filesystem::path& path); ///< throws ZipError
    ~ZipReader();
    ZipReader(const ZipReader&) = delete;
    ZipReader& operator=(const ZipReader&) = delete;

    const std::vector<ZipEntry>& Entries() const { return entries_; }
    /// Streams one member to out (CRC checked); throws ZipError, or std::runtime_error when out fails.
    void Extract(const ZipEntry& e, const std::function<void(const char*, size_t)>& out) const;

private:
    void ReadAt(uint64_t offset, void* buf, size_t n) const;
    int fd_ = -1;
    uint64_t fileSize_ = 0;
    std::vector<ZipEntry> entries_;
};

/// Whether the file has a zip's end record (Python's zipfile.is_zipfile).
bool IsZipFile(const std::filesystem::path& path);

/// A member's path, relative and inside the destination ("a/b"), or nothing.
std::optional<std::string> SafeMember(std::string name);

} // namespace kf::modstool
