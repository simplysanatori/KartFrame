// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

// KartFrame: ported from Baiji VR (Source/Core/VideoCommon/VR/FrameUI/PadArt.h, branch steam-frame,
// a6cc048991), the GameCube controller and the Wii Remote + Nunchuk.

#pragma once

#include <array>
#include <cstddef>
#include <string>
#include <vector>

#include "md3/md3.h"

// The controller diagrams of the menu's Edit controls and controls guide: the game's controller with
// a callout for each control that says what presses it. Everything is drawn as shapes, at any size.
// No OpenXR here.
namespace kf::md3::pad
{
enum class PadKind
{
  GameCube,
  WiiNunchuk,  // the Wii Remote with its Nunchuk
};

enum class PadControl
{
  A,
  B,
  X,
  Y,
  Z,
  L,
  R,
  Start,
  Stick,
  CStick,
  DPad,
  One,
  Two,
  Plus,
  Minus,
  Home,
  Pointer,
  Shake,
  C,
  NunchukZ,
  NunchukStick,
  Count,
};

struct PadLabels
{
  std::array<std::string, static_cast<size_t>(PadControl::Count)> text;

  std::string& operator[](PadControl control) { return text[static_cast<size_t>(control)]; }
  const std::string& operator[](PadControl control) const
  {
    return text[static_cast<size_t>(control)];
  }
  bool operator==(const PadLabels&) const = default;
};

// Fits the diagram in `area` (dp), over what is there, on the kit's canvas. A control with an empty
// label is drawn without a callout. A callout reads "label: action", the action the control's name
// ("GameCube A") unless `actions` has one for it.
void DrawPad(Kit* kit, const Rect& area, PadKind kind, const PadLabels& labels,
             const PadLabels& actions = {});

// A line from a control to a point (dp).
struct PadLink
{
  PadControl control = PadControl::Count;
  float x = 0.0f;
  float y = 0.0f;
  // Of the D-Pad: to the arm that way, as it is drawn.
  float arm_x = 0.0f;
  float arm_y = 0.0f;
};

// The drawing alone, with the controls' letters on it.
void DrawPadArt(Kit* kit, const Rect& area, PadKind kind, const std::vector<PadLink>& links);
}  // namespace kf::md3::pad
