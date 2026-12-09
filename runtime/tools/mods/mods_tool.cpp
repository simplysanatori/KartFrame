#include "mods_tool.h"

#include "app_update.h"

#include "mods_zip.h"

#include <cryptopp/sha.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>

#include <dirent.h>
#include <fcntl.h>
#include <sched.h>
#include <sys/resource.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace kf::modstool {
namespace {

constexpr const char* kGameId = "RMCP01";
constexpr int kNativeSchema = 1; // native.kartframe.schema this app reads
constexpr const char* kDefaultCatalogUrl =
    "https://raw.githubusercontent.com/simplysanatori/gc-wii-game-fixes/main/catalog/mods.json";
constexpr const char* kRrFeed = "https://update.rwfc.net/RetroRewind/";
constexpr const char* kRrOldHost = "http://update.rwfc.net:8000/";
constexpr const char* kRrNewHost = "https://update.rwfc.net/";
constexpr uint32_t kModuleWindow = 0x200000; // the Kamek module window above MEM1 (runtime/src/memory.cpp)

// The progress text of a rebuild for this version of the app (shown with its percentage on the pack's row).
constexpr const char* kRebuildText = "Updating for this version";

// A job for the pack runs already: refused, nothing on the row changes (exit 3).
struct AlreadyRunning : std::runtime_error {
    using std::runtime_error::runtime_error;
};
// setup.sh --profile failed.
struct BuildFailed : std::runtime_error {
    using std::runtime_error::runtime_error;
};

std::string Env(const char* name) {
    const char* v = std::getenv(name);
    return v ? std::string(v) : std::string();
}

std::string Strip(std::string s) {
    const auto ws = [](unsigned char c) { return std::isspace(c) != 0; };
    while (!s.empty() && ws(static_cast<unsigned char>(s.back()))) s.pop_back();
    size_t i = 0;
    while (i < s.size() && ws(static_cast<unsigned char>(s[i]))) ++i;
    return s.substr(i);
}

std::string StripSlashes(std::string s) {
    while (!s.empty() && s.back() == '/') s.pop_back();
    size_t i = 0;
    while (i < s.size() && s[i] == '/') ++i;
    return s.substr(i);
}

bool StartsWith(const std::string& s, const std::string& prefix) { return s.rfind(prefix, 0) == 0; }
bool EndsWith(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

std::vector<std::string> Lines(const std::string& text) {
    std::vector<std::string> out;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        out.push_back(line);
    }
    return out;
}

Json ReadJson(const fs::path& path, Json fallback = {}) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return fallback;
    std::stringstream ss;
    ss << in.rdbuf();
    Json out;
    return Json::Parse(ss.str(), out) ? out : fallback;
}

bool IsFile(const fs::path& p) {
    std::error_code ec;
    return fs::is_regular_file(p, ec);
}
bool IsDir(const fs::path& p) {
    std::error_code ec;
    return fs::is_directory(p, ec);
}
bool IsLink(const fs::path& p) {
    std::error_code ec;
    return fs::is_symlink(p, ec);
}
bool Exists(const fs::path& p) {
    std::error_code ec;
    return fs::exists(p, ec);
}
void RemoveAll(const fs::path& p) {
    std::error_code ec;
    fs::remove_all(p, ec);
}
void RemoveFile(const fs::path& p) {
    std::error_code ec;
    fs::remove(p, ec);
}

// A version or a date from a catalogue value: its text, or its JSON for a number.
std::string ValueText(const Json& v) {
    if (v.IsString()) return v.AsString();
    if (v.IsNumber()) return v.Dump();
    return {};
}
// Python's `a or b` on two catalogue values, as text.
std::string FirstText(const Json& a, const Json& b) { return a.Truthy() ? ValueText(a) : (b.Truthy() ? ValueText(b) : ""); }

uint32_t Be32(const unsigned char* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) | (static_cast<uint32_t>(p[2]) << 8) | p[3];
}

} // namespace

uint64_t ProcStart(long pid) {
    std::ifstream in("/proc/" + std::to_string(pid) + "/stat");
    std::string text;
    std::getline(in, text);
    const size_t close = text.rfind(')');
    if (close == std::string::npos) return 0;
    std::istringstream fields(text.substr(close + 2));
    std::string state;
    fields >> state;
    if (state == "Z" || state == "X") return 0;
    std::string skip;
    for (int i = 0; i < 18; ++i) fields >> skip; // fields 4..21
    uint64_t start = 0;
    fields >> start;
    return start;
}

int RunProcess(const std::vector<std::string>& argv, const fs::path& log, bool append,
               const std::vector<std::pair<std::string, std::string>>& env, const std::function<void()>& before) {
    std::fflush(nullptr);
    const pid_t pid = fork();
    if (pid < 0) throw ModError("Could not start a helper program.");
    if (pid == 0) {
        const int in = open("/dev/null", O_RDONLY);
        if (in >= 0) dup2(in, 0);
        if (!log.empty()) {
            const int fd = open(log.c_str(), O_WRONLY | O_CREAT | O_CLOEXEC | (append ? O_APPEND : O_TRUNC), 0644);
            if (fd >= 0) {
                dup2(fd, 1);
                dup2(fd, 2);
            }
        }
        for (const auto& [k, v] : env) setenv(k.c_str(), v.c_str(), 1);
        if (before) before();
        std::vector<char*> args;
        for (const auto& a : argv) args.push_back(const_cast<char*>(a.c_str()));
        args.push_back(nullptr);
        execvp(args[0], args.data());
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

namespace {

fs::path ModDir(const std::string& id) { return CurrentPaths().mods / id; }

} // namespace

// ---- small helpers -------------------------------------------------------------------------------------

Paths CurrentPaths() {
    Paths p;
    const std::string home = Env("KARTFRAME_HOME");
    p.home = !home.empty() ? fs::path(home) : fs::path(Env("HOME")) / ".local/share/KartFrame";
    p.mods = p.home / "mods";
    p.saves = p.home / "mod-saves";
    const std::string app = Env("KARTFRAME_APP");
    if (!app.empty()) {
        p.app = app;
    } else {
        // The kit's copy sits in <app>/kit/bin; a development install's in $KARTFRAME_HOME/bin.
        std::error_code ec;
        const fs::path exe = fs::read_symlink("/proc/self/exe", ec);
        const fs::path dir = exe.parent_path();
        p.app = dir.filename() == "bin" && dir.parent_path().filename() == "kit" ? dir.parent_path().parent_path()
                                                                                 : dir.parent_path();
    }
    const std::string catalog = Env("KARTFRAME_MODS_CATALOG"), kit = Env("KARTFRAME_KIT"), setup = Env("KARTFRAME_SETUP");
    p.catalog = !catalog.empty() ? fs::path(catalog) : p.app / "mods" / "catalog.json";
    p.kit = !kit.empty() ? fs::path(kit) : p.app / "kit";
    p.setup = !setup.empty() ? fs::path(setup) : p.app / "setup.sh";
    return p;
}

bool ValidId(const std::string& id) {
    // ^[a-z0-9]+(-[a-z0-9]+)*$
    if (id.empty() || id.size() > 40 || id.front() == '-' || id.back() == '-') return false;
    char prev = 0;
    for (const char c : id) {
        const bool alnum = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        if (!alnum && c != '-') return false;
        if (c == '-' && prev == '-') return false;
        prev = c;
    }
    return true;
}

void WriteAtomic(const fs::path& path, const std::string& text) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    static unsigned counter = 0;
    const fs::path tmp = path.string() + ".tmp." + std::to_string(getpid()) + "." + std::to_string(counter++);
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << text;
        out.flush();
        if (!out) {
            RemoveFile(tmp);
            throw fs::filesystem_error("could not write", path, std::make_error_code(std::errc::io_error));
        }
    }
    fs::rename(tmp, path);
}

std::string ReadFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

std::string Sha256Of(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw fs::filesystem_error("could not read", path, std::make_error_code(std::errc::no_such_file_or_directory));
    CryptoPP::SHA256 hash;
    std::vector<char> buf(1 << 20);
    while (in) {
        in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
        const std::streamsize n = in.gcount();
        if (n > 0) hash.Update(reinterpret_cast<const CryptoPP::byte*>(buf.data()), static_cast<size_t>(n));
    }
    CryptoPP::byte digest[CryptoPP::SHA256::DIGESTSIZE];
    hash.Final(digest);
    static const char* const kHex = "0123456789abcdef";
    std::string out;
    for (const auto b : digest) {
        out.push_back(kHex[b >> 4]);
        out.push_back(kHex[b & 15]);
    }
    return out;
}

