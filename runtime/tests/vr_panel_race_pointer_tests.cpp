// The VR settings panel in an immersive race (headset session 20261203-160002): the panel on its own layer
// 1.2 m ahead, the left trigger pulled last (it brakes in a race) and the right hand aiming at a row. The
// pointer must be the right ray (settings_panel::AimAtPanel), so hovering redraws the row and A clicks it in
// the Material 3 menu (md3/settings_menu.h). With only the last trigger's hand, as before, the pointer was
// the left ray, which meets the panel's plane far below the panel: nothing hovered, every click lost.
#include "md3/settings_menu.h"
#include "md3/md3_fonts.h"
#include "vr/mkw_vr_policy.h"
#include "vr/openxr_settings_panel.h"
#include "vr/panel_grab.h"

#include <cmath>
#include <cstdio>
#include <vector>

using namespace mkw::vr;

namespace {
int g_failures = 0;
void Check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_failures;
}

using Vec3 = std::array<float, 3>;
Vec3 Normalized(Vec3 v) {
    const float n = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    return {v[0] / n, v[1] / n, v[2] / n};
}
// An aim pose at `from` whose -z points along `direction`.
wii_remote::Pose AimAlong(Vec3 from, Vec3 direction) {
    const Vec3 a{0, 0, -1}, b = Normalized(direction);
    const Vec3 c{a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
    const float w = 1.0f + a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    const float n = std::sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2] + w * w);
    return {from, {c[0] / n, c[1] / n, c[2] / n, w / n}};
}

struct State {
    bool hud_left = false;
    int view = 0;
};
std::vector<kf::md3::Tab> Build(State& s) {
    kf::md3::Tab tab{"Race", kf::md3::Icon::kSportsMotorsports, "Race", {}};
    kf::md3::Row r;
    r.kind = kf::md3::Row::Kind::Segmented;
    r.label = "Race view";
    r.options = {"Immersive", "Window", "Flat"};
    r.get_index = [&] { return s.view; };
    r.set_index = [&](int v) { s.view = v; };
    tab.rows.push_back(r);
    r = {};
    r.kind = kf::md3::Row::Kind::Switch;
    r.label = "HUD on left hand";
    r.get_bool = [&] { return s.hud_left; };
    r.set_bool = [&](bool v) { s.hud_left = v; };
    tab.rows.push_back(r);
    return {tab};
}

wii_remote::HandInputs Hand(float trigger = 0.0f, bool a = false) {
    wii_remote::HandInputs h{};
    h.trigger = trigger;
    h.primary = a;
    return h;
}
} // namespace

