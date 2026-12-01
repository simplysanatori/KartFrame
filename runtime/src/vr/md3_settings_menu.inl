// The Material 3 settings menu (md3/settings_menu.h): the same tabs on the headset panel and in the
// desktop's F10 window. Every row calls the same setters as the ImGui menus above, so the config keys
// are the same. KARTFRAME_LEGACY_MENU=1 brings back the ImGui menus (the F10 bar and the old panel).
// Included into settings_overlay.cpp's anonymous namespace, after the ImGui menus it reuses.

using Md3Row = kf::md3::Row;
using Md3Tab = kf::md3::Tab;
namespace Md3Icon = kf::md3::Icon;

bool LegacyMenu() {
    static const bool legacy = [] {
        const char* value = std::getenv("KARTFRAME_LEGACY_MENU");
        return value != nullptr && value[0] == '1';
    }();
    return legacy;
}

// One menu per surface: the canvas, its texture and the page shown instead of it.
struct Md3Surface {
    std::unique_ptr<kf::md3::SettingsMenu> menu;
    ImTextureID texture = 0;
    bool failed = false;   // no texture (the SDL renderer): the ImGui menu is used
    bool advanced = false; // "Advanced mapping": the ImGui controller pages
};
Md3Surface g_md3Panel;
Md3Surface g_md3Desktop;
bool g_md3DeveloperOpen = false;
bool g_md3TuningOpen = false;
bool g_md3QuitAsked = false;

std::function<std::string(float)> Md3Format(const char* format) {
    return [format](float value) {
        char text[48];
        std::snprintf(text, sizeof(text), format, static_cast<double>(value));
        return std::string(text);
    };
}

std::string Md3Percent(float value) {
    return std::to_string(static_cast<int>(std::lround(value))) + "%";
}

Md3Row Md3Section(std::string label, bool* expanded = nullptr) {
    Md3Row row;
    row.kind = Md3Row::Kind::Section;
    row.label = std::move(label);
    row.expanded = expanded;
    return row;
}

Md3Row Md3Text(std::string label) {
    Md3Row row;
    row.kind = Md3Row::Kind::Text;
    row.label = std::move(label);
    return row;
}

Md3Row Md3Switch(std::string label, std::string support, std::function<bool()> get, std::function<void(bool)> set,
                 bool enabled = true) {
    Md3Row row;
    row.kind = Md3Row::Kind::Switch;
    row.label = std::move(label);
    row.support = std::move(support);
    row.get_bool = std::move(get);
    row.set_bool = std::move(set);
    row.enabled = enabled;
    return row;
}

Md3Row Md3Slider(std::string label, std::string support, float min, float max, float step,
                 std::function<float()> get, std::function<void(float)> set,
                 std::function<std::string(float)> format, bool enabled = true) {
    Md3Row row;
    row.kind = Md3Row::Kind::Slider;
    row.label = std::move(label);
    row.support = std::move(support);
    row.min = min;
    row.max = max;
    row.step = step;
    row.get_float = std::move(get);
    row.set_float = std::move(set);
    row.format = std::move(format);
    row.enabled = enabled;
    return row;
}

Md3Row Md3Choice(Md3Row::Kind kind, std::string label, std::string support, std::vector<std::string> options,
                 std::function<int()> get, std::function<void(int)> set, bool enabled = true) {
    Md3Row row;
    row.kind = kind;
    row.label = std::move(label);
    row.support = std::move(support);
    row.options = std::move(options);
    row.get_index = std::move(get);
    row.set_index = std::move(set);
    row.enabled = enabled;
    return row;
}

Md3Row Md3Segmented(std::string label, std::string support, std::vector<std::string> options,
                    std::function<int()> get, std::function<void(int)> set, bool enabled = true) {
    return Md3Choice(Md3Row::Kind::Segmented, std::move(label), std::move(support), std::move(options),
                     std::move(get), std::move(set), enabled);
}

Md3Row Md3Menu(std::string label, std::string support, std::vector<std::string> options, std::function<int()> get,
               std::function<void(int)> set, bool enabled = true) {
    return Md3Choice(Md3Row::Kind::Menu, std::move(label), std::move(support), std::move(options), std::move(get),
                     std::move(set), enabled);
}

Md3Row Md3Button(std::string label, char32_t icon, std::function<void()> action,
                 kf::md3::ButtonStyle style = kf::md3::ButtonStyle::Tonal, std::string support = {},
                 bool enabled = true) {
    Md3Row row;
    row.kind = Md3Row::Kind::Button;
    row.label = std::move(label);
    row.icon = icon;
    row.action = std::move(action);
    row.style = style;
    row.support = std::move(support);
    row.enabled = enabled;
    return row;
}

std::function<void(float)> Md3VrSetting(const char* key, float RuntimeUserConfig::*field) {
    return [key, field](float value) {
        RuntimeConfigFile::Mutable().*field = value;
        RuntimeConfigFile::WriteSetting("vr", key, std::to_string(value));
    };
}

void Md3SetRaceView(int index) {
    g_vrRaceView = index;
    const auto view = static_cast<RuntimeConfigFile::VrRaceView>(g_vrRaceView);
    g_vrFlatScreen = view == RuntimeConfigFile::VrRaceView::FlatScreen;
    RuntimeConfigFile::SetVrRaceView(view);
    mkw::vr::MkwVRPolicySetImmersiveRaces(!g_vrFlatScreen);
    mkw::vr::OpenXRSetImmersiveWindow(view == RuntimeConfigFile::VrRaceView::ImmersiveWindow);
    mkw::vr::MkwVRFirstPersonApplyConfiguredSettings();
}

void Md3SetCamera(mkw::vr::CameraMode mode) {
    mkw::vr::MkwVRSetCameraMode(mode);
    g_vrFirstPerson = mode == mkw::vr::CameraMode::FirstPerson;
}

const std::vector<std::string> kMd3Cameras{"Original", "First person", "Diorama"};

