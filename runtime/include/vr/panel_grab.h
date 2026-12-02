#pragma once
// The VR settings panel on its own layer: where it opens, and moving it with a grip, as Azahar VR's panel.
// No OpenXR calls here (tests/vr_panel_grab_tests.cpp). Poses are in the application space, quaternions
// x, y, z, w; the panel faces +z (towards me), its centre at `position`.
#include <algorithm>
#include <array>
#include <cmath>

#include "vr/menu_anchor.h"
#include "vr/onboarding.h"

namespace mkw::vr::panel_grab {

using Vec3 = std::array<float, 3>;
using Quat = std::array<float, 4>;

struct Pose {
    Quat orientation{0, 0, 0, 1};
    Vec3 position{};
};

// Where the panel opens: level, at eye height, straight ahead of the head's heading (its pitch and roll
// left out), 1.2 m away but at least 0.2 m nearer than the game's screen and never nearer than 0.6 m,
// 0.8 m wide per metre of distance. The same in the menus and in a race.
inline constexpr float kDistanceMeters = 1.2f;
inline constexpr float kNearestMeters = 0.6f;
inline constexpr float kWidthPerMeter = 0.8f;
inline float OpenDistance(float screen_distance) noexcept {
    return std::clamp(std::min(kDistanceMeters, screen_distance - 0.2f), kNearestMeters, kDistanceMeters);
}
inline Pose OpenPose(const Quat& head, const Vec3& eyes_center, float distance) noexcept {
    const UprightMenuPose upright = UprightMenuAhead(head, eyes_center, distance);
    return {upright.orientation, upright.position};
}

inline Vec3 Rotate(const Quat& q, const Vec3& v) noexcept {
    return RotateUiVector(q[0], q[1], q[2], q[3], v);
}
inline Quat Conjugate(const Quat& q) noexcept { return {-q[0], -q[1], -q[2], q[3]}; }

// Turned to face `eyes` from `position`: its +z towards them, upright (yaw, then pitch; no roll).
inline Quat Facing(const Vec3& position, const Vec3& eyes) noexcept {
    const float dx = eyes[0] - position[0], dy = eyes[1] - position[1], dz = eyes[2] - position[2];
    const float flat = std::sqrt(dx * dx + dz * dz);
    if (!(flat + std::fabs(dy) > 1.0e-4f)) return {0, 0, 0, 1};
    const float yaw = std::atan2(dx, dz), pitch = -std::atan2(dy, flat);
    const float sy = std::sin(yaw * 0.5f), cy = std::cos(yaw * 0.5f);
    const float sp = std::sin(pitch * 0.5f), cp = std::cos(pitch * 0.5f);
    // yaw about +y, then pitch about the turned +x: q = qy * qx
    return {cy * sp, sy * cp, -sy * sp, cy * cp};
}

// Where a ray meets the panel, in metres from its centre (x right, y up); false off the panel.
inline bool HitPanel(const Pose& panel, float half_width, float half_height, const UiHandPose& aim,
                     float* x = nullptr, float* y = nullptr) noexcept {
    if (!aim.valid) return false;
    const Quat inverse = Conjugate(panel.orientation);
    const Vec3 o = Rotate(inverse, {aim.position[0] - panel.position[0], aim.position[1] - panel.position[1],
                                    aim.position[2] - panel.position[2]});
    const Vec3 d = Rotate(inverse, aim.forward);
    if (!(d[2] < -1.0e-4f) || !(o[2] > 0.0f)) return false;
    const float t = -o[2] / d[2];
    const float hx = o[0] + d[0] * t, hy = o[1] + d[1] * t;
    if (std::fabs(hx) > half_width || std::fabs(hy) > half_height) return false;
    if (x) *x = hx;
    if (y) *y = hy;
    return true;
}

// A grip closed with that controller's ray on the panel takes the panel: while the grip stays closed the
// panel keeps its place relative to the controller's aim (the point it was taken by stays under the ray)
// and turns to face my eyes. Let go, it stays where it is. The grip a grab starts with must close while
// the ray is on the panel; one that was already closed takes nothing.
class Grab {
public:
    static constexpr float kClose = 0.6f;   // squeeze that closes a grip
    static constexpr float kOpen = 0.35f;   // and that opens it again

