// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Line drawings of the Steam Frame controllers for the controls guide and Edit controls: each hand
// from the front (bumper, trigger) above the same hand from above (face buttons, stick, grip). The
// outlines are traced from Azahar VR's controls diagram (docs/images/controls.png, same author,
// GPL-3.0-or-later), which draws SteamVR's own controller models; here they are shapes, so they stay
// sharp at any size and need no model files. No game or OpenXR types here.

#include <array>
#include <cstdint>

#include "md3/md3.h"

namespace kf::md3 {

enum class FramePart : int { Bumper, Trigger, View, Menu, Dpad, A, B, X, Y, Stick, System, Grip, Count };
inline constexpr int kFrameParts = static_cast<int>(FramePart::Count);

struct FrameArt {
    struct Point {
        float x = 0, y = 0;
        bool valid = false;
    };
    /// Where each part is, per hand (0 left, 1 right), in dp. A hand has the parts it has: the left
    /// one the D-pad and View, the right one A, B, X, Y and Menu.
    std::array<std::array<Point, kFrameParts>, 2> anchor{};
    Rect box; ///< the drawing's bounds in dp
};

/// The drawing's width over its height.
float FrameArtAspect();

/// Draws both controllers fitted and centred in `area` (dp). `lit` (a bit per FramePart, per hand)
/// fills those parts in the accent colour (a button held).
FrameArt DrawFrameControllers(Kit& kit, const Rect& area, const std::array<uint32_t, 2>& lit = {});

} // namespace kf::md3
