#include "vr/openxr_settings_panel.h"
#include "runtime_config.h"
#include "hle_stubs.h"
#include "memory.h"
#include "hle/controller_status_contract.h"
#include "input_bindings.h"
#include "physical_wheel.h"
#include "vr/mkw_vr_policy.h"
#include "vr/openxr_integration.h"
#include "vr/openxr_wii_remote.h"
#include "vr/vr_pad_ports.h"
#include "wii_remote_input.h"
#include "runtime_log.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>

#include <SDL3/SDL_gamepad.h>
#include <dolphin/pad.h>

// The GameCube motor of port 0 on the VR controllers in the gamepad mode (defined in
// vr/openxr_input.cpp, declared in vr/openxr_input.h, which this file does not include).
namespace mkw::vr {
float OpenXRGamepadRumbleBase() noexcept;
void OpenXRSetGamepadRumble(bool on) noexcept;
} // namespace mkw::vr

namespace {

std::atomic<bool> g_rumbleEnabled{true};

bool NativeButtonHeld(SDL_Gamepad* gamepad, uint32_t nativeButton) {
    if (gamepad == nullptr || nativeButton == PAD_NATIVE_BUTTON_INVALID ||
        nativeButton >= SDL_GAMEPAD_BUTTON_COUNT) {
        return false;
    }
    return SDL_GetGamepadButton(gamepad, static_cast<SDL_GamepadButton>(nativeButton));
}

// A digital button bound to L or R has no analog travel of its own. On real
// hardware the click only engages at full depression, so report a full pull.
void FillTriggersHeldByButtons(PADStatus* statuses) {
    if (InputBindings::InputBlocked()) {
        return;
    }
    for (uint32_t port = 0; port < PAD_CHANMAX; ++port) {
        if (statuses[port].err != PAD_ERR_NONE) {
            continue;
        }
        const s32 index = PADGetIndexForPort(port);
        if (index < 0) {
            continue;
        }
        SDL_Gamepad* gamepad = PADGetSDLGamepadForIndex(static_cast<u32>(index));
        if (gamepad == nullptr) {
            continue;
        }
        const auto scan = [&](PADButtonMapping* mappings, u32 count) {
            if (mappings == nullptr) {
                return;
            }
            for (u32 i = 0; i < count; ++i) {
                const PADButtonMapping& mapping = mappings[i];
                if (mapping.padButton != PAD_TRIGGER_L && mapping.padButton != PAD_TRIGGER_R) {
                    continue;
                }
                if (!NativeButtonHeld(gamepad, mapping.nativeButton)) {
                    continue;
                }
                if (mapping.padButton == PAD_TRIGGER_L) {
                    statuses[port].triggerLeft = 255;
                } else {
                    statuses[port].triggerRight = 255;
                }
            }
        };
        u32 count = 0;
        scan(PADGetButtonMappings(port, &count), count);
        count = 0;
        scan(PADGetAltButtonMappings(port, &count), count);
    }
}

// The GameCube port SDL gave the VR controllers' own gamepad (OpenXRInput's virtual one), -1 without one.
int32_t VrGamepadPort() {
    for (uint32_t port = 0; port < PAD_CHANMAX; ++port) {
        const s32 index = PADGetIndexForPort(port);
        SDL_Gamepad* gamepad = index >= 0 ? PADGetSDLGamepadForIndex(static_cast<u32>(index)) : nullptr;
        if (gamepad != nullptr && mkw::vr::OpenXRIsControllerGamepad(SDL_GetGamepadID(gamepad))) {
            return static_cast<int32_t>(port);
        }
    }
    return -1;
}

// The game's GameCube ports in the headset log: which are connected, what fills them (an SDL gamepad by
// name, the VR controllers' port 0), logged when that changes; and the first button press each port
// reports, so a log shows which port the game took as player one at the title.
void LogPadPorts(const PADStatus* statuses, bool vrOwnsPort0) {
    static std::string s_last;
    static uint32_t s_pressed = 0;
    std::string line;
    for (uint32_t port = 0; port < PAD_CHANMAX; ++port) {
        const s32 index = PADGetIndexForPort(port);
        SDL_Gamepad* gamepad = index >= 0 ? PADGetSDLGamepadForIndex(static_cast<u32>(index)) : nullptr;
        const char* name = gamepad != nullptr ? SDL_GetGamepadName(gamepad) : nullptr;
        line += " " + std::to_string(port) + "=";
        line += statuses[port].err == PAD_ERR_NONE ? "on" : "off";
        if (port == 0 && vrOwnsPort0) line += " (VR controllers)";
        if (gamepad != nullptr && mkw::vr::OpenXRIsControllerGamepad(SDL_GetGamepadID(gamepad)))
            line += " (the VR controllers' gamepad)";
        if (name != nullptr) line += std::string(" [") + name + "]";
        line += ";";
    }
    if (line != s_last) {
        s_last = line;
        RT_LOG(RT_TAG_RUNTIME) << "GameCube ports:" << line << std::endl;
    }
    for (uint32_t port = 0; port < PAD_CHANMAX; ++port) {
        if ((s_pressed & (1u << port)) != 0 || statuses[port].err != PAD_ERR_NONE || statuses[port].button == 0) continue;
        s_pressed |= 1u << port;
        RT_LOG(RT_TAG_RUNTIME) << "GameCube port " << port << ": first press, buttons 0x" << std::hex
                               << statuses[port].button << std::dec << std::endl;
    }
}

void WritePadStatus(uint32_t base, const PADStatus& status) {
    const auto guestStatus = PadStatusContract::Encode({
        status.button,
        status.stickX,
        status.stickY,
        status.substickX,
        status.substickY,
        status.triggerL,
        status.triggerR,
        status.analogA,
        status.analogB,
        status.err,
    });
    uint8_t* dst = Memory::GetPointer(base, guestStatus.size());
    std::memcpy(dst, guestStatus.data(), guestStatus.size());
}

} // namespace

