#pragma once
// kartframe-mods: the Mods page's helper. It installs, updates and removes Pulsar packs (Retro Rewind,
// Mario Kart Wii Deluxe, ...) and picks which game starts. The game runs it (vr/mods_page.cpp); nothing
// here is needed to play the base game.
//
//   kartframe-mods catalog                     the packs KartFrame can build (JSON)
//   kartframe-mods status [--write]            every pack's state, version, edition and progress (JSON);
//                                              --write: mods/status.toml instead, with this run's one
//                                              catalogue fetch (kartframe.sh, at each start)
//   kartframe-mods install <id> [--edition E]  download, check and build a pack (a detached job)
//   kartframe-mods add <id> <file> [--edition E]
//                                              the same from my own file: a Riivolution zip or folder, or
//                                              my own disc image (only the pack's files are kept)
//   kartframe-mods update <id>                 newer pack files; a new Code.pul is built again
//   kartframe-mods rebuild <id>                the installed pack built for the installed kit after an app update
//                                              (a job; no download; usually only the link, setup.sh decides)
//   kartframe-mods remove <id>                 deletes mods/<id> (saves stay in mod-saves/<id>)
//   kartframe-mods select <id|base>            which game starts next (kartframe.sh reads it)
//   kartframe-mods cancel <id>                 stops a running job
//   kartframe-mods job <action> <id> [--edition E] [--file F]
//                                              runs a job in the foreground (what the detached job runs)
//   kartframe-mods app-update ...              KartFrame's own updates (app_update.h)
//   kartframe-mods art-title ...               the library art's logo, which art.py puts on at install (art_title.h)
//
// Exit status: 0 done (or the job started), 1 failed with the reason on the pack's row (mods/<id>/error and
// status.toml), 2 bad arguments, 3 refused without a row change (a job for the pack already runs).
//
// Layout under $KARTFRAME_HOME/mods/<id>/: profile.yml (the pack descriptor setup.sh --profile reads),
// state.json (what is installed), sd/ (the pack, as on a Riivolution SD card), build/ and bin/ (setup.sh; a
// build made while the pack's game ran waits in bin.next/ until kartframe.sh swaps it in at the next start),
// progress ("<percent> <stage> <text>") and job.json while a job runs, error after a failed one. The pack's
// Riivolution save folder is a link to $KARTFRAME_HOME/mod-saves/<id>, so removing a pack keeps its saves.
//
// The catalogue is the shared GameCube/Wii list (simplysanatori/gc-wii-game-fixes, catalog/mods.json): the
// copy in the app's mods/catalog.json and one live fetch per run. KartFrame lists the packs of its top-level
// native.kartframe block, which name their editions' entries. Pack files are only ever downloaded from where
// the catalogue's entries point; KartFrame never bundles or hosts them, and never downloads disc images.
// Downloads are untrusted data: unpacked with path checks into their own empty folder, never executed.
//
// Paths: KARTFRAME_HOME (default ~/.local/share/KartFrame), KARTFRAME_APP (the program folder; kartframe.sh
// sets it, else the folder above kit/bin), KARTFRAME_MODS_CATALOG (default <app>/mods/catalog.json),
// KARTFRAME_SETUP (default <app>/setup.sh), KARTFRAME_KIT (default <app>/kit), KARTFRAME_NODTOOL,
// KARTFRAME_CACHE, KARTFRAME_CATALOG_URL, KARTFRAME_MODS_OFFLINE=1 (no live catalogue).

#include "mods_json.h"
#include "mods_net.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace kf::modstool {

namespace fs = std::filesystem;

struct Paths {
    fs::path home, mods, saves, app, catalog, kit, setup;
};
/// Read from the environment on each call (the tests change it).
Paths CurrentPaths();

bool ValidId(const std::string& id);

struct Edition {
    std::string id, name, tooltip, format;
    int64_t size = 0;
    Json install;         ///< {"type": "https"|"gdrive"|"retro_rewind_feed"|"link", ...}
    std::string version;  ///< empty: none (Retro Rewind's is the feed's)
    std::string entry;    ///< the catalogue entry it comes from, empty for add-from-file only
    std::string release;  ///< the entry's release (version, else updated): a newer one offers Update
    std::string sha256;   ///< the entry's checksum, when it has one
    Json layout;
    std::string InstallType() const { return install.Str("type"); }
};

struct Pack {
    std::string id, name, homepage, link, linkLabel, status, product;
    Json online;
    std::vector<Edition> editions;
    const Edition* FindEdition(const std::string& id) const;
};

using Catalog = std::vector<Pack>;
const Pack* FindPack(const Catalog& catalog, const std::string& id);

/// The KartFrame packs: the bundled copy as the floor, the live list (one fetch per run, else its cached
/// copy) replacing entries and packs by id.
Catalog LoadCatalog(bool live = true);
/// Forgets this run's fetch (tests).
void ResetLiveCatalog();
std::optional<Pack> ParsePack(const Json& native, const std::map<std::string, Json>& entries);
Json CatalogJson(const Catalog& catalog);