void Progress(const std::string& id, int percent, const std::string& stage, const std::string& text) {
    WriteAtomic(ModDir(id) / "progress", std::to_string(percent) + " " + stage + " " + text + "\n");
}

std::string OfText(uint64_t done, uint64_t total) {
    char buf[64];
    if (total >= 1000ull * 1000 * 1000) {
        std::snprintf(buf, sizeof(buf), "%.1f of %.1f GB", static_cast<double>(done) / 1e9, static_cast<double>(total) / 1e9);
    } else {
        std::snprintf(buf, sizeof(buf), "%.0f of %.0f MB", static_cast<double>(done) / 1e6, static_cast<double>(total) / 1e6);
    }
    return buf;
}

std::string DownloadText(uint64_t done, uint64_t total) {
    return total ? "Downloading \xC2\xB7 " + OfText(done, total) : std::string("Downloading");
}

std::vector<long> VersionKey(const std::string& text) {
    std::vector<long> out;
    size_t start = 0;
    while (true) {
        const size_t dot = text.find('.', start);
        const std::string part = text.substr(start, dot == std::string::npos ? std::string::npos : dot - start);
        const bool digits = !part.empty() && std::all_of(part.begin(), part.end(), [](unsigned char c) { return std::isdigit(c); });
        out.push_back(digits ? std::strtol(part.c_str(), nullptr, 10) : 0);
        if (dot == std::string::npos) break;
        start = dot + 1;
    }
    return out;
}

namespace {

bool IsVersion(const std::string& s) {
    // ^\d+(\.\d+)+$
    if (s.empty() || s.find('.') == std::string::npos || s.front() == '.' || s.back() == '.') return false;
    char prev = 0;
    for (const char c : s) {
        if (c == '.' && prev == '.') return false;
        if (c != '.' && !std::isdigit(static_cast<unsigned char>(c))) return false;
        prev = c;
    }
    return true;
}

bool Inside(const fs::path& root, const fs::path& path) {
    // path strictly below root, both already resolved.
    auto r = root.begin(), p = path.begin();
    for (; r != root.end(); ++r, ++p) {
        if (p == path.end() || *r != *p) return false;
    }
    return p != path.end();
}

} // namespace

size_t ExtractZip(const fs::path& archive, const fs::path& dest,
                  const std::function<std::optional<std::string>(const std::string&)>& keep,
                  const std::function<void(uint64_t, uint64_t)>& progress) {
    ZipReader zip(archive);
    const fs::path root = fs::weakly_canonical(dest);
    struct Job {
        const ZipEntry* entry;
        std::string target;
    };
    std::vector<Job> jobs;
    uint64_t total = 0;
    for (const auto& e : zip.Entries()) {
        if (e.IsDir()) continue;
        const auto rel = SafeMember(e.name);
        const auto target = rel ? keep(*rel) : std::nullopt;
        if (!target || target->empty()) continue;
        if (e.IsSymlink()) continue; // a link: never
        jobs.push_back({&e, *target});
        total += e.size;
    }
    uint64_t done = 0;
    size_t count = 0;
    for (const auto& job : jobs) {
        const fs::path target = dest / job.target;
        // Resolved before any folder is made: the save folder is a link out of the pack.
        if (!Inside(root, fs::weakly_canonical(target))) throw ModError("The download has a file outside its folder.");
        fs::create_directories(target.parent_path());
        if (!Inside(root, fs::weakly_canonical(target))) throw ModError("The download has a file outside its folder.");
        const int fd = open(target.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0644);
        if (fd < 0) throw fs::filesystem_error("could not write", target, std::error_code(errno, std::generic_category()));
        try {
            zip.Extract(*job.entry, [&](const char* data, size_t n) {
                while (n) {
                    const ssize_t w = write(fd, data, n);
                    if (w < 0 && errno == EINTR) continue;
                    if (w <= 0) throw fs::filesystem_error("could not write", target, std::error_code(errno ? errno : EIO, std::generic_category()));
                    data += w;
                    n -= static_cast<size_t>(w);
                }
            });
        } catch (...) {
            close(fd);
            throw;
        }
        if (close(fd) != 0) throw fs::filesystem_error("could not write", target, std::error_code(errno, std::generic_category()));
        ++count;
        done += job.entry->size;
        if (progress) progress(done, total);
    }
    return count;
}

// ---- catalogue -----------------------------------------------------------------------------------------

namespace {
bool g_liveTried = false;
std::optional<Json> g_live;
} // namespace

void ResetLiveCatalog() {
    g_liveTried = false;
    g_live.reset();
}

const Edition* Pack::FindEdition(const std::string& want) const {
    for (const auto& e : editions) {
        if (e.id == want) return &e;
    }
    return nullptr;
}

const Pack* FindPack(const Catalog& catalog, const std::string& id) {
    for (const auto& p : catalog) {
        if (p.id == id) return &p;
    }
    return nullptr;
}

std::optional<Pack> ParsePack(const Json& native, const std::map<std::string, Json>& entries) {
    // An edition with an "entry" takes its download (source), size, Riivolution XML and options and its
    // version (version, else updated) from that entry; one without is added from my own file only. Only a
    // pack-level install of type retro_rewind_feed replaces the entry's source.
    const std::string packId = native.Str("id");
    if (!ValidId(packId) || packId == "base") return std::nullopt;
    if (native.Has("game_id") && native.Str("game_id") != kGameId) return std::nullopt;
    const Json baseLayout = native["layout"].IsObject() ? native["layout"] : Json::Object();
    const Json& nativeInstall = native["install"];
    const bool feed = nativeInstall.IsObject() && nativeInstall.Str("type") == "retro_rewind_feed";
    Pack pack;
    for (const Json& ed : native["editions"].Items()) {
        if (!ed.IsObject() || !ValidId(ed.Str("id"))) continue;
        const Json* entry = nullptr;
        if (ed.Has("entry") && !ed["entry"].IsNull()) {
            const auto it = ed["entry"].IsString() ? entries.find(ed["entry"].AsString()) : entries.end();
            if (it == entries.end() || !it->second.IsObject() || it->second.Str("kind") != "riivolution") continue;
            bool pal = false;
            for (const Json& g : it->second["game_ids"].Items()) pal |= g.IsString() && g.AsString() == kGameId;
            if (!pal) continue;
            entry = &it->second;
        }
        static const Json kEmpty = Json::Object();
        const Json& en = entry ? *entry : kEmpty;
        Json layout = baseLayout;
        if (ed["layout"].IsObject()) {
            for (const auto& [k, v] : ed["layout"].Members()) layout.Set(k, v);
        }
        if (!layout["code_pul"].IsString()) continue;
        if (!(layout.Has("riivolution") && layout["riivolution"].IsNull())) {
            Json riiv = layout["riivolution"].IsObject() ? layout["riivolution"] : Json::Object();
            std::string root = StripSlashes(layout.Str("root", "."));
            if (root.empty()) root = ".";
            const Json& xml = en["xml"];
            if (!riiv.Has("xml") && xml.IsString()) {
                // The entry's path is inside the download; the descriptor's is inside the pack's root.
                if (root == ".") {
                    riiv.Set("xml", xml);
                } else if (StartsWith(xml.AsString(), root + "/")) {
                    riiv.Set("xml", xml.AsString().substr(root.size() + 1));
                }
            }
            if (!riiv.Has("options") && entry) riiv.Set("options", en["riivolution_options"].Truthy() ? en["riivolution_options"] : Json::Array());
            layout.Set("riivolution", riiv["xml"].Truthy() ? riiv : Json());
        }
        Edition out;
        out.id = ed.Str("id");
        out.name = ed.Str("name", out.id);
        out.tooltip = ed.Str("tooltip");
        const Json& size = en["size"].Truthy() ? en["size"] : ed["size"];
        out.size = size.IsNumber() ? size.AsInt() : 0;
        out.format = ed.Str("format", "riivolution");
        if (feed) {
            out.install = nativeInstall;
        } else if (en["source"].Truthy()) {
            out.install = en["source"];
        } else {
            out.install = Json::Object();
            out.install.Set("type", "link");
        }
        // Retro Rewind's version is the feed's; others are the entry's (version, else updated).
        out.version = feed ? std::string() : FirstText(en["version"], en["updated"]);
        out.entry = en.Str("id");
        out.release = FirstText(en["version"], en["updated"]);
        out.sha256 = en.Str("sha256");
        std::transform(out.sha256.begin(), out.sha256.end(), out.sha256.begin(), [](unsigned char c) { return std::tolower(c); });
        out.layout = std::move(layout);
        pack.editions.push_back(std::move(out));
    }
    if (pack.editions.empty()) return std::nullopt;
    const Json* first = nullptr;
    for (const auto& e : pack.editions) {
        if (!e.entry.empty()) {
            first = &entries.at(e.entry);
            break;
        }
    }
    static const Json kEmpty = Json::Object();
    const Json& f = first ? *first : kEmpty;
    pack.id = packId;
    pack.name = native["name"].Truthy() ? native.Str("name") : f.Str("name", packId);
    pack.homepage = f.Str("homepage");
    pack.link = native["link"].Truthy() ? native.Str("link") : f.Str("homepage");
    pack.linkLabel = native.Str("link_label");
    pack.status = native.Str("status", "testing");
    pack.product = native.Str("product", "pulsar");
    pack.online = native["online"];
    return pack;
}

