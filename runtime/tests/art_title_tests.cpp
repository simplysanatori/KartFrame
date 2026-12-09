// Tests for kartframe-mods art-title (tools/mods/art_title.h): drawn images with a known backdrop, an old
// "title" in red and a plain blue logo, so what is cleared and where the logo lands can be checked by pixel; bad
// input refused; and the shipped frame/art/logo.png through the real kartframe-mods.

#include "art_title.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include <sys/wait.h>
#include <unistd.h>

using namespace kf::art;
namespace fs = std::filesystem;

namespace {

int g_fails = 0;

void Check(const std::string& name, bool ok) {
    std::cout << (ok ? "ok   " : "FAIL ") << name << std::endl;
    if (!ok) ++g_fails;
}

const uint8_t* Px(const Image& img, int x, int y) {
    return &img.rgba[(static_cast<size_t>(y) * img.w + x) * 4];
}

bool Near(const uint8_t* p, int r, int g, int b, int tol = 2) {
    return std::abs(p[0] - r) <= tol && std::abs(p[1] - g) <= tol && std::abs(p[2] - b) <= tol;
}

// A grey backdrop that brightens down the rows (what the fills must rebuild), with the old title (a red box and
// a red ring) at the layout's place.
int Backdrop(int y) {
    return 120 + y / 8;
}

Image OldArt(const Layout& l) {
    Image img;
    img.w = l.w;
    img.h = l.h;
    img.rgba.resize(static_cast<size_t>(l.w) * l.h * 4);
    for (int y = 0; y < l.h; ++y) {
        for (int x = 0; x < l.w; ++x) {
            uint8_t* p = &img.rgba[(static_cast<size_t>(y) * l.w + x) * 4];
            const int v = Backdrop(y);
            p[0] = p[1] = p[2] = static_cast<uint8_t>(v);
            p[3] = 255;
            const double d = std::hypot(x - l.ring.cx, y - l.ring.cy);
            const bool title = x >= l.x0 + 6 && x <= l.x1 - 6 && y >= l.y0 + 4 && y <= l.y1 - 4;
            if (title || (d <= l.ring.r && d >= l.ring.r - 10)) {
                p[0] = 230;
                p[1] = 20;
                p[2] = 20;
            }
        }
    }
    return img;
}

// A logo of 300x200: a blue disc of radius 60 at (150, 100), the rest transparent.
Image BlueLogo() {
    Image img;
    img.w = 300;
    img.h = 200;
    img.alpha = true;
    img.rgba.assign(300 * 200 * 4, 0);
    for (int y = 0; y < 200; ++y) {
        for (int x = 0; x < 300; ++x) {
            if (std::hypot(x - 150, y - 100) <= 60) {
                uint8_t* p = &img.rgba[(static_cast<size_t>(y) * 300 + x) * 4];
                p[0] = 20;
                p[1] = 60;
                p[2] = 220;
                p[3] = 255;
            }
        }
    }
    return img;
}

bool NoRedLeft(const Image& img) {
    for (size_t i = 0; i < img.rgba.size(); i += 4)
        if (img.rgba[i] > 200 && img.rgba[i + 1] < 60) return false;
    return true;
}

int Run(const std::string& cmd) {
    const int rc = std::system((cmd + " 2> \"$KF_ART_ERR\"").c_str());
    return WIFEXITED(rc) ? WEXITSTATUS(rc) : -1;
}

std::string Q(const fs::path& p) {
    return "'" + p.string() + "'";
}

std::string ReadFile(const fs::path& p) {
    std::ifstream f(p);
    return std::string(std::istreambuf_iterator<char>(f), {});
}

} // namespace

