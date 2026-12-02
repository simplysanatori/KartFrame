// The VR settings panel: where it opens (the same rule in the menus and a race), the grip that moves it,
// the pointer's smoothing, and the grips kept from the game while it is open (panel_grab.h,
// openxr_settings_panel.h).
#include "vr/openxr_settings_panel.h"
#include "vr/panel_grab.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace mkw::vr;
using namespace mkw::vr::panel_grab;

namespace {
int failures = 0;
void Check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}
bool Near(float a, float b, float eps = 1.0e-3f) { return std::fabs(a - b) <= eps; }

// yaw * pitch * roll, a freely oriented head.
Quat Head(float yaw, float pitch, float roll) {
    const float sy = std::sin(yaw / 2), cy = std::cos(yaw / 2), sp = std::sin(pitch / 2), cp = std::cos(pitch / 2),
                sr = std::sin(roll / 2), cr = std::cos(roll / 2);
    return {cy * sp * cr + sy * cp * sr, sy * cp * cr - cy * sp * sr, cy * cp * sr - sy * sp * cr,
            cy * cp * cr + sy * sp * sr};
}

UiHandPose Aim(Vec3 position, Vec3 forward) {
    UiHandPose aim;
    aim.valid = true;
    aim.position = position;
    const float n = std::sqrt(forward[0] * forward[0] + forward[1] * forward[1] + forward[2] * forward[2]);
    aim.forward = {forward[0] / n, forward[1] / n, forward[2] / n};
    // right = forward x up(0,1,0), up = right x forward
    Vec3 right{-aim.forward[2], 0, aim.forward[0]};
    const float rn = std::sqrt(right[0] * right[0] + right[2] * right[2]);
    right = {right[0] / rn, 0, right[2] / rn};
    aim.right = right;
    aim.up = {right[1] * aim.forward[2] - right[2] * aim.forward[1], right[2] * aim.forward[0] - right[0] * aim.forward[2],
              right[0] * aim.forward[1] - right[1] * aim.forward[0]};
    return aim;
}
} // namespace

