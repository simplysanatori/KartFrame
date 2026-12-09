// Offline tests for kartframe-mods (tools/mods/): no network, and setup.sh is a stand-in that only makes
// bin/kartframe. What the Python helper's tests checked, plus the zip64 reader and the errors a job or a
// failed start leaves on the pack's row.

#include "mods_tool.h"
#include "mods_zip.h"

#include <zlib.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <sched.h>
#include <sys/wait.h>
#include <unistd.h>

using namespace kf::modstool;

namespace {

int g_fails = 0;

// "0-6,8-15" -> 0..6, 8..15
std::vector<int> ParseCpuList(const std::string& text) {
    std::vector<int> cpus;
    std::istringstream in(text);
    std::string part;
    while (std::getline(in, part, ',')) {
        const size_t dash = part.find('-');
        if (part.empty()) continue;
        const int a = std::atoi(part.c_str()), b = dash == std::string::npos ? a : std::atoi(part.c_str() + dash + 1);
        for (int c = a; c <= b; ++c) cpus.push_back(c);
    }
    return cpus;
}

std::vector<int> AllowedCpusForTest() {
    std::vector<int> cpus;
    cpu_set_t set;
    CPU_ZERO(&set);
    if (sched_getaffinity(0, sizeof(set), &set) == 0)
        for (int c = 0; c < CPU_SETSIZE; ++c)
            if (CPU_ISSET(c, &set)) cpus.push_back(c);
    return cpus;
}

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

std::string Be(uint32_t v) {
    return {static_cast<char>(v >> 24), static_cast<char>(v >> 16), static_cast<char>(v >> 8), static_cast<char>(v)};
}

std::string Pul(uint32_t codeSize = 0x100, uint32_t bss = 0x40, uint32_t version = 3, std::vector<bool> chunks = {true, true, true, true}) {
    std::string kamek = Be(0x4B616D65) + Be(0x6B000000 | version) + Be(bss) + Be(codeSize) + std::string(0x10 + codeSize, '\0');
    std::string out;
    for (bool c : chunks) out += Be(c ? static_cast<uint32_t>(kamek.size()) : 0);
    for (bool c : chunks) {
        if (c) out += kamek;
    }
    return out;
}

// A small zip writer: stored or deflate members, a unix mode, and zip64 records forced on request.
struct ZipOut {
    struct Entry {
        std::string name;
        uint32_t crc;
        uint64_t csize, usize, offset;
        uint16_t method;
        uint32_t attr;
    };
    std::string data;
    std::vector<Entry> entries;
    bool zip64 = false;