Md3Tab Md3RaceTab(bool desktop) {
    Md3Tab tab{"Race", Md3Icon::kSportsMotorsports, "Race", {}};
    auto& rows = tab.rows;
    const auto xrError = mkw::vr::OpenXRLastError();
    if (!xrError.empty()) {
        rows.push_back(Md3Text("OpenXR unavailable: " + xrError + ". Playing on the desktop."));
    }
    rows.push_back(Md3Segmented(
        "Race view",
        g_vrFlatScreen ? "Races play on the menu screen through the game's own camera."
        : g_vrRaceView == static_cast<int>(RuntimeConfigFile::VrRaceView::ImmersiveWindow)
            ? "The stereo race, seen through a window where the menu screen sits."
            : "Races all around you in stereo.",
        {"Immersive", "Window", "Flat screen"}, [] { return g_vrRaceView; }, Md3SetRaceView));
    // Outside a race (and in its intro) the next race starts with the default camera anyway.
    const bool raceStarted = !mkw::vr::MkwVRRaceIntroActive();
    rows.push_back(Md3Segmented(
        "Race camera",
        g_vrFlatScreen ? "Flat screen uses the game's own camera."
        : raceStarted  ? "This race's camera."
                       : "Races start with the default camera. Change it here during a race.",
        kMd3Cameras, [] { return static_cast<int>(mkw::vr::MkwVRGetChosenCameraMode()); },
        [](int i) { Md3SetCamera(static_cast<mkw::vr::CameraMode>(i)); }, !g_vrFlatScreen && raceStarted));
    rows.push_back(Md3Menu(
        "Default camera", "The camera each race starts with.", kMd3Cameras,
        [] { return RuntimeConfigFile::Get().vrDefaultCamera; },
        [](int i) {
            if (RuntimeConfigFile::WriteSetting("vr", "default_camera", std::to_string(i)))
                RuntimeConfigFile::Mutable().vrDefaultCamera = i;
        },
        !g_vrFlatScreen));
    rows.push_back(Md3Switch(
        "Right stick click cycles cameras", "", [] { return g_vrFirstPersonToggleClick; },
        [](bool v) {
            g_vrFirstPersonToggleClick = v;
            RuntimeConfigFile::SetVrFirstPersonToggleClick(v);
        },
        !g_vrFlatScreen));
    rows.push_back(Md3Switch(
        "Race HUD on left hand", "The cockpit keeps the HUD in front of the seat.",
        [] { return RuntimeConfigFile::Get().vrHandHud; },
        [](bool v) {
            RuntimeConfigFile::Mutable().vrHandHud = v;
            RuntimeConfigFile::WriteSetting("vr", "hand_hud", v ? "true" : "false");
        },
        !g_vrFlatScreen));
    const bool windowView = g_vrRaceView == static_cast<int>(RuntimeConfigFile::VrRaceView::ImmersiveWindow);
    rows.push_back(Md3Switch(
        "2D layer on a virtual screen",
        windowView ? "The immersive window always carries the race HUD." : "The race HUD on a screen ahead of the kart.",
        [] { return g_vrHudVirtualScreen; },
        [](bool v) {
            g_vrHudVirtualScreen = v;
            ApplyVrHudVirtualScreen();
            RuntimeConfigFile::SetVrHudVirtualScreen(v);
        },
        !g_vrFlatScreen && !windowView));
    rows.push_back(Md3Slider(
        "Lean back", "Tilts the view back with you when you play reclined.",
        -RuntimeConfigFile::kVrLeanBackDegreesLimit, RuntimeConfigFile::kVrLeanBackDegreesLimit, 1.0f,
        [] { return g_vrLeanBackDegrees; },
        [](float v) {
            g_vrLeanBackDegrees = v;
            mkw::vr::OpenXRSetLeanBackDegrees(v);
            RuntimeConfigFile::SetVrLeanBackDegrees(v);
        },
        Md3Format("%.0f°"), !g_vrFlatScreen));
    rows.push_back(Md3Button("Recenter view", Md3Icon::kRecenter, [] { mkw::vr::OpenXRRequestRecenter(); }));
    if (desktop) {
        const char* name =
            g_vrRecenterScancode == SDL_SCANCODE_UNKNOWN ? nullptr : SDL_GetScancodeName(g_vrRecenterScancode);
        rows.push_back(Md3Button(g_vrRecenterRebinding ? std::string("Press a key (Esc cancels)")
                                                       : std::string("Recenter key: ") +
                                                             ((name && *name) ? name : "none"),
                                 0, [] { g_vrRecenterRebinding = !g_vrRecenterRebinding; },
                                 kf::md3::ButtonStyle::Tonal, "Backspace removes the key."));
    }
    return tab;
}

Md3Tab Md3DioramaTab() {
    Md3Tab tab{"Diorama", Md3Icon::kViewInAr, "Diorama", {}};
    auto& rows = tab.rows;
    const bool diorama = mkw::vr::MkwVRGetChosenCameraMode() == mkw::vr::CameraMode::Far;
    if (g_vrFlatScreen) {
        rows.push_back(Md3Text("Flat screen races use the game's own camera, so Diorama does not apply."));
    } else if (!diorama) {
        rows.push_back(Md3Text("The race camera is " +
                               kMd3Cameras[static_cast<size_t>(mkw::vr::MkwVRGetChosenCameraMode())] +
                               ". These settings shape the Diorama camera."));
        if (!mkw::vr::MkwVRRaceIntroActive()) {
            rows.push_back(Md3Button("Use Diorama camera", Md3Icon::kViewInAr,
                                     [] { Md3SetCamera(mkw::vr::CameraMode::Far); }, kf::md3::ButtonStyle::Filled));
        } else {
            rows.push_back(Md3Button("Start races with Diorama", Md3Icon::kViewInAr,
                                     [] {
                                         if (RuntimeConfigFile::WriteSetting("vr", "default_camera", "2"))
                                             RuntimeConfigFile::Mutable().vrDefaultCamera = 2;
                                     },
                                     kf::md3::ButtonStyle::Filled, "Sets the default camera."));
        }
    }
    rows.push_back(Md3Slider("Distance", "", 200.0f, 5000.0f, 50.0f,
                             [] { return RuntimeConfigFile::Get().vrDioramaDistance; },
                             Md3VrSetting("diorama_distance", &RuntimeUserConfig::vrDioramaDistance), Md3Format("%.0f"),
                             !g_vrFlatScreen));
    rows.push_back(Md3Slider("Height", "", 50.0f, 4000.0f, 50.0f,
                             [] { return RuntimeConfigFile::Get().vrDioramaHeight; },
                             Md3VrSetting("diorama_height", &RuntimeUserConfig::vrDioramaHeight), Md3Format("%.0f"),
                             !g_vrFlatScreen));
    rows.push_back(Md3Slider("World scale", "Higher makes the track smaller.", 50.0f, 2000.0f, 10.0f,
                             [] { return RuntimeConfigFile::Get().vrDioramaUnitsPerMeter; },
                             Md3VrSetting("diorama_units_per_meter", &RuntimeUserConfig::vrDioramaUnitsPerMeter),
                             Md3Format("%.0f"), !g_vrFlatScreen));
    rows.push_back(Md3Button(
        "Reset Diorama", Md3Icon::kRestartAlt,
        [] {
            auto& config = RuntimeConfigFile::Mutable();
            config.vrDioramaDistance = 1200;
            config.vrDioramaHeight = 900;
            config.vrDioramaUnitsPerMeter = 500;
            RuntimeConfigFile::WriteSetting("vr", "diorama_distance", "1200");
            RuntimeConfigFile::WriteSetting("vr", "diorama_height", "900");
            RuntimeConfigFile::WriteSetting("vr", "diorama_units_per_meter", "500");
        },
        kf::md3::ButtonStyle::Text, {}, !g_vrFlatScreen));
    return tab;
}

void Md3ResetFirstPerson() {
    RuntimeConfigFile::SetVrBodyIk(true);
    RuntimeConfigFile::SetVrBodyIkHandsOnly(false);
    RuntimeConfigFile::SetVrFirstPersonFollowVehicleMotion(RuntimeConfigFile::kVrFirstPersonFollowVehicleMotionDefault);
    RuntimeConfigFile::SetVrFirstPersonMotionLevel(static_cast<int>(mkw::vr::FirstPersonMotionLevel::Safe));
    g_vrFirstPersonSeat = 0;
    g_vrCockpitUnitsPerMeter = RuntimeConfigFile::kVrCockpitUnitsPerMeterDefault;
    g_vrSteeringWheel = RuntimeConfigFile::kVrSteeringWheelDefault;
    g_vrNativeSteeringWheel = RuntimeConfigFile::kVrNativeSteeringWheelDefault;
    g_vrHandSteering = RuntimeConfigFile::kVrHandSteeringDefault;
    RuntimeConfigFile::SetVrFirstPersonSeat(RuntimeConfigFile::kVrFirstPersonSeatDefault);
    RuntimeConfigFile::SetVrCockpitUnitsPerMeter(g_vrCockpitUnitsPerMeter);
    RuntimeConfigFile::SetVrSteeringWheel(g_vrSteeringWheel);
    RuntimeConfigFile::SetVrNativeSteeringWheel(g_vrNativeSteeringWheel);
    RuntimeConfigFile::SetVrHandSteering(g_vrHandSteering);
    g_vrFirstPersonUnitsPerMeter = RuntimeConfigFile::kVrFirstPersonUnitsPerMeterDefault;
    g_vrFirstPersonHeadUp = RuntimeConfigFile::kVrFirstPersonHeadUpDefault;
    g_vrFirstPersonHeadForward = RuntimeConfigFile::kVrFirstPersonHeadForwardDefault;
    g_vrFirstPersonHeadRight = RuntimeConfigFile::kVrFirstPersonHeadRightDefault;
    g_vrFirstPersonHideDriver = RuntimeConfigFile::kVrFirstPersonHideDriverDefault;
    g_vrFirstPersonHiddenModel = RuntimeConfigFile::kVrFirstPersonHiddenModelDefault;
    g_vrFirstPersonRotation = VrFirstPersonRotationIndex(RuntimeConfigFile::kVrFirstPersonRotationDefault);
    RuntimeConfigFile::SetVrFirstPersonRotation(RuntimeConfigFile::kVrFirstPersonRotationDefault);
    RuntimeConfigFile::SetVrFirstPersonUnitsPerMeter(g_vrFirstPersonUnitsPerMeter);
    RuntimeConfigFile::SetVrFirstPersonHeadUpMeters(g_vrFirstPersonHeadUp);
    RuntimeConfigFile::SetVrFirstPersonHeadForwardMeters(g_vrFirstPersonHeadForward);
    RuntimeConfigFile::SetVrFirstPersonHeadRightMeters(g_vrFirstPersonHeadRight);
    RuntimeConfigFile::SetVrFirstPersonHideDriver(g_vrFirstPersonHideDriver);
    RuntimeConfigFile::SetVrFirstPersonHiddenModel(g_vrFirstPersonHiddenModel);
    mkw::vr::MkwVRFirstPersonApplyConfiguredSettings();
    ApplyVrHudVirtualScreen();
}