struct CodeInfo {
    uint32_t code = 0, bss = 0;
    int kamek = 0;
};
/// Code.pul parses (Kamek v2/v3, combined or raw), has a PAL chunk, and the code fits the module window.
CodeInfo CheckCodePul(const fs::path& path);

/// "1.2 of 5.6 GB", "40 of 940 MB".
std::string OfText(uint64_t done, uint64_t total);
/// "Downloading · 1.2 of 5.6 GB", or "Downloading" without a total.
std::string DownloadText(uint64_t done, uint64_t total);
/// mods/<id>/progress: "<percent> <stage> <text>".
void Progress(const std::string& id, int percent, const std::string& stage, const std::string& text);

std::vector<long> VersionKey(const std::string& text);

/// Extracts the members keep() maps to a path (nullopt skips one) into dest: no links, no absolute paths,
/// nothing outside dest. Returns the number of files written.
size_t ExtractZip(const fs::path& archive, const fs::path& dest,
                  const std::function<std::optional<std::string>(const std::string&)>& keep,
                  const std::function<void(uint64_t, uint64_t)>& progress = {});
/// A Riivolution zip: the folders the pack's XML uses, never the Riivolution app (apps/).
void UnpackArchive(const std::string& id, const Edition& edition, const fs::path& archive, const fs::path& sd);

void WriteDescriptor(const Pack& pack, const Edition& edition, const std::string& version);
void LinkSaves(const std::string& id, const fs::path& sd);

/// How a pack's build (setup.sh --profile: the translator and the compiles) runs. With the game running it
/// keeps out of the game's way: idle priority (SCHED_IDLE, else nice 19), off CPU 7 (the Frame's X4 core, the
/// game thread's), 2 translator threads and 1 compile job. Without the game, as setup.sh chooses.
struct BuildPolicy {
    bool gameRunning = false;
    std::vector<int> cpus;  ///< the CPUs it may use; empty: unchanged
    int threads = 0;        ///< KARTFRAME_THREADS; 0: unset (setup.sh's default)
    int jobs = 0;           ///< KARTFRAME_JOBS; 0: unset
};
/// allowed: the CPUs the job may use now. CPU 7 is left out only when another CPU remains.
BuildPolicy ChooseBuildPolicy(bool gameRunning, const std::vector<int>& allowed);
/// A game (a process named kartframe) runs; KARTFRAME_MODS_GAME_RUNNING=0/1 says so instead (tests, and
/// kartframe.sh for a rebuild it starts just before the game).
bool GameRunning();
/// In the build's own process before setup.sh starts: the priority and CPUs, and a line for build.log that says
/// what was chosen (and whether SCHED_IDLE was refused, nice 19 then).
std::string ApplyBuildPolicy(const BuildPolicy& policy);

/// The work of install/add/update/remove; 0 done, 1 failed (mods/<id>/error written).
int RunJob(const std::string& action, const std::string& id, const std::string& edition, const std::string& file);

/// Starts RunJob in a detached child (its own session, so closing the game does not stop it) and returns
/// once job.json names it. Throws ModError when it cannot start.
int StartJob(const std::string& action, const std::string& id, const std::string& edition, const std::string& file);

/// The running job of a pack (job.json naming a live process), or null.
Json RunningJob(const std::string& id);

/// What StartJob does, for any job folder (the app updater's too): run() in a detached child, its output in
/// dir/job.log, dir/job.json naming it; started() runs once job.json is written and before run() begins.
int StartDetached(const fs::path& dir, const std::string& action, const std::function<int()>& run,
                  const std::function<void()>& started = {});
/// The job dir/job.json names, when that process still runs (and is the same process); else null.
Json RunningJobIn(const fs::path& dir);
/// The process's start time (clock ticks since boot), 0 when it is gone or a zombie.
uint64_t ProcStart(long pid);
/// fork + exec, the child's output in log (appended when append). The exit status, -1 on a signal.
/// before: run in the child once its output is the log, just before the exec.
int RunProcess(const std::vector<std::string>& argv, const fs::path& log, bool append,
               const std::vector<std::pair<std::string, std::string>>& env = {}, const std::function<void()>& before = {});
/// The CPUs this process may run on.
std::vector<int> AllowedCpus();

std::string Selected();
void Select(const std::string& id);
int Remove(const std::string& id);
void Cancel(const std::string& id);

/// The pack is built (bin/kartframe) but for another kit than the installed one (an app update came since), and
/// no build for this kit waits in bin.next. Never stale without a kit (a development install).
bool StaleBuild(const std::string& id);

/// Every pack's state, as JSON (the status command) and as mods/status.toml (the game reads that). An installed
/// pack's "stale" is StaleBuild.
Json Status(bool live = false);
void WriteStatus();
/// The error a failed start leaves on the pack's row: mods/<id>/error, the progress line, status.toml.
void RecordError(const std::string& id, const std::string& text);

void WriteAtomic(const fs::path& path, const std::string& text);
std::string ReadFile(const fs::path& path);
std::string Sha256Of(const fs::path& path);

int Main(int argc, char** argv);

} // namespace kf::modstool