Catalog LoadCatalog(bool live) {
    const Paths paths = CurrentPaths();
    Json liveData;
    bool haveLive = false;
    if (live && Env("KARTFRAME_MODS_OFFLINE") != "1") {
        if (!g_liveTried) {
            g_liveTried = true;
            try {
                const std::string url = Env("KARTFRAME_CATALOG_URL").empty() ? kDefaultCatalogUrl : Env("KARTFRAME_CATALOG_URL");
                const std::string text = FetchText(url, 10);
                Json parsed;
                if (Json::Parse(text, parsed) && parsed.IsObject()) {
                    g_live = parsed;
                    WriteAtomic(paths.mods / "catalog-cache.json", text);
                }
            } catch (const std::exception&) {
            }
        }
        if (g_live) {
            liveData = *g_live;
            haveLive = true;
        }
    }
    if (!haveLive) liveData = ReadJson(paths.mods / "catalog-cache.json");
    std::map<std::string, Json> entries;
    std::vector<std::pair<std::string, Json>> natives;
    const Json bundled = ReadJson(paths.catalog);
    const Json* lists[] = {&bundled, &liveData};
    for (const Json* data : lists) {
        if (!data->IsObject()) continue;
        for (const Json& entry : (*data)["mods"].Items()) {
            if (entry.IsObject() && entry["id"].IsString()) entries[entry.Str("id")] = entry;
        }
        const Json& native = (*data)["native"];
        const Json& block = native.IsObject() ? native["kartframe"] : Json();
        if (block.IsObject() && block["schema"].IsNumber() && block["schema"].AsDouble() == kNativeSchema) {
            for (const Json& n : block["packs"].Items()) {
                if (!n.IsObject() || !n["id"].IsString()) continue;
                bool replaced = false;
                for (auto& [id, old] : natives) {
                    if (id == n.Str("id")) {
                        old = n;
                        replaced = true;
                    }
                }
                if (!replaced) natives.emplace_back(n.Str("id"), n);
            }
        }
    }
    Catalog packs;
    for (const auto& [id, native] : natives) {
        if (auto pack = ParsePack(native, entries)) packs.push_back(std::move(*pack));
    }
    return packs;
}

Json CatalogJson(const Catalog& catalog) {
    Json out = Json::Object();
    for (const auto& p : catalog) {
        Json pack = Json::Object();
        pack.Set("id", p.id);
        pack.Set("name", p.name);
        pack.Set("homepage", p.homepage);
        pack.Set("link", p.link);
        pack.Set("link_label", p.linkLabel);
        pack.Set("status", p.status);
        pack.Set("product", p.product);
        pack.Set("online", p.online);
        Json eds = Json::Array();
        for (const auto& e : p.editions) {
            Json ed = Json::Object();
            ed.Set("id", e.id);
            ed.Set("name", e.name);
            ed.Set("tooltip", e.tooltip);
            ed.Set("size", e.size ? Json(e.size) : Json());
            ed.Set("format", e.format);
            ed.Set("install", e.install);
            ed.Set("version", e.version.empty() ? Json() : Json(e.version));
            ed.Set("entry", e.entry.empty() ? Json() : Json(e.entry));
            ed.Set("release", e.release.empty() ? Json() : Json(e.release));
            ed.Set("layout", e.layout);
            eds.Push(std::move(ed));
        }
        pack.Set("editions", std::move(eds));
        out.Set(p.id, std::move(pack));
    }
    return out;
}

// ---- Code.pul check ------------------------------------------------------------------------------------

CodeInfo CheckCodePul(const fs::path& path) {
    std::error_code ec;
    const auto size = fs::file_size(path, ec);
    if (ec) throw ModError("The pack has no Code.pul where the catalogue says.");
    if (size > (64u << 20)) throw ModError("The pack's code is larger than KartFrame's module space.");
    const std::string text = ReadFile(path);
    const auto* data = reinterpret_cast<const unsigned char*>(text.data());
    if (text.size() < 0x30) throw ModError("The pack's Code.pul is too small.");
    const uint32_t sizes[4] = {Be32(data), Be32(data + 4), Be32(data + 8), Be32(data + 12)};
    const uint64_t sum = static_cast<uint64_t>(sizes[0]) + sizes[1] + sizes[2] + sizes[3];
    const unsigned char* pal = nullptr;
    uint64_t palSize = 0;
    if (sum && 16 + sum == text.size()) {
        if (sizes[0]) {
            pal = data + 16;
            palSize = sizes[0];
        }
    } else {
        pal = data;
        palSize = text.size();
    }
    if (!pal) throw ModError("The pack's Code.pul has no code for PAL Mario Kart Wii.");
    if (palSize < 16) throw ModError("The pack's Code.pul is not a Pulsar/Kamek file KartFrame can build.");
    const uint32_t magic0 = Be32(pal), magic1 = Be32(pal + 4), bss = Be32(pal + 8), code = Be32(pal + 12);
    if (magic0 != 0x4B616D65 || (magic1 != 0x6B000002 && magic1 != 0x6B000003)) {
        throw ModError("The pack's Code.pul is not a Pulsar/Kamek file KartFrame can build.");
    }
    if (static_cast<uint64_t>(code) + bss + 0x20 > kModuleWindow) throw ModError("The pack's code is larger than KartFrame's module space.");
    return {code, bss, magic1 == 0x6B000002 ? 2 : 3};
}

// ---- the pack descriptor -------------------------------------------------------------------------------

namespace {
bool CodeWrite(const std::string& s) {
    // 0x[0-9A-Fa-f]{8}(\+[0-9]+)?
    if (s.size() < 10 || s[0] != '0' || s[1] != 'x') return false;
    for (size_t i = 2; i < 10; ++i) {
        if (!std::isxdigit(static_cast<unsigned char>(s[i]))) return false;
    }
    if (s.size() == 10) return true;
    if (s[10] != '+' || s.size() == 11) return false;
    return std::all_of(s.begin() + 11, s.end(), [](unsigned char c) { return std::isdigit(c); });
}
} // namespace

void WriteDescriptor(const Pack& pack, const Edition& edition, const std::string& version) {
    const Json& layout = edition.layout;
    std::string root = StripSlashes(layout.Str("root", "."));
    if (root.empty()) root = ".";
    const std::string modRoot = root == "." ? "sd" : "sd/" + root;
    std::string codePul = layout.Str("code_pul");
    while (!codePul.empty() && codePul.front() == '/') codePul.erase(0, 1);
    const bool wfc = pack.online.IsString() && pack.online.AsString() == "retro-wfc" && layout["retro_wfc_payload"].Truthy();
    const Json& linkBase = layout["module_link_base"];
    std::vector<std::string> lines = {
        "# Written by the Mods page (kartframe-mods); read by frame/setup.sh --profile.",
        "schema_version: 1",
        "id: " + pack.id,
        "name: " + JsonQuote(pack.name),
        "product: " + pack.product,
        "version: " + JsonQuote(version),
        "edition: " + edition.id,
        "code_pul: " + JsonQuote("sd/" + codePul),
        "mod_root: " + modRoot,
        "overlay_root: ../" + modRoot,
        "region: P",
        "module_guest_base: 0x81800000",
        "module_link_base: " + (linkBase.IsNull() ? std::string("0x803992E0") : ValueText(linkBase)),
        std::string("requires_game_id: ") + kGameId,
        std::string("enable_retro_wfc: ") + (wfc ? "true" : "false"),
    };
    if (wfc) lines.push_back("retro_wfc_payload: " + JsonQuote(ValueText(layout["retro_wfc_payload"])));
    std::vector<std::string> writes;
    for (const Json& w : layout["online_only_code_writes"].Items()) {
        const std::string s = ValueText(w);
        if (CodeWrite(s)) writes.push_back(s);
    }
    if (!writes.empty()) {
        lines.push_back("online_only_code_writes:");
        for (const auto& w : writes) lines.push_back("  - " + JsonQuote(w));
    }
    const Json& riiv = layout["riivolution"];
    if (riiv.IsObject() && riiv["xml"].Truthy()) {
        lines.push_back("riivolution:");
        lines.push_back("  xml: " + JsonQuote(ValueText(riiv["xml"])));
        if (riiv["options"].Truthy()) {
            lines.push_back("  options:");
            for (const Json& o : riiv["options"].Items()) {
                if (!o.IsObject()) continue;
                lines.push_back("    - section: " + JsonQuote(o.Str("section")));
                lines.push_back("      option: " + JsonQuote(ValueText(o["option"])));
                lines.push_back("      choice: " + std::to_string(o["choice"].IsNumber() ? o["choice"].AsInt() : 0));
            }
        }
    }
    std::string text;
    for (const auto& l : lines) text += l + "\n";
    WriteAtomic(ModDir(pack.id) / "profile.yml", text);
}

