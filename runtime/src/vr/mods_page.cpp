#include "vr/mods_page.h"

#include "runtime_log.h"
#include "runtime_product.h"

#include <toml.hpp>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <system_error>
#include <thread>

#if !defined(_WIN32)
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace kf::mods {
namespace {

namespace fs = std::filesystem;

fs::path Home() {
    const char* home = std::getenv("KARTFRAME_HOME");
    return home && *home ? fs::path(home) : fs::path();
}

std::string Tool() {
    const char* tool = std::getenv("KARTFRAME_MODS_TOOL");
    return tool && *tool ? std::string(tool) : std::string();
}

bool ValidId(const std::string& id) {
    if (id.empty() || id.size() > 40) return false;
    return std::all_of(id.begin(), id.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'; });
}

std::string ReadLine(const fs::path& path) {
    std::ifstream in(path);
    std::string line;
    std::getline(in, line);
    return line;
}

// Whether job.json names a live job: its pid, and the same process (its start time) when it says.
bool JobAlive(const fs::path& file) {
#if defined(_WIN32)
    (void)file;
    return false;
#else
    std::ifstream in(file);
    if (!in) return false;
    std::stringstream ss;
    ss << in.rdbuf();
    const std::string text = ss.str();
    const auto number = [&text](const char* key) -> long long {
        const size_t at = text.find(key);
        if (at == std::string::npos) return -1;
        size_t p = text.find(':', at);
        if (p == std::string::npos) return -1;
        ++p;
        while (p < text.size() && std::isspace(static_cast<unsigned char>(text[p]))) ++p;
        return std::strtoll(text.c_str() + p, nullptr, 10);
    };
    const long long pid = number("\"pid\"");
    if (pid <= 0) return false;
    std::ifstream stat("/proc/" + std::to_string(pid) + "/stat");
    std::string line;
    std::getline(stat, line);
    const size_t close = line.rfind(')');
    if (close == std::string::npos) return false;
    std::istringstream fields(line.substr(close + 2));
    std::string state, skip;
    fields >> state;
    if (state == "Z" || state == "X") return false;
    for (int i = 0; i < 18; ++i) fields >> skip;
    unsigned long long start = 0;
    fields >> start;
    const long long want = number("\"start\"");
    return want <= 0 || static_cast<unsigned long long>(want) == start;
#endif
}

struct Cache {
    std::mutex mutex;
    std::map<std::string, std::string> startErrors; ///< a helper that did not start or stopped, per pack
    Status status;
    fs::file_time_type statusTime{};
    fs::file_time_type updateTime{};
    std::string updateError; ///< update/status.toml's error
    std::chrono::steady_clock::time_point checkedAt{};
    bool force = true;
    std::string signature;
};

Cache& TheCache() {
    static Cache cache;
    return cache;
}

void Load(Status& out, const fs::path& file) {
    out.packs.clear();
    out.selected = "base";
    try {
        const toml::value doc = toml::parse(file.string());
        out.selected = toml::find_or<std::string>(doc, "selected", "base");
        if (doc.contains("pack") && doc.at("pack").is_array()) {
            for (const auto& p : doc.at("pack").as_array()) {
                Pack pack;
                pack.id = toml::find_or<std::string>(p, "id", "");
                if (!ValidId(pack.id)) continue;
                pack.name = toml::find_or<std::string>(p, "name", pack.id);
                pack.state = toml::find_or<std::string>(p, "state", "none");
                pack.edition = toml::find_or<std::string>(p, "edition", "");
                pack.version = toml::find_or<std::string>(p, "version", "");
                pack.error = toml::find_or<std::string>(p, "error", "");
                pack.link = toml::find_or<std::string>(p, "link", "");
                pack.linkLabel = toml::find_or<std::string>(p, "link_label", "");
                pack.update = toml::find_or<bool>(p, "update", false);
                pack.stale = toml::find_or<bool>(p, "stale", false);
                if (p.contains("editions") && p.at("editions").is_array()) {
                    for (const auto& e : p.at("editions").as_array()) {
                        Edition ed;
                        ed.id = toml::find_or<std::string>(e, "id", "");
                        if (!ValidId(ed.id)) continue;
                        ed.name = toml::find_or<std::string>(e, "name", ed.id);
                        ed.tooltip = toml::find_or<std::string>(e, "tooltip", "");
                        ed.format = toml::find_or<std::string>(e, "format", "");
                        ed.version = toml::find_or<std::string>(e, "version", "");
                        ed.size = static_cast<uint64_t>(std::max<int64_t>(toml::find_or<int64_t>(e, "size", 0), 0));
                        ed.direct = toml::find_or<bool>(e, "direct", false);
                        pack.editions.push_back(std::move(ed));
                    }
                }
                out.packs.push_back(std::move(pack));
            }
        }
    } catch (const std::exception& e) {
        RT_LOG(RT_TAG_RUNTIME) << "mods: could not read " << file.string() << ": " << e.what() << std::endl;
    }
}

std::string AppVersion() {
    const char* app = std::getenv("KARTFRAME_APP");
    if (!app || !*app) return {};
    std::string line = ReadLine(fs::path(app) / "VERSION");
    line.erase(std::remove_if(line.begin(), line.end(), [](unsigned char ch) { return std::isspace(ch); }), line.end());
    return line;
}

// The update's part of the view: status.toml when it changed, the program folder's VERSION, the job and its
// progress, and a helper that did not start. Returns its part of the signature.
std::string LoadUpdate(Cache& c, const fs::path& home) {
    AppUpdate& u = c.status.update;
    static const std::string running = AppVersion(); // the version this game started as
    u.running = running;
    u.installed = AppVersion();
    const fs::path dir = home / "update", file = dir / "status.toml";
    std::error_code ec;
    const auto time = fs::last_write_time(file, ec);
    if (ec) {
        u.available = false;
    } else if (time != c.updateTime) {
        c.updateTime = time;
        try {
            const toml::value doc = toml::parse(file.string());
            u.available = toml::find_or<bool>(doc, "available", false);
            u.latest = toml::find_or<std::string>(doc, "latest", "");
            u.size = static_cast<uint64_t>(std::max<int64_t>(toml::find_or<int64_t>(doc, "size", 0), 0));
            u.checkError = toml::find_or<std::string>(doc, "check_error", "");
            u.checked = toml::find_or<int64_t>(doc, "checked", 0);
            c.updateError = toml::find_or<std::string>(doc, "error", "");
        } catch (const std::exception& e) {
            RT_LOG(RT_TAG_RUNTIME) << "update: could not read " << file.string() << ": " << e.what() << std::endl;
        }
    }
    u.working = JobAlive(dir / "job.json");
    u.error = c.updateError;
    // A job.json whose process is gone without a word (the job removes it when it ends).
    if (!u.working && u.error.empty() && fs::exists(dir / "job.json", ec)) u.error = "The update stopped before it finished.";
    if (const auto err = c.startErrors.find("app-update"); err != c.startErrors.end()) {
        u.error = err->second;
        u.working = false;
    }
    u.percent = 0;
    u.stage.clear();
    u.text.clear();
    if (u.working) {
        std::istringstream in(ReadLine(dir / "progress"));
        in >> u.percent >> u.stage;
        std::getline(in, u.text);
        if (!u.text.empty() && u.text.front() == ' ') u.text.erase(0, 1);
        u.percent = std::clamp(u.percent, 0, 100);
    }
    u.cancellable = u.working && (u.stage == "start" || u.stage == "download" || u.stage == "verify" || u.stage == "unpack");
    return "|update" + std::string(u.available ? "a" : "") + u.installed + u.latest + (u.working ? "w" : "") + std::to_string(u.percent) +
           u.text + u.error + u.checkError;
}

} // namespace

const Status& Current() {
    Cache& c = TheCache();
    std::lock_guard<std::mutex> lock(c.mutex);
    const auto now = std::chrono::steady_clock::now();
    if (!c.force && now - c.checkedAt < std::chrono::milliseconds(500)) return c.status;
    c.checkedAt = now;
    c.force = false;
    const fs::path home = Home();
    const fs::path file = home.empty() ? fs::path() : home / "mods" / "status.toml";
    std::error_code ec;
    const std::string updateSignature = home.empty() ? std::string() : LoadUpdate(c, home);
    c.status.available = !home.empty() && fs::exists(file, ec);
    if (!c.status.available) {
        if (updateSignature != c.signature) {
            c.signature = updateSignature;
            c.status.generation++;
        }
        return c.status;
    }
    const auto time = fs::last_write_time(file, ec);
    if (!ec && time != c.statusTime) {
        c.statusTime = time;
        Load(c.status, file);
    }
    std::string selected = ReadLine(home / "mods" / "selected");
    selected.erase(std::remove_if(selected.begin(), selected.end(), [](unsigned char ch) { return std::isspace(ch); }), selected.end());
    if (!selected.empty() && (selected == "base" || ValidId(selected))) c.status.selected = selected;
    std::string signature = c.status.selected + updateSignature;
    for (Pack& pack : c.status.packs) {
        const fs::path dir = home / "mods" / pack.id;
        pack.working = JobAlive(dir / "job.json");
        // A job.json whose process is gone without a word (killed, out of memory): said on the row now, as
        // the helper's next status would say it.
        if (!pack.working && pack.error.empty() && fs::exists(dir / "job.json", ec)) {
            pack.state = "failed";
            pack.error = "The last job stopped before it finished.";
        }
        if (const auto err = c.startErrors.find(pack.id); err != c.startErrors.end()) {
            pack.state = "failed";
            pack.error = err->second;
            pack.working = false;
        }
        if (pack.working || pack.state == "working") {
            const std::string line = ReadLine(dir / "progress");
            std::istringstream in(line);
            int percent = 0;
            std::string stage, text;
            in >> percent >> stage;
            std::getline(in, text);
            if (!text.empty() && text.front() == ' ') text.erase(0, 1);
            pack.percent = std::clamp(percent, 0, 100);
            pack.stage = stage;
            pack.text = text;
        }
        signature += "|" + pack.id + pack.state + (pack.working ? "w" : "") + (pack.stale ? "s" : "") + std::to_string(pack.percent) +
                     pack.text + pack.error;
    }
    if (signature != c.signature) {
        c.signature = signature;
        c.status.generation++;
    }
    return c.status;
}

void Invalidate() {
    Cache& c = TheCache();
    std::lock_guard<std::mutex> lock(c.mutex);
    c.force = true;
    c.statusTime = {};
}

namespace {
// The pack a helper command is about ("install deluxe-x ..."), empty for none.
std::string PackOf(const std::vector<std::string>& args) {
    if (!args.empty() && args[0] == "app-update") return "app-update"; // the System tab's update row
    return args.size() >= 2 && ValidId(args[1]) ? args[1] : std::string();
}

void SetStartError(const std::string& id, const std::string& text) {
    if (!text.empty()) RT_LOG(RT_TAG_RUNTIME) << "mods: " << (id.empty() ? "helper" : id) << ": " << text << std::endl;
    if (id.empty()) return;
    Cache& c = TheCache();
    std::lock_guard<std::mutex> lock(c.mutex);
    if (text.empty()) {
        c.startErrors.erase(id);
    } else {
        c.startErrors[id] = text;
    }
    c.force = true;
    c.statusTime = {};
}
} // namespace

std::string RunningId() {
    return std::string(RuntimeProduct::Active().id);
}

bool RunHelper(const std::vector<std::string>& args) {
    const std::string id = PackOf(args);
#if defined(_WIN32)
    SetStartError(id, "Mods are not available in this build.");
    return false;
#else
    const std::string tool = Tool();
    if (tool.empty() || Home().empty()) {
        SetStartError(id, "The Mods helper is missing; install KartFrame again.");
        return false;
    }
    SetStartError(id, {}); // a new try clears what the last one left
    std::vector<std::string> argv{tool};
    argv.insert(argv.end(), args.begin(), args.end());
    std::vector<char*> cargv;
    for (auto& a : argv) cargv.push_back(a.data());
    cargv.push_back(nullptr);
    // The helper needs only the system's libraries: no Steam runtime paths or overlay preloads.
    std::vector<std::string> env;
    for (char** e = environ; *e; ++e) {
        if (std::strncmp(*e, "LD_LIBRARY_PATH=", 16) != 0 && std::strncmp(*e, "LD_PRELOAD=", 11) != 0) env.emplace_back(*e);
    }
    std::vector<char*> cenv;
    for (auto& e : env) cenv.push_back(e.data());
    cenv.push_back(nullptr);
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    const std::string log = (Home() / "mods" / "helper.log").string();
    std::error_code ec;
    fs::create_directories(Home() / "mods", ec);
    posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&actions, 1, log.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644);
    posix_spawn_file_actions_adddup2(&actions, 1, 2);
    pid_t pid = 0;
    const int rc = posix_spawn(&pid, tool.c_str(), &actions, nullptr, cargv.data(), cenv.data());
    posix_spawn_file_actions_destroy(&actions);
    if (rc != 0) {
        RT_LOG(RT_TAG_RUNTIME) << "mods: could not start " << tool << " (" << std::strerror(rc) << ")" << std::endl;
        SetStartError(id, "Could not start the Mods helper.");
        return false;
    }
    std::string what;
    for (const auto& a : args) what += " " + a;
    RT_LOG(RT_TAG_RUNTIME) << "mods: helper" << what << std::endl;
    // The helper's own command returns at once (jobs detach). 0 is done, 1 means it put the reason on the
    // pack's row itself, 3 a refusal that changes nothing; anything else (it could not run: a missing
    // library, a crash) goes on the row from here.
    std::thread([pid, id] {
        int status = 0;
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
        }
        const int code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
        if (code == 126 || code == 127) {
            SetStartError(id, "The Mods helper did not start (code " + std::to_string(code) + ").");
        } else if (code != 0 && code != 1 && code != 3) {
            SetStartError(id, WIFSIGNALED(status) ? "The Mods helper stopped (signal " + std::to_string(WTERMSIG(status)) + ")."
                                                  : "The Mods helper stopped (code " + std::to_string(code) + ").");
        }
        Invalidate();
    }).detach();
    Invalidate();
    return true;
#endif
}

