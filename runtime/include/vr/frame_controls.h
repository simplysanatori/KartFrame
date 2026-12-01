// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Steam Frame controller layout as pure functions, so the table test can check it without OpenXR.
//
//   right trigger, A      accelerate        left trigger   reverse
//   B                     brake / back      X, left bumper use item
//   Y                     look back         both grips, right bumper   drift
//   left D-pad            D-pad             right Menu     Start
//   left View             tap: back (B), hold 0.5 s: VR settings, press while open: close
//
// Edit controls changes which button does what (Bindings below; the triggers, grips, sticks and View
// keep their jobs). Saved in Config.toml as [vr_frame_gamepad] and [vr_frame_wii_remote], one key per
// button ("a = \"accelerate\""); a missing key is the default.

#include "vr/frame_bindings.h"
#include "vr/quest_input.h"

#include <algorithm>
#include <array>
#include <cstdint>

namespace mkw::vr::frame {

struct Inputs {
    float right_trigger = 0, left_trigger = 0;
    float right_squeeze = 0, left_squeeze = 0;
    bool a = false, b = false, x = false, y = false;
    bool menu = false, view = false;
    bool left_bumper = false, right_bumper = false;
    std::array<bool, 4> dpad{}; // up, down, left, right
    float left_stick_x = 0, left_stick_y = 0, right_stick_x = 0, right_stick_y = 0;
};

inline bool Pressed(const Inputs& in, Button button) noexcept {
    switch (button) {
    case Button::A: return in.a;
    case Button::B: return in.b;
    case Button::X: return in.x;
    case Button::Y: return in.y;
    case Button::Menu: return in.menu;
    case Button::LeftBumper: return in.left_bumper;
    case Button::RightBumper: return in.right_bumper;
    case Button::DpadUp: return in.dpad[0];
    case Button::DpadDown: return in.dpad[1];
    case Button::DpadLeft: return in.dpad[2];
    case Button::DpadRight: return in.dpad[3];
    default: return false;
    }
}
// The pressed buttons, a bit per Button.
inline uint32_t PressedMask(const Inputs& in) noexcept {
    uint32_t mask = 0;
    for (size_t i = 0; i < kButtons; ++i) {
        if (Pressed(in, static_cast<Button>(i))) mask |= 1u << i;
    }
    return mask;
}
// The Wii Remote + Nunchuk actions the pressed buttons ask for, a bit per RemoteAction.
inline uint32_t RemoteActions(const Inputs& in, const RemoteBindings& table) noexcept {
    uint32_t mask = 0;
    for (size_t i = 0; i < kButtons; ++i) {
        if (table[i] != RemoteAction::None && Pressed(in, static_cast<Button>(i))) mask |= 1u << static_cast<int>(table[i]);
    }
    return mask;
}

struct Context {
    bool grips_hold_wheel = false; // cockpit with hand steering on
    bool view_back_pulse = false;  // a View tap, sent as B for a short pulse after release
};

// Fills the gameplay fields of a QuestInput (everything but poses and wheel state).
// The buttons go through `bind` (Edit controls); the triggers, grips, sticks and View keep their jobs.
inline QuestInput Map(const Inputs& in, const Context& ctx, QuestInput base = {},
                      const GamepadBindings& bind = kGamepadDefaults) noexcept {
    std::array<bool, static_cast<size_t>(GamepadAction::Count)> act{};
    for (size_t i = 0; i < kButtons; ++i) {
        if (Pressed(in, static_cast<Button>(i))) act[static_cast<size_t>(bind[i])] = true;
    }
    const auto on = [&act](GamepadAction a) { return act[static_cast<size_t>(a)]; };
    QuestInput q = base;
    q.active = true;
    q.frame_layout = true;
    q.cockpit_controls = false;
    q.steering_x = in.left_stick_x;
    q.steering_y = in.left_stick_y;
    q.tricks_x = in.right_stick_x;
    q.tricks_y = in.right_stick_y;
    q.accelerate = std::max(in.right_trigger, on(GamepadAction::Accelerate) ? 1.0f : 0.0f);
    q.confirm = on(GamepadAction::Accelerate);
    q.reverse = in.left_trigger > 0.5f;
    q.brake = on(GamepadAction::Brake) || ctx.view_back_pulse;
    q.item = on(GamepadAction::Item) ? 1.0f : 0.0f;
    q.look_back = on(GamepadAction::LookBack);
    q.drift = (on(GamepadAction::Drift) || (!ctx.grips_hold_wheel && std::max(in.left_squeeze, in.right_squeeze) > 0.5f)) ? 1.0f : 0.0f;
    q.trick = false;
    q.tricks_y = std::clamp(q.tricks_y + (on(GamepadAction::DpadUp) ? 1.f : 0.f) - (on(GamepadAction::DpadDown) ? 1.f : 0.f), -1.f, 1.f);
    q.tricks_x = std::clamp(q.tricks_x + (on(GamepadAction::DpadRight) ? 1.f : 0.f) - (on(GamepadAction::DpadLeft) ? 1.f : 0.f), -1.f, 1.f);
    q.pause = on(GamepadAction::Pause);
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