void LinkSaves(const std::string& id, const fs::path& sd) {
    // The pack's Riivolution save folder lives outside mods/<id>, so Remove keeps it.
    const fs::path keep = CurrentPaths().saves / id;
    fs::create_directories(keep);
    const fs::path link = sd / "riivolution" / "save";
    fs::create_directories(link.parent_path());
    if (IsLink(link) || !Exists(link)) {
        if (IsLink(link)) fs::remove(link);
        fs::create_directory_symlink(keep, link);
    }
}

// ---- getting a pack ------------------------------------------------------------------------------------

namespace {

std::string ReplaceAll(std::string s, const std::string& from, const std::string& to) {
    for (size_t at = 0; (at = s.find(from, at)) != std::string::npos; at += to.size()) s.replace(at, from.size(), to);
    return s;
}

struct RrFeed {
    std::string install;
    std::vector<std::pair<std::string, std::string>> versions, deletions;
};

RrFeed FetchRrFeed() {
    RrFeed feed;
    const auto installLines = Lines(Strip(FetchText(std::string(kRrFeed) + "RetroRewindInstall.txt")));
    feed.install = installLines.empty() ? std::string() : ReplaceAll(Strip(installLines[0]), kRrOldHost, kRrNewHost);
    for (const auto& line : Lines(FetchText(std::string(kRrFeed) + "RetroRewindVersion.txt"))) {
        // "<version> <url> <...>", four fields
        std::vector<std::string> parts;
        std::string rest = Strip(line);
        for (int i = 0; i < 3; ++i) {
            const size_t sp = rest.find(' ');
            if (sp == std::string::npos) break;
            parts.push_back(rest.substr(0, sp));
            rest = rest.substr(sp + 1);
        }
        parts.push_back(rest);
        if (parts.size() == 4 && IsVersion(parts[0])) feed.versions.emplace_back(parts[0], ReplaceAll(parts[1], kRrOldHost, kRrNewHost));
    }
    for (const auto& line : Lines(FetchText(std::string(kRrFeed) + "RetroRewindDelete.txt"))) {
        const std::string s = Strip(line);
        const size_t sp = s.find(' ');
        if (sp == std::string::npos) continue;
        const std::string v = s.substr(0, sp);
        if (IsVersion(v)) feed.deletions.emplace_back(v, Strip(s.substr(sp + 1)));
    }
    if (feed.install.empty()) throw ModError("Retro Rewind's server did not name a download.");
    return feed;
}

std::optional<std::string> RrRelative(const std::string& path, const std::string& root) {
    const auto rel = SafeMember(path);
    if (!rel || !StartsWith(*rel, root + "/")) return std::nullopt;
    return rel;
}

std::function<void(uint64_t, uint64_t)> DownloadProgress(const std::string& id) {
    return [id](uint64_t d, uint64_t t) {
        Progress(id, static_cast<int>(1 + (t ? std::min<uint64_t>(30 * d / t, 30) : 0)), "download", DownloadText(d, t));
    };
}

std::function<void(uint64_t, uint64_t)> UnpackProgress(const std::string& id, int from, int to) {
    return [id, from, to](uint64_t d, uint64_t t) {
        const int pct = from + static_cast<int>(t ? (to - from) * d / t : 0);
        Progress(id, pct, "unpack", t ? "Unpacking \xC2\xB7 " + OfText(d, t) : std::string("Unpacking"));
    };
}

// Upstream's RetroRewindPack.kt: the full zip when nothing is installed, then every newer update, each
// followed by the deletions of its version. Only the RetroRewind6/ tree is kept.
std::string GetRetroRewind(const std::string& id, const Edition& edition, const fs::path& sd, const fs::path& work,
                           std::string have) {
    const std::string root = edition.layout.Str("root", "RetroRewind6");
    Progress(id, 1, "download", "Checking Retro Rewind's server");
    const RrFeed feed = FetchRrFeed();
    const auto keep = [&root](const std::string& rel) { return RrRelative(rel, root); };
    if (have.empty()) {
        const fs::path zip = work / "full.zip";
        Download(feed.install, zip, DownloadProgress(id), static_cast<uint64_t>(edition.size));
        Progress(id, 31, "unpack", "Unpacking");
        const size_t n = ExtractZip(zip, sd, keep, UnpackProgress(id, 31, 33));
        RemoveFile(zip);
        if (n == 0) throw ModError("The Retro Rewind download has no RetroRewind6 folder.");
        const fs::path vfile = sd / root / "version.txt";
        have = IsFile(vfile) ? Strip(ReadFile(vfile)) : std::string();
        if (have.empty()) throw ModError("The Retro Rewind download has no version.");
    }
    auto versions = feed.versions;
    std::stable_sort(versions.begin(), versions.end(), [](const auto& a, const auto& b) { return VersionKey(a.first) < VersionKey(b.first); });
    for (const auto& [version, url] : versions) {
        if (VersionKey(version) <= VersionKey(have)) continue;
        Progress(id, 33, "download", "Downloading update " + version);
        const fs::path upd = work / ("update-" + version + ".zip");
        Download(url, upd, {});
        ExtractZip(upd, sd, keep);
        RemoveFile(upd);
        for (const auto& [dv, path] : feed.deletions) {
            if (VersionKey(have) < VersionKey(dv) && VersionKey(dv) <= VersionKey(version)) {
                if (const auto rel = RrRelative(path, root)) {
                    const fs::path target = sd / *rel;
                    if (IsLink(target) || IsFile(target)) {
                        RemoveFile(target);
                    } else if (IsDir(target)) {
                        RemoveAll(target);
                    }
                }
            }
        }
        have = version;
        WriteAtomic(sd / root / "version.txt", version + "\n");
    }
    return have;
}

void GetArchive(const std::string& id, const Edition& edition, const fs::path& sd, const fs::path& work) {
    const std::string kind = edition.InstallType();
    std::string url;
    if (kind == "https") {
        url = edition.install.Str("url");
    } else if (kind == "gdrive") {
        url = "https://drive.usercontent.google.com/download?id=" + edition.install.Str("file_id") + "&export=download&confirm=t";
    } else {
        throw ModError("This pack has no direct download. Get it from its page, then use Add from file.");
    }
    const fs::path zip = work / "pack.zip";
    Download(url, zip, DownloadProgress(id), static_cast<uint64_t>(edition.size));
    if (!edition.sha256.empty()) {
        Progress(id, 31, "check", "Checking the download");
        if (Sha256Of(zip) != edition.sha256) throw ModError("The download does not match the catalogue's checksum.");
    }
    UnpackArchive(id, edition, zip, sd);
    RemoveFile(zip);
}

// A US disc's localised files and the PAL names the PAL game asks for (UNVERIFIED against Pulsar's own
// loader: it opens the region's names, so a PAL build would read the unmodded PAL menus without these).
void AddPalNames(const fs::path& root, const fs::path& clean) {
    static const std::map<char, std::vector<std::string>> kSuffix = {{'U', {"E", "G", "I"}}, {'M', {"S"}}, {'Q', {"F"}}};
    static const std::vector<std::pair<std::string, std::vector<std::string>>> kStrap = {
        {"English.szs", {"English.szs", "German.szs", "Italian.szs"}},
        {"Spanish_US.szs", {"Spanish_EU.szs"}},
        {"French.szs", {"French.szs"}}};
    std::vector<fs::path> found;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = it->path().filename().string();
        if (name.size() > 6 && EndsWith(name, ".szs") && name[name.size() - 6] == '_' && kSuffix.count(name[name.size() - 5])) {
            found.push_back(it->path());
        }
    }
    for (const auto& path : found) {
        const std::string name = path.filename().string();
        const std::string stem = name.substr(0, name.size() - 6);
        for (const auto& pal : kSuffix.at(name[name.size() - 5])) {
            const fs::path twin = path.parent_path() / (stem + "_" + pal + ".szs");
            if (!Exists(twin) && IsFile(clean / fs::relative(twin, root))) fs::create_hard_link(path, twin);
        }
    }
    const fs::path us = root / "Boot" / "Strap" / "us";
    if (IsDir(us)) {
        const fs::path eu = root / "Boot" / "Strap" / "eu";
        fs::create_directories(eu);
        for (const auto& [name, pals] : kStrap) {
            for (const auto& pal : pals) {
                if (IsFile(us / name) && !Exists(eu / pal)) fs::create_hard_link(us / name, eu / pal);
            }
        }
    }
}