std::vector<Candidate> FileCandidates() {
    std::vector<std::pair<fs::file_time_type, Candidate>> found;
    std::vector<fs::path> dirs;
    if (const char* h = std::getenv("HOME"); h && *h) dirs.push_back(fs::path(h) / "Downloads");
    if (!Home().empty()) dirs.push_back(Home() / "mods" / "incoming");
    static const char* const kExt[] = {".zip", ".wbfs", ".iso", ".rvz", ".wia", ".ciso", ".gcz"};
    for (const auto& dir : dirs) {
        std::error_code ec;
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
            const fs::path p = it->path();
            if (p.filename().string().empty() || p.filename().string()[0] == '.') continue;
            Candidate cand;
            cand.path = p.string();
            cand.name = p.filename().string();
            std::error_code e2;
            if (it->is_directory(e2)) {
                if (!fs::is_directory(p / "riivolution", e2)) continue;
                cand.folder = true;
            } else {
                std::string ext = p.extension().string();
                std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char ch) { return std::tolower(ch); });
                if (std::find(std::begin(kExt), std::end(kExt), ext) == std::end(kExt)) continue;
                cand.size = it->file_size(e2);
            }
            found.emplace_back(it->last_write_time(e2), std::move(cand));
        }
    }
    std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<Candidate> out;
    for (auto& f : found) {
        if (out.size() >= 12) break;
        out.push_back(std::move(f.second));
    }
    return out;
}

