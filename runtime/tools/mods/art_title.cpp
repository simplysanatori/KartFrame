// kartframe-mods art-title (art_title.h says what it does).
#include "art_title.h"

#include <png.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <sstream>

namespace kf::art {

namespace {

// Measured on the assets art.py downloads (pixel indices; see art_title.h).
const Layout kLayouts[] = {
    {"wide", 920, 430, {242.0, 200.0, 72.0}, 78.0, 26, 156, 460, 202, false, -0.3},
    {"portrait", 600, 900, {238.7, 128.5, 74.5}, 83.0, 14, 84, 464, 127, true, 0.0},
};

constexpr int kMaxSide = 16384;
constexpr const char* kRingKey = "KartFrame-ring";

using TextList = std::vector<std::pair<std::string, std::string>>;

// ---- libpng ---------------------------------------------------------------------------------------------
// libpng reports errors by longjmp. The functions that call setjmp keep only plain locals set before it, and
// every C++ object they fill belongs to the caller.

struct PngError {
    char msg[200];
};

void OnPngError(png_structp png, png_const_charp m) {
    auto* e = static_cast<PngError*>(png_get_error_ptr(png));
    std::snprintf(e->msg, sizeof e->msg, "%s", m ? m : "libpng error");
    png_longjmp(png, 1);
}

void OnPngWarning(png_structp, png_const_charp) {}

bool ReadPngFile(FILE* f, PngError* pe, Image* img, TextList* text) {
    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, pe, OnPngError, OnPngWarning);
    if (!png) return false;
    png_infop info = png_create_info_struct(png);
    if (!info) {
        png_destroy_read_struct(&png, nullptr, nullptr);
        return false;
    }
    if (setjmp(png_jmpbuf(png))) {
        png_destroy_read_struct(&png, &info, nullptr);
        return false;
    }
    png_init_io(png, f);
    png_set_sig_bytes(png, 8);
    png_set_user_limits(png, kMaxSide, kMaxSide);
    png_read_info(png, info);
    const int type = png_get_color_type(png, info);
    const int depth = png_get_bit_depth(png, info);
    const bool trns = png_get_valid(png, info, PNG_INFO_tRNS) != 0;
    img->alpha = (type & PNG_COLOR_MASK_ALPHA) != 0 || trns;
    if (type == PNG_COLOR_TYPE_PALETTE) png_set_palette_to_rgb(png);
    if (type == PNG_COLOR_TYPE_GRAY && depth < 8) png_set_expand_gray_1_2_4_to_8(png);
    if (trns) png_set_tRNS_to_alpha(png);
    if (depth == 16) png_set_strip_16(png);
    if (type == PNG_COLOR_TYPE_GRAY || type == PNG_COLOR_TYPE_GRAY_ALPHA) png_set_gray_to_rgb(png);
    if (!img->alpha) png_set_filler(png, 0xff, PNG_FILLER_AFTER);
    const int passes = png_set_interlace_handling(png);
    png_read_update_info(png, info);
    img->w = static_cast<int>(png_get_image_width(png, info));
    img->h = static_cast<int>(png_get_image_height(png, info));
    if (png_get_rowbytes(png, info) != static_cast<size_t>(img->w) * 4) png_error(png, "unexpected row layout");
    img->rgba.assign(static_cast<size_t>(img->w) * img->h * 4, 0);
    for (int p = 0; p < passes; ++p)
        for (int y = 0; y < img->h; ++y) png_read_row(png, img->rgba.data() + static_cast<size_t>(y) * img->w * 4, nullptr);
    png_read_end(png, info);
    if (text) {
        png_textp t = nullptr;
        int n = 0;
        png_get_text(png, info, &t, &n);
        for (int i = 0; i < n; ++i) text->emplace_back(t[i].key ? t[i].key : "", t[i].text ? std::string(t[i].text, t[i].text_length) : "");
    }
    png_destroy_read_struct(&png, &info, nullptr);
    return true;
}

bool WritePngFile(FILE* f, PngError* pe, const Image* img, const TextList* text) {
    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, pe, OnPngError, OnPngWarning);
    if (!png) return false;
    png_infop info = png_create_info_struct(png);
    if (!info) {
        png_destroy_write_struct(&png, nullptr);
        return false;
    }
    if (setjmp(png_jmpbuf(png))) {
        png_destroy_write_struct(&png, &info);
        return false;
    }
    png_init_io(png, f);
    png_set_IHDR(png, info, static_cast<png_uint_32>(img->w), static_cast<png_uint_32>(img->h), 8,
                 img->alpha ? PNG_COLOR_TYPE_RGB_ALPHA : PNG_COLOR_TYPE_RGB, PNG_INTERLACE_NONE,
                 PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
    png_set_compression_level(png, 9);
    for (const auto& [key, value] : *text) {
        png_text t{};
        t.compression = PNG_TEXT_COMPRESSION_NONE;
        t.key = const_cast<char*>(key.c_str());
        t.text = const_cast<char*>(value.c_str());
        t.text_length = value.size();
        png_set_text(png, info, &t, 1);
    }
    png_write_info(png, info);
    if (!img->alpha) png_set_filler(png, 0, PNG_FILLER_AFTER); // rows stay RGBA in memory; the filler is dropped
    for (int y = 0; y < img->h; ++y)
        png_write_row(png, const_cast<png_bytep>(img->rgba.data() + static_cast<size_t>(y) * img->w * 4));
    png_write_end(png, info);
    png_destroy_write_struct(&png, &info);
    return true;
}

// ---- filling --------------------------------------------------------------------------------------------
// Pixels are premultiplied floats (0..255), four to a pixel.

using Pixels = std::vector<float>;

// Each pixel of the mask from the two edges of the mask along the slant (dx per row down), blended by distance.
void FillAlongSlant(Pixels& px, const std::vector<uint8_t>& mask, int w, int h, double slant) {
    const Pixels src = px;
    const auto at = [&](int y, double x, float* out) {
        x = std::clamp(x, 0.0, static_cast<double>(w - 1));
        const int x0 = std::min(static_cast<int>(x), w - 2);
        const float f = static_cast<float>(x - x0);
        const float* a = &src[(static_cast<size_t>(y) * w + x0) * 4];
        for (int c = 0; c < 4; ++c) out[c] = a[c] + (a[4 + c] - a[c]) * f;
    };
    const auto masked = [&](int y, double x) {
        const int xi = std::clamp(static_cast<int>(std::lround(x)), 0, w - 1);
        return mask[static_cast<size_t>(y) * w + xi] != 0;
    };
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if (!mask[static_cast<size_t>(y) * w + x]) continue;
            int up = 1, down = 1;
            while (y - up >= 0 && masked(y - up, x - slant * up)) ++up;
            while (y + down < h && masked(y + down, x + slant * down)) ++down;
            const bool hasUp = y - up >= 0, hasDown = y + down < h;
            float a[4], b[4];
            if (hasUp) at(y - up, x - slant * up, a);
            if (hasDown) at(y + down, x + slant * down, b);
            float* o = &px[(static_cast<size_t>(y) * w + x) * 4];
            for (int c = 0; c < 4; ++c) {
                if (hasUp && hasDown) o[c] = a[c] + (b[c] - a[c]) * (static_cast<float>(up) / static_cast<float>(up + down));
                else if (hasUp) o[c] = a[c];
                else if (hasDown) o[c] = b[c];
            }
        }
    }
}