fs::path FindNodtool() {
    const std::string env = Env("KARTFRAME_NODTOOL");
    if (!env.empty()) return env;
    const std::string cache = Env("KARTFRAME_CACHE");
    const fs::path dir = (!cache.empty() ? fs::path(cache) : fs::path(Env("HOME")) / ".cache/kartframe") / "nodtool";
    std::vector<fs::path> found;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (IsFile(it->path() / "nodtool")) found.push_back(it->path() / "nodtool");
    }
    if (found.empty()) throw ModError("nodtool is missing; run the first setup again.");
    std::sort(found.begin(), found.end());
    return found.back();
}

// My own pre-patched disc image: only the pack's files are kept, the Pulsar Binaries folder and the files
// that differ from the PAL disc, never main.dol, the REL or other disc data.
size_t GetDiscImage(const std::string& id, const Edition& edition, const fs::path& image, const fs::path& sd, const fs::path& work) {
    const fs::path nod = FindNodtool();
    Progress(id, 2, "unpack", "Reading the disc image");
    const fs::path ext = work / "disc";
    if (RunProcess({nod.string(), "extract", "-q", image.string(), ext.string()}, ModDir(id) / "job.log", true) != 0) {
        throw ModError("nodtool could not read that disc image.");
    }
    const fs::path files = IsDir(ext / "files") ? ext / "files" : ext / "DATA" / "files";
    const fs::path clean = CurrentPaths().home / "game" / "DATA" / "files";
    if (!IsFile(files / "Binaries" / "Code.pul")) throw ModError("That disc image has no Pulsar pack (no Binaries/Code.pul).");
    const fs::path root = sd / edition.layout.Str("root", "files");
    std::vector<fs::path> all;
    for (fs::recursive_directory_iterator it(files), end; it != end; ++it) {
        if (it->is_symlink() || !it->is_regular_file()) continue;
        all.push_back(it->path());
    }
    std::sort(all.begin(), all.end());
    size_t kept = 0;
    for (const auto& path : all) {
        const std::string rel = fs::relative(path, files).generic_string();
        const std::string top = rel.substr(0, rel.find('/'));
        if (top == "rel" || EndsWith(rel, ".dol")) continue; // disc code: never kept
        const fs::path theirs = clean / rel;
        if (top != "Binaries" && IsFile(theirs) && fs::file_size(theirs) == fs::file_size(path) && Sha256Of(theirs) == Sha256Of(path)) {
            continue; // unchanged from my PAL disc
        }
        const fs::path target = root / rel;
        fs::create_directories(target.parent_path());
        std::error_code ec;
        fs::rename(path, target, ec);
        if (ec) {
            fs::copy_file(path, target, fs::copy_options::overwrite_existing);
            fs::remove(path);
        }
        ++kept;
    }
    RemoveAll(ext);
    AddPalNames(root, clean);
    return kept;
}

// My pack folder, copied: never linked, because updates and the game write into the installed copy.
// Symlinks and the Riivolution app (apps/) are left out.
void CopyFolder(const fs::path& src, const fs::path& dest) {
    std::vector<fs::path> items;
    for (const auto& e : fs::directory_iterator(src)) items.push_back(e.path());
    std::sort(items.begin(), items.end());
    for (const auto& item : items) {
        std::string lower = item.filename().string();
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return std::tolower(c); });
        if (lower == "apps" || IsLink(item)) continue;
        fs::copy(item, dest / item.filename(), fs::copy_options::recursive | fs::copy_options::skip_symlinks);
    }
}

std::string KitFingerprint() {
    const Json kit = ReadJson(CurrentPaths().kit / "kit.json");
    return kit.Str("fingerprint");
}

// The pack has a build for this kit: in bin/, or complete in bin.next/ (setup.sh made it while the pack's game
// ran; kartframe.sh swaps it in at the next start). kartframe.build.txt is the last file setup.sh writes there.
bool BuiltFor(const fs::path& mdir, const std::string& kit) {
    for (const char* dir : {"bin", "bin.next"}) {
        const fs::path bin = mdir / dir;
        if (!IsFile(bin / "kartframe") || !IsFile(bin / "kartframe.fingerprint")) continue;
        if (std::string(dir) == "bin.next" && !IsFile(bin / "kartframe.build.txt")) continue;
        std::string fp = ReadFile(bin / "kartframe.fingerprint");
        fp = Strip(fp.substr(0, fp.find('\n')));
        if (fp == kit) return true;
    }
    return false;
}

CodeInfo Verify(const std::string& id, const Edition& edition, const fs::path& sd) {
    Progress(id, 36, "check", "Checking the pack");
    std::string codePul = edition.layout.Str("code_pul");
    while (!codePul.empty() && codePul.front() == '/') codePul.erase(0, 1);
    if (!IsFile(sd / codePul)) throw ModError("The pack has no Code.pul where the catalogue says.");
    const CodeInfo code = CheckCodePul(sd / codePul);
    const Json& riiv = edition.layout["riivolution"];
    if (riiv.IsObject() && riiv["xml"].Truthy()) {
        std::string root = StripSlashes(edition.layout.Str("root", "."));
        if (root.empty()) root = ".";
        if (!IsFile(sd / root / ValueText(riiv["xml"]))) throw ModError("The pack has no Riivolution file where the catalogue says.");
    }
    return code;
}

} // namespace

std::vector<int> AllowedCpus() {
    std::vector<int> cpus;
    cpu_set_t set;
    CPU_ZERO(&set);
    if (sched_getaffinity(0, sizeof(set), &set) != 0) return cpus;
    for (int c = 0; c < CPU_SETSIZE; ++c)
        if (CPU_ISSET(c, &set)) cpus.push_back(c);
    return cpus;
}

namespace {

std::string CpuList(const std::vector<int>& cpus) {
    std::string out;
    for (size_t i = 0; i < cpus.size();) {
        size_t j = i;
        while (j + 1 < cpus.size() && cpus[j + 1] == cpus[j] + 1) ++j;
        if (!out.empty()) out += ",";
        out += std::to_string(cpus[i]) + (j > i ? "-" + std::to_string(cpus[j]) : "");
        i = j + 1;
    }
    return out;
}

// frame/setup.sh --profile: translate and compile; it keeps the progress file current. With a text (a rebuild
// for this version), every progress line of the build says it instead of each step's own.
void Build(const std::string& id, const std::string& text = {}) {
    if (text.empty()) {
        Progress(id, 38, "translate", "Translating");
    } else {
        Progress(id, 0, "translate", text);
    }
    const Paths paths = CurrentPaths();
    const BuildPolicy policy = ChooseBuildPolicy(GameRunning(), AllowedCpus());
    std::vector<std::pair<std::string, std::string>> env{{"KARTFRAME_HOME", paths.home.string()},
                                                         {"KARTFRAME_PROGRESS", (paths.mods / id / "progress").string()}};
    if (!text.empty()) env.emplace_back("KARTFRAME_PROGRESS_TEXT", text);
    if (policy.threads > 0) env.emplace_back("KARTFRAME_THREADS", std::to_string(policy.threads));
    if (policy.jobs > 0) env.emplace_back("KARTFRAME_JOBS", std::to_string(policy.jobs));
    const int rc = RunProcess({"nice", "-n", "5", "bash", paths.setup.string(), "--profile", id}, paths.mods / id / "build.log", false,
                              env, [&policy] {
                                  const std::string line = ApplyBuildPolicy(policy);
                                  std::fprintf(stdout, "%s\n", line.c_str());
                                  std::fflush(stdout);
                              });
    if (rc != 0) throw BuildFailed("setup.sh --profile exited " + std::to_string(rc));
}

void CleanWork(const fs::path& mdir) {
    std::error_code ec;
    for (fs::directory_iterator it(mdir, ec), end; !ec && it != end; it.increment(ec)) {
        if (StartsWith(it->path().filename().string(), "work-")) RemoveAll(it->path());
    }
    RemoveAll(mdir / "sd.new");
}

std::string MakeWorkDir(const fs::path& mdir) {
    std::string tmpl = (mdir / "work-XXXXXX").string();
    if (!mkdtemp(tmpl.data())) throw fs::filesystem_error("could not make a folder", mdir, std::error_code(errno, std::generic_category()));
    return tmpl;
}

std::string ErrorText(const std::exception& e) {
    if (dynamic_cast<const ModError*>(&e)) return e.what();
    if (dynamic_cast<const BuildFailed*>(&e)) return "The build failed; the log is in the pack's folder.";
    if (dynamic_cast<const ZipError*>(&e)) return "That file is not a zip KartFrame can read.";
    if (const auto* fe = dynamic_cast<const fs::filesystem_error*>(&e)) {
        return "Could not finish: " + fe->code().message() + ".";
    }
    return std::string("Could not finish: ") + e.what() + ".";
}

} // namespace

