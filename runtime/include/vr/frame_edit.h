// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Edit controls' state machine: the game controller's control that waits for a press, and what a
// press does. Ported from Baiji VR's PadEdit (Source/Core/VideoCommon/VR/FrameUI/PadEdit.*, branch
// steam-frame, a6cc048991), itself after Azahar VR's remap.*: the game's control is the target, the
// Steam Frame button the source, and giving a target a source another target had swaps the two
// (frame::Assign). With Share buttons on ([vr] share_buttons) a press adds the source to the target,
// or takes it off, and leaves the other targets alone (frame::Share). Buttons only: the sticks keep their jobs here. No OpenXR, no config, no drawing
// (unit tested in frame_controls_tests.cpp).

#include "vr/frame_bindings.h"

#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace mkw::vr::frame {

// What the menu shows of it.
struct EditView {
    Table table{};
    Target listening = Target::Count; // Count: none
    int countdown = 0;                // 3, 2, 1 before it stops listening
    bool operator==(const EditView&) const = default;
};

// What to do while a control waits: "Press a button", with the countdown: "Press a button (3)".
inline std::string EditPrompt(const EditView& view) {
    if (view.listening == Target::Count) return {};
    std::string text = "Press a button";
    if (view.countdown > 0) text += " (" + std::to_string(view.countdown) + ")";
    return text;
}

class Edit {
public:
    // It listens this long, the last three seconds of it with a countdown.
    static constexpr float kQuietSeconds = 3.0f;
    static constexpr float kListenSeconds = 6.0f;

    enum class Event {
        None,
        Changed,   // TakeChanges() has them
        Cancelled, // everything is as it was
    };

    void Begin(Mode mode, const Table& table) {
        mode_ = mode;
        view_ = {};
        view_.table = table;
        changes_.clear();
        Stop(Event::None);
    }
    // It listens, or stops listening when it did already.
    void Choose(Target target) {
        const Target before = view_.listening;
        Stop(Event::None);
        if (target == before || !HasTarget(mode_, target)) return;
        view_.listening = target;
    }
    Event Cancel() {
        return IsListening() ? Stop(Event::Cancelled) : Event::None;
    }
    // One frame: `held` the Frame buttons down now (frame::PressedMask, as printed), `on_cancel` the
    // pointer is on Cancel (a trigger or A there cancels instead of answering). The button pressed
    // goes into the table as the face slot it is in under `face` (Face buttons); `share` is Share
    // buttons.
    Event Update(Sources held, float seconds, bool on_cancel, Face face = Face::Position, bool share = false) {
        if (!IsListening()) return Event::None;
        if (!std::exchange(started_, true)) {
            held_ = held; // down when it started: not an answer
            return Event::None;
        }
        const Sources pressed = static_cast<Sources>(held & ~held_);
        held_ = held;
        if (on_cancel && (pressed & (kTriggers | Bit(Button::A)))) return Cancel();
        for (size_t i = 0; i < kButtons; ++i) {
            if (pressed & (1u << i)) return Press(SlotOf(static_cast<Button>(i), face), share);
        }
        seconds_ += seconds;
        if (seconds_ >= kListenSeconds) return Cancel();
        view_.countdown = seconds_ >= kQuietSeconds ? static_cast<int>(std::ceil(kListenSeconds - seconds_)) : 0;
        return Event::None;
    }
    // `source` as the table has it (a face slot for A, B, X and Y); `share` is Share buttons.
    Event Press(Button source, bool share = false) {
        if (!IsListening()) return Event::None;
        std::vector<Target> changed = share ? Share(view_.table, mode_, view_.listening, source)
                                            : Assign(view_.table, mode_, view_.listening, source);
        if (changed.empty()) return Stop(Event::Cancelled);
        changes_.insert(changes_.end(), changed.begin(), changed.end());
        return Stop(Event::Changed);
    }

    bool IsListening() const { return view_.listening != Target::Count; }
    Mode GetMode() const { return mode_; }
    const EditView& View() const { return view_; }
    std::vector<Target> TakeChanges() { return std::exchange(changes_, {}); }

private:
    Event Stop(Event event) {
        view_.listening = Target::Count;
        view_.countdown = 0;
        seconds_ = 0.0f;
        started_ = false;
        held_ = 0;
        return event;
    }

    Mode mode_ = Mode::Gamepad;
    EditView view_;
    float seconds_ = 0.0f;
    bool started_ = false;
    Sources held_ = 0;
    std::vector<Target> changes_;
};

} // namespace mkw::vr::frame