// The smoothest fill that meets the mask's edge (each pixel the mean of its four neighbours), solved coarse to
// fine: each level starts from the level half its size.
void FillMembrane(Pixels& px, const std::vector<uint8_t>& mask, int w, int h, int iterations) {
    if (std::min(w, h) > 16) {
        const int w2 = (w + 1) / 2, h2 = (h + 1) / 2;
        Pixels small(static_cast<size_t>(w2) * h2 * 4, 0.0f);
        std::vector<uint8_t> smask(static_cast<size_t>(w2) * h2, 0);
        for (int y = 0; y < h2; ++y) {
            for (int x = 0; x < w2; ++x) {
                float sum[4] = {0, 0, 0, 0};
                int n = 0;
                for (int dy = 0; dy < 2; ++dy) {
                    for (int dx = 0; dx < 2; ++dx) {
                        const int sx = 2 * x + dx, sy = 2 * y + dy;
                        if (sx >= w || sy >= h || mask[static_cast<size_t>(sy) * w + sx]) continue;
                        const float* p = &px[(static_cast<size_t>(sy) * w + sx) * 4];
                        for (int c = 0; c < 4; ++c) sum[c] += p[c];
                        ++n;
                    }
                }
                float* o = &small[(static_cast<size_t>(y) * w2 + x) * 4];
                for (int c = 0; c < 4; ++c) o[c] = n ? sum[c] / static_cast<float>(n) : 0.0f;
                smask[static_cast<size_t>(y) * w2 + x] = n == 0;
            }
        }
        FillMembrane(small, smask, w2, h2, iterations);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                if (mask[static_cast<size_t>(y) * w + x])
                    std::memcpy(&px[(static_cast<size_t>(y) * w + x) * 4], &small[(static_cast<size_t>(y / 2) * w2 + x / 2) * 4], 4 * sizeof(float));
    }
    std::vector<int> todo;
    for (int i = 0; i < w * h; ++i)
        if (mask[i]) todo.push_back(i);
    for (int it = 0; it < iterations; ++it) {
        for (const int i : todo) {
            const int x = i % w, y = i / w;
            const int n[4] = {y > 0 ? i - w : i, y + 1 < h ? i + w : i, x > 0 ? i - 1 : i, x + 1 < w ? i + 1 : i};
            for (int c = 0; c < 4; ++c)
                px[static_cast<size_t>(i) * 4 + c] = 0.25f * (px[static_cast<size_t>(n[0]) * 4 + c] + px[static_cast<size_t>(n[1]) * 4 + c] +
                                                              px[static_cast<size_t>(n[2]) * 4 + c] + px[static_cast<size_t>(n[3]) * 4 + c]);
        }
    }
}