    // One input frame: returns true while a grab holds the panel (its pose then updated in `panel`).
    bool Update(Pose& panel, float half_width, float half_height, const std::array<UiHandPose, 2>& aims,
                const std::array<float, 2>& squeeze, const Vec3& eyes) noexcept {
        std::array<bool, 2> closed{};
        for (int hand = 0; hand < 2; ++hand) {
            closed[hand] = squeeze[hand] > (m_closed[hand] ? kOpen : kClose);
        }
        if (m_hand >= 0 && (!closed[m_hand] || !aims[m_hand].valid)) {
            m_hand = -1;
            m_moved_since_take = m_moved;
        }
        if (m_hand < 0) {
            for (int hand = 0; hand < 2 && m_hand < 0; ++hand) {
                if (closed[hand] && !m_closed[hand] && HitPanel(panel, half_width, half_height, aims[hand])) {
                    m_hand = hand;
                    const UiHandPose& aim = aims[hand];
                    const Vec3 offset{panel.position[0] - aim.position[0], panel.position[1] - aim.position[1],
                                      panel.position[2] - aim.position[2]};
                    m_offset = {Dot(offset, aim.right), Dot(offset, aim.up), Dot(offset, aim.forward)};
                    m_moved = false;
                }
            }
        }
        m_closed = closed;
        if (m_hand < 0) return false;
        const UiHandPose& aim = aims[m_hand];
        Vec3 position{};
        for (int axis = 0; axis < 3; ++axis) {
            position[axis] = aim.position[axis] + aim.right[axis] * m_offset[0] + aim.up[axis] * m_offset[1] +
                             aim.forward[axis] * m_offset[2];
        }
        const float dx = position[0] - panel.position[0], dy = position[1] - panel.position[1],
                    dz = position[2] - panel.position[2];
        m_moved = m_moved || dx * dx + dy * dy + dz * dz > 1.0e-6f;
        panel.position = position;
        panel.orientation = Facing(position, eyes);
        return true;
    }
    bool Holding() const noexcept { return m_hand >= 0; }
    int Hand() const noexcept { return m_hand; }
    // The last grab moved the panel (read once it has been let go).
    bool Moved() const noexcept { return m_moved_since_take; }
    void Reset() noexcept {
        m_hand = -1;
        m_closed = {true, true};
        m_moved = m_moved_since_take = false;
    }

private:
    static float Dot(const Vec3& a, const Vec3& b) noexcept { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
    int m_hand = -1;
    // Counted closed until seen open, so a grip already closed when the panel opens takes nothing.
    std::array<bool, 2> m_closed{true, true};
    Vec3 m_offset{};
    bool m_moved = false, m_moved_since_take = false;
};

// Steadies the panel's pointer (canvas pixels) against the hand's tremor at 1.2 m without lagging a quick
// sweep: a 1-euro filter (Casiez et al.), the cutoff rising with the pointer's speed.
class PointerSmoother {
public:
    static constexpr float kMinCutoffHz = 1.2f;
    static constexpr float kBeta = 0.015f;  // per pixel a second
    static constexpr float kSpeedCutoffHz = 1.0f;

    std::array<float, 2> Update(std::array<float, 2> point, float dt_seconds) noexcept {
        if (!m_valid || !(dt_seconds > 0.0f) || dt_seconds > 0.25f) {
            m_valid = true;
            m_point = point;
            m_speed = {};
            return point;
        }
        const float speed_alpha = Alpha(kSpeedCutoffHz, dt_seconds);
        std::array<float, 2> out{};
        for (int axis = 0; axis < 2; ++axis) {
            const float raw_speed = (point[axis] - m_point[axis]) / dt_seconds;
            m_speed[axis] += speed_alpha * (raw_speed - m_speed[axis]);
        }
        const float speed = std::sqrt(m_speed[0] * m_speed[0] + m_speed[1] * m_speed[1]);
        const float alpha = Alpha(kMinCutoffHz + kBeta * speed, dt_seconds);
        for (int axis = 0; axis < 2; ++axis) {
            m_point[axis] += alpha * (point[axis] - m_point[axis]);
            out[axis] = m_point[axis];
        }
        return out;
    }
    void Reset() noexcept { m_valid = false; }

private:
    static float Alpha(float cutoff_hz, float dt) noexcept {
        const float tau = 1.0f / (6.2831853f * cutoff_hz);
        return 1.0f / (1.0f + tau / dt);
    }
    bool m_valid = false;
    std::array<float, 2> m_point{}, m_speed{};
};

} // namespace mkw::vr::panel_grab
