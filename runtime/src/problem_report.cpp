// SPDX-License-Identifier: GPL-3.0-or-later

#include "problem_report.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <random>
#include <regex>
#include <sstream>
#include <system_error>
#include <utility>
#include <vector>

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

namespace problem_report {
namespace {

constexpr size_t kGameLogLines = 2000;           // as a crash report's game-log.txt
constexpr size_t kLaunchLogBytes = 256 * 1024;   // as a crash report's launch-log.txt
constexpr size_t kGameLogReadBytes = 8u << 20;   // the end of console.log the 2,000 lines come from
constexpr size_t kGameLogHeadBytes = 64 * 1024;  // the start, where the GPU and driver lines are
constexpr size_t kSmallFileBytes = 64 * 1024;    // Config.toml, session.env
constexpr size_t kMaxLine = 4096;                // longer lines are cut before masking (std::regex recurses)

struct Rule {
    std::regex re;
    const char* replacement;
    // The rule can only match a line holding one of these (lower case; checked against the line in
    // lower case). Skipping the others keeps long lines from the regex engine's slow paths.
    std::vector<const char*> needs;
    // Applied to each run of non-space characters on its own (the rule can't match across a space).
    // Its pattern backtracks over a whole run, so a run over kMaxToken characters is replaced whole.
    bool by_token = false;
};

constexpr size_t kMaxToken = 512;

// frame/collect-logs.sh's rules after its certificate rule, in its order (ECMAScript spellings of
// its Python patterns). Keep the two in step: frame/test-wrapper-problem-report.sh diffs them.
const std::vector<Rule>& Rules() {
    static const std::vector<Rule> rules = [] {
        constexpr auto E = std::regex::ECMAScript | std::regex::optimize;
        constexpr auto I = E | std::regex::icase;
        std::vector<Rule> r;
        r.push_back({std::regex(R"(\b(?:(?:ghp|gho|ghu|ghs|github_pat|xox[bp])_|sk-)[A-Za-z0-9_-]{16,})", E), "<token>", {"_", "sk-"}});
        r.push_back({std::regex(R"([\w.+-]+@[A-Za-z0-9-]+(\.[A-Za-z0-9-]+)*\.(?!(?:service|socket|mount|slice|target|scope|so|rc|xml|bin|conf|json|log)\b)[A-Za-z]{2,}\b)", E), "<email>", {"@"}, true});
        r.push_back({std::regex(R"(\b[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}\b)", I), "<uuid>", {"-"}});
        r.push_back({std::regex(R"(\b[0-9a-f]{2}([:-])[0-9a-f]{2}(\1[0-9a-f]{2}){4}\b)", I), "<mac>", {":", "-"}});
        r.push_back({std::regex(R"(\b(?:[0-9a-f]{1,4}:){4,7}[0-9a-f]{1,4}\b|\b(?:[0-9a-f]{1,4}:){1,6}:(?:[0-9a-f]{1,4}:){0,5}[0-9a-f]{1,4}\b)", I), "<ipv6>", {":"}});
        r.push_back({std::regex(R"(\b(?!0\.0\.0\.0\b)(?!127\.)(?:\d{1,3}\.){3}\d{1,3}\b)", E), "<ip>", {"."}});
        r.push_back({std::regex(R"(\b(\w*(?:_sn|serial_?no|serial_?number|android_?id|device_?id|imei)\b["']?\s*[:=]\s*)\S+)", I), "$1<serial>", {"_sn", "serial", "android", "device", "imei"}});
        r.push_back({std::regex(R"(\b(b?ssid\b["']?\s*[:=]?\s*)("[^"]*"|'[^']*'|\S+))", I), "$1<ssid>", {"ssid"}});
        r.push_back({std::regex(R"((Hostname set to\s*)<*[^\s<>]+>*)", I), "$1<host>", {"hostname set to"}});
        r.push_back({std::regex(R"(\b7656119\d{10}\b)", E), "<steamid>", {"7656119"}});
        r.push_back({std::regex(R"((userdata/)\d+)", E), "$1<id>", {"userdata/"}});
        r.push_back({std::regex(R"(/home/[^/\s]+)", E), "/home/<user>", {"/home/"}});
        return r;
    }();
    return rules;
}

bool IsWord(char c) {
    const auto u = static_cast<unsigned char>(c);
    return std::isalnum(u) || c == '_' || u >= 0x80;
}

// re.sub(r'\b' + re.escape(host) + r'\b', '<host>', text)
std::string MaskHost(std::string text, std::string_view host) {
    if (host.size() < 3) return text;
    std::string lower(host);
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return std::tolower(c); });
    for (const char* generic : {"steamdeck", "steamos", "steamframe", "frame", "localhost"}) {
        if (lower == generic) return text;
    }
    std::string out;
    size_t at = 0;
    while (true) {
        const size_t hit = text.find(host, at);
        if (hit == std::string::npos) break;
        const size_t end = hit + host.size();
        const bool before = (hit == 0 ? false : IsWord(text[hit - 1])) != IsWord(text[hit]);
        const bool after = IsWord(text[end - 1]) != (end < text.size() && IsWord(text[end]));
        if (before && after) {
            out.append(text, at, hit - at);
            out += "<host>";
            at = end;
        } else {
            out.append(text, at, hit + 1 - at);
            at = hit + 1;
        }
    }
    out.append(text, at, std::string::npos);
    return out;
}

bool PemLabel(std::string_view text, size_t at, size_t* end) {
    size_t i = at;
    while (i < text.size() && ((text[i] >= 'A' && text[i] <= 'Z') || text[i] == ' ')) ++i;
    if (i == at || text.substr(i, 5) != "-----") return false;
    *end = i + 5;
    return true;
}

// -----BEGIN [A-Z ]+-----.*?-----END [A-Z ]+----- (across lines) becomes <pem removed>.
std::string MaskPem(std::string_view text) {
    std::string out;
    size_t at = 0, from = 0;
    while (true) {
        const size_t begin = text.find("-----BEGIN ", from);
        if (begin == std::string_view::npos) break;
        size_t body = 0, close = std::string_view::npos;
        if (PemLabel(text, begin + 11, &body)) {
            for (size_t e = text.find("-----END ", body); e != std::string_view::npos; e = text.find("-----END ", e + 1)) {
                size_t stop = 0;
                if (PemLabel(text, e + 9, &stop)) {
                    close = stop;
                    break;
                }
            }
        }
        if (close == std::string_view::npos) {
            from = begin + 1;
            continue;
        }
        out.append(text.substr(at, begin - at));
        out += "<pem removed>";
        at = from = close;
    }
    out.append(text.substr(at));
    return out;
}

std::string MaskLine(std::string line) {
    std::string lower = line;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return std::tolower(c); });
    for (const Rule& rule : Rules()) {
        const bool possible = std::any_of(rule.needs.begin(), rule.needs.end(),
                                          [&](const char* part) { return lower.find(part) != std::string::npos; });
        if (!possible) continue;
        if (rule.by_token) {
            std::string out;
            size_t at = 0;
            while (at < line.size()) {
                const size_t start = line.find_first_not_of(" \t\v\f\r", at);
                out.append(line, at, (start == std::string::npos ? line.size() : start) - at);
                if (start == std::string::npos) break;
                size_t end = line.find_first_of(" \t\v\f\r", start);
                if (end == std::string::npos) end = line.size();
                const std::string token = line.substr(start, end - start);
                if (token.find('@') == std::string::npos) out += token;
                else if (token.size() > kMaxToken) out += rule.replacement;
                else out += std::regex_replace(token, rule.re, rule.replacement);
                at = end;
            }
            line = std::move(out);
        } else {
            line = std::regex_replace(line, rule.re, rule.replacement);
        }
        lower = line;
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return std::tolower(c); });
    }
    return line;
}

std::string MaskWithProgress(std::string_view text, std::string_view host, std::atomic<float>* progress,
                             float from, float span, const std::atomic<bool>* cancel) {
    const std::string whole = MaskHost(MaskPem(text), host);
    const size_t lines = std::max<size_t>(1, static_cast<size_t>(std::count(whole.begin(), whole.end(), '\n')) + 1);
    std::string out;
    out.reserve(whole.size());
    size_t at = 0, done = 0;
    while (at <= whole.size()) {
        if (cancel && cancel->load(std::memory_order_relaxed)) return {};
        size_t end = whole.find('\n', at);
        const bool last = end == std::string::npos;
        if (last) end = whole.size();
        std::string line = whole.substr(at, end - at);
        if (line.size() > kMaxLine) {
            line.resize(kMaxLine);
            line = MaskLine(std::move(line)) + " [line cut at 4096 characters]";
        } else if (!line.empty()) {
            line = MaskLine(std::move(line));
        }
        out += line;
        if (last) break;
        out += '\n';
        at = end + 1;
        if (progress && (++done % 64) == 0) {
            progress->store(from + span * static_cast<float>(done) / static_cast<float>(lines), std::memory_order_relaxed);
        }
    }
    if (progress) progress->store(from + span, std::memory_order_relaxed);
    return out;
}

std::string ReadHead(const std::filesystem::path& path, size_t limit) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return {};
    std::string text(limit, '\0');
    file.read(text.data(), static_cast<std::streamsize>(limit));
    text.resize(static_cast<size_t>(std::max<std::streamsize>(file.gcount(), 0)));
    return text;
}

