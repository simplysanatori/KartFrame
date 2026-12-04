// SPDX-License-Identifier: GPL-3.0-or-later
// vr/vr_pad_ports.h: in the gamepad mode the VR controllers' own SDL gamepad is no second GameCube controller.
#include "vr/vr_pad_ports.h"
#include <array>
#include <iostream>

using mkw::vr::HideVrGamepadPort;
int failures = 0;
void Check(bool condition, const char* message) {
    if (!condition) { ++failures; std::cerr << "FAILED: " << message << '\n'; }
}
int main() {
    const auto connected = [] {
        std::array<PADStatus, PAD_CHANMAX> statuses{};
        for (auto& status : statuses) status.err = PAD_ERR_NONE;
        statuses[1].button = PAD_BUTTON_A;
        return statuses;
    };
    {
        // The Frame: Steam's virtual gamepad holds SDL's slot 0, the VR controllers' gamepad is port 1.
        auto statuses = connected();
        const uint32_t mask = HideVrGamepadPort(statuses.data(), PAD_CHANMAX, 1, PAD_CHAN0_BIT | PAD_CHAN1_BIT);
        Check(statuses[1].err == PAD_ERR_NO_CONTROLLER && statuses[1].button == 0, "port 1 is no controller");
        Check(statuses[0].err == PAD_ERR_NONE && statuses[2].err == PAD_ERR_NONE, "the other ports stay");
        Check(mask == PAD_CHAN0_BIT, "port 1 loses its motor, port 0 keeps it");
    }
    {
        // The desktop: the VR controllers' gamepad is port 0, which PAD__Read_HLE maps them over anyway.
        auto statuses = connected();
        Check(HideVrGamepadPort(statuses.data(), PAD_CHANMAX, 0, PAD_CHAN0_BIT) == PAD_CHAN0_BIT &&
                  statuses[0].err == PAD_ERR_NONE && statuses[1].err == PAD_ERR_NONE,
              "port 0 is left to the VR controllers");
    }
    {
        auto statuses = connected();
        Check(HideVrGamepadPort(statuses.data(), PAD_CHANMAX, -1, 0) == 0 && statuses[1].err == PAD_ERR_NONE,
              "no VR gamepad: nothing changes");
        Check(HideVrGamepadPort(statuses.data(), PAD_CHANMAX, PAD_CHANMAX, 0) == 0 && statuses[3].err == PAD_ERR_NONE,
              "a port past the last: nothing changes");
    }
    {
        auto statuses = connected();
        Check(HideVrGamepadPort(statuses.data(), PAD_CHANMAX, 3, PAD_CHAN3_BIT) == 0 &&
                  statuses[3].err == PAD_ERR_NO_CONTROLLER,
              "port 3 likewise");
    }
    if (failures == 0) std::cout << "vr_pad_ports_tests: ok\n";
    return failures == 0 ? 0 : 1;
}