// ---- jobs ----------------------------------------------------------------------------------------------

Json RunningJob(const std::string& id) { return RunningJobIn(ModDir(id)); }

Json RunningJobIn(const fs::path& dir) {
    const Json job = ReadJson(dir / "job.json");
    if (!job["pid"].IsNumber()) return {};
    const long pid = static_cast<long>(job["pid"].AsInt());
    if (pid <= 0) return {};
    const uint64_t start = ProcStart(pid);
    if (start == 0) return {};
    if (job["start"].IsNumber() && static_cast<uint64_t>(job["start"].AsInt()) != start) return {}; // the pid was reused
    return job;
}

BuildPolicy ChooseBuildPolicy(bool gameRunning, const std::vector<int>& allowed) {
    BuildPolicy policy;
    policy.gameRunning = gameRunning;
    if (!gameRunning) return policy;
    constexpr int kGameCore = 7;
    for (int c : allowed)
        if (c != kGameCore) policy.cpus.push_back(c);
    if (policy.cpus.empty() || policy.cpus.size() == allowed.size()) policy.cpus.clear(); // nothing to leave out
    policy.threads = 2;
    policy.jobs = 1;
    return policy;
}

bool GameRunning() {
    const std::string forced = Env("KARTFRAME_MODS_GAME_RUNNING");
    if (!forced.empty()) return forced != "0";
    DIR* proc = opendir("/proc");
    if (!proc) return false;
    bool running = false;
    while (dirent* e = readdir(proc)) {
        if (!std::isdigit(static_cast<unsigned char>(e->d_name[0]))) continue;
        std::ifstream comm(std::string("/proc/") + e->d_name + "/comm");
        std::string name;
        if (std::getline(comm, name) && name == "kartframe") {
            running = true;
            break;
        }
    }
    closedir(proc);
    return running;
}

std::string ApplyBuildPolicy(const BuildPolicy& policy) {
    if (!policy.gameRunning) return "[mods] the game is not running: the build's priority, CPUs and parallelism as setup.sh chooses";
    std::string line = "[mods] the game is running: the build at ";
    sched_param param{};
    param.sched_priority = 0;
    if (sched_setscheduler(0, SCHED_IDLE, &param) == 0) {
        line += "idle priority (SCHED_IDLE)";
    } else {
        const int err = errno;
        setpriority(PRIO_PROCESS, 0, 19);
        line += std::string("nice 19 (SCHED_IDLE refused: ") + std::strerror(err) + ")";
    }
    if (!policy.cpus.empty()) {
        cpu_set_t set;
        CPU_ZERO(&set);
        for (int c : policy.cpus) CPU_SET(c, &set);
        line += sched_setaffinity(0, sizeof(set), &set) == 0 ? ", CPUs " + CpuList(policy.cpus)
                                                             : ", CPUs unchanged (" + std::string(std::strerror(errno)) + ")";
    } else {
        line += ", CPUs unchanged";
    }
    line += ", " + std::to_string(policy.threads) + " translator threads, " + std::to_string(policy.jobs) + " compile job";
    return line;
}

int RunJob(const std::string& action, const std::string& id, const std::string& editionArg, const std::string& sourceFile) {
    const fs::path mdir = ModDir(id);
    Json state = ReadJson(mdir / "state.json", Json::Object());
    if (!state.IsObject()) state = Json::Object();
    int rc = 0;
    try {
        if (action == "remove") {
            Remove(id);
        } else if (action == "rebuild") {
            // The installed pack, as it is, built for the installed kit (after an app update): no catalogue, no
            // download. setup.sh keeps the translated code when it can, so this is usually only the link.
            if (!IsFile(mdir / "profile.yml") || !IsDir(mdir / "sd") || !state.IsObject() || !state.Truthy()) {
                throw ModError("That pack is not installed.");
            }
            Build(id, kRebuildText);
            const fs::path built = IsFile(mdir / "bin.next" / "kartframe.build.txt") ? mdir / "bin.next" : mdir / "bin";
            state.Set("build", IsFile(built / "kartframe.build.txt") ? ReadFile(built / "kartframe.build.txt") : std::string());
            WriteAtomic(mdir / "state.json", state.Dump(1));
            Progress(id, 100, "done", "Ready");
        } else {
            const Catalog packs = LoadCatalog();
            const Pack* pack = FindPack(packs, id);
            if (!pack) throw ModError("This pack is not in the catalogue.");
            std::string editionId = !editionArg.empty() ? editionArg : state.Str("edition", pack->editions[0].id);
            const Edition* edition = pack->FindEdition(editionId);
            if (!edition) throw ModError("This edition is not in the catalogue.");
            const bool changedEdition = state["edition"].IsString() && state.Str("edition") != editionId;
            const fs::path sd = mdir / "sd";
            fs::create_directories(mdir);
            const fs::path work = MakeWorkDir(mdir);
            const auto cleanup = [&] {
                RemoveAll(work);
                RemoveAll(mdir / "sd.new");
            };
            try {
                const std::string oldPul = state.Str("code_pul_sha256");
                std::string version = ValueText(state["version"]);
                const bool feed = edition->InstallType() == "retro_rewind_feed";
                // Only a download the catalogue can fetch is replaced; a pack from my own file stays.
                const bool newer = action == "update" && !feed && edition->InstallType() != "link" && !edition->version.empty() &&
                                   edition->version != version;
                if (changedEdition || action == "add" || !IsDir(sd) || newer) {
                    // A new tree, swapped in once it is complete; the build tree stays for reuse.
                    const fs::path staging = mdir / "sd.new";
                    RemoveAll(staging);
                    fs::create_directory(staging);
                    if (action == "add") {
                        const fs::path src = sourceFile;
                        if (IsDir(src)) {
                            Progress(id, 5, "copy", "Copying the pack");
                            CopyFolder(src, staging);
                        } else if (IsZipFile(src)) {
                            UnpackArchive(id, *edition, src, staging);
                        } else {
                            GetDiscImage(id, *edition, src, staging, work);
                        }
                        version = !edition->version.empty() ? edition->version : "local";
                        if (feed) { // Retro Rewind's files say their own version; the feed updates from there
                            std::string root = StripSlashes(edition->layout.Str("root", "."));
                            if (root.empty()) root = ".";
                            const fs::path vfile = staging / root / "version.txt";
                            const std::string found = IsFile(vfile) ? Strip(ReadFile(vfile)) : std::string();
                            version = IsVersion(found) ? found : std::string();
                        }
                    } else if (feed) {
                        version = GetRetroRewind(id, *edition, staging, work, {});
                    } else {
                        GetArchive(id, *edition, staging, work);
                        version = edition->version;
                    }
                    Verify(id, *edition, staging);
                    RemoveAll(sd);
                    fs::rename(staging, sd);
                } else if (feed) {
                    version = GetRetroRewind(id, *edition, sd, work, version);
                }
                const CodeInfo code = Verify(id, *edition, sd);
                LinkSaves(id, sd);
                WriteDescriptor(*pack, *edition, version);
                std::string codePul = edition->layout.Str("code_pul");
                while (!codePul.empty() && codePul.front() == '/') codePul.erase(0, 1);
                const std::string newPul = Sha256Of(sd / codePul);
                const fs::path binary = mdir / "bin" / "kartframe";
                // A build is needed for new code, a changed descriptor or another kit (an app update); Purple
                // and Purple Lite share their Code.pul, so a switch between them is files only.
                const std::string kit = KitFingerprint();
                const bool staleKit = !kit.empty() && !BuiltFor(mdir, kit);
                if (newPul != oldPul || !IsFile(binary) || staleKit || Sha256Of(mdir / "profile.yml") != state.Str("descriptor_sha256")) {
                    Build(id);
                } else {
                    Progress(id, 100, "done", "Ready (no new code)");
                }
                // A pack from my own file has no release: Update is not offered for it.
                const bool noRelease = action == "add" || (action == "update" && !state["release"].Truthy());
                Json next = Json::Object();
                next.Set("id", id);
                next.Set("name", pack->name);
                next.Set("edition", editionId);
                next.Set("version", version.empty() ? Json() : Json(version));
                next.Set("release", noRelease || edition->release.empty() ? Json() : Json(edition->release));
                next.Set("code_pul_sha256", newPul);
                next.Set("code_size", static_cast<int64_t>(code.code));
                next.Set("kamek", code.kamek);
                next.Set("descriptor_sha256", Sha256Of(mdir / "profile.yml"));
                next.Set("build", IsFile(mdir / "bin" / "kartframe.build.txt") ? ReadFile(mdir / "bin" / "kartframe.build.txt") : std::string());
                next.Set("installed", static_cast<int64_t>(std::time(nullptr)));
                WriteAtomic(mdir / "state.json", next.Dump(1));
                Progress(id, 100, "done", "Ready");
            } catch (...) {
                cleanup();
                throw;
            }
            cleanup();
        }
    } catch (const std::exception& e) {
        const std::string text = ErrorText(e);
        std::cerr << "job " << action << " " << id << ": " << e.what() << std::endl;
        try {
            WriteAtomic(mdir / "error", text + "\n");
        } catch (const std::exception&) {
        }
        try {
            Progress(id, 0, "failed", text);
        } catch (const std::exception&) {
        }
        rc = 1;
    }
    RemoveFile(mdir / "job.json");
    try {
        WriteStatus();
    } catch (const std::exception&) {
    }
    return rc;
}

