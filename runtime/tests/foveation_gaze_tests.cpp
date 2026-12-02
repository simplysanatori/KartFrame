// SPDX-License-Identifier: GPL-3.0-or-later
// Eye-tracked foveation's gaze: from the gaze pose to each eye's tangents, the forced test gaze, the
// smoothing and the lost-gaze rule (include/vr/foveation_gaze.h).
#include "vr/foveation_gaze.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace mkw::vr::foveation;

static void Require(bool condition, const char* what) {
    if (!condition) {
        std::fprintf(stderr, "FAILED: %s\n", what);
        std::abort();
    }
}
static bool Near(float a, float b, float tolerance = 1e-4f) { return std::fabs(a - b) <= tolerance; }

// A rotation of `degrees` about an axis.
static Quat AxisAngle(float x, float y, float z, float degrees) {
    const float half = degrees * 3.14159265f / 360.0f;
    return {x * std::sin(half), y * std::sin(half), z * std::sin(half), std::cos(half)};
}

int main() {
    float tx = 0.0f, ty = 0.0f;
    // Straight ahead with the eye straight ahead: the eye's own forward direction.
    Require(EyeTangents(GazeDirection(Quat{}), Quat{}, tx, ty) && Near(tx, 0.0f) && Near(ty, 0.0f), "ahead");
    // Looking 20 degrees up (rotation about +X) is up in the eye: tan 20.
    Require(EyeTangents(GazeDirection(AxisAngle(1, 0, 0, 20)), Quat{}, tx, ty) && Near(tx, 0.0f) &&
                Near(ty, std::tan(20.0f * 3.14159265f / 180.0f)),
            "up");
    // Looking 30 degrees left (rotation about +Y) is left: negative x.
    Require(EyeTangents(GazeDirection(AxisAngle(0, 1, 0, 30)), Quat{}, tx, ty) &&
                Near(tx, -std::tan(30.0f * 3.14159265f / 180.0f)) && Near(ty, 0.0f),
            "left");
    // The gaze is taken relative to the eye's pose: an eye turned with the gaze sees it straight ahead
    // (the Frame's gaze-dependent eyes), whatever the head does.
    const Quat head = AxisAngle(0, 1, 0, 70);
    const Quat turned = AxisAngle(0, 1, 0, 85);
    Require(EyeTangents(GazeDirection(turned), turned, tx, ty) && Near(tx, 0.0f) && Near(ty, 0.0f), "eye pose");
    Require(EyeTangents(GazeDirection(turned), head, tx, ty) && Near(tx, -std::tan(15.0f * 3.14159265f / 180.0f)),
            "head pose");
    // Behind or far to the side: no gaze.
    Require(!EyeTangents(GazeDirection(AxisAngle(0, 1, 0, 120)), Quat{}, tx, ty), "behind");
    Require(!EyeTangents(GazeDirection(AxisAngle(0, 1, 0, 85)), Quat{}, tx, ty), "far side");

    // KARTFRAME_GAZE: tangents of the head's view.
    const auto forced = ForcedGazeInHead("0.5,-0.25");
    Require(forced.has_value(), "forced parses");
    Require(EyeTangents(*forced, Quat{}, tx, ty) && Near(tx, 0.5f) && Near(ty, -0.25f), "forced tangents");
    Require(!ForcedGazeInHead(nullptr) && !ForcedGazeInHead("") && !ForcedGazeInHead("0.5") &&
                !ForcedGazeInHead("x,1") && !ForcedGazeInHead("1,"),
            "forced rejects");

    // The filter: half new, half old; a lost gaze holds for 100 ms, then full rate; counts.
    using Clock = GazeFilter::Clock;
    GazeFilter filter;
    auto t = Clock::time_point{} + std::chrono::seconds(5);
    const float a[2][2] = {{0.1f, 0.2f}, {-0.1f, 0.2f}};
    const float b[2][2] = {{0.3f, 0.0f}, {0.1f, 0.0f}};
    const float none[2][2] = {};
    auto g = filter.Update(true, a, t);
    Require(g.valid && Near(g.tangents[0][0], 0.1f) && Near(g.tangents[1][1], 0.2f), "first sample unsmoothed");
    g = filter.Update(true, b, t += std::chrono::milliseconds(11));
    Require(Near(g.tangents[0][0], 0.2f) && Near(g.tangents[0][1], 0.1f) && Near(g.tangents[1][0], 0.0f), "smoothed");
    g = filter.Update(false, none, t += std::chrono::milliseconds(50));
    Require(g.valid && Near(g.tangents[0][0], 0.2f), "held");
    g = filter.Update(false, none, t += std::chrono::milliseconds(40));
    Require(g.valid, "held at 90 ms");
    g = filter.Update(false, none, t += std::chrono::milliseconds(20));
    Require(!g.valid, "full rate after 100 ms");
    // A new gaze starts afresh, not smoothed against the lost one.
    g = filter.Update(true, a, t += std::chrono::milliseconds(11));
    Require(g.valid && Near(g.tangents[0][0], 0.1f), "fresh after a loss");
    const auto counts = filter.TakeCounts();
    Require(counts.samples == 6 && counts.valid == 3 && counts.losses == 1, "counts");
    Require(filter.TakeCounts().samples == 0, "counts reset");
    filter.Reset();
    Require(!filter.Update(false, none, t).valid, "reset");
    std::puts("foveation gaze tests passed");
    return 0;
}