// The last `lines` lines of a file, from at most its last `limit` bytes.
std::string ReadTail(const std::filesystem::path& path, size_t lines, size_t limit) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) return {};
    const std::streamoff size = file.tellg();
    const std::streamoff start = size > static_cast<std::streamoff>(limit) ? size - static_cast<std::streamoff>(limit) : 0;
    file.seekg(start);
    std::string text(static_cast<size_t>(size - start), '\0');
    file.read(text.data(), static_cast<std::streamsize>(text.size()));
    text.resize(static_cast<size_t>(std::max<std::streamsize>(file.gcount(), 0)));
    if (start > 0) {
        const size_t first = text.find('\n');
        text.erase(0, first == std::string::npos ? text.size() : first + 1);
    }
    size_t count = 0, at = text.size();
    if (!text.empty() && text.back() == '\n') --at;
    while (at > 0) {
        const size_t nl = text.rfind('\n', at - 1);
        if (nl == std::string::npos) break;
        if (++count == lines) return text.substr(nl + 1);
        at = nl;
    }
    return text;
}

std::string FirstLine(const std::string& text) {
    std::string line = text.substr(0, text.find('\n'));
    const auto notSpace = [](unsigned char c) { return !std::isspace(c); };
    line.erase(line.begin(), std::find_if(line.begin(), line.end(), notSpace));
    line.erase(std::find_if(line.rbegin(), line.rend(), notSpace).base(), line.end());
    return line;
}

