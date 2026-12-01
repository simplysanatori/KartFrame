// Copyright 2026 AzaharFrame contributors
// Licensed under GPLv3 or any later version
//
// Adapted from GalaxyFrame's ui_canvas (same author).

#include "md3/ui_canvas.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "md3/md3_fonts.h" // the fallback face (46 KB already in the binary)
#include "md3/ui_font.h"
#include "md3/ui_ttf.h"

namespace kf::ui {

namespace {

struct Font {
    const font::Face* face = nullptr;
    std::vector<uint8_t> coverage; // face->width x face->height
    bool has(uint32_t code) const {
        if (code >= 32 && code < 127) {
            return true;
        }
        for (int i = 95; i < face->count; i++) {
            if (face->glyphs[i].code == code) {
                return true;
            }
        }
        return false;
    }
    const font::Glyph* glyph(uint32_t code) const {
        if (code >= 32 && code < 127) {
            return &face->glyphs[code - 32];
        }
        for (int i = 95; i < face->count; i++) {
            if (face->glyphs[i].code == code) {
                return &face->glyphs[i];
            }
        }
        return &face->glyphs['?' - 32];
    }
};
Font g_fonts[2];

int Base64Value(char c) {
    if (c >= 'A' && c <= 'Z')
        return c - 'A';
    if (c >= 'a' && c <= 'z')
        return c - 'a' + 26;
    if (c >= '0' && c <= '9')
        return c - '0' + 52;
    if (c == '+')
        return 62;
    if (c == '/')
        return 63;
    return -1;
}

// Next code point of UTF-8 text (a malformed byte is its Latin-1 character, ui_ttf.h).
uint32_t NextCode(const char*& s) {
    return NextUtf8(s, s + std::strlen(s));
}

// The baked atlases hold ASCII and a few symbols only. Any other character is drawn from the
// menu's TrueType face (Google Sans Flex Bold, Latin subset: Latin-1 Supplement, Latin
// Extended-A, general punctuation) at the atlas's size; one it lacks too is folded to something
// plain (a curly quote to the straight one, an accented letter to its base, else "?").
// Memory: no atlas growth; the face (about 60 KB) is decoded once, lazily, when text beyond ASCII is first drawn or measured.
TtfFont& Fallback() {
    static TtfFont face;
    static const bool loaded = face.LoadBase64(kf::md3::Fonts::kSans700);
    (void)loaded;
    return face;
}

// For text with a character beyond ASCII: `out` is `s` with every character the atlas and the
// face both lack replaced (FoldedCode), true. False (out untouched) for plain ASCII.
bool Normalise(const Font& f, const char* s, std::string& out) {
    const char* p = s;
    while (*p && static_cast<uint8_t>(*p) < 0x80) {
        p++;
    }
    if (!*p) {
        return false;
    }
    TtfFont& ttf = Fallback();
    out.assign(s, p);
    while (*p) {
        const char* start = p;
        const uint32_t cp = NextCode(p);
        if (cp < 0x80 || f.has(cp) || (ttf.Ok() && ttf.HasGlyph(cp))) {
            out += Utf8Of(cp); // also repairs a malformed byte
        } else {
            out += FoldedText(cp);
        }
        (void)start;
    }
    return true;
}

// Signed distance shapes, anti-aliased over a pixel.
template <class Dist, class Paint>
void Fill(Canvas& cv, float x0, float y0, float x1, float y1, Dist dist, Paint paint) {
    const int ix0 = static_cast<int>(std::fmax(0.0f, std::floor(x0 - 1.0f)));
    const int iy0 = static_cast<int>(std::fmax(0.0f, std::floor(y0 - 1.0f)));
    const int ix1 = static_cast<int>(std::fmin(static_cast<float>(cv.w), std::ceil(x1 + 1.0f)));
    const int iy1 = static_cast<int>(std::fmin(static_cast<float>(cv.h), std::ceil(y1 + 1.0f)));
    for (int y = iy0; y < iy1; y++) {
        for (int x = ix0; x < ix1; x++) {
            const float d = dist(x + 0.5f, y + 0.5f);
            const float cov = std::fmin(1.0f, std::fmax(0.0f, 0.5f - d));
            if (cov > 0.0f) {
                paint(x, y, cov);
            }
        }
    }
}

float RoundRectDist(float x, float y, float cx, float cy, float hx, float hy, float radius) {
    const float qx = std::fabs(x - cx) - hx + radius;
    const float qy = std::fabs(y - cy) - hy + radius;
    const float ox = std::fmax(qx, 0.0f), oy = std::fmax(qy, 0.0f);
    return std::sqrt(ox * ox + oy * oy) + std::fmin(std::fmax(qx, qy), 0.0f) - radius;
}

// The same with a radius per corner: the quadrant's own (tl, tr, br, bl).
float RoundRectDist4(float x, float y, float cx, float cy, float hx, float hy, const float r[4]) {
    const float radius = x < cx ? (y < cy ? r[0] : r[3]) : (y < cy ? r[1] : r[2]);
    return RoundRectDist(x, y, cx, cy, hx, hy, radius);
}

// Distance to the segment (x0, y0)-(x1, y1).
float SegmentDist(float x, float y, float x0, float y0, float x1, float y1) {
    const float dx = x1 - x0, dy = y1 - y0;
    const float len2 = dx * dx + dy * dy;
    float t = len2 > 0.0f ? ((x - x0) * dx + (y - y0) * dy) / len2 : 0.0f;
    t = std::clamp(t, 0.0f, 1.0f);
    const float ex = x - (x0 + t * dx), ey = y - (y0 + t * dy);
    return std::sqrt(ex * ex + ey * ey);
}

} // namespace

void InitFonts() {
    if (g_fonts[0].face) {
        return;
    }
    for (int f = 0; f < 2; f++) {
        const font::Face& face = font::kFaces[f];
        std::vector<uint8_t> packed;
        uint32_t bits = 0;
        int nbits = 0;
        for (const char* p = face.atlas; *p; p++) {
            const int v = Base64Value(*p);
            if (v < 0)
                continue;
            bits = (bits << 6) | static_cast<uint32_t>(v);
            nbits += 6;
            if (nbits >= 8) {
                nbits -= 8;
                packed.push_back(static_cast<uint8_t>(bits >> nbits));
            }
        }
        Font& fnt = g_fonts[f];
        fnt.face = &face;
        fnt.coverage.assign(static_cast<size_t>(face.width) * face.height, 0);
        for (size_t i = 0; i < fnt.coverage.size(); i++) {
            const uint8_t b = i / 2 < packed.size() ? packed[i / 2] : 0;
            fnt.coverage[i] = static_cast<uint8_t>(((i & 1) ? (b & 15) : (b >> 4)) * 17);
        }
    }
}

// Width in quarter pixels of one code point: the atlas's, else the fallback face's.
static float Advance(const Font& f, uint32_t cp) {
    if (cp < 0x80 || f.has(cp)) {
        return f.glyph(cp)->advance * 0.25f;
    }
    return Fallback().Width(static_cast<float>(f.face->size), Utf8Of(cp));
}

float TextWidth(int font, const char* s) {
    const Font& f = g_fonts[font];
    std::string norm;
    if (Normalise(f, s, norm)) {
        s = norm.c_str();
        float w = 0.0f;
        while (*s) {
            w += Advance(f, NextCode(s));
        }
        return w;
    }
    float w = 0.0f;
    while (*s) {
        w += f.glyph(NextCode(s))->advance * 0.25f;
    }
    return w;
}

std::vector<std::string> WrapText(int font, const std::string& s, float width, int max_lines) {
    return WrapText([font](const std::string& t) { return TextWidth(font, t.c_str()); }, s, width,
                    max_lines);
}

std::vector<std::string> WrapText(const std::function<float(const std::string&)>& width_of,
                                  const std::string& s, float width, int max_lines) {
    std::vector<std::string> lines;
    if (s.empty() || max_lines <= 0) {
        return lines;
    }
    const auto fits = [&](const std::string& t) { return width_of(t) <= width; };

    // Shortens `t` until `t + "..."` fits.
    const auto ellipsize = [&](std::string t) {
        while (!t.empty() && !fits(t + "...")) {
            // Drop one whole UTF-8 sequence.
            size_t n = t.size() - 1;
            while (n > 0 && (static_cast<uint8_t>(t[n]) & 0xC0) == 0x80)
                n--;
            t.resize(n);
        }
        while (!t.empty() && t.back() == ' ')
            t.pop_back();
        return t + "...";
    };

    std::string line;
    size_t i = 0;
    while (i < s.size()) {
        size_t j = i;
        while (j < s.size() && s[j] == ' ')
            j++;
        size_t k = j;
        while (k < s.size() && s[k] != ' ')
            k++;
        std::string word = s.substr(j, k - j);
        const std::string sep = line.empty() ? std::string() : " ";
        i = k;
        if (word.empty()) {
            continue; // trailing spaces
        }

        if (fits(line + sep + word)) {
            line += sep + word;
            continue;
        }
        if (!line.empty()) {
            lines.push_back(line);
            line.clear();
            if (static_cast<int>(lines.size()) == max_lines) {
                lines.back() = ellipsize(lines.back() + " " + word);
                return lines;
            }
        }
        // `word` starts a fresh line; split it if it is wider than a line.
        while (!word.empty() && !fits(word)) {
            size_t n = word.size();
            do {
                n--;
                while (n > 0 && (static_cast<uint8_t>(word[n]) & 0xC0) == 0x80)
                    n--;
            } while (n > 1 && !fits(word.substr(0, n)));
            if (n == 0)
                n = 1;
            if (static_cast<int>(lines.size()) + 1 == max_lines) {
                lines.push_back(ellipsize(word + (i < s.size() ? s.substr(i) : "")));
                return lines;
            }
            lines.push_back(word.substr(0, n));
            word.erase(0, n);
        }
        line = word;
    }
    if (!line.empty()) {
        lines.push_back(line);
    }
    return lines;
}

void Canvas::Init(int width, int height) {
    w = width;
    h = height;
    px.assign(static_cast<size_t>(w) * h, 0);
    ResetClip();
}

void Canvas::SetClip(float x0, float y0, float x1, float y1) {
    clip_x0 = std::clamp(static_cast<int>(std::floor(x0)), 0, w);
    clip_y0 = std::clamp(static_cast<int>(std::floor(y0)), 0, h);
    clip_x1 = std::clamp(static_cast<int>(std::ceil(x1)), clip_x0, w);
    clip_y1 = std::clamp(static_cast<int>(std::ceil(y1)), clip_y0, h);
}

void Canvas::ResetClip() {
    clip_x0 = 0;
    clip_y0 = 0;
    clip_x1 = w;
    clip_y1 = h;
}

void Canvas::Clear(const Color& c) {
    const auto to8 = [](float v) {
        return static_cast<uint32_t>(std::clamp(v, 0.0f, 255.0f) + 0.5f);
    };
    const float a = std::clamp(c.a, 0.0f, 1.0f);
    const uint32_t v = to8(c.r * a) | to8(c.g * a) << 8 | to8(c.b * a) << 16 | to8(255.0f * a) << 24;
    std::fill(px.begin(), px.end(), v);
}

void Canvas::Blend(int x, int y, const Color& c, float coverage) {
    const float a = c.a * coverage;
    if (a <= 0.0f || x < clip_x0 || x >= clip_x1 || y < clip_y0 || y >= clip_y1)
        return;
    uint32_t& d = px[static_cast<size_t>(y) * w + x];
    const float k = 1.0f - a;
    const uint32_t r = static_cast<uint32_t>(c.r * a + static_cast<float>(d & 255) * k + 0.5f);
    const uint32_t g = static_cast<uint32_t>(c.g * a + static_cast<float>((d >> 8) & 255) * k + 0.5f);
    const uint32_t b = static_cast<uint32_t>(c.b * a + static_cast<float>((d >> 16) & 255) * k + 0.5f);
    const uint32_t al = static_cast<uint32_t>(255.0f * a + static_cast<float>(d >> 24) * k + 0.5f);
    d = (r > 255 ? 255 : r) | (g > 255 ? 255 : g) << 8 | (b > 255 ? 255 : b) << 16 |
        (al > 255 ? 255 : al) << 24;
}

void Canvas::FillRect(float x0, float y0, float x1, float y1, const Color& c) {
    const int ix0 = std::max(0, static_cast<int>(std::lround(x0)));
    const int iy0 = std::max(0, static_cast<int>(std::lround(y0)));
    const int ix1 = std::min(w, static_cast<int>(std::lround(x1)));
    const int iy1 = std::min(h, static_cast<int>(std::lround(y1)));
    for (int y = iy0; y < iy1; y++) {
        for (int x = ix0; x < ix1; x++) {
            Blend(x, y, c, 1.0f);
        }
    }
}

void Canvas::RoundRect(float x0, float y0, float x1, float y1, float radius, const Color& c) {
    const float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f;
    const float hx = (x1 - x0) * 0.5f, hy = (y1 - y0) * 0.5f;
    Fill(
        *this, x0, y0, x1, y1,
        [=](float x, float y) { return RoundRectDist(x, y, cx, cy, hx, hy, radius); },
        [&](int x, int y, float cov) { Blend(x, y, c, cov); });
}

void Canvas::StrokeRoundRect(float x0, float y0, float x1, float y1, float radius, float thickness,
                             const Color& c) {
    const float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f;
    const float hx = (x1 - x0) * 0.5f, hy = (y1 - y0) * 0.5f;
    const float half = thickness * 0.5f;
    Fill(
        *this, x0 - half, y0 - half, x1 + half, y1 + half,
        [=](float x, float y) {
            return std::fabs(RoundRectDist(x, y, cx, cy, hx, hy, radius)) - half;
        },
        [&](int x, int y, float cov) { Blend(x, y, c, cov); });
}

void Canvas::Circle(float cx, float cy, float r, const Color& c) {
    Fill(
        *this, cx - r, cy - r, cx + r, cy + r,
        [=](float x, float y) { return std::sqrt((x - cx) * (x - cx) + (y - cy) * (y - cy)) - r; },
        [&](int x, int y, float cov) { Blend(x, y, c, cov); });
}

namespace {
void Bounds(const float* xy, int n, float pad, float& x0, float& y0, float& x1, float& y1) {
    x0 = y0 = 1e30f;
    x1 = y1 = -1e30f;
    for (int i = 0; i < n; ++i) {
        x0 = std::fmin(x0, xy[2 * i] - pad);
        x1 = std::fmax(x1, xy[2 * i] + pad);
        y0 = std::fmin(y0, xy[2 * i + 1] - pad);
        y1 = std::fmax(y1, xy[2 * i + 1] + pad);
    }
}
} // namespace

void Canvas::Polygon(const float* xy, int n, const Color& c) {
    if (n < 3) return;
    float x0, y0, x1, y1;
    Bounds(xy, n, 0.0f, x0, y0, x1, y1);
    Fill(
        *this, x0, y0, x1, y1,
        [=](float x, float y) {
            float d = 1e30f;
            bool inside = false;
            for (int i = 0, j = n - 1; i < n; j = i++) {
                const float xi = xy[2 * i], yi = xy[2 * i + 1], xj = xy[2 * j], yj = xy[2 * j + 1];
                d = std::fmin(d, SegmentDist(x, y, xj, yj, xi, yi));
                if ((yi > y) != (yj > y) && x < (xj - xi) * (y - yi) / (yj - yi) + xi) inside = !inside;
            }
            return inside ? -d : d;
        },
        [&](int x, int y, float cov) { Blend(x, y, c, cov); });
}

void Canvas::Polyline(const float* xy, int n, float width, bool closed, const Color& c) {
    if (n < 2) return;
    float x0, y0, x1, y1;
    Bounds(xy, n, width, x0, y0, x1, y1);
    const float half = width * 0.5f;
    Fill(
        *this, x0, y0, x1, y1,
        [=](float x, float y) {
            float d = 1e30f;
            for (int i = 1; i < n; ++i) d = std::fmin(d, SegmentDist(x, y, xy[2 * i - 2], xy[2 * i - 1], xy[2 * i], xy[2 * i + 1]));
            if (closed) d = std::fmin(d, SegmentDist(x, y, xy[2 * n - 2], xy[2 * n - 1], xy[0], xy[1]));
            return d - half;
        },
        [&](int x, int y, float cov) { Blend(x, y, c, cov); });
}

void Canvas::RoundRectCorners(float x0, float y0, float x1, float y1, float r_tl, float r_tr,
                              float r_br, float r_bl, const Color& c) {
    const float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f;
    const float hx = (x1 - x0) * 0.5f, hy = (y1 - y0) * 0.5f;
    const float r[4] = {r_tl, r_tr, r_br, r_bl};
    Fill(
        *this, x0, y0, x1, y1,
        [=](float x, float y) { return RoundRectDist4(x, y, cx, cy, hx, hy, r); },
        [&](int x, int y, float cov) { Blend(x, y, c, cov); });
}

void Canvas::StrokeRoundRectCorners(float x0, float y0, float x1, float y1, float r_tl,
                                    float r_tr, float r_br, float r_bl, float thickness,
                                    const Color& c) {
    const float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f;
    const float hx = (x1 - x0) * 0.5f, hy = (y1 - y0) * 0.5f;
    const float r[4] = {r_tl, r_tr, r_br, r_bl};
    const float half = thickness * 0.5f;
    Fill(
        *this, x0 - half, y0 - half, x1 + half, y1 + half,
        [=](float x, float y) { return std::fabs(RoundRectDist4(x, y, cx, cy, hx, hy, r)) - half; },
        [&](int x, int y, float cov) { Blend(x, y, c, cov); });
}

void Canvas::Line(float x0, float y0, float x1, float y1, float width, const Color& c) {
    const float half = width * 0.5f;
    Fill(
        *this, std::fmin(x0, x1) - half, std::fmin(y0, y1) - half, std::fmax(x0, x1) + half,
        std::fmax(y0, y1) + half,
        [=](float x, float y) { return SegmentDist(x, y, x0, y0, x1, y1) - half; },
        [&](int x, int y, float cov) { Blend(x, y, c, cov); });
}

void Canvas::BlendMask(int x, int y, const uint8_t* coverage, int mw, int mh, int stride,
                       const Color& c) {
    const int gx0 = std::max({x, clip_x0, 0}), gx1 = std::min({x + mw, clip_x1, w});
    const int gy0 = std::max({y, clip_y0, 0}), gy1 = std::min({y + mh, clip_y1, h});
    for (int yy = gy0; yy < gy1; yy++) {
        const uint8_t* row = coverage + static_cast<size_t>(yy - y) * stride;
        for (int xx = gx0; xx < gx1; xx++) {
            if (const uint8_t v = row[xx - x]) {
                Blend(xx, yy, c, v / 255.0f);
            }
        }
    }
}

void Canvas::BlitRGBA(const uint8_t* src, int sw, int sh, float x0, float y0, float x1, float y1,
                      bool smooth, float radius, float alpha) {
    if (!src || sw <= 0 || sh <= 0 || x1 <= x0 || y1 <= y0) {
        return;
    }
    const float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f;
    const float hx = (x1 - x0) * 0.5f, hy = (y1 - y0) * 0.5f;
    const float su = static_cast<float>(sw) / (x1 - x0);
    const float sv = static_cast<float>(sh) / (y1 - y0);

    const auto texel = [&](int tx, int ty, float out[4]) {
        tx = std::clamp(tx, 0, sw - 1);
        ty = std::clamp(ty, 0, sh - 1);
        const uint8_t* p = src + (static_cast<size_t>(ty) * sw + tx) * 4;
        for (int i = 0; i < 4; i++)
            out[i] = p[i];
    };

    Fill(
        *this, x0, y0, x1, y1,
        [=](float x, float y) { return RoundRectDist(x, y, cx, cy, hx, hy, radius); },
        [&](int x, int y, float cov) {
            // Source position of the pixel centre.
            const float u = (x + 0.5f - x0) * su, v = (y + 0.5f - y0) * sv;
            float t[4];
            if (smooth) {
                const float fu = u - 0.5f, fv = v - 0.5f;
                const int ix = static_cast<int>(std::floor(fu)), iy = static_cast<int>(std::floor(fv));
                const float ax = fu - ix, ay = fv - iy;
                float a[4], b[4], c[4], d[4];
                texel(ix, iy, a);
                texel(ix + 1, iy, b);
                texel(ix, iy + 1, c);
                texel(ix + 1, iy + 1, d);
                for (int i = 0; i < 4; i++) {
                    t[i] = (a[i] * (1 - ax) + b[i] * ax) * (1 - ay) +
                           (c[i] * (1 - ax) + d[i] * ax) * ay;
                }
            } else {
                texel(static_cast<int>(std::floor(u)), static_cast<int>(std::floor(v)), t);
            }
            Blend(x, y, {t[0], t[1], t[2], t[3] / 255.0f * alpha}, cov);
        });
}

void Canvas::Text(float x, float baseline, int font, const char* s, const Color& c, int align) {
    const Font& f = g_fonts[font];
    std::string norm;
    if (Normalise(f, s, norm)) {
        s = norm.c_str(); // `norm` outlives the loop; TextWidth below normalises the same text
    }
    float pen = x - (align == 1   ? TextWidth(font, s) * 0.5f
                     : align == 2 ? TextWidth(font, s)
                                  : 0.0f);
    const int by = static_cast<int>(std::lround(baseline));
    while (*s) {
        const uint32_t cp = NextCode(s);
        if (cp >= 0x80 && !f.has(cp)) {
            // From the fallback face (Normalise made sure it has the glyph).
            const std::string one = Utf8Of(cp);
            Fallback().Draw(*this, pen, baseline, static_cast<float>(f.face->size), c, one, 0);
            pen += Advance(f, cp);
            continue;
        }
        const font::Glyph* g = f.glyph(cp);
        const int gx0 = static_cast<int>(std::lround(pen)) + g->left, gy0 = by - g->top;
        for (int gy = 0; gy < g->h; gy++) {
            const int y = gy0 + gy;
            if (y < 0 || y >= h)
                continue;
            const uint8_t* row = &f.coverage[static_cast<size_t>(g->y + gy) * f.face->width + g->x];
            for (int gx = 0; gx < g->w; gx++) {
                const int xx = gx0 + gx;
                if (xx >= 0 && xx < w && row[gx])
                    Blend(xx, y, c, row[gx] / 255.0f);
            }
        }
        pen += g->advance * 0.25f;
    }
}

float Canvas::TextWrapped(float x, float baseline, float width, float line_height, int font,
                          const char* s, const Color& c) {
    std::string line;
    const char* p = s;
    while (*p) {
        // The next word, with the spaces before it.
        const char* start = p;
        while (*p == ' ')
            p++;
        while (*p && *p != ' ' && *p != '\n')
            p++;
        std::string word(start, p);
        std::string trial = line + word;
        if (!line.empty() && TextWidth(font, trial.c_str()) > width) {
            Text(x, baseline, font, line.c_str(), c);
            baseline += line_height;
            const size_t first = word.find_first_not_of(' ');
            line = first == std::string::npos ? std::string() : word.substr(first);
        } else {
            line = trial;
        }
        if (*p == '\n') {
            Text(x, baseline, font, line.c_str(), c);
            baseline += line_height;
            line.clear();
            p++;
        }
    }
    if (!line.empty()) {
        Text(x, baseline, font, line.c_str(), c);
        baseline += line_height;
    }
    return baseline;
}

} // namespace kf::ui