int StartJob(const std::string& action, const std::string& id, const std::string& edition, const std::string& file) {
    if (!RunningJob(id).IsNull()) throw AlreadyRunning("A job for this pack is already running.");
    const fs::path mdir = ModDir(id);
    try {
        fs::create_directories(mdir);
        RemoveFile(mdir / "error");
        CleanWork(mdir); // what a cancelled or killed job left (a 5 GB .part is likely)
        Progress(id, 0, "start", "Starting");
    } catch (const fs::filesystem_error& e) {
        throw ModError("Could not start: " + e.code().message() + ".");
    }
    // The status before the job may write its own, so the job's last word is the one that stays.
    return StartDetached(mdir, action, [&] { return RunJob(action, id, edition, file); }, [] { WriteStatus(); });
}

int StartDetached(const fs::path& mdir, const std::string& action, const std::function<int()>& run,
                  const std::function<void()>& started) {
    int go[2];
    if (pipe2(go, O_CLOEXEC) != 0) throw ModError("Could not start the job.");
    std::fflush(nullptr);
    const pid_t pid = fork();
    if (pid < 0) {
        close(go[0]);
        close(go[1]);
        throw ModError("Could not start the job.");
    }
    if (pid == 0) {
        // The job: its own session (closing the game or the menu does not stop it; Cancel stops its group),
        // nothing of the game's open, its output in job.log. It waits until job.json names it.
        close(go[1]);
        setsid();
        char byte = 0;
        ssize_t got;
        while ((got = read(go[0], &byte, 1)) < 0 && errno == EINTR) {
        }
        if (got != 1 || byte != 'g') _exit(1);
        const int in = open("/dev/null", O_RDONLY);
        const int log = open((mdir / "job.log").c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (in >= 0) dup2(in, 0);
        if (log >= 0) {
            dup2(log, 1);
            dup2(log, 2);
        }
        closefrom(3);
        int rc = 1;
        try {
            rc = run();
        } catch (...) {
        }
        std::fflush(nullptr);
        _exit(rc);
    }
    close(go[0]);
    try {
        Json job = Json::Object();
        job.Set("pid", static_cast<int64_t>(pid));
        job.Set("action", action);
        job.Set("started", static_cast<int64_t>(std::time(nullptr)));
        job.Set("start", static_cast<int64_t>(ProcStart(pid)));
        WriteAtomic(mdir / "job.json", job.Dump());
        if (started) started();
    } catch (const std::exception&) {
        close(go[1]);
        kill(pid, SIGKILL);
        RemoveFile(mdir / "job.json");
        throw ModError("Could not start the job.");
    }
    const char byte = 'g';
    const bool sent = write(go[1], &byte, 1) == 1;
    close(go[1]);
    if (!sent) {
        kill(pid, SIGKILL);
        RemoveFile(mdir / "job.json");
        throw ModError("Could not start the job.");
    }
    return static_cast<int>(pid);
}

void UnpackArchive(const std::string& id, const Edition& edition, const fs::path& archive, const fs::path& sd) {
    Progress(id, 32, "unpack", "Unpacking");
    std::set<std::string> keepTop;
    for (const Json& k : edition.layout["keep"].Items()) {
        if (k.IsString()) keepTop.insert(k.AsString());
    }
    const auto keep = [&keepTop](const std::string& rel) -> std::optional<std::string> {
        const std::string top = rel.substr(0, rel.find('/'));
        std::string lower = top;
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return std::tolower(c); });
        if (lower == "apps") return std::nullopt;
        if (!keepTop.empty() && !keepTop.count(top)) return std::nullopt;
        return rel;
    };
    if (ExtractZip(archive, sd, keep, UnpackProgress(id, 32, 35)) == 0) throw ModError("The file has none of the pack's folders.");
}

int Remove(const std::string& id) {
    const fs::path mdir = ModDir(id);
    if (!ValidId(id) || !IsDir(mdir)) return 0;
    if (Selected() == id) Select("base");
    // The save folder is a link to mod-saves/<id>: remove_all removes the link, never its target.
    fs::remove_all(mdir);
    return 0;
}

void Cancel(const std::string& id) {
    const Json job = RunningJob(id);
    if (!job.IsNull()) {
        const pid_t pid = static_cast<pid_t>(job["pid"].AsInt());
        const uint64_t start = ProcStart(pid);
        // job.json first, so the page never sees a job.json without its process (that reads as a crash).
        Progress(id, 0, "cancelled", "Cancelled");
        RemoveFile(ModDir(id) / "job.json");
        kill(-pid, SIGTERM);
        for (int i = 0; i < 50 && ProcStart(pid) == start; ++i) usleep(100 * 1000);
        if (ProcStart(pid) == start) kill(-pid, SIGKILL);
        CleanWork(ModDir(id));
    }
    WriteStatus();
}

// ---- what starts ---------------------------------------------------------------------------------------

std::string Selected() {
    const Paths paths = CurrentPaths();
    std::ifstream in(paths.mods / "selected");
    if (!in) return "base";
    std::string value;
    std::getline(in, value);
    value = Strip(value);
    return value == "base" || (ValidId(value) && IsFile(paths.mods / value / "bin" / "kartframe")) ? value : "base";
}

void Select(const std::string& id) {
    const Paths paths = CurrentPaths();
    if (id != "base" && !IsFile(paths.mods / id / "bin" / "kartframe")) throw ModError("That pack is not installed.");
    WriteAtomic(paths.mods / "selected", id + "\n");
}

bool StaleBuild(const std::string& id) {
    if (!ValidId(id)) return false;
    const std::string kit = KitFingerprint();
    return !kit.empty() && IsFile(ModDir(id) / "bin" / "kartframe") && !BuiltFor(ModDir(id), kit);
}