void Md3SetHeadOffset(float& field, float value) {
    field = value;
    RuntimeConfigFile::SetVrFirstPersonHeadUpMeters(g_vrFirstPersonHeadUp);
    RuntimeConfigFile::SetVrFirstPersonHeadForwardMeters(g_vrFirstPersonHeadForward);
    RuntimeConfigFile::SetVrFirstPersonHeadRightMeters(g_vrFirstPersonHeadRight);
    mkw::vr::MkwVRFirstPersonApplyConfiguredSettings();
}

Md3Tab Md3FirstPersonTab() {
    Md3Tab tab{"First Person", Md3Icon::kAirlineSeatReclineNormal, "First Person", {}};
    auto& rows = tab.rows;
    const bool on = !g_vrFlatScreen;
    const bool cockpit = g_vrFirstPersonSeat == 0;
    const bool follow = RuntimeConfigFile::VrFirstPersonFollowVehicleMotion();
    if (!on) rows.push_back(Md3Text("Flat screen races use the game's own camera, so these do not apply."));
    rows.push_back(Md3Segmented(
        "Seat", cockpit ? "At the driver's own eyes, behind the wheel, life-size." : "Placed by the scale and offsets below.",
        {"Cockpit", "Custom"}, [] { return g_vrFirstPersonSeat; },
        [](int i) {
            g_vrFirstPersonSeat = i;
            RuntimeConfigFile::SetVrFirstPersonSeat(kVrFirstPersonSeatNames[static_cast<size_t>(i)]);
            mkw::vr::MkwVRFirstPersonApplyConfiguredSettings();
            ApplyVrHudVirtualScreen();
        },
        on));
    if (cockpit) {
        rows.push_back(Md3Slider(
            "Cockpit scale", "100 is life-size for an average driver. Higher shrinks the world.",
            RuntimeConfigFile::kVrCockpitUnitsPerMeterMin, RuntimeConfigFile::kVrCockpitUnitsPerMeterMax, 1.0f,
            [] { return g_vrCockpitUnitsPerMeter; },
            [](float v) {
                g_vrCockpitUnitsPerMeter = v;
                RuntimeConfigFile::SetVrCockpitUnitsPerMeter(v);
                mkw::vr::MkwVRFirstPersonApplyConfiguredSettings();
                ApplyVrHudVirtualScreen();
            },
            Md3Format("%.0f"), on));
        rows.push_back(Md3Switch("Follow vehicle motion", "", [] { return RuntimeConfigFile::VrFirstPersonFollowVehicleMotion(); },
                                 [](bool v) {
                                     RuntimeConfigFile::SetVrFirstPersonFollowVehicleMotion(v);
                                     mkw::vr::MkwVRFirstPersonApplyConfiguredSettings();
                                 },
                                 on));
        if (follow) {
            rows.push_back(Md3Segmented(
                "Vehicle motion detail", "Safe eases into slopes and ignores small bumps. Full follows impacts and tricks.",
                {"Safe", "Tilt", "Tilt + side", "Full"},
                [] {
                    const int saved = RuntimeConfigFile::VrFirstPersonMotionLevel();
                    return saved == 4 ? 0 : saved;
                },
                [](int i) {
                    RuntimeConfigFile::SetVrFirstPersonMotionLevel(i == 0 ? 4 : i);
                    mkw::vr::MkwVRFirstPersonApplyConfiguredSettings();
                },
                on));
        }
    } else {
        rows.push_back(Md3Slider("World units per metre", "About 10 reads life-size. Higher shrinks the world.", 1.0f,
                                 200.0f, 0.5f, [] { return g_vrFirstPersonUnitsPerMeter; },
                                 [](float v) {
                                     g_vrFirstPersonUnitsPerMeter = v;
                                     RuntimeConfigFile::SetVrFirstPersonUnitsPerMeter(v);
                                     mkw::vr::MkwVRFirstPersonApplyConfiguredSettings();
                                     ApplyVrHudVirtualScreen();
                                 },
                                 Md3Format("%.1f"), on));
        const float limit = RuntimeConfigFile::kVrFirstPersonHeadOffsetLimit;
        rows.push_back(Md3Slider("Head height", "", -limit, limit, 0.01f, [] { return g_vrFirstPersonHeadUp; },
                                 [](float v) { Md3SetHeadOffset(g_vrFirstPersonHeadUp, v); }, Md3Format("%.2f m"), on));
        rows.push_back(Md3Slider("Head forward", "", -20.0f, 20.0f, 0.01f, [] { return g_vrFirstPersonHeadForward; },
                                 [](float v) { Md3SetHeadOffset(g_vrFirstPersonHeadForward, v); }, Md3Format("%.2f m"),
                                 on));
        rows.push_back(Md3Slider("Head sideways", "", -limit, limit, 0.01f, [] { return g_vrFirstPersonHeadRight; },
                                 [](float v) { Md3SetHeadOffset(g_vrFirstPersonHeadRight, v); }, Md3Format("%.2f m"),
                                 on));
    }
    const bool rotationLocked = cockpit && follow;
    rows.push_back(Md3Segmented(
        "View rotation",
        rotationLocked ? "Vehicle motion detail sets the cockpit's rotation." : "Yaw only keeps the horizon level.",
        {"Yaw only", "Yaw + Pitch", "Full"}, [] { return g_vrFirstPersonRotation; },
        [](int i) {
            g_vrFirstPersonRotation = i;
            RuntimeConfigFile::SetVrFirstPersonRotation(kVrFirstPersonRotationNames[static_cast<size_t>(i)]);
            mkw::vr::MkwVRFirstPersonApplyConfiguredSettings();
        },
        on && !rotationLocked));
    const bool bodyIk = RuntimeConfigFile::VrBodyIk();
    rows.push_back(Md3Switch("Character body IK", "Your character's body and hands follow the controllers.",
                             [] { return RuntimeConfigFile::VrBodyIk(); },
                             [](bool v) {
                                 RuntimeConfigFile::SetVrBodyIk(v);
                                 mkw::vr::MkwVRFirstPersonApplyConfiguredSettings();
                             },
                             on));
    rows.push_back(Md3Switch("Character hands only", "Hides the body and arms, keeping the tracked hands.",
                             [] { return RuntimeConfigFile::VrBodyIkHandsOnly(); },
                             [](bool v) {
                                 RuntimeConfigFile::SetVrBodyIkHandsOnly(v);
                                 mkw::vr::MkwVRFirstPersonApplyConfiguredSettings();
                             },
                             on && bodyIk));
    rows.push_back(Md3Menu(
        "Cockpit visibility", "Your own models only. Other racers are unaffected.",
        {"Show driver and vehicle", "Hide driver", "Hide driver and vehicle"},
        [] { return !g_vrFirstPersonHideDriver ? 0 : g_vrFirstPersonHiddenModel < 0 ? 2 : 1; },
        [](int i) {
            g_vrFirstPersonHideDriver = i != 0;
            g_vrFirstPersonHiddenModel = i == 2 ? -1 : RuntimeConfigFile::kVrFirstPersonHiddenModelDefault;
            RuntimeConfigFile::SetVrFirstPersonHiddenModel(g_vrFirstPersonHiddenModel);
            RuntimeConfigFile::SetVrFirstPersonHideDriver(g_vrFirstPersonHideDriver);
            mkw::vr::MkwVRFirstPersonApplyConfiguredSettings();
        },
        on && !(bodyIk && cockpit)));
    rows.push_back(Md3Button("Reset first-person defaults", Md3Icon::kRestartAlt, Md3ResetFirstPerson,
                             kf::md3::ButtonStyle::Text, {}, on));
    return tab;
}