// The value of "<spaces>Key: value" anywhere in the text (the GPU lines of the game's log).
std::string IndentedValue(const std::string& text, std::string_view key) {
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        std::string_view line(text.data() + at, end - at);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        const size_t indent = line.find_first_not_of(" \t");
        if (indent != 0 && indent != std::string_view::npos && line.substr(indent, key.size()) == key) {
            return std::string(line.substr(indent + key.size()));
        }
        at = end + 1;
    }
    return {};
}

std::string OsValue(const std::string& osRelease, std::string_view key) {
    std::istringstream lines(osRelease);
    std::string line;
    while (std::getline(lines, line)) {
        if (line.size() > key.size() && line.compare(0, key.size(), key) == 0 && line[key.size()] == '=') {
            std::string value = line.substr(key.size() + 1);
            if (value.size() >= 2 && (value.front() == '"' || value.front() == '\'') && value.back() == value.front()) {
                value = value.substr(1, value.size() - 2);
            }
            return value;
        }
    }
    return {};
}

std::string Utc(std::chrono::system_clock::time_point when, const char* format) {
    const std::time_t seconds = std::chrono::system_clock::to_time_t(when);
    std::tm utc{};
#if defined(_WIN32)
    gmtime_s(&utc, &seconds);
#else
    gmtime_r(&seconds, &utc);
#endif
    char text[64];
    return std::string(text, std::strftime(text, sizeof(text), format, &utc));
}

std::string PathText(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

std::filesystem::path PathFromText(const std::string& text) {
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

bool WriteFile(const std::filesystem::path& path, std::string_view text) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(text.data(), static_cast<std::streamsize>(text.size()));
    return static_cast<bool>(file);
}

// A random id per report, so Sentry makes each report an issue of its own (they all have the same
// message) and alerts for each.
std::string ReportId() {
    std::random_device random;
    char id[40];
    std::snprintf(id, sizeof(id), "%08x%08x%08x%08x", random(), random(), random(), random());
    return id;
}

} // namespace

