#include "app_update.h"

#include "mods_net.h"
#include "mods_tar.h"
#include "mods_tool.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iostream>
#include <sstream>

#include <fcntl.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/statvfs.h>
#include <unistd.h>

namespace kf::modstool::update {
namespace {

std::string Env(const char* name) {
    const char* v = std::getenv(name);
    return v ? std::string(v) : std::string();
}

std::string Trim(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    size_t i = 0;
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    return s.substr(i);
}

bool AllDigits(const std::string& s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
}

bool IsHex64(const std::string& s) {
    return s.size() == 64 && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isxdigit(c) != 0; });
}

std::string LowerHex(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

// Only what release.sh names its files with: letters, digits, '.', '-', '_' (no folders, no "..").
bool SafeAssetName(const std::string& name) {
    if (name.empty() || name.size() > 160 || name.find("..") != std::string::npos) return false;
    return std::all_of(name.begin(), name.end(), [](unsigned char c) { return std::isalnum(c) || c == '.' || c == '-' || c == '_'; });
}

std::optional<Asset> AssetOf(const Json& a) {
    if (!a.IsObject() || !a["name"].IsString() || !a["browser_download_url"].IsString()) return std::nullopt;
    Asset out;
    out.name = a.Str("name");
    out.url = a.Str("browser_download_url");
    // Only this repository's release downloads on github.com (Boto VR builds the same address from the tag), or
    // the tests' loopback server; the redirects after it are checked by mods_net.
    const std::string own = std::string("https://github.com/") + kRepo + "/releases/download/";
    const std::string test = Env("KARTFRAME_MODS_TEST_ORIGIN");
    const bool ours = out.url.rfind(own, 0) == 0 || (!test.empty() && out.url.rfind(test + "/", 0) == 0);
    if (!SafeAssetName(out.name) || !ours || !UrlAllowed(out.url)) return std::nullopt;
    if (a["size"].IsNumber() && a["size"].AsInt() > 0) out.size = static_cast<uint64_t>(a["size"].AsInt());
    const std::string digest = a.Str("digest");
    if (digest.rfind("sha256:", 0) == 0 && IsHex64(digest.substr(7))) out.digest = LowerHex(digest.substr(7));
    return out;
}

Json AssetJson(const Asset& a) {
    Json j = Json::Object();
    j.Set("name", a.name);
    j.Set("url", a.url);
    j.Set("size", static_cast<int64_t>(a.size));
    j.Set("digest", a.digest);
    return j;
}

Asset AssetFromState(const Json& j) {
    Asset a;
    a.name = j.Str("name");
    a.url = j.Str("url");
    a.size = j["size"].IsNumber() ? static_cast<uint64_t>(std::max<int64_t>(j["size"].AsInt(), 0)) : 0;
    a.digest = j.Str("digest");
    return a;
}

int64_t Now() {
    const std::string forced = Env("KARTFRAME_UPDATE_NOW");
    return AllDigits(forced) ? std::strtoll(forced.c_str(), nullptr, 10) : static_cast<int64_t>(std::time(nullptr));
}

Json ReadState(const Paths& p) {
    Json state;
    if (!Json::Parse(ReadFile(p.dir / "state.json"), state) || !state.IsObject()) return Json::Object();
    return state;
}

std::optional<Release> ReleaseFromState(const Json& state) {
    const Json& r = state["latest"];
    if (!r.IsObject()) return std::nullopt;
    Release out;
    out.tag = r.Str("tag");
    out.version = r.Str("version");
    out.page = r.Str("page");
    out.package = AssetFromState(r["package"]);
    out.checksum = AssetFromState(r["checksum"]);
    if (out.version.empty() || out.package.name.empty()) return std::nullopt;
    return out;
}

uint64_t FreeBytes(const fs::path& dir) {
    struct statvfs st {};
    if (statvfs(dir.c_str(), &st) != 0) return UINT64_MAX; // unknown: the write itself says when it is full
    return static_cast<uint64_t>(st.f_bavail) * st.f_frsize;
}

std::string GbText(uint64_t bytes) {
    char buf[32];
    if (bytes >= 1000ull * 1000 * 1000) {
        std::snprintf(buf, sizeof(buf), "%.1f GB", static_cast<double>(bytes) / 1e9);
    } else {
        std::snprintf(buf, sizeof(buf), "%.0f MB", std::max(1.0, static_cast<double>(bytes) / 1e6));
    }
    return buf;
}

void NeedSpace(const fs::path& dir, uint64_t needed) {
    const uint64_t free = FreeBytes(dir);
    if (free < needed) throw ModError("Not enough free space: the update needs " + GbText(needed - free) + " more.");
}

void Progress(const Paths& p, int percent, const std::string& stage, const std::string& text) {
    static std::string last;
    if (stage != last) std::cerr << "app-update: " << stage << " (" << percent << "%) " << text << std::endl; // job.log
    last = stage;
    WriteAtomic(p.dir / "progress", std::to_string(percent) + " " + stage + " " + text + "\n");
}

void RemoveAll(const fs::path& path) {
    std::error_code ec;
    fs::remove_all(path, ec);
}

void RemoveFile(const fs::path& path) {
    std::error_code ec;
    fs::remove(path, ec);
}

bool Exists(const fs::path& path) {
    std::error_code ec;
    return fs::exists(fs::symlink_status(path, ec));
}

// The gzip trailer's ISIZE: the unpacked size mod 2^32 (little-endian, the last 4 bytes).
uint32_t GzipIsize(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    in.seekg(-4, std::ios::end);
    unsigned char b[4] = {};
    in.read(reinterpret_cast<char*>(b), 4);
    if (!in) return 0;
    return static_cast<uint32_t>(b[0]) | (static_cast<uint32_t>(b[1]) << 8) | (static_cast<uint32_t>(b[2]) << 16) |
           (static_cast<uint32_t>(b[3]) << 24);
}

std::string SelfExe() {
    std::error_code ec;
    const fs::path exe = fs::read_symlink("/proc/self/exe", ec);
    return ec ? std::string() : exe.string();
}

// The program folder back from update/app-before (the snapshot taken before install.sh ran). False when there
// is none or a rename failed.
bool RollBack(const Paths& p) {
    const fs::path before = p.dir / "app-before", failed = p.dir / "app-failed";
    if (!Exists(before / "kartframe.sh")) return false;
    RemoveAll(failed);
    std::error_code e1, e2;
    fs::rename(p.app, failed, e1);
    if (e1) return false;
    fs::rename(before, p.app, e2);
    if (e2) {
        fs::rename(failed, p.app, e1);
        return false;
    }
    RemoveAll(failed);
    return true;
}

struct Failed : ModError {
    Failed(Failure why, const std::string& text) : ModError(text), why(why) {}
    Failure why;
};

constexpr const char* kRefreshText = "Updating the game for this version";

} // namespace

