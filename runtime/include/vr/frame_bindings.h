// Copyright 2026 Dolphin Emulator Project (Assign, after Baiji VR's PadEdit::Press)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Edit controls for the Steam Frame controllers, the way Azahar VR and Baiji VR do it: the game's
// controller is edited. Each of its controls (the target: GameCube A, Wii Plus, Nunchuk C...) has the
// Steam Frame inputs that press it (the sources). Gamepad mode edits the GameCube controller, Wii
// Remote + Nunchuk mode the remote and its Nunchuk. No OpenXR and no game types here
// (runtime_config.h includes it); frame_controls.h maps the controllers through it.
//
// Saved in Config.toml, one key per target, all of a mode's targets at once:
//   [vr_frame_gamepad]     gc_a = ["a"]
//   [vr_frame_wii_remote]  wii_b = ["b", "right_trigger"]
// A, B, X and Y in the table are face slots, as Azahar VR's Control::A..Y: the Face buttons setting
// ([vr] face_buttons) says which Frame button is in each (By position, the default: the one in the
// game controller's place, so slot A is the Frame's B; By label: the one printed so). Flipping it
// never rewrites the table. Physical() and Slots() turn one into the other.
// A button can be in several targets' lists: it presses all of them (Share buttons in Edit controls,
// or a hand edit).
// Older builds (2026-12-01) saved the other way round, one key per Frame button naming its action
// (`a = "accelerate"`, only changed buttons); ReadTable converts those.

#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace mkw::vr::frame {

// What can be pressed on the Frame's controllers and given to a target (Baiji VR's PadInput set).
// The grips (drift, or holding the wheel), the stick clicks (camera), View (tap: back, or Wii Minus;
// hold: settings) and the sticks keep their own jobs. In a table A, B, X and Y are face slots (above).
enum class Button : uint8_t {
    A, B, X, Y, Menu, LeftBumper, RightBumper, DpadUp, DpadDown, DpadLeft, DpadRight, LeftTrigger, RightTrigger, Count
};
inline constexpr size_t kButtons = static_cast<size_t>(Button::Count);
inline constexpr std::array<std::string_view, kButtons> kButtonKeys{
    "a", "b", "x", "y", "menu", "left_bumper", "right_bumper", "dpad_up", "dpad_down", "dpad_left", "dpad_right",
    "left_trigger", "right_trigger"};
inline constexpr std::array<std::string_view, kButtons> kButtonNames{
    "A", "B", "X", "Y", "Menu", "Left bumper", "Right bumper", "D-pad up", "D-pad down", "D-pad left", "D-pad right",
    "Left trigger", "Right trigger"};
// A set of Buttons, a bit each.
using Sources = uint16_t;
constexpr Sources Bit(Button b) noexcept { return static_cast<Sources>(1u << static_cast<unsigned>(b)); }
inline constexpr Sources kTriggers = Bit(Button::LeftTrigger) | Bit(Button::RightTrigger);

// The game controller's controls that can be given a source.
enum class Target : uint8_t {
    A, B, X, Y, Z, L, R, Start, DpadUp, DpadDown, DpadLeft, DpadRight, // GameCube (A, B, D-pad: Wii Remote too)
    One, Two, Plus, Minus, C, NunchukZ, Shake,                          // Wii Remote + Nunchuk
    Count
};
inline constexpr size_t kTargets = static_cast<size_t>(Target::Count);
using Table = std::array<Sources, kTargets>;

enum class Mode : uint8_t { WiiRemote, Gamepad }; // as the VR controllers row (0, 1)

inline constexpr std::array<Target, 12> kGamepadTargets{
    Target::A, Target::B, Target::X, Target::Y, Target::Z, Target::L, Target::R, Target::Start,
    Target::DpadUp, Target::DpadDown, Target::DpadLeft, Target::DpadRight};
inline constexpr std::array<Target, 13> kRemoteTargets{
    Target::A, Target::B, Target::One, Target::Two, Target::Plus, Target::Minus,
    Target::DpadUp, Target::DpadDown, Target::DpadLeft, Target::DpadRight, Target::C, Target::NunchukZ, Target::Shake};
inline constexpr std::span<const Target> TargetsOf(Mode mode) noexcept {
    if (mode == Mode::Gamepad) return kGamepadTargets;
    return kRemoteTargets;
}
inline constexpr bool HasTarget(Mode mode, Target target) noexcept {
    for (Target t : TargetsOf(mode)) {
        if (t == target) return true;
    }
    return false;
}