Json Status(bool live) {
    const Paths paths = CurrentPaths();
    const Catalog packs = LoadCatalog(live);
    std::vector<std::string> ids;
    for (const auto& p : packs) ids.push_back(p.id);
    std::vector<std::string> extra;
    std::error_code ec;
    for (fs::directory_iterator it(paths.mods, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = it->path().filename().string();
        if (IsDir(it->path()) && ValidId(name) && !FindPack(packs, name)) extra.push_back(name);
    }
    std::sort(extra.begin(), extra.end());
    ids.insert(ids.end(), extra.begin(), extra.end());
    Json out = Json::Object();
    out.Set("selected", Selected());
    Json list = Json::Array();
    for (const auto& id : ids) {
        const fs::path mdir = paths.mods / id;
        const Json state = ReadJson(mdir / "state.json", Json::Object());
        const std::string progLine = Exists(mdir / "progress") ? ReadFile(mdir / "progress") : std::string();
        std::string percentText, stage, text;
        {
            const size_t a = progLine.find(' ');
            percentText = progLine.substr(0, a);
            if (a != std::string::npos) {
                const size_t b = progLine.find(' ', a + 1);
                stage = progLine.substr(a + 1, b == std::string::npos ? std::string::npos : b - a - 1);
                if (b != std::string::npos) text = Strip(progLine.substr(b + 1));
            }
        }
        const bool job = !RunningJob(id).IsNull();
        const bool installed = IsFile(mdir / "bin" / "kartframe") && state.IsObject() && state.Truthy();
        std::string error = Exists(mdir / "error") ? Strip(ReadFile(mdir / "error")) : std::string();
        // A job.json whose process is gone without a word (killed, the power went): say so on the row.
        if (!job && error.empty() && Exists(mdir / "job.json")) error = "The last job stopped before it finished.";
        const Pack* pack = FindPack(packs, id);
        const Edition* ed = pack && state["edition"].IsString() ? pack->FindEdition(state.Str("edition")) : nullptr;
        const std::string release = ValueText(state["release"]);
        const bool update = installed && ed && !release.empty() && !ed->release.empty() && ed->InstallType() != "link" &&
                            ed->release != release;
        Json p = Json::Object();
        p.Set("id", id);
        p.Set("name", pack ? pack->name : state.Str("name", id));
        p.Set("state", job ? "working" : (!error.empty() ? "failed" : (installed ? "installed" : "none")));
        p.Set("edition", state["edition"]);
        p.Set("version", state["version"]);
        p.Set("update", update);
        p.Set("stale", installed && StaleBuild(id));
        Json prog = Json::Object();
        const bool digits = !percentText.empty() && std::all_of(percentText.begin(), percentText.end(), [](unsigned char c) { return std::isdigit(c); });
        prog.Set("percent", digits ? static_cast<int64_t>(std::strtol(percentText.c_str(), nullptr, 10)) : 0);
        prog.Set("stage", stage);
        prog.Set("text", text);
        p.Set("progress", prog);
        p.Set("error", error);
        Json eds = Json::Array();
        bool direct = false;
        if (pack) {
            for (const auto& e : pack->editions) {
                Json je = Json::Object();
                je.Set("id", e.id);
                je.Set("name", e.name);
                je.Set("tooltip", e.tooltip);
                je.Set("size", e.size ? Json(e.size) : Json());
                je.Set("format", e.format);
                je.Set("version", e.version.empty() ? Json() : Json(e.version));
                je.Set("direct", e.InstallType() != "link");
                direct |= e.InstallType() != "link";
                eds.Push(std::move(je));
            }
        }
        p.Set("editions", std::move(eds));
        p.Set("direct", direct);
        p.Set("link", pack ? pack->link : std::string());
        p.Set("link_label", pack ? pack->linkLabel : std::string());
        list.Push(std::move(p));
    }
    out.Set("packs", std::move(list));
    return out;
}

namespace {
std::string TomlStr(const Json& v) { return JsonQuote(v.IsNull() ? std::string() : (v.IsString() ? v.AsString() : v.Dump())); }

void WriteStatusOf(const Json& data) {
    // mods/status.toml, the Mods page's view (the game reads it when it changes): written at each start of
    // the app, when a job starts and when it ends. Progress lives in mods/<id>/progress.
    std::string text = "# Written by kartframe-mods; the game's Mods page reads it.\n";
    text += "selected = " + TomlStr(data["selected"]) + "\n\n";
    for (const Json& p : data["packs"].Items()) {
        text += "[[pack]]\n";
        for (const char* k : {"id", "name", "state", "edition", "version", "error", "link", "link_label"}) {
            text += std::string(k) + " = " + TomlStr(p[k]) + "\n";
        }
        text += std::string("update = ") + (p["update"].Truthy() ? "true" : "false") + "\n";
        text += std::string("stale = ") + (p["stale"].Truthy() ? "true" : "false") + "\n\n";
        for (const Json& e : p["editions"].Items()) {
            text += "[[pack.editions]]\n";
            for (const char* k : {"id", "name", "tooltip", "format", "version"}) text += std::string(k) + " = " + TomlStr(e[k]) + "\n";
            text += "size = " + std::to_string(e["size"].IsNumber() ? e["size"].AsInt() : 0) + "\n";
            text += std::string("direct = ") + (e["direct"].Truthy() ? "true" : "false") + "\n\n";
        }
    }
    // Python's "\n".join: no newline after the last blank line.
    if (EndsWith(text, "\n\n")) text.pop_back();
    WriteAtomic(CurrentPaths().mods / "status.toml", text);
}
} // namespace

void WriteStatus() { WriteStatusOf(Status(false)); }

void RecordError(const std::string& id, const std::string& text) {
    if (!ValidId(id)) return;
    // Each on its own: a progress file that cannot be written must not keep the error off the row.
    try {
        WriteAtomic(ModDir(id) / "error", text + "\n");
    } catch (const std::exception&) {
    }
    try {
        Progress(id, 0, "failed", text);
    } catch (const std::exception&) {
    }
    try {
        WriteStatus();
    } catch (const std::exception&) {
    }
}

// ---- the command line ----------------------------------------------------------------------------------

int Main(int argc, char** argv) {
    std::vector<std::string> args(argv + 1, argv + argc);
    const auto usage = [] {
        std::cerr << "usage: kartframe-mods catalog | status [--write] | install <id> [--edition E] | update <id> [--edition E]\n"
                     "       | add <id> <file> [--edition E] | rebuild <id> | remove <id> | select <id|base> | cancel <id>\n"
                     "       | job <action> <id> [--edition E] [--file F] | app-update ... (app_update.h)\n";
        return 2;
    };
    if (args.empty()) return usage();
    if (args[0] == "app-update") return update::Main(std::vector<std::string>(args.begin() + 1, args.end()));
    const std::string cmd = args[0];
    std::vector<std::string> pos;
    std::string edition, file;
    bool write = false;
    for (size_t i = 1; i < args.size(); ++i) {
        if (args[i] == "--edition" && i + 1 < args.size()) {
            edition = args[++i];
        } else if (args[i] == "--file" && i + 1 < args.size()) {
            file = args[++i];
        } else if (args[i] == "--write") {
            write = true;
        } else if (StartsWith(args[i], "--")) {
            return usage();
        } else {
            pos.push_back(args[i]);
        }
    }
    const auto need = [&](size_t n) { return pos.size() == n; };
    const std::string id = cmd == "job" ? (pos.size() > 1 ? pos[1] : "") : (pos.empty() ? "" : pos[0]);
    if (!id.empty() && id != "base" && !ValidId(id)) {
        std::cerr << "not a pack id" << std::endl;
        return 2;
    }
    if (!edition.empty() && !ValidId(edition)) {
        std::cerr << "not an edition id" << std::endl;
        return 2;
    }
    try {
        if (cmd == "catalog" && need(0)) {
            std::cout << CatalogJson(LoadCatalog()).Dump(1) << std::endl;
        } else if (cmd == "status" && need(0)) {
            if (write) {
                LoadCatalog(); // this run's one live fetch, cached for the status below
                WriteStatusOf(Status(true));
            } else {
                std::cout << Status(false).Dump(1) << std::endl;
            }
        } else if ((cmd == "install" || cmd == "update" || cmd == "rebuild") && need(1)) {
            try {
                StartJob(cmd, id, edition, {});
            } catch (const ModError& e) {
                RecordError(id, e.what());
                std::cerr << e.what() << std::endl;
                return 1;
            }
        } else if (cmd == "add" && need(2)) {
            std::error_code ec;
            const fs::path src = fs::absolute(pos[1], ec);
            if (ec || !Exists(src)) {
                RecordError(id, "That file does not exist.");
                std::cerr << "That file does not exist." << std::endl;
                return 1;
            }
            try {
                StartJob("add", id, edition, fs::weakly_canonical(src).string());
            } catch (const ModError& e) {
                RecordError(id, e.what());
                std::cerr << e.what() << std::endl;
                return 1;
            }
        } else if (cmd == "remove" && need(1)) {
            if (!RunningJob(id).IsNull()) throw AlreadyRunning("A job for this pack is running; cancel it first.");
            Remove(id);
            WriteStatus();
        } else if (cmd == "select" && need(1)) {
            try {
                Select(id);
            } catch (const ModError& e) {
                RecordError(id, e.what());
                std::cerr << e.what() << std::endl;
                return 1;
            }
            WriteStatus();
        } else if (cmd == "cancel" && need(1)) {
            Cancel(id);
        } else if (cmd == "job" && need(2)) {
            return RunJob(pos[0], id, edition, file);
        } else {
            return usage();
        }
    } catch (const AlreadyRunning& e) {
        std::cerr << e.what() << std::endl;
        return 3;
    } catch (const std::exception& e) {
        // Exit 1 means the reason is on the pack's row (a remove or cancel that failed, say).
        const bool known = dynamic_cast<const ModError*>(&e) != nullptr;
        if (cmd != "status" && cmd != "catalog" && id != "base") RecordError(id, known ? e.what() : "Could not finish: " + std::string(e.what()) + ".");
        std::cerr << e.what() << std::endl;
        return 1;
    }
    return 0;
}

} // namespace kf::modstool