// ---- versions ---------------------------------------------------------------------------------------------

std::optional<Version> ParseVersion(const std::string& input) {
    std::string text = Trim(input);
    if (text.empty() || text.size() > 64) return std::nullopt;
    if (text[0] == 'v' || text[0] == 'V') text.erase(0, 1);
    const size_t plus = text.find('+');
    if (plus != std::string::npos) text.erase(plus);
    Version v;
    const size_t dash = text.find('-');
    if (dash != std::string::npos) {
        v.pre = text.substr(dash + 1);
        text.erase(dash);
        if (v.pre.empty() || !std::all_of(v.pre.begin(), v.pre.end(), [](unsigned char c) { return std::isalnum(c) || c == '.' || c == '-'; }))
            return std::nullopt;
    }
    long* parts[3] = {&v.major, &v.minor, &v.patch};
    size_t start = 0;
    for (int i = 0; i < 3; ++i) {
        const size_t dot = text.find('.', start);
        if ((i < 2) == (dot == std::string::npos)) return std::nullopt;
        const std::string part = text.substr(start, i < 2 ? dot - start : std::string::npos);
        if (!AllDigits(part) || part.size() > 9 || (part.size() > 1 && part[0] == '0')) return std::nullopt;
        *parts[i] = std::strtol(part.c_str(), nullptr, 10);
        start = dot + 1;
    }
    return v;
}