// The control's name on its controller, as printed on it.
inline constexpr std::string_view TargetName(Target t) noexcept {
    constexpr std::array<std::string_view, kTargets> names{
        "A", "B", "X", "Y", "Z", "L", "R", "Start", "D-pad up", "D-pad down", "D-pad left", "D-pad right",
        "1", "2", "Plus", "Minus", "C", "Z", "Shake"};
    return names[static_cast<size_t>(t)];
}
// Its key in Config.toml.
inline constexpr std::string_view TargetKey(Mode mode, Target t) noexcept {
    constexpr std::array<std::string_view, kTargets> gamecube{
        "gc_a", "gc_b", "gc_x", "gc_y", "gc_z", "gc_l", "gc_r", "gc_start", "gc_dpad_up", "gc_dpad_down",
        "gc_dpad_left", "gc_dpad_right", "", "", "", "", "", "", ""};
    constexpr std::array<std::string_view, kTargets> wii{
        "wii_a", "wii_b", "", "", "", "", "", "", "wii_dpad_up", "wii_dpad_down", "wii_dpad_left", "wii_dpad_right",
        "wii_1", "wii_2", "wii_plus", "wii_minus", "nunchuk_c", "nunchuk_z", "wii_shake"};
    return (mode == Mode::Gamepad ? gamecube : wii)[static_cast<size_t>(t)];
}

// Face buttons ([vr] face_buttons): how the Frame's A, B, X and Y fill the table's face slots.
// By position (the default) the Frame's B (right) is slot A, A (bottom) slot B, Y (top) slot X and
// X (left) slot Y, the places of a Nintendo controller's A, B, X and Y; by label each is its own.
enum class Face : uint8_t { Position, Label };
inline constexpr std::array<std::string_view, 2> kFaceKeys{"position", "label"};
// The Frame buttons that press `slots` (and back: the swap is its own inverse).
constexpr Sources Physical(Sources slots, Face face) noexcept {
    if (face == Face::Label) return slots;
    constexpr Sources kA = Bit(Button::A), kB = Bit(Button::B), kX = Bit(Button::X), kY = Bit(Button::Y);
    Sources out = static_cast<Sources>(slots & ~(kA | kB | kX | kY));
    if (slots & kA) out |= kB;
    if (slots & kB) out |= kA;
    if (slots & kX) out |= kY;
    if (slots & kY) out |= kX;
    return out;
}
// The face slots the Frame buttons `physical` are in.
constexpr Sources Slots(Sources physical, Face face) noexcept { return Physical(physical, face); }
constexpr Button SlotOf(Button physical, Face face) noexcept {
    if (face == Face::Label) return physical;
    switch (physical) {
    case Button::A: return Button::B;
    case Button::B: return Button::A;
    case Button::X: return Button::Y;
    case Button::Y: return Button::X;
    default: return physical;
    }
}

constexpr Table MakeTable(std::initializer_list<std::pair<Target, Sources>> entries) {
    Table t{};
    for (const auto& [target, sources] : entries) t[static_cast<size_t>(target)] = sources;
    return t;
}
// Baiji VR's Steam Frame profiles (Data/Sys/Profiles/GCPad/Steam Frame GameCube.ini and
// Wiimote/Steam Frame Wii Remote + Nunchuk.ini, branch steam-frame), in face slots: By position
// they press the game controller's buttons in the same places, By label the ones printed the same.
// Gamepad (GameCube): slot A is A (accelerate), slot B is B (brake), slots X and Y are X (look back)
// and Y, the right bumper Z, the left trigger L (use item), the right trigger R (drift), Menu Start,
// the D-pad the D-pad (tricks). Wii Remote + Nunchuk: slot A is Wii A, slot B and the right trigger
// Wii B, slot X Wii 1, slot Y Wii 2, Menu Plus, the D-pad the D-pad, the left bumper Nunchuk C, the
// left trigger Nunchuk Z, the right bumper a shake. View taps Wii Minus (a fixed job), so Minus has
// no source here.
inline constexpr Table kGamepadDefaults = MakeTable({
    {Target::A, Bit(Button::A)},
    {Target::B, Bit(Button::B)},
    {Target::X, Bit(Button::X)},
    {Target::Y, Bit(Button::Y)},
    {Target::Z, Bit(Button::RightBumper)},
    {Target::L, Bit(Button::LeftTrigger)},
    {Target::R, Bit(Button::RightTrigger)},
    {Target::Start, Bit(Button::Menu)},
    {Target::DpadUp, Bit(Button::DpadUp)},
    {Target::DpadDown, Bit(Button::DpadDown)},
    {Target::DpadLeft, Bit(Button::DpadLeft)},
    {Target::DpadRight, Bit(Button::DpadRight)},
});
inline constexpr Table kRemoteDefaults = MakeTable({
    {Target::A, Bit(Button::A)},
    {Target::B, Bit(Button::B) | Bit(Button::RightTrigger)},
    {Target::One, Bit(Button::X)},
    {Target::Two, Bit(Button::Y)},
    {Target::Plus, Bit(Button::Menu)},
    {Target::DpadUp, Bit(Button::DpadUp)},
    {Target::DpadDown, Bit(Button::DpadDown)},
    {Target::DpadLeft, Bit(Button::DpadLeft)},
    {Target::DpadRight, Bit(Button::DpadRight)},
    {Target::C, Bit(Button::LeftBumper)},
    {Target::NunchukZ, Bit(Button::LeftTrigger)},
    {Target::Shake, Bit(Button::RightBumper)},
});
inline constexpr const Table& DefaultsOf(Mode mode) noexcept {
    return mode == Mode::Gamepad ? kGamepadDefaults : kRemoteDefaults;
}

