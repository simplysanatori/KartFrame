// SPDX-License-Identifier: GPL-3.0-or-later
#include "vr/frame_controls.h"
#include <iostream>

using namespace mkw::vr;
static int failures = 0;
static void Check(bool c, const char* m) { if (!c) { ++failures; std::cerr << "FAILED: " << m << '\n'; } }

static PADStatus Pad(const frame::Inputs& in, frame::Context ctx = {}) {
    return MapQuestInput(frame::Map(in, ctx));
}
static bool Has(const PADStatus& p, uint16_t b) { return (p.button & b) == b; }

int main() {
    const uint16_t all = PAD_BUTTON_A | PAD_BUTTON_B | PAD_BUTTON_X | PAD_BUTTON_Y | PAD_BUTTON_START |
                         PAD_BUTTON_UP | PAD_BUTTON_DOWN | PAD_BUTTON_LEFT | PAD_BUTTON_RIGHT |
                         PAD_TRIGGER_L | PAD_TRIGGER_R | PAD_TRIGGER_Z;
    {
        frame::Inputs in;
        const auto p = Pad(in);
        Check(p.err == PAD_ERR_NONE && (p.button & all) == 0, "idle controllers press nothing");
    }
    { frame::Inputs in; in.right_trigger = 1; auto p = Pad(in);
      Check(Has(p, PAD_BUTTON_A) && p.analogA == 255, "right trigger accelerates (GC A)"); }
    { frame::Inputs in; in.right_trigger = 0.3f; Check(!Has(Pad(in), PAD_BUTTON_A), "light right trigger does not"); }
    { frame::Inputs in; in.a = true; Check(Has(Pad(in), PAD_BUTTON_A), "A accelerates"); }
    { frame::Inputs in; in.left_trigger = 1; auto p = Pad(in);
      Check(Has(p, PAD_BUTTON_B) && !Has(p, PAD_BUTTON_A), "left trigger reverses (GC B held)"); }
    { frame::Inputs in; in.left_trigger = 1; in.right_trigger = 1; auto p = Pad(in);
      Check(Has(p, PAD_BUTTON_B) && !Has(p, PAD_BUTTON_A), "reverse overrides throttle"); }
    { frame::Inputs in; in.b = true; Check(Has(Pad(in), PAD_BUTTON_B), "B brakes / backs (GC B)"); }
    { frame::Inputs in; in.x = true; auto p = Pad(in); Check(Has(p, PAD_TRIGGER_L) && p.triggerL == 255, "X uses item (GC L)"); }
    { frame::Inputs in; in.left_bumper = true; Check(Has(Pad(in), PAD_TRIGGER_L), "left bumper uses item"); }
    { frame::Inputs in; in.y = true; Check(Has(Pad(in), PAD_BUTTON_X), "Y looks back (GC X)"); }
    { frame::Inputs in; in.right_bumper = true; Check(Has(Pad(in), PAD_TRIGGER_R), "right bumper drifts (GC R)"); }
    { frame::Inputs in; in.left_squeeze = 1; Check(Has(Pad(in), PAD_TRIGGER_R), "left grip drifts"); }
    { frame::Inputs in; in.right_squeeze = 1; Check(Has(Pad(in), PAD_TRIGGER_R), "right grip drifts"); }
    { frame::Inputs in; in.right_squeeze = 1; in.left_squeeze = 1; frame::Context c; c.grips_hold_wheel = true;
      Check(!Has(Pad(in, c), PAD_TRIGGER_R), "grips hold the wheel in the cockpit, no drift");
      in.right_bumper = true; Check(Has(Pad(in, c), PAD_TRIGGER_R), "right bumper drifts in the cockpit too"); }
    { frame::Inputs in; in.dpad = {true, false, false, false}; Check(Has(Pad(in), PAD_BUTTON_UP), "D-pad up"); }
    { frame::Inputs in; in.dpad = {false, true, false, false}; Check(Has(Pad(in), PAD_BUTTON_DOWN), "D-pad down"); }
    { frame::Inputs in; in.dpad = {false, false, true, false}; Check(Has(Pad(in), PAD_BUTTON_LEFT), "D-pad left"); }
    { frame::Inputs in; in.dpad = {false, false, false, true}; Check(Has(Pad(in), PAD_BUTTON_RIGHT), "D-pad right"); }
    { frame::Inputs in; in.menu = true; Check(Has(Pad(in), PAD_BUTTON_START), "Menu is Start"); }
    { frame::Inputs in; in.left_stick_x = 1; Check(Pad(in).stickX == 100, "left stick steers"); }
    { frame::Inputs in; in.right_stick_y = 1; Check(Has(Pad(in), PAD_BUTTON_UP), "right stick up is a trick (D-pad up)"); }
    { frame::Inputs in; in.view = true; Check((Pad(in).button & all) == 0, "View held alone presses nothing yet"); }
    { frame::Context c; c.view_back_pulse = true; Check(Has(Pad({}, c), PAD_BUTTON_B), "View tap pulses B"); }
    {   // View: tap, hold, close
        frame::ViewButton v; const int64_t ms = 1'000'000;
        auto r = v.Update(true, 0, false);
        Check(!r.open_panel && !r.back_pulse, "view press does nothing at once");
        r = v.Update(true, 400 * ms, false); Check(!r.open_panel, "not yet at 0.4 s");
        r = v.Update(true, 500 * ms, false); Check(r.open_panel, "opens settings at 0.5 s");
        r = v.Update(true, 900 * ms, false); Check(!r.open_panel, "opens once");
        r = v.Update(false, 950 * ms, true); Check(!r.back_pulse, "release after a hold does not go back");
        r = v.Update(true, 2000 * ms, true); Check(r.close_press && !r.open_panel, "press while open closes");
        r = v.Update(true, 3000 * ms, true); Check(!r.open_panel, "holding after close does not reopen");
        r = v.Update(false, 3100 * ms, false); Check(!r.back_pulse, "release after close does not go back");
        v.Update(true, 4000 * ms, false);
        r = v.Update(false, 4100 * ms, false); Check(r.back_pulse, "tap goes back on release");
        r = v.Update(false, 4100 * ms + 200 * ms, false); Check(!r.back_pulse, "back is a short pulse");
    }
    {   // Edit controls: the default table is today's layout, button by button.
        using frame::Button; using frame::GamepadAction;
        const std::array<uint16_t, frame::kButtons> want{PAD_BUTTON_A, PAD_BUTTON_B, PAD_TRIGGER_L, PAD_BUTTON_X,
            PAD_BUTTON_START, PAD_TRIGGER_L, PAD_TRIGGER_R, PAD_BUTTON_UP, PAD_BUTTON_DOWN, PAD_BUTTON_LEFT, PAD_BUTTON_RIGHT};
        for (size_t i = 0; i < frame::kButtons; ++i) {
            frame::Inputs in;
            switch (static_cast<Button>(i)) {
            case Button::A: in.a = true; break; case Button::B: in.b = true; break;
            case Button::X: in.x = true; break; case Button::Y: in.y = true; break;
            case Button::Menu: in.menu = true; break; case Button::LeftBumper: in.left_bumper = true; break;
            case Button::RightBumper: in.right_bumper = true; break;
            default: in.dpad[i - static_cast<size_t>(Button::DpadUp)] = true; break;
            }
            Check(frame::PressedMask(in) == (1u << i), "a button alone shows as that button");
            const auto p = MapQuestInput(frame::Map(in, {}, {}, frame::kGamepadDefaults));
            Check((p.button & all) == want[i], "the default table presses what the layout says");
        }
        // Rebinding: Y now uses items; X and the left bumper press nothing; Look back has no button.
        auto table = frame::kGamepadDefaults;
        frame::Bind(table, GamepadAction::Item, Button::Y);
        frame::Inputs y; y.y = true;
        Check(Has(MapQuestInput(frame::Map(y, {}, {}, table)), PAD_TRIGGER_L), "Y uses items after the rebind");
        frame::Inputs x; x.x = true; x.left_bumper = true;
        Check((MapQuestInput(frame::Map(x, {}, {}, table)).button & all) == 0, "X and left bumper press nothing");
        Check(frame::ButtonsFor(table, GamepadAction::LookBack) == 0, "Look back has no button");
        Check(frame::ButtonsFor(table, GamepadAction::Item) == (1u << 3), "only Y uses items");
        // Accelerate on another button: that button confirms in menus, A no longer does.
        frame::Bind(table, GamepadAction::Accelerate, Button::RightBumper);
        frame::Inputs a; a.a = true;
        Check(!Has(MapQuestInput(frame::Map(a, {}, {}, table)), PAD_BUTTON_A), "A free after Accelerate moved");
        frame::Inputs rb; rb.right_bumper = true;
        const auto prb = MapQuestInput(frame::Map(rb, {}, {}, table));
        Check(Has(prb, PAD_BUTTON_A) && !Has(prb, PAD_TRIGGER_R), "right bumper accelerates, no longer drifts");
        frame::Inputs rt; rt.right_trigger = 1;
        Check(Has(MapQuestInput(frame::Map(rt, {}, {}, table)), PAD_BUTTON_A), "right trigger still accelerates");
        // Keys round trip.
        Check(frame::ActionFromKey(std::string_view("look_back"), frame::kGamepadActionKeys, GamepadAction::None) ==
                  GamepadAction::LookBack, "action key parses");
        Check(frame::ActionFromKey(std::string_view("bogus"), frame::kGamepadActionKeys, GamepadAction::Pause) ==
                  GamepadAction::Pause, "unknown key falls back");
        // The Touch swap does not apply to the Frame table.
        QuestButtonMapping swap; swap.swapItemTrick = true;
        frame::Inputs xi; xi.x = true;
        Check(Has(MapQuestInput(frame::Map(xi, {}), {}, swap), PAD_TRIGGER_L), "swap item and trick leaves the Frame alone");
        // Wii Remote + Nunchuk: A and B by default, Menu as Plus after a rebind.
        auto remote = frame::kRemoteDefaults;
        frame::Inputs m; m.menu = true;
        Check(frame::RemoteActions(m, remote) == 0, "Menu presses nothing in Wii Remote mode by default");
        frame::Bind(remote, frame::RemoteAction::Plus, Button::Menu);
        Check(frame::RemoteActions(m, remote) == (1u << static_cast<int>(frame::RemoteAction::Plus)), "Menu is Plus after the rebind");
        frame::Inputs ab; ab.a = true; ab.b = true;
        Check(frame::RemoteActions(ab, frame::kRemoteDefaults) ==
                  ((1u << static_cast<int>(frame::RemoteAction::A)) | (1u << static_cast<int>(frame::RemoteAction::C))),
              "A is Wii A, B is Nunchuk C");
    }
    std::cerr << (failures ? "frame_controls_tests FAILED\n" : "frame_controls_tests ok\n");
    return failures ? 1 : 0;
}
