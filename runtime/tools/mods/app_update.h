#pragma once
// The app updater: KartFrame's own new releases, from GitHub, installed by the new release's install.sh while the
// game runs; the game's System tab shows it (vr/mods_page.h, kf::mods::Update) and restarts into it.
//
//   kartframe-mods app-update check [--if-due]   asks GitHub for the latest release (--if-due: only when the last
//                                                answer is a day old; kartframe.sh, at each start) and writes
//                                                update/status.toml
//   kartframe-mods app-update status [--write]   what status.toml says (JSON), or writes it (no network)
//   kartframe-mods app-update install            downloads, checks and installs the newer release (a detached job)
//   kartframe-mods app-update cancel             stops it, while it downloads, checks or unpacks
//   kartframe-mods app-update job                the install in the foreground (what the detached job runs)
//
// The design follows Boto VR's updater (Source/Core/Core/SelfUpdate): one unauthenticated GET of
// /repos/simplysanatori/KartFrame/releases/latest at most once a day, with an opt-out; drafts and pre-releases
// never offered; never an older or equal version; the asset picked by its exact name; every download checked
// against a SHA-256 before it is used; Steam's library left alone (install.sh with KARTFRAME_SKIP_STEAM=1). What
// is KartFrame's own: it installs while the game runs (install.sh only ever renames files into place), a
// hard-link snapshot of the program folder undoes a failed install, and the menu's Restart now starts the new one.
//
// Layout under $KARTFRAME_HOME/update/: state.json (the last answer: when, which release), status.toml (what the
// game shows), job.json, job.log and progress ("<percent> <stage> <text>") while a job runs, error after a failed
// one, download/ (the tarball), stage/ (it unpacked), app-before/ (the snapshot) and installing (the job's pid
// while install.sh runs; kartframe.sh undoes an update that was cut off then).
//
// Test hooks: KARTFRAME_UPDATE_API (the releases/latest address; with KARTFRAME_MODS_TEST_ORIGIN, a loopback
// server), KARTFRAME_UPDATE_NOW (Unix time, for the once-a-day rule).

#include "mods_json.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace kf::modstool::update {

namespace fs = std::filesystem;

constexpr const char* kRepo = "simplysanatori/KartFrame";
constexpr int64_t kCheckEverySeconds = 24 * 60 * 60;

// ---- versions ---------------------------------------------------------------------------------------------

/// [v]X.Y.Z with an optional -pre-release (+build is ignored); numbers of up to 9 digits, no leading zeros.
struct Version {
    long major = 0, minor = 0, patch = 0;
    std::string pre; ///< empty: a release
};
std::optional<Version> ParseVersion(const std::string& text);
/// <0, 0, >0. A release is newer than its own pre-releases.
int Compare(const Version& a, const Version& b);
/// latest is a release (no pre-release part) newer than installed. False when either does not parse.
bool IsNewer(const std::string& latest, const std::string& installed);

// ---- the release ------------------------------------------------------------------------------------------

/// kartframe-<version>-linux-arm64.tar.gz, what frame/release.sh makes.
std::string AssetName(const std::string& version);

struct Asset {
    std::string name, url;
    uint64_t size = 0;
    std::string digest; ///< GitHub's "sha256:<hex>" for the asset, as lowercase hex; empty when it gave none
};

struct Release {
    std::string tag, version, page;
    Asset package;  ///< kartframe-<version>-linux-arm64.tar.gz
    Asset checksum; ///< <package>.sha256 (release.sh writes it); name empty when the release has none
};

/// GitHub's answer for releases/latest. Empty (why says it) for a draft or pre-release, a reply without those
/// flags, a tag that is not X.Y.Z, no package asset, or one whose address or name is not one the updater uses.
std::optional<Release> ParseRelease(const std::string& json, std::string* why = nullptr);