Md3Row Md3TuningSlider(const char* label, float mkw::vr::WheelTuning::*field, float min, float max, float step,
                       const char* format) {
    return Md3Slider(label, "", min, max, step, [field] { return g_vrWheelTuning.*field; },
                     [field](float v) {
                         g_vrWheelTuning.*field = v;
                         RuntimeConfigFile::SetVrWheelTuning(g_vrWheelTuning);
                     },
                     Md3Format(format));
}

Md3Tab Md3SteeringTab() {
    Md3Tab tab{"Steering", Md3Icon::kDirectionsCar, "Steering", {}};
    auto& rows = tab.rows;
    const bool on = !g_vrFlatScreen;
    const bool cockpit = g_vrFirstPersonSeat == 0;
    if (!on) rows.push_back(Md3Text("Flat screen races do not use the cockpit's wheel or hand steering."));
    rows.push_back(Md3Switch("Turn the steering wheel",
                             cockpit ? "The kart's wheel or the bike's handlebar turns with your steering."
                                     : "Needs the Cockpit seat (First Person tab).",
                             [] { return g_vrSteeringWheel; },
                             [](bool v) {
                                 g_vrSteeringWheel = v;
                                 RuntimeConfigFile::SetVrSteeringWheel(v);
                                 mkw::vr::MkwVRFirstPersonApplyConfiguredSettings();
                             },
                             on && cockpit));
    rows.push_back(Md3Switch("Use the vehicle's own wheel", "Off draws a separate VR wheel instead.",
                             [] { return g_vrNativeSteeringWheel; },
                             [](bool v) {
                                 g_vrNativeSteeringWheel = v;
                                 RuntimeConfigFile::SetVrNativeSteeringWheel(v);
                                 mkw::vr::MkwVRFirstPersonApplyConfiguredSettings();
                             },
                             on && cockpit && g_vrSteeringWheel));
    rows.push_back(Md3Switch("Hand steering (by heurazy)", "Squeeze a grip near the wheel and turn it to steer.",
                             [] { return g_vrHandSteering; },
                             [](bool v) {
                                 g_vrHandSteering = v;
                                 RuntimeConfigFile::SetVrHandSteering(v);
                             },
                             on && cockpit));
    if (g_vrHandSteering && on && cockpit) {
        rows.push_back(Md3Section("Hand steering tuning", &g_md3TuningOpen));
        using T = mkw::vr::WheelTuning;
        rows.push_back(Md3TuningSlider("Kart full lock", &T::kartDegrees, RuntimeConfigFile::kVrWheelDegreesMin,
                                       RuntimeConfigFile::kVrWheelDegreesMax, 1.0f, "%.0f°"));
        rows.push_back(Md3TuningSlider("Bike full lock", &T::bikeDegrees, RuntimeConfigFile::kVrWheelDegreesMin,
                                       RuntimeConfigFile::kVrWheelDegreesMax, 1.0f, "%.0f°"));
        rows.push_back(Md3TuningSlider("Grab reach", &T::grabDistance, RuntimeConfigFile::kVrWheelGrabDistanceMin,
                                       RuntimeConfigFile::kVrWheelGrabDistanceMax, 0.01f, "%.2f m"));
        rows.push_back(Md3TuningSlider("Grab assist", &T::grabAssist, RuntimeConfigFile::kVrWheelGrabAssistMin,
                                       RuntimeConfigFile::kVrWheelGrabAssistMax, 0.05f, "%.2f"));
        rows.push_back(Md3TuningSlider("Response", &T::response, RuntimeConfigFile::kVrWheelResponseMin,
                                       RuntimeConfigFile::kVrWheelResponseMax, 0.05f, "%.2f"));
        rows.push_back(Md3TuningSlider("Tracking-loss grace", &T::trackingGrace,
                                       RuntimeConfigFile::kVrWheelTrackingGraceMin,
                                       RuntimeConfigFile::kVrWheelTrackingGraceMax, 0.01f, "%.2f s"));
        rows.push_back(Md3Switch("Grab and release haptic feedback", "", [] { return g_vrWheelTuning.haptics; },
                                 [](bool v) {
                                     g_vrWheelTuning.haptics = v;
                                     RuntimeConfigFile::SetVrWheelTuning(g_vrWheelTuning);
                                 }));
        rows.push_back(Md3Button("Reset hand steering tuning", Md3Icon::kRestartAlt,
                                 [] {
                                     g_vrWheelTuning = {};
                                     RuntimeConfigFile::SetVrWheelTuning(g_vrWheelTuning);
                                 },
                                 kf::md3::ButtonStyle::Text));
    }
    return tab;
}

void Md3SetRumble(bool v) {
    g_rumbleEnabled = v;
    PAD_HLE_SetRumbleEnabled(v);
    RuntimeConfigFile::SetRumbleEnabled(v);
    if (!v) {
        constexpr std::array<uint32_t, PAD_MAX_CONTROLLERS> stopAll{
            PAD_MOTOR_STOP_HARD, PAD_MOTOR_STOP_HARD, PAD_MOTOR_STOP_HARD, PAD_MOTOR_STOP_HARD,
        };
        PADControlAllMotors(stopAll.data());
        mkw::vr::OpenXRSetWiiRemoteRumble(false);
    }
}

std::function<void(bool)> Md3VrBool(const char* key, bool& field) {
    bool* target = &field;
    return [key, target](bool v) {
        *target = v;
        RuntimeConfigFile::WriteSetting("vr", key, v ? "true" : "false");
    };
}

