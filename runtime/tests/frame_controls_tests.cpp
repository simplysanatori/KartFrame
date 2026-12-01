// SPDX-License-Identifier: GPL-3.0-or-later
#include "vr/frame_controls.h"
#include "vr/frame_edit.h"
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
    // The defaults are the old layout: the same pad for every press, the same Wii Remote buttons.
    {
        int same = 0, total = 0;
        for (const auto& in : Presses()) {
            for (const bool pulse : {false, true}) {
                frame::Context c; c.view_back_pulse = pulse;
                const auto want = MapQuestInput(old::Map(in, c, old::kDefaults));
                const auto got = MapQuestInput(frame::Map(in, c, {}, frame::kGamepadDefaults));
                ++total; same += SamePad(want, got);
            }
            const std::array<int, 11> oldRemote{1, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0};
            uint32_t want = old::Remote(in, oldRemote);
            if (in.menu) want |= wii_remote::kButtonPlus; // (a): Menu is Plus now
            ++total; same += frame::RemoteButtons(in, frame::kRemoteDefaults) == want;
        }
        Check(same == total, "the default tables press what the old layout did");
    }
    // Old files keep their bindings: a few saved layouts, converted, press the same.
    {
        struct Case { std::map<std::string, std::string> pad, wii; old::Table oldPad; std::array<int, 11> oldWii; };
        old::Table swapped = old::kDefaults; swapped[3] = old::Pad::Drift; swapped[6] = old::Pad::None; // y = drift, right_bumper = none
        old::Table itemY = old::kDefaults; itemY[3] = old::Pad::Item; itemY[2] = old::Pad::None; itemY[5] = old::Pad::None;
        old::Table accelRB = old::kDefaults; accelRB[6] = old::Pad::Accelerate; accelRB[0] = old::Pad::None;
        const std::vector<Case> cases{
            {{}, {}, old::kDefaults, {1, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0}},
            {{{"y", "drift"}, {"right_bumper", "none"}}, {{"menu", "plus"}}, swapped, {1, 2, 0, 0, 6, 0, 0, 0, 0, 0, 0}},
            {{{"y", "item"}, {"x", "none"}, {"left_bumper", "none"}}, {{"x", "1"}, {"y", "2"}, {"a", "none"}},
             itemY, {0, 2, 3, 4, 0, 0, 0, 0, 0, 0, 0}},
            {{{"right_bumper", "accelerate"}, {"a", "none"}}, {{"menu", "none"}, {"dpad_up", "minus"}},
             accelRB, {1, 2, 0, 0, 0, 0, 0, 5, 0, 0, 0}},
            // Every key written, as defaults: the same as an empty file (Menu is given explicitly here).
            {{{"a", "accelerate"}, {"b", "brake"}, {"x", "item"}, {"y", "look_back"}, {"menu", "pause"},
              {"left_bumper", "item"}, {"right_bumper", "drift"}, {"dpad_up", "dpad_up"}, {"dpad_down", "dpad_down"},
              {"dpad_left", "dpad_left"}, {"dpad_right", "dpad_right"}},
             {{"a", "a"}, {"b", "c"}, {"x", "none"}, {"y", "none"}, {"menu", "none"}},
             old::kDefaults, {1, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0}},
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
        Section empty;
        Check(empty.Read(Mode::Gamepad) == frame::kGamepadDefaults && empty.Read(Mode::WiiRemote) == frame::kRemoteDefaults,
              "an empty section is the defaults");
        Section explicitNone; explicitNone.text = {{"menu", "none"}};
        Check(At(explicitNone.Read(Mode::WiiRemote), Target::Plus) == 0, "an old file's Menu = none is kept");
        Section otherPlus; otherPlus.text = {{"x", "plus"}};
        Check(At(otherPlus.Read(Mode::WiiRemote), Target::Plus) == S({Button::X, Button::Menu}),
              "Menu joins Plus when the old file left Menu alone");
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
        Check(At(t, Target::R) == S({Button::RightBumper}), "old button keys are ignored next to target keys");
        Check(frame::SourcesFromKeys({"right_trigger", "a", "bogus"}) == S({Button::A, Button::RightTrigger}), "unknown keys are dropped");
        Check(frame::SourcesToToml(S({Button::A, Button::RightTrigger})) == "[\"a\", \"right_trigger\"]" &&
              frame::SourcesToToml(0) == "[]", "sources are written as a list");
        Section twice; twice.lists = {{"gc_a", {"a"}}, {"gc_b", {"a", "b"}}};
        Check(At(twice.Read(Mode::Gamepad), Target::B) == S({Button::B}), "a source named twice stays with the first target");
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
        frame::Table d = frame::kGamepadDefaults;
        frame::Assign(d, Mode::Gamepad, Target::B, Button::A);
        Check(At(d, Target::B) == S({Button::A}) && At(d, Target::A) == S({Button::RightTrigger}),
              "a target with two sources loses the one taken");
        Check(frame::Assign(d, Mode::Gamepad, Target::C, Button::A).empty(), "Nunchuk C is not on the GameCube controller");
        frame::Table w = frame::kRemoteDefaults;
        frame::Assign(w, Mode::WiiRemote, Target::One, Button::Menu);
        Check(At(w, Target::One) == S({Button::Menu}) && At(w, Target::Plus) == 0, "Plus gives Menu to 1 (it had nothing to swap)");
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
    // Rebinding in the game's terms.
    {
        frame::Table t = frame::kGamepadDefaults;
        frame::Assign(t, Mode::Gamepad, Target::L, Button::Y); // item on Y; look back gets X and the left bumper
        frame::Inputs y; y.y = true;
        Check(Has(MapQuestInput(frame::Map(y, {}, {}, t)), PAD_TRIGGER_L), "Y uses items after the rebind");
        frame::Inputs x; x.x = true;
        Check(Has(MapQuestInput(frame::Map(x, {}, {}, t)), PAD_BUTTON_X), "X looks back after the swap");
        frame::Assign(t, Mode::Gamepad, Target::Z, Button::Menu);
        frame::Inputs m; m.menu = true;
        const auto pz = MapQuestInput(frame::Map(m, {}, {}, t));
        Check(Has(pz, PAD_TRIGGER_Z) && !Has(pz, PAD_BUTTON_START), "Menu presses Z, Start has none");
        frame::Assign(t, Mode::Gamepad, Target::B, Button::RightTrigger);
        frame::Inputs both; both.right_trigger = 1; both.a = true;
        const auto pb = MapQuestInput(frame::Map(both, {}, {}, t));
        Check(Has(pb, PAD_BUTTON_B) && !Has(pb, PAD_BUTTON_A), "a trigger on B reverses, even with A held");
        frame::Table u = frame::kGamepadDefaults;
        frame::Assign(u, Mode::Gamepad, Target::B, Button::Y);
        frame::Inputs yb; yb.y = true; yb.right_trigger = 1;
        const auto py = MapQuestInput(frame::Map(yb, {}, {}, u));
        Check(Has(py, PAD_BUTTON_B) && Has(py, PAD_BUTTON_A), "a button on B brakes without letting go of A");
        frame::Inputs rt; rt.right_trigger = 1;
        Check(!frame::Map(rt, {}).confirm && frame::Map(y, {}, {}, u).brake == true, "triggers never confirm (they point in menus)");
        Check((MapQuestInput(frame::Map(frame::Inputs{}, {}, {}, t)).button & all) == 0, "nothing pressed, nothing sent");
    }
    // The state machine (Baiji VR's EditControlsSwaps and EditControlsCancels).
    {
        frame::Table t{};
        t[static_cast<size_t>(Target::A)] = S({Button::B});
        t[static_cast<size_t>(Target::B)] = S({Button::A});
        frame::Edit e;
        e.Begin(Mode::Gamepad, t);
        // The trigger that chose the chip is still down.
        e.Choose(Target::A);
        Check(e.IsListening() && frame::EditPrompt(e.View()) == "Press a button", "choosing a target listens");
        Check(e.Update(S({Button::RightTrigger}), 0.011f, false) == frame::Edit::Event::None, "held at the start: no answer");
        Check(e.Update(0, 0.011f, false) == frame::Edit::Event::None, "let go");
        Check(e.Update(S({Button::A}), 0.011f, false) == frame::Edit::Event::Changed, "a press answers");
        Check(!e.IsListening() && At(e.View().table, Target::A) == S({Button::A}) && At(e.View().table, Target::B) == S({Button::B}),
              "and swaps");
        auto changes = e.TakeChanges();
        Check(changes.size() == 2 && e.TakeChanges().empty(), "the changes are taken once");
        e.Choose(Target::A);
        e.Update(0, 0.011f, false);
        Check(e.Update(S({Button::A}), 0.011f, false) == frame::Edit::Event::Cancelled && e.TakeChanges().empty(),
              "the same source again changes nothing");
        // Choosing it again, and a control of the other controller.
        e.Choose(Target::B); e.Choose(Target::B);
        Check(!e.IsListening(), "choosing it again stops");
        e.Choose(Target::One);
        Check(!e.IsListening(), "1 is not on the GameCube controller");
        // The trigger on Cancel.
        e.Choose(Target::A);
        e.Update(0, 0.011f, true);
        Check(e.Update(S({Button::RightTrigger}), 0.011f, true) == frame::Edit::Event::Cancelled, "the trigger on Cancel cancels");
        e.Choose(Target::A);
        e.Update(0, 0.011f, true);
        Check(e.Update(S({Button::Y}), 0.011f, true) == frame::Edit::Event::Changed, "another button on Cancel still answers");
        // Nobody presses anything.
        const auto before = e.View().table;
        e.Choose(Target::B);
        e.Update(0, 0.011f, false);
        bool countdown = true;
        for (int i = 0; i < 59; ++i) {
            Check(e.Update(0, 0.1f, false) == frame::Edit::Event::None, "it waits");
            if (i == 20) countdown = countdown && e.View().countdown == 0;
            if (i == 45) countdown = countdown && e.View().countdown == 2;
        }
        Check(countdown && frame::EditPrompt(e.View()) == "Press a button (1)", "the last three seconds count down");
        frame::Edit::Event event = frame::Edit::Event::None;
        for (int i = 0; i < 3 && event == frame::Edit::Event::None; ++i) event = e.Update(0, 0.1f, false);
        Check(event == frame::Edit::Event::Cancelled && e.View().table == before, "it gives up after six seconds");
        Check(e.Cancel() == frame::Edit::Event::None, "Cancel when not listening does nothing");
        // Wii Remote + Nunchuk: its D-pad and Plus.
        frame::Edit w;
        w.Begin(Mode::WiiRemote, frame::kRemoteDefaults);
        w.Choose(Target::DpadUp);
        w.Update(0, 0.011f, false);
        Check(w.Update(S({Button::DpadUp}), 0.011f, false) == frame::Edit::Event::Changed &&
              At(w.View().table, Target::DpadUp) == S({Button::DpadUp}), "the Wii D-pad takes the Frame's");
        w.Choose(Target::X);
        Check(!w.IsListening(), "GameCube X is not on the Wii Remote");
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
    EditControlsTests();
    std::cerr << (failures ? "frame_controls_tests FAILED\n" : "frame_controls_tests ok\n");
    return failures ? 1 : 0;
}