inline int CountOf(Sources s) noexcept {
    int n = 0;
    for (; s; s &= static_cast<Sources>(s - 1)) ++n;
    return n;
}

// Edit controls (after Baiji VR's PadEdit::Press, itself after Azahar VR's remap): `target` is now
// pressed by `source` alone. A target that had `source` takes what `target` had (a swap), or, when
// it had more, just loses it. Returns the targets that changed, `target` last; none when `target`
// had exactly `source` already.
inline std::vector<Target> Assign(Table& table, Mode mode, Target target, Button source) {
    std::vector<Target> changed;
    if (source == Button::Count || !HasTarget(mode, target)) return changed;
    const Sources chosen = Bit(source);
    const Sources old = table[static_cast<size_t>(target)];
    if (old == chosen) return changed;
    for (Target other : TargetsOf(mode)) {
        Sources& had = table[static_cast<size_t>(other)];
        if (other == target || !(had & chosen)) continue;
        if (had == chosen) {
            had = old;
        } else if (CountOf(old) == 1 && !(had & old)) {
            had = static_cast<Sources>((had & ~chosen) | old);
        } else {
            had = static_cast<Sources>(had & ~chosen);
        }
        changed.push_back(other);
    }
    table[static_cast<size_t>(target)] = chosen;
    changed.push_back(target);
    return changed;
}

// Edit controls with Share buttons on (Boto VR's PadEdit the same): `source` is added to `target`,
// or taken off it when it had it already, unless it is the last one (a control is not left with
// none by accident). The other targets keep theirs, so one button can press several. Returns
// `target`, or none when nothing changed or `target` is not in `mode`.
inline std::vector<Target> Share(Table& table, Mode mode, Target target, Button source) {
    if (source == Button::Count || !HasTarget(mode, target)) return {};
    Sources& s = table[static_cast<size_t>(target)];
    if (s == Bit(source)) return {};
    s = static_cast<Sources>(s ^ Bit(source));
    return {target};
}

// "Right trigger or A", "None".
inline std::string DescribeSources(Sources s) {
    std::string out;
    // Triggers first: they are what most players reach for.
    constexpr std::array<Button, kButtons> order{
        Button::RightTrigger, Button::LeftTrigger, Button::A, Button::B, Button::X, Button::Y, Button::Menu,
        Button::LeftBumper, Button::RightBumper, Button::DpadUp, Button::DpadDown, Button::DpadLeft, Button::DpadRight};
    for (Button b : order) {
        if (!(s & Bit(b))) continue;
        if (!out.empty()) out += " or ";
        out += kButtonNames[static_cast<size_t>(b)];
    }
    return out.empty() ? "None" : out;
}

// Config.toml: a target's value, ["b", "right_trigger"] (face slots).
inline Sources SourcesFromKeys(const std::vector<std::string>& keys) noexcept {
    Sources s = 0;
    for (const auto& key : keys) {
        for (size_t i = 0; i < kButtons; ++i) {
            if (kButtonKeys[i] == key) s |= static_cast<Sources>(1u << i);
        }
    }
    return s;
}
inline std::string SourcesToToml(Sources s) {
    std::string out = "[";
    for (size_t i = 0; i < kButtons; ++i) {
        if (!(s & (1u << i))) continue;
        if (out.size() > 1) out += ", ";
        out += '"';
        out += kButtonKeys[i];
        out += '"';
    }
    return out + "]";
}

