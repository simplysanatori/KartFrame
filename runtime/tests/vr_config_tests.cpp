// SPDX-License-Identifier: GPL-3.0-or-later
#include "runtime_config.h"
#include <cstdlib>
#include <sstream>
#include <string>
#include <string_view>

static void Require(bool condition) {
    if (!condition) std::abort();
}

static RuntimeUserConfig Parse(const std::string& text) {
    std::istringstream input(text);
    return RuntimeConfigFile::ParseConfig(input);
}

int main() {
    namespace C = RuntimeConfigFile;
    const auto defaults = Parse("[vr]\n");
    Require(!defaults.vrWelcomeComplete && defaults.vrTutorialCompleted == 0);
    Require(defaults.vrHandHud && defaults.vrMenuShaderQuality == 3);
    const auto imported = Parse("[vr]\nwelcome_complete = true\ntutorial_completed = 3\ndefault_camera = 2\ncamera_mode = 2\ndiorama_distance = 1800\ndiorama_height = 1000\ndiorama_units_per_meter = 600\nhand_hud = false\nmenu_shader_quality = 1\n");
    Require(imported.vrWelcomeComplete && imported.vrTutorialCompleted == 3);
    Require(imported.vrDefaultCamera == 2 && imported.vrCameraMode == 2);
    Require(imported.vrDioramaDistance == 1800 && imported.vrDioramaHeight == 1000);
    Require(imported.vrDioramaUnitsPerMeter == 600 && !imported.vrHandHud);
    Require(imported.vrMenuShaderQuality == 1);
    const auto bounded = Parse("[vr]\ndiorama_distance = -1\ndiorama_height = 99999\nmenu_shader_quality = 99\n");
    Require(bounded.vrDioramaDistance == 200 && bounded.vrDioramaHeight == 4000);
    Require(bounded.vrMenuShaderQuality == 3);
    // [vr] eye_resolution_scale: a fraction of the panels' 2160. The old render_scale (a fraction of 1728) is
    // converted when the new key is absent; the new key wins.
    Require(!Parse("[vr]\n").vrEyeResolutionScale.has_value());
    Require(C::VrEyePixelsForScale(C::kVrEyeResolutionScaleDefault) == 1728);
    Require(C::VrEyePixelsForScale(1.0f) == 2160 && C::VrEyePixelsForScale(0.5f) == 1080);
    Require(C::VrEyePixelsForScale(1.5f) == 3240 && C::VrEyePixelsForScale(0.85f) == 1836);
    Require(C::VrEyePixelsForScale(0.1f) == 1024 && C::VrEyePixelsForScale(1.9f) == 4096);
    const auto migrated = Parse("[vr]\nrender_scale = 1.000000\n");
    Require(migrated.vrEyeResolutionScale && C::VrEyePixelsForScale(*migrated.vrEyeResolutionScale) == 1728);
    Require(C::VrEyePixelsForScale(*Parse("[vr]\nrender_scale = 1.25\n").vrEyeResolutionScale) == 2160);
    Require(C::VrEyePixelsForScale(*Parse("[vr]\nrender_scale = 0.5\n").vrEyeResolutionScale) == 1024);  // 864, floored
    Require(Parse("[vr]\nrender_scale = 1.0\neye_resolution_scale = 0.6\n").vrEyeResolutionScale == 0.6f);
    Require(Parse("[vr]\neye_resolution_scale = 0.9\n").vrEyeResolutionScale == 0.9f);
    // A bad new key is ignored, and the old one does not stand in for it.
    Require(!Parse("[vr]\nrender_scale = 1.0\neye_resolution_scale = 9\n").vrEyeResolutionScale.has_value());
    // The game's size: KARTFRAME_EYE_PX, then KARTFRAME_RENDER_SCALE, then the config.
    Require(C::ResolveVrEyePixels(nullptr, nullptr, 0.8f) == 1728);
    Require(C::ResolveVrEyePixels("2048", "1.25", 0.8f) == 2048);
    Require(C::ResolveVrEyePixels("", "1.25", 0.8f) == 2700);
    Require(C::ResolveVrEyePixels("big", nullptr, 1.0f) == 2160);
    Require(C::ResolveVrEyePixels("512", "0", 0.9f) == 1944);
    // [vr] foveated_rendering: eye-tracked foveation, index-matched to AuroraStereoFoveation::level.
    for (std::string_view level : C::kVrFoveatedRenderingLevels) {
        Require(Parse("[vr]\nfoveated_rendering = \"" + std::string(level) + "\"\n").vrFoveatedRendering ==
                std::string(level));
#if defined(__ANDROID__)
        // The old Quest key: any old value becomes the same-named level.
        Require(Parse("[vr]\nfoveation = \"" + std::string(level) + "\"\n").vrFoveatedRendering == std::string(level));
#else
        // The old key never did anything here: ignored, so an old "off" gets the default.
        Require(!Parse("[vr]\nfoveation = \"" + std::string(level) + "\"\n").vrFoveatedRendering.has_value());
#endif
    }
    // The ring resolution choices. Other builds: Full, 1/2, 1/4, 1/8, 1/16 are rates 0 to 4.
    Require(C::VrFoveationRateChoiceCount(false) == 5);
    for (int i = 0; i < 5; ++i) {
        Require(C::VrFoveationRateForChoice(i, false) == static_cast<uint32_t>(i));
        Require(C::VrFoveationChoiceForRate(static_cast<uint32_t>(i), false) == i);
    }
    // The Frame: no 1/8 (its Turnip shades 2x4 as 2x2). Full, 1/2, 1/4, 1/16 write 0, 1, 2, 4, and a saved 3
    // shows as the 1/4 choice, so nothing looks different; 3 is never written from the menu.
    Require(C::VrFoveationRateChoiceCount(true) == 4);
    constexpr uint32_t kFrameRates[] = {0, 1, 2, 4};
    for (int i = 0; i < 4; ++i) {
        Require(C::VrFoveationRateForChoice(i, true) == kFrameRates[i]);
        Require(C::VrFoveationChoiceForRate(kFrameRates[i], true) == i);
    }
    Require(C::VrFoveationChoiceForRate(3, true) == 2);
    Require(C::VrFoveationRateForChoice(C::VrFoveationChoiceForRate(3, true), true) == 2);
    Require(C::VrFoveationChoiceForRate(9, true) == 3 && C::VrFoveationChoiceForRate(9, false) == 4);
    // A file with rate 3 loads as 3 (the renderer shades it 2x2 on the Frame) and the menu shows it as 1/4.
    {
        const auto config = Parse("[vr]\nfoveation_middle_rate = 3\nfoveation_outer_rate = 3\n");
        Require(config.vrFoveationMiddleRate == 3u && config.vrFoveationOuterRate == 3u);
        Require(C::VrFoveationChoiceForRate(*config.vrFoveationMiddleRate, true) == 2);
    }
#if defined(__linux__) && defined(__aarch64__) && !defined(__ANDROID__)
    Require(C::kVrFoveationNoEighthRate && C::VrFoveationRateChoiceCount() == 4);
#else
    Require(!C::kVrFoveationNoEighthRate && C::VrFoveationRateChoiceCount() == 5);
#endif
    // The new key wins over the old one; unknown values are ignored.
    Require(Parse("[vr]\nfoveation = \"off\"\nfoveated_rendering = \"high\"\n").vrFoveatedRendering == "high");
#if defined(__ANDROID__)
    Require(Parse("[vr]\nfoveated_rendering = \"ultra\"\nfoveation = \"medium\"\n").vrFoveatedRendering == "medium");
#else
    Require(!Parse("[vr]\nfoveated_rendering = \"ultra\"\nfoveation = \"medium\"\n").vrFoveatedRendering.has_value());
#endif
    Require(!Parse("[vr]\nfoveated_rendering = \"ultra\"\n").vrFoveatedRendering.has_value());
    Require(!Parse("[vr]\nfoveated_rendering = 2\n").vrFoveatedRendering.has_value());
    Require(!Parse("[vr]\n").vrFoveatedRendering.has_value());
    Require(std::string_view(C::kVrFoveatedRenderingDefault) == "low");
    Require(C::VrFoveatedRenderingLevelIndex("off") == 0);
    Require(C::VrFoveatedRenderingLevelIndex("low") == 1);
    Require(C::VrFoveatedRenderingLevelIndex("medium") == 2);
    Require(C::VrFoveatedRenderingLevelIndex("high") == 3);
    Require(C::VrFoveatedRenderingLevelIndex("ultra") == 0);
    // Azahar VR's presets; absent ring keys are the level's preset, present ones are kept in range.
    Require((C::VrFoveationPreset(1) == C::VrFoveationRings{55, 85, 1, 2}));
    Require((C::VrFoveationPreset(2) == C::VrFoveationRings{40, 70, 2, 4}));
    Require((C::VrFoveationPreset(3) == C::VrFoveationRings{20, 45, 2, 4}));
    Require((C::VrFoveationPreset(0) == C::VrFoveationRings{40, 70, 2, 4}));
    Require((C::VrFoveationRingsFor(Parse("[vr]\n"), 1) == C::VrFoveationPreset(1)));
    const auto rings = Parse("[vr]\nfoveation_inner_radius = 5\nfoveation_middle_radius = 300\n"
                             "foveation_middle_rate = 3\nfoveation_outer_rate = 9\n");
    Require((C::VrFoveationRingsFor(rings, 2) == C::VrFoveationRings{10, 100, 3, 4}));
    const auto partial = Parse("[vr]\nfoveation_inner_radius = 30\n");
    Require((C::VrFoveationRingsFor(partial, 3) == C::VrFoveationRings{30, 45, 2, 4}));

    // [vr] single_pass_eyes: each eye replayed in one render pass.
    Require(Parse("[vr]\nsingle_pass_eyes = true\n").vrSinglePassEyes == true);
    Require(Parse("[vr]\nsingle_pass_eyes = false\n").vrSinglePassEyes == false);
    Require(!Parse("[vr]\n").vrSinglePassEyes.has_value());

    // [vr] immersive_window and flat_screen: one race view in two keys, Flat
    // Screen mode winning, so a file that predates the window reads as before.
    using RuntimeConfigFile::VrRaceView;
    using RuntimeConfigFile::VrRaceViewOf;
    Require(Parse("[vr]\nimmersive_window = true\n").vrImmersiveWindow == true);
    Require(!Parse("[vr]\n").vrImmersiveWindow.has_value());
    Require(VrRaceViewOf(Parse("[vr]\n")) == VrRaceView::Immersive);
    Require(VrRaceViewOf(Parse("[vr]\nflat_screen = false\n")) == VrRaceView::Immersive);
    Require(VrRaceViewOf(Parse("[vr]\nflat_screen = true\n")) == VrRaceView::FlatScreen);
    Require(VrRaceViewOf(Parse("[vr]\nimmersive_window = true\n")) == VrRaceView::ImmersiveWindow);
    Require(VrRaceViewOf(Parse("[vr]\nflat_screen = true\nimmersive_window = true\n")) == VrRaceView::FlatScreen);
    Require(VrRaceViewOf(Parse("[vr]\nflat_screen = false\nimmersive_window = false\n")) == VrRaceView::Immersive);
    Require(!Parse("[controller]\nwii_continuous_scan = true\n").wiiContinuousScan.value_or(false));
    Require(Parse("[controller]\nwii_continuous_scan_opt_in = true\n").wiiContinuousScan.value_or(false));
    Require(Parse("[vr]\nadaptive_resolution = true\n").vrAdaptiveResolution);
    const auto stick=Parse("[vr]\nstick_deadzone = 0.2\nstick_outer = 0.8\nstick_center_x = 0.1\n");
    Require(stick.vrStickCalibration.deadzone == 0.2f && stick.vrStickCalibration.outer == 0.8f);
    Require(stick.vrStickCalibration.center_x == 0.1f);
    Require(!Parse("[vr]\n").vrForceSteamVr);
    Require(Parse("[vr]\nforce_steamvr = true\n").vrForceSteamVr);
    Require(!Parse("[vr]\nforce_steamvr = false\n").vrForceSteamVr);
    // Edit controls: the Steam Frame tables. No section: the defaults.
    {
        using namespace mkw::vr::frame;
        const auto none = Parse("[vr]\n");
        Require(none.vrFrameGamepad == kGamepadDefaults && none.vrFrameRemote == kRemoteDefaults);
        // An old file (one key per button, its action, the buttons as printed) is converted into face
        // slots as By position has them: Y drifts (slot X), the right bumper does nothing, the triggers
        // keep their jobs, A (slot B) brakes; Wii Remote X (slot Y) is Wii 1 and Menu, left alone, Plus.
        const auto old = Parse("[vr_frame_gamepad]\ny = \"drift\"\nright_bumper = \"none\"\n"
                               "[vr_frame_wii_remote]\nx = \"1\"\n");
        Require(old.vrFrameGamepad[static_cast<size_t>(Target::R)] == Bit(Button::X));
        Require(old.vrFrameGamepad[static_cast<size_t>(Target::X)] == 0);
        Require(old.vrFrameGamepad[static_cast<size_t>(Target::A)] == (Bit(Button::B) | Bit(Button::RightTrigger)));
        Require(old.vrFrameGamepad[static_cast<size_t>(Target::B)] == (Bit(Button::A) | Bit(Button::LeftTrigger)));
        Require(old.vrFrameRemote[static_cast<size_t>(Target::One)] == Bit(Button::Y));
        Require(old.vrFrameRemote[static_cast<size_t>(Target::Plus)] == Bit(Button::Menu));
        Require(old.vrFrameRemote[static_cast<size_t>(Target::B)] == Bit(Button::RightTrigger));
        // An old file that changed nothing: today's defaults.
        const auto same = Parse("[vr_frame_gamepad]\na = \"accelerate\"\nmenu = \"pause\"\n"
                                "[vr_frame_wii_remote]\na = \"a\"\nb = \"c\"\n");
        Require(same.vrFrameGamepad == kGamepadDefaults && same.vrFrameRemote == kRemoteDefaults);
        // The new layout, as SetVrFrameTable writes it; old keys next to it are ignored.
        const auto now = Parse("[vr_frame_gamepad]\ny = \"drift\"\ngc_a = [\"x\"]\ngc_r = []\n"
                               "[vr_frame_wii_remote]\nwii_plus = []\nnunchuk_c = [\"menu\", \"b\"]\n");
        Require(now.vrFrameGamepad[static_cast<size_t>(Target::A)] == Bit(Button::X));
        Require(now.vrFrameGamepad[static_cast<size_t>(Target::R)] == 0);
        Require(now.vrFrameGamepad[static_cast<size_t>(Target::X)] == 0);
        Require(now.vrFrameGamepad[static_cast<size_t>(Target::L)] == Bit(Button::LeftTrigger));
        Require(now.vrFrameRemote[static_cast<size_t>(Target::Plus)] == 0);
        Require(now.vrFrameRemote[static_cast<size_t>(Target::C)] == (Bit(Button::Menu) | Bit(Button::B)));
        Require(now.vrFrameRemote[static_cast<size_t>(Target::B)] == Bit(Button::RightTrigger));
        Require(now.vrFrameRemote[static_cast<size_t>(Target::Shake)] == Bit(Button::RightBumper));
        Require(SourcesToToml(now.vrFrameRemote[static_cast<size_t>(Target::C)]) == "[\"b\", \"menu\"]");
        // Face buttons: By position unless the file says by label; the tables are read the same either way.
        Require(none.vrFaceButtons == Face::Position);
        Require(Parse("[vr]\nface_buttons = \"bogus\"\n").vrFaceButtons == Face::Position);
        const auto label = Parse("[vr]\nface_buttons = \"label\"\n"
                                 "[vr_frame_gamepad]\ny = \"drift\"\ngc_a = [\"x\"]\ngc_r = []\n"
                                 "[vr_frame_wii_remote]\nwii_plus = []\nnunchuk_c = [\"menu\", \"b\"]\n");
        Require(label.vrFaceButtons == Face::Label);
        Require(label.vrFrameGamepad == now.vrFrameGamepad && label.vrFrameRemote == now.vrFrameRemote);
        const auto labelOld = Parse("[vr]\nface_buttons = \"label\"\n[vr_frame_gamepad]\ny = \"drift\"\n");
        Require(labelOld.vrFrameGamepad == Parse("[vr_frame_gamepad]\ny = \"drift\"\n").vrFrameGamepad);
        // One button on two controls (issue #2): slot B brakes and presses D-pad down, both kept.
        const auto shared = Parse("[vr_frame_wii_remote]\nwii_b = [\"b\", \"right_trigger\"]\n"
                                  "wii_dpad_down = [\"b\", \"dpad_down\"]\n");
        Require(shared.vrFrameRemote[static_cast<size_t>(Target::B)] == (Bit(Button::B) | Bit(Button::RightTrigger)));
        Require(shared.vrFrameRemote[static_cast<size_t>(Target::DpadDown)] == (Bit(Button::B) | Bit(Button::DpadDown)));
        // Share buttons: off unless the file says so.
        Require(!none.vrShareButtons);
        Require(Parse("[vr]\nshare_buttons = true\n").vrShareButtons);
    }
    return 0;
}
