#pragma once
// kartframe-mods art-title: puts the KartFrame logo on the SteamGridDB Mario Kart Wii art in place of the game's
// own title, at install time (frame/art/art.py runs it; the downloaded art is never shipped).
//
//   kartframe-mods art-title --in ART.png --logo LOGO.png --out OUT.png --layout wide|portrait
//
// Each layout is one asset art.py downloads, measured by hand: its size, the old Wii ring (centre and outer
// radius) and the region the old title covers.
//   wide      SteamGridDB grid 263653 (Sho., 920x430): white backdrop with swoosh arcs running behind the title's
//             right end. The region is filled along the arcs' slant, from the rows above it to the rows below.
//   portrait  SteamGridDB grid 61323 (AVEX, 600x900): blue sky with a cloud behind the title. The region is
//             filled smoothly inward from its edge (a membrane fill), which keeps the sky's gradient and the
//             cloud's edge soft.
// The logo is then scaled so its ring has the old ring's radius and drawn with the rings' centres together, so
// KARTFRAME sits where MARIO KART was. LOGO.png (frame/art/logo.png, made by frame/art/tools/make_art.py)
// carries its ring as the tEXt chunk KartFrame-ring: "cx cy r" in its pixels.
//
// Exit status: 0 written, 1 failed (one line on stderr: unreadable file, wrong size, no ring in the logo, write
// failed), 2 bad arguments. Nothing is written on failure.

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace kf::art {

struct Image {
    int w = 0, h = 0;
    bool alpha = false;          // the file had an alpha channel (written back the same way)
    std::vector<uint8_t> rgba;   // w * h * 4, straight alpha
};

struct Ring {
    double cx = 0, cy = 0, r = 0;
};

struct Layout {
    const char* name;
    int w, h;                    // the asset's size
    Ring ring;                   // the old Wii ring: centre and outer radius
    double clearRadius;          // the disc cleared around the ring (the ring and its shadow)
    int x0, y0, x1, y1;          // the title's box, inclusive, cleared too
    bool membrane;               // fill: membrane (true) or along a slant (false)
    double slant;                // x step per row down, for the slant fill
};

const Layout* FindLayout(const std::string& name);

// libpng; every format is read as 8-bit RGBA. text: the tEXt/zTXt/iTXt chunks as key, value.
bool ReadPng(const std::string& path, Image& out, std::string& err, std::vector<std::pair<std::string, std::string>>* text = nullptr);
bool WritePng(const std::string& path, const Image& img, std::string& err, const std::vector<std::pair<std::string, std::string>>& text = {});

// The logo's ring from its KartFrame-ring text; false when it has none or it does not parse.
bool LogoRing(const std::vector<std::pair<std::string, std::string>>& text, Ring& ring);

// Clears the layout's region of art and draws the logo over it. art must have the layout's size.
bool Compose(const Image& art, const Image& logo, const Ring& logoRing, const Layout& layout, Image& out, std::string& err);

// The command line after "art-title".
int Main(const std::vector<std::string>& args);

} // namespace kf::art
