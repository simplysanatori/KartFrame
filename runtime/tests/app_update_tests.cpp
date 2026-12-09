// Offline tests for the app updater (tools/mods/app_update.h) and its tar.gz reader (mods_tar.h): version
// compare, the release answer and asset pick, the checksum rules, free space, the state machine, and the
// reader against GNU tar on a tarball made the way frame/release.sh makes one.

#include "app_update.h"
#include "mods_tar.h"
#include "mods_tool.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <string>

#include <sys/stat.h>
#include <unistd.h>

using namespace kf::modstool;
using namespace kf::modstool::update;

namespace {

int g_fails = 0;

void Check(const std::string& name, bool ok) {
    std::cout << (ok ? "ok   " : "FAIL ") << name << std::endl;
    if (!ok) ++g_fails;
}

template <typename F>
bool Raises(F&& f) {
    try {
        f();
    } catch (const ModError&) {
        return true;
    }
    return false;
}

void Put(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary | std::ios::trunc) << text;
}

std::string Q(const fs::path& p) { return "'" + p.string() + "'"; }

// name -> "<type> <mode> <mtime> <link target or contents>"
std::map<std::string, std::string> Describe(const fs::path& root) {
    std::map<std::string, std::string> out;
    for (auto it = fs::recursive_directory_iterator(root); it != fs::recursive_directory_iterator(); ++it) {
        struct stat st {};
        lstat(it->path().c_str(), &st);
        std::string what;
        if (S_ISLNK(st.st_mode)) {
            what = "link " + fs::read_symlink(it->path()).string();
        } else if (S_ISDIR(st.st_mode)) {
            what = "dir";
        } else {
            what = "file " + ReadFile(it->path());
        }
        // A link's own mode is always 0777 and its time is the one tar gave it.
        out[fs::relative(it->path(), root).string()] =
            what + " mode " + std::to_string(S_ISLNK(st.st_mode) ? 0777 : (st.st_mode & 07777)) + " mtime " + std::to_string(st.st_mtime);
    }
    return out;
}

const char* kRelease = R"({
  "tag_name": "v1.2.0", "draft": false, "prerelease": false,
  "html_url": "https://github.com/simplysanatori/KartFrame/releases/tag/v1.2.0",
  "assets": [
    {"name": "kartframe-1.2.0-linux-arm64.tar.gz", "size": 1234,
     "digest": "sha256:AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA",
     "browser_download_url": "https://github.com/simplysanatori/KartFrame/releases/download/v1.2.0/kartframe-1.2.0-linux-arm64.tar.gz"},
    {"name": "kartframe-1.2.0-linux-arm64.tar.gz.sha256", "size": 99,
     "browser_download_url": "https://github.com/simplysanatori/KartFrame/releases/download/v1.2.0/kartframe-1.2.0-linux-arm64.tar.gz.sha256"},
    {"name": "kartframe-1.2.0-framedrop.zip", "size": 5,
     "browser_download_url": "https://github.com/simplysanatori/KartFrame/releases/download/v1.2.0/kartframe-1.2.0-framedrop.zip"}
  ]})";

std::string Replace(std::string s, const std::string& from, const std::string& to) {
    const size_t at = s.find(from);
    if (at != std::string::npos) s.replace(at, from.size(), to);
    return s;
}

} // namespace

