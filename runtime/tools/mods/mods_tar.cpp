#include "mods_tar.h"

#include "mods_zip.h" // SafeMember

#include <zlib.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace kf::modstool {
namespace {

namespace fs = std::filesystem;

constexpr size_t kBlock = 512;

struct GzCloser {
    void operator()(gzFile f) const { gzclose(f); }
};
using Gz = std::unique_ptr<std::remove_pointer_t<gzFile>, GzCloser>;

// Exactly n bytes, or a cut-short archive.
void ReadExact(gzFile gz, void* buf, size_t n) {
    auto* p = static_cast<char*>(buf);
    while (n) {
        const int chunk = static_cast<int>(std::min<size_t>(n, 1 << 20));
        const int got = gzread(gz, p, static_cast<unsigned>(chunk));
        if (got < 0) {
            int err = 0;
            const char* msg = gzerror(gz, &err);
            throw TarError(std::string("The update is damaged (") + (msg ? msg : "gzip error") + ").");
        }
        if (got == 0) throw TarError("The update is cut short.");
        p += got;
        n -= static_cast<size_t>(got);
    }
}

void Skip(gzFile gz, uint64_t n) {
    char buf[64 * 1024];
    while (n) {
        const size_t chunk = static_cast<size_t>(std::min<uint64_t>(n, sizeof(buf)));
        ReadExact(gz, buf, chunk);
        n -= chunk;
    }
}

uint64_t Padding(uint64_t size) { return (kBlock - size % kBlock) % kBlock; }

// An octal field (NUL or space ended), or GNU base-256 (high bit of the first byte set).
uint64_t Number(const char* field, size_t len) {
    const auto* u = reinterpret_cast<const unsigned char*>(field);
    if (u[0] & 0x80) {
        if (u[0] & 0x40) throw TarError("The update is damaged (a negative size).");
        uint64_t v = u[0] & 0x3f;
        for (size_t i = 1; i < len; ++i) {
            if (v >> 56) throw TarError("The update is damaged (a size too large).");
            v = (v << 8) | u[i];
        }
        return v;
    }
    uint64_t v = 0;
    size_t i = 0;
    while (i < len && (field[i] == ' ' || field[i] == '\0')) ++i;
    for (; i < len && field[i] >= '0' && field[i] <= '7'; ++i) {
        if (v >> 60) throw TarError("The update is damaged (a size too large).");
        v = v * 8 + static_cast<uint64_t>(field[i] - '0');
    }
    return v;
}

std::string Field(const char* field, size_t len) { return std::string(field, strnlen(field, len)); }

bool Checksum(const char* h) {
    uint64_t want = Number(h + 148, 8);
    uint64_t sum = 0;
    for (size_t i = 0; i < kBlock; ++i) {
        sum += (i >= 148 && i < 156) ? static_cast<unsigned char>(' ') : static_cast<unsigned char>(h[i]);
    }
    return sum == want;
}

// pax records "<len> key=value\n": path and linkpath, the rest ignored.
void PaxRecords(const std::string& data, std::string& path, std::string& linkpath) {
    size_t at = 0;
    while (at < data.size()) {
        const size_t space = data.find(' ', at);
        if (space == std::string::npos) break;
        const size_t len = std::strtoull(data.c_str() + at, nullptr, 10);
        if (len == 0 || at + len > data.size() || space >= at + len) throw TarError("The update is damaged (a pax header).");
        std::string record = data.substr(space + 1, at + len - space - 1);
        if (!record.empty() && record.back() == '\n') record.pop_back();
        const size_t eq = record.find('=');
        if (eq != std::string::npos) {
            const std::string key = record.substr(0, eq);
            if (key == "path") path = record.substr(eq + 1);
            if (key == "linkpath") linkpath = record.substr(eq + 1);
        }
        at += len;
    }
}

std::string ReadData(gzFile gz, uint64_t size) {
    if (size > (1u << 20)) throw TarError("The update is damaged (a header too long).");
    std::string data(static_cast<size_t>(size), '\0');
    ReadExact(gz, data.data(), data.size());
    Skip(gz, Padding(size));
    while (!data.empty() && data.back() == '\0') data.pop_back();
    return data;
}

// The folders of rel under dest, made one by one: none of them may be a link (a link the archive made earlier
// cannot carry a later file out of dest).
void MakeParents(const fs::path& dest, const std::string& rel) {
    fs::path at = dest;
    const fs::path parent = fs::path(rel).parent_path();
    for (const auto& part : parent) {
        at /= part;
        struct stat st {};
        if (lstat(at.c_str(), &st) == 0) {
            if (!S_ISDIR(st.st_mode)) throw TarError("The update has a file inside a link or a file: " + rel + ".");
            continue;
        }
        if (mkdir(at.c_str(), 0755) != 0 && errno != EEXIST) {
            throw fs::filesystem_error("could not make a folder", at, std::error_code(errno, std::generic_category()));
        }
    }
}

// The member's time, as GNU tar restores it (setup.sh's rebuild checks compare file times). nofollow: a link's own.
void SetTime(const fs::path& path, int64_t mtime, bool nofollow) {
    const struct timespec times[2] = {{0, UTIME_OMIT}, {static_cast<time_t>(mtime), 0}};
    utimensat(AT_FDCWD, path.c_str(), times, nofollow ? AT_SYMLINK_NOFOLLOW : 0);
}

void WriteAll(int fd, const char* data, size_t n, const fs::path& target) {
    while (n) {
        const ssize_t w = write(fd, data, n);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) throw fs::filesystem_error("could not write", target, std::error_code(errno ? errno : EIO, std::generic_category()));
        data += w;
        n -= static_cast<size_t>(w);
    }
}

} // namespace

