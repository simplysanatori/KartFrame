#pragma once
#include <cstdint>
#include <dolphin/pad.h>

namespace mkw::vr {
// In the gamepad mode the VR controllers are GameCube port 0: PAD__Read_HLE maps them over it with the
// Edit controls layout (Frame A is GameCube B by position, the menu button Start). Their own SDL gamepad
// (OpenXRInput's virtual one, which the Wii Remote mode reads) is a port of its own as well whenever
// another gamepad holds SDL's player slot 0. On the Frame that is every launch from Steam: Steam's
// Steam Virtual Gamepad takes XInput slot 0, so the VR controllers' gamepad lands on port 1, a second
// GameCube controller with the same presses on SDL's plain mapping (Frame A is A, no Start). The game
// takes whichever port presses A first at the title as player one; Frame A made that port 1, and then
// the menus' pointer and the menu button (both port 0) never reached the game, nor did the settings
// panel's race pause, and the rumble went to port 1. So that port is no controller in the gamepad mode.
// vrPort: the port SDL gave the VR controllers' gamepad, -1 without one. Returns the rumble mask without it.
inline uint32_t HideVrGamepadPort(PADStatus* statuses, uint32_t count, int32_t vrPort, uint32_t rumbleMask) noexcept {
    if (vrPort <= 0 || static_cast<uint32_t>(vrPort) >= count) return rumbleMask;
    statuses[vrPort] = {};
    statuses[vrPort].err = PAD_ERR_NO_CONTROLLER;
    return rumbleMask & ~(PAD_CHAN0_BIT >> vrPort);
}
} // namespace mkw::vr