std::string Mask(std::string_view text, std::string_view host) {
    return MaskWithProgress(text, host, nullptr, 0.0f, 0.0f, nullptr);
}

std::string HostName() {
#if defined(_WIN32)
    const char* name = std::getenv("COMPUTERNAME");
    return name ? std::string(name) : std::string();
#else
    char name[256] = {};
    if (gethostname(name, sizeof(name) - 1) != 0) return {};
    return std::string(name);
#endif
}

std::string JsonString(std::string_view text) {
    std::string out = "\"";
    for (const char c : text) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                char escaped[8];
                std::snprintf(escaped, sizeof(escaped), "\\u%04x", static_cast<unsigned>(static_cast<unsigned char>(c)));
                out += escaped;
            } else {
                out += c;
            }
        }
    }
    return out + "\"";
}

std::pair<std::string, std::string> Release(const std::filesystem::path& app_dir) {
    if (!app_dir.empty()) {
        if (const std::string version = FirstLine(ReadHead(app_dir / "VERSION", 256)); !version.empty()) {
            return {"kartframe@" + version, "production"};
        }
        if (const std::string commit = FirstLine(ReadHead(app_dir / "tools" / "build-commit", 256)); !commit.empty()) {
            return {"kartframe@" + commit, "development"};
        }
    }
    return {"kartframe@unknown", "development"};
}

Prepared Prepare(const Inputs& in, const std::filesystem::path& dir, std::atomic<float>* progress) {
    return PrepareCancellable(in, dir, progress, nullptr);
}