Md3Tab Md3ControlsTab(Md3Surface& surface) {
    Md3Tab tab{"Controls", Md3Icon::kStadiaController, "Controls", {}};
    auto& rows = tab.rows;
    auto& config = RuntimeConfigFile::Mutable();
    rows.push_back(Md3Segmented(
        "VR controllers",
        g_vrControllerMode == 0 ? "Right is the Wii Remote, with a pointer; left is the Nunchuk."
                                : "The VR driving controls, with hand steering, tricks on X and items on Y.",
        {"Wii Remote + Nunchuk", "Gamepad"}, [] { return g_vrControllerMode; },
        [](int i) {
            g_vrControllerMode = i;
            mkw::vr::OpenXRSetControllerMode(static_cast<mkw::vr::OpenXRControllerMode>(i));
            RuntimeConfigFile::SetVrControllerMode(kVrControllerModeNames[static_cast<size_t>(i)]);
        }));
    rows.push_back(Md3Switch("Swap item and trick", "", [] { return RuntimeConfigFile::Get().vrButtonMapping.swapItemTrick; },
                             Md3VrBool("swap_item_trick", config.vrButtonMapping.swapItemTrick)));
    rows.push_back(Md3Switch("Swap cockpit drift and brake", "",
                             [] { return RuntimeConfigFile::Get().vrButtonMapping.swapCockpitDriftBrake; },
                             Md3VrBool("swap_cockpit_drift_brake", config.vrButtonMapping.swapCockpitDriftBrake)));
    rows.push_back(Md3Switch("Controller vibration", "Every port.", [] { return g_rumbleEnabled; }, Md3SetRumble));
    rows.push_back(Md3Section("Left stick"));
    rows.push_back(Md3Slider("Deadzone", "", 0.0f, 0.4f, 0.01f,
                             [] { return RuntimeConfigFile::Get().vrStickCalibration.deadzone; },
                             [](float v) {
                                 RuntimeConfigFile::Mutable().vrStickCalibration.deadzone = v;
                                 RuntimeConfigFile::WriteSetting("vr", "stick_deadzone", std::to_string(v));
                             },
                             Md3Format("%.2f")));
    rows.push_back(Md3Slider("Outer range", "", 0.6f, 1.0f, 0.01f,
                             [] { return RuntimeConfigFile::Get().vrStickCalibration.outer; },
                             [](float v) {
                                 RuntimeConfigFile::Mutable().vrStickCalibration.outer = v;
                                 RuntimeConfigFile::WriteSetting("vr", "stick_outer", std::to_string(v));
                             },
                             Md3Format("%.2f")));
    char centre[96];
    std::snprintf(centre, sizeof(centre), "Let go of the left stick first. Centre now %+.2f, %+.2f.",
                  static_cast<double>(config.vrStickCalibration.center_x),
                  static_cast<double>(config.vrStickCalibration.center_y));
    rows.push_back(Md3Button("Calibrate centre", 0,
                             [] {
                                 auto& stick = RuntimeConfigFile::Mutable().vrStickCalibration;
                                 const auto controls = mkw::vr::OpenXRReadPortControls();
                                 stick.center_x = std::clamp(controls.raw_steering_x, -.3f, .3f);
                                 stick.center_y = std::clamp(controls.raw_steering_y, -.3f, .3f);
                                 RuntimeConfigFile::WriteSetting("vr", "stick_center_x", std::to_string(stick.center_x));
                                 RuntimeConfigFile::WriteSetting("vr", "stick_center_y", std::to_string(stick.center_y));
                             },
                             kf::md3::ButtonStyle::Tonal, centre));
    rows.push_back(Md3Section("Wii Remotes"));
    rows.push_back(Md3Switch("Use Wii Remotes and Wii U Pro Controllers", "Needs restart. Off for a Mayflash DolphinBar.",
                             [] { return g_wiiRemotesEnabled; },
                             [](bool v) {
                                 g_wiiRemotesEnabled = v;
                                 RuntimeConfigFile::SetWiiRemotesEnabled(v);
                             }));
    rows.push_back(Md3Switch("Keep scanning for Wii Remotes", "Every 2 seconds while none is connected. May stutter.",
                             [] { return g_wiiContinuousScan; },
                             [](bool v) {
                                 g_wiiContinuousScan = v;
                                 RuntimeConfigFile::SetWiiContinuousScanEnabled(v);
                             }));
    rows.push_back(Md3Button("Rescan now", 0, [] { WiiRemoteInput::RescanNow(); }, kf::md3::ButtonStyle::Tonal,
                             WiiRemoteInput::IsScanning()
                                 ? "Scanning (" + std::to_string(WiiRemoteInput::ScanCount()) +
                                       " so far): press 1+2 on the remote."
                                 : std::string("Not scanning."),
                             g_wiiRemotesEnabled));
    rows.push_back(Md3Section("Mapping"));
    Md3Surface* target = &surface;
    rows.push_back(Md3Button("Advanced mapping", Md3Icon::kChevronRight, [target] { target->advanced = true; },
                             kf::md3::ButtonStyle::Tonal,
                             "Gamepad buttons, keyboard, USB wheel and the Wii Remote accelerometer."));
    return tab;
}

int Md3ResolutionIndex() {
    for (size_t i = 0; i < kResolutions.size(); ++i) {
        if (std::fabs(kResolutions[i].scale - g_resolutionScale) < 0.001f) return static_cast<int>(i);
    }
    return -1;
}

