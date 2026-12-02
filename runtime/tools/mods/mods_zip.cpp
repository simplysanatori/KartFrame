#include "mods_zip.h"

#include <zlib.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstring>
#include <vector>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace kf::modstool {
namespace {

uint16_t U16(const unsigned char* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
uint32_t U32(const unsigned char* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}
uint64_t U64(const unsigned char* p) { return static_cast<uint64_t>(U32(p)) | (static_cast<uint64_t>(U32(p + 4)) << 32); }

constexpr uint32_t kEocd = 0x06054b50, kEocd64 = 0x06064b50, kLocator64 = 0x07064b50, kCentral = 0x02014b50,
                   kLocal = 0x04034b50;

// The end record: the last one in the final 64 KiB + 22 bytes.
bool FindEocd(int fd, uint64_t size, uint64_t& at, std::vector<unsigned char>& tail) {
    if (size < 22) return false;
    const uint64_t span = std::min<uint64_t>(size, 0xFFFF + 22);
    tail.resize(static_cast<size_t>(span));
    if (pread(fd, tail.data(), tail.size(), static_cast<off_t>(size - span)) != static_cast<ssize_t>(span)) return false;
    for (size_t i = tail.size() - 22 + 1; i-- > 0;) {
        if (U32(&tail[i]) == kEocd) {
            at = size - span + i;
            return true;
        }
    }
    return false;
}

} // namespace

std::optional<std::string> SafeMember(std::string name) {
    std::replace(name.begin(), name.end(), '\\', '/');
    if (name.empty() || name[0] == '/') return std::nullopt;
    if (name.size() >= 2 && name[1] == ':' && std::isalpha(static_cast<unsigned char>(name[0]))) return std::nullopt;
    std::vector<std::string> parts;
    size_t start = 0;
    while (start <= name.size()) {
        const size_t end = std::min(name.find('/', start), name.size());
        const std::string part = name.substr(start, end - start);
        if (part == "..") return std::nullopt;
        if (!part.empty() && part != ".") parts.push_back(part);
        start = end + 1;
    }
    if (parts.empty()) return std::nullopt;
    std::string out;
    for (const auto& p : parts) out += (out.empty() ? "" : "/") + p;
    return out;
}

bool IsZipFile(const std::filesystem::path& path) {
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    struct stat st {};
    bool ok = false;
    if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode)) {
        uint64_t at = 0;
        std::vector<unsigned char> tail;
        ok = FindEocd(fd, static_cast<uint64_t>(st.st_size), at, tail);
    }
    close(fd);
    return ok;
}

ZipReader::ZipReader(const std::filesystem::path& path) {
    fd_ = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd_ < 0) throw ZipError("cannot open the file");
    struct stat st {};
    if (fstat(fd_, &st) != 0 || !S_ISREG(st.st_mode)) {
        close(fd_);
        throw ZipError("not a regular file");
    }
    fileSize_ = static_cast<uint64_t>(st.st_size);
    try {
        uint64_t eocd = 0;
        std::vector<unsigned char> tail;
        if (!FindEocd(fd_, fileSize_, eocd, tail)) throw ZipError("no end record");
        unsigned char e[22];
        ReadAt(eocd, e, sizeof(e));
        uint64_t count = U16(e + 10), cdSize = U32(e + 12), cdOffset = U32(e + 16);
        if (count == 0xFFFF || cdSize == 0xFFFFFFFFu || cdOffset == 0xFFFFFFFFu) {
            // zip64: the locator sits right before the end record and points at the zip64 end record.
            if (eocd < 20) throw ZipError("no zip64 locator");
            unsigned char loc[20];
            ReadAt(eocd - 20, loc, sizeof(loc));
            if (U32(loc) != kLocator64) throw ZipError("no zip64 locator");
            const uint64_t at = U64(loc + 8);
            unsigned char e64[56];
            ReadAt(at, e64, sizeof(e64));
            if (U32(e64) != kEocd64) throw ZipError("bad zip64 end record");
            count = U64(e64 + 32);
            cdSize = U64(e64 + 40);
            cdOffset = U64(e64 + 48);
        }
        if (cdOffset > fileSize_ || cdSize > fileSize_ - cdOffset) throw ZipError("central directory outside the file");
        if (cdSize > (1ull << 30)) throw ZipError("central directory too large");
        std::vector<unsigned char> cd(static_cast<size_t>(cdSize));
        ReadAt(cdOffset, cd.data(), cd.size());
        size_t p = 0;
        for (uint64_t n = 0; n < count; ++n) {
            if (p + 46 > cd.size() || U32(&cd[p]) != kCentral) throw ZipError("bad central directory");
            const unsigned char* h = &cd[p];
            ZipEntry entry;
            entry.flags = U16(h + 8);
            entry.method = U16(h + 10);
            entry.crc = U32(h + 16);
            entry.compressed = U32(h + 20);
            entry.size = U32(h + 24);
            const uint16_t nameLen = U16(h + 28), extraLen = U16(h + 30), commentLen = U16(h + 32);
            entry.externalAttr = U32(h + 38);
            entry.localOffset = U32(h + 42);
            if (p + 46 + nameLen + extraLen + commentLen > cd.size()) throw ZipError("bad central directory");
            entry.name.assign(reinterpret_cast<const char*>(h + 46), nameLen);
            // The zip64 extra holds, in this order, only the fields whose 32-bit value is all ones.
            const unsigned char* x = h + 46 + nameLen;
            for (size_t q = 0; q + 4 <= extraLen;) {
                const uint16_t id = U16(x + q), len = U16(x + q + 2);
                if (q + 4 + len > extraLen) break;
                if (id == 0x0001) {
                    const unsigned char* f = x + q + 4;
                    size_t left = len;
                    const auto take = [&](uint64_t& v) {
                        if (v != 0xFFFFFFFFu) return;
                        if (left < 8) throw ZipError("short zip64 extra");
                        v = U64(f);
                        f += 8;
                        left -= 8;
                    };
                    take(entry.size);
                    take(entry.compressed);
                    take(entry.localOffset);
                }
                q += 4 + len;
            }
            entries_.push_back(std::move(entry));
            p += 46 + nameLen + extraLen + commentLen;
        }
    } catch (...) {
        close(fd_);
        fd_ = -1;
        throw;
    }
}

