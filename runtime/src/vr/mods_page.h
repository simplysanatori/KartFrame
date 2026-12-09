#pragma once
// The Mods page's data and actions (the md3 Mods tab, vr/md3_mods_tab.inl). The work itself is done by the
// kit's kartframe-mods (runtime/tools/mods; KARTFRAME_MODS_TOOL, set by kartframe.sh): downloads, checks and
// pack builds run there, detached from the game. The game reads what it writes: $KARTFRAME_HOME/mods/status.toml
// and, while a job runs, mods/<id>/progress ("<percent> <stage> <text>"). A helper that cannot start or stops
// without a word puts its reason on the pack's row from here (state failed, error).

#include <cstdint>
#include <string>
#include <thread> // the Mods tab's desktop autotest waits on the job (md3_mods_tab.inl)
#include <vector>

namespace kf::mods {

struct Edition {
    std::string id, name, tooltip, format, version;
    uint64_t size = 0;
    bool direct = false; ///< KartFrame can download it (else: a link and Add from file)
};

struct Pack {
    std::string id, name;
    std::string state;   ///< none, installed, working, failed
    std::string edition; ///< the installed edition
    std::string version; ///< the installed version
    std::string error, link;
    std::string linkLabel; ///< the link's button ("Get from the Deluxe Discord")
    bool update = false;   ///< the catalogue has a newer release of the installed edition
    bool stale = false;    ///< installed, but built for an older version of KartFrame (another kit): needs a rebuild
    std::vector<Edition> editions;
    bool working = false; ///< a job runs now (mods/<id>/job.json names a live process)
    int percent = 0;
    std::string stage, text; ///< the progress line
};

/// KartFrame's own update (the System tab): $KARTFRAME_HOME/update/status.toml, written by kartframe-mods
/// app-update (tools/mods/app_update.h), and while its job runs update/progress.
struct AppUpdate {
    bool available = false;   ///< a release install the updater can write to (status.toml says so)
    std::string running;      ///< the version this game started as ($KARTFRAME_APP/VERSION then)
    std::string installed;    ///< $KARTFRAME_APP/VERSION now
    std::string latest;       ///< a newer release on GitHub, empty when none
    uint64_t size = 0;        ///< its download
    int64_t checked = 0;      ///< when GitHub last answered (Unix time), 0 never
    std::string checkError;   ///< the last check's failure (the rate limit, no connection)
    std::string error;        ///< the last install's failure
    bool working = false;     ///< the install job runs (update/job.json names a live process)
    bool cancellable = false; ///< it downloads, checks or unpacks (not yet installing)
    int percent = 0;
    std::string stage, text;  ///< the progress line
    /// Installed while this game ran, and the job (install.sh's refresh too) is done: Restart now starts it.
    bool Ready() const { return !working && !running.empty() && !installed.empty() && installed != running; }
};

struct Status {
    bool available = false;      ///< $KARTFRAME_HOME/mods/status.toml is there (kartframe.sh writes it)
    std::string selected = "base"; ///< what starts next (mods/selected)
    std::vector<Pack> packs;
    AppUpdate update;
    uint64_t generation = 0; ///< changes whenever anything shown changed
};

/// The current view: status.toml and the progress of running jobs, re-read at most twice a second.
const Status& Current();
/// Re-read on the next Current().
void Invalidate();

/// The id of the game that is running ("base", "retro-rewind", "deluxe-x").
std::string RunningId();

/// Starts the helper with these arguments (install <id> --edition E, add <id> <file>, update, remove,
/// cancel; app-update install, app-update cancel), detached. False when there is no helper or it could not
/// start; either way the reason is on the pack's row (Current()), or for app-update on the update's.
bool RunHelper(const std::vector<std::string>& args);

/// Files the player may add: their Downloads folder and $KARTFRAME_HOME/mods/incoming (zips, disc
/// images, and folders that hold a riivolution/ folder), newest first.
struct Candidate {
    std::string path, name;
    uint64_t size = 0;
    bool folder = false;
};
std::vector<Candidate> FileCandidates();

/// Writes mods/selected (kartframe.sh starts that game next). False when it could not.
bool WriteSelection(const std::string& id);

/// Opens a page the catalogue names: in Steam's browser when the game runs under Steam, else the
/// desktop's. Only links of the current status are opened.
bool OpenLink(const std::string& url);

/// "5.6 GB", "940 MB".
std::string SizeText(uint64_t bytes);

/// An installed pack's state on its row: "Installed: 6.13.5 · Purple" ("Playing" while it runs), and
/// " · Needs a rebuild" when it was built for an older version of KartFrame (stale).
std::string InstalledText(const Pack& pack, bool playing);

} // namespace kf::mods