bool SafeLinkTarget(const std::string& member, const std::string& target) {
    if (target.empty() || target[0] == '/') return false;
    // Resolved from the member's folder, lexically: it may never climb above the archive's root.
    std::vector<std::string> parts;
    const auto push = [&](const std::string& path, bool isDirOf) {
        size_t start = 0;
        std::vector<std::string> pieces;
        while (start <= path.size()) {
            const size_t end = std::min(path.find('/', start), path.size());
            pieces.push_back(path.substr(start, end - start));
            start = end + 1;
        }
        if (isDirOf && !pieces.empty()) pieces.pop_back(); // the member's own name
        for (const auto& p : pieces) {
            if (p.empty() || p == ".") continue;
            if (p == "..") {
                if (parts.empty()) return false;
                parts.pop_back();
            } else {
                parts.push_back(p);
            }
        }
        return true;
    };
    return push(member, true) && push(target, false) && !parts.empty();
}

TarCounts ExtractTarGz(const fs::path& archive, const fs::path& dest, const std::function<void(uint64_t, uint64_t)>& progress) {
    std::error_code ec;
    const uint64_t archiveSize = fs::file_size(archive, ec);
    if (ec) throw TarError("The update file is missing.");
    if (fs::exists(dest, ec) && !fs::is_empty(dest, ec)) throw TarError("The folder for the update is not empty.");
    fs::create_directories(dest);
    const int rawFd = open(archive.c_str(), O_RDONLY | O_CLOEXEC);
    if (rawFd < 0) throw TarError("The update file could not be read.");
    Gz gz(gzdopen(rawFd, "rb"));
    if (!gz) {
        close(rawFd);
        throw TarError("The update file could not be read.");
    }
    gzbuffer(gz.get(), 256 * 1024);

    TarCounts counts;
    std::map<std::string, bool> written; // member -> a regular file this run wrote (hard link targets)
    std::vector<std::tuple<fs::path, uint32_t, int64_t>> folders; // mode and time, set once their files are in
    std::string longName, longLink, paxPath, paxLink;
    auto last = std::chrono::steady_clock::now();
    const auto report = [&](bool force) {
        if (!progress) return;
        const auto now = std::chrono::steady_clock::now();
        if (!force && now - last < std::chrono::milliseconds(250)) return;
        last = now;
        const z_off64_t at = gzoffset64(gz.get());
        progress(at > 0 ? std::min<uint64_t>(static_cast<uint64_t>(at), archiveSize) : 0, archiveSize);
    };
    int zeros = 0;
    char h[kBlock];
    while (true) {
        const int got = gzread(gz.get(), h, kBlock);
        if (got == 0) {
            if (counts.files == 0) throw TarError("The update is empty.");
            break; // the end without the two zero blocks: GNU tar accepts it too
        }
        if (got != static_cast<int>(kBlock)) throw TarError(got < 0 ? "The update is damaged." : "The update is cut short.");
        if (std::all_of(h, h + kBlock, [](char c) { return c == 0; })) {
            if (++zeros == 2) break;
            continue;
        }
        zeros = 0;
        if (!Checksum(h)) throw TarError("The update is damaged (a header checksum).");
        const char type = h[156];
        const uint64_t size = Number(h + 124, 12);
        if (type == 'L') { longName = ReadData(gz.get(), size); continue; }
        if (type == 'K') { longLink = ReadData(gz.get(), size); continue; }
        if (type == 'x') { PaxRecords(ReadData(gz.get(), size), paxPath, paxLink); continue; }
        if (type == 'g') { Skip(gz.get(), size + Padding(size)); continue; }

        std::string name = Field(h, 100);
        if (std::memcmp(h + 257, "ustar", 5) == 0) {
            const std::string prefix = Field(h + 345, 155);
            if (!prefix.empty()) name = prefix + "/" + name;
        }
        if (!longName.empty()) name = longName;
        if (!paxPath.empty()) name = paxPath;
        std::string link = Field(h + 157, 100);
        if (!longLink.empty()) link = longLink;
        if (!paxLink.empty()) link = paxLink;
        longName.clear(); longLink.clear(); paxPath.clear(); paxLink.clear();
        const uint32_t mode = static_cast<uint32_t>(Number(h + 100, 8)) & 0777; // never set-id bits
        const int64_t mtime = static_cast<int64_t>(Number(h + 136, 12));

        const auto rel = SafeMember(name);
        if (!rel) {
            // "./" (the root itself) is fine; anything else that escapes is not
            std::string trimmed = name;
            while (!trimmed.empty() && (trimmed.back() == '/' || trimmed.back() == '.')) trimmed.pop_back();
            if (!trimmed.empty()) throw TarError("The update has a file outside its folder: " + name + ".");
            Skip(gz.get(), size + Padding(size));
            continue;
        }
        const fs::path target = dest / *rel;
        if (type == '5') {
            MakeParents(dest, *rel + "/x");
            folders.emplace_back(target, mode, mtime);
            ++counts.dirs;
            Skip(gz.get(), size + Padding(size));
        } else if (type == '0' || type == '\0' || type == '7') {
            MakeParents(dest, *rel);
            const int fd = open(target.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, mode);
            if (fd < 0) {
                if (errno == EEXIST) throw TarError("The update has a file twice: " + *rel + ".");
                throw fs::filesystem_error("could not write", target, std::error_code(errno, std::generic_category()));
            }
            try {
                std::vector<char> buf(1 << 20);
                uint64_t left = size;
                while (left) {
                    const size_t chunk = static_cast<size_t>(std::min<uint64_t>(left, buf.size()));
                    ReadExact(gz.get(), buf.data(), chunk);
                    WriteAll(fd, buf.data(), chunk, target);
                    left -= chunk;
                    report(false);
                }
                Skip(gz.get(), Padding(size));
                const struct timespec times[2] = {{0, UTIME_OMIT}, {static_cast<time_t>(mtime), 0}};
                futimens(fd, times);
            } catch (...) {
                close(fd);
                throw;
            }
            if (close(fd) != 0) throw fs::filesystem_error("could not write", target, std::error_code(errno, std::generic_category()));
            written[*rel] = true;
            ++counts.files;
            counts.bytes += size;
        } else if (type == '2') {
            if (!SafeLinkTarget(*rel, link)) throw TarError("The update has a link out of its folder: " + *rel + ".");
            MakeParents(dest, *rel);
            if (symlink(link.c_str(), target.c_str()) != 0) {
                throw fs::filesystem_error("could not make a link", target, std::error_code(errno, std::generic_category()));
            }
            SetTime(target, mtime, true);
            ++counts.links;
            Skip(gz.get(), size + Padding(size));
        } else if (type == '1') {
            const auto from = SafeMember(link);
            if (!from || !written.count(*from)) throw TarError("The update has a link to a file it does not hold: " + *rel + ".");
            MakeParents(dest, *rel);
            fs::copy_file(dest / *from, target); // a copy: a later replace of one never changes the other
            fs::permissions(target, fs::status(dest / *from).permissions());
            SetTime(target, mtime, false);
            written[*rel] = true;
            ++counts.files;
            Skip(gz.get(), size + Padding(size));
        } else {
            throw TarError(std::string("The update has an entry of a kind it should not: ") + *rel + ".");
        }
        report(false);
    }
    // Deepest first, so a folder's time is the last change inside its parent. Its mode less the umask, as a
    // file's (open applies it) and as GNU tar does.
    const mode_t mask = umask(0);
    umask(mask);
    for (auto it = folders.rbegin(); it != folders.rend(); ++it) {
        chmod(std::get<0>(*it).c_str(), (std::get<1>(*it) & ~mask) | 0700);
        SetTime(std::get<0>(*it), std::get<2>(*it), false);
    }
    report(true);
    return counts;
}

} // namespace kf::modstool