int Compare(const Version& a, const Version& b) {
    if (a.major != b.major) return a.major < b.major ? -1 : 1;
    if (a.minor != b.minor) return a.minor < b.minor ? -1 : 1;
    if (a.patch != b.patch) return a.patch < b.patch ? -1 : 1;
    if (a.pre == b.pre) return 0;
    if (a.pre.empty()) return 1; // 1.2.0 > 1.2.0-beta.1
    if (b.pre.empty()) return -1;
    // Dot-separated identifiers: numbers by value and below words, words by ASCII, a shorter list first.
    size_t i = 0, j = 0;
    while (i <= a.pre.size() && j <= b.pre.size()) {
        const size_t ie = std::min(a.pre.find('.', i), a.pre.size()), je = std::min(b.pre.find('.', j), b.pre.size());
        const std::string x = a.pre.substr(i, ie - i), y = b.pre.substr(j, je - j);
        if (x != y) {
            const bool xn = AllDigits(x), yn = AllDigits(y);
            if (xn && yn) return x.size() != y.size() ? (x.size() < y.size() ? -1 : 1) : (x < y ? -1 : 1);
            if (xn != yn) return xn ? -1 : 1;
            return x < y ? -1 : 1;
        }
        i = ie + 1;
        j = je + 1;
        const bool aEnd = i > a.pre.size(), bEnd = j > b.pre.size();
        if (aEnd || bEnd) return aEnd == bEnd ? 0 : (aEnd ? -1 : 1);
    }
    return 0;
}

bool IsNewer(const std::string& latest, const std::string& installed) {
    const auto next = ParseVersion(latest), now = ParseVersion(installed);
    return next && now && next->pre.empty() && Compare(*next, *now) > 0;
}

// ---- the release ------------------------------------------------------------------------------------------

std::string AssetName(const std::string& version) { return "kartframe-" + version + "-linux-arm64.tar.gz"; }

std::optional<Release> ParseRelease(const std::string& json, std::string* why) {
    const auto no = [why](const std::string& text) -> std::optional<Release> {
        if (why) *why = text;
        return std::nullopt;
    };
    Json doc;
    if (!Json::Parse(json, doc) || !doc.IsObject()) return no("the answer is not JSON");
    // A reply without both flags is not trusted (Boto VR's rule): only a published, final release.
    if (!doc["draft"].IsBool() || !doc["prerelease"].IsBool()) return no("the answer has no draft or prerelease flag");
    if (doc["draft"].AsBool() || doc["prerelease"].AsBool()) return no("a draft or pre-release");
    Release out;
    out.tag = doc.Str("tag_name");
    const auto v = ParseVersion(out.tag);
    if (!v || !v->pre.empty()) return no("the tag " + out.tag + " is not a version X.Y.Z");
    out.version = std::to_string(v->major) + "." + std::to_string(v->minor) + "." + std::to_string(v->patch);
    const std::string page = doc.Str("html_url");
    if (UrlAllowed(page)) out.page = page;
    const std::string name = AssetName(out.version);
    for (const Json& a : doc["assets"].Items()) {
        const auto asset = AssetOf(a);
        if (!asset) continue;
        if (asset->name == name) out.package = *asset;
        if (asset->name == name + ".sha256") out.checksum = *asset;
    }
    if (out.package.name.empty()) return no("the release has no " + name);
    return out;
}

std::string Sha256For(const std::string& text, const std::string& asset) {
    std::istringstream in(text);
    std::string line, lone;
    int lines = 0;
    while (std::getline(in, line)) {
        line = Trim(line);
        if (line.empty()) continue;
        ++lines;
        const size_t space = line.find_first_of(" \t");
        const std::string hash = line.substr(0, space);
        if (!IsHex64(hash)) continue;
        if (space == std::string::npos) {
            lone = LowerHex(hash);
            continue;
        }
        std::string name = Trim(line.substr(space));
        if (!name.empty() && name[0] == '*') name.erase(0, 1);
        if (name.rfind("./", 0) == 0) name.erase(0, 2);
        if (name == asset) return LowerHex(hash);
    }
    return lines == 1 ? lone : std::string();
}

std::string ExpectedSha256(const Release& release, const std::string& checksumText) {
    const std::string fromFile = checksumText.empty() ? std::string() : Sha256For(checksumText, release.package.name);
    const std::string& fromGitHub = release.package.digest;
    if (!fromFile.empty() && !fromGitHub.empty() && fromFile != fromGitHub) {
        throw ModError("The release's checksums do not agree.");
    }
    if (fromFile.empty() && fromGitHub.empty()) throw ModError("The release has no checksum for its download.");
    return fromFile.empty() ? fromGitHub : fromFile;
}

uint64_t UnpackedSize(uint64_t compressed, uint32_t isize) {
    uint64_t size = isize;
    while (size < compressed) size += 1ull << 32;
    return size;
}