Md3Tab Md3DisplayTab() {
    Md3Tab tab{"Display", Md3Icon::kTv, "Display", {}};
    auto& rows = tab.rows;
    std::vector<std::string> resolutions;
    for (const auto& item : kResolutions) resolutions.emplace_back(item.label);
    rows.push_back(Md3Menu("Resolution", IsHighFrameRateMode() ? "6x and 8x are off with desktop frame interpolation." : "",
                           resolutions, Md3ResolutionIndex, [](int i) {
                               const float scale = kResolutions[static_cast<size_t>(i)].scale;
                               if (IsHighFrameRateMode() && IsHighResolutionScale(scale)) return;
                               SetResolutionScale(scale);
                           }));
    rows.push_back(Md3Slider("Resolution per eye", "Needs restart.", 0.25f, 2.0f, 0.05f,
                             [] { return RuntimeConfigFile::VrRenderScale(); },
                             [](float v) {
                                 if (RuntimeConfigFile::WriteSetting("vr", "render_scale", std::to_string(v)))
                                     RuntimeConfigFile::Mutable().vrRenderScale = v;
                             },
                             Md3Format("%.2fx")));
    rows.push_back(Md3Switch("Adaptive resolution (experimental)", "Internal resolution between 70 and 100 percent.",
                             [] { return RuntimeConfigFile::Get().vrAdaptiveResolution; },
                             Md3VrBool("adaptive_resolution", RuntimeConfigFile::Mutable().vrAdaptiveResolution)));
#ifndef __ANDROID__
    rows.push_back(Md3Segmented("VR frame interpolation (experimental)",
                                "Auto matches the headset. The game stays at 60 Hz.",
                                {"Off", "Auto", "72", "90", "120"}, [] { return g_vrFrameInterpolationMode; },
                                [](int i) {
                                    g_vrFrameInterpolationMode = i;
                                    const auto target = kVrInterpolationFps[static_cast<size_t>(i)];
                                    mkw::vr::OpenXRSetFrameInterpolationFps(target);
                                    RuntimeConfigFile::SetVrFrameInterpolationFps(target);
                                }));
    rows.push_back(Md3Segmented("Desktop frame interpolation (experimental)", "", {"Off", "120 FPS", "180 FPS"},
                                [] { return g_frameInterpolationMode; },
                                [](int i) {
                                    g_frameInterpolationMode = i;
                                    const uint32_t targetFps = kFrameInterpolationTargetFps[static_cast<size_t>(i)];
                                    aurora_set_frame_interpolation_fps(targetFps);
                                    RuntimeConfigFile::SetFrameInterpolationFps(targetFps);
                                    LimitResolutionForFrameRate();
                                    if (aurora_get_display_mode() == AURORA_DISPLAY_MODE_EXCLUSIVE)
                                        aurora_set_display_mode(AURORA_DISPLAY_MODE_EXCLUSIVE);
                                }));
#endif
    rows.push_back(Md3Menu("Desktop view", "What the desktop window shows while the headset runs.",
                           {kVrMirrorViewLabels.begin(), kVrMirrorViewLabels.end()}, [] { return g_vrMirrorView; },
                           [](int i) {
                               g_vrMirrorView = i;
                               aurora_set_stereo_mirror_view(static_cast<AuroraStereoMirrorView>(i));
                               RuntimeConfigFile::SetVrMirrorView(kVrMirrorViewNames[static_cast<size_t>(i)]);
                           }));
    rows.push_back(Md3Menu("Display mode", "", {"Windowed", "Borderless fullscreen", "Exclusive fullscreen"},
                           [] { return static_cast<int>(aurora_get_display_mode()); },
                           [](int i) {
                               const auto mode = static_cast<AuroraDisplayMode>(i);
                               aurora_set_display_mode(mode);
                               const AuroraDisplayMode active = aurora_get_display_mode();
                               g_displayMode = static_cast<int>(active);
                               if (active == mode)
                                   RuntimeConfigFile::SetDisplayMode(std::string(kDisplayModeConfigNames[static_cast<size_t>(i)]));
                           }));
    rows.push_back(Md3Segmented("Menu shader quality", "", {"Off", "Low", "Balanced", "High"},
                                [] { return RuntimeConfigFile::Get().vrMenuShaderQuality; },
                                [](int i) {
                                    RuntimeConfigFile::Mutable().vrMenuShaderQuality = i;
                                    RuntimeConfigFile::WriteSetting("vr", "menu_shader_quality", std::to_string(i));
                                    aurora_set_vr_menu_shader_quality(i);
                                }));
    rows.push_back(Md3Switch("Show FPS", "", [] { return g_showFps; }, [](bool v) {
        g_showFps = v;
        RuntimeConfigFile::SetShowFps(v);
    }));
    rows.push_back(Md3Switch("Disable bloom", "Applies from the next scene.",
                             [] { return (g_disabledPostProcessingPaths & RuntimeConfigFile::kPostProcessingBloomPath) != 0; },
                             [](bool v) {
                                 if (v) g_disabledPostProcessingPaths |= RuntimeConfigFile::kPostProcessingBloomPath;
                                 else g_disabledPostProcessingPaths &= ~RuntimeConfigFile::kPostProcessingBloomPath;
                                 RuntimeGameGraphicsOptions::SetDisabledPostProcessingPaths(g_disabledPostProcessingPaths);
                                 RuntimeConfigFile::SetDisabledPostProcessingPaths(g_disabledPostProcessingPaths);
                             }));
    rows.push_back(Md3Switch("Skip draws while shaders compile", "", [] { return g_skipUnreadyPipelines; }, [](bool v) {
        g_skipUnreadyPipelines = v;
        aurora_set_skip_unready_pipelines(v);
        RuntimeConfigFile::SetSkipUnreadyPipelines(v);
    }));
    rows.push_back(Md3Switch("Disable copy filter", "", [] { return g_disableCopyFilter; }, [](bool v) {
        g_disableCopyFilter = v;
        aurora_set_disable_copy_filter(v);
        RuntimeConfigFile::SetDisableCopyFilter(v);
    }));
#if defined(__ANDROID__)
    rows.push_back(Md3Switch("Passthrough around the menu screen", "", [] { return g_vrPassthrough; }, [](bool v) {
        g_vrPassthrough = v;
        mkw::vr::OpenXRSetPassthrough(v);
        RuntimeConfigFile::SetVrPassthrough(v);
    }));
    rows.push_back(Md3Segmented("Foveated rendering", "", {kVrFoveationLabels.begin(), kVrFoveationLabels.end()},
                                [] { return static_cast<int>(aurora_get_stereo_foveation()); },
                                [](int i) {
                                    g_vrFoveation = i;
                                    aurora_set_stereo_foveation(static_cast<uint32_t>(i));
                                    RuntimeConfigFile::SetVrFoveation(
                                        std::string(RuntimeConfigFile::kVrFoveationLevels[static_cast<size_t>(i)]));
                                }));
#endif
#if defined(_WIN32)
    rows.push_back(Md3Switch("Use SteamVR", "Needs restart.", [] { return RuntimeConfigFile::Get().vrForceSteamVr; },
                             Md3VrBool("force_steamvr", RuntimeConfigFile::Mutable().vrForceSteamVr)));
#endif
    return tab;
}

std::function<void(float)> Md3Volume(int& percent, void (*apply)(float), void (*save)(float)) {
    int* target = &percent;
    return [target, apply, save](float v) {
        *target = static_cast<int>(std::lround(v));
        const float volume = static_cast<float>(*target) / 100.0f;
        apply(volume);
        save(volume);
    };
}

Md3Tab Md3AudioTab(bool desktop) {
    Md3Tab tab{"Audio", Md3Icon::kVolumeUp, "Audio", {}};
    auto& rows = tab.rows;
    rows.push_back(Md3Slider("Master", "", 0, 100, 1, [] { return static_cast<float>(g_audioVolumePercent); },
                             Md3Volume(g_audioVolumePercent, [](float v) { AudioBackend::Instance().SetMasterVolume(v); },
                                       [](float v) { RuntimeConfigFile::SetAudioVolume(v); }),
                             Md3Percent));
    rows.push_back(Md3Slider("Music", "", 0, 100, 1, [] { return static_cast<float>(g_musicVolumePercent); },
                             Md3Volume(g_musicVolumePercent, [](float v) { MusicAttenuation::SetMusicVolume(v); },
                                       [](float v) { RuntimeConfigFile::SetMusicVolume(v); }),
                             Md3Percent));
    rows.push_back(Md3Slider("Sound effects", "", 0, 100, 1, [] { return static_cast<float>(g_soundEffectsVolumePercent); },
                             Md3Volume(g_soundEffectsVolumePercent,
                                       [](float v) { MusicAttenuation::SetSoundEffectsVolume(v); },
                                       [](float v) { RuntimeConfigFile::SetSoundEffectsVolume(v); }),
                             Md3Percent));
    rows.push_back(Md3Slider("UI", "", 0, 100, 1, [] { return static_cast<float>(g_uiVolumePercent); },
                             Md3Volume(g_uiVolumePercent, [](float v) { MusicAttenuation::SetUiVolume(v); },
                                       [](float v) { RuntimeConfigFile::SetUiVolume(v); }),
                             Md3Percent));
    rows.push_back(Md3Slider("Voices", "", 0, 100, 1, [] { return static_cast<float>(g_voicesVolumePercent); },
                             Md3Volume(g_voicesVolumePercent, [](float v) { MusicAttenuation::SetVoicesVolume(v); },
                                       [](float v) { RuntimeConfigFile::SetVoicesVolume(v); }),
                             Md3Percent));
    rows.push_back(Md3Switch("Mute", "", [] { return g_audioMuted; }, [](bool v) {
        g_audioMuted = v;
        AudioBackend::Instance().SetMuted(v);
        RuntimeConfigFile::SetAudioMuted(v);
    }));
    if (desktop) {
        rows.push_back(Md3Button(std::string("Mute key: ") + KeyBindingName(g_muteHotkey), 0,
                                 [] { BeginRebind(RebindKind::MuteHotkey, 0, "Mute shortcut"); }));
    }
    std::string mediaState;
    if (g_attenuateMusicWhenMediaPlays) {
        mediaState = MusicAttenuation::IsExternalMediaPlaying()                 ? "Other media is playing; game music is muted."
                     : !MusicAttenuation::IsMediaControlInitializationComplete() ? "Waiting for media controls."
                     : !MusicAttenuation::IsMediaControlAvailable()             ? "Media controls are unavailable."
                                                                                : "No other media is playing.";
    }
    rows.push_back(Md3Switch("Mute game music while other media plays", mediaState,
                             [] { return g_attenuateMusicWhenMediaPlays; },
                             [](bool v) {
                                 g_attenuateMusicWhenMediaPlays = v;
                                 MusicAttenuation::SetEnabled(v);
                                 RuntimeConfigFile::SetAttenuateMusicWhenMediaPlays(v);
                             }));
    rows.push_back(Md3Switch("Mix audio on a worker thread", "Turn off if you suspect an audio problem.",
                             [] { return g_audioMixWorker; },
                             [](bool v) {
                                 g_audioMixWorker = v;
                                 AxDspHle::SetMixWorkerEnabled(v);
                                 RuntimeConfigFile::SetAudioMixWorker(v);
                             }));
    return tab;
}