ZipReader::~ZipReader() {
    if (fd_ >= 0) close(fd_);
}

void ZipReader::ReadAt(uint64_t offset, void* buf, size_t n) const {
    if (offset > fileSize_ || n > fileSize_ - offset) throw ZipError("read past the end of the file");
    auto* out = static_cast<unsigned char*>(buf);
    while (n) {
        const ssize_t got = pread(fd_, out, n, static_cast<off_t>(offset));
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0) throw ZipError("read error");
        out += got;
        offset += static_cast<uint64_t>(got);
        n -= static_cast<size_t>(got);
    }
}

void ZipReader::Extract(const ZipEntry& e, const std::function<void(const char*, size_t)>& out) const {
    if (e.flags & 1) throw ZipError("encrypted member");
    if (e.method != 0 && e.method != 8) throw ZipError("unsupported compression");
    unsigned char lh[30];
    ReadAt(e.localOffset, lh, sizeof(lh));
    if (U32(lh) != kLocal) throw ZipError("bad local header");
    const uint64_t data = e.localOffset + 30 + U16(lh + 26) + U16(lh + 28);
    if (data > fileSize_ || e.compressed > fileSize_ - data) throw ZipError("member outside the file");

    constexpr size_t kChunk = 1 << 20;
    std::vector<unsigned char> in(kChunk), buf(kChunk);
    uLong crc = crc32(0L, Z_NULL, 0);
    uint64_t pos = data, left = e.compressed, written = 0;
    if (e.method == 0) {
        if (e.compressed != e.size) throw ZipError("stored member with two sizes");
        while (left) {
            const size_t n = static_cast<size_t>(std::min<uint64_t>(left, kChunk));
            ReadAt(pos, in.data(), n);
            crc = crc32_z(crc, in.data(), n);
            out(reinterpret_cast<const char*>(in.data()), n);
            pos += n;
            left -= n;
            written += n;
        }
    } else {
        z_stream z{};
        if (inflateInit2(&z, -MAX_WBITS) != Z_OK) throw ZipError("inflate init");
        int rc = Z_OK;
        try {
            while (rc != Z_STREAM_END) {
                if (z.avail_in == 0) {
                    if (!left) throw ZipError("truncated deflate data");
                    const size_t n = static_cast<size_t>(std::min<uint64_t>(left, kChunk));
                    ReadAt(pos, in.data(), n);
                    pos += n;
                    left -= n;
                    z.next_in = in.data();
                    z.avail_in = static_cast<uInt>(n);
                }
                z.next_out = buf.data();
                z.avail_out = static_cast<uInt>(buf.size());
                rc = inflate(&z, Z_NO_FLUSH);
                if (rc != Z_OK && rc != Z_STREAM_END) throw ZipError("bad deflate data");
                const size_t n = buf.size() - z.avail_out;
                if (n) {
                    written += n;
                    if (written > e.size) throw ZipError("member larger than its size");
                    crc = crc32_z(crc, buf.data(), n);
                    out(reinterpret_cast<const char*>(buf.data()), n);
                }
            }
        } catch (...) {
            inflateEnd(&z);
            throw;
        }
        inflateEnd(&z);
    }
    if (written != e.size) throw ZipError("member size does not match");
    if (static_cast<uint32_t>(crc) != e.crc) throw ZipError("CRC mismatch");
}

} // namespace kf::modstool