bool WriteSelection(const std::string& id) {
    if (Home().empty() || (id != "base" && !ValidId(id))) return false;
    const fs::path dir = Home() / "mods";
    std::error_code ec;
    fs::create_directories(dir, ec);
    const fs::path tmp = dir / "selected.tmp";
    {
        std::ofstream out(tmp, std::ios::trunc);
        out << id << "\n";
        if (!out) return false;
    }
    fs::rename(tmp, dir / "selected", ec);
    Invalidate();
    return !ec;
}

bool OpenLink(const std::string& url) {
#if defined(_WIN32)
    (void)url;
    return false;
#else
    bool known = false;
    for (const auto& pack : Current().packs) known |= !pack.link.empty() && pack.link == url;
    if (!known || url.rfind("https://", 0) != 0) return false;
    const bool steam = std::getenv("SteamAppId") != nullptr;
    std::string target = steam ? "steam://openurl/" + url : url;
    std::vector<std::string> argv = steam ? std::vector<std::string>{"steam", target} : std::vector<std::string>{"xdg-open", target};
    std::vector<char*> cargv;
    for (auto& a : argv) cargv.push_back(a.data());
    cargv.push_back(nullptr);
    pid_t pid = 0;
    if (posix_spawnp(&pid, argv[0].c_str(), nullptr, nullptr, cargv.data(), environ) != 0) return false;
    std::thread([pid] {
        int status = 0;
        waitpid(pid, &status, 0);
    }).detach();
    RT_LOG(RT_TAG_RUNTIME) << "mods: opening " << url << (steam ? " in Steam" : "") << std::endl;
    return true;
#endif
}

std::string InstalledText(const Pack& pack, bool playing) {
    std::string status = std::string(playing ? "Playing" : "Installed") + (pack.version.empty() ? "" : ": " + pack.version);
    if (pack.editions.size() > 1) {
        for (const auto& e : pack.editions) {
            if (e.id == pack.edition) status += " · " + e.name;
        }
    }
    if (pack.stale) status += " · Needs a rebuild";
    return status;
}

std::string SizeText(uint64_t bytes) {
    char text[32];
    if (bytes >= 1000ull * 1000 * 1000) {
        std::snprintf(text, sizeof(text), "%.1f GB", static_cast<double>(bytes) / 1e9);
    } else {
        std::snprintf(text, sizeof(text), "%.0f MB", static_cast<double>(bytes) / 1e6);
    }
    return text;
}

} // namespace kf::mods