std::function<void(float)> Md3StickCentre(const char* key, float mkw::vr::QuestStickCalibration::*field) {
    return [key, field](float v) {
        RuntimeConfigFile::Mutable().vrStickCalibration.*field = v;
        RuntimeConfigFile::WriteSetting("vr", key, std::to_string(v));
    };
}

Md3Tab Md3SystemTab(bool desktop) {
    Md3Tab tab{"System", Md3Icon::kSettings, "System", {}};
    auto& rows = tab.rows;
    rows.push_back(Md3Switch("Enable OpenXR VR", "Needs restart.", [] { return g_vrEnabled; }, [](bool v) {
        g_vrEnabled = v;
        RuntimeConfigFile::SetVrEnabled(v);
    }));
    if (desktop) {
        rows.push_back(Md3Switch("Show this menu in the headset", "In the headset, left X + Y opens and closes it.",
                                 [] { return mkw::vr::OpenXRSettingsPanelOpen(); },
                                 [](bool v) { mkw::vr::OpenXRSetSettingsPanelOpen(v); }, mkw::vr::OpenXRIsRunning()));
    }
    rows.push_back(Md3Button("Show introduction and controls again", Md3Icon::kInfo, [] {
        if (RuntimeConfigFile::WriteSetting("vr", "welcome_complete", "false") &&
            RuntimeConfigFile::WriteSetting("vr", "tutorial_completed", "0")) {
            auto& config = RuntimeConfigFile::Mutable();
            config.vrWelcomeComplete = false;
            config.vrTutorialCompleted = 0;
            mkw::vr::OpenXRSetSettingsPanelOpen(false);
        }
    }));
    rows.push_back(Md3Section("Problems"));
    rows.push_back(Md3Switch("OpenXR diagnostic logging",
                             g_openxrDiagnosticsLogging && !mkw::vr::OpenXRIsRunning()
                                 ? "OpenXR is not running, so nothing is logged yet."
                                 : "VR frame timing in console.log, once a second.",
                             [] { return g_openxrDiagnosticsLogging; },
                             [](bool v) {
                                 g_openxrDiagnosticsLogging = v;
                                 mkw::vr::diagnostics::SetEnabled(v);
                                 RuntimeConfigFile::SetDiagnosticsOpenXRLogging(v);
                             }));
    std::string exportMessage;
    {
        std::lock_guard lock(g_logExport.mutex);
        exportMessage = g_logExport.message;
    }
    rows.push_back(Md3Button("Export logs", Md3Icon::kBugReport, StartLogExport, kf::md3::ButtonStyle::Tonal,
                             exportMessage.empty() ? "Recent logs and Config.toml into a folder you choose."
                                                   : exportMessage,
                             !g_logExportInProgress.load(std::memory_order_acquire)));
    rows.push_back(Md3Section("Developer", &g_md3DeveloperOpen));
    rows.push_back(Md3Switch("Stop eye at display copy", "", [] { return g_vrStopAtDisplayCopy; }, [](bool v) {
        g_vrStopAtDisplayCopy = v;
        aurora_set_stereo_stop_at_display_copy(v);
        RuntimeConfigFile::SetVrStopAtDisplayCopy(v);
    }));
    rows.push_back(Md3Switch("Skip EFB copy clears", "", [] { return g_vrSkipCopyClears; }, [](bool v) {
        g_vrSkipCopyClears = v;
        aurora_set_stereo_skip_copy_clears(v);
        RuntimeConfigFile::SetVrSkipCopyClears(v);
    }));
    rows.push_back(Md3Switch("One render pass per eye", "", [] { return aurora_get_stereo_single_pass_eyes(); },
                             [](bool v) {
                                 g_vrSinglePassEyes = v;
                                 aurora_set_stereo_single_pass_eyes(v);
                                 RuntimeConfigFile::SetVrSinglePassEyes(v);
                             }));
    rows.push_back(Md3Slider("Stick centre X", "", -0.3f, 0.3f, 0.01f,
                             [] { return RuntimeConfigFile::Get().vrStickCalibration.center_x; },
                             Md3StickCentre("stick_center_x", &mkw::vr::QuestStickCalibration::center_x),
                             Md3Format("%+.2f")));
    rows.push_back(Md3Slider("Stick centre Y", "", -0.3f, 0.3f, 0.01f,
                             [] { return RuntimeConfigFile::Get().vrStickCalibration.center_y; },
                             Md3StickCentre("stick_center_y", &mkw::vr::QuestStickCalibration::center_y),
                             Md3Format("%+.2f")));
    rows.push_back(Md3Text(std::string("Graphics API: ") + GraphicsApiDisplayName()));
    rows.push_back(Md3Section("Quit"));
    if (!g_md3QuitAsked) {
        rows.push_back(Md3Button("Quit KartFrame", Md3Icon::kLogout, [] { g_md3QuitAsked = true; },
                                 kf::md3::ButtonStyle::Danger));
    } else {
        rows.push_back(Md3Text("Quit the game?"));
        rows.push_back(Md3Button("Quit now", Md3Icon::kLogout, [] { ExitForAuroraWindowClose(); },
                                 kf::md3::ButtonStyle::Danger));
        rows.push_back(Md3Button("Cancel", 0, [] { g_md3QuitAsked = false; }, kf::md3::ButtonStyle::Text));
    }
    return tab;
}

std::vector<Md3Tab> BuildMd3Tabs(Md3Surface& surface, bool desktop) {
    std::vector<Md3Tab> tabs;
    tabs.reserve(8);
    tabs.push_back(Md3RaceTab(desktop));
    tabs.push_back(Md3DioramaTab());
    tabs.push_back(Md3FirstPersonTab());
    tabs.push_back(Md3SteeringTab());
    tabs.push_back(Md3ControlsTab(surface));
    tabs.push_back(Md3DisplayTab());
    tabs.push_back(Md3AudioTab(desktop));
    tabs.push_back(Md3SystemTab(desktop));
    return tabs;
}

// The canvas and its texture, made on first use. False when there is no texture to draw into.
bool EnsureMd3Surface(Md3Surface& surface, int width, int height, float pxPerDp) {
    if (surface.failed) return false;
    if (!surface.menu) {
        surface.texture = aurora_imgui_add_dynamic_texture(static_cast<uint32_t>(width), static_cast<uint32_t>(height));
        if (surface.texture == 0) {
            surface.failed = true;
            RT_LOG(RT_TAG_RUNTIME) << "settings menu: no dynamic texture, using the ImGui menu" << std::endl;
            return false;
        }
        surface.menu = std::make_unique<kf::md3::SettingsMenu>(width, height, pxPerDp);
    }
    return true;
}

void UpdateMd3Surface(Md3Surface& surface, const std::vector<Md3Row>& header, const kf::md3::Pointer& pointer,
                      bool desktop) {
    if (surface.menu->Update(BuildMd3Tabs(surface, desktop), header, pointer)) {
        aurora_imgui_update_dynamic_texture(surface.texture, surface.menu->Canvas().px.data());
    }
}

// The ImGui controller pages ("Advanced mapping") with a way back, in the current context.
void DrawMd3AdvancedMapping(Md3Surface& surface) {
    if (ImGui::Button("< Back to settings")) {
        surface.advanced = false;
        if (surface.menu) surface.menu->Invalidate();
    }
    ImGui::Separator();
    ImGui::BeginChild("Advanced mapping");
    DrawControllerSettings();
    DrawRebindPrompt();
    ImGui::EndChild();
}

constexpr ImGuiWindowFlags kMd3WindowFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                             ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollWithMouse |
                                             ImGuiWindowFlags_NoBringToFrontOnFocus;

