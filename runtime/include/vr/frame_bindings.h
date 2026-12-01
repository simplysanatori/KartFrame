// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Edit controls for the Steam Frame controllers: which button does what, in Gamepad mode and in Wii
// Remote + Nunchuk mode. No OpenXR and no game types here (runtime_config.h includes it); the mapping
// that reads it is frame_controls.h.

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace mkw::vr::frame {

// The buttons Edit controls can give a job.
enum class Button : uint8_t { A, B, X, Y, Menu, LeftBumper, RightBumper, DpadUp, DpadDown, DpadLeft, DpadRight, Count };
inline constexpr size_t kButtons = static_cast<size_t>(Button::Count);
inline constexpr std::array<std::string_view, kButtons> kButtonKeys{
    "a", "b", "x", "y", "menu", "left_bumper", "right_bumper", "dpad_up", "dpad_down", "dpad_left", "dpad_right"};
inline constexpr std::array<std::string_view, kButtons> kButtonNames{
    "A", "B", "X", "Y", "Menu", "Left bumper", "Right bumper", "D-pad up", "D-pad down", "D-pad left", "D-pad right"};

// What a button does in Gamepad mode (GameCube pad) and in Wii Remote + Nunchuk mode.
enum class GamepadAction : uint8_t { None, Accelerate, Brake, Item, LookBack, Drift, Pause, DpadUp, DpadDown, DpadLeft, DpadRight, Count };
enum class RemoteAction : uint8_t { None, A, C, One, Two, Minus, Plus, Count };
inline constexpr std::array<std::string_view, static_cast<size_t>(GamepadAction::Count)> kGamepadActionKeys{
    "none", "accelerate", "brake", "item", "look_back", "drift", "pause", "dpad_up", "dpad_down", "dpad_left", "dpad_right"};
inline constexpr std::array<std::string_view, static_cast<size_t>(GamepadAction::Count)> kGamepadActionNames{
    "None", "Accelerate", "Brake / back", "Use item", "Look back", "Drift", "Pause", "D-pad up (trick)", "D-pad down",
    "D-pad left", "D-pad right"};
inline constexpr std::array<std::string_view, static_cast<size_t>(RemoteAction::Count)> kRemoteActionKeys{
    "none", "a", "c", "1", "2", "minus", "plus"};
inline constexpr std::array<std::string_view, static_cast<size_t>(RemoteAction::Count)> kRemoteActionNames{
    "None", "Accelerate (A)", "Look back (C)", "Wii 1", "Wii 2", "Wii Minus", "Pause (Plus)"};

template <typename Action> using Bindings = std::array<Action, kButtons>;
using GamepadBindings = Bindings<GamepadAction>;
using RemoteBindings = Bindings<RemoteAction>;
// Today's layout (the table at the top).
inline constexpr GamepadBindings kGamepadDefaults{
    GamepadAction::Accelerate, GamepadAction::Brake, GamepadAction::Item, GamepadAction::LookBack,
    GamepadAction::Pause, GamepadAction::Item, GamepadAction::Drift, GamepadAction::DpadUp,
    GamepadAction::DpadDown, GamepadAction::DpadLeft, GamepadAction::DpadRight};
// openxr_wii_remote.h's RemoteButtons on the Frame: right A is Wii A, right B Nunchuk C; X, Y, Menu,
// the bumpers and the D-pad press nothing (the right trigger is Wii B, the left trigger Z, the right
// stick 1 and 2).
inline constexpr RemoteBindings kRemoteDefaults{
    RemoteAction::A, RemoteAction::C, RemoteAction::None, RemoteAction::None, RemoteAction::None, RemoteAction::None,
    RemoteAction::None, RemoteAction::None, RemoteAction::None, RemoteAction::None, RemoteAction::None};

// Edit controls: `button` now does `action`, and no other button does (a button does one thing).
// Buttons that did `action` before press nothing until given a job.
template <typename Action> inline void Bind(Bindings<Action>& table, Action action, Button button) noexcept {
    if (button == Button::Count) return;
    if (action != Action::None) {
        for (Action& a : table) {
            if (a == action) a = Action::None;
        }
    }
    table[static_cast<size_t>(button)] = action;
}
// The buttons that do `action` (a bit per Button).
template <typename Action> inline uint32_t ButtonsFor(const Bindings<Action>& table, Action action) noexcept {
    uint32_t mask = 0;
    for (size_t i = 0; i < kButtons; ++i) {
        if (table[i] == action) mask |= 1u << i;
    }
    return mask;
}
template <typename Action, size_t N>
inline Action ActionFromKey(std::string_view key, const std::array<std::string_view, N>& keys, Action fallback) noexcept {
    for (size_t i = 0; i < N; ++i) {
        if (keys[i] == key) return static_cast<Action>(i);
    }
    return fallback;
}

} // namespace mkw::vr::frame