/// The SHA-256 a .sha256 file names for asset: "<hex>  <name>" (sha256sum; "*name" and "./name" too) or a lone
/// "<hex>". Lowercase hex, empty when there is none for it.
std::string Sha256For(const std::string& text, const std::string& asset);

/// The SHA-256 the download must have: GitHub's digest and the .sha256 file's, which must agree when both are
/// there. Throws ModError when there is neither or they differ.
std::string ExpectedSha256(const Release& release, const std::string& checksumText);

/// The unpacked size of a .tar.gz of size compressed bytes whose gzip trailer says isize (the size mod 2^32):
/// the smallest isize + k * 2^32 that is at least the compressed size.
uint64_t UnpackedSize(uint64_t compressed, uint32_t isize);

/// The free space an install needs, from the download's size: the tarball, its unpacked copy (estimated at
/// kUnpackFactor times the tarball until the tarball is here and its trailer says), and a margin.
constexpr uint64_t kUnpackFactor = 3;
constexpr uint64_t kSpaceMargin = 256ull << 20;
uint64_t SpaceNeeded(uint64_t download, uint64_t unpacked = 0);

// ---- the state machine ------------------------------------------------------------------------------------

/// Boto VR's phases (Release.h), with KartFrame's install-while-running steps (Installing, Refreshing) and a
/// restart instead of an install at exit (Ready).
enum class Phase { Idle, Checking, Current, Available, Downloading, Verifying, Unpacking, Installing, Refreshing, Ready };
enum class Failure { None, NotChecked, NotDownloaded, NotInstalled };

const char* PhaseName(Phase phase);
/// The progress bar, 0-100, never back: Downloading 0-50, Verifying 51, Unpacking 52-60, Installing 60-65,
/// Refreshing 65-99 (setup.sh's own lines, KARTFRAME_PROGRESS_RANGE), Ready 100.
int PercentFor(Phase phase, double fraction);
constexpr int kRefreshFrom = 65, kRefreshTo = 99;

/// Each step only from the one before it; a refused step changes nothing and returns false.
class Machine {
public:
    Phase phase() const { return phase_; }
    Failure failure() const { return failure_; }
    int failures() const { return failures_; }
    const std::string& version() const { return version_; }

    bool BeginCheck();
    bool EndCheck(const std::optional<std::string>& newer); ///< nullopt: nothing newer
    bool CheckFailed();                                     ///< back to Idle, failure NotChecked
    bool Start();                                           ///< Available -> Downloading
    bool Downloaded();                                      ///< -> Verifying
    bool Verified();                                        ///< -> Unpacking
    bool Unpacked();                                        ///< -> Installing
    bool Installed();                                       ///< install.sh copied: -> Refreshing
    bool Refreshed();                                       ///< -> Ready (restart to use it)
    bool Fail(Failure why);                                 ///< any working phase -> Available, counted
    bool Cancel();                                          ///< Downloading, Verifying, Unpacking -> Available
    bool Cancellable() const;

private:
    Phase phase_ = Phase::Idle;
    Failure failure_ = Failure::None;
    int failures_ = 0;
    std::string version_;
};

// ---- the helper's commands ------------------------------------------------------------------------------

struct Paths {
    fs::path home, dir, app; ///< $KARTFRAME_HOME, $KARTFRAME_HOME/update, the program folder
};
Paths CurrentPaths();

/// The installed version (the program folder's VERSION), empty for a development install (no updates then).
std::string InstalledVersion(const fs::path& app);

/// One request to GitHub; writes state.json and status.toml. Returns false (reason in status.toml) when it
/// could not ask. ifDue: nothing when the last answer is less than a day old.
bool Check(bool ifDue);
/// status.toml from state.json, without the network.
void WriteStatus();
Json StatusJson();
/// Starts the install job (detached); throws ModError when it cannot.
void StartInstall();
/// The install itself; 0 done, 1 failed (update/error written).
int RunInstall();
void Cancel();

int Main(const std::vector<std::string>& args);

} // namespace kf::modstool::update
