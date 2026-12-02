// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstring>

// The Frame build (Linux Arm64) runs on the headset alone: nobody sees its desktop window. The
// settings leave out the rows that only change that window, and in VR the window is never shown
// (DesktopWindowInVr). PC VR keeps both.
#ifndef KF_STANDALONE_HEADSET
#if defined(__linux__) && defined(__aarch64__) && !defined(__ANDROID__)
#define KF_STANDALONE_HEADSET 1
#else
#define KF_STANDALONE_HEADSET 0
#endif
#endif

namespace mkw::vr {

// What the game's desktop window does while VR runs.
//   Shown:  as on PC, the window shows the game (the "Desktop view" setting).
//   Hidden: never mapped, and nothing is presented to it. On the Frame, gamescope turned the shown
//           window into SteamVR's "desktop game" overlay, drawn over the game's own layers (the
//           settings panel among them).
//   Clear:  mapped but fully see-through (_NET_WM_WINDOW_OPACITY 0, X11 only), nothing presented:
//           Azahar VR's way on the Frame, where gamescope skips such a window.
enum class DesktopWindowInVr { Shown, Hidden, Clear };

// vrPrepared: OpenXR found a headset before the window was made. env: KARTFRAME_DESKTOP_WINDOW
// (shown or 1, hidden or 0, clear), else Hidden on a standalone headset and Shown elsewhere.
// Without VR the window is always shown.
inline DesktopWindowInVr ChooseDesktopWindowInVr(bool vrPrepared, bool standalone, const char* env) noexcept {
    if (!vrPrepared) return DesktopWindowInVr::Shown;
    if (env != nullptr && *env != '\0') {
        if (std::strcmp(env, "shown") == 0 || std::strcmp(env, "1") == 0) return DesktopWindowInVr::Shown;
        if (std::strcmp(env, "hidden") == 0 || std::strcmp(env, "0") == 0) return DesktopWindowInVr::Hidden;
        if (std::strcmp(env, "clear") == 0) return DesktopWindowInVr::Clear;
    }
    return standalone ? DesktopWindowInVr::Hidden : DesktopWindowInVr::Shown;
}

inline const char* DesktopWindowInVrName(DesktopWindowInVr choice) noexcept {
    switch (choice) {
    case DesktopWindowInVr::Hidden: return "hidden";
    case DesktopWindowInVr::Clear: return "clear";
    default: return "shown";
    }
}

} // namespace mkw::vr
