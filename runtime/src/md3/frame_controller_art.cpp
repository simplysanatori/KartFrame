// SPDX-License-Identifier: GPL-3.0-or-later
#include "md3/frame_controller_art.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace kf::md3 {
namespace {

// Source units: Azahar VR's diagram at twice its size, the left controller in x 0..450 and the right
// one its mirror image (x' = 900 - x). Front views in y 20..350, the views from above below them.
constexpr float kSrcW = 900.0f, kSrcY0 = 20.0f, kSrcY1 = 1050.0f;
constexpr float kHeadX = 235.0f, kHeadY = 580.0f, kHeadR = 195.0f;

constexpr uint32_t kBody = 0x23262B, kPart = 0x2E3238, kLine = 0xC9CCD2, kSeam = 0x8D9199;

struct Pt {
    float x, y;
};

// The left hand's handle from above (head-relative), its seam, and the front view's shapes.
constexpr Pt kHandle[] = {{-157, 120}, {-153, 220}, {-147, 310}, {-135, 380}, {-110, 430}, {-75, 458}, {-55, 462},
                          {-30, 450},  {-7, 418},   {10, 370},   {23, 310},   {33, 250},   {50, 195}};
constexpr Pt kSeamLine[] = {{-40, 196}, {-45, 310}, {-53, 410}, {-59, 460}};
constexpr Pt kShell[] = {{240, 350}, {240, 300}, {185, 290}, {165, 240}, {130, 182}, {90, 142}, {65, 110},
                         {95, 70},   {160, 45},  {250, 32},  {330, 27},  {385, 38},  {405, 65},  {402, 110},
                         {388, 170}, {375, 225}, {368, 290}, {368, 350}};
constexpr Pt kCavity[] = {{160, 135}, {185, 108}, {240, 95},  {300, 98},  {335, 120}, {345, 160}, {338, 215},
                          {318, 255}, {280, 282}, {235, 288}, {200, 275}, {180, 245}, {168, 200}, {160, 160}};
constexpr Pt kBumper[] = {{172, 146}, {195, 121}, {242, 108}, {295, 112}, {325, 130}, {333, 160},
                          {300, 168}, {240, 172}, {185, 178}};
constexpr Pt kTrigger[] = {{180, 190}, {240, 182}, {300, 178}, {330, 182}, {325, 215}, {305, 245},
                           {272, 268}, {238, 272}, {208, 262}, {190, 238}};

struct Mapper {
    float s, ox, oy;
    bool mirror;
    float X(float x) const { return ox + (mirror ? kSrcW - x : x) * s; }
    float Y(float y) const { return oy + (y - kSrcY0) * s; }
    template <size_t N> std::vector<float> Path(const Pt (&pts)[N], float dx = 0, float dy = 0) const {
        std::vector<float> out;
        out.reserve(N * 2);
        for (const Pt& p : pts) {
            out.push_back(X(p.x + dx));
            out.push_back(Y(p.y + dy));
        }
        return out;
    }
    // The same through a Catmull-Rom curve (the traced points are on it), `closed` round to the start.
    template <size_t N> std::vector<float> Curve(const Pt (&pts)[N], bool closed, float dx = 0, float dy = 0) const {
        constexpr int kSteps = 8;
        std::vector<float> out;
        const int n = static_cast<int>(N);
        const auto at = [&](int i) {
            i = closed ? (i % n + n) % n : std::clamp(i, 0, n - 1);
            return pts[i];
        };
        const int segments = closed ? n : n - 1;
        for (int i = 0; i < segments; ++i) {
            const Pt p0 = at(i - 1), p1 = at(i), p2 = at(i + 1), p3 = at(i + 2);
            for (int k = 0; k < kSteps; ++k) {
                const float t = static_cast<float>(k) / kSteps, t2 = t * t, t3 = t2 * t;
                const float x = 0.5f * (2 * p1.x + (-p0.x + p2.x) * t + (2 * p0.x - 5 * p1.x + 4 * p2.x - p3.x) * t2 +
                                        (-p0.x + 3 * p1.x - 3 * p2.x + p3.x) * t3);
                const float y = 0.5f * (2 * p1.y + (-p0.y + p2.y) * t + (2 * p0.y - 5 * p1.y + 4 * p2.y - p3.y) * t2 +
                                        (-p0.y + 3 * p1.y - 3 * p2.y + p3.y) * t3);
                out.push_back(X(x + dx));
                out.push_back(Y(y + dy));
            }
        }
        if (!closed) {
            out.push_back(X(pts[N - 1].x + dx));
            out.push_back(Y(pts[N - 1].y + dy));
        }
        return out;
    }
};

std::vector<float> Circle(const Mapper& m, float cx, float cy, float r, int n = 48) {
    std::vector<float> out;
    for (int i = 0; i < n; ++i) {
        const float a = 6.2831853f * static_cast<float>(i) / static_cast<float>(n);
        out.push_back(m.X(cx + r * std::cos(a)));
        out.push_back(m.Y(cy + r * std::sin(a)));
    }
    return out;
}

void Hand(Kit& kit, const Mapper& m, int hand, uint32_t lit, float line, FrameArt& art) {
    const auto fill_of = [lit](FramePart part, uint32_t base) {
        return (lit >> static_cast<int>(part)) & 1u ? Tok::kPrimary : base;
    };
    auto& anchor = art.anchor[static_cast<size_t>(hand)];
    const auto mark = [&](FramePart part, float x, float y) {
        anchor[static_cast<size_t>(part)] = {m.X(x), m.Y(y), true};
    };
    const float k = m.s; // dp per source unit
    // Front: the shell, its cavity, the bumper over the trigger.
    {
        auto shell = m.Curve(kShell, false);
        kit.Polygon(shell, kBody);
        kit.Polyline(shell, line, false, kLine);
        auto cavity = m.Curve(kCavity, true);
        kit.Polygon(cavity, 0x1A1C20);
        kit.Polyline(cavity, line, true, kLine);
        auto bumper = m.Curve(kBumper, true);
        kit.Polygon(bumper, fill_of(FramePart::Bumper, kPart));
        kit.Polyline(bumper, line, true, kLine);
        auto trigger = m.Curve(kTrigger, true);
        kit.Polygon(trigger, fill_of(FramePart::Trigger, kPart));
        kit.Polyline(trigger, line, true, kLine);
        mark(FramePart::Bumper, 250, 142);
        mark(FramePart::Trigger, 258, 222);
    }
    // From above: the handle, then the head over it.
    {
        auto handle = m.Curve(kHandle, false, kHeadX, kHeadY);
        kit.Polygon(handle, kBody);
        kit.Polyline(handle, line, false, kLine);
        kit.Polyline(m.Curve(kSeamLine, false, kHeadX, kHeadY), line * 0.8f, false, kSeam);
        // The grip button where the handle meets the head.
        const float gx = kHeadX + 40, gy = kHeadY + 210;
        const Rect grip{std::min(m.X(gx - 16), m.X(gx + 16)), m.Y(gy - 15), std::max(m.X(gx - 16), m.X(gx + 16)),
                        m.Y(gy + 15)};
        kit.Fill(grip, 8 * k, fill_of(FramePart::Grip, kPart));
        kit.Stroke(grip, 8 * k, line, kLine);
        mark(FramePart::Grip, gx, gy);
        auto head = Circle(m, kHeadX, kHeadY, kHeadR, 96);
        kit.Polygon(head, kBody);
        kit.Polyline(head, line, true, kLine);
    }
    // The face: View (left) or Menu (right) at the top, the D-pad or A, B, X, Y, the stick, the
    // system button.
    {
        const float px = kHeadX + 10, py = kHeadY - 62;
        const Rect pill{std::min(m.X(px - 29), m.X(px + 29)), m.Y(py - 14), std::max(m.X(px - 29), m.X(px + 29)),
                        m.Y(py + 14)};
        const FramePart pillPart = hand ? FramePart::Menu : FramePart::View;
        kit.Fill(pill, 14 * k, fill_of(pillPart, kPart));
        kit.Stroke(pill, 14 * k, line, kLine);
        mark(pillPart, px, py);
        if (hand == 0) {
            const float cx = kHeadX - 80, cy = kHeadY - 2, L = 66, w = 29;
            const Pt plus[] = {{cx - w, cy - L}, {cx + w, cy - L}, {cx + w, cy - w}, {cx + L, cy - w},
                               {cx + L, cy + w}, {cx + w, cy + w}, {cx + w, cy + L}, {cx - w, cy + L},
                               {cx - w, cy + w}, {cx - L, cy + w}, {cx - L, cy - w}, {cx - w, cy - w}};
            auto dpad = m.Path(plus);
            kit.Polygon(dpad, fill_of(FramePart::Dpad, kPart));
            kit.Polyline(dpad, line, true, kLine);
            mark(FramePart::Dpad, cx, cy);
        } else {
            // Mirrored, so source x grows to the left here: Y top, X left, B right, A bottom.
            struct Face {
                FramePart part;
                float x, y;
            };
            const Face faces[] = {{FramePart::Y, kHeadX - 73, kHeadY - 52},
                                  {FramePart::X, kHeadX - 30, kHeadY - 5},
                                  {FramePart::B, kHeadX - 125, kHeadY - 7},
                                  {FramePart::A, kHeadX - 82, kHeadY + 43}};
            for (const Face& f : faces) {
                auto c = Circle(m, f.x, f.y, 25, 32);
                kit.Polygon(c, fill_of(f.part, kPart));
                kit.Polyline(c, line, true, kLine);
                mark(f.part, f.x, f.y);
            }
        }
        const float sx = kHeadX + 70, sy = kHeadY + 50;
        auto ring = Circle(m, sx, sy, 52);
        kit.Polygon(ring, fill_of(FramePart::Stick, kPart));
        kit.Polyline(ring, line, true, kLine);
        kit.Polyline(Circle(m, sx, sy, 42), line * 0.8f, true, kLine);
        auto cap = Circle(m, sx, sy, 30);
        kit.Polygon(cap, 0x1A1C20);
        kit.Polyline(cap, line * 0.8f, true, kLine);
        mark(FramePart::Stick, sx, sy);
        auto system = Circle(m, kHeadX - 30, kHeadY + 115, 27, 32);
        kit.Polygon(system, fill_of(FramePart::System, kPart));
        kit.Polyline(system, line, true, kLine);
        mark(FramePart::System, kHeadX - 30, kHeadY + 115);
    }
}

} // namespace

float FrameArtAspect() {
    return kSrcW / (kSrcY1 - kSrcY0);
}

FrameArt DrawFrameControllers(Kit& kit, const Rect& area, const std::array<uint32_t, 2>& lit) {
    FrameArt art;
    const float s = std::min(area.W() / kSrcW, area.H() / (kSrcY1 - kSrcY0));
    const float w = kSrcW * s, h = (kSrcY1 - kSrcY0) * s;
    const float ox = area.x0 + (area.W() - w) * 0.5f, oy = area.y0 + (area.H() - h) * 0.5f;
    art.box = {ox, oy, ox + w, oy + h};
    const float line = std::clamp(3.2f * s, 0.9f, 2.0f);
    for (int hand = 0; hand < 2; ++hand) {
        const Mapper m{s, ox, oy, hand == 1};
        Hand(kit, m, hand, lit[static_cast<size_t>(hand)], line, art);
    }
    return art;
}

} // namespace kf::md3