int main() {
    // ---- versions
    Check("version parses with and without v", ParseVersion("v1.2.3") && ParseVersion("1.2.3")->patch == 3);
    Check("version refuses two parts, leading zeros, words", !ParseVersion("1.2") && !ParseVersion("1.02.0") && !ParseVersion("one.2.3") &&
                                                               !ParseVersion("1.2.3.4") && !ParseVersion(""));
    Check("version keeps a pre-release, drops +build", ParseVersion("1.2.0-beta.1+abc")->pre == "beta.1");
    Check("1.10.0 is newer than 1.9.0", IsNewer("1.10.0", "1.9.0"));
    Check("never the same version", !IsNewer("1.1.0", "1.1.0") && !IsNewer("v1.1.0", "1.1.0"));
    Check("never an older version", !IsNewer("1.0.9", "1.1.0") && !IsNewer("0.9.0", "1.1.0"));
    Check("a release is newer than its pre-release", IsNewer("1.2.0", "1.2.0-beta.2"));
    Check("never a pre-release", !IsNewer("1.3.0-beta.1", "1.2.0"));
    Check("pre-releases compare by identifiers",
          Compare(*ParseVersion("1.0.0-alpha"), *ParseVersion("1.0.0-alpha.1")) < 0 &&
              Compare(*ParseVersion("1.0.0-beta.2"), *ParseVersion("1.0.0-beta.11")) < 0 &&
              Compare(*ParseVersion("1.0.0-1"), *ParseVersion("1.0.0-alpha")) < 0);
    Check("unparsable versions never alert", !IsNewer("latest", "1.1.0") && !IsNewer("1.2.0", ""));

    // ---- the release answer, the asset pick
    std::string why;
    const auto r = ParseRelease(kRelease, &why);
    Check("release parses", r.has_value());
    if (r) {
        Check("release version from the tag", r->version == "1.2.0" && r->tag == "v1.2.0");
        Check("asset picked by its exact name", r->package.name == "kartframe-1.2.0-linux-arm64.tar.gz" && r->package.size == 1234);
        Check("checksum file found", r->checksum.name == "kartframe-1.2.0-linux-arm64.tar.gz.sha256");
        Check("GitHub digest kept as lowercase hex", r->package.digest == std::string(64, 'a'));
    }
    Check("asset name is release.sh's", AssetName("1.2.0") == "kartframe-1.2.0-linux-arm64.tar.gz");
    Check("draft refused", !ParseRelease(Replace(kRelease, "\"draft\": false", "\"draft\": true")));
    Check("pre-release refused", !ParseRelease(Replace(kRelease, "\"prerelease\": false", "\"prerelease\": true")));
    Check("missing flags refused", !ParseRelease(Replace(kRelease, "\"draft\": false,", "")));
    Check("pre-release tag refused", !ParseRelease(Replace(kRelease, "v1.2.0\", \"draft", "v1.2.0-rc.1\", \"draft")));
    Check("no tarball, no release", !ParseRelease(Replace(kRelease, "\"kartframe-1.2.0-linux-arm64.tar.gz\", \"size\": 1234", "\"other.tar.gz\", \"size\": 1234")));
    Check("asset on another host refused",
          !ParseRelease(Replace(kRelease, "https://github.com/simplysanatori/KartFrame/releases/download/v1.2.0/kartframe-1.2.0-linux-arm64.tar.gz\"",
                                "https://example.com/kartframe-1.2.0-linux-arm64.tar.gz\"")));
    Check("not JSON refused", !ParseRelease("<html>"));

    // ---- verification
    const std::string a64(64, 'a'), b64(64, 'b');
    Check("sha256sum line", Sha256For(a64 + "  kartframe-1.2.0-linux-arm64.tar.gz\n", "kartframe-1.2.0-linux-arm64.tar.gz") == a64);
    Check("sha256sum binary and ./ forms", Sha256For(b64 + " *./x.tar.gz\n", "x.tar.gz") == b64);
    Check("another file's line is not used", Sha256For(a64 + "  y.tar.gz\n", "x.tar.gz").empty());
    Check("a lone hash", Sha256For(a64 + "\n", "x.tar.gz") == a64);
    Check("not a hash", Sha256For("zz  x.tar.gz\n", "x.tar.gz").empty());
    if (r) {
        Release noDigest = *r;
        noDigest.package.digest.clear();
        Check("checksum from the file", ExpectedSha256(noDigest, b64 + "  kartframe-1.2.0-linux-arm64.tar.gz\n") == b64);
        Check("checksum from GitHub's digest", ExpectedSha256(*r, "") == a64);
        Check("digest and file must agree", Raises([&] { ExpectedSha256(*r, b64 + "  kartframe-1.2.0-linux-arm64.tar.gz\n"); }));
        Check("no checksum at all is refused", Raises([&] { ExpectedSha256(noDigest, ""); }));
    }
    Check("unpacked size from ISIZE", UnpackedSize(100, 5000) == 5000);
    Check("unpacked size past 4 GiB", UnpackedSize(5ull << 30, 1000) == (2ull << 32) + 1000);
    Check("space before the download", SpaceNeeded(1000) == 1000 + 3000 + kSpaceMargin);
    Check("space once the size is known", SpaceNeeded(0, 7000) == 7000 + kSpaceMargin);

    // ---- the state machine
    {
        Machine m;
        Check("starts idle; no install without a check", m.phase() == Phase::Idle && !m.Start());
        Check("check finds a newer release", m.BeginCheck() && m.EndCheck(std::string("1.2.0")) && m.phase() == Phase::Available);
        Check("steps in order only", !m.Downloaded() && m.Start() && !m.Unpacked() && m.Downloaded() && m.Verified());
        Check("cancel while unpacking", m.Cancellable() && m.Cancel() && m.phase() == Phase::Available && m.failures() == 0);
        Check("a whole update", m.Start() && m.Downloaded() && m.Verified() && m.Unpacked() && !m.Cancellable() && m.Installed() &&
                                    m.Refreshed() && m.phase() == Phase::Ready);
        Check("ready refuses a cancel and a failure", !m.Cancel() && !m.Fail(Failure::NotInstalled));
        Machine f;
        f.BeginCheck();
        f.EndCheck(std::string("1.2.0"));
        f.Start();
        Check("a failed download goes back to Available, counted",
              f.Fail(Failure::NotDownloaded) && f.phase() == Phase::Available && f.failure() == Failure::NotDownloaded && f.failures() == 1);
        Check("and can start again", f.Start() && f.failure() == Failure::None);
        f.Downloaded();
        f.Verified();
        f.Unpacked();
        Check("installing cannot be cancelled", !f.Cancel() && f.Fail(Failure::NotInstalled) && f.failures() == 2);
        Machine c;
        c.BeginCheck();
        Check("nothing newer is Current", c.EndCheck(std::nullopt) && c.phase() == Phase::Current && !c.Start());
        Machine n;
        n.BeginCheck();
        Check("a failed check goes back to Idle", n.CheckFailed() && n.phase() == Phase::Idle && n.failure() == Failure::NotChecked);
        Check("percent never goes back across phases",
              PercentFor(Phase::Downloading, 1) <= PercentFor(Phase::Verifying, 0) &&
                  PercentFor(Phase::Verifying, 0) <= PercentFor(Phase::Unpacking, 0) &&
                  PercentFor(Phase::Unpacking, 1) <= PercentFor(Phase::Installing, 0) &&
                  PercentFor(Phase::Installing, 1) <= PercentFor(Phase::Refreshing, 0) &&
                  PercentFor(Phase::Refreshing, 1) < PercentFor(Phase::Ready, 0));
    }

    // ---- the tar.gz reader against GNU tar
    char tmpl[] = "/tmp/kf-update-test.XXXXXX";
    const fs::path tmp = mkdtemp(tmpl);
    const fs::path src = tmp / "src";
    Put(src / "VERSION", "1.2.0\n");
    Put(src / "install.sh", "#!/bin/bash\necho hi\n");
    chmod((src / "install.sh").c_str(), 0755);
    Put(src / "kit/include/a.h", "int a;\n");
    chmod((src / "kit/include/a.h").c_str(), 0600);
    const std::string longDir(90, 'd');
    Put(src / "toolchain" / longDir / (std::string(80, 'f') + ".txt"), "long name\n");
    fs::create_directories(src / "toolchain/bin");
    Put(src / "toolchain/bin/clang-22", "clang\n");
    chmod((src / "toolchain/bin/clang-22").c_str(), 0755);
    fs::create_symlink("clang-22", src / "toolchain/bin/clang");
    fs::create_symlink("../include/a.h", src / "kit/bin-a.h");
    fs::create_directories(src / "empty");
    const fs::path tarball = tmp / "kartframe-1.2.0-linux-arm64.tar.gz";
    const std::string pack = "cd " + Q(src) + " && find . -mindepth 1 -printf '%P\\n' | LC_ALL=C sort | tar --no-recursion --owner=0 --group=0 "
                             "--numeric-owner --mtime='2026-01-01 00:00Z' -czf " + Q(tarball) + " -T -";
    Check("GNU tar packs the test release", std::system(pack.c_str()) == 0);
    const fs::path byGnu = tmp / "gnu", byUs = tmp / "ours";
    fs::create_directories(byGnu);
    Check("GNU tar unpacks it", std::system(("tar -xzf " + Q(tarball) + " -C " + Q(byGnu)).c_str()) == 0);
    TarCounts counts;
    try {
        counts = ExtractTarGz(tarball, byUs);
    } catch (const std::exception& e) {
        std::cout << "     " << e.what() << std::endl;
    }
    const auto gnu = Describe(byGnu), ours = Describe(byUs);
    Check("same names, types, modes, times, links and contents as GNU tar", gnu == ours && !gnu.empty());
    if (gnu != ours) {
        for (const auto& [k, v] : gnu) {
            const auto it = ours.find(k);
            if (it == ours.end() || it->second != v) std::cout << "     gnu  " << k << ": " << v << "\n     ours " << (it == ours.end() ? "(none)" : it->second) << std::endl;
        }
    }
    Check("counts", counts.files == 5 && counts.links == 2);
    Check("a destination that is not empty is refused", [&] {
        try {
            ExtractTarGz(tarball, byUs);
        } catch (const TarError&) {
            return true;
        }
        return false;
    }());
    // Cut short: the first half of the tarball.
    {
        const std::string whole = ReadFile(tarball);
        Put(tmp / "cut.tar.gz", whole.substr(0, whole.size() / 2));
        bool refused = false;
        try {
            ExtractTarGz(tmp / "cut.tar.gz", tmp / "cut");
        } catch (const TarError&) {
            refused = true;
        }
        Check("a cut-short tarball is refused", refused);
    }
    // Links out of the folder are never made.
    Check("link targets stay inside", SafeLinkTarget("toolchain/bin/clang", "clang-22") && SafeLinkTarget("kit/bin-a.h", "../kit/include/a.h") &&
                                          !SafeLinkTarget("kit/x", "../../etc/passwd") && !SafeLinkTarget("x", "/etc/passwd"));
    fs::remove_all(tmp);

    std::cout << (g_fails ? "FAILED: " + std::to_string(g_fails) : std::string("all passed")) << std::endl;
    return g_fails ? 1 : 0;
}