// The headset panel, inside its own ImGui context. False draws the ImGui panel instead.
bool DrawMd3PanelWindow(const mkw::vr::OpenXRSettingsPanelPointer& pointer) {
    if (LegacyMenu()) return false;
    Md3Surface& surface = g_md3Panel;
    const int width = static_cast<int>(mkw::vr::kSettingsPanelWidthPixels);
    const int height = static_cast<int>(mkw::vr::kSettingsPanelHeightPixels);
    if (!EnsureMd3Surface(surface, width, height, 1.8f)) return false;
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->Pos, ImGuiCond_Always);
    ImGui::SetNextWindowSize(viewport->Size, ImGuiCond_Always);
    if (surface.advanced) {
        if (ImGui::Begin("Advanced mapping##panel", nullptr, kMd3WindowFlags & ~ImGuiWindowFlags_NoScrollWithMouse)) {
            DrawMd3AdvancedMapping(surface);
        }
        ImGui::End();
        return true;
    }
    const std::vector<Md3Row> header{
        Md3Button("Close", Md3Icon::kClose, [] { mkw::vr::OpenXRSetSettingsPanelOpen(false); },
                  kf::md3::ButtonStyle::Text),
        Md3Button("Recenter", Md3Icon::kRecenter, [] { mkw::vr::OpenXRRequestRecenter(); }),
    };
    UpdateMd3Surface(surface, header, {pointer.valid, pointer.x, pointer.y, pointer.select, pointer.wheel}, false);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    if (ImGui::Begin("KartFrame settings##md3", nullptr, kMd3WindowFlags)) {
        ImGui::Image(surface.texture, ImVec2(static_cast<float>(width), static_cast<float>(height)));
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
    return true;
}

// The crash question (crash_prompt.inl) as a Material 3 page on the headset panel. False draws
// the ImGui page instead.
Md3Surface g_md3Crash;

std::vector<Md3Tab> BuildMd3CrashPage() {
    CrashPrompt& prompt = g_crashPrompt;
    Md3Tab tab{"Crash", Md3Icon::kBugReport, "KartFrame closed unexpectedly", {}};
    auto& rows = tab.rows;
    if (!prompt.summary.empty()) rows.push_back(Md3Text(prompt.summary));
    rows.push_back(Md3Text(
        prompt.sendable ? "You can send me this crash report so I can fix it. It goes to Sentry, a crash reporting "
                          "service. Nothing is sent unless you choose Send Report, and then only this one report."
                        : "This build can't send crash reports. To report it, run collect-logs.sh from the KartFrame "
                          "tools folder and attach the archive to a GitHub issue."));
    rows.push_back(Md3Text("The report holds the reason, the stack, KartFrame's version, your graphics chip and driver, "
                           "the VR settings and the last part of the game's log. Your user name, home folder, computer "
                           "name and network addresses are removed. See What's Sent shows all of it."));
    if (prompt.sendable) {
        rows.push_back(Md3Button("Send Report", 0, [] { CrashPromptAnswer("send"); }, kf::md3::ButtonStyle::Filled));
    }
    rows.push_back(Md3Button(prompt.showDetails ? "Hide What's Sent" : "See What's Sent", 0,
                             [] { g_crashPrompt.showDetails = !g_crashPrompt.showDetails; }));
    rows.push_back(Md3Button("Don't Send", 0, [] { CrashPromptAnswer("dont"); }, kf::md3::ButtonStyle::Text));
    if (!prompt.error.empty()) rows.push_back(Md3Text(prompt.error));
    if (prompt.showDetails && prompt.pending) {
        rows.push_back(Md3Section("What's sent"));
        size_t at = 0;
        while (at < prompt.details.size()) {
            size_t end = prompt.details.find('\n', at);
            if (end == std::string::npos) end = prompt.details.size();
            std::string line = prompt.details.substr(at, end - at);
            rows.push_back(Md3Text(line.empty() ? std::string(" ") : std::move(line)));
            at = end + 1;
        }
    }
    return {tab};
}

bool DrawMd3CrashPrompt(const mkw::vr::OpenXRSettingsPanelPointer& pointer) {
    if (LegacyMenu()) return false;
    Md3Surface& surface = g_md3Crash;
    const int width = static_cast<int>(mkw::vr::kSettingsPanelWidthPixels);
    const int height = static_cast<int>(mkw::vr::kSettingsPanelHeightPixels);
    if (!EnsureMd3Surface(surface, width, height, 1.8f)) return false;
    if (surface.menu->Update(BuildMd3CrashPage(), {}, {pointer.valid, pointer.x, pointer.y, pointer.select, pointer.wheel})) {
        aurora_imgui_update_dynamic_texture(surface.texture, surface.menu->Canvas().px.data());
    }
    if (!CrashPromptPending()) g_introductionKind = 0;
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->Pos, ImGuiCond_Always);
    ImGui::SetNextWindowSize(viewport->Size, ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    if (ImGui::Begin("Crash report##md3", nullptr, kMd3WindowFlags)) {
        ImGui::Image(surface.texture, ImVec2(static_cast<float>(width), static_cast<float>(height)));
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
    return true;
}

// The desktop's F10 window: the same menu on a smaller canvas, driven by the mouse. False draws
// the ImGui menu bar instead.
bool DrawMd3DesktopMenu() {
    if (LegacyMenu()) return false;
    Md3Surface& surface = g_md3Desktop;
    constexpr int kWidth = 960, kHeight = 720;
    if (!EnsureMd3Surface(surface, kWidth, kHeight, 1.2f)) return false;
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::GetBackgroundDrawList()->AddRectFilled(
        viewport->Pos, ImVec2(viewport->Pos.x + viewport->Size.x, viewport->Pos.y + viewport->Size.y),
        IM_COL32(0, 0, 0, 110));
    // As large as fits, never past the canvas's own size.
    const float scale = std::min({1.0f, viewport->Size.x * 0.94f / kWidth, viewport->Size.y * 0.94f / kHeight});
    const ImVec2 size(kWidth * scale, kHeight * scale);
    const ImVec2 origin(viewport->Pos.x + (viewport->Size.x - size.x) * 0.5f,
                        viewport->Pos.y + (viewport->Size.y - size.y) * 0.5f);
    ImGui::SetNextWindowPos(origin, ImGuiCond_Always);
    ImGui::SetNextWindowSize(size, ImGuiCond_Always);
    if (surface.advanced) {
        ImGui::SetNextWindowBgAlpha(0.97f);
        if (ImGui::Begin("Advanced mapping##desktop", nullptr, kMd3WindowFlags & ~ImGuiWindowFlags_NoScrollWithMouse)) {
            DrawMd3AdvancedMapping(surface);
        }
        ImGui::End();
        return true;
    }
    const ImGuiIO& io = ImGui::GetIO();
    const float mx = (io.MousePos.x - origin.x) / scale, my = (io.MousePos.y - origin.y) / scale;
    const bool inside = mx >= 0.0f && my >= 0.0f && mx < kWidth && my < kHeight;
    // Nothing above the menu (the rebind and exit prompts) gets its clicks passed through.
    const bool blocked = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
    kf::md3::Pointer pointer;
    pointer.valid = !blocked && (inside || surface.menu->Dragging());
    pointer.x = mx;
    pointer.y = my;
    pointer.down = io.MouseDown[0];
    pointer.wheel = inside && !blocked ? io.MouseWheel : 0.0f;
    const std::vector<Md3Row> header{
        Md3Button("Close", Md3Icon::kClose, [] { SetTopBarVisible(false); }, kf::md3::ButtonStyle::Text),
        Md3Button("Recenter", Md3Icon::kRecenter, [] { mkw::vr::OpenXRRequestRecenter(); },
                  kf::md3::ButtonStyle::Tonal, {}, mkw::vr::OpenXRIsRunning()),
    };
    UpdateMd3Surface(surface, header, pointer, true);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    if (ImGui::Begin("KartFrame settings##md3desktop", nullptr, kMd3WindowFlags)) {
        ImGui::Image(surface.texture, size);
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
    DrawRebindPrompt();
    return true;
}