extern "C" void PAD_HLE_SetRumbleEnabled(bool enabled)
{
    g_rumbleEnabled.store(enabled, std::memory_order_relaxed);
}

// The same switch, for the Wii Remote motor the VR controllers stand in for.
extern "C" bool PAD_HLE_RumbleEnabled()
{
    return g_rumbleEnabled.load(std::memory_order_relaxed);
}

extern "C" uint32_t PAD__Init_HLE()
{
    return PADInit() ? 1u : 0u;
}
PPC_NATIVE_OVERRIDE(801AF2F0, PAD__Init_HLE, uint32_t, (), ());

// PADRead: gathers every GameCube pad source for the frame and writes the statuses to guest memory.
extern "C" uint32_t PAD__Read_HLE(uint32_t statusPtr)
{
    if (statusPtr == 0) {
        return 0;
    }

    PADStatus statuses[PAD_CHANMAX]{};
    // Keep looking for a Bluetooth Wii Remote that dropped out (or was turned on late).
    WiiRemoteInput::Poll();
    // The VR controllers the pacing thread published reach SDL here, on the
    // thread that polls controllers, rather than from the pacing thread itself.
    mkw::vr::OpenXRApplyControllerState();
    uint32_t rumbleMask = PADRead(statuses);
    // Wii Remotes reach the game through KPAD, not as GameCube pads. This also
    // applies while input is blocked (overlay open) so the port does not flip
    // between "connected" and "no controller" every time the overlay toggles.
    WiiRemoteInput::HideRemotesFromPad(statuses, PAD_CHANMAX);

    FillTriggersHeldByButtons(statuses);
    InputBindings::Apply(statuses);
    const auto vrControls=mkw::vr::OpenXRReadPortControls();
    if(vrControls.active && mkw::vr::OpenXRGetControllerMode()==mkw::vr::OpenXRControllerMode::Gamepad) {
        static mkw::vr::QuestPadFilter filter;
        const auto& config=RuntimeConfigFile::Get();
        statuses[0]=filter.Apply(mkw::vr::MapQuestInput(vrControls,config.vrStickCalibration,config.vrButtonMapping),InputBindings::InputBlocked());
        // Port 0 is the VR controllers now: advertise its motor, which PAD__ControlMotor_HLE hands
        // to their haptics (the virtual SDL gamepad has none of its own).
        if (mkw::vr::OpenXRGamepadRumbleBase() > 0.0f) {
            rumbleMask |= PAD_CHAN0_BIT;
        }
    }
    if (mkw::vr::OpenXRGetControllerMode() == mkw::vr::OpenXRControllerMode::Gamepad) {
        // Their own SDL gamepad is never a second controller (vr/vr_pad_ports.h), also while the session is not
        // focused and port 0 is not theirs.
        rumbleMask = mkw::vr::HideVrGamepadPort(statuses, PAD_CHANMAX, VrGamepadPort(), rumbleMask);
    }

    // A USB wheel is player 1's GameCube controller: it owns port 0 in a race
    // and adds its buttons to it in menus. It advertises port 0's rumble.
    if (physical_wheel::ReadPad(statuses[0], InputBindings::InputBlocked(),
                                mkw::vr::MkwVRPolicyGetSnapshot().scene.mode == mkw::vr::VRSceneMode::Race)) {
        rumbleMask |= PAD_CHAN0_BIT;
    }

    if (mkw::vr::OpenXRGetControllerMode()==mkw::vr::OpenXRControllerMode::Gamepad &&
        mkw::vr::OpenXRTakeTutorialPause(false)) {
        statuses[0]={}; statuses[0].err=PAD_ERR_NONE; statuses[0].button=PAD_BUTTON_START;
    }
    LogPadPorts(statuses, vrControls.active &&
                              mkw::vr::OpenXRGetControllerMode() == mkw::vr::OpenXRControllerMode::Gamepad);
    try {
        for (uint32_t i = 0; i < PAD_CHANMAX; ++i) {
            WritePadStatus(statusPtr + static_cast<uint32_t>(i * PadStatusContract::kGuestStatusSize),
                           statuses[i]);
        }
    } catch (const Memory::AccessViolation&) {
        return 0;
    }

    return rumbleMask;
}
PPC_NATIVE_OVERRIDE(801AF44C, PAD__Read_HLE, uint32_t, (uint32_t statusPtr), (statusPtr));