// ---- The layout of 2026-12-01: a Frame button (as printed) names its action ----
namespace legacy {
// The buttons it had (Button's first eleven), and their actions.
inline constexpr size_t kButtons = 11;
inline constexpr std::array<std::string_view, 11> kGamepadActions{
    "none", "accelerate", "brake", "item", "look_back", "drift", "pause", "dpad_up", "dpad_down", "dpad_left", "dpad_right"};
inline constexpr std::array<Target, 11> kGamepadTargetOf{
    Target::Count, Target::A, Target::B, Target::L, Target::X, Target::R, Target::Start,
    Target::DpadUp, Target::DpadDown, Target::DpadLeft, Target::DpadRight};
inline constexpr std::array<int, 11> kGamepadDefaults{1, 2, 3, 4, 6, 3, 5, 7, 8, 9, 10};
inline constexpr std::array<std::string_view, 7> kRemoteActions{"none", "a", "c", "1", "2", "minus", "plus"};
inline constexpr std::array<Target, 7> kRemoteTargetOf{
    Target::Count, Target::A, Target::C, Target::One, Target::Two, Target::Minus, Target::Plus};
inline constexpr std::array<int, 11> kRemoteDefaults{1, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0};
} // namespace legacy

// A mode's table from Config.toml. `list(key)` reads a target's sources (std::optional of a vector
// of strings), `text(key)` an old button's action (std::optional<std::string>). When the section has
// none of the target keys, the old layout is read: unchanged (or no section at all) it gives today's
// defaults; changed, each button keeps its job (in the face slot it is in By position, the default),
// the triggers keep what they did (they had fixed jobs), and in Wii Remote mode Menu becomes Plus
// unless the file gave Menu a job of its own.
template <typename List, typename Text> Table ReadTable(Mode mode, List&& list, Text&& text) {
    Table table = DefaultsOf(mode);
    std::array<bool, kTargets> given{};
    bool any = false;
    for (Target t : TargetsOf(mode)) {
        if (std::optional<std::vector<std::string>> keys = list(TargetKey(mode, t))) {
            table[static_cast<size_t>(t)] = SourcesFromKeys(*keys);
            given[static_cast<size_t>(t)] = any = true;
        }
    }
    if (any) {
        // Each key keeps every source it names, even one another key names too (Share buttons, or a
        // hand edit: one button can press several targets, as in Boto VR's profiles). A missing key's
        // default only gets what no key names, so a file from a build without that key keeps the
        // buttons it moved.
        Sources named = 0;
        for (Target t : TargetsOf(mode)) {
            if (given[static_cast<size_t>(t)]) named |= table[static_cast<size_t>(t)];
        }
        for (Target t : TargetsOf(mode)) {
            if (given[static_cast<size_t>(t)]) continue;
            Sources& s = table[static_cast<size_t>(t)];
            s = static_cast<Sources>(s & ~named);
        }
        return table;
    }
    const bool gamepad = mode == Mode::Gamepad;
    std::array<int, legacy::kButtons> action = gamepad ? legacy::kGamepadDefaults : legacy::kRemoteDefaults;
    bool menu_given = false;
    for (size_t i = 0; i < legacy::kButtons; ++i) {
        const std::optional<std::string> value = text(kButtonKeys[i]);
        if (!value) continue;
        if (i == static_cast<size_t>(Button::Menu)) menu_given = true;
        const auto parse = [&](const auto& keys) {
            for (size_t k = 0; k < keys.size(); ++k) {
                if (keys[k] == *value) action[i] = static_cast<int>(k);
            }
        };
        if (gamepad) parse(legacy::kGamepadActions); else parse(legacy::kRemoteActions);
    }
    // Never changed (or no section): today's defaults. In Wii Remote mode an old Menu = "none" was a
    // change (Menu pressed Plus unless told otherwise).
    if (action == (gamepad ? legacy::kGamepadDefaults : legacy::kRemoteDefaults) && (gamepad || !menu_given))
        return DefaultsOf(mode);
    table = {};
    for (size_t i = 0; i < legacy::kButtons; ++i) {
        const Target t = gamepad ? legacy::kGamepadTargetOf[static_cast<size_t>(action[i])]
                                 : legacy::kRemoteTargetOf[static_cast<size_t>(action[i])];
        if (t != Target::Count) table[static_cast<size_t>(t)] |= static_cast<Sources>(1u << i);
    }
    for (Sources& s : table) s = Slots(s, Face::Position); // the old file named the printed buttons
    if (gamepad) {
        table[static_cast<size_t>(Target::A)] |= Bit(Button::RightTrigger); // accelerate
        table[static_cast<size_t>(Target::B)] |= Bit(Button::LeftTrigger);  // reverse
    } else {
        table[static_cast<size_t>(Target::B)] |= Bit(Button::RightTrigger);
        table[static_cast<size_t>(Target::NunchukZ)] |= Bit(Button::LeftTrigger);
        if (!menu_given) table[static_cast<size_t>(Target::Plus)] |= Bit(Button::Menu);
    }
    return table;
}

} // namespace mkw::vr::frame