// ---- the logo -------------------------------------------------------------------------------------------

// Box-filter weights of a 1-D scale: destination pixel d covers source [(d - off) / s, (d + 1 - off) / s).
struct Taps {
    int first = 0;                       // first destination pixel
    std::vector<std::vector<std::pair<int, float>>> taps; // per destination pixel: (source pixel, weight)
};

Taps ScaleTaps(int srcLen, int dstLen, double s, double off) {
    Taps t;
    const int d0 = std::max(0, static_cast<int>(std::floor(off)));
    const int d1 = std::min(dstLen, static_cast<int>(std::ceil(off + srcLen * s)));
    t.first = d0;
    for (int d = d0; d < d1; ++d) {
        const double a = (d - off) / s, b = (d + 1 - off) / s;
        std::vector<std::pair<int, float>> row;
        for (int i = std::max(0, static_cast<int>(std::floor(a))); i < std::min(srcLen, static_cast<int>(std::ceil(b))); ++i) {
            const double cover = std::min(b, i + 1.0) - std::max(a, static_cast<double>(i));
            if (cover > 0) row.emplace_back(i, static_cast<float>(cover * s));
        }
        t.taps.push_back(std::move(row));
    }
    return t;
}

void DrawLogo(Pixels& px, int w, int h, const Image& logo, const Ring& logoRing, const Ring& at) {
    const double s = at.r / logoRing.r;
    // pixel indices to continuous coordinates: a pixel's centre is at index + 0.5
    const Taps tx = ScaleTaps(logo.w, w, s, (at.cx + 0.5) - (logoRing.cx + 0.5) * s);
    const Taps ty = ScaleTaps(logo.h, h, s, (at.cy + 0.5) - (logoRing.cy + 0.5) * s);
    const int cols = static_cast<int>(tx.taps.size());
    // across: every logo row to the destination's columns
    Pixels across(static_cast<size_t>(logo.h) * cols * 4, 0.0f);
    for (int v = 0; v < logo.h; ++v) {
        for (int c = 0; c < cols; ++c) {
            float* o = &across[(static_cast<size_t>(v) * cols + c) * 4];
            for (const auto& [u, wt] : tx.taps[c]) {
                const uint8_t* p = &logo.rgba[(static_cast<size_t>(v) * logo.w + u) * 4];
                const float a = p[3] / 255.0f;
                o[0] += wt * p[0] * a;
                o[1] += wt * p[1] * a;
                o[2] += wt * p[2] * a;
                o[3] += wt * p[3];
            }
        }
    }
    // down, then over the art
    for (size_t r = 0; r < ty.taps.size(); ++r) {
        const int y = ty.first + static_cast<int>(r);
        for (int c = 0; c < cols; ++c) {
            float l[4] = {0, 0, 0, 0};
            for (const auto& [v, wt] : ty.taps[r]) {
                const float* p = &across[(static_cast<size_t>(v) * cols + c) * 4];
                for (int k = 0; k < 4; ++k) l[k] += wt * p[k];
            }
            float* d = &px[(static_cast<size_t>(y) * w + tx.first + c) * 4];
            const float keep = 1.0f - std::clamp(l[3] / 255.0f, 0.0f, 1.0f);
            for (int k = 0; k < 4; ++k) d[k] = l[k] + d[k] * keep;
        }
    }
}