int main() {
    // ---- Where it opens: a race's screen distance (2 m and more) and the menus' give 1.2 m, eye height, level.
    Check(Near(OpenDistance(2.0f), 1.2f) && Near(OpenDistance(4.0f), 1.2f), "1.2 m ahead in a race");
    Check(Near(OpenDistance(1.0f), 0.8f) && Near(OpenDistance(0.5f), 0.6f), "nearer than the screen, never under 0.6 m");
    const Vec3 eyes{0.3f, 1.62f, -0.4f};
    for (float yaw : {0.0f, 0.8f, -2.2f}) {
        // Looking down at the kart (pitch -0.6 rad) and the head rolled: the panel still opens level at eye height.
        const Pose pose = OpenPose(Head(yaw, -0.6f, 0.25f), eyes, OpenDistance(3.0f));
        Check(Near(pose.position[1], eyes[1]), "the panel opens at eye height, whatever the head's pitch");
        Check(Near(pose.position[0], eyes[0] - 1.2f * std::sin(yaw)) && Near(pose.position[2], eyes[2] - 1.2f * std::cos(yaw)),
              "the panel opens 1.2 m along the head's heading");
        Check(Near(pose.orientation[0], 0) && Near(pose.orientation[2], 0), "the panel opens upright (no pitch, no roll)");
        const Vec3 normal = Rotate(pose.orientation, {0, 0, 1});
        Check(Near(normal[0], std::sin(yaw)) && Near(normal[2], std::cos(yaw)), "the panel faces me");
    }

    // ---- The grab.
    const Vec3 head{0, 1.6f, 0};
    Pose panel = OpenPose({0, 0, 0, 1}, head, 1.2f);  // centre (0, 1.6, -1.2)
    const float hw = 0.48f, hh = 0.36f;
    Grab grab;
    std::array<UiHandPose, 2> aims{Aim({-0.2f, 1.3f, -0.3f}, {0, -0.5f, -1}), Aim({0.15f, 1.3f, -0.3f}, {0, 0.25f, -1})};
    Check(HitPanel(panel, hw, hh, aims[1]), "the right ray is on the panel");
    Check(!HitPanel(panel, hw, hh, Aim({0.15f, 1.3f, -0.3f}, {1, 0, -0.2f})), "a ray off to the side misses it");
    // A grip already closed when the panel opens takes nothing.
    Check(!grab.Update(panel, hw, hh, aims, {0.0f, 1.0f}, head), "a grip closed before the panel takes nothing (1)");
    Check(!grab.Update(panel, hw, hh, aims, {0.0f, 1.0f}, head), "a grip closed before the panel takes nothing (2)");
    Check(!grab.Update(panel, hw, hh, aims, {0.0f, 0.0f}, head), "opened");
    // The left ray points under the panel: its grip takes nothing.
    Check(!grab.Update(panel, hw, hh, aims, {1.0f, 0.0f}, head), "a grip whose ray is off the panel takes nothing");
    Check(!grab.Update(panel, hw, hh, aims, {0.0f, 0.0f}, head), "left grip opened");
    const Pose before = panel;
    Check(grab.Update(panel, hw, hh, aims, {0.0f, 1.0f}, head) && grab.Hand() == 1, "the right grip takes the panel");
    Check(Near(panel.position[0], before.position[0]) && Near(panel.position[1], before.position[1]) &&
              Near(panel.position[2], before.position[2]),
          "taking it does not move it");
    // The hand moves 0.3 m to the right and 0.1 m up: the panel goes with it, turned to face me.
    aims[1].position = {0.45f, 1.4f, -0.3f};
    Check(grab.Update(panel, hw, hh, aims, {0.0f, 0.5f}, head), "held while the grip stays closed (hysteresis)");
    Check(Near(panel.position[0], before.position[0] + 0.3f) && Near(panel.position[1], before.position[1] + 0.1f) &&
              Near(panel.position[2], before.position[2]),
          "the panel follows the controller");
    const Vec3 normal = Rotate(panel.orientation, {0, 0, 1});
    const Vec3 toward{head[0] - panel.position[0], head[1] - panel.position[1], head[2] - panel.position[2]};
    const float len = std::sqrt(toward[0] * toward[0] + toward[1] * toward[1] + toward[2] * toward[2]);
    Check(Near(normal[0], toward[0] / len) && Near(normal[1], toward[1] / len) && Near(normal[2], toward[2] / len),
          "the moved panel faces my eyes");
    const Vec3 right = Rotate(panel.orientation, {1, 0, 0});
    Check(Near(right[1], 0.0f), "and stays upright (no roll)");
    const Pose moved = panel;
    Check(!grab.Update(panel, hw, hh, aims, {0.0f, 0.2f}, head), "the grip opens: let go");
    Check(grab.Moved(), "the grab moved it");
    aims[1].position = {0.0f, 1.0f, 0.0f};
    grab.Update(panel, hw, hh, aims, {0.0f, 0.0f}, head);
    Check(Near(panel.position[0], moved.position[0]) && Near(panel.position[1], moved.position[1]) &&
              Near(panel.position[2], moved.position[2]),
          "it stays where it was let go");

    // ---- The pointer: a still controller with tremor gives a steady mark; a sweep still arrives.
    PointerSmoother smoother;
    float spread = 0.0f;
    std::array<float, 2> out{};
    for (int i = 0; i < 240; ++i) {
        const float jitter = (i % 2 ? 4.0f : -4.0f);  // +-4 px at 120 Hz
        out = smoother.Update({700.0f + jitter, 500.0f - jitter}, 1.0f / 120.0f);
        if (i > 60) spread = std::max(spread, std::fabs(out[0] - 700.0f));
    }
    Check(spread < 0.5f, "a still controller's tremor is steadied to under half a pixel");
    for (int i = 0; i < 30; ++i) out = smoother.Update({700.0f + 40.0f * (i + 1), 500.0f}, 1.0f / 120.0f);
    Check(out[0] > 1700.0f, "a quick sweep is followed within a few frames");

    // ---- The grips stay out of the game while the panel is open, and until they are let go after it closes.
    settings_panel::Controls controls;
    std::array<wii_remote::HandInputs, 2> hands{};
    bool open = true;
    hands[1].squeeze = 1.0f;
    auto frame = controls.Update(hands, open, 1.0f / 120.0f, OpenXRControllerMode{});
    Check(frame.open && frame.withheld, "a grip on the open panel is withheld from the game");
    open = false;
    frame = controls.Update(hands, open, 1.0f / 120.0f, OpenXRControllerMode{});
    Check(!frame.open && frame.withheld, "a grip still closed after the panel closes is still withheld");
    hands[1].squeeze = 0.0f;
    frame = controls.Update(hands, open, 1.0f / 120.0f, OpenXRControllerMode{});
    Check(!frame.withheld, "the game gets the grips back once they are let go");

    if (failures) return 1;
    std::puts("vr panel grab tests: ok");
    return 0;
}
