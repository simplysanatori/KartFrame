// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Steam Frame controller layout as pure functions, so the table test can check it without OpenXR.
//
// Edit controls (frame_bindings.h) says which Frame inputs press each control of the game's
// controller; by default:
//   right trigger, A      GameCube A (accelerate)    left trigger    GameCube B (reverse)
//   B                     GameCube B (brake / back)  X, left bumper  GameCube L (use item)
//   Y                     GameCube X (look back)     right bumper    GameCube R (drift)
//   left D-pad            GameCube D-pad (tricks)    right Menu      Start
// The grips (drift, or holding the wheel), the sticks and View keep their jobs:
//   left stick            Control Stick (steer)      right stick     D-pad (tricks)
//   left View             tap: back (B), hold 0.5 s: VR settings, press while open: close

#include "vr/frame_bindings.h"
#include "vr/openxr_wii_remote.h"
#include "vr/quest_input.h"

#include <algorithm>
#include <array>
#include <cstdint>

namespace mkw::vr::frame {

// Past this a trigger counts as pressed (Edit controls, and a trigger on a button).
inline constexpr float kTriggerOn = 0.5f;

struct Inputs {
    float right_trigger = 0, left_trigger = 0;
    float right_squeeze = 0, left_squeeze = 0;
    bool a = false, b = false, x = false, y = false;
    bool menu = false, view = false;
    bool left_bumper = false, right_bumper = false;
    std::array<bool, 4> dpad{}; // up, down, left, right
    float left_stick_x = 0, left_stick_y = 0, right_stick_x = 0, right_stick_y = 0;
};

// How far `button` is pressed, 0 to 1 (only the triggers are in between).
inline float Level(const Inputs& in, Button button) noexcept {
    switch (button) {
    case Button::A: return in.a ? 1.f : 0.f;
    case Button::B: return in.b ? 1.f : 0.f;
    case Button::X: return in.x ? 1.f : 0.f;
    case Button::Y: return in.y ? 1.f : 0.f;
    case Button::Menu: return in.menu ? 1.f : 0.f;
    case Button::LeftBumper: return in.left_bumper ? 1.f : 0.f;
    case Button::RightBumper: return in.right_bumper ? 1.f : 0.f;
    case Button::DpadUp: return in.dpad[0] ? 1.f : 0.f;
    case Button::DpadDown: return in.dpad[1] ? 1.f : 0.f;
    case Button::DpadLeft: return in.dpad[2] ? 1.f : 0.f;
    case Button::DpadRight: return in.dpad[3] ? 1.f : 0.f;
    case Button::LeftTrigger: return std::clamp(in.left_trigger, 0.f, 1.f);
    case Button::RightTrigger: return std::clamp(in.right_trigger, 0.f, 1.f);
    default: return 0.f;
    }
}
inline bool Pressed(const Inputs& in, Button button) noexcept {
    return Level(in, button) > kTriggerOn;
}
// The pressed buttons, a bit per Button.
inline Sources PressedMask(const Inputs& in) noexcept {
    Sources mask = 0;
    for (size_t i = 0; i < kButtons; ++i) {
        if (Pressed(in, static_cast<Button>(i))) mask |= static_cast<Sources>(1u << i);
    }
    return mask;
}
// How far the sources of `target` press it (the most of them).
inline float TargetLevel(const Inputs& in, const Table& table, Target target, Sources only = 0xFFFF) noexcept {
    float level = 0;
    const Sources s = table[static_cast<size_t>(target)] & only;
    for (size_t i = 0; i < kButtons; ++i) {
        if (s & (1u << i)) level = std::max(level, Level(in, static_cast<Button>(i)));
    }
    return level;
}

// The Wii Remote + Nunchuk buttons the table's sources press (WPAD_BUTTON_* bits).
inline uint32_t RemoteButtons(const Inputs& in, const Table& table) noexcept {
    using namespace wii_remote;
    static constexpr std::array<std::pair<Target, uint32_t>, 12> kBits{{
        {Target::A, kButtonA}, {Target::B, kButtonB}, {Target::One, kButtonOne}, {Target::Two, kButtonTwo},
        {Target::Plus, kButtonPlus}, {Target::Minus, kButtonMinus}, {Target::DpadUp, kButtonUp},
        {Target::DpadDown, kButtonDown}, {Target::DpadLeft, kButtonLeft}, {Target::DpadRight, kButtonRight},
        {Target::C, kButtonC}, {Target::NunchukZ, kButtonZ}}};
    uint32_t hold = 0;
    for (const auto& [target, bit] : kBits) {
        if (TargetLevel(in, table, target) > kTriggerOn) hold |= bit;
    }
    return hold;
}

struct Context {
    bool grips_hold_wheel = false; // cockpit with hand steering on
    bool view_back_pulse = false;  // a View tap, sent as B for a short pulse after release
};

// Fills the gameplay fields of a QuestInput (everything but poses and wheel state) for the GameCube
// controller of Gamepad mode. MapQuestInput turns it into the pad: accelerate A, brake B, item L,
// drift R, look back X, pause Start, the tricks axes the D-pad, pad_extra Y and Z.
inline QuestInput Map(const Inputs& in, const Context& ctx, QuestInput base = {},
                      const Table& table = kGamepadDefaults) noexcept {
    const auto on = [&](Target t, Sources only = 0xFFFF) { return TargetLevel(in, table, t, only) > kTriggerOn; };
    const Sources buttons = static_cast<Sources>(~kTriggers);
    QuestInput q = base;
    q.active = true;
    q.frame_layout = true;
    q.cockpit_controls = false;
    q.steering_x = in.left_stick_x;
    q.steering_y = in.left_stick_y;
    q.tricks_x = in.right_stick_x;
    q.tricks_y = in.right_stick_y;
    q.accelerate = TargetLevel(in, table, Target::A);
    // In the game's menus the triggers point and select (vr_menu_pointer.inl): confirm and back
    // come from buttons only.
    q.confirm = on(Target::A, buttons);
    // A trigger on B reverses: B, with A and R let go, so it works with the accelerator held.
    q.reverse = on(Target::B, kTriggers);
    q.brake = on(Target::B, buttons) || ctx.view_back_pulse;
    q.item = on(Target::L) ? 1.0f : 0.0f;
    q.look_back = on(Target::X);
    q.drift = (on(Target::R) || (!ctx.grips_hold_wheel && std::max(in.left_squeeze, in.right_squeeze) > 0.5f)) ? 1.0f : 0.0f;
    q.trick = false;
    // The D-pad goes through the tricks axes, not `trick`, which MapQuestInput reads with the item
    // as the VR settings chord.
    q.tricks_y = std::clamp(q.tricks_y + (on(Target::DpadUp) ? 1.f : 0.f) - (on(Target::DpadDown) ? 1.f : 0.f), -1.f, 1.f);
    q.tricks_x = std::clamp(q.tricks_x + (on(Target::DpadRight) ? 1.f : 0.f) - (on(Target::DpadLeft) ? 1.f : 0.f), -1.f, 1.f);
    q.pause = on(Target::Start);
    q.pad_extra = static_cast<uint16_t>((on(Target::Y) ? PAD_BUTTON_Y : 0) | (on(Target::Z) ? PAD_TRIGGER_Z : 0));
    return q;
}

// View button: a tap goes back on release, a hold of kHoldNs opens the VR settings, a press while
// the settings are open closes them (and never also goes back).
class ViewButton {
public:
    static constexpr int64_t kHoldNs = 500'000'000, kPulseNs = 120'000'000;
    struct Result {
        bool open_panel = false;  // hold completed: open the settings
        bool close_press = false; // pressed while open: close them
        bool back_pulse = false;  // tap released recently: B
    };
    Result Update(bool down, int64_t now, bool panel_open) noexcept {
        Result r;
        const bool pressed = down && !held_;
        if (pressed) {
            down_at_ = now;
            consumed_ = panel_open;
            r.close_press = panel_open;
        }
        if (down && !consumed_ && now - down_at_ >= kHoldNs) {
            r.open_panel = true;
            consumed_ = true;
        }
        if (!down && held_ && !consumed_) pulse_until_ = now + kPulseNs;
        held_ = down;
        r.back_pulse = now < pulse_until_;
        return r;
    }
    void Reset() noexcept { held_ = consumed_ = false; down_at_ = pulse_until_ = 0; }
private:
    bool held_ = false, consumed_ = false;
    int64_t down_at_ = 0, pulse_until_ = 0;
};

} // namespace mkw::vr::frame