uint64_t SpaceNeeded(uint64_t download, uint64_t unpacked) {
    if (unpacked == 0) unpacked = download * kUnpackFactor;
    return download + unpacked + kSpaceMargin;
}

// ---- the state machine ------------------------------------------------------------------------------------

const char* PhaseName(Phase phase) {
    switch (phase) {
    case Phase::Idle: return "idle";
    case Phase::Checking: return "checking";
    case Phase::Current: return "current";
    case Phase::Available: return "available";
    case Phase::Downloading: return "download";
    case Phase::Verifying: return "verify";
    case Phase::Unpacking: return "unpack";
    case Phase::Installing: return "install";
    case Phase::Refreshing: return "refresh";
    case Phase::Ready: return "ready";
    }
    return "idle";
}

int PercentFor(Phase phase, double fraction) {
    const double f = std::clamp(fraction, 0.0, 1.0);
    switch (phase) {
    case Phase::Downloading: return static_cast<int>(50 * f);
    case Phase::Verifying: return 51;
    case Phase::Unpacking: return 52 + static_cast<int>(8 * f);
    case Phase::Installing: return 60 + static_cast<int>(5 * f);
    case Phase::Refreshing: return kRefreshFrom + static_cast<int>((kRefreshTo - kRefreshFrom) * f);
    case Phase::Ready: return 100;
    default: return 0;
    }
}

bool Machine::BeginCheck() {
    if (phase_ != Phase::Idle && phase_ != Phase::Current && phase_ != Phase::Available) return false;
    phase_ = Phase::Checking;
    return true;
}

bool Machine::EndCheck(const std::optional<std::string>& newer) {
    if (phase_ != Phase::Checking) return false;
    failure_ = Failure::None;
    version_ = newer.value_or(std::string());
    phase_ = newer ? Phase::Available : Phase::Current;
    return true;
}

bool Machine::CheckFailed() {
    if (phase_ != Phase::Checking) return false;
    failure_ = Failure::NotChecked;
    phase_ = version_.empty() ? Phase::Idle : Phase::Available;
    return true;
}

namespace {
bool Step(Phase& phase, Phase from, Phase to) {
    if (phase != from) return false;
    phase = to;
    return true;
}
} // namespace

bool Machine::Start() {
    if (!Step(phase_, Phase::Available, Phase::Downloading)) return false;
    failure_ = Failure::None;
    return true;
}
bool Machine::Downloaded() { return Step(phase_, Phase::Downloading, Phase::Verifying); }
bool Machine::Verified() { return Step(phase_, Phase::Verifying, Phase::Unpacking); }
bool Machine::Unpacked() { return Step(phase_, Phase::Unpacking, Phase::Installing); }
bool Machine::Installed() { return Step(phase_, Phase::Installing, Phase::Refreshing); }
bool Machine::Refreshed() { return Step(phase_, Phase::Refreshing, Phase::Ready); }

bool Machine::Cancellable() const {
    return phase_ == Phase::Downloading || phase_ == Phase::Verifying || phase_ == Phase::Unpacking;
}

bool Machine::Fail(Failure why) {
    if (phase_ != Phase::Downloading && phase_ != Phase::Verifying && phase_ != Phase::Unpacking &&
        phase_ != Phase::Installing && phase_ != Phase::Refreshing)
        return false;
    phase_ = Phase::Available;
    failure_ = why;
    ++failures_;
    return true;
}

bool Machine::Cancel() {
    if (!Cancellable()) return false;
    phase_ = Phase::Available;
    return true;
}

// ---- the helper's commands ------------------------------------------------------------------------------

Paths CurrentPaths() {
    const modstool::Paths m = modstool::CurrentPaths();
    Paths p;
    p.home = m.home;
    p.dir = m.home / "update";
    p.app = m.app;
    return p;
}

std::string InstalledVersion(const fs::path& app) {
    std::ifstream in(app / "VERSION");
    std::string line;
    std::getline(in, line);
    line = Trim(line);
    return ParseVersion(line) ? line : std::string();
}

