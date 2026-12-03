// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "vr/openxr_wii_remote.h"
#include "vr/onboarding.h"
#include "vr/quest_input.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace mkw::vr {

// The settings panel shown inside the headset: the F10 settings, drawn by the
// settings overlay with an ImGui context of its own and laid over the eyes by
// Aurora (aurora_imgui_set_stereo_overlay). It sits on the virtual screen, the
// menu quad or the race's 2D screen (on the Frame: its own quad layer in front
// of the player, see UpdatePanelPose), and is operated with the tracked
// controllers, which are withheld from the game while it is open.
//
// The XR pacing thread owns the controllers: it opens and closes the panel from
// the controllers' panel button, aims the pointer and publishes it here. The
// game thread draws the panel, may close it (its Close button) or open it (the
// F10 bar), and reads the pointer once per presented frame. Nothing in this
// header depends on OpenXR, so the settings overlay compiles the same in builds
// without it.

// The panel's canvas in ImGui pixels, drawn at twice the desktop menu's scale.
inline constexpr float kSettingsPanelWidthPixels = 1440.0f;
inline constexpr float kSettingsPanelHeightPixels = 1080.0f;
inline constexpr float kSettingsPanelUiScale = 2.0f;
// Its width as a fraction of the virtual screen's.
inline constexpr float kSettingsPanelWidthFraction = 0.75f;

struct OpenXRSettingsPanelPointer {
    bool valid = false;
    float x = 0.0f; // canvas pixels, +x right
    float y = 0.0f; // canvas pixels, +y down
    bool select = false;
    float wheel = 0.0f; // ImGui wheel steps since the last read, +up
    uint32_t hand = 1; // controller owning this pointer/select event
    int nudge = 0; // thumbstick left/right steps since the last read, +right (a slider or segmented button)
};

// Either thread.
void OpenXRSetSettingsPanelOpen(bool open) noexcept;
bool OpenXRSettingsPanelOpen() noexcept;
// XR thread: this frame's pointer, and wheel steps to add to what is pending.
void OpenXRPublishSettingsPanelPointer(bool valid, float x, float y, bool select, float wheel,
                                      uint32_t hand = 1, int nudge = 0) noexcept;
// Game thread: the latest pointer, taking the wheel steps accumulated since the last call.
OpenXRSettingsPanelPointer OpenXRTakeSettingsPanelPointer() noexcept;
// Read without consuming scroll events (used to distinguish UI clicks from
// calibration trigger presses in the hand workshop).
OpenXRSettingsPanelPointer OpenXRReadSettingsPanelPointer() noexcept;

struct OpenXRUiSnapshot {
    bool active=false;
    std::array<UiHandPose,2> hands{}, aims{};
    std::array<wii_remote::HandInputs,2> buttons{};
};
// Steam Frame controllers: whether their layout is active, and the buttons held (a bit per
// frame::Button), published every input frame, also while the panel has the controllers.
struct OpenXRFrameButtons { bool layout=false; uint32_t held=0; };
void OpenXRPublishFrameButtons(bool layout, uint32_t held) noexcept;
OpenXRFrameButtons OpenXRReadFrameButtons() noexcept;
void OpenXRPublishPortControls(const QuestInput& input) noexcept;
QuestInput OpenXRReadPortControls() noexcept;
struct PhysicalOptionsButtons { bool valid=false, x=false, y=false; };
void OpenXRPublishPhysicalOptionsButtons(PhysicalOptionsButtons buttons) noexcept;
PhysicalOptionsButtons OpenXRReadPhysicalOptionsButtons() noexcept;
void OpenXRPublishUiSnapshot(const OpenXRUiSnapshot& snapshot) noexcept;
OpenXRUiSnapshot OpenXRReadUiSnapshot() noexcept;
void OpenXRSetIntroductionActive(bool active) noexcept;
bool OpenXRIntroductionActive() noexcept;
void OpenXRRequestTutorialPause() noexcept;
bool OpenXRTakeTutorialPause(bool remote) noexcept;