Prepared PrepareCancellable(const Inputs& in, const std::filesystem::path& dir, std::atomic<float>* progress,
                            const std::atomic<bool>* cancel) {
    Prepared result;
    if (progress) progress->store(0.0f, std::memory_order_relaxed);
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        std::error_code removeEc;
        std::filesystem::remove_all(entry.path(), removeEc);
    }
    if (!std::filesystem::is_directory(dir, ec)) {
        result.error = "Couldn't make the folder " + PathText(dir) + ".";
        return result;
    }

    // What goes, read now (the logs grow while the game runs).
    std::string gameLog = ReadTail(in.console_log, kGameLogLines, kGameLogReadBytes);
    const std::string gameHead = ReadHead(in.console_log, kGameLogHeadBytes);
    std::string launchLog, sessionEnv, sessionName;
    if (!in.session_dir.empty()) {
        launchLog = ReadHead(in.session_dir / "launch.log", kLaunchLogBytes);
        sessionEnv = ReadHead(in.session_dir / "session.env", kSmallFileBytes);
        sessionName = PathText(in.session_dir.filename());
        if (gameLog.empty()) gameLog = ReadTail(in.session_dir / "stdout.log", kGameLogLines, kGameLogReadBytes);
    }
    const std::string config = ReadHead(in.config_file, kSmallFileBytes);
    const std::string osRelease = ReadHead(in.os_release, kSmallFileBytes);
    const auto [release, environment] = Release(in.app_dir);
    const std::string version = environment == "production" ? release.substr(std::string("kartframe@").size())
                                                             : std::string("development");

    // Masked, the logs with the progress (they are nearly all of the work).
    const auto mask = [&](const std::string& text) { return Mask(text, in.host); };
    const size_t total = std::max<size_t>(1, gameLog.size() + launchLog.size());
    const float gameShare = static_cast<float>(gameLog.size()) / static_cast<float>(total);
    gameLog = MaskWithProgress(gameLog, in.host, progress, 0.0f, gameShare * 0.95f, cancel);
    launchLog = MaskWithProgress(launchLog, in.host, progress, gameShare * 0.95f, (1.0f - gameShare) * 0.95f, cancel);
    if (cancel && cancel->load()) {
        result.error = "Canceled.";
        return result;
    }
    const std::string gpu = mask(IndentedValue(gameHead + "\n" + gameLog, "Device: ").substr(0, 200));
    const std::string driver = mask(IndentedValue(gameHead + "\n" + gameLog, "Driver: ").substr(0, 200));
    const std::string osName = mask(OsValue(osRelease, "NAME"));
    const std::string osVersion = mask(OsValue(osRelease, "VERSION_ID"));
    const std::string osBuild = mask(OsValue(osRelease, "BUILD_ID"));
    const char* vr = in.vr ? "openxr" : "desktop";
    const std::string when = Utc(in.now, "%Y-%m-%d %H:%M");

    std::ostringstream report;
    report << "KartFrame problem report\n"
           << "When: " << when << " UTC\n"
           << "KartFrame: " << version << " (" << release << ", " << environment << ")\n"
           << "System: " << (osName.empty() ? std::string("unknown") : osName) << ' ' << osVersion << ' ' << osBuild << '\n'
           << "GPU: " << (gpu.empty() ? std::string("unknown") : gpu) << ", driver "
           << (driver.empty() ? std::string("unknown") : driver) << '\n'
           << "VR: " << vr << '\n';
    if (!sessionName.empty()) report << "Session: " << mask(sessionName) << '\n';
    report << "\n----- Config.toml -----\n" << (config.empty() ? std::string("(none)\n") : mask(config));
    if (!sessionEnv.empty()) report << "\n----- session.env -----\n" << mask(sessionEnv);
    std::string reportText = report.str();
    if (reportText.empty() || reportText.back() != '\n') reportText += '\n';

    std::ostringstream tags;
    tags << "{\"kind\":\"problem\",\"vr\":" << JsonString(vr);
    if (!gpu.empty()) tags << ",\"gpu\":" << JsonString(gpu);
    if (!driver.empty()) tags << ",\"driver\":" << JsonString(driver);
    tags << '}';
    const double timestamp =
        std::chrono::duration<double>(in.now.time_since_epoch()).count();
    char stamp[32];
    std::snprintf(stamp, sizeof(stamp), "%.3f", timestamp);
    // Nothing Sentry could place a player by: no user, no server name, and no IP address taken from
    // the request (the same as a crash report's event).
    std::ostringstream event;
    event << "{\"timestamp\":" << stamp << ",\"platform\":\"native\",\"level\":\"warning\",\"logger\":\"kartframe\""
          << ",\"release\":" << JsonString(release) << ",\"environment\":" << JsonString(environment)
          << ",\"message\":{\"formatted\":\"Problem report\"}"
          << ",\"tags\":" << tags.str()
          << ",\"contexts\":{\"os\":{\"name\":" << JsonString(osName.empty() ? "Linux" : osName)
          << ",\"version\":" << JsonString(osVersion) << ",\"build\":" << JsonString(osBuild) << '}'
          << ",\"gpu\":{\"name\":" << JsonString(gpu.empty() ? "unknown" : gpu) << ",\"version\":" << JsonString(driver) << '}'
          << ",\"app\":{\"app_name\":\"KartFrame\",\"app_version\":" << JsonString(version) << "}}"
          << ",\"fingerprint\":[\"problem-report\"," << JsonString(ReportId()) << ']'
          << ",\"user\":{\"geo\":{}}"
          << ",\"sdk\":{\"name\":\"kartframe.problem-report\",\"version\":\"1\",\"settings\":{\"infer_ip\":\"never\"}}}";
    const std::string eventText = event.str();

    if (gameLog.empty()) gameLog = "(no game log)\n";
    if (launchLog.empty()) launchLog = "(no launch log: the game was not started by kartframe.sh)\n";
    const std::pair<const char*, const std::string*> files[] = {
        {"report.txt", &reportText}, {"game-log.txt", &gameLog}, {"launch-log.txt", &launchLog}};
    std::string whatsSent;
    for (const auto& [name, text] : files) {
        whatsSent += std::string("----- ") + name + " -----\n" + *text + "\n";
    }
    whatsSent += "----- the event Sentry indexes -----\n" + eventText + "\n";
    result.summary = "Made " + when + " UTC.";

    bool written = true;
    for (const auto& [name, text] : files) written = WriteFile(dir / name, *text) && written;
    written = WriteFile(dir / "event.json", eventText) && written;
    written = WriteFile(dir / "summary.txt", result.summary + "\n") && written;
    written = WriteFile(dir / "whats-sent.txt", whatsSent) && written;
    if (!written) {
        result.error = "Couldn't write the report into " + PathText(dir) + ".";
        return result;
    }
    if (progress) progress->store(1.0f, std::memory_order_relaxed);
    result.whats_sent = std::move(whatsSent);
    result.ok = true;
    return result;
}