bool WriteAtomically(const std::string& path, const Image& img, std::string& err, const TextList& text) {
    const std::string part = path + ".part";
    FILE* f = std::fopen(part.c_str(), "wb");
    if (!f) {
        err = "cannot write " + path + ": " + std::strerror(errno);
        return false;
    }
    PngError pe{};
    const bool ok = WritePngFile(f, &pe, &img, &text);
    const bool closed = std::fclose(f) == 0;
    if (!ok || !closed || std::rename(part.c_str(), path.c_str()) != 0) {
        err = "cannot write " + path + ": " + (!ok ? std::string(pe.msg[0] ? pe.msg : "libpng error") : std::string(std::strerror(errno)));
        std::remove(part.c_str());
        return false;
    }
    return true;
}

} // namespace

const Layout* FindLayout(const std::string& name) {
    for (const Layout& l : kLayouts)
        if (name == l.name) return &l;
    return nullptr;
}

bool ReadPng(const std::string& path, Image& out, std::string& err, TextList* text) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) {
        err = "cannot read " + path + ": " + std::strerror(errno);
        return false;
    }
    unsigned char sig[8];
    if (std::fread(sig, 1, 8, f) != 8 || png_sig_cmp(sig, 0, 8) != 0) {
        std::fclose(f);
        err = path + " is not a PNG";
        return false;
    }
    PngError pe{};
    Image img;
    TextList t;
    const bool ok = ReadPngFile(f, &pe, &img, text ? &t : nullptr);
    std::fclose(f);
    if (!ok) {
        err = "cannot read " + path + ": " + (pe.msg[0] ? pe.msg : "libpng error");
        return false;
    }
    out = std::move(img);
    if (text) *text = std::move(t);
    return true;
}

bool WritePng(const std::string& path, const Image& img, std::string& err, const TextList& text) {
    if (img.w <= 0 || img.h <= 0 || img.rgba.size() != static_cast<size_t>(img.w) * img.h * 4) {
        err = "cannot write " + path + ": empty image";
        return false;
    }
    return WriteAtomically(path, img, err, text);
}

bool LogoRing(const TextList& text, Ring& ring) {
    for (const auto& [key, value] : text) {
        if (key != kRingKey) continue;
        std::istringstream in(value);
        Ring r;
        if (in >> r.cx >> r.cy >> r.r && r.r > 0) {
            ring = r;
            return true;
        }
    }
    return false;
}