    static void Le(std::string& s, uint64_t v, int n) {
        for (int i = 0; i < n; ++i) s.push_back(static_cast<char>((v >> (8 * i)) & 0xFF));
    }
    void Add(const std::string& name, const std::string& content, uint16_t method = 8, uint32_t attr = 0100644u << 16) {
        std::string body = content;
        if (method == 8) {
            z_stream z{};
            deflateInit2(&z, 6, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
            body.resize(deflateBound(&z, content.size()) + 16);
            z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(content.data()));
            z.avail_in = static_cast<uInt>(content.size());
            z.next_out = reinterpret_cast<Bytef*>(body.data());
            z.avail_out = static_cast<uInt>(body.size());
            deflate(&z, Z_FINISH);
            body.resize(z.total_out);
            deflateEnd(&z);
        }
        Entry e{name, static_cast<uint32_t>(crc32(0, reinterpret_cast<const Bytef*>(content.data()), static_cast<uInt>(content.size()))),
                body.size(), content.size(), data.size(), method, attr};
        Le(data, 0x04034b50, 4);
        Le(data, zip64 ? 45 : 20, 2);
        Le(data, 0, 2);
        Le(data, method, 2);
        Le(data, 0, 4);
        Le(data, e.crc, 4);
        Le(data, zip64 ? 0xFFFFFFFFu : e.csize, 4);
        Le(data, zip64 ? 0xFFFFFFFFu : e.usize, 4);
        Le(data, name.size(), 2);
        Le(data, zip64 ? 20 : 0, 2);
        data += name;
        if (zip64) {
            Le(data, 1, 2);
            Le(data, 16, 2);
            Le(data, e.usize, 8);
            Le(data, e.csize, 8);
        }
        data += body;
        entries.push_back(e);
    }
    std::string Finish() {
        const uint64_t cdOffset = data.size();
        for (const auto& e : entries) {
            Le(data, 0x02014b50, 4);
            Le(data, (3 << 8) | 45, 2);
            Le(data, zip64 ? 45 : 20, 2);
            Le(data, 0, 2);
            Le(data, e.method, 2);
            Le(data, 0, 4);
            Le(data, e.crc, 4);
            Le(data, zip64 ? 0xFFFFFFFFu : e.csize, 4);
            Le(data, zip64 ? 0xFFFFFFFFu : e.usize, 4);
            Le(data, e.name.size(), 2);
            Le(data, zip64 ? 28 : 0, 2);
            Le(data, 0, 2);
            Le(data, 0, 2);
            Le(data, 0, 2);
            Le(data, e.attr, 4);
            Le(data, zip64 ? 0xFFFFFFFFu : e.offset, 4);
            data += e.name;
            if (zip64) {
                Le(data, 1, 2);
                Le(data, 24, 2);
                Le(data, e.usize, 8);
                Le(data, e.csize, 8);
                Le(data, e.offset, 8);
            }
        }
        const uint64_t cdSize = data.size() - cdOffset;
        if (zip64) {
            const uint64_t at = data.size();
            Le(data, 0x06064b50, 4);
            Le(data, 44, 8);
            Le(data, 45, 2);
            Le(data, 45, 2);
            Le(data, 0, 4);
            Le(data, 0, 4);
            Le(data, entries.size(), 8);
            Le(data, entries.size(), 8);
            Le(data, cdSize, 8);
            Le(data, cdOffset, 8);
            Le(data, 0x07064b50, 4);
            Le(data, 0, 4);
            Le(data, at, 8);
            Le(data, 1, 4);
        }
        Le(data, 0x06054b50, 4);
        Le(data, 0, 2);
        Le(data, 0, 2);
        Le(data, zip64 ? 0xFFFF : entries.size(), 2);
        Le(data, zip64 ? 0xFFFF : entries.size(), 2);
        Le(data, zip64 ? 0xFFFFFFFFu : cdSize, 4);
        Le(data, zip64 ? 0xFFFFFFFFu : cdOffset, 4);
        Le(data, 0, 2);
        return data;
    }
};

std::vector<std::string> Files(const fs::path& root) {
    std::vector<std::string> out;
    for (fs::recursive_directory_iterator it(root), end; it != end; ++it) {
        if (it->is_symlink() || it->is_regular_file()) out.push_back(fs::relative(it->path(), root).generic_string());
    }
    std::sort(out.begin(), out.end());
    return out;
}

Json ReadJsonFile(const fs::path& p) {
    Json j;
    std::ifstream in(p);
    std::stringstream ss;
    ss << in.rdbuf();
    return Json::Parse(ss.str(), j) ? j : Json();
}

const Json* PackStatus(const Json& status, const std::string& id) {
    for (const Json& p : status["packs"].Items()) {
        if (p.Str("id") == id) return &p;
    }
    return nullptr;
}

// Waits for a detached job (a child of this test) to finish: job.json gone, the child reaped.
bool WaitJob(const std::string& id, int seconds = 20) {
    const fs::path job = CurrentPaths().mods / id / "job.json";
    for (int i = 0; i < seconds * 20; ++i) {
        while (waitpid(-1, nullptr, WNOHANG) > 0) {
        }
        if (!fs::exists(job)) {
            while (waitpid(-1, nullptr, WNOHANG) > 0) {
            }
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    return false;
}

int RunMain(std::vector<std::string> args) {
    args.insert(args.begin(), "kartframe-mods");
    std::vector<char*> argv;
    for (auto& a : args) argv.push_back(a.data());
    argv.push_back(nullptr);
    return Main(static_cast<int>(args.size()), argv.data());
}

} // namespace

int main() {
    char tmpl[] = "/tmp/kf-mods-test-XXXXXX";
    const fs::path tmp = mkdtemp(tmpl);
    setenv("KARTFRAME_HOME", (tmp / "home").c_str(), 1);
    setenv("KARTFRAME_MODS_OFFLINE", "1", 1);
    setenv("KARTFRAME_KIT", (tmp / "kit").c_str(), 1);
    setenv("KARTFRAME_MODS_CATALOG", KF_MODS_CATALOG, 1);
    // setup.sh's stand-in: the binary it would build, and a progress line on the way.
    const fs::path setup = tmp / "setup.sh";
    Put(setup, "#!/bin/bash\n[ \"$1\" = --profile ] || exit 2\nd=$KARTFRAME_HOME/mods/$2\n"
               "echo \"60 compile Compiling\" > \"$KARTFRAME_PROGRESS\"\n"
               "[ -n \"$KF_TEST_SETUP_SLEEP\" ] && sleep \"$KF_TEST_SETUP_SLEEP\"\n"
               "mkdir -p \"$d/bin\" && : > \"$d/bin/kartframe\"\n"
               // the kit it was built for (setup.sh's kartframe.fingerprint) and the progress text it was given
               "fp=$(sed -n 's/.*\"fingerprint\": *\"\\([0-9a-zA-Z]*\\)\".*/\\1/p' \"$KARTFRAME_KIT/kit.json\" 2>/dev/null)\n"
               "[ -n \"$fp\" ] && echo \"$fp\" > \"$d/bin/kartframe.fingerprint\" && echo \"kit_fingerprint=$fp\" > \"$d/bin/kartframe.build.txt\"\n"
               "echo \"${KARTFRAME_PROGRESS_TEXT:--}\" > \"$d/progress-text\"\n"
               // How it was started: threads, jobs, scheduling policy (5 is SCHED_IDLE), nice, CPUs.
               "echo \"${KARTFRAME_THREADS:--} ${KARTFRAME_JOBS:--} $(cut -d')' -f2 /proc/$$/stat | awk '{print $39, $17}')"
               " $(awk '/Cpus_allowed_list/{print $2}' /proc/$$/status)\" > \"$d/policy\"\n");
    setenv("KARTFRAME_SETUP", setup.c_str(), 1);
    const fs::path mods = CurrentPaths().mods;

    // ---- the catalogue: the bundled list is the floor; a live list (here its cached copy) adds and replaces by id
    Catalog packs = LoadCatalog(false);
    Check("bundled catalogue: Retro Rewind and Deluxe", FindPack(packs, "retro-rewind") && FindPack(packs, "deluxe-x"));
    const Pack& dxPack = *FindPack(packs, "deluxe-x");
    std::vector<std::string> ids;
    for (const auto& e : dxPack.editions) ids.push_back(e.id);
    Check("Deluxe editions: Purple, Purple Lite, Blue, Red, Green", ids == std::vector<std::string>{"purple", "purple-lite", "blue", "red", "green"});
    const Edition& purple = dxPack.editions[0];
    Check("Purple comes from its entry: source, size, xml, options, version",
          purple.InstallType() == "gdrive" && purple.install.Str("file_id") == "1S2tBeXvTNEibDfD46-IJiLubc1cRwamJ" &&
              purple.install.Members().size() == 2 && purple.size == 5635584227LL &&
              purple.layout["riivolution"].Str("xml") == "riivolution/Deluxe.xml" &&
              purple.layout["riivolution"]["options"].Items()[0].Str("section") == "MKW Deluxe" && purple.version == "2026-02-08");
    bool discOnly = true, unmarked = true;
    for (size_t i = 0; i < dxPack.editions.size(); ++i) {
        if (i >= 2) discOnly &= dxPack.editions[i].InstallType() == "link" && dxPack.editions[i].layout["riivolution"].IsNull();
        unmarked &= dxPack.editions[i].tooltip.find("unverified") == std::string::npos;
    }
    Check("disc editions are add-from-file only, without Riivolution", discOnly);
    Check("edition tooltips have no (unverified) marker", unmarked);
    const Edition& rr = FindPack(packs, "retro-rewind")->editions[0];
    Check("Retro Rewind: the feed, the layout's xml, the entry's options and size",
          rr.InstallType() == "retro_rewind_feed" && rr.install.Members().size() == 1 &&
              rr.layout["riivolution"].Str("xml") == "xml/RetroRewind6.xml" &&
              rr.layout["riivolution"]["options"].Items()[0].Str("option") == "Pack" && rr.size == 1939393404LL && rr.version.empty());

    fs::create_directories(mods);
    {
        Json bundled = ReadJsonFile(KF_MODS_CATALOG);
        Json bumped = bundled["mods"].Items()[1];
        bumped.Set("size", static_cast<int64_t>(6000000000LL));
        bumped.Set("updated", "2026-12-01");
        std::string cache = R"({"schema": 1, "mods": [)" + bumped.Dump() + R"(,
            {"id": "other-zip", "name": "Other", "game_ids": ["RMCP01"], "kind": "riivolution", "source": {"type": "https", "url": "https://example.invalid/o.zip"}, "xml": "riivolution/O.xml"},
            {"id": "ntsc-zip", "name": "NTSC", "game_ids": ["RMCE01"], "kind": "riivolution", "source": {"type": "link"}}],
          "native": {"kartframe": {"schema": 1, "packs": [
            {"id": "other-pack", "name": "Other", "game_id": "RMCP01", "layout": {"code_pul": "o/Code.pul"}, "editions": [{"id": "default", "name": "Other", "entry": "other-zip"}]},
            {"id": "ntsc-pack", "name": "NTSC", "game_id": "RMCP01", "layout": {"code_pul": "n/Code.pul"}, "editions": [{"id": "default", "name": "NTSC", "entry": "ntsc-zip"}]},
            {"id": "e-pack", "name": "E", "game_id": "RMCE01", "layout": {"code_pul": "e/Code.pul", "riivolution": null}, "editions": [{"id": "default", "name": "E"}]}]}}})";
        Put(mods / "catalog-cache.json", cache);
    }
    packs = LoadCatalog(true);
    Check("a live list adds packs and keeps the bundled ones", FindPack(packs, "retro-rewind") && FindPack(packs, "deluxe-x") && FindPack(packs, "other-pack"));
    Check("a live entry bump reaches the bundled pack",
          FindPack(packs, "deluxe-x")->editions[0].size == 6000000000LL && FindPack(packs, "deluxe-x")->editions[0].version == "2026-12-01");
    Check("no pack for an entry without PAL, nor for another disc", !FindPack(packs, "ntsc-pack") && !FindPack(packs, "e-pack"));
    Check("the live entry's xml lands in the descriptor's layout", FindPack(packs, "other-pack")->editions[0].layout["riivolution"].Str("xml") == "riivolution/O.xml");
    Put(mods / "catalog-cache.json", R"({"schema": 1, "mods": [], "native": {"kartframe": {"schema": 2, "packs": []}}})");
    packs = LoadCatalog(true);
    Check("a newer native schema is ignored", FindPack(packs, "retro-rewind") && FindPack(packs, "deluxe-x"));
    Put(mods / "catalog-cache.json", "not json");
    packs = LoadCatalog(true);
    Check("a broken cached list leaves the bundled one", FindPack(packs, "retro-rewind") && FindPack(packs, "deluxe-x"));
    fs::remove(mods / "catalog-cache.json");
    packs = LoadCatalog(false);

    // ---- the progress line: "<percent> <stage> <text>", always a number first
    Check("download text in the total's unit", DownloadText(1200000000ULL, 5600000000ULL) == "Downloading \xC2\xB7 1.2 of 5.6 GB" &&
                                                   DownloadText(40000000ULL, 940000000ULL) == "Downloading \xC2\xB7 40 of 940 MB" &&
                                                   DownloadText(5, 0) == "Downloading");
    Progress("p", 21, "download", DownloadText(1200000000ULL, 5600000000ULL));
    Check("the progress file starts with the percentage", ReadFile(mods / "p" / "progress").rfind("21 download Downloading", 0) == 0);
    Check("version order", VersionKey("6.13.5") < VersionKey("6.13.10") && VersionKey("6.2") < VersionKey("6.2.1") && !(VersionKey("7") < VersionKey("6.9")));

    // ---- Code.pul checks
    const fs::path pul = tmp / "Code.pul";
    Put(pul, Pul());
    const CodeInfo info = CheckCodePul(pul);
    Check("a combined Kamek v3 Code.pul passes", info.code == 0x100 && info.bss == 0x40 && info.kamek == 3);
    Put(pul, Pul(0x80, 0x10, 2, {true, false, false, false}).substr(16));
    Check("a raw Kamek v2 file passes", CheckCodePul(pul).kamek == 2);
    Put(pul, Pul(0x100, 0x40, 3, {false, true, true, true}));
    Check("no PAL chunk is refused", Raises([&] { CheckCodePul(pul); }));
    Put(pul, Pul(0x1FFF00, 0x1000));
    Check("code past the 2 MiB module window is refused", Raises([&] { CheckCodePul(pul); }));
    Put(pul, std::string(64, '\0'));
    Check("not Kamek is refused", Raises([&] { CheckCodePul(pul); }));

    // ---- zips: no paths outside, no links, apps/ never kept
    {
        ZipOut z;
        z.Add("mkwdx/Binaries/Code.pul", Pul());
        z.Add("riivolution/Deluxe.xml", "<wiidisc/>");
        z.Add("apps/riivolution/boot.dol", "x");
        z.Add("../evil.txt", "x");
        z.Add("/abs.txt", "x");
        z.Add("mkwdx/link", "/etc/passwd", 0, 0120777u << 16);
        Put(tmp / "pack.zip", z.Finish());
    }
    const fs::path dest = tmp / "sd";
    fs::create_directories(dest);
    const Edition& dxPurple = FindPack(packs, "deluxe-x")->editions[0];
    UnpackArchive("deluxe-x", dxPurple, tmp / "pack.zip", dest);
    Check("zip: only the pack's folders, no apps/, no escapes, no links", Files(dest) == std::vector<std::string>{"mkwdx/Binaries/Code.pul", "riivolution/Deluxe.xml"});
    Check("zip: nothing written outside", !fs::exists(tmp / "evil.txt") && !fs::exists("/abs.txt.kf-test"));
    Check("zip: the member's bytes", ReadFile(dest / "mkwdx/Binaries/Code.pul") == Pul());
    {
        // A member that would land in the pack's save folder, which links out of the pack: refused.
        const fs::path sd2 = tmp / "sd2";
        fs::create_directories(sd2);
        LinkSaves("linktest", sd2);
        ZipOut z;
        z.Add("riivolution/save/x.bin", "x");
        Put(tmp / "through-link.zip", z.Finish());
        Check("zip: no file through the save folder's link",
              Raises([&] { ExtractZip(tmp / "through-link.zip", sd2, [](const std::string& r) { return std::optional<std::string>(r); }); }) &&
                  !fs::exists(CurrentPaths().saves / "linktest" / "x.bin"));
    }
    {
        // zip64 records forced on a small file: sizes and offsets from the zip64 extra and end record.
        ZipOut z;
        z.zip64 = true;
        const std::string big(300000, 'k');
        z.Add("a/stored.bin", "stored bytes", 0);
        z.Add("a/deflated.bin", big, 8);
        Put(tmp / "z64.zip", z.Finish());
        ZipReader r(tmp / "z64.zip");
        Check("zip64: both members listed with their sizes", r.Entries().size() == 2 && r.Entries()[1].size == big.size() && r.Entries()[1].localOffset > 0);
        const fs::path out = tmp / "z64";
        fs::create_directories(out);
        const size_t n = ExtractZip(tmp / "z64.zip", out, [](const std::string& rel) { return std::optional<std::string>(rel); });
        Check("zip64: stored and deflate members come out whole", n == 2 && ReadFile(out / "a/stored.bin") == "stored bytes" && ReadFile(out / "a/deflated.bin") == big);
        std::string bad = ReadFile(tmp / "z64.zip");
        bad[30 + std::strlen("a/stored.bin") + 20 + 2] ^= 0x55; // a byte of the stored member
        Put(tmp / "z64-bad.zip", bad);
        bool crc = false;
        try {
            ExtractZip(tmp / "z64-bad.zip", out, [](const std::string& rel) { return std::optional<std::string>(rel); });
        } catch (const ZipError&) {
            crc = true;
        }
        Check("zip: a damaged member is refused (CRC)", crc);
        Check("not a zip is no zip", !IsZipFile(pul) && IsZipFile(tmp / "z64.zip"));
    }

    // ---- downloads: where they may come from, Drive's confirm page
    Check("allowed: the catalogue's https hosts", UrlAllowed("https://cdn.update.rwfc.net/RetroRewind/zip/x.zip") &&
                                                      UrlAllowed("https://drive.usercontent.google.com/download?id=1"));
    Check("refused: http, other hosts, look-alikes", !UrlAllowed("http://update.rwfc.net/x") && !UrlAllowed("https://example.com/x.zip") &&
                                                         !UrlAllowed("https://update.rwfc.net.example.com/x") && !UrlAllowed("file:///etc/passwd"));
    setenv("KARTFRAME_MODS_TEST_ORIGIN", "http://127.0.0.1:8765", 1);
    Check("the test origin: that loopback origin only", UrlAllowed("http://127.0.0.1:8765/p.zip") && !UrlAllowed("http://127.0.0.1:8766/p.zip") &&
                                                            !UrlAllowed("http://example.com:8765/p.zip"));
    setenv("KARTFRAME_MODS_TEST_ORIGIN", "http://example.com:80", 1);
    Check("the test origin is never off this machine", !UrlAllowed("http://example.com/p.zip"));
    unsetenv("KARTFRAME_MODS_TEST_ORIGIN");
    {
        const std::string page =
            R"(<html><body><form id="download-form" action="https://drive.usercontent.google.com/download" method="get">)"
            R"(<input type="submit" value="Download anyway"/><input type="hidden" name="id" value="1S2t"><input type="hidden" name="export" value="download">)"
            R"(<input type="hidden" name="confirm" value="t"><input type="hidden" name="uuid" value="a b&amp;c"></form></body></html>)";
        Check("Drive's confirm page gives the download address",
              DriveConfirm(page) == "https://drive.usercontent.google.com/download?id=1S2t&export=download&confirm=t&uuid=a%20b%26c");
        bool quota = false;
        try {
            DriveConfirm("<html>Too many users have viewed or downloaded this file recently</html>");
        } catch (const ModError& e) {
            quota = std::string(e.what()).find("limiting") != std::string::npos;
        }
        Check("Drive's quota page says so", quota);
    }

    // ---- the descriptor setup.sh reads
    WriteDescriptor(*FindPack(packs, "deluxe-x"), dxPurple, "10.0");
    const std::string d = ReadFile(mods / "deluxe-x" / "profile.yml");
    Check("descriptor: overlay and Riivolution option", d.find("overlay_root: ../sd") != std::string::npos &&
                                                            d.find("xml: \"riivolution/Deluxe.xml\"") != std::string::npos && d.find("choice: 1") != std::string::npos);
    Check("descriptor: online-only code writes", d.find("- \"0x800EDE84+76\"") != std::string::npos && d.find("enable_retro_wfc: false") != std::string::npos);
    fs::remove_all(mods / "deluxe-x");

    // ---- the build beside a running game: idle priority, off CPU 7, 2 translator threads, 1 compile job
    {
        const BuildPolicy off = ChooseBuildPolicy(false, {0, 1, 2, 3, 4, 5, 6, 7});
        Check("no game: the build as setup.sh chooses", !off.gameRunning && off.cpus.empty() && off.threads == 0 && off.jobs == 0);
        const BuildPolicy on = ChooseBuildPolicy(true, {0, 1, 2, 3, 4, 5, 6, 7});
        Check("game running: CPUs 0-6, 2 threads, 1 job",
              on.gameRunning && on.cpus == std::vector<int>({0, 1, 2, 3, 4, 5, 6}) && on.threads == 2 && on.jobs == 1);
        Check("game running on SteamOS's 0-4: CPUs unchanged", ChooseBuildPolicy(true, {0, 1, 2, 3, 4}).cpus.empty());
        Check("game running, only CPU 7 allowed: kept", ChooseBuildPolicy(true, {7}).cpus.empty());
    }
    const auto policyRun = [&](const char* running) {
        setenv("KARTFRAME_MODS_GAME_RUNNING", running, 1);
        const fs::path files = tmp / "policy-files";
        Put(files / "files" / "Binaries" / "Code.pul", Pul());
        fs::create_directories(files / "riivolution");
        const int code = RunJob("add", "deluxe-x", "blue", files.string());
        unsetenv("KARTFRAME_MODS_GAME_RUNNING");
        std::istringstream in(ReadFile(mods / "deluxe-x" / "policy"));
        std::string threads, jobs, sched, nice, cpus;
        in >> threads >> jobs >> sched >> nice >> cpus;
        const std::string log = ReadFile(mods / "deluxe-x" / "build.log");
        fs::remove_all(mods / "deluxe-x");
        return std::vector<std::string>{std::to_string(code), threads, jobs, sched, nice, cpus, log.substr(0, log.find('\n'))};
    };
    {
        const auto idle = policyRun("1");
        bool hasSeven = false;
        for (const auto& c : AllowedCpusForTest()) hasSeven |= c == 7;
        const std::vector<int> used = ParseCpuList(idle[5]);
        const bool sevenOut = std::find(used.begin(), used.end(), 7) == used.end() && !used.empty();
        Check("game running: SCHED_IDLE (or nice 19), 2 threads, 1 job, CPU 7 left out",
              idle[0] == "0" && idle[1] == "2" && idle[2] == "1" && (idle[3] == "5" || idle[4] == "19") && (!hasSeven || sevenOut));
        Check("game running: build.log says what was chosen",
              idle[6].rfind("[mods] the game is running: the build at ", 0) == 0 && idle[6].find("2 translator threads, 1 compile job") != std::string::npos);
        const auto normal = policyRun("0");
        Check("no game: setup.sh's own parallelism, normal scheduling", normal[0] == "0" && normal[1] == "-" && normal[2] == "-" && normal[3] == "0");
        Check("no game: build.log says so", normal[6].rfind("[mods] the game is not running", 0) == 0);
    }

    // ---- add from file, then Update: a pack from my own file is never replaced by a download
    const fs::path disc = tmp / "blue-files";
    Put(disc / "files" / "Binaries" / "Code.pul", Pul());
    fs::create_directories(disc / "riivolution");
    int rc = RunJob("add", "deluxe-x", "blue", disc.string());
    Json st = ReadJsonFile(mods / "deluxe-x" / "state.json");
    Check("add from file: a disc edition installs", rc == 0 && st.Str("edition") == "blue" && st.Str("version") == "local" &&
                                                        fs::exists(mods / "deluxe-x" / "bin" / "kartframe"));
    Check("the job leaves Ready on the progress line", ReadFile(mods / "deluxe-x" / "progress").rfind("100 done Ready", 0) == 0);
    rc = RunJob("update", "deluxe-x", "", "");
    bool anyUpdate = false;
    for (const Json& p : Status()["packs"].Items()) anyUpdate |= p["update"].Truthy();
    Check("a pack from my file offers no Update", !anyUpdate);
    const Json st2 = ReadJsonFile(mods / "deluxe-x" / "state.json");
    Check("update leaves a pack from my file as it is", rc == 0 && !fs::exists(mods / "deluxe-x" / "error") &&
                                                            st2.Str("edition") == "blue" && st2.Str("version") == "local" &&
                                                            st2.Str("code_pul_sha256") == st.Str("code_pul_sha256") && st2["release"].IsNull());
    const fs::path rrf = tmp / "rr-files";
    Put(rrf / "RetroRewind6" / "Binaries" / "Code.pul", Pul());
    Put(rrf / "RetroRewind6" / "xml" / "RetroRewind6.xml", "<wiidisc/>");
    Put(rrf / "RetroRewind6" / "version.txt", "6.13.5\n");
    fs::create_directories(rrf / "riivolution");
    rc = RunJob("add", "retro-rewind", "", rrf.string());
    Check("Retro Rewind from a folder keeps its own version", rc == 0 && ReadJsonFile(mods / "retro-rewind" / "state.json").Str("version") == "6.13.5");
    st = ReadJsonFile(mods / "retro-rewind" / "state.json");
    st.Set("release", "2026-01-01");
    WriteAtomic(mods / "retro-rewind" / "state.json", st.Dump());
    Check("an older release than the entry's offers Update", PackStatus(Json(Status()), "retro-rewind")->Find("update")->AsBool());
    st.Set("release", "2026-11-06");
    WriteAtomic(mods / "retro-rewind" / "state.json", st.Dump());
    Check("the entry's release offers no Update", !PackStatus(Json(Status()), "retro-rewind")->Find("update")->AsBool());
    Remove("retro-rewind");
    fs::remove_all(mods / "deluxe-x");

    // ---- choosing the game, removing a pack, the status file
    Check("select refuses a pack that is not built", Raises([] { Select("deluxe-x"); }));
    Put(mods / "deluxe-x" / "bin" / "kartframe", "");
    Select("deluxe-x");
    Check("select writes mods/selected", Selected() == "deluxe-x");
    LinkSaves("deluxe-x", mods / "deluxe-x" / "sd");
    Put(CurrentPaths().saves / "deluxe-x" / "save.bin", "keep");
    WriteStatus();
    std::string s = ReadFile(mods / "status.toml");
    Check("status.toml names the choice and the packs", s.find("selected = \"deluxe-x\"") != std::string::npos &&
                                                            s.find("id = \"retro-rewind\"") != std::string::npos && s.find("direct = false") != std::string::npos &&
                                                            s.find("size = 5635584227") != std::string::npos);
    Remove("deluxe-x");
    Check("remove deletes the pack and keeps its saves", !fs::exists(mods / "deluxe-x") && fs::exists(CurrentPaths().saves / "deluxe-x" / "save.bin"));
    Check("removing the chosen pack starts the base game", Selected() == "base");

    // ---- detached jobs and what they leave on the row
    {
        // Add from a zip through the command line: the job runs in its own process and ends installed.
        ZipOut z;
        z.Add("mkwdx/Binaries/Code.pul", Pul());
        z.Add("riivolution/Deluxe.xml", "<wiidisc/>");
        Put(tmp / "purple.zip", z.Finish());
        rc = RunMain({"add", "deluxe-x", (tmp / "purple.zip").string(), "--edition", "purple"});
        const bool started = rc == 0 && fs::exists(mods / "deluxe-x" / "job.json");
        Check("add: the command returns at once with job.json written", started);
        Check("add: the detached job finishes", WaitJob("deluxe-x"));
        const Json status = Status();
        const Json* p = PackStatus(status, "deluxe-x");
        Check("add: the pack is installed and status.toml says so",
              p && p->Str("state") == "installed" && p->Str("edition") == "purple" &&
                  ReadFile(mods / "status.toml").find("state = \"installed\"") != std::string::npos);
        Check("add: the save folder links to mod-saves", fs::is_symlink(mods / "deluxe-x" / "sd" / "riivolution" / "save"));
        fs::remove_all(mods / "deluxe-x");
    }
    {
        // Install of an edition without a download: the job fails, and the row says why (the headset bug of
        // 2026-12-01 was a job that failed with nothing on the page).
        rc = RunMain({"install", "deluxe-x", "--edition", "blue"});
        Check("a failing job: the start itself succeeds", rc == 0);
        Check("a failing job: it ends", WaitJob("deluxe-x"));
        const Json status = Status();
        const Json* p = PackStatus(status, "deluxe-x");
        const std::string toml = ReadFile(mods / "status.toml");
        Check("a failing job: state failed with its sentence, in status.toml too",
              p && p->Str("state") == "failed" && p->Str("error").find("no direct download") != std::string::npos &&
                  toml.find("state = \"failed\"") != std::string::npos && toml.find("no direct download") != std::string::npos);
        Check("a failing job: the progress line says failed", ReadFile(mods / "deluxe-x" / "progress").rfind("0 failed ", 0) == 0);
        fs::remove_all(mods / "deluxe-x");
    }
    {
        // A job that cannot start (here: its progress file cannot be written) leaves the reason on the row.
        fs::create_directories(mods / "deluxe-x" / "progress" / "blocked");
        rc = RunMain({"install", "deluxe-x", "--edition", "purple"});
        const Json status = Status();
        const Json* p = PackStatus(status, "deluxe-x");
        Check("a job that fails to start: exit 1, no job.json", rc == 1 && !fs::exists(mods / "deluxe-x" / "job.json"));
        Check("a job that fails to start: state failed with the reason", p && p->Str("state") == "failed" &&
                                                                              p->Str("error").rfind("Could not start", 0) == 0 &&
                                                                              ReadFile(mods / "status.toml").find("Could not start") != std::string::npos);
        fs::remove_all(mods / "deluxe-x");
    }
    {
        // A job that runs already: refused without touching the row; one that died silently says so.
        Json job = Json::Object();
        job.Set("pid", static_cast<int64_t>(getpid()));
        WriteAtomic(mods / "deluxe-x" / "job.json", job.Dump());
        rc = RunMain({"install", "deluxe-x", "--edition", "purple"});
        Check("a running job: a second start is refused (exit 3) without an error", rc == 3 && !fs::exists(mods / "deluxe-x" / "error"));
        Check("a running job: state working", PackStatus(Json(Status()), "deluxe-x")->Str("state") == "working");
        const pid_t child = fork();
        if (child == 0) _exit(0);
        waitpid(child, nullptr, 0);
        job.Set("pid", static_cast<int64_t>(child));
        WriteAtomic(mods / "deluxe-x" / "job.json", job.Dump());
        const Json status = Status();
        const Json* p = PackStatus(status, "deluxe-x");
        Check("a job that died without a word: state failed, said on the row", p->Str("state") == "failed" && p->Str("error").find("stopped") != std::string::npos);
        fs::remove_all(mods / "deluxe-x");
    }
    {
        // Cancel stops the job's whole group (the build too) and clears the job.
        setenv("KF_TEST_SETUP_SLEEP", "30", 1);
        rc = RunMain({"add", "deluxe-x", disc.string(), "--edition", "blue"});
        bool building = false;
        for (int i = 0; i < 200 && !building; ++i) {
            building = ReadFile(mods / "deluxe-x" / "progress").rfind("60 compile", 0) == 0;
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        const auto t0 = std::chrono::steady_clock::now();
        RunMain({"cancel", "deluxe-x"});
        const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        while (waitpid(-1, nullptr, WNOHANG) > 0) {
        }
        Check("cancel: the job was building", rc == 0 && building);
        Check("cancel: it stops at once, job.json gone, Cancelled",
              took < 5.0 && RunningJob("deluxe-x").IsNull() && !fs::exists(mods / "deluxe-x" / "job.json") &&
                  ReadFile(mods / "deluxe-x" / "progress").rfind("0 cancelled", 0) == 0);
        unsetenv("KF_TEST_SETUP_SLEEP");
        fs::remove_all(mods / "deluxe-x");
    }
    {
        // After an app update (another kit): a pack built for the old kit is stale on its row until it is built
        // again; a build for this kit waiting in bin.next counts; rebuild needs no catalogue and no download.
        const fs::path dx = mods / "deluxe-x";
        const auto kitJson = [&](const std::string& fp) {
            Put(tmp / "kit" / "kit.json", "{\n  \"schema\": 1,\n  \"fingerprint\": \"" + fp + "\"\n}\n");
        };
        Put(dx / "bin" / "kartframe", "");
        Put(dx / "bin" / "kartframe.fingerprint", "kitA\n");
        Put(dx / "profile.yml", "id: deluxe-x\n");
        Put(dx / "sd" / "mkwdx" / "Binaries" / "Code.pul", Pul());
        Json st = Json::Object();
        st.Set("id", "deluxe-x");
        st.Set("edition", "purple");
        st.Set("version", "10.0");
        WriteAtomic(dx / "state.json", st.Dump());
        Check("stale: never without a kit (a development install)",
              !StaleBuild("deluxe-x") && !PackStatus(Json(Status()), "deluxe-x")->Find("stale")->AsBool());
        kitJson("kitA");
        Check("stale: not when built for the installed kit", !StaleBuild("deluxe-x"));
        kitJson("kitB");
        const Json status = Status();
        const Json* p = PackStatus(status, "deluxe-x");
        Check("stale: after an app update, still installed", p && p->Find("stale")->AsBool() && p->Str("state") == "installed");
        WriteStatus();
        Check("stale: status.toml says so", ReadFile(mods / "status.toml").find("stale = true") != std::string::npos);
        Put(dx / "bin.next" / "kartframe", "");
        Put(dx / "bin.next" / "kartframe.fingerprint", "kitB\n");
        Check("stale: a build for this kit still being written in bin.next does not count", StaleBuild("deluxe-x"));
        Put(dx / "bin.next" / "kartframe.build.txt", "kit_fingerprint=kitB\n");
        Check("stale: not with a finished build for this kit waiting in bin.next", !StaleBuild("deluxe-x"));
        fs::remove_all(dx / "bin.next");
        Check("stale: a pack that is not built is not stale", !StaleBuild("retro-rewind"));

        rc = RunJob("rebuild", "deluxe-x", "", "");
        const Json after = ReadJsonFile(dx / "state.json");
        Check("rebuild: built for the installed kit, no longer stale",
              rc == 0 && !StaleBuild("deluxe-x") && ReadFile(dx / "bin" / "kartframe.fingerprint") == "kitB\n");
        Check("rebuild: the build's progress says Updating for this version", ReadFile(dx / "progress-text") == "Updating for this version\n");
        Check("rebuild: Ready; the edition, version and pack files stay; the new build recorded",
              ReadFile(dx / "progress").rfind("100 done Ready", 0) == 0 && after.Str("edition") == "purple" && after.Str("version") == "10.0" &&
                  fs::exists(dx / "sd" / "mkwdx" / "Binaries" / "Code.pul") && after.Str("build").find("kitB") != std::string::npos);
        kitJson("kitC");
        rc = RunMain({"rebuild", "deluxe-x"});
        Check("rebuild from the command line: a detached job that ends built for the kit",
              rc == 0 && WaitJob("deluxe-x") && ReadFile(dx / "bin" / "kartframe.fingerprint") == "kitC\n" && !StaleBuild("deluxe-x"));
        fs::remove_all(dx / "sd");
        rc = RunJob("rebuild", "deluxe-x", "", "");
        Check("rebuild without the pack's files: refused, the reason on the row",
              rc == 1 && ReadFile(dx / "error").find("not installed") != std::string::npos);
        fs::remove_all(dx);
        fs::remove_all(tmp / "kit");
    }
    Check("bad ids are refused", RunMain({"install", "../x"}) == 2 && RunMain({"install", "deluxe-x", "--edition", "A B"}) == 2);

    fs::remove_all(tmp);
    std::cout << std::endl << (g_fails == 0 ? "all passed" : std::to_string(g_fails) + " failed") << std::endl;
    return g_fails ? 1 : 0;
}