Outcome ReadOutcome(const std::filesystem::path& dir, std::string* event_id) {
    const std::string line = FirstLine(ReadHead(dir / "result", 256));
    if (line.rfind("sent", 0) == 0) {
        if (event_id) *event_id = FirstLine(line.substr(4));
        return Outcome::Sent;
    }
    if (line.rfind("failed", 0) == 0) return Outcome::Failed;
    return Outcome::None;
}

// ---- Flow ----

Flow::Setup Flow::FromEnvironment(const std::filesystem::path& app_data, const std::filesystem::path& config_file,
                                  bool vr) {
    const auto env = [](const char* name) {
        const char* value = std::getenv(name);
        return value ? std::string(value) : std::string();
    };
    Setup setup;
    const std::string dir = env("KARTFRAME_PROBLEM_DIR");
    setup.dir = dir.empty() ? app_data / "problem-report" : PathFromText(dir);
    setup.sendable = !dir.empty() && env("KARTFRAME_PROBLEM_SENDABLE") == "1";
#if defined(_WIN32)
    const unsigned long pid = static_cast<unsigned long>(_getpid());
#else
    const unsigned long pid = static_cast<unsigned long>(::getpid());
#endif
    const std::string suffix = "_pid" + std::to_string(pid);
    // The newest folder of this pid (an older run can have had the same pid).
    std::error_code ec;
    std::filesystem::file_time_type newest{};
    for (const auto& entry : std::filesystem::directory_iterator(app_data / "Logs", ec)) {
        const std::string name = PathText(entry.path().filename());
        if (name.size() > suffix.size() && name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0) {
            std::error_code timeEc;
            const auto written = std::filesystem::last_write_time(entry.path(), timeEc);
            if (setup.inputs.console_log.empty() || written > newest) {
                newest = written;
                setup.inputs.console_log = entry.path() / "console.log";
            }
        }
    }
    if (const std::string session = env("KARTFRAME_SESSION_DIR"); !session.empty()) {
        setup.inputs.session_dir = PathFromText(session);
    }
    if (const std::string app = env("KARTFRAME_APP_DIR"); !app.empty()) setup.inputs.app_dir = PathFromText(app);
    setup.inputs.config_file = config_file;
    setup.inputs.host = HostName();
    setup.inputs.vr = vr;
    setup.inputs.now = std::chrono::system_clock::now();
    return setup;
}

Flow::~Flow() {
    cancel_.store(true);
    Join();
}

void Flow::Join() {
    if (worker_.joinable()) worker_.join();
}

void Flow::SetStage(Stage stage) {
    view_.stage = stage;
    ++view_.version;
}

bool Flow::IsOpen() const {
    std::lock_guard lock(mutex_);
    return view_.stage != Stage::Closed;
}

Flow::View Flow::Get() const {
    std::lock_guard lock(mutex_);
    return view_;
}

void Flow::Open(Setup setup) {
    std::lock_guard lock(mutex_);
    if (view_.stage != Stage::Closed) return;
    if (worker_.joinable()) {
        // A canceled report still being made: the press after it is done counts.
        if (!worker_done_.load(std::memory_order_acquire)) return;
        worker_.join();
    }
    setup_ = std::move(setup);
    const unsigned version = view_.version;
    view_ = {};
    view_.version = version;
    view_.sendable = setup_.sendable;
    std::error_code ec;
    if (setup_.sendable && std::filesystem::is_regular_file(setup_.dir / "whats-sent.txt", ec) &&
        ReadOutcome(setup_.dir) == Outcome::Failed) {
        view_.kept = true;
        view_.whats_sent = ReadHead(setup_.dir / "whats-sent.txt", 4u << 20);
        view_.summary = FirstLine(ReadHead(setup_.dir / "summary.txt", 1024));
        SetStage(Stage::Ready);
        return;
    }
    cancel_.store(false);
    worker_done_.store(false);
    progress_.store(0.0f);
    SetStage(Stage::Preparing);
    worker_ = std::thread([this] {
        Prepared prepared = PrepareCancellable(setup_.inputs, setup_.dir, &progress_, &cancel_);
        prepared_ = std::move(prepared);
        worker_done_.store(true, std::memory_order_release);
    });
}

