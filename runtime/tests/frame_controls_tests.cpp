// SPDX-License-Identifier: GPL-3.0-or-later
#include "vr/frame_controls.h"
#include "vr/frame_edit.h"
#include "vr/game_menu_pointer.h"
#include <iostream>
#include <map>
#include <optional>

using namespace mkw::vr;
static int failures = 0;
static void Check(bool c, const char* m) { if (!c) { ++failures; std::cerr << "FAILED: " << m << '\n'; } }

static PADStatus Pad(const frame::Inputs& in, frame::Context ctx = {}) {
    return MapQuestInput(frame::Map(in, ctx));
}
static bool Has(const PADStatus& p, uint16_t b) { return (p.button & b) == b; }


// ---- The layout of 2026-12-01 (cfe6cc7), kept to check that old files keep their bindings ----
namespace old {
enum class Pad : uint8_t { None, Accelerate, Brake, Item, LookBack, Drift, Pause, DpadUp, DpadDown, DpadLeft, DpadRight, Count };
using Table = std::array<Pad, 11>;
constexpr Table kDefaults{Pad::Accelerate, Pad::Brake, Pad::Item, Pad::LookBack, Pad::Pause, Pad::Item, Pad::Drift,
                          Pad::DpadUp, Pad::DpadDown, Pad::DpadLeft, Pad::DpadRight};
bool Down(const frame::Inputs& in, size_t i) {
    return i < 11 && frame::Pressed(in, static_cast<frame::Button>(i));
}
QuestInput Map(const frame::Inputs& in, const frame::Context& ctx, const Table& bind) {
    std::array<bool, static_cast<size_t>(Pad::Count)> act{};
    for (size_t i = 0; i < 11; ++i) {
        if (Down(in, i)) act[static_cast<size_t>(bind[i])] = true;
    }
    const auto on = [&act](Pad a) { return act[static_cast<size_t>(a)]; };
    QuestInput q;
    q.active = true;
    q.frame_layout = true;
    q.steering_x = in.left_stick_x;
    q.steering_y = in.left_stick_y;
    q.tricks_x = in.right_stick_x;
    q.tricks_y = in.right_stick_y;
    q.accelerate = std::max(in.right_trigger, on(Pad::Accelerate) ? 1.0f : 0.0f);
    q.confirm = on(Pad::Accelerate);
    q.reverse = in.left_trigger > 0.5f;
    q.brake = on(Pad::Brake) || ctx.view_back_pulse;
    q.item = on(Pad::Item) ? 1.0f : 0.0f;
    q.look_back = on(Pad::LookBack);
    q.drift = (on(Pad::Drift) || (!ctx.grips_hold_wheel && std::max(in.left_squeeze, in.right_squeeze) > 0.5f)) ? 1.0f : 0.0f;
    q.tricks_y = std::clamp(q.tricks_y + (on(Pad::DpadUp) ? 1.f : 0.f) - (on(Pad::DpadDown) ? 1.f : 0.f), -1.f, 1.f);
    q.tricks_x = std::clamp(q.tricks_x + (on(Pad::DpadRight) ? 1.f : 0.f) - (on(Pad::DpadLeft) ? 1.f : 0.f), -1.f, 1.f);
    q.pause = on(Pad::Pause);
    return q;
}
// openxr_input.cpp then: A was Wii A and B Nunchuk C by table (RemoteAction: none a c 1 2 minus plus), and
// wii_remote::RemoteButtons pressed Wii B with the right trigger and Z with the left.
uint32_t Remote(const frame::Inputs& in, const std::array<int, 11>& bind) {
    static constexpr std::array<uint32_t, 7> kBits{0u, wii_remote::kButtonA, wii_remote::kButtonC, wii_remote::kButtonOne,
                                                  wii_remote::kButtonTwo, wii_remote::kButtonMinus, wii_remote::kButtonPlus};
    uint32_t hold = 0;
    for (size_t i = 0; i < 11; ++i) {
        if (Down(in, i)) hold |= kBits[static_cast<size_t>(bind[i])];
    }
    if (in.right_trigger > 0.5f) hold |= wii_remote::kButtonB;
    if (in.left_trigger > 0.5f) hold |= wii_remote::kButtonZ;
    return hold;
}
} // namespace old