int main() {
    char tmpl[] = "/tmp/kf-art-test-XXXXXX";
    const fs::path tmp = mkdtemp(tmpl);
    const fs::path errFile = tmp / "stderr";
    setenv("KF_ART_ERR", errFile.c_str(), 1);
    std::string err;

    // the logo's ring travels in its tEXt chunk
    const Image blue = BlueLogo();
    Check("a logo with its ring text is written", WritePng((tmp / "logo.png").string(), blue, err, {{"KartFrame-ring", "150 100 60"}}));
    Image logo;
    std::vector<std::pair<std::string, std::string>> text;
    Ring ring;
    Check("and read back with the text", ReadPng((tmp / "logo.png").string(), logo, err, &text) && logo.w == 300 && logo.alpha &&
                                             LogoRing(text, ring) && ring.cx == 150 && ring.cy == 100 && ring.r == 60);

    for (const char* name : {"wide", "portrait"}) {
        const Layout& l = *FindLayout(name);
        const std::string n = name;
        Image out;
        const bool ok = Compose(OldArt(l), logo, ring, l, out, err);
        Check(n + ": composed", ok && out.w == l.w && out.h == l.h && !out.alpha);
        if (!ok) continue;
        Check(n + ": the old title is gone (no red left)", NoRedLeft(out));
        // the box's left end, beside the logo's disc: the backdrop again
        const int bx = l.x0 + 10, by = (l.y0 + l.y1) / 2;
        Check(n + ": the cleared box shows the backdrop", Near(Px(out, bx, by), Backdrop(by), Backdrop(by), Backdrop(by), 3));
        // the logo's disc, scaled to the old ring's radius, on the old ring's centre
        const int cx = static_cast<int>(l.ring.cx), cy = static_cast<int>(l.ring.cy);
        Check(n + ": the logo is on the ring's centre", Near(Px(out, cx, cy), 20, 60, 220));
        Check(n + ": and as wide as the old ring", Near(Px(out, static_cast<int>(l.ring.cx + l.ring.r - 3), cy), 20, 60, 220) &&
                                                       Near(Px(out, static_cast<int>(l.ring.cx - l.ring.r + 3), cy), 20, 60, 220));
        const int ox = static_cast<int>(l.ring.cx + l.ring.r + 3);
        Check(n + ": not wider", Near(Px(out, ox, cy), Backdrop(cy), Backdrop(cy), Backdrop(cy), 3));
        // far from the title: the art untouched
        const Image old = OldArt(l);
        Check(n + ": the rest is untouched", Px(out, l.w - 5, l.h - 5)[0] == Px(old, l.w - 5, l.h - 5)[0] &&
                                                 Px(out, l.w / 2, l.h - 40)[1] == Px(old, l.w / 2, l.h - 40)[1]);
    }

    // bad input
    Image out;
    Image small = OldArt(*FindLayout("wide"));
    small.w = 919;
    small.rgba.resize(static_cast<size_t>(919) * small.h * 4);
    Check("the wrong size is refused", !Compose(small, logo, ring, *FindLayout("wide"), out, err) && err.find("920x430") != std::string::npos);
    Check("an unknown layout is not found", FindLayout("square") == nullptr);
    std::ofstream(tmp / "not.png") << "not a png";
    Check("a file that is not a PNG is refused", !ReadPng((tmp / "not.png").string(), out, err) && err.find("not a PNG") != std::string::npos);
    Check("a missing file is refused", !ReadPng((tmp / "missing.png").string(), out, err) && err.find("cannot read") != std::string::npos);
    {
        std::ifstream in(tmp / "logo.png", std::ios::binary);
        std::string bytes((std::istreambuf_iterator<char>(in)), {});
        std::ofstream(tmp / "cut.png", std::ios::binary) << bytes.substr(0, bytes.size() / 2);
    }
    Check("a cut-off PNG is refused", !ReadPng((tmp / "cut.png").string(), out, err) && err.find("cannot read") != std::string::npos);
    Check("a logo without ring text has no ring", WritePng((tmp / "plain.png").string(), blue, err) &&
                                                      ReadPng((tmp / "plain.png").string(), logo, err, &text) && !LogoRing(text, ring));

    // the command line, with the shipped logo
    const std::string tool = Q(KF_MODS_TOOL) + " art-title";
    for (const char* name : {"wide", "portrait"}) {
        const Layout& l = *FindLayout(name);
        const std::string n = name;
        const fs::path art = tmp / (n + "-art.png"), res = tmp / (n + "-out.png");
        WritePng(art.string(), OldArt(l), err);
        const int rc = Run(tool + " --in " + Q(art) + " --logo " + Q(KF_ART_LOGO) + " --out " + Q(res) + " --layout " + n);
        Image o;
        Check(n + " with frame/art/logo.png: written", rc == 0 && ReadPng(res.string(), o, err) && o.w == l.w && o.h == l.h);
        if (o.w != l.w) continue;
        const uint8_t* band = Px(o, static_cast<int>(l.ring.cx + l.ring.r - 4), static_cast<int>(l.ring.cy));
        Check(n + ": the logo's blue ring is on the old ring", band[2] > band[0] + 60);
        const uint8_t* glass = Px(o, static_cast<int>(l.ring.cx), static_cast<int>(l.ring.cy + l.ring.r * 0.75));
        Check(n + ": its glass under Wii", glass[0] > 200 && glass[1] > 200 && glass[2] > 200);
        int dark = 0;
        for (int y = static_cast<int>(l.ring.cy - l.ring.r * 0.7); y < static_cast<int>(l.ring.cy - l.ring.r * 0.1); ++y)
            for (int x = static_cast<int>(l.ring.cx - 200); x < static_cast<int>(l.ring.cx - 100); ++x)
                if (Px(o, x, y)[0] < 110) ++dark;
        Check(n + ": KARTFRAME's dark chrome left of the ring", dark > 500);
        Check(n + ": no red left", NoRedLeft(o));
    }
    const fs::path wideArt = tmp / "wide-art.png", portraitArt = tmp / "portrait-art.png", res = tmp / "res.png";
    Check("the wrong layout for the size: exit 1, one line",
          Run(tool + " --in " + Q(wideArt) + " --logo " + Q(KF_ART_LOGO) + " --out " + Q(res) + " --layout portrait") == 1 &&
              ReadFile(errFile).find("needs 600x900") != std::string::npos && !fs::exists(res));
    const std::string errLine = ReadFile(errFile);
    Check("the reason is one line", std::count(errLine.begin(), errLine.end(), '\n') == 1);
    Check("a logo without ring text: exit 1",
          Run(tool + " --in " + Q(wideArt) + " --logo " + Q(tmp / "plain.png") + " --out " + Q(res) + " --layout wide") == 1 &&
              ReadFile(errFile).find("KartFrame-ring") != std::string::npos && !fs::exists(res));
    Check("a missing input: exit 1", Run(tool + " --in " + Q(tmp / "missing.png") + " --logo " + Q(KF_ART_LOGO) + " --out " + Q(res) +
                                         " --layout wide") == 1 && !fs::exists(res));
    Check("an unwritable output: exit 1", Run(tool + " --in " + Q(wideArt) + " --logo " + Q(KF_ART_LOGO) + " --out " +
                                              Q(tmp / "no" / "such" / "dir.png") + " --layout wide") == 1);
    Check("bad arguments: exit 2", Run(tool + " --in " + Q(wideArt) + " --layout wide") == 2 &&
                                       Run(tool + " --in " + Q(wideArt) + " --logo x --out y --layout square") == 2 &&
                                       Run(tool + " --bogus") == 2);

    fs::remove_all(tmp);
    std::cout << std::endl << (g_fails == 0 ? "all passed" : std::to_string(g_fails) + " failed") << std::endl;
    return g_fails ? 1 : 0;
}
