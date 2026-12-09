// Report a problem (runtime/include/problem_report.h): the masking against collect-logs.sh's rules,
// the report a session makes, and the flow behind the page (nothing is answered before Send report,
// the wrapper's outcome, a failed send kept for another try, a wrapper that never takes it).
//
//   mkw_problem_report_tests                 the unit tests
//   mkw_problem_report_tests mask FILE       prints FILE masked with this machine's host name
//   mkw_problem_report_tests game MODE       a stand-in game for frame/test-wrapper-problem-report.sh:
//                                            look, keep or send (see RunGame)
#include "problem_report.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <thread>

#if !defined(_WIN32)
#include <unistd.h>
#endif

namespace fs = std::filesystem;
using problem_report::Flow;

namespace {
int g_failures = 0;

void Check(bool condition, const std::string& what) {
    std::cout << (condition ? "ok   " : "FAIL ") << what << '\n';
    if (!condition) ++g_failures;
}

void Write(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

std::string Read(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(file), {});
}

bool Has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

std::string M(const std::string& text) { return problem_report::Mask(text, "kartbox"); }

void TestMask() {
    Check(M("peer 203.0.113.20 port 80") == "peer <ip> port 80", "IPv4 address masked");
    Check(M("listen 127.0.0.1 and 0.0.0.0") == "listen 127.0.0.1 and 0.0.0.0", "loopback and 0.0.0.0 kept");
    Check(M("wlan0 aa:bb:cc:dd:ee:0f up") == "wlan0 <mac> up", "MAC address masked");
    Check(M("addr fe80::1c2b:3a4d:5e6f:7a8b") == "addr <ipv6>", "IPv6 address masked");
    Check(M("mail kart.fan@example.com now") == "mail <email> now", "email address masked");
    Check(M("unit dbus@" "org.service") == "unit dbus@" "org.service", "systemd unit names are not email addresses");
    Check(M("id 123e4567-e89b-12d3-a456-426614174000") == "id <uuid>", "UUID masked");
    Check(M("serial_number=ABC123XYZ") == "serial_number=<serial>", "serial number masked");
    Check(M("ro.boot.device_id: 77aa") == "ro.boot.device_id: <serial>", "device id masked");
    Check(M("connected to SSID: \"Home Wifi\"") == "connected to SSID: <ssid>", "Wi-Fi network name masked");
    Check(M("Hostname set to <frame-of-kart>") == "Hostname set to <host>", "systemd host name line masked");
    Check(M("steam 76561198012345678") == "steam <steamid>", "Steam id masked");
    Check(M("userdata/4242/config") == "userdata/<id>/config", "Steam userdata id masked");
    Check(M("/home/someone/.local/share/KartFrame") == "/home/<user>/.local/share/KartFrame", "user name in /home masked");
    Check(M("token ghp_" "abcdefghijklmnopqrstuvwxyz0123") == "token <token>", "GitHub token masked");
    Check(M("a\n-----BEGIN PRIVATE KEY-----\nMIIB\nxyz\n-----END PRIVATE KEY-----\nb") == "a\n<pem removed>\nb",
          "key block masked across lines");
    Check(M("on kartbox, kartboxes") == "on <host>, kartboxes", "host name masked as a whole word only");
    Check(problem_report::Mask("on steamdeck", "steamdeck") == "on steamdeck", "SteamOS's own host names kept");
    const std::string long_line(5000, 'x');
    const std::string cut = M(long_line + " 198.51.100.1");
    Check(cut.size() < 4200 && Has(cut, "[line cut at 4096 characters]") && !Has(cut, "198.51.100.1"),
          "a line over 4096 characters is cut, the rest never goes");
    Check(M("to: a@example.com\tb@example.org") == "to: <email>\t<email>", "email addresses either side of a tab");
    Check(M(std::string(600, 'w') + "@example.com and") == "<email> and", "an address run over 512 characters goes whole");
    Check(problem_report::JsonString("a\"b\\c\nd\x01") == "\"a\\\"b\\\\c\\nd\\u0001\"", "JSON escaping");
}

fs::path Fixture(const fs::path& root) {
    fs::remove_all(root);
    Write(root / "Logs" / "mkw_1_pid1" / "console.log",
          "[runtime] start\n  Device: Adreno (TM) 830\n  Driver: Turnip Mesa 25.2\n"
          "[net] peer 203.0.113.20 from /home/someone/games\n[net] mac aa:bb:cc:dd:ee:0f\n");
    Write(root / "session" / "launch.log", "12:00:00 KartFrame wrapper on kartbox, user kart.fan@example.com\n");
    Write(root / "session" / "session.env", "KARTFRAME_PACING=auto\n");
    Write(root / "Config.toml", "[vr]\nenabled = true\nlast_folder = \"/home/someone/Games\"\n");
    Write(root / "app" / "VERSION", "1.2.3\n");
    Write(root / "os-release", "NAME=\"SteamOS\"\nVERSION_ID=3.8\nBUILD_ID=20261201\n");
    return root;
}

problem_report::Inputs FixtureInputs(const fs::path& root) {
    problem_report::Inputs in;
    in.console_log = root / "Logs" / "mkw_1_pid1" / "console.log";
    in.session_dir = root / "session";
    in.config_file = root / "Config.toml";
    in.app_dir = root / "app";
    in.os_release = root / "os-release";
    in.host = "kartbox";
    in.vr = true;
    in.now = std::chrono::system_clock::time_point(std::chrono::seconds(1796824800));
    return in;
}

void TestPrepare(const fs::path& base) {
    const fs::path root = Fixture(base / "prepare");
    const fs::path dir = root / "problem-report";
    Write(dir / "answer", "send\n"); // left from before: a new report starts empty
    std::atomic<float> progress{0.0f};
    const auto prepared = problem_report::Prepare(FixtureInputs(root), dir, &progress);
    Check(prepared.ok, "a report is made");
    Check(progress.load() == 1.0f, "the progress ends at 100%");
    Check(!fs::exists(dir / "answer"), "a new report has no answer: nothing is sent by making it");
    for (const char* name : {"report.txt", "game-log.txt", "launch-log.txt", "event.json", "whats-sent.txt", "summary.txt"}) {
        Check(fs::is_regular_file(dir / name), std::string("the report has ") + name);
    }
    std::string all;
    for (const auto& entry : fs::directory_iterator(dir)) all += Read(entry.path());
    Check(!Has(all, "203.0.113.20") && !Has(all, "aa:bb:cc:dd:ee:0f") && !Has(all, "someone") &&
              !Has(all, "kart.fan@example.com") && !Has(all, "kartbox"),
          "no address, user name, email or host name anywhere in the report");
    const std::string report = Read(dir / "report.txt");
    Check(Has(report, "KartFrame: 1.2.3 (kartframe@1.2.3, production)"), "the version from VERSION");
    Check(Has(report, "GPU: Adreno (TM) 830, driver Turnip Mesa 25.2"), "the GPU and driver from the game's log");
    Check(Has(report, "System: SteamOS 3.8 20261201"), "the system from os-release");
    Check(Has(report, "----- Config.toml -----") && Has(report, "/home/<user>/Games"), "Config.toml, masked");
    Check(Has(report, "KARTFRAME_PACING=auto"), "session.env");
    const std::string event = Read(dir / "event.json");
    Check(Has(event, "\"release\":\"kartframe@1.2.3\"") && Has(event, "\"environment\":\"production\""), "the event's release");
    Check(Has(event, "\"infer_ip\":\"never\"") && Has(event, "\"user\":{\"geo\":{}}"), "the event asks for no IP and no place");
    Check(Has(event, "\"kind\":\"problem\""), "the event is tagged a problem report");
    Check(Has(event, "\"fingerprint\":[\"problem-report\",\""), "each report is an issue of its own in Sentry");
    const std::string sent = Read(dir / "whats-sent.txt");
    Check(sent == prepared.whats_sent, "See what's sent is whats-sent.txt");
    Check(Has(sent, "----- report.txt -----") && Has(sent, "----- game-log.txt -----") &&
              Has(sent, "----- launch-log.txt -----") && Has(sent, "----- the event Sentry indexes -----"),
          "See what's sent has every file and the event");
    Check(Has(sent, "[net] peer <ip> from /home/<user>/games"), "the game's log, masked");

    Write(root / "app2" / "tools" / "build-commit", "abc1234\n");
    const auto dev = problem_report::Release(root / "app2");
    Check(dev.first == "kartframe@abc1234" && dev.second == "development", "a development build's release");
    Check(problem_report::Release({}).first == "kartframe@unknown", "no program folder: unknown");
}

bool WaitFor(Flow& flow, Flow::Stage stage, int ms = 20000) {
    for (int i = 0; i < ms / 10; ++i) {
        flow.Update(std::chrono::steady_clock::now());
        if (flow.Get().stage == stage) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

void TestFlow(const fs::path& base) {
    const fs::path root = Fixture(base / "flow");
    const fs::path dir = root / "problem-report";
    Flow::Setup setup;
    setup.dir = dir;
    setup.inputs = FixtureInputs(root);

    {
        Flow flow;
        setup.sendable = false;
        flow.Open(setup);
        Check(flow.Get().stage == Flow::Stage::Preparing || flow.Get().stage == Flow::Stage::Ready, "Report a problem makes a report");
        Check(WaitFor(flow, Flow::Stage::Ready), "the report is ready");
        Check(!flow.Get().whats_sent.empty(), "See what's sent has the report");
        Check(!flow.Send(std::chrono::steady_clock::now()), "no Send report without the wrapper");
        Check(!fs::exists(dir / "answer"), "nothing answered");
        flow.Cancel();
        Check(flow.Get().stage == Flow::Stage::Closed && !fs::exists(dir), "Cancel removes the report");
    }
    setup.sendable = true;
    {
        Flow flow;
        flow.Open(setup);
        Check(WaitFor(flow, Flow::Stage::Ready), "sendable: the report is ready");
        Check(!fs::exists(dir / "answer"), "ready, seen, and still nothing answered");
        Check(flow.Send(std::chrono::steady_clock::now()), "Send report");
        Check(Read(dir / "answer") == "send\n" && flow.Get().stage == Flow::Stage::Sending, "the answer for the wrapper");
        flow.Update(std::chrono::steady_clock::now());
        Check(flow.Get().stage == Flow::Stage::Sending, "sending until the wrapper answers");
        flow.Cancel();
        Check(flow.Get().stage == Flow::Stage::Sending, "no Cancel while sending");
        fs::remove(dir / "answer");
        Write(dir / "result", "failed\n");
        Check(WaitFor(flow, Flow::Stage::Failed), "the wrapper's failure is shown");
        Check(fs::is_regular_file(dir / "whats-sent.txt") && fs::is_regular_file(dir / "event.json"), "a failed report is kept");
    }
    {
        Flow flow; // a later run
        flow.Open(setup);
        const auto view = flow.Get();
        Check(view.stage == Flow::Stage::Ready && view.kept && !view.whats_sent.empty(), "the kept report is offered again");
        Check(!fs::exists(dir / "answer"), "offered, not sent");
        Check(flow.Send(std::chrono::steady_clock::now()) && !fs::exists(dir / "result"), "Send report again clears the old outcome");
        fs::remove(dir / "answer");
        Write(dir / "result", "sent 0123456789abcdef\n");
        Check(WaitFor(flow, Flow::Stage::Sent) && flow.Get().event_id == "0123456789abcdef", "sent, with Sentry's event id");
        Check(!fs::exists(dir), "a sent report is removed");
        flow.Close();
        Check(!flow.IsOpen(), "OK closes the page");
    }
    {
        Flow flow; // nobody takes the answer
        setup.pickup_timeout = std::chrono::milliseconds(0);
        flow.Open(setup);
        Check(WaitFor(flow, Flow::Stage::Ready) && !flow.Get().kept, "after a send, a new report");
        const auto start = std::chrono::steady_clock::now();
        flow.Send(start);
        flow.Update(start + std::chrono::milliseconds(1));
        Check(flow.Get().stage == Flow::Stage::Failed && !fs::exists(dir / "answer"), "an answer nobody takes: failed, taken back");
        Check(problem_report::ReadOutcome(dir) == problem_report::Outcome::Failed, "and kept for another try");
        flow.Cancel();
    }
    {
        Flow flow; // the wrapper took the answer and never answers
        setup.pickup_timeout = std::chrono::milliseconds(15000);
        setup.send_timeout = std::chrono::milliseconds(50);
        flow.Open(setup);
        Check(WaitFor(flow, Flow::Stage::Ready), "another report");
        const auto start = std::chrono::steady_clock::now();
        flow.Send(start);
        fs::rename(dir / "answer", dir / "sending");
        flow.Update(start + std::chrono::milliseconds(10));
        Check(flow.Get().stage == Flow::Stage::Sending, "the wrapper is sending");
        flow.Update(start + std::chrono::milliseconds(100));
        Check(flow.Get().stage == Flow::Stage::Failed, "no outcome in time: failed, never stuck on Sending");
        fs::remove(dir / "sending");
        flow.Cancel();
        setup.send_timeout = std::chrono::milliseconds(90000);
    }
    {
        Flow flow; // Cancel while the report is made
        flow.Open(setup);
        flow.Cancel();
        Check(flow.Get().stage == Flow::Stage::Closed, "Cancel while making it closes at once");
        for (int i = 0; i < 400; ++i) {
            flow.Update(std::chrono::steady_clock::now());
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        Check(!fs::exists(dir / "whats-sent.txt"), "and what was made is removed");
    }
}

// A stand-in game under frame/kartframe.sh (KARTFRAME_EXE). It writes FAKE_CONSOLE as this run's
// console.log under $KARTFRAME_HOME/UserData/Logs, then does what the page does:
//   look  Report a problem, See what's sent, Cancel
//   keep  Report a problem, then quits with the page open
//   send  Report a problem (the kept report when the last send failed), Send report, waits for the outcome
// It writes what it saw into $KARTFRAME_HOME/game-out.txt and the report into game-whats-sent.txt.
int RunGame(const std::string& mode) {
    const char* home = std::getenv("KARTFRAME_HOME");
    if (!home) return 2;
    const fs::path app_data = fs::path(home) / "UserData";
#if defined(_WIN32)
    const std::string pid = "0";
#else
    const std::string pid = std::to_string(::getpid());
#endif
    const char* console = std::getenv("FAKE_CONSOLE");
    Write(app_data / "Logs" / ("mkw_1_pid" + pid) / "console.log", console ? Read(console) : std::string("[runtime] up\n"));
    Flow flow;
    flow.Open(Flow::FromEnvironment(app_data, app_data / "Config.toml", true));
    std::ofstream out(fs::path(home) / "game-out.txt", std::ios::app);
    const bool ready = WaitFor(flow, Flow::Stage::Ready);
    const auto view = flow.Get();
    out << "mode " << mode << " ready " << ready << " sendable " << view.sendable << " kept " << view.kept << '\n';
    Write(fs::path(home) / "game-whats-sent.txt", view.whats_sent);
    if (mode == "look") {
        flow.Cancel();
        std::this_thread::sleep_for(std::chrono::seconds(2)); // the wrapper's watcher gets its turns
    } else if (mode == "send" && !view.sendable) {
        out << "outcome not-offered\n";
    } else if (mode == "send") {
        flow.Send(std::chrono::steady_clock::now());
        for (int i = 0; i < 900; ++i) {
            flow.Update(std::chrono::steady_clock::now());
            const auto stage = flow.Get().stage;
            if (stage == Flow::Stage::Sent || stage == Flow::Stage::Failed) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        const auto end = flow.Get();
        out << "outcome " << (end.stage == Flow::Stage::Sent ? "sent " + end.event_id : end.stage == Flow::Stage::Failed ? "failed" : "none") << '\n';
    }
    return 0;
}
} // namespace

int main(int argc, char** argv) {
    if (argc == 3 && std::string(argv[1]) == "mask") {
        std::cout << problem_report::Mask(Read(argv[2]), problem_report::HostName());
        return 0;
    }
    if (argc == 3 && std::string(argv[1]) == "game") return RunGame(argv[2]);
    const fs::path base = fs::temp_directory_path() / "kf-problem-report-tests";
    fs::remove_all(base);
    TestMask();
    TestPrepare(base);
    TestFlow(base);
    fs::remove_all(base);
    std::cout << (g_failures ? "FAILED: " : "all passed") << (g_failures ? std::to_string(g_failures) : "") << '\n';
    return g_failures ? 1 : 0;
}