namespace settings_panel {

using wii_remote::HandInputs;

// Thumbstick deflection below this does not scroll.
inline constexpr float kScrollDeadzone = 0.25f;
// Wheel steps per second at full deflection. ImGui scrolls about five lines a step.
inline constexpr float kScrollStepsPerSecond = 8.0f;
// Thumbstick left/right on a slider or segmented button.
inline constexpr float kNudgeThreshold = 0.6f;
inline constexpr float kNudgeDelaySeconds = 0.4f;
inline constexpr float kNudgeRepeatSeconds = 0.12f;

// The panel's half extents, in metres, on a virtual screen `screen_width` metres across.
inline std::array<float, 2> HalfExtents(float screen_width) noexcept {
    const float half_width = 0.5f * screen_width * kSettingsPanelWidthFraction;
    return {half_width, half_width * kSettingsPanelHeightPixels / kSettingsPanelWidthPixels};
}

// A hit on the panel (-1..1 across it, +v up) in canvas pixels.
inline std::array<float, 2> CanvasPoint(const wii_remote::ScreenHit& hit) noexcept {
    return {0.5f * (hit.u + 1.0f) * kSettingsPanelWidthPixels, 0.5f * (1.0f - hit.v) * kSettingsPanelHeightPixels};
}

// Which controller points at the panel this frame, and where (canvas pixels); hand -1: neither.
struct PanelAim {
    int hand = -1;
    std::array<float, 2> point{};
};

// The hand whose trigger was pulled last (`trigger_hand`) points while its ray is on the panel; when it is
// not, the other hand does if its ray is. In a race the left trigger brakes, so the last pull is often the
// left hand while the right one aims at the panel; the pointer must not stay with a ray on the floor.
// `held_hand` (>= 0 while a selection is held) keeps the hand that started it, even off the panel's edge, so
// a slider drag never jumps to the other ray. With neither ray on the panel, the trigger hand's ray still
// reports where it meets the panel's plane (off the panel: nothing there to hover).
inline PanelAim AimAtPanel(const wii_remote::Screen& panel, const std::array<bool, 2>& aim_valid,
                           const std::array<wii_remote::Pose, 2>& aims, uint32_t trigger_hand,
                           int held_hand = -1) noexcept {
    std::array<wii_remote::ScreenHit, 2> hits{};
    std::array<bool, 2> on{};
    for (int hand = 0; hand < 2; ++hand) {
        if (!aim_valid[hand]) continue;
        hits[hand] = wii_remote::RaycastScreen(aims[hand], panel);
        on[hand] = hits[hand].valid && std::fabs(hits[hand].u) <= 1.0f && std::fabs(hits[hand].v) <= 1.0f;
    }
    const int preferred = trigger_hand < 2 ? static_cast<int>(trigger_hand) : 1;
    int hand = -1;
    if (held_hand >= 0 && held_hand < 2 && hits[held_hand].valid) {
        hand = held_hand;
    } else if (on[preferred]) {
        hand = preferred;
    } else if (on[1 - preferred]) {
        hand = 1 - preferred;
    } else if (hits[preferred].valid) {
        hand = preferred;
    }
    PanelAim aim;
    if (hand >= 0) {
        aim.hand = hand;
        aim.point = CanvasPoint(hits[hand]);
    }
    return aim;
}

// What the controllers do this frame.
struct Frame {
    bool open = false;     // the panel is showing
    bool withheld = false; // the game must not see the controllers
    uint32_t pointing_hand = 1;
    bool select = false;
    float wheel = 0.0f;
    int nudge = 0; // thumbstick left/right: one step on the push, then repeats while held
};

// Left X+Y (Index A+B, or the profile's equivalents) opens/closes options.
// Neither a single item/trick button nor SteamVR's system button opens it.
inline bool ToggleHeld(const std::array<HandInputs, 2>& hands, OpenXRControllerMode mode) noexcept {
    (void)mode;
    return hands[0].primary && hands[0].secondary;
}

// The controller side of the panel, one Update per XR frame:
//
// - The panel button (ToggleHeld) opens or closes it. Nothing else opens it
//   from the controllers: every other button already means something to the
//   game.
// - While it is open, the left menu button also closes it, both triggers and
//   the A / X buttons select, the thumbsticks scroll, and the hand whose trigger
//   was pulled last is the one pointing.
// - The game gets the controllers back only once everything is released, so the
//   press that closed the panel never lands in the game as well.
class Controls {
public:
    // `open` is the shared flag: the panel button flips it, and the game thread
    // may have changed it since the last frame. `dt_seconds` is the time since
    // the previous frame; `mode` is how the game sees the controllers.
    Frame Update(const std::array<HandInputs, 2>& hands, bool& open, float dt_seconds,
                 OpenXRControllerMode mode, bool introduction = false) noexcept {
        // Some SteamVR bindings deliver the two face-button edges in separate
        // samples. Recognize a near-simultaneous pair, not only an exact frame
        // containing both booleans. A single button still belongs to the game.
        const float elapsed=std::clamp(dt_seconds,0.0f,0.25f);
        if(m_toggle_held) {
            const bool released=!hands[0].primary && !hands[0].secondary;
            m_toggle_release_seconds=released ? m_toggle_release_seconds+elapsed : 0.f;
            // Native SteamVR and OpenXR can briefly disagree about held buttons.
            // Rearm only after a stable release, not a single empty sample.
            if(m_toggle_release_seconds>=.18f) {
                m_toggle_held=false;
                m_toggle_release_seconds=0;
                m_primary_recent=m_secondary_recent=0;
            }
        }
        m_primary_recent=hands[0].primary ? 0.12f : std::max(0.f,m_primary_recent-elapsed);
        m_secondary_recent=hands[0].secondary ? 0.12f : std::max(0.f,m_secondary_recent-elapsed);
        const bool toggle = ToggleHeld(hands, mode) || (m_primary_recent>0 && m_secondary_recent>0);
        if (toggle && !m_toggle_held && !introduction) {
            open = !open;
        }
        if(toggle) m_toggle_held=true;

        if (open && hands[0].menu && !m_menu_held && m_was_open && !introduction) {
            open = false;
        }
        m_menu_held = hands[0].menu;

        for (uint32_t hand = 0; hand < 2; ++hand) {
            const bool pulled = hands[hand].trigger > wii_remote::kPressThreshold;
            if (pulled && !m_trigger_held[hand]) {
                m_pointing_hand = hand;
            }
            m_trigger_held[hand] = pulled;
        }

        if (open != m_was_open) {
            // Whatever is held across the change belongs to that change.
            m_release_pending = true;
        }
        if (m_release_pending && !AnyHeld(hands)) {
            m_release_pending = false;
        }
        m_was_open = open;

        Frame frame{};
        frame.open = open;
        frame.withheld = open || m_release_pending;
        frame.pointing_hand = m_pointing_hand;
        if (!open) {
            m_nudge_direction = 0;
            return frame;
        }
        // Opening held nothing that selects, but a trigger still down from the
        // game must not click the first thing under the pointer.
        frame.select = !m_release_pending && (m_trigger_held[0] || m_trigger_held[1] || hands[0].primary ||
                                              hands[1].primary);
        const float stick = std::fabs(hands[1].stick_y) >= std::fabs(hands[0].stick_y) ? hands[1].stick_y
                                                                                       : hands[0].stick_y;
        const float stick_x = std::fabs(hands[1].stick_x) >= std::fabs(hands[0].stick_x) ? hands[1].stick_x
                                                                                         : hands[0].stick_x;
        // Left/right steps the slider or segmented button under the pointer: a step on the push,
        // then one every kNudgeRepeatSeconds after kNudgeDelaySeconds. The larger axis wins.
        const int direction = std::fabs(stick_x) > kNudgeThreshold && std::fabs(stick_x) > std::fabs(stick)
                                  ? (stick_x > 0.0f ? 1 : -1)
                                  : 0;
        if (direction != m_nudge_direction) {
            m_nudge_direction = direction;
            m_nudge_seconds = 0.0f;
            frame.nudge = direction;
        } else if (direction != 0) {
            m_nudge_seconds += elapsed;
            if (m_nudge_seconds >= kNudgeDelaySeconds) {
                m_nudge_seconds -= kNudgeRepeatSeconds;
                frame.nudge = direction;
            }
        }
        if (direction != 0) {
            return frame;
        }
        if (std::fabs(stick) > kScrollDeadzone) {
            const float magnitude = (std::fabs(stick) - kScrollDeadzone) / (1.0f - kScrollDeadzone);
            frame.wheel = std::copysign(magnitude, stick) * kScrollStepsPerSecond * std::clamp(dt_seconds, 0.0f, 0.1f);
        }
        return frame;
    }

    void Reset() noexcept { *this = Controls{}; }

    static bool AnyHeld(const std::array<HandInputs, 2>& hands) noexcept {
        for (const HandInputs& hand : hands) {
            if (hand.primary || hand.secondary || hand.menu || hand.thumbstick_click ||
                hand.trigger > wii_remote::kPressThreshold || hand.squeeze > wii_remote::kPressThreshold) {
                return true;
            }
        }
        return false;
    }

private:
    float m_primary_recent=0, m_secondary_recent=0;
    float m_toggle_release_seconds=0;
    bool m_toggle_held = false;
    bool m_menu_held = false;
    std::array<bool, 2> m_trigger_held{};
    bool m_was_open = false;
    bool m_release_pending = false;
    uint32_t m_pointing_hand = 1;
    int m_nudge_direction = 0;
    float m_nudge_seconds = 0.0f;
};

} // namespace settings_panel

} // namespace mkw::vr