// Every Frame input alone, both triggers together, and a few pairs.
static std::vector<frame::Inputs> Presses() {
    std::vector<frame::Inputs> out;
    const auto with = [](size_t i, frame::Inputs in = {}) {
        switch (static_cast<frame::Button>(i)) {
        case frame::Button::A: in.a = true; break;
        case frame::Button::B: in.b = true; break;
        case frame::Button::X: in.x = true; break;
        case frame::Button::Y: in.y = true; break;
        case frame::Button::Menu: in.menu = true; break;
        case frame::Button::LeftBumper: in.left_bumper = true; break;
        case frame::Button::RightBumper: in.right_bumper = true; break;
        case frame::Button::LeftTrigger: in.left_trigger = 1; break;
        case frame::Button::RightTrigger: in.right_trigger = 1; break;
        default: in.dpad[i - static_cast<size_t>(frame::Button::DpadUp)] = true; break;
        }
        return in;
    };
    out.push_back({});
    for (size_t i = 0; i < frame::kButtons; ++i) out.push_back(with(i));
    for (size_t i = 0; i < frame::kButtons; ++i) {
        out.push_back(with(i, with(static_cast<size_t>(frame::Button::RightTrigger))));
        out.push_back(with(i, with(static_cast<size_t>(frame::Button::LeftTrigger))));
    }
    frame::Inputs light; light.right_trigger = 0.3f; out.push_back(light);
    frame::Inputs grips; grips.left_squeeze = grips.right_squeeze = 1; out.push_back(grips);
    return out;
}

static bool SamePad(const PADStatus& a, const PADStatus& b) {
    return a.button == b.button && a.stickX == b.stickX && a.stickY == b.stickY && a.triggerL == b.triggerL &&
           a.triggerR == b.triggerR && a.analogA == b.analogA && a.analogB == b.analogB;
}

// A config section as ReadTable reads it: target keys (lists) and old button keys (text).
struct Section {
    std::map<std::string, std::vector<std::string>> lists;
    std::map<std::string, std::string> text;
    frame::Table Read(frame::Mode mode) const {
        return frame::ReadTable(
            mode,
            [this](std::string_view k) -> std::optional<std::vector<std::string>> {
                const auto it = lists.find(std::string(k));
                if (it == lists.end()) return std::nullopt;
                return it->second;
            },
            [this](std::string_view k) -> std::optional<std::string> {
                const auto it = text.find(std::string(k));
                if (it == text.end()) return std::nullopt;
                return it->second;
            });
    }
};

static frame::Sources S(std::initializer_list<frame::Button> b) {
    frame::Sources s = 0;
    for (auto x : b) s |= frame::Bit(x);
    return s;
}
static frame::Sources At(const frame::Table& t, frame::Target target) { return t[static_cast<size_t>(target)]; }

