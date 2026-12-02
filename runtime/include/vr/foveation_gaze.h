// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Eye-tracked foveation: from the eye gaze pose to where each eye looks, as tangents of that eye's view
// (AuroraStereoFrame::gaze), with Azahar VR's light smoothing (video_core/vr_gaze.h, tag v1.5.0;
// Copyright 2026 AzaharVR contributors, GPLv3 or any later version) and KartFrame's rule for a lost
// gaze: the last one is kept for kHold, then the eyes are drawn at full rate. There is no fixed centre.
// Pure (tests/foveation_gaze_tests.cpp).

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <optional>

namespace mkw::vr::foveation {

struct Quat {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 1.0f;
};
struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

inline Vec3 Rotate(const Quat& q, const Vec3& v) {
    // v + 2w(q x v) + 2 q x (q x v)
    const Vec3 u{q.x, q.y, q.z};
    const Vec3 t{2.0f * (u.y * v.z - u.z * v.y), 2.0f * (u.z * v.x - u.x * v.z), 2.0f * (u.x * v.y - u.y * v.x)};
    return {v.x + q.w * t.x + (u.y * t.z - u.z * t.y), v.y + q.w * t.y + (u.z * t.x - u.x * t.z),
            v.z + q.w * t.z + (u.x * t.y - u.y * t.x)};
}
inline Quat Conjugate(const Quat& q) { return {-q.x, -q.y, -q.z, q.w}; }

// The direction a gaze pose looks along (its -Z) in the space it was located in.
inline Vec3 GazeDirection(const Quat& gaze) { return Rotate(gaze, {0.0f, 0.0f, -1.0f}); }

// A direction, in the space the eye's pose was located in, as tangents of that eye's view (x right,
// y up). False when it points behind or far to the side of the eye (Azahar VR's limit: -z under 0.2).
inline bool EyeTangents(const Vec3& direction, const Quat& eye, float& tanX, float& tanY) {
    const Vec3 local = Rotate(Conjugate(eye), direction);
    if (!(local.z < -0.2f) || !std::isfinite(local.x) || !std::isfinite(local.y)) {
        return false;
    }
    tanX = local.x / -local.z;
    tanY = local.y / -local.z;
    return true;
}

// KARTFRAME_GAZE=<x>,<y>: a forced gaze for tests without eye tracking, as tangents of the head's view
// (x right, y up; 0,0 straight ahead). Unset or unreadable: none.
inline std::optional<Vec3> ForcedGazeInHead(const char* text) {
    if (text == nullptr || *text == '\0') return std::nullopt;
    char* end = nullptr;
    const float x = std::strtof(text, &end);
    if (end == text || *end != ',') return std::nullopt;
    const char* second = end + 1;
    const float y = std::strtof(second, &end);
    if (end == second || !std::isfinite(x) || !std::isfinite(y)) return std::nullopt;
    const float length = std::sqrt(x * x + y * y + 1.0f);
    return Vec3{x / length, y / length, -1.0f / length};
}

// One gaze per frame in, the gaze to render with out.
class GazeFilter {
public:
    using Clock = std::chrono::steady_clock;
    // A lost gaze (invalid, untracked, or behind an eye) keeps the last one this long, then full rate.
    static constexpr auto kHold = std::chrono::milliseconds(100);
    // Azahar VR's smoothing: half the new sample, half the last, so a saccade's landing does not show
    // coarse pixels where the eyes arrive and noise does not walk the rings between texels.
    static constexpr float kKeep = 0.5f;

    struct Gaze {
        bool valid = false;
        float tangents[2][2]{};
    };

    // valid: this frame's sample, with each eye's tangents in `tangents`.
    Gaze Update(bool valid, const float (&tangents)[2][2], Clock::time_point now) {
        ++samples_;
        if (valid) {
            ++valid_samples_;
            for (int eye = 0; eye < 2; ++eye) {
                for (int axis = 0; axis < 2; ++axis) {
                    const float sample = tangents[eye][axis];
                    out_.tangents[eye][axis] =
                        out_.valid ? kKeep * out_.tangents[eye][axis] + (1.0f - kKeep) * sample : sample;
                }
            }
            out_.valid = true;
            last_valid_ = now;
            return out_;
        }
        if (out_.valid && now - last_valid_ > kHold) {
            out_.valid = false; // full rate; the next gaze starts afresh
            ++losses_;
        }
        return out_;
    }

    void Reset() { out_ = {}; }

    // Frames asked and with a valid gaze, and how often a gaze was lost past kHold, since the last call.
    struct Counts {
        uint64_t samples = 0;
        uint64_t valid = 0;
        uint64_t losses = 0;
    };
    Counts TakeCounts() {
        const Counts counts{samples_, valid_samples_, losses_};
        samples_ = valid_samples_ = losses_ = 0;
        return counts;
    }

private:
    Gaze out_{};
    Clock::time_point last_valid_{};
    uint64_t samples_ = 0;
    uint64_t valid_samples_ = 0;
    uint64_t losses_ = 0;
};

} // namespace mkw::vr::foveation
