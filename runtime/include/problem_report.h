// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

// System > Troubleshooting > Report a problem: a report of this session the player can send to
// Sentry, after Azahar VR's and Boto VR's Report a Problem. The game makes the report and shows all
// of it (See what's sent); it never sends anything itself. On Send report it writes "send" into the
// report folder, and the launch wrapper (frame/kartframe.sh) sends that one report with
// frame/tools/crash-report.py send, the sender crash reports already use, and writes the outcome
// back. Nothing goes without the press. A report whose send failed stays in the folder for another
// try, in this run or a later one.
//
// The report folder (KARTFRAME_PROBLEM_DIR) holds what crash-report.py send reads: event.json,
// report.txt, game-log.txt, launch-log.txt; and whats-sent.txt (all of it, as See what's sent shows
// it) and summary.txt. Then answer ("send", from the game), sending (the wrapper at work) and result
// ("sent <event id>" or "failed", from the wrapper).
namespace problem_report {

// frame/collect-logs.sh's masking, rule for rule and in its order: certificate and key blocks,
// tokens, email addresses, UUIDs, MAC, IPv6 and IPv4 addresses (not 127.x or 0.0.0.0), serial
// numbers and device ids, Wi-Fi network names, the host name in "Hostname set to", Steam ids,
// Steam userdata ids and the user name in /home paths. `host` (this machine's name) becomes <host>
// first, unless it is shorter than 3 letters or one of SteamOS's own names. Lines are masked one
// at a time (a value on the line after its key is not seen as that key's).
std::string Mask(std::string_view text, std::string_view host);

// This machine's host name, as `hostname` prints it for collect-logs.sh ("" when there is none).
std::string HostName();

// What a report is made of.
struct Inputs {
    std::filesystem::path console_log; // the game's console.log of this run
    std::filesystem::path session_dir; // the wrapper's session folder: launch.log, session.env ("" none)
    std::filesystem::path config_file; // Config.toml
    std::filesystem::path app_dir;     // the program folder: VERSION, tools/build-commit ("" none)
    std::filesystem::path os_release = "/etc/os-release";
    std::string host;                  // masked as <host>
    bool vr = true;                    // OpenXR runs (else desktop)
    std::chrono::system_clock::time_point now;
};

struct Prepared {
    bool ok = false;
    std::string error;      // why not, for the player
    std::string summary;    // one line: "Made 2026-12-09 14:02 UTC."
    std::string whats_sent; // everything that would go
};

// Makes the report in `dir` (made when missing; what was there is removed first). `progress`
// (0 to 1) moves as the logs are masked.
Prepared Prepare(const Inputs& in, const std::filesystem::path& dir, std::atomic<float>* progress = nullptr);
// The same; stops early (ok false) once `cancel` is set.
Prepared PrepareCancellable(const Inputs& in, const std::filesystem::path& dir, std::atomic<float>* progress,
                            const std::atomic<bool>* cancel);

// The outcome the wrapper wrote: none yet, "sent <event id>" or "failed".
enum class Outcome { None, Sent, Failed };
Outcome ReadOutcome(const std::filesystem::path& dir, std::string* event_id = nullptr);

// "release" and "environment" of the event: kartframe@<VERSION> and production, or
// kartframe@<tools/build-commit> (else kartframe@unknown) and development. As crash-report.py.
std::pair<std::string, std::string> Release(const std::filesystem::path& app_dir);

// JSON string escaping (the quotes included).
std::string JsonString(std::string_view text);

// The flow behind the page: make the report (on a thread of its own), see it, send it (through the
// wrapper), and the outcome. The page calls Update each frame and reads Get.
class Flow {
public:
    enum class Stage { Closed, Preparing, Ready, Sending, Sent, Failed, Error };

    struct Setup {
        std::filesystem::path dir; // the report folder
        bool sendable = false;     // the wrapper sends (it found a DSN and watches the folder)
        Inputs inputs;
        // How long an answer may wait for the wrapper to take it before the send counts as failed.
        std::chrono::milliseconds pickup_timeout{15000};
        // How long a send may take, all told, before it counts as failed (crash-report.py gives up after 30 s).
        std::chrono::milliseconds send_timeout{90000};
    };

    struct View {
        Stage stage = Stage::Closed;
        bool sendable = false;
        bool kept = false;      // a report from an earlier try that was not sent
        float progress = 0.0f;  // Preparing: 0 to 1
        std::string summary;
        std::string whats_sent;
        std::string event_id;   // Sent
        std::string error;      // Error, or why a send failed
        unsigned version = 0;   // changes whenever any of the above does
    };

    Flow() = default;
    Flow(const Flow&) = delete;
    Flow& operator=(const Flow&) = delete;
    ~Flow();

    // Report a problem: shows the kept report when the last send failed, else makes a new one.
    // Nothing when already open.
    void Open(Setup setup);
    // Send report: writes the answer for the wrapper. Only when Ready or Failed and sendable.
    bool Send(std::chrono::steady_clock::time_point now);
    // Cancel: removes the report and closes. Not while sending.
    void Cancel();
    // OK after Report sent: closes.
    void Close();
    // Each frame: takes the made report from the thread, and the wrapper's outcome.
    void Update(std::chrono::steady_clock::time_point now);
    View Get() const;
    bool IsOpen() const;

    // The game's setup: the folder and the send from the wrapper's environment (KARTFRAME_PROBLEM_DIR,
    // KARTFRAME_PROBLEM_SENDABLE=1, KARTFRAME_SESSION_DIR, KARTFRAME_APP_DIR; the wrapper never passes
    // the DSN), this run's console.log from <app_data>/Logs/*_pid<this process>/. Without the
    // wrapper the report goes into <app_data>/problem-report and there is no Send report.
    static Setup FromEnvironment(const std::filesystem::path& app_data, const std::filesystem::path& config_file,
                                 bool vr);

private:
    void Join();
    void SetStage(Stage stage);

    mutable std::mutex mutex_;
    View view_;
    Setup setup_;
    std::thread worker_;
    std::atomic<bool> worker_done_{false};
    std::atomic<float> progress_{0.0f};
    std::atomic<bool> cancel_{false};
    bool discard_when_done_ = false; // canceled while the report was being made
    Prepared prepared_;
    std::chrono::steady_clock::time_point sent_at_{};
};

} // namespace problem_report