static void EditControlsTests() {
    using frame::Button; using frame::Target; using frame::Mode;
    const uint16_t all = PAD_BUTTON_A | PAD_BUTTON_B | PAD_BUTTON_X | PAD_BUTTON_Y | PAD_BUTTON_START |
                         PAD_BUTTON_UP | PAD_BUTTON_DOWN | PAD_BUTTON_LEFT | PAD_BUTTON_RIGHT |
                         PAD_TRIGGER_L | PAD_TRIGGER_R | PAD_TRIGGER_Z;
    // An old file that never changed a button (or has no section) gets today's defaults (Baiji VR's).
    {
        Section empty;
        Section written; // every key written, as the old defaults
        written.text = {{"a", "accelerate"}, {"b", "brake"}, {"x", "item"}, {"y", "look_back"}, {"menu", "pause"},
                        {"left_bumper", "item"}, {"right_bumper", "drift"}, {"dpad_up", "dpad_up"},
                        {"dpad_down", "dpad_down"}, {"dpad_left", "dpad_left"}, {"dpad_right", "dpad_right"}};
        Section writtenWii;
        writtenWii.text = {{"a", "a"}, {"b", "c"}, {"x", "none"}, {"y", "none"}};
        Check(empty.Read(Mode::Gamepad) == frame::kGamepadDefaults && empty.Read(Mode::WiiRemote) == frame::kRemoteDefaults,
              "old defaults (no section) become the new defaults");
        Check(written.Read(Mode::Gamepad) == frame::kGamepadDefaults && writtenWii.Read(Mode::WiiRemote) == frame::kRemoteDefaults,
              "old defaults (written out) become the new defaults");
    }
    // Changed old files keep their bindings: a few saved layouts, converted, press the same (with Face
    // buttons By position, the default: the old file named the buttons as printed).
    {
        struct Case { std::map<std::string, std::string> pad, wii; old::Table oldPad; std::array<int, 11> oldWii; };
        old::Table swapped = old::kDefaults; swapped[3] = old::Pad::Drift; swapped[6] = old::Pad::None; // y = drift, right_bumper = none
        old::Table itemY = old::kDefaults; itemY[3] = old::Pad::Item; itemY[2] = old::Pad::None; itemY[5] = old::Pad::None;
        old::Table accelRB = old::kDefaults; accelRB[6] = old::Pad::Accelerate; accelRB[0] = old::Pad::None;
        const std::vector<Case> cases{
            {{{"y", "drift"}, {"right_bumper", "none"}}, {{"menu", "plus"}}, swapped, {1, 2, 0, 0, 6, 0, 0, 0, 0, 0, 0}},
            {{{"y", "item"}, {"x", "none"}, {"left_bumper", "none"}}, {{"x", "1"}, {"y", "2"}, {"a", "none"}},
             itemY, {0, 2, 3, 4, 0, 0, 0, 0, 0, 0, 0}},
            {{{"right_bumper", "accelerate"}, {"a", "none"}}, {{"menu", "none"}, {"dpad_up", "minus"}},
             accelRB, {1, 2, 0, 0, 0, 0, 0, 5, 0, 0, 0}},
        };
        for (const auto& c : cases) {
            Section pad, wii; pad.text = c.pad; wii.text = c.wii;
            const auto tp = pad.Read(Mode::Gamepad);
            const auto tw = wii.Read(Mode::WiiRemote);
            const bool menuDefault = !c.wii.count("menu");
            bool ok = true;
            for (const auto& in : Presses()) {
                ok = ok && SamePad(MapQuestInput(old::Map(in, {}, c.oldPad)), MapQuestInput(frame::Map(in, {}, {}, tp)));
                uint32_t want = old::Remote(in, c.oldWii);
                if (menuDefault && in.menu) want |= wii_remote::kButtonPlus;
                ok = ok && frame::RemoteButtons(in, tw) == want;
            }
            Check(ok, "an old file's bindings press the same after the conversion");
        }
        Section explicitNone; explicitNone.text = {{"menu", "none"}};
        Check(At(explicitNone.Read(Mode::WiiRemote), Target::Plus) == 0, "an old file's Menu = none is kept");
        Section otherPlus; otherPlus.text = {{"x", "plus"}};
        Check(At(otherPlus.Read(Mode::WiiRemote), Target::Plus) == S({Button::Y, Button::Menu}),
              "Menu joins Plus when the old file left Menu alone (X is in slot Y by position)");
    }
    // The new layout: target keys, and they win over old button keys.
    {
        Section s;
        s.lists = {{"gc_a", {"x"}}, {"gc_l", {"a", "left_trigger"}}, {"gc_z", {}}};
        s.text = {{"a", "drift"}};
        const auto t = s.Read(Mode::Gamepad);
        Check(At(t, Target::A) == S({Button::X}) && At(t, Target::L) == S({Button::A, Button::LeftTrigger}),
              "target keys are read");
        Check(At(t, Target::B) == S({Button::B}), "a missing target key is its default, less what keys name");
        Check(At(t, Target::R) == S({Button::RightTrigger}), "old button keys are ignored next to target keys");
        Check(frame::SourcesFromKeys({"right_trigger", "a", "bogus"}) == S({Button::A, Button::RightTrigger}), "unknown keys are dropped");
        Check(frame::SourcesToToml(S({Button::A, Button::RightTrigger})) == "[\"a\", \"right_trigger\"]" &&
              frame::SourcesToToml(0) == "[]", "sources are written as a list");
        Section twice; twice.lists = {{"gc_a", {"a"}}, {"gc_b", {"a", "b"}}};
        const auto tw = twice.Read(Mode::Gamepad);
        Check(At(tw, Target::A) == S({Button::A}) && At(tw, Target::B) == S({Button::A, Button::B}),
              "a source named twice stays in both targets");
        Check(At(tw, Target::X) == S({Button::X}), "a missing key still has its default");
        Section moved; moved.lists = {{"gc_a", {"right_bumper"}}};
        Check(At(moved.Read(Mode::Gamepad), Target::Z) == 0, "a missing key's default still gives way to a key");
        Check(frame::DescribeSources(S({Button::A, Button::RightTrigger})) == "Right trigger or A" &&
              frame::DescribeSources(0) == "None", "sources are described");
    }
    // Assign: Baiji VR's swaps (PadEdit::Press).
    {
        frame::Table t{};
        t[static_cast<size_t>(Target::A)] = S({Button::B});
        t[static_cast<size_t>(Target::B)] = S({Button::A});
        t[static_cast<size_t>(Target::L)] = S({Button::LeftTrigger});
        t[static_cast<size_t>(Target::X)] = S({Button::Y, Button::LeftBumper});
        auto changed = frame::Assign(t, Mode::Gamepad, Target::A, Button::A);
        Check(At(t, Target::A) == S({Button::A}) && At(t, Target::B) == S({Button::B}), "a target given another's only source swaps");
        Check(changed == std::vector<Target>{Target::B, Target::A}, "both changed, the chosen one last");
        Check(frame::Assign(t, Mode::Gamepad, Target::A, Button::A).empty(), "the same again changes nothing");
        frame::Assign(t, Mode::Gamepad, Target::L, Button::LeftBumper);
        Check(At(t, Target::L) == S({Button::LeftBumper}) && At(t, Target::X) == S({Button::Y, Button::LeftTrigger}),
              "one of two sources is exchanged");
        frame::Table d = frame::kRemoteDefaults;
        frame::Assign(d, Mode::WiiRemote, Target::Minus, Button::RightTrigger);
        Check(At(d, Target::Minus) == S({Button::RightTrigger}) && At(d, Target::B) == S({Button::B}),
              "a target with two sources loses the one taken (Minus had none to give)");
        Check(frame::Assign(d, Mode::Gamepad, Target::C, Button::A).empty(), "Nunchuk C is not on the GameCube controller");
        Check(frame::Assign(d, Mode::Gamepad, Target::Shake, Button::A).empty(), "Shake is not on the GameCube controller");
        frame::Table w = frame::kRemoteDefaults;
        frame::Assign(w, Mode::WiiRemote, Target::One, Button::Menu);
        Check(At(w, Target::One) == S({Button::Menu}) && At(w, Target::Plus) == S({Button::X}), "1 and Plus swap");
        frame::Assign(w, Mode::WiiRemote, Target::DpadUp, Button::DpadUp);
        frame::Inputs up; up.dpad[0] = true;
        Check(frame::RemoteButtons(up, w) == wii_remote::kButtonUp, "the Wii D-pad can be given the Frame's");
        // Every source presses at most one target after any number of assigns.
        frame::Table r = frame::kGamepadDefaults;
        uint32_t seed = 7;
        bool unique = true;
        for (int i = 0; i < 500; ++i) {
            seed = seed * 1103515245u + 12345u;
            const Target target = frame::kGamepadTargets[(seed >> 8) % frame::kGamepadTargets.size()];
            const auto source = static_cast<Button>((seed >> 16) % frame::kButtons);
            frame::Assign(r, Mode::Gamepad, target, source);
            frame::Sources seen = 0;
            for (Target tt : frame::kGamepadTargets) {
                unique = unique && !(seen & At(r, tt));
                seen |= At(r, tt);
            }
        }
        Check(unique, "a source presses one target");
    }
    // Share buttons: a press adds the source to the target, or takes it off, and the rest stay.
    {
        frame::Table t = frame::kRemoteDefaults;
        auto changed = frame::Share(t, Mode::WiiRemote, Target::DpadDown, Button::B);
        Check(changed == std::vector<Target>{Target::DpadDown}, "only the chosen target changes");
        Check(At(t, Target::DpadDown) == S({Button::B, Button::DpadDown}) &&
                  At(t, Target::B) == S({Button::B, Button::RightTrigger}),
              "slot B presses Wii B and D-pad down (issue #2)");
        // The Frame's A is slot B By position: brake and D-pad down together.
        frame::Inputs a; a.a = true;
        Check(frame::RemoteButtons(a, t) == (wii_remote::kButtonB | wii_remote::kButtonDown),
              "one Frame button presses both Wii buttons");
        frame::Share(t, Mode::WiiRemote, Target::DpadDown, Button::B);
        Check(At(t, Target::DpadDown) == S({Button::DpadDown}) && At(t, Target::B) == S({Button::B, Button::RightTrigger}),
              "the same press again takes it off that target only");
        Check(frame::Share(t, Mode::WiiRemote, Target::DpadDown, Button::DpadDown).empty() &&
                  At(t, Target::DpadDown) == S({Button::DpadDown}),
              "a target's last source is not taken off");
        frame::Table none = frame::kRemoteDefaults;
        frame::Share(none, Mode::WiiRemote, Target::Minus, Button::LeftBumper);
        Check(At(none, Target::Minus) == S({Button::LeftBumper}) && At(none, Target::C) == S({Button::LeftBumper}),
              "a target with none (Minus) can be given a shared one");
        // Gamepad mode: slot B on GameCube B and D-pad down brakes and pushes the tricks axis down.
        frame::Table g = frame::kGamepadDefaults;
        frame::Share(g, Mode::Gamepad, Target::DpadDown, Button::B);
        frame::Inputs ga; ga.a = true; // the Frame's A is slot B By position
        const auto gq = frame::Map(ga, {}, {}, g);
        Check(gq.brake && gq.tricks_y < -0.5f, "Gamepad: one Frame button brakes and presses D-pad down");
        Check(frame::Share(t, Mode::Gamepad, Target::C, Button::A).empty(), "Share: Nunchuk C is not on the GameCube controller");
        // Written and read back, a shared source stays shared.
        frame::Table w = frame::kRemoteDefaults;
        frame::Share(w, Mode::WiiRemote, Target::DpadDown, Button::B);
        Section file;
        for (Target tt : frame::kRemoteTargets) {
            std::vector<std::string> keys;
            for (size_t i = 0; i < frame::kButtons; ++i) {
                if (At(w, tt) & (1u << i)) keys.emplace_back(frame::kButtonKeys[i]);
            }
            file.lists[std::string(frame::TargetKey(Mode::WiiRemote, tt))] = keys;
        }
        Check(file.Read(Mode::WiiRemote) == w, "a shared table reads back as written");
        // Share off on a shared table: Assign takes the source from every target that has it.
        frame::Table o = w;
        frame::Assign(o, Mode::WiiRemote, Target::A, Button::B);
        Check(At(o, Target::A) == S({Button::B}) && !(At(o, Target::B) & S({Button::B})) &&
                  !(At(o, Target::DpadDown) & S({Button::B})),
              "Share off: the button leaves every target that shared it");
        Check(At(o, Target::B) == S({Button::A, Button::RightTrigger}) && At(o, Target::DpadDown) == S({Button::A, Button::DpadDown}),
              "Share off: each of them takes the edited target's old button, as Boto VR's PadEdit");
        // Edit: Share buttons picks Share, off picks Assign.
        frame::Edit e;
        e.Begin(Mode::WiiRemote, frame::kRemoteDefaults);
        e.Choose(Target::DpadDown);
        Check(e.Press(Button::B, true) == frame::Edit::Event::Changed &&
                  At(e.View().table, Target::DpadDown) == S({Button::B, Button::DpadDown}) &&
                  At(e.View().table, Target::B) == S({Button::B, Button::RightTrigger}),
              "Edit with Share buttons adds");
        e.Begin(Mode::WiiRemote, frame::kRemoteDefaults);
        e.Choose(Target::DpadDown);
        e.Press(Button::B);
        Check(At(e.View().table, Target::DpadDown) == S({Button::B}), "Edit without it swaps, as before");
    }
    // Rebinding in the game's terms (Face buttons by position: the Frame's X is slot Y, and so on).
    {
        frame::Table t = frame::kGamepadDefaults;
        frame::Assign(t, Mode::Gamepad, Target::L, Button::Y); // item on slot Y; GameCube Y gets the left trigger
        frame::Inputs x; x.x = true;
        Check(Has(MapQuestInput(frame::Map(x, {}, {}, t)), PAD_TRIGGER_L), "the Frame's X uses items after the rebind");
        frame::Inputs lt; lt.left_trigger = 1;
        Check(Has(MapQuestInput(frame::Map(lt, {}, {}, t)), PAD_BUTTON_Y), "the left trigger presses Y after the swap");
        frame::Assign(t, Mode::Gamepad, Target::Z, Button::Menu);
        frame::Inputs m; m.menu = true;
        const auto pz = MapQuestInput(frame::Map(m, {}, {}, t));
        Check(Has(pz, PAD_TRIGGER_Z) && !Has(pz, PAD_BUTTON_START), "Menu presses Z, Start gets the right bumper");
        frame::Assign(t, Mode::Gamepad, Target::B, Button::RightTrigger);
        frame::Inputs both; both.right_trigger = 1; both.b = true;
        const auto pb = MapQuestInput(frame::Map(both, {}, {}, t));
        Check(Has(pb, PAD_BUTTON_B) && !Has(pb, PAD_BUTTON_A) && !Has(pb, PAD_TRIGGER_R),
              "a trigger on B reverses, even with A held");
        frame::Table u = frame::kGamepadDefaults;
        frame::Assign(u, Mode::Gamepad, Target::B, Button::Y);
        frame::Inputs xb; xb.x = true; xb.b = true;
        const auto px = MapQuestInput(frame::Map(xb, {}, {}, u));
        Check(Has(px, PAD_BUTTON_B) && Has(px, PAD_BUTTON_A), "a button on B brakes without letting go of A");
        frame::Inputs rb; rb.right_trigger = 1; rb.b = true;
        const auto pr = MapQuestInput(frame::Map(rb, {}));
        Check(Has(pr, PAD_BUTTON_A) && Has(pr, PAD_TRIGGER_R) && !Has(pr, PAD_BUTTON_B),
              "the right trigger (R) and the Frame's B (A) drift while accelerating, no reverse");
        frame::Inputs rt; rt.right_trigger = 1;
        {
            // The game menus' pointer selects with the triggers themselves, not with what they press.
            GameMenuPointer pointer;
            QuestInput base{}; base.ui_pointer.valid = base.ui_left_pointer.valid = true;
            base.ui_pointer.forward = base.ui_left_pointer.forward = {0, 0, -1};
            pointer.Update(frame::Map(frame::Inputs{}, {}, base), true, 2, 1, 2);
            const bool right = pointer.Update(frame::Map(rt, {}, base), true, 2, 1, 2).down;
            pointer.Update(frame::Map(frame::Inputs{}, {}, base), true, 2, 1, 2);
            frame::Inputs bOnly; bOnly.b = true;
            const bool button = pointer.Update(frame::Map(bOnly, {}, base), true, 2, 1, 2).down;
            pointer.Update(frame::Map(frame::Inputs{}, {}, base), true, 2, 1, 2);
            const bool left = pointer.Update(frame::Map(lt, {}, base), true, 2, 1, 2).down;
            Check(right && left && !button, "the game menus' pointer selects with either trigger, not with the Frame's B");
        }
        Check(!frame::Map(rt, {}).confirm && frame::Map(x, {}, {}, u).brake == true, "triggers never confirm (they point in menus)");
        Check((MapQuestInput(frame::Map(frame::Inputs{}, {}, {}, t)).button & all) == 0, "nothing pressed, nothing sent");
    }
    // Face buttons: each Frame button presses, in each setting and mode, the game's button.
    {
        using frame::Face;
        struct Row { Button button; uint16_t pos, label; uint32_t wpos, wlabel; };
        using namespace wii_remote;
        const std::vector<Row> rows{
            {Button::A, PAD_BUTTON_B, PAD_BUTTON_A, kButtonB, kButtonA},
            {Button::B, PAD_BUTTON_A, PAD_BUTTON_B, kButtonA, kButtonB},
            {Button::X, PAD_BUTTON_Y, PAD_BUTTON_X, kButtonTwo, kButtonOne},
            {Button::Y, PAD_BUTTON_X, PAD_BUTTON_Y, kButtonOne, kButtonTwo},
            {Button::Menu, PAD_BUTTON_START, PAD_BUTTON_START, kButtonPlus, kButtonPlus},
            {Button::LeftBumper, 0, 0, kButtonC, kButtonC},
            {Button::RightBumper, PAD_TRIGGER_Z, PAD_TRIGGER_Z, 0, 0},
            {Button::DpadUp, PAD_BUTTON_UP, PAD_BUTTON_UP, kButtonUp, kButtonUp},
            {Button::DpadDown, PAD_BUTTON_DOWN, PAD_BUTTON_DOWN, kButtonDown, kButtonDown},
            {Button::DpadLeft, PAD_BUTTON_LEFT, PAD_BUTTON_LEFT, kButtonLeft, kButtonLeft},
            {Button::DpadRight, PAD_BUTTON_RIGHT, PAD_BUTTON_RIGHT, kButtonRight, kButtonRight},
            {Button::LeftTrigger, PAD_TRIGGER_L, PAD_TRIGGER_L, kButtonZ, kButtonZ},
            {Button::RightTrigger, PAD_TRIGGER_R, PAD_TRIGGER_R, kButtonB, kButtonB},
        };
        const auto press = [](Button b) { return Presses()[1 + static_cast<size_t>(b)]; };
        bool ok = true;
        for (const Row& r : rows) {
            for (const Face face : {Face::Position, Face::Label}) {
                const frame::Inputs in = press(r.button);
                const uint16_t pad = MapQuestInput(frame::Map(in, {}, {}, frame::kGamepadDefaults, face)).button & all;
                const uint32_t wii = frame::RemoteButtons(in, frame::kRemoteDefaults, face);
                const bool want_pos = face == Face::Position;
                if (pad != (want_pos ? r.pos : r.label) || wii != (want_pos ? r.wpos : r.wlabel)) {
                    ok = false;
                    std::cerr << "  face " << int(face) << " button " << int(r.button) << ": pad " << pad << " wii " << wii << '\n';
                }
                if (frame::ShakeHeld(in, frame::kRemoteDefaults, face) != (r.button == Button::RightBumper)) ok = false;
            }
        }
        Check(ok, "the default tables press Baiji VR's buttons, by position and by label");
        // The setting reads the table differently; it never changes it.
        frame::Table t = frame::kGamepadDefaults;
        const frame::Table before = t;
        frame::Inputs b; b.b = true;
        frame::Map(b, {}, {}, t, Face::Label);
        Check(t == before && frame::Physical(frame::Slots(S({Button::A, Button::Y, Button::Menu}), Face::Position), Face::Position) ==
                                 S({Button::A, Button::Y, Button::Menu}), "the swap is its own inverse and leaves the table");
        Check(frame::Physical(S({Button::A, Button::X, Button::RightTrigger}), Face::Position) ==
                  S({Button::B, Button::Y, Button::RightTrigger}) &&
              frame::Physical(S({Button::A, Button::X}), Face::Label) == S({Button::A, Button::X}),
              "slot A is the Frame's B by position, its A by label");
        Check(frame::DescribeSources(frame::Physical(frame::kRemoteDefaults[static_cast<size_t>(Target::B)], Face::Position)) ==
                  "Right trigger or A", "Wii B shows Baiji VR's Right trigger or A");
        // Shake: Dolphin's 6 Hz, cut to the remote's range.
        const auto s0 = frame::ShakeAcceleration(0.0), s1 = frame::ShakeAcceleration(1.0 / 24.0), s2 = frame::ShakeAcceleration(3.0 / 24.0);
        Check(std::abs(s0[0]) < 1e-4f && s1[1] > 3.3f && s2[2] < -3.3f && s1[0] <= 3.4f, "a button shake swings the remote");
        // Analog L and R follow the triggers; the click comes past half.
        frame::Inputs half; half.left_trigger = 0.3f; half.right_trigger = 0.4f;
        const auto ph = MapQuestInput(frame::Map(half, {}));
        Check(ph.triggerL == 77 && ph.triggerR == 102 && !Has(ph, PAD_TRIGGER_L) && !Has(ph, PAD_TRIGGER_R),
              "a light trigger moves analog L and R without the click");
        QuestPadFilter filter;
        Check(filter.Apply(ph, false).triggerL == 77, "the pad filter keeps a light trigger");
        filter.Apply(ph, true);
        Check(filter.Apply(ph, false).triggerL == 0, "a trigger held through F10 stays at rest until let go");
        filter.Apply(MapQuestInput(frame::Map(frame::Inputs{}, {})), false);
        Check(filter.Apply(ph, false).triggerR == 102, "and comes back once let go");
    }
    // The state machine (Baiji VR's EditControlsSwaps and EditControlsCancels).
    {
        // By label first: the Frame button is its own slot.
        constexpr frame::Face kLabel = frame::Face::Label;
        frame::Table t{};
        t[static_cast<size_t>(Target::A)] = S({Button::B});
        t[static_cast<size_t>(Target::B)] = S({Button::A});
        frame::Edit e;
        e.Begin(Mode::Gamepad, t);
        // The trigger that chose the chip is still down.
        e.Choose(Target::A);
        Check(e.IsListening() && frame::EditPrompt(e.View()) == "Press a button", "choosing a target listens");
        Check(e.Update(S({Button::RightTrigger}), 0.011f, false, kLabel) == frame::Edit::Event::None, "held at the start: no answer");
        Check(e.Update(0, 0.011f, false, kLabel) == frame::Edit::Event::None, "let go");
        Check(e.Update(S({Button::A}), 0.011f, false, kLabel) == frame::Edit::Event::Changed, "a press answers");
        Check(!e.IsListening() && At(e.View().table, Target::A) == S({Button::A}) && At(e.View().table, Target::B) == S({Button::B}),
              "and swaps");
        auto changes = e.TakeChanges();
        Check(changes.size() == 2 && e.TakeChanges().empty(), "the changes are taken once");
        e.Choose(Target::A);
        e.Update(0, 0.011f, false, kLabel);
        Check(e.Update(S({Button::A}), 0.011f, false, kLabel) == frame::Edit::Event::Cancelled && e.TakeChanges().empty(),
              "the same source again changes nothing");
        // Choosing it again, and a control of the other controller.
        e.Choose(Target::B); e.Choose(Target::B);
        Check(!e.IsListening(), "choosing it again stops");
        e.Choose(Target::One);
        Check(!e.IsListening(), "1 is not on the GameCube controller");
        // The trigger on Cancel.
        e.Choose(Target::A);
        e.Update(0, 0.011f, true, kLabel);
        Check(e.Update(S({Button::RightTrigger}), 0.011f, true, kLabel) == frame::Edit::Event::Cancelled, "the trigger on Cancel cancels");
        e.Choose(Target::A);
        e.Update(0, 0.011f, true, kLabel);
        Check(e.Update(S({Button::Y}), 0.011f, true, kLabel) == frame::Edit::Event::Changed, "another button on Cancel still answers");
        // Nobody presses anything.
        const auto before = e.View().table;
        e.Choose(Target::B);
        e.Update(0, 0.011f, false, kLabel);
        bool countdown = true;
        for (int i = 0; i < 59; ++i) {
            Check(e.Update(0, 0.1f, false, kLabel) == frame::Edit::Event::None, "it waits");
            if (i == 20) countdown = countdown && e.View().countdown == 0;
            if (i == 45) countdown = countdown && e.View().countdown == 2;
        }
        Check(countdown && frame::EditPrompt(e.View()) == "Press a button (1)", "the last three seconds count down");
        frame::Edit::Event event = frame::Edit::Event::None;
        for (int i = 0; i < 3 && event == frame::Edit::Event::None; ++i) event = e.Update(0, 0.1f, false, kLabel);
        Check(event == frame::Edit::Event::Cancelled && e.View().table == before, "it gives up after six seconds");
        Check(e.Cancel() == frame::Edit::Event::None, "Cancel when not listening does nothing");
        // Wii Remote + Nunchuk: Minus.
        frame::Edit w;
        w.Begin(Mode::WiiRemote, frame::kRemoteDefaults);
        w.Choose(Target::Minus);
        w.Update(0, 0.011f, false, kLabel);
        Check(w.Update(S({Button::DpadUp}), 0.011f, false, kLabel) == frame::Edit::Event::Changed &&
              At(w.View().table, Target::Minus) == S({Button::DpadUp}) && At(w.View().table, Target::DpadUp) == 0,
              "Minus takes the Frame's D-pad up (Wii up had it, and Minus had nothing to give)");
        w.Choose(Target::X);
        Check(!w.IsListening(), "GameCube X is not on the Wii Remote");
        // By position: the press goes in as the slot the button is in; A on Cancel still cancels.
        frame::Edit p;
        p.Begin(Mode::Gamepad, frame::kGamepadDefaults);
        p.Choose(Target::Y);
        p.Update(0, 0.011f, false);
        Check(p.Update(S({Button::Y}), 0.011f, false) == frame::Edit::Event::Changed &&
              At(p.View().table, Target::Y) == S({Button::X}) && At(p.View().table, Target::X) == S({Button::Y}),
              "by position the Frame's Y (slot X) on GameCube Y swaps X and Y");
        p.Choose(Target::Z);
        p.Update(0, 0.011f, true);
        Check(p.Update(S({Button::A}), 0.011f, true) == frame::Edit::Event::Cancelled, "the Frame's A on Cancel cancels by position too");
        frame::Edit s;
        s.Begin(Mode::WiiRemote, frame::kRemoteDefaults);
        s.Choose(Target::Shake);
        s.Update(0, 0.011f, false);
        Check(s.Update(S({Button::LeftBumper}), 0.011f, false) == frame::Edit::Event::Changed &&
              At(s.View().table, Target::Shake) == S({Button::LeftBumper}) && At(s.View().table, Target::C) == S({Button::RightBumper}),
              "Shake takes a button like any control");
    }
}