bool Compose(const Image& art, const Image& logo, const Ring& logoRing, const Layout& layout, Image& out, std::string& err) {
    if (art.w != layout.w || art.h != layout.h) {
        err = "the art is " + std::to_string(art.w) + "x" + std::to_string(art.h) + ", the " + layout.name + " layout needs " +
              std::to_string(layout.w) + "x" + std::to_string(layout.h);
        return false;
    }
    if (logo.w <= 0 || logo.h <= 0 || logoRing.r <= 0) {
        err = "the logo is empty or has no ring";
        return false;
    }
    const int w = art.w, h = art.h;
    Pixels px(static_cast<size_t>(w) * h * 4);
    for (size_t i = 0; i < static_cast<size_t>(w) * h; ++i) {
        const float a = art.rgba[i * 4 + 3] / 255.0f;
        for (int c = 0; c < 3; ++c) px[i * 4 + c] = art.rgba[i * 4 + c] * a;
        px[i * 4 + 3] = art.rgba[i * 4 + 3];
    }
    std::vector<uint8_t> mask(static_cast<size_t>(w) * h, 0);
    const Ring& ring = layout.ring;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const bool box = x >= layout.x0 && x <= layout.x1 && y >= layout.y0 && y <= layout.y1;
            const bool disc = std::hypot(x - ring.cx, y - ring.cy) <= layout.clearRadius;
            mask[static_cast<size_t>(y) * w + x] = box || disc;
        }
    }
    if (layout.membrane) FillMembrane(px, mask, w, h, 300);
    else FillAlongSlant(px, mask, w, h, layout.slant);
    DrawLogo(px, w, h, logo, logoRing, ring);
    Image o;
    o.w = w;
    o.h = h;
    o.alpha = art.alpha;
    o.rgba.resize(px.size());
    for (size_t i = 0; i < static_cast<size_t>(w) * h; ++i) {
        const float a = std::clamp(px[i * 4 + 3], 0.0f, 255.0f);
        for (int c = 0; c < 3; ++c) {
            const float v = a > 0.0f ? px[i * 4 + c] * 255.0f / a : 0.0f;
            o.rgba[i * 4 + c] = static_cast<uint8_t>(std::clamp(v, 0.0f, 255.0f) + 0.5f);
        }
        o.rgba[i * 4 + 3] = o.alpha ? static_cast<uint8_t>(a + 0.5f) : 255;
    }
    out = std::move(o);
    return true;
}

int Main(const std::vector<std::string>& args) {
    std::string in, logoPath, outPath, layoutName;
    for (size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        const bool hasValue = i + 1 < args.size();
        if (a == "--in" && hasValue) in = args[++i];
        else if (a == "--logo" && hasValue) logoPath = args[++i];
        else if (a == "--out" && hasValue) outPath = args[++i];
        else if (a == "--layout" && hasValue) layoutName = args[++i];
        else {
            in.clear();
            break;
        }
    }
    const Layout* layout = FindLayout(layoutName);
    if (in.empty() || logoPath.empty() || outPath.empty() || !layout) {
        std::cerr << "usage: kartframe-mods art-title --in ART.png --logo LOGO.png --out OUT.png --layout wide|portrait" << std::endl;
        return 2;
    }
    std::string err;
    Image art, logo, out;
    TextList text;
    Ring logoRing;
    if (!ReadPng(in, art, err) || !ReadPng(logoPath, logo, err, &text)) {
        std::cerr << "art-title: " << err << std::endl;
        return 1;
    }
    if (!LogoRing(text, logoRing)) {
        std::cerr << "art-title: " << logoPath << " has no " << kRingKey << " text (frame/art/tools/make_art.py writes it)" << std::endl;
        return 1;
    }
    if (!Compose(art, logo, logoRing, *layout, out, err) || !WritePng(outPath, out, err)) {
        std::cerr << "art-title: " << err << std::endl;
        return 1;
    }
    return 0;
}

} // namespace kf::art