Json StatusJson() {
    const Paths p = CurrentPaths();
    const Json state = ReadState(p);
    const std::string installed = InstalledVersion(p.app);
    const auto release = ReleaseFromState(state);
    const bool newer = release && IsNewer(release->version, installed);
    Json out = Json::Object();
    out.Set("installed", installed);
    out.Set("available", !installed.empty() && access(p.app.c_str(), W_OK) == 0);
    out.Set("latest", newer ? release->version : std::string());
    out.Set("size", static_cast<int64_t>(newer ? release->package.size : 0));
    out.Set("page", newer ? release->page : std::string());
    out.Set("checked", state["checked"].IsNumber() ? state["checked"].AsInt() : 0);
    out.Set("check_error", state.Str("check_error"));
    const std::string error = Exists(p.dir / "error") ? Trim(ReadFile(p.dir / "error")) : std::string();
    out.Set("error", error);
    return out;
}

void WriteStatus() {
    const Paths p = CurrentPaths();
    const Json s = StatusJson();
    std::string text = "# Written by kartframe-mods app-update; the game's System tab reads it.\n";
    for (const char* k : {"installed", "latest", "page", "check_error", "error"}) text += std::string(k) + " = " + JsonQuote(s.Str(k)) + "\n";
    text += std::string("available = ") + (s["available"].Truthy() ? "true" : "false") + "\n";
    text += "size = " + std::to_string(s["size"].AsInt()) + "\n";
    text += "checked = " + std::to_string(s["checked"].AsInt()) + "\n";
    WriteAtomic(p.dir / "status.toml", text);
}

bool Check(bool ifDue) {
    const Paths p = CurrentPaths();
    if (InstalledVersion(p.app).empty()) { // a development install: never asks
        WriteStatus();
        return true;
    }
    Json state = ReadState(p);
    const int64_t now = Now();
    const int64_t checked = state["checked"].IsNumber() ? state["checked"].AsInt() : 0;
    if (ifDue && checked > 0 && now >= checked && now - checked < kCheckEverySeconds) {
        WriteStatus();
        return true;
    }
    std::string url = Env("KARTFRAME_UPDATE_API");
    if (url.empty()) url = std::string("https://api.github.com/repos/") + kRepo + "/releases/latest";
    bool ok = true;
    try {
        std::string body;
        try {
            body = FetchText(url, 20, {"Accept: application/vnd.github+json", "X-GitHub-Api-Version: 2022-11-28"});
        } catch (const HttpError& e) {
            if (e.code != 404) throw;
            body.clear(); // no release yet
        }
        std::string why;
        const auto release = body.empty() ? std::nullopt : ParseRelease(body, &why);
        if (!body.empty() && !release) std::cerr << "app-update: no update in GitHub's answer: " << why << std::endl;
        state.Set("checked", static_cast<int64_t>(now));
        state.Set("check_error", "");
        if (release) {
            Json r = Json::Object();
            r.Set("tag", release->tag);
            r.Set("version", release->version);
            r.Set("page", release->page);
            r.Set("package", AssetJson(release->package));
            r.Set("checksum", AssetJson(release->checksum));
            state.Set("latest", std::move(r));
        } else {
            state.Set("latest", Json());
        }
    } catch (const HttpError& e) {
        // Not recorded as a check: the next start asks again (Boto VR's rule). Only the reason is kept.
        ok = false;
        state.Set("check_error", e.rateLimited ? "GitHub's limit for update checks is reached; KartFrame asks again at the next start."
                                               : std::string("Could not check for updates: GitHub answered ") + std::to_string(e.code) + ".");
    } catch (const NoConnection&) {
        ok = false;
        state.Set("check_error", "Could not check for updates: no connection to GitHub.");
    } catch (const ModError& e) {
        ok = false;
        state.Set("check_error", std::string("Could not check for updates: ") + e.what());
    }
    WriteAtomic(p.dir / "state.json", state.Dump(1));
    WriteStatus();
    return ok;
}