extern "C" uint32_t PAD__Reset_HLE(uint32_t mask)
{
    return PADReset(mask) ? 1u : 0u;
}
PPC_NATIVE_OVERRIDE(801AF0DC, PAD__Reset_HLE, uint32_t, (uint32_t mask), (mask));

extern "C" uint32_t PAD__Recalibrate_HLE(uint32_t mask)
{
    return PADRecalibrate(mask) ? 1u : 0u;
}
PPC_NATIVE_OVERRIDE(801AF1E4, PAD__Recalibrate_HLE, uint32_t, (uint32_t mask), (mask));

extern "C" void PAD__ControlMotor_HLE(int32_t chan, uint32_t command)
{
    if (command == PAD_MOTOR_RUMBLE && chan >= 0 && chan < PAD_CHANMAX) {
        // Which port the game rumbles: player one's (the log's "gamepad rumble" lines follow port 0 only).
        static uint32_t s_rumbled = 0;
        if ((s_rumbled & (1u << chan)) == 0) {
            s_rumbled |= 1u << chan;
            RT_LOG(RT_TAG_RUNTIME) << "GameCube port " << chan << ": first rumble" << std::endl;
        }
    }
    if (command == PAD_MOTOR_RUMBLE && !g_rumbleEnabled.load(std::memory_order_relaxed)) {
        command = PAD_MOTOR_STOP;
    }
    if (!physical_wheel::Motor(chan, command)) {
        // In the gamepad mode port 0 is the VR controllers (PAD__Read_HLE): their haptics follow the
        // motor. A USB wheel that owns the port keeps it (Motor above).
        if (chan == 0 && mkw::vr::OpenXRGetControllerMode() == mkw::vr::OpenXRControllerMode::Gamepad) {
            mkw::vr::OpenXRSetGamepadRumble(command == PAD_MOTOR_RUMBLE);
        }
        PADControlMotor(chan, command);
    }
}
PPC_NATIVE_OVERRIDE_VOID(801AF908, PAD__ControlMotor_HLE, (int32_t chan, uint32_t command), (chan, command));
