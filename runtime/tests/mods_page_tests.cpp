// The game's side of the Mods page (vr/mods_page.cpp) against the real kartframe-mods: status.toml, the
// progress of a running job, and a helper that cannot start or stops without a word, which has to show on
// the pack's row (the headset bug of 2026-12-01: Install did nothing and the page said nothing).

#include "vr/mods_page.h"

#include "runtime_product.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <string>
#include <thread>

#include <sys/stat.h>
#include <unistd.h>

namespace RuntimeProduct {
const Descriptor& Active() noexcept {
    static const Descriptor base{Kind::BaseGame, "Mario Kart Wii"};
    return base;
}
} // namespace RuntimeProduct

namespace fs = std::filesystem;

namespace {

int g_fails = 0;

void Check(const std::string& name, bool ok) {
    std::cout << (ok ? "ok   " : "FAIL ") << name << std::endl;
    if (!ok) ++g_fails;
}

const kf::mods::Pack* Find(const std::string& id) {
    for (const auto& p : kf::mods::Current().packs) {
        if (p.id == id) return &p;
    }
    return nullptr;
}

// Re-reads until pred holds (the helper runs on its own), at most seconds.
bool WaitFor(const std::function<bool()>& pred, int seconds = 15) {
    for (int i = 0; i < seconds * 20; ++i) {
        kf::mods::Invalidate();
        if (pred()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    return false;
}

void Put(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::trunc) << text;
}

} // namespace

int main() {
    char tmpl[] = "/tmp/kf-mods-page-XXXXXX";
    const fs::path tmp = mkdtemp(tmpl);
    const fs::path home = tmp / "home";
    setenv("KARTFRAME_HOME", home.c_str(), 1);
    setenv("KARTFRAME_MODS_OFFLINE", "1", 1);
    setenv("KARTFRAME_MODS_CATALOG", KF_MODS_CATALOG, 1);
    setenv("KARTFRAME_KIT", (tmp / "kit").c_str(), 1);
    setenv("KARTFRAME_MODS_TOOL", KF_MODS_TOOL, 1);
    // The program folder: its VERSION is the version this game started as (read at the first Current()).
    const fs::path app = tmp / "app";
    Put(app / "VERSION", "1.1.0\n");
    setenv("KARTFRAME_APP", app.c_str(), 1);
    // What kartframe.sh does at each start.
    const int rc = std::system((std::string("'") + KF_MODS_TOOL + "' status --write").c_str());
    Check("kartframe-mods status --write", rc == 0 && fs::exists(home / "mods" / "status.toml"));
    kf::mods::Invalidate();
    const auto* dx = Find("deluxe-x");
    Check("the page reads status.toml: packs, editions, sizes", kf::mods::Current().available && Find("retro-rewind") && dx &&
                                                                    dx->editions.size() == 5 && dx->editions[0].size == 5635584227ull &&
                                                                    dx->editions[0].direct && !dx->editions[2].direct && dx->state == "none");

    // A running job: job.json naming a live process, its progress line.
    Put(home / "mods" / "deluxe-x" / "job.json", "{\"pid\": " + std::to_string(getpid()) + ", \"action\": \"install\"}");
    Put(home / "mods" / "deluxe-x" / "progress", "45 download Downloading \xC2\xB7 1 of 2 MB\n");
    kf::mods::Invalidate();
    dx = Find("deluxe-x");
    Check("a running job: working, its percentage and text", dx && dx->working && dx->percent == 45 && dx->text == "Downloading \xC2\xB7 1 of 2 MB");
    Put(home / "mods" / "deluxe-x" / "job.json", "{\"pid\": " + std::to_string(getpid()) + ", \"start\": 1}");
    kf::mods::Invalidate();
    Check("a job.json whose process is another one (pid reused) is not a running job", Find("deluxe-x") && !Find("deluxe-x")->working);
    Check("and its row says the job stopped (before the helper's next status)",
          Find("deluxe-x")->state == "failed" && Find("deluxe-x")->error.find("stopped") != std::string::npos);
    fs::remove_all(home / "mods" / "deluxe-x");

    // The helper does not exist: the row says so.
    setenv("KARTFRAME_MODS_TOOL", (tmp / "no-such-helper").c_str(), 1);
    const bool started = kf::mods::RunHelper({"install", "deluxe-x", "--edition", "purple"});
    kf::mods::Invalidate();
    dx = Find("deluxe-x");
    Check("a helper that cannot start: RunHelper says false", !started);
    Check("a helper that cannot start: state failed with a message on the row", dx && dx->state == "failed" && !dx->error.empty() && !dx->working);

    // The helper starts but dies before doing anything (exit 127: a missing library, say).
    const fs::path broken = tmp / "broken-helper";
    Put(broken, "#!/bin/sh\nexit 127\n");
    chmod(broken.c_str(), 0755);
    setenv("KARTFRAME_MODS_TOOL", broken.c_str(), 1);
    Check("a helper that dies: RunHelper started it", kf::mods::RunHelper({"install", "deluxe-x", "--edition", "purple"}));
    Check("a helper that dies (exit 127): the row says it did not start",
          WaitFor([] { const auto* p = Find("deluxe-x"); return p && p->state == "failed" && p->error.find("127") != std::string::npos; }));

    // LD_PRELOAD from the game's environment does not reach the helper (the Steam overlay, say).
    const fs::path envcheck = tmp / "env-helper";
    Put(envcheck, "#!/bin/sh\n[ -z \"$LD_PRELOAD$LD_LIBRARY_PATH\" ] || exit 9\nexit 0\n");
    chmod(envcheck.c_str(), 0755);
    setenv("KARTFRAME_MODS_TOOL", envcheck.c_str(), 1);
    setenv("LD_LIBRARY_PATH", "/nonexistent-steam-runtime", 1);
    kf::mods::RunHelper({"install", "deluxe-x"});
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    kf::mods::Invalidate();
    Check("the helper starts without LD_LIBRARY_PATH/LD_PRELOAD (and a new try clears the old error)",
          WaitFor([] { const auto* p = Find("deluxe-x"); return p && p->state == "none" && p->error.empty(); }, 3));
    unsetenv("LD_LIBRARY_PATH");

    // The real helper: an edition without a download fails in the job, and the job's sentence reaches the row.
    setenv("KARTFRAME_MODS_TOOL", KF_MODS_TOOL, 1);
    Check("the real helper: install starts", kf::mods::RunHelper({"install", "deluxe-x", "--edition", "blue"}));
    Check("the real helper: the job's failure shows on the row", WaitFor([] {
              const auto* p = Find("deluxe-x");
              return p && !p->working && p->state == "failed" && p->error.find("no direct download") != std::string::npos;
          }));

    // After an app update: a pack built for the old kit shows that it needs a rebuild (the page used to say only
    // Installed while the wrapper started the base game instead), and stops saying so once it is built again.
    {
        fs::remove_all(home / "mods" / "deluxe-x");
        const fs::path rr = home / "mods" / "retro-rewind";
        Put(rr / "bin" / "kartframe", "");
        Put(rr / "bin" / "kartframe.fingerprint", "kitA\n");
        Put(rr / "state.json", "{\"id\": \"retro-rewind\", \"edition\": \"default\", \"version\": \"6.13.5\"}");
        Put(tmp / "kit" / "kit.json", "{\n  \"schema\": 1,\n  \"fingerprint\": \"kitB\"\n}\n");
        const std::string status = std::string("'") + KF_MODS_TOOL + "' status --write";
        std::this_thread::sleep_for(std::chrono::milliseconds(20)); // a new mtime for status.toml
        Check("stale: status --write", std::system(status.c_str()) == 0);
        kf::mods::Invalidate();
        const auto* p = Find("retro-rewind");
        Check("stale: the page reads it, the pack still installed", p && p->stale && p->state == "installed");
        Check("stale: its row says it needs a rebuild", p && kf::mods::InstalledText(*p, false) == "Installed: 6.13.5 · Needs a rebuild");
        Put(rr / "bin" / "kartframe.fingerprint", "kitB\n");
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        Check("stale: status --write after the rebuild", std::system(status.c_str()) == 0);
        kf::mods::Invalidate();
        p = Find("retro-rewind");
        Check("stale: built for this kit, the row says Installed only", p && !p->stale && kf::mods::InstalledText(*p, false) == "Installed: 6.13.5");
        Check("stale: Playing while it runs", p && kf::mods::InstalledText(*p, true) == "Playing: 6.13.5");
        fs::remove_all(rr);
        fs::remove(tmp / "kit" / "kit.json");
    }

    // The app update (the System tab): update/status.toml, the job's progress, Ready once it installed.
    {
        const fs::path u = home / "update";
        Put(u / "status.toml", "installed = \"1.1.0\"\nlatest = \"1.2.0\"\npage = \"\"\ncheck_error = \"\"\nerror = \"\"\n"
                               "available = true\nsize = 1200000000\nchecked = 5\n");
        kf::mods::Invalidate();
        {
            const auto& up = kf::mods::Current().update;
            Check("update: status.toml read", up.available && up.latest == "1.2.0" && up.size == 1200000000 && up.checked == 5 &&
                                                  up.running == "1.1.0" && !up.Ready() && !up.working && up.error.empty());
        }
        Put(u / "job.json", "{\"pid\": " + std::to_string(getpid()) + "}");
        Put(u / "progress", "23 download Downloading \xC2\xB7 1 of 2 MB\n");
        kf::mods::Invalidate();
        {
            const auto& up = kf::mods::Current().update;
            Check("update: a running job, its percentage and text; Cancel while it downloads",
                  up.working && up.percent == 23 && up.text == "Downloading \xC2\xB7 1 of 2 MB" && up.cancellable);
        }
        Put(u / "progress", "70 compile Updating the game for this version \xC2\xB7 3 of 9\n");
        kf::mods::Invalidate();
        Check("update: no Cancel once install.sh runs", kf::mods::Current().update.working && !kf::mods::Current().update.cancellable &&
                                                            kf::mods::Current().update.percent == 70);
        Put(app / "VERSION", "1.2.0\n"); // install.sh put the new files in; its refresh still runs
        kf::mods::Invalidate();
        Check("update: the new VERSION while the job still runs: the bar, no Restart now yet",
              kf::mods::Current().update.working && !kf::mods::Current().update.Ready());
        Put(app / "VERSION", "1.1.0\n");
        Put(u / "job.json", "{\"pid\": 999999999}");
        kf::mods::Invalidate();
        Check("update: a job that stopped without a word says so", !kf::mods::Current().update.working &&
                                                                     !kf::mods::Current().update.error.empty());
        fs::remove(u / "job.json");
        Put(app / "VERSION", "1.2.0\n");
        kf::mods::Invalidate();
        Check("update: installed while the game ran: Ready (Restart now)",
              kf::mods::Current().update.Ready() && kf::mods::Current().update.installed == "1.2.0" &&
                  kf::mods::Current().update.running == "1.1.0");
        setenv("KARTFRAME_MODS_TOOL", (tmp / "no-such-helper").c_str(), 1);
        Check("update: a helper that cannot start: RunHelper says false", !kf::mods::RunHelper({"app-update", "install"}));
        kf::mods::Invalidate();
        Check("update: and the update row says why", !kf::mods::Current().update.error.empty());
        setenv("KARTFRAME_MODS_TOOL", KF_MODS_TOOL, 1);
    }

    fs::remove_all(tmp);
    std::cout << std::endl << (g_fails == 0 ? "all passed" : std::to_string(g_fails) + " failed") << std::endl;
    return g_fails ? 1 : 0;
}