void StartInstall() {
    const Paths p = CurrentPaths();
    if (!RunningJobIn(p.dir).IsNull()) throw ModError("An update is already running.");
    const std::string installed = InstalledVersion(p.app);
    if (installed.empty()) throw ModError("This copy of KartFrame does not update itself.");
    const auto release = ReleaseFromState(ReadState(p));
    if (!release || !IsNewer(release->version, installed)) throw ModError("There is no newer version to install.");
    try {
        fs::create_directories(p.dir);
        RemoveFile(p.dir / "error");
        Progress(p, 0, "start", "Starting");
    } catch (const fs::filesystem_error& e) {
        throw ModError("Could not start: " + e.code().message() + ".");
    }
    const std::string self = SelfExe();
    StartDetached(p.dir, "app-update", [self, p]() -> int {
        // In a scope of its own when systemd runs the session (Boto VR does the same), so Steam ending the game
        // does not end the install; the scope's job writes update/scoped first. Without one, here.
        if (!self.empty() && Env("KARTFRAME_UPDATE_NO_SCOPE").empty() && access("/usr/bin/systemd-run", X_OK) == 0) {
            RemoveFile(p.dir / "scoped");
            const std::string unit = "kartframe-update-" + std::to_string(getpid());
            const int rc = RunProcess({"/usr/bin/systemd-run", "--user", "--scope", "--quiet", "--collect", "--unit=" + unit, self,
                                       "app-update", "job", "--scoped"},
                                      {}, false, {{"KARTFRAME_UPDATE_UNIT", unit}});
            if (Exists(p.dir / "scoped")) {
                RemoveFile(p.dir / "scoped");
                return rc;
            }
            std::cerr << "app-update: systemd-run did not start the job (exit " << rc << "); running it here" << std::endl;
        }
        return RunInstall();
    }, [] { WriteStatus(); });
}