int main() {
    // The session's placement: "1.2 m ahead, 0.96 m wide, at (-0.128609, 0.0147316, -1.18566), eyes at
    // (-0.0156803, 0.0147316, 0.00901842) (race)", facing the eyes.
    const Vec3 eyes{-0.0156803f, 0.0147316f, 0.00901842f};
    wii_remote::Screen panel{};
    panel.pose.position = {-0.128609f, 0.0147316f, -1.18566f};
    panel.pose.orientation = panel_grab::Facing(panel.pose.position, eyes);
    panel.half_width = 0.48f;
    panel.half_height = 0.48f * kSettingsPanelHeightPixels / kSettingsPanelWidthPixels;

    State s;
    kf::md3::SettingsMenu menu(static_cast<int>(kSettingsPanelWidthPixels),
                               static_cast<int>(kSettingsPanelHeightPixels), 1.8f);
    kf::md3::Pointer none;
    menu.Update(Build(s), {}, none);
    menu.Update(Build(s), {}, none);
    const kf::md3::SettingsMenu::Item* row = nullptr;
    const auto items = menu.Layout(Build(s), {});
    for (const auto& it : items) {
        if (it.part == kf::md3::SettingsMenu::Item::Part::Row && it.index == 1 && it.segment == -1) row = &it;
    }
    Check(row != nullptr, "the HUD on left hand row is a target");
    if (row == nullptr) return 1;
    // The row's centre on the panel, in the application space.
    const float px = row->rect.Cx() * menu.Px(), py = row->rect.Cy() * menu.Px();
    const Vec3 local{(px / kSettingsPanelWidthPixels * 2.0f - 1.0f) * panel.half_width,
                     (1.0f - py / kSettingsPanelHeightPixels * 2.0f) * panel.half_height, 0.0f};
    const Vec3 r = wii_remote::Rotate(panel.pose.orientation, local);
    const Vec3 target{panel.pose.position[0] + r[0], panel.pose.position[1] + r[1], panel.pose.position[2] + r[2]};

    // The hands at the lap, below the eyes: the right one aimed at the row, the left one at the floor ahead.
    const Vec3 right_at{0.12f, -0.38f, -0.30f}, left_at{-0.22f, -0.38f, -0.30f};
    const std::array<wii_remote::Pose, 2> aims{
        AimAlong(left_at, {0.05f, -0.6f, -1.0f}),
        AimAlong(right_at, {target[0] - right_at[0], target[1] - right_at[1], target[2] - right_at[2]})};
    const std::array<bool, 2> valid{true, true};

    // Racing: the right trigger accelerates, the left one brakes last; then the panel opens (paused race) and
    // the triggers are let go.
    settings_panel::Controls controls;
    bool open = false;
    controls.Update({Hand(), Hand(1.0f)}, open, 0.011f, OpenXRControllerMode::Gamepad);
    controls.Update({Hand(1.0f), Hand(1.0f)}, open, 0.011f, OpenXRControllerMode::Gamepad);
    controls.Update({Hand(), Hand()}, open, 0.011f, OpenXRControllerMode::Gamepad);
    open = true;
    settings_panel::Frame frame = controls.Update({Hand(), Hand()}, open, 0.011f, OpenXRControllerMode::Gamepad);
    frame = controls.Update({Hand(), Hand()}, open, 0.011f, OpenXRControllerMode::Gamepad);
    Check(frame.open && frame.pointing_hand == 0, "the last trigger pulled in the race is the left one");

    const wii_remote::ScreenHit left_hit = wii_remote::RaycastScreen(aims[0], panel);
    Check(!left_hit.valid || std::fabs(left_hit.v) > 1.0f || std::fabs(left_hit.u) > 1.0f,
          "the left ray is off the panel (the old pointer: nothing to hover)");

    const settings_panel::PanelAim aim = settings_panel::AimAtPanel(panel, valid, aims, frame.pointing_hand);
    Check(aim.hand == 1, "the right ray, the one on the panel, points");
    Check(std::fabs(aim.point[0] - px) < 2.0f && std::fabs(aim.point[1] - py) < 2.0f,
          "at the row's centre in canvas pixels");

    // Hover: the pointer on the row redraws it (the hover state), and nothing changes yet.
    kf::md3::Pointer pointer{true, aim.point[0], aim.point[1], false, 0.0f};
    Check(menu.Update(Build(s), {}, pointer), "hovering the row redraws the menu");
    Check(!s.hud_left, "hovering alone changes nothing");

    // A click: A pressed, then let go (the select of settings_panel::Controls).
    frame = controls.Update({Hand(), Hand(0.0f, true)}, open, 0.011f, OpenXRControllerMode::Gamepad);
    Check(frame.select, "A selects while the panel is open");
    const settings_panel::PanelAim held =
        settings_panel::AimAtPanel(panel, valid, aims, frame.pointing_hand, aim.hand);
    pointer = {true, held.point[0], held.point[1], frame.select, 0.0f};
    menu.Update(Build(s), {}, pointer);
    frame = controls.Update({Hand(), Hand()}, open, 0.011f, OpenXRControllerMode::Gamepad);
    pointer.down = frame.select;
    menu.Update(Build(s), {}, pointer);
    Check(s.hud_left, "the click turns HUD on left hand on");

    // Both rays on the panel: the last trigger's hand keeps the pointer.
    const std::array<wii_remote::Pose, 2> both{
        AimAlong(left_at, {target[0] - left_at[0], target[1] - left_at[1], target[2] - left_at[2]}), aims[1]};
    Check(settings_panel::AimAtPanel(panel, valid, both, 0).hand == 0, "with both rays on it, the trigger hand points");
    // A held selection stays with its hand past the edge (a slider drag).
    const std::array<wii_remote::Pose, 2> dragged{aims[1], aims[0]};
    Check(settings_panel::AimAtPanel(panel, valid, dragged, 0, 1).hand == 1,
          "a held selection keeps its hand off the panel's edge");
    // Neither ray on the panel: no hand switch, the trigger hand's plane hit as before.
    const std::array<wii_remote::Pose, 2> away{aims[0], aims[0]};
    Check(settings_panel::AimAtPanel(panel, valid, away, 1).hand == 1, "neither on it: the trigger hand");

    // A game hitch with the panel open: a clear-only panel frame only after 12 retraces (200 ms) in an
    // immersive race, after 3 in the menus (vi.cpp).
    Check(PanelOnlyPresentAfterRetraces(VRPresentationMode::ImmersiveRace) == 12u &&
              PanelOnlyPresentAfterRetraces(VRPresentationMode::VirtualScreen) == 3u,
          "panel-only frames: 200 ms in an immersive race, 50 ms in the menus");

    if (g_failures) std::printf("%d failure(s)\n", g_failures);
    return g_failures ? 1 : 0;
}