int main() {
    const uint16_t all = PAD_BUTTON_A | PAD_BUTTON_B | PAD_BUTTON_X | PAD_BUTTON_Y | PAD_BUTTON_START |
                         PAD_BUTTON_UP | PAD_BUTTON_DOWN | PAD_BUTTON_LEFT | PAD_BUTTON_RIGHT |
                         PAD_TRIGGER_L | PAD_TRIGGER_R | PAD_TRIGGER_Z;
    {
        frame::Inputs in;
        const auto p = Pad(in);
        Check(p.err == PAD_ERR_NONE && (p.button & all) == 0, "idle controllers press nothing");
    }
    // The defaults, Face buttons by position (Baiji VR's Steam Frame GameCube profile).
    { frame::Inputs in; in.b = true; auto p = Pad(in);
      Check(Has(p, PAD_BUTTON_A) && p.analogA == 255, "the Frame's B accelerates (GC A)"); }
    { frame::Inputs in; in.a = true; auto p = Pad(in); Check(Has(p, PAD_BUTTON_B) && !Has(p, PAD_BUTTON_A), "A brakes / backs (GC B)"); }
    { frame::Inputs in; in.right_trigger = 1; auto p = Pad(in);
      Check(Has(p, PAD_TRIGGER_R) && p.triggerR == 255 && !Has(p, PAD_BUTTON_A), "right trigger drifts (GC R)"); }
    { frame::Inputs in; in.right_trigger = 0.3f; auto p = Pad(in);
      Check(!Has(p, PAD_TRIGGER_R) && p.triggerR == 77, "light right trigger: analog R only"); }
    { frame::Inputs in; in.left_trigger = 1; auto p = Pad(in);
      Check(Has(p, PAD_TRIGGER_L) && p.triggerL == 255 && !Has(p, PAD_BUTTON_B), "left trigger uses item (GC L)"); }
    { frame::Inputs in; in.y = true; Check(Has(Pad(in), PAD_BUTTON_X), "Y looks back (GC X)"); }
    { frame::Inputs in; in.x = true; Check(Has(Pad(in), PAD_BUTTON_Y), "X is GC Y"); }
    { frame::Inputs in; in.right_bumper = true; Check(Has(Pad(in), PAD_TRIGGER_Z), "right bumper is GC Z"); }
    { frame::Inputs in; in.left_bumper = true; Check((Pad(in).button & all) == 0, "left bumper presses nothing"); }
    { frame::Inputs in; in.left_squeeze = 1; Check(Has(Pad(in), PAD_TRIGGER_R), "left grip drifts"); }
    { frame::Inputs in; in.right_squeeze = 1; Check(Has(Pad(in), PAD_TRIGGER_R), "right grip drifts"); }
    { frame::Inputs in; in.right_squeeze = 1; in.left_squeeze = 1; frame::Context c; c.grips_hold_wheel = true;
      Check(!Has(Pad(in, c), PAD_TRIGGER_R), "grips hold the wheel in the cockpit, no drift");
      in.right_trigger = 1; Check(Has(Pad(in, c), PAD_TRIGGER_R), "right trigger drifts in the cockpit too"); }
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
    EditControlsTests();
    std::cerr << (failures ? "frame_controls_tests FAILED\n" : "frame_controls_tests ok\n");
    return failures ? 1 : 0;
}