bool Flow::Send(std::chrono::steady_clock::time_point now) {
    std::lock_guard lock(mutex_);
    if (!setup_.sendable || (view_.stage != Stage::Ready && view_.stage != Stage::Failed)) return false;
    std::error_code ec;
    std::filesystem::remove(setup_.dir / "result", ec);
    const auto temporary = setup_.dir / "answer.tmp";
    if (!WriteFile(temporary, "send\n")) {
        view_.error = "Couldn't save your answer in " + PathText(setup_.dir) + ".";
        SetStage(Stage::Failed);
        return false;
    }
    std::filesystem::rename(temporary, setup_.dir / "answer", ec);
    if (ec) {
        view_.error = "Couldn't save your answer: " + ec.message();
        SetStage(Stage::Failed);
        return false;
    }
    view_.error.clear();
    sent_at_ = now;
    SetStage(Stage::Sending);
    return true;
}

void Flow::Cancel() {
    std::lock_guard lock(mutex_);
    if (view_.stage == Stage::Closed || view_.stage == Stage::Sending) return;
    if (view_.stage == Stage::Preparing) {
        cancel_.store(true);
        discard_when_done_ = true;
    } else {
        std::error_code ec;
        std::filesystem::remove_all(setup_.dir, ec);
    }
    view_.whats_sent.clear();
    SetStage(Stage::Closed);
}

void Flow::Close() {
    std::lock_guard lock(mutex_);
    if (view_.stage != Stage::Sent && view_.stage != Stage::Error) return;
    std::error_code ec;
    std::filesystem::remove_all(setup_.dir, ec);
    view_.whats_sent.clear();
    SetStage(Stage::Closed);
}

void Flow::Update(std::chrono::steady_clock::time_point now) {
    std::lock_guard lock(mutex_);
    if (worker_.joinable() && worker_done_.load(std::memory_order_acquire)) {
        worker_.join();
        if (discard_when_done_) {
            discard_when_done_ = false;
            std::error_code ec;
            std::filesystem::remove_all(setup_.dir, ec);
        } else if (view_.stage == Stage::Preparing) {
            view_.progress = 1.0f;
            if (prepared_.ok) {
                view_.summary = prepared_.summary;
                view_.whats_sent = std::move(prepared_.whats_sent);
                SetStage(Stage::Ready);
            } else {
                view_.error = prepared_.error;
                SetStage(Stage::Error);
            }
            prepared_ = {};
        }
    }
    if (view_.stage == Stage::Preparing) {
        const float progress = progress_.load(std::memory_order_relaxed);
        if (static_cast<int>(progress * 100.0f) != static_cast<int>(view_.progress * 100.0f)) {
            view_.progress = progress;
            ++view_.version;
        }
    }
    if (view_.stage == Stage::Sending) {
        std::string eventId;
        switch (ReadOutcome(setup_.dir, &eventId)) {
        case Outcome::Sent: {
            view_.event_id = eventId;
            std::error_code ec;
            std::filesystem::remove_all(setup_.dir, ec);
            SetStage(Stage::Sent);
            break;
        }
        case Outcome::Failed:
            view_.kept = false;
            SetStage(Stage::Failed);
            break;
        case Outcome::None: {
            // The wrapper takes the answer within a second when it watches the folder; one that is
            // still there long after means nobody does. A send itself gives up after 30 s
            // (crash-report.py), so no outcome by send_timeout means the wrapper is stuck. Either way
            // the report is kept like a failed send, and the page is never stuck on Sending.
            std::error_code ec;
            const bool waiting = std::filesystem::exists(setup_.dir / "answer", ec);
            if ((waiting && now - sent_at_ > setup_.pickup_timeout) || now - sent_at_ > setup_.send_timeout) {
                std::filesystem::remove(setup_.dir / "answer", ec);
                if (waiting) WriteFile(setup_.dir / "result", "failed\n");
                view_.error = waiting ? "The launcher didn't take the report." : "No answer from the launcher.";
                SetStage(Stage::Failed);
            }
            break;
        }
        }
    }
}

} // namespace problem_report