int RunInstall() {
    const Paths p = CurrentPaths();
    const std::string installed = InstalledVersion(p.app);
    const fs::path download = p.dir / "download", stage = p.dir / "stage", before = p.dir / "app-before";
    // One install job at a time, whatever job.json says (a job whose starter was killed still runs).
    std::error_code dirError;
    fs::create_directories(p.dir, dirError);
    const int lock = open((p.dir / "job.lock").c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (lock < 0 || flock(lock, LOCK_EX | LOCK_NB) != 0) {
        std::cerr << "app-update: another update job is running" << std::endl;
        return 3;
    }
    bool installRan = false; // install.sh started: a failure from here on puts the snapshot back
    Machine m;
    m.BeginCheck();
    const auto release = ReleaseFromState(ReadState(p));
    m.EndCheck(release && IsNewer(release->version, installed) ? std::optional<std::string>(release->version) : std::nullopt);
    try {
        if (installed.empty()) throw Failed(Failure::NotInstalled, "This copy of KartFrame does not update itself.");
        if (!m.Start()) throw Failed(Failure::NotDownloaded, "There is no newer version to install.");
        const Release& r = *release;
        RemoveAll(download);
        RemoveAll(stage);
        if (!Exists(p.dir / "installing")) RemoveAll(before);
        fs::create_directories(download);
        Progress(p, 0, "download", "Downloading");
        // The tarball, what it unpacks to, and a margin, before anything is downloaded.
        NeedSpace(p.dir, SpaceNeeded(r.package.size));
        std::string checksumText;
        if (!r.checksum.url.empty()) {
            try {
                checksumText = FetchText(r.checksum.url, 30);
            } catch (const NoConnection&) {
                throw Failed(Failure::NotDownloaded, "Could not download the update: no connection to GitHub.");
            } catch (const ModError& e) {
                throw Failed(Failure::NotDownloaded, e.what());
            }
        }
        const std::string expected = [&] {
            try {
                return ExpectedSha256(r, checksumText);
            } catch (const ModError& e) {
                throw Failed(Failure::NotDownloaded, e.what());
            }
        }();
        const fs::path tarball = download / r.package.name;
        try {
            Download(r.package.url, tarball, [&](uint64_t done, uint64_t total) {
                const uint64_t all = total ? total : r.package.size;
                Progress(p, PercentFor(Phase::Downloading, all ? static_cast<double>(done) / static_cast<double>(all) : 0.0), "download",
                         DownloadText(done, all));
            }, r.package.size);
        } catch (const NoConnection&) {
            throw Failed(Failure::NotDownloaded, "Could not download the update: no connection to GitHub.");
        } catch (const ModError& e) {
            throw Failed(Failure::NotDownloaded, e.what());
        }
        m.Downloaded();
        Progress(p, PercentFor(Phase::Verifying, 0), "verify", "Checking the download");
        std::error_code ec;
        const uint64_t got = fs::file_size(tarball, ec);
        if (ec || (r.package.size && got != r.package.size)) throw Failed(Failure::NotDownloaded, "The download was cut short; try again.");
        if (Sha256Of(tarball) != expected) {
            RemoveFile(tarball);
            throw Failed(Failure::NotDownloaded, "The download does not match its checksum; try again.");
        }
        m.Verified();
        NeedSpace(p.dir, SpaceNeeded(0, UnpackedSize(got, GzipIsize(tarball))));
        Progress(p, PercentFor(Phase::Unpacking, 0), "unpack", "Unpacking");
        try {
            ExtractTarGz(tarball, stage, [&](uint64_t done, uint64_t total) {
                Progress(p, PercentFor(Phase::Unpacking, total ? static_cast<double>(done) / static_cast<double>(total) : 0.0), "unpack",
                         "Unpacking");
            });
        } catch (const TarError& e) {
            throw Failed(Failure::NotInstalled, e.what());
        } catch (const fs::filesystem_error& e) {
            throw Failed(Failure::NotInstalled, e.code() == std::errc::no_space_on_device ? "Not enough free space to unpack the update."
                                                                                           : "Could not unpack the update: " + e.code().message() + ".");
        }
        RemoveAll(download);
        // A whole release of this version (Boto VR's check), before anything of it runs.
        for (const char* f : {"install.sh", "setup.sh", "kartframe.sh", "kit/kit.json", "kit/bin/kartframe-mods", "VERSION"}) {
            if (!Exists(stage / f)) throw Failed(Failure::NotInstalled, "The download is not a whole KartFrame release.");
        }
        if (InstalledVersion(stage) != r.version) throw Failed(Failure::NotInstalled, "The download is not KartFrame " + r.version + ".");
        m.Unpacked();
        Progress(p, PercentFor(Phase::Installing, 0), "install", "Installing");

        // A snapshot of the program folder, hard links only (install.sh never writes a file in place, so the
        // snapshot keeps the old files): a failed install.sh puts it back, and so does kartframe.sh for an
        // install that was cut off (update/installing names this process while install.sh runs).
        RemoveAll(before);
        if (RunProcess({"cp", "-al", p.app.string(), before.string()}, p.dir / "job.log", true) != 0) {
            RemoveAll(before);
            std::cerr << "app-update: no snapshot of " << p.app << " (another file system?); a failed install cannot be undone" << std::endl;
        }
        WriteAtomic(p.dir / "installing", std::to_string(getpid()) + "\n");
        installRan = true;
        const BuildPolicy policy = ChooseBuildPolicy(GameRunning(), AllowedCpus());
        std::vector<std::pair<std::string, std::string>> env{
            {"KARTFRAME_SKIP_STEAM", "1"}, // the library entry and its art stay as they are
            {"KARTFRAME_INSTALL_MARK", (p.dir / "installing").string()}, // install.sh removes it once the files are in
            {"KARTFRAME_APP", p.app.string()},
            {"KARTFRAME_HOME", p.home.string()},
            {"KARTFRAME_PROGRESS", (p.dir / "progress").string()},
            {"KARTFRAME_PROGRESS_RANGE", std::to_string(kRefreshFrom) + " " + std::to_string(kRefreshTo)},
            {"KARTFRAME_PROGRESS_TEXT", kRefreshText}};
        if (policy.threads > 0) env.emplace_back("KARTFRAME_THREADS", std::to_string(policy.threads));
        if (policy.jobs > 0) env.emplace_back("KARTFRAME_JOBS", std::to_string(policy.jobs));
        const int rc = RunProcess({"bash", (stage / "install.sh").string()}, p.dir / "install.log", false, env, [&policy] {
            std::printf("%s\n", ApplyBuildPolicy(policy).c_str());
            std::fflush(stdout);
        });
        // The program is in once install.sh took the mark away (it does right after its copy); its refresh after
        // that is not the install (a refresh that did not finish is finished by the next start).
        const std::string now = InstalledVersion(p.app);
        const bool copied = !Exists(p.dir / "installing");
        if (!copied || now != r.version) {
            std::cerr << "app-update: install.sh exited " << rc << (copied ? "" : " before its files were in") << ", the program folder says "
                      << (now.empty() ? "no version" : now) << std::endl;
            throw Failed(Failure::NotInstalled, "The update did not install.");
        }
        if (rc != 0) std::cerr << "app-update: install.sh exited " << rc << " after the program was in (install.log)" << std::endl;
        RemoveAll(before);
        RemoveAll(stage);
        m.Installed();
        m.Refreshed();
        RemoveFile(p.dir / "error");
        Progress(p, PercentFor(Phase::Ready, 1), "ready", "Installed");
        WriteStatus();
        RemoveFile(p.dir / "job.json");
        return 0;
    } catch (const std::exception& e) {
        const Failed* f = dynamic_cast<const Failed*>(&e);
        const auto* fe = dynamic_cast<const fs::filesystem_error*>(&e);
        std::string text = f || dynamic_cast<const ModError*>(&e) ? std::string(e.what())
                         : fe && fe->code() == std::errc::no_space_on_device ? std::string("Not enough free space for the update.")
                         : std::string("The update did not finish: ") + e.what() + ".";
        m.Fail(f ? f->why : Failure::NotInstalled);
        std::cerr << "app-update: " << text << std::endl;
        // install.sh ran: the program folder goes back to the snapshot.
        if (installRan) {
            text += RollBack(p) ? " KartFrame is still " + installed + "." : " Install KartFrame again.";
            RemoveFile(p.dir / "installing");
        }
        RemoveAll(before);
        RemoveAll(download);
        RemoveAll(stage);
        try {
            WriteAtomic(p.dir / "error", text + "\n");
            Progress(p, 0, "failed", text);
            WriteStatus();
        } catch (const std::exception&) {
        }
        RemoveFile(p.dir / "job.json");
        return 1;
    }
}

void Cancel() {
    const Paths p = CurrentPaths();
    const Json job = RunningJobIn(p.dir);
    if (job.IsNull()) return;
    if (Exists(p.dir / "installing")) throw ModError("The update is installing; it cannot be stopped now.");
    const pid_t pid = static_cast<pid_t>(job["pid"].AsInt());
    const uint64_t start = ProcStart(pid);
    // Its whole process group (the detached job's session: the job, systemd-run, curl's resolver, tar...).
    const pid_t group = getpgid(pid);
    const pid_t target = group > 0 ? -group : pid;
    RemoveFile(p.dir / "job.json");
    kill(target, SIGTERM);
    for (int i = 0; i < 50 && ProcStart(pid) == start; ++i) usleep(100 * 1000);
    if (ProcStart(pid) == start) kill(target, SIGKILL);
    // The job's systemd scope (StartInstall) holds what is left of it, if anything: stopped too.
    const std::string unit = job.Str("unit");
    if (unit.rfind("kartframe-update-", 0) == 0) RunProcess({"systemctl", "--user", "stop", unit + ".scope"}, {}, false);
    RemoveAll(p.dir / "download");
    RemoveAll(p.dir / "stage");
    Progress(p, 0, "cancelled", "Cancelled");
    WriteStatus();
}

int Main(const std::vector<std::string>& args) {
    const auto usage = [] {
        std::cerr << "usage: kartframe-mods app-update check [--if-due] | status [--write] | install | cancel | job\n";
        return 2;
    };
    if (args.empty()) return usage();
    const std::string& cmd = args[0];
    const auto flag = [&](const char* f) { return std::find(args.begin() + 1, args.end(), f) != args.end(); };
    try {
        if (cmd == "check") return Check(flag("--if-due")) ? 0 : 1;
        if (cmd == "status") {
            if (flag("--write")) {
                WriteStatus();
            } else {
                std::cout << StatusJson().Dump(1) << std::endl;
            }
            return 0;
        }
        if (cmd == "install") {
            StartInstall();
            return 0;
        }
        if (cmd == "cancel") {
            Cancel();
            return 0;
        }
        if (cmd == "job") {
            if (flag("--scoped")) {
                // The job in its systemd scope: job.json names it from now on (the process that started it
                // only waits), so the page and Cancel see the one that does the work.
                const Paths p = CurrentPaths();
                Json job = Json::Object();
                job.Set("pid", static_cast<int64_t>(getpid()));
                job.Set("action", "app-update");
                job.Set("started", static_cast<int64_t>(std::time(nullptr)));
                job.Set("start", static_cast<int64_t>(ProcStart(getpid())));
                job.Set("unit", Env("KARTFRAME_UPDATE_UNIT"));
                WriteAtomic(p.dir / "job.json", job.Dump());
                WriteAtomic(p.dir / "scoped", "1\n");
            }
            return RunInstall();
        }
    } catch (const std::exception& e) {
        const Paths p = CurrentPaths();
        std::cerr << e.what() << std::endl;
        // A refusal while a job runs (a second Update, a Cancel once it installs) changes nothing on the row.
        if (!RunningJobIn(p.dir).IsNull()) return 3;
        try {
            WriteAtomic(p.dir / "error", std::string(e.what()) + "\n");
            WriteStatus();
        } catch (const std::exception&) {
        }
        return 1;
    }
    return usage();
}

} // namespace kf::modstool::update
