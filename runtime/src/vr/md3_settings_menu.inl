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
    bool editing = false;  // showing Edit controls (md3_frame_controls.inl)
    int tab_before_edit = 0;
    bool reporting = false; // showing Report a problem (md3_problem_report.inl)
    int tab_before_report = 0;
    kf::md3::sound::Dispatcher sound; // thins the ticks of the ray (menu sounds)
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

Md3Row Md3Switch(std::string label, std::string tooltip, std::function<bool()> get, std::function<void(bool)> set,
                 bool enabled = true) {
    Md3Row row;
    row.kind = Md3Row::Kind::Switch;
    row.label = std::move(label);
    row.tooltip = std::move(tooltip);
    row.get_bool = std::move(get);
    row.set_bool = std::move(set);
    row.enabled = enabled;
    return row;
}

Md3Row Md3Slider(std::string label, std::string tooltip, float min, float max, float step,
                 std::function<float()> get, std::function<void(float)> set,
                 std::function<std::string(float)> format, bool enabled = true) {
    Md3Row row;
    row.kind = Md3Row::Kind::Slider;
    row.label = std::move(label);
    row.tooltip = std::move(tooltip);
    row.min = min;
    row.max = max;
    row.step = step;
    row.get_float = std::move(get);
    row.set_float = std::move(set);
    row.format = std::move(format);
    row.enabled = enabled;
    return row;
}

Md3Row Md3Choice(Md3Row::Kind kind, std::string label, std::string tooltip, std::vector<std::string> options,
                 std::function<int()> get, std::function<void(int)> set, bool enabled = true) {
    Md3Row row;
    row.kind = kind;
    row.label = std::move(label);
    row.tooltip = std::move(tooltip);
    row.options = std::move(options);
    row.get_index = std::move(get);
    row.set_index = std::move(set);
    row.enabled = enabled;
    return row;
}

Md3Row Md3Segmented(std::string label, std::string tooltip, std::vector<std::string> options,
                    std::function<int()> get, std::function<void(int)> set, bool enabled = true) {
    return Md3Choice(Md3Row::Kind::Segmented, std::move(label), std::move(tooltip), std::move(options),
                     std::move(get), std::move(set), enabled);
}

Md3Row Md3Menu(std::string label, std::string tooltip, std::vector<std::string> options, std::function<int()> get,
               std::function<void(int)> set, bool enabled = true) {
    return Md3Choice(Md3Row::Kind::Menu, std::move(label), std::move(tooltip), std::move(options), std::move(get),
                     std::move(set), enabled);
}

Md3Row Md3Button(std::string label, char32_t icon, std::function<void()> action,
                 kf::md3::ButtonStyle style = kf::md3::ButtonStyle::Tonal, std::string tooltip = {},
                 bool enabled = true) {
    Md3Row row;
    row.kind = Md3Row::Kind::Button;
    row.label = std::move(label);
    row.icon = icon;
    row.action = std::move(action);
    row.style = style;
    row.tooltip = std::move(tooltip);
    row.enabled = enabled;
    if (icon == Md3Icon::kClose) row.press_sound = Md3Row::PressSound::Back;
    return row;
}

Md3Row Md3Restart(Md3Row row) {
    row.restart = true;
    return row;
}

// A tooltip for a row that Flat view greys out: why, in place of what it does.
std::string Md3FlatTip(std::string tooltip) {
    return g_vrFlatScreen ? std::string("Not used in Flat view.") : std::move(tooltip);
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

// Whether a race is under way (past its intro). The page renders (KARTFRAME_MENU_RENDER) set it.
int g_md3RaceOverride = -1;
bool Md3RaceStarted() {
    return g_md3RaceOverride >= 0 ? g_md3RaceOverride != 0 : !mkw::vr::MkwVRRaceIntroActive();
}

Md3Tab Md3RaceTab(bool desktop) {
    Md3Tab tab{"Race", Md3Icon::kSportsMotorsports, "Race", {}};
    auto& rows = tab.rows;
    const auto xrError = mkw::vr::OpenXRLastError();
    if (!xrError.empty()) {
        rows.push_back(Md3Text("OpenXR unavailable: " + xrError + ". Playing on the desktop."));
    }
    rows.push_back(Md3Segmented(
        "Race view", "Window shows the 3D race through the menu screen. Flat uses the game's own camera.",
        {"Immersive", "Window", "Flat"}, [] { return g_vrRaceView; }, Md3SetRaceView));
    // Outside a race (and in its intro) the next race starts with the default camera anyway.
    const bool raceStarted = Md3RaceStarted();
    rows.push_back(Md3Segmented(
        "Race camera",
        g_vrFlatScreen ? "Not used in Flat view."
        : raceStarted  ? ""
                       : "Available during a race. Races start with the default camera.",
        kMd3Cameras, [] { return static_cast<int>(mkw::vr::MkwVRGetChosenCameraMode()); },
        [](int i) { Md3SetCamera(static_cast<mkw::vr::CameraMode>(i)); }, !g_vrFlatScreen && raceStarted));
    rows.push_back(Md3Menu(
        "Default camera", Md3FlatTip("The camera each race starts with."), kMd3Cameras,
        [] { return RuntimeConfigFile::Get().vrDefaultCamera; },
        [](int i) {
            if (RuntimeConfigFile::WriteSetting("vr", "default_camera", std::to_string(i)))
                RuntimeConfigFile::Mutable().vrDefaultCamera = i;
        },
        !g_vrFlatScreen));
    rows.push_back(Md3Switch(
        "Right stick click: next camera", Md3FlatTip(""), [] { return g_vrFirstPersonToggleClick; },
        [](bool v) {
            g_vrFirstPersonToggleClick = v;
            RuntimeConfigFile::SetVrFirstPersonToggleClick(v);
        },
        !g_vrFlatScreen));
    rows.push_back(Md3Switch(
        "HUD on left hand", Md3FlatTip("The cockpit keeps it in front of the seat."),
        [] { return RuntimeConfigFile::Get().vrHandHud; },
        [](bool v) {
            RuntimeConfigFile::Mutable().vrHandHud = v;
            RuntimeConfigFile::WriteSetting("vr", "hand_hud", v ? "true" : "false");
        },
        !g_vrFlatScreen));
    const bool windowView = g_vrRaceView == static_cast<int>(RuntimeConfigFile::VrRaceView::ImmersiveWindow);
    rows.push_back(Md3Switch(
        "HUD on a screen",
        g_vrFlatScreen ? "Not used in Flat view."
        : windowView   ? "Window view always shows the HUD on its screen."
                       : "Puts the race HUD on a screen ahead of the kart.",
        [] { return g_vrHudVirtualScreen; },
        [](bool v) {
            g_vrHudVirtualScreen = v;
            ApplyVrHudVirtualScreen();
            RuntimeConfigFile::SetVrHudVirtualScreen(v);
        },
        !g_vrFlatScreen && !windowView));
    rows.push_back(Md3Slider(
        "Lean back", Md3FlatTip("Tilts the view back for playing reclined."),
        -RuntimeConfigFile::kVrLeanBackDegreesLimit, RuntimeConfigFile::kVrLeanBackDegreesLimit, 1.0f,
        [] { return g_vrLeanBackDegrees; },
        [](float v) {
            g_vrLeanBackDegrees = v;
            mkw::vr::OpenXRSetLeanBackDegrees(v);
            RuntimeConfigFile::SetVrLeanBackDegrees(v);
        },
        Md3Format("%.0f°"), !g_vrFlatScreen));
    if (desktop) {
        const char* name =
            g_vrRecenterScancode == SDL_SCANCODE_UNKNOWN ? nullptr : SDL_GetScancodeName(g_vrRecenterScancode);
        rows.push_back(Md3Button(g_vrRecenterRebinding ? std::string("Press a key (Esc cancels)")
                                                       : std::string("Recenter key: ") +
                                                             ((name && *name) ? name : "none"),
                                 0, [] { g_vrRecenterRebinding = !g_vrRecenterRebinding; },
                                 kf::md3::ButtonStyle::Tonal, "Backspace clears it."));
    }
    return tab;
}

Md3Tab Md3DioramaTab() {
    Md3Tab tab{"Diorama", Md3Icon::kViewInAr, "Diorama", {}};
    auto& rows = tab.rows;
    const bool diorama = mkw::vr::MkwVRGetChosenCameraMode() == mkw::vr::CameraMode::Far;
    if (!g_vrFlatScreen && !diorama) {
        if (Md3RaceStarted()) {
            rows.push_back(Md3Button("Use Diorama camera", Md3Icon::kViewInAr,
                                     [] { Md3SetCamera(mkw::vr::CameraMode::Far); }, kf::md3::ButtonStyle::Filled,
                                     "The race camera is " +
                                         kMd3Cameras[static_cast<size_t>(mkw::vr::MkwVRGetChosenCameraMode())] + "."));
        } else {
            rows.push_back(Md3Button("Start races with Diorama", Md3Icon::kViewInAr,
                                     [] {
                                         if (RuntimeConfigFile::WriteSetting("vr", "default_camera", "2"))
                                             RuntimeConfigFile::Mutable().vrDefaultCamera = 2;
                                     },
                                     kf::md3::ButtonStyle::Filled, "Sets the default camera."));
        }
    }
    rows.push_back(Md3Slider("Distance", Md3FlatTip(""), 200.0f, 5000.0f, 50.0f,
                             [] { return RuntimeConfigFile::Get().vrDioramaDistance; },
                             Md3VrSetting("diorama_distance", &RuntimeUserConfig::vrDioramaDistance), Md3Format("%.0f"),
                             !g_vrFlatScreen));
    rows.push_back(Md3Slider("Height", Md3FlatTip(""), 50.0f, 4000.0f, 50.0f,
                             [] { return RuntimeConfigFile::Get().vrDioramaHeight; },
                             Md3VrSetting("diorama_height", &RuntimeUserConfig::vrDioramaHeight), Md3Format("%.0f"),
                             !g_vrFlatScreen));
    rows.push_back(Md3Slider("World scale", Md3FlatTip("Higher makes the track smaller."), 50.0f, 2000.0f, 10.0f,
                             [] { return RuntimeConfigFile::Get().vrDioramaUnitsPerMeter; },
                             Md3VrSetting("diorama_units_per_meter", &RuntimeUserConfig::vrDioramaUnitsPerMeter),
                             Md3Format("%.0f"), !g_vrFlatScreen));
    rows.push_back(Md3Button(
        "Reset", Md3Icon::kRestartAlt,
        [] {
            auto& config = RuntimeConfigFile::Mutable();
            config.vrDioramaDistance = 1200;
            config.vrDioramaHeight = 900;
            config.vrDioramaUnitsPerMeter = 500;
            RuntimeConfigFile::WriteSetting("vr", "diorama_distance", "1200");
            RuntimeConfigFile::WriteSetting("vr", "diorama_height", "900");
            RuntimeConfigFile::WriteSetting("vr", "diorama_units_per_meter", "500");
        },
        kf::md3::ButtonStyle::Text, Md3FlatTip("Distance 1200, height 900, world scale 500."), !g_vrFlatScreen));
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
    Md3Tab tab{"First person", Md3Icon::kAirlineSeatReclineNormal, "First person", {}};
    auto& rows = tab.rows;
    const bool on = !g_vrFlatScreen;
    const bool cockpit = g_vrFirstPersonSeat == 0;
    const bool follow = RuntimeConfigFile::VrFirstPersonFollowVehicleMotion();
    rows.push_back(Md3Segmented(
        "Seat", Md3FlatTip("Cockpit sits at the driver's eyes. Custom uses the sliders below."),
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
            "Cockpit scale", Md3FlatTip("100 is life size. Higher shrinks the world."),
            RuntimeConfigFile::kVrCockpitUnitsPerMeterMin, RuntimeConfigFile::kVrCockpitUnitsPerMeterMax, 1.0f,
            [] { return g_vrCockpitUnitsPerMeter; },
            [](float v) {
                g_vrCockpitUnitsPerMeter = v;
                RuntimeConfigFile::SetVrCockpitUnitsPerMeter(v);
                mkw::vr::MkwVRFirstPersonApplyConfiguredSettings();
                ApplyVrHudVirtualScreen();
            },
            Md3Format("%.0f"), on));
        rows.push_back(Md3Switch("Follow vehicle motion", Md3FlatTip("The view tilts with the kart."), [] { return RuntimeConfigFile::VrFirstPersonFollowVehicleMotion(); },
                                 [](bool v) {
                                     RuntimeConfigFile::SetVrFirstPersonFollowVehicleMotion(v);
                                     mkw::vr::MkwVRFirstPersonApplyConfiguredSettings();
                                 },
                                 on));
        if (follow) {
            rows.push_back(Md3Segmented(
                "Motion detail", Md3FlatTip("Safe smooths slopes and ignores bumps. Full follows impacts and tricks."),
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
        rows.push_back(Md3Slider("World scale", Md3FlatTip("About 10 is life size. Higher shrinks the world."), 1.0f,
                                 200.0f, 0.5f, [] { return g_vrFirstPersonUnitsPerMeter; },
                                 [](float v) {
                                     g_vrFirstPersonUnitsPerMeter = v;
                                     RuntimeConfigFile::SetVrFirstPersonUnitsPerMeter(v);
                                     mkw::vr::MkwVRFirstPersonApplyConfiguredSettings();
                                     ApplyVrHudVirtualScreen();
                                 },
                                 Md3Format("%.1f"), on));
        const float limit = RuntimeConfigFile::kVrFirstPersonHeadOffsetLimit;
        rows.push_back(Md3Slider("Head height", Md3FlatTip(""), -limit, limit, 0.01f, [] { return g_vrFirstPersonHeadUp; },
                                 [](float v) { Md3SetHeadOffset(g_vrFirstPersonHeadUp, v); }, Md3Format("%.2f m"), on));
        rows.push_back(Md3Slider("Head forward", Md3FlatTip(""), -20.0f, 20.0f, 0.01f, [] { return g_vrFirstPersonHeadForward; },
                                 [](float v) { Md3SetHeadOffset(g_vrFirstPersonHeadForward, v); }, Md3Format("%.2f m"),
                                 on));
        rows.push_back(Md3Slider("Head sideways", Md3FlatTip(""), -limit, limit, 0.01f, [] { return g_vrFirstPersonHeadRight; },
                                 [](float v) { Md3SetHeadOffset(g_vrFirstPersonHeadRight, v); }, Md3Format("%.2f m"),
                                 on));
    }
    const bool rotationLocked = cockpit && follow;
    rows.push_back(Md3Segmented(
        "View rotation",
        g_vrFlatScreen   ? "Not used in Flat view."
        : rotationLocked ? "Set by Motion detail while Follow vehicle motion is on."
                         : "Yaw keeps the horizon level.",
        {"Yaw", "Yaw + pitch", "Full"}, [] { return g_vrFirstPersonRotation; },
        [](int i) {
            g_vrFirstPersonRotation = i;
            RuntimeConfigFile::SetVrFirstPersonRotation(kVrFirstPersonRotationNames[static_cast<size_t>(i)]);
            mkw::vr::MkwVRFirstPersonApplyConfiguredSettings();
        },
        on && !rotationLocked));
    const bool bodyIk = RuntimeConfigFile::VrBodyIk();
    rows.push_back(Md3Switch("Character body", Md3FlatTip("Your character's body and hands follow the controllers."),
                             [] { return RuntimeConfigFile::VrBodyIk(); },
                             [](bool v) {
                                 RuntimeConfigFile::SetVrBodyIk(v);
                                 mkw::vr::MkwVRFirstPersonApplyConfiguredSettings();
                             },
                             on));
    rows.push_back(Md3Switch("Hands only", Md3FlatTip(bodyIk ? "Hides the body and arms, keeps the hands." : "Needs Character body."),
                             [] { return RuntimeConfigFile::VrBodyIkHandsOnly(); },
                             [](bool v) {
                                 RuntimeConfigFile::SetVrBodyIkHandsOnly(v);
                                 mkw::vr::MkwVRFirstPersonApplyConfiguredSettings();
                             },
                             on && bodyIk));
    rows.push_back(Md3Menu(
        "Cockpit visibility",
        Md3FlatTip(bodyIk && cockpit ? "Set by Character body in the cockpit." : "Your own driver and vehicle only."),
        {"Show all", "Hide driver", "Hide driver and vehicle"},
        [] { return !g_vrFirstPersonHideDriver ? 0 : g_vrFirstPersonHiddenModel < 0 ? 2 : 1; },
        [](int i) {
            g_vrFirstPersonHideDriver = i != 0;
            g_vrFirstPersonHiddenModel = i == 2 ? -1 : RuntimeConfigFile::kVrFirstPersonHiddenModelDefault;
            RuntimeConfigFile::SetVrFirstPersonHiddenModel(g_vrFirstPersonHiddenModel);
            RuntimeConfigFile::SetVrFirstPersonHideDriver(g_vrFirstPersonHideDriver);
            mkw::vr::MkwVRFirstPersonApplyConfiguredSettings();
        },
        on && !(bodyIk && cockpit)));
    rows.push_back(Md3Button("Reset", Md3Icon::kRestartAlt, Md3ResetFirstPerson,
                             kf::md3::ButtonStyle::Text, Md3FlatTip("Puts every first-person and steering setting back."),
                             on));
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
    rows.push_back(Md3Switch("Wheel turns with steering",
                             Md3FlatTip(cockpit ? "" : "Needs the Cockpit seat."),
                             [] { return g_vrSteeringWheel; },
                             [](bool v) {
                                 g_vrSteeringWheel = v;
                                 RuntimeConfigFile::SetVrSteeringWheel(v);
                                 mkw::vr::MkwVRFirstPersonApplyConfiguredSettings();
                             },
                             on && cockpit));
    rows.push_back(Md3Switch("Use the vehicle's wheel",
                             Md3FlatTip(!cockpit ? "Needs the Cockpit seat."
                                        : g_vrSteeringWheel ? "Off draws a separate wheel."
                                                            : "Needs Wheel turns with steering."),
                             [] { return g_vrNativeSteeringWheel; },
                             [](bool v) {
                                 g_vrNativeSteeringWheel = v;
                                 RuntimeConfigFile::SetVrNativeSteeringWheel(v);
                                 mkw::vr::MkwVRFirstPersonApplyConfiguredSettings();
                             },
                             on && cockpit && g_vrSteeringWheel));
    rows.push_back(Md3Switch("Hand steering (by heurazy)",
                             Md3FlatTip(cockpit ? "Grab the wheel with a grip and turn it." : "Needs the Cockpit seat."),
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
        rows.push_back(Md3Switch("Haptic feedback on grab", "", [] { return g_vrWheelTuning.haptics; },
                                 [](bool v) {
                                     g_vrWheelTuning.haptics = v;
                                     RuntimeConfigFile::SetVrWheelTuning(g_vrWheelTuning);
                                 }));
        rows.push_back(Md3Button("Reset tuning", Md3Icon::kRestartAlt,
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

std::vector<Md3Tab> BuildMd3Tabs(Md3Surface& surface, bool desktop);
#include "vr/md3_problem_report.inl"
#include "vr/md3_frame_controls.inl"

Md3Tab Md3ControlsTab(Md3Surface& surface) {
    Md3Tab tab{"Controls", Md3Icon::kStadiaController, "Controls", {}};
    auto& rows = tab.rows;
    auto& config = RuntimeConfigFile::Mutable();
    rows.push_back(Md3Segmented(
        "VR controllers", "Gamepad has the VR driving controls. Wii Remote + Nunchuk uses motion and a pointer.",
        {"Wii Remote + Nunchuk", "Gamepad"}, [] { return g_vrControllerMode; },
        [](int i) {
            g_vrControllerMode = i;
            mkw::vr::OpenXRSetControllerMode(static_cast<mkw::vr::OpenXRControllerMode>(i));
            RuntimeConfigFile::SetVrControllerMode(kVrControllerModeNames[static_cast<size_t>(i)]);
        }));
    // As Azahar VR's Face Buttons: game input only, the stored tables stay as they are.
    if (Md3UseFrameDiagram()) {
        rows.push_back(Md3Segmented("Face buttons", "How the Steam Frame's A, B, X and Y map to the game's controller.",
                                    {"By position", "By label"},
                                    [] { return static_cast<int>(RuntimeConfigFile::Get().vrFaceButtons); },
                                    [](int i) { RuntimeConfigFile::SetVrFaceButtons(static_cast<mkw::vr::frame::Face>(i)); }));
    }
    rows.push_back(Md3Button("Edit controls", Md3Icon::kChevronRight, [] { Md3OpenEdit(); }, kf::md3::ButtonStyle::Tonal,
                             "Which Steam Frame button presses each control of the game's controller."));
    // Boto VR's Share Buttons: Edit controls adds a button to a control instead of swapping it.
    rows.push_back(Md3Switch("Share buttons", "Lets one button press several controls instead of swapping them.",
                             [] { return RuntimeConfigFile::Get().vrShareButtons; },
                             Md3VrBool("share_buttons", config.vrShareButtons)));
    // The swaps are for other VR controllers; Steam Frame controllers have Edit controls.
    if (mkw::vr::OpenXRIsRunning() && !mkw::vr::OpenXRReadFrameButtons().layout) {
        rows.push_back(Md3Switch("Swap item and trick", "",
                                 [] { return RuntimeConfigFile::Get().vrButtonMapping.swapItemTrick; },
                                 Md3VrBool("swap_item_trick", config.vrButtonMapping.swapItemTrick)));
        rows.push_back(Md3Switch("Swap drift and brake in the cockpit", "",
                                 [] { return RuntimeConfigFile::Get().vrButtonMapping.swapCockpitDriftBrake; },
                                 Md3VrBool("swap_cockpit_drift_brake", config.vrButtonMapping.swapCockpitDriftBrake)));
    }
    rows.push_back(Md3Switch("Vibration", "", [] { return g_rumbleEnabled; }, Md3SetRumble));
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
    std::snprintf(centre, sizeof(centre), "Let go of the left stick first. Now %+.2f, %+.2f.",
                  static_cast<double>(config.vrStickCalibration.center_x),
                  static_cast<double>(config.vrStickCalibration.center_y));
    rows.push_back(Md3Button("Calibrate center", 0,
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
    rows.push_back(Md3Restart(Md3Switch("Use Wii Remotes", "Includes Wii U Pro Controllers. Turn off for a DolphinBar.",
                             [] { return g_wiiRemotesEnabled; },
                             [](bool v) {
                                 g_wiiRemotesEnabled = v;
                                 RuntimeConfigFile::SetWiiRemotesEnabled(v);
                             })));
    rows.push_back(Md3Switch("Keep scanning", "Looks for a remote every 2 seconds while none is connected. Can stutter.",
                             [] { return g_wiiContinuousScan; },
                             [](bool v) {
                                 g_wiiContinuousScan = v;
                                 RuntimeConfigFile::SetWiiContinuousScanEnabled(v);
                             }));
    rows.push_back(Md3Button("Rescan now", 0, [] { WiiRemoteInput::RescanNow(); }, kf::md3::ButtonStyle::Tonal,
                             WiiRemoteInput::IsScanning()
                                 ? std::string("Scanning: press 1 + 2 on the remote.")
                                 : std::string(g_wiiRemotesEnabled ? "" : "Needs Use Wii Remotes."),
                             g_wiiRemotesEnabled));
    Md3Surface* target = &surface;
    rows.push_back(Md3Button("Advanced mapping", Md3Icon::kChevronRight, [target] {
                                 target->advanced = true;
                                 RT_LOG(RT_TAG_RUNTIME) << "settings menu: advanced mapping opened" << std::endl;
                             },
                             kf::md3::ButtonStyle::Tonal,
                             "Keyboard, USB wheel and Dolphin expressions."));
    return tab;
}

int Md3ResolutionIndex() {
    for (size_t i = 0; i < kResolutions.size(); ++i) {
        if (std::fabs(kResolutions[i].scale - g_resolutionScale) < 0.001f) return static_cast<int>(i);
    }
    return -1;
}

// KF_STANDALONE_HEADSET (vr/standalone_headset.h, the Frame build): the rows that only change the
// desktop window are left out.

Md3Tab Md3DisplayTab() {
    Md3Tab tab{"Display", Md3Icon::kTv, "Display", {}};
    auto& rows = tab.rows;
    std::vector<std::string> resolutions;
    for (const auto& item : kResolutions) resolutions.emplace_back(item.label);
    rows.push_back(Md3Menu("Game resolution", IsHighFrameRateMode() ? "6x and 8x are off with desktop frame interpolation." : "Sharpness of the menus and of Window and Flat races. Immersive races barely use it. Higher costs GPU time.",
                           resolutions, Md3ResolutionIndex, [](int i) {
                               const float scale = kResolutions[static_cast<size_t>(i)].scale;
                               if (IsHighFrameRateMode() && IsHighResolutionScale(scale)) return;
                               SetResolutionScale(scale);
                           }));
#ifdef MKW_EYE_RESOLUTION_SCALE
    rows.push_back(Md3Restart(Md3Slider("Resolution per eye", "Sharpness of Immersive races. 1.00x is the panels' native 2160. GPU work grows with the pixels: 1.00x is about 1.6x 0.80x.", 0.5f, 1.5f, 0.05f,
                             [] { return RuntimeConfigFile::VrEyeResolutionScale(); },
                             [](float v) {
                                 if (RuntimeConfigFile::WriteSetting("vr", "eye_resolution_scale", std::to_string(v)))
                                     RuntimeConfigFile::Mutable().vrEyeResolutionScale = v;
                             },
                             [](float v) {
                                 char text[48];
                                 std::snprintf(text, sizeof(text), "%.2fx \u00b7 %d", static_cast<double>(v),
                                               RuntimeConfigFile::VrEyePixelsForScale(v));
                                 return std::string(text);
                             })));
#else
    rows.push_back(Md3Restart(Md3Slider("Resolution per eye", "Sharpness of Immersive races, as a share of the headset's own size.", 0.25f, 2.0f, 0.05f,
                             [] { return RuntimeConfigFile::VrRenderScale(); },
                             [](float v) {
                                 if (RuntimeConfigFile::WriteSetting("vr", "render_scale", std::to_string(v)))
                                     RuntimeConfigFile::Mutable().vrRenderScale = v;
                             },
                             Md3Format("%.2fx"))));
#endif
    rows.push_back(Md3Switch("Adaptive resolution", "Experimental. Renders at 70 to 100 percent as needed.",
                             [] { return RuntimeConfigFile::Get().vrAdaptiveResolution; },
                             Md3VrBool("adaptive_resolution", RuntimeConfigFile::Mutable().vrAdaptiveResolution)));
#ifndef __ANDROID__
    rows.push_back(Md3Segmented("VR frame interpolation", "Experimental. Auto matches the headset.",
                                {"Off", "Auto", "72", "90", "120"}, [] { return g_vrFrameInterpolationMode; },
                                [](int i) {
                                    g_vrFrameInterpolationMode = i;
                                    const auto target = kVrInterpolationFps[static_cast<size_t>(i)];
                                    mkw::vr::OpenXRSetFrameInterpolationFps(target);
                                    RuntimeConfigFile::SetVrFrameInterpolationFps(target);
                                }));
#if !KF_STANDALONE_HEADSET
    rows.push_back(Md3Segmented("Desktop frame interpolation", "Experimental. Can show artifacts.", {"Off", "120", "180"},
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
#endif
#if !KF_STANDALONE_HEADSET
    rows.push_back(Md3Menu("Desktop view", "What the desktop window shows during VR.",
                           {kVrMirrorViewLabels.begin(), kVrMirrorViewLabels.end()}, [] { return g_vrMirrorView; },
                           [](int i) {
                               g_vrMirrorView = i;
                               aurora_set_stereo_mirror_view(static_cast<AuroraStereoMirrorView>(i));
                               RuntimeConfigFile::SetVrMirrorView(kVrMirrorViewNames[static_cast<size_t>(i)]);
                           }));
    rows.push_back(Md3Menu("Display mode", "", {"Windowed", "Borderless", "Fullscreen"},
                           [] { return static_cast<int>(aurora_get_display_mode()); },
                           [](int i) {
                               const auto mode = static_cast<AuroraDisplayMode>(i);
                               aurora_set_display_mode(mode);
                               const AuroraDisplayMode active = aurora_get_display_mode();
                               g_displayMode = static_cast<int>(active);
                               if (active == mode)
                                   RuntimeConfigFile::SetDisplayMode(std::string(kDisplayModeConfigNames[static_cast<size_t>(i)]));
                           }));
#endif
    rows.push_back(Md3Segmented("Menu shader quality", "The animated menu background.", {"Off", "Low", "Balanced", "High"},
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
    rows.push_back(Md3Switch("Bloom", "Applies from the next scene.",
                             [] { return (g_disabledPostProcessingPaths & RuntimeConfigFile::kPostProcessingBloomPath) == 0; },
                             [](bool on) {
                                 const bool v = !on;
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
    rows.push_back(Md3Switch("Copy filter", "Smooths the game's own screen copies.", [] { return !g_disableCopyFilter; }, [](bool on) {
        const bool v = !on;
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
#endif
    // Eye-tracked foveated rendering (Azahar VR's row): the level, and its four ring controls while on.
    {
        const char* reason = VrFoveationUnavailableReason();
        const bool usable = reason[0] == '\0';
#if defined(__linux__) && defined(__aarch64__) && !defined(__ANDROID__)
        // The Frame's wrapper picks Turnip's tiled or sysmem rendering at start from this setting.
        const char* tip = "Lowers resolution outside where you look. Turning it on or off applies after a restart.";
#else
        const char* tip = "Lowers resolution outside where you look.";
#endif
        rows.push_back(Md3Segmented("Foveated rendering", usable ? tip : reason,
                                    {kVrFoveationLabels.begin(), kVrFoveationLabels.end()}, [] { return VrFoveationLevel(); },
                                    [](int i) { SetVrFoveationLevel(i); }, usable));
        if (VrFoveationLevel() > 0) {
            const auto ring = [usable, reason](const char* label, const char* tooltip, float min, float max,
                                       uint32_t RuntimeConfigFile::VrFoveationRings::*field) {
                return Md3Slider(label, usable ? tooltip : reason, min, max, 5.0f,
                                 [field] { return static_cast<float>(RuntimeConfigFile::VrFoveationRingsNow().*field); },
                                 [field](float v) {
                                     auto rings = RuntimeConfigFile::VrFoveationRingsNow();
                                     rings.*field = static_cast<uint32_t>(std::lround(v));
                                     ApplyVrFoveationRings(rings);
                                 },
                                 Md3Percent, usable);
            };
            const auto rate = [usable, reason](const char* label, const char* tooltip,
                                       uint32_t RuntimeConfigFile::VrFoveationRings::*field) {
                return Md3Segmented(label, usable ? tooltip : reason,
                                    {kVrFoveationRateLabels.begin(), kVrFoveationRateLabels.end()},
                                    [field] { return RuntimeConfigFile::VrFoveationChoiceForRate(RuntimeConfigFile::VrFoveationRingsNow().*field); },
                                    [field](int i) {
                                        auto rings = RuntimeConfigFile::VrFoveationRingsNow();
                                        rings.*field = RuntimeConfigFile::VrFoveationRateForChoice(i);
                                        ApplyVrFoveationRings(rings);
                                    },
                                    usable);
            };
            rows.push_back(ring("Inner ring size", "Full resolution around where you look.",
                                static_cast<float>(RuntimeConfigFile::kVrFoveationInnerRadiusMin),
                                static_cast<float>(RuntimeConfigFile::kVrFoveationInnerRadiusMax),
                                &RuntimeConfigFile::VrFoveationRings::innerRadius));
            rows.push_back(ring("Middle ring size", "Beyond it, the outer resolution.",
                                static_cast<float>(RuntimeConfigFile::kVrFoveationMiddleRadiusMin),
                                static_cast<float>(RuntimeConfigFile::kVrFoveationMiddleRadiusMax),
                                &RuntimeConfigFile::VrFoveationRings::middleRadius));
            rows.push_back(rate("Middle ring resolution", "Lower saves more GPU time.",
                                &RuntimeConfigFile::VrFoveationRings::middleRate));
            rows.push_back(rate("Outer ring resolution", "1/16 is the fastest.",
                                &RuntimeConfigFile::VrFoveationRings::outerRate));
        }
    }
#if defined(_WIN32)
    rows.push_back(Md3Restart(Md3Switch("Use SteamVR", "", [] { return RuntimeConfigFile::Get().vrForceSteamVr; },
                             Md3VrBool("force_steamvr", RuntimeConfigFile::Mutable().vrForceSteamVr))));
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
                                 [] { BeginRebind(RebindKind::MuteHotkey, 0, "Mute key"); }));
    }
    {
        Md3Row sounds = Md3Switch("Menu sounds", "Plays a sound when you point at, switch or toggle a menu control.",
                                  [] { return g_menuSounds; }, [](bool v) {
                                      g_menuSounds = v;
                                      kf::md3::sound::SetEnabled(v);
                                      RuntimeConfigFile::SetAudioMenuSounds(v);
                                      // Its own sound when it is turned on: the press itself is silent.
                                      if (v) kf::md3::sound::Play(kf::md3::sound::Cue::ToggleOn,
                                                                  AudioBackend::Instance().EffectiveGain());
                                  });
        sounds.press_sound = Md3Row::PressSound::Silent;
        rows.push_back(std::move(sounds));
    }
    std::string mediaState;
    if (g_attenuateMusicWhenMediaPlays) {
        mediaState = MusicAttenuation::IsExternalMediaPlaying()                 ? "Other media is playing, so music is muted."
                     : !MusicAttenuation::IsMediaControlInitializationComplete() ? "Waiting for media controls."
                     : !MusicAttenuation::IsMediaControlAvailable()             ? "Media controls are unavailable."
                                                                                : "No other media is playing.";
    }
    rows.push_back(Md3Switch("Mute music during other media", mediaState,
                             [] { return g_attenuateMusicWhenMediaPlays; },
                             [](bool v) {
                                 g_attenuateMusicWhenMediaPlays = v;
                                 MusicAttenuation::SetEnabled(v);
                                 RuntimeConfigFile::SetAttenuateMusicWhenMediaPlays(v);
                             }));
    rows.push_back(Md3Switch("Mix audio on its own thread", "Turn off if the sound misbehaves.",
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

void Md3UpdateRows(std::vector<Md3Row>& rows); // vr/md3_update_rows.inl

Md3Tab Md3SystemTab(bool desktop) {
    Md3Tab tab{"System", Md3Icon::kSettings, "System", {}};
    auto& rows = tab.rows;
    rows.push_back(Md3Restart(Md3Switch("VR", "", [] { return g_vrEnabled; }, [](bool v) {
        g_vrEnabled = v;
        RuntimeConfigFile::SetVrEnabled(v);
    })));
    if (desktop) {
        rows.push_back(Md3Switch("Show this menu in the headset", "Left X + Y in the headset.",
                                 [] { return mkw::vr::OpenXRSettingsPanelOpen(); },
                                 [](bool v) { mkw::vr::OpenXRSetSettingsPanelOpen(v); }, mkw::vr::OpenXRIsRunning()));
    }
    rows.push_back(Md3Button("Show welcome and controls again", Md3Icon::kInfo, [] {
        if (RuntimeConfigFile::WriteSetting("vr", "welcome_complete", "false") &&
            RuntimeConfigFile::WriteSetting("vr", "tutorial_completed", "0")) {
            auto& config = RuntimeConfigFile::Mutable();
            config.vrWelcomeComplete = false;
            config.vrTutorialCompleted = 0;
            mkw::vr::OpenXRSetSettingsPanelOpen(false);
        }
    }));
    Md3UpdateRows(rows);
    rows.push_back(Md3Section("Troubleshooting"));
    rows.push_back(Md3Switch("VR timing log",
                             g_openxrDiagnosticsLogging && !mkw::vr::OpenXRIsRunning()
                                 ? "VR is not running, so nothing is logged yet."
                                 : "Writes VR frame timing to console.log.",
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
                             exportMessage.empty() ? "Copies recent logs and Config.toml to a folder you choose."
                                                   : exportMessage,
                             !g_logExportInProgress.load(std::memory_order_acquire)));
    rows.push_back(Md3Button("Report a problem", Md3Icon::kBugReport, OpenProblemReport, kf::md3::ButtonStyle::Tonal,
                             "Makes a report of this session; nothing is sent unless you choose Send report."));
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
    rows.push_back(Md3Slider("Stick center X", "", -0.3f, 0.3f, 0.01f,
                             [] { return RuntimeConfigFile::Get().vrStickCalibration.center_x; },
                             Md3StickCentre("stick_center_x", &mkw::vr::QuestStickCalibration::center_x),
                             Md3Format("%+.2f")));
    rows.push_back(Md3Slider("Stick center Y", "", -0.3f, 0.3f, 0.01f,
                             [] { return RuntimeConfigFile::Get().vrStickCalibration.center_y; },
                             Md3StickCentre("stick_center_y", &mkw::vr::QuestStickCalibration::center_y),
                             Md3Format("%+.2f")));
    rows.push_back(Md3Text(std::string("Graphics API: ") + GraphicsApiDisplayName()));
    rows.push_back(Md3Section("Quit"));
    if (!g_md3QuitAsked) {
        rows.push_back(Md3Button("Quit KartFrame", Md3Icon::kLogout, [] { g_md3QuitAsked = true; },
                                 kf::md3::ButtonStyle::Danger));
    } else {
        rows.push_back(Md3Button("Quit now", Md3Icon::kLogout, [] { ExitForAuroraWindowClose(); },
                                 kf::md3::ButtonStyle::Danger));
        rows.push_back(Md3Button("Cancel", 0, [] { g_md3QuitAsked = false; }, kf::md3::ButtonStyle::Text));
    }
    return tab;
}

#include "vr/md3_mods_tab.inl"
#include "vr/md3_update_rows.inl"

std::vector<Md3Tab> BuildMd3Tabs(Md3Surface& surface, bool desktop) {
    std::vector<Md3Tab> tabs;
    tabs.reserve(9);
    tabs.push_back(Md3RaceTab(desktop));
    tabs.push_back(Md3DioramaTab());
    tabs.push_back(Md3FirstPersonTab());
    tabs.push_back(Md3SteeringTab());
    tabs.push_back(Md3ControlsTab(surface));
    tabs.push_back(Md3DisplayTab());
    tabs.push_back(Md3AudioTab(desktop));
    tabs.push_back(Md3SystemTab(desktop));
    tabs.push_back(Md3ModsTab());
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

// Menu sounds: what the pointer did in this Update, at the master volume (0 while muted). Only the
// open menu is updated, so nothing sounds with it closed.
void PlayMd3Sounds(Md3Surface& surface) {
    const auto events = surface.menu->TakeEvents();
    if (events.empty()) return;
    const int64_t now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                            std::chrono::steady_clock::now().time_since_epoch()).count();
    kf::md3::sound::PlayEvents(surface.sound, events, now, AudioBackend::Instance().EffectiveGain());
}

void UpdateMd3Surface(Md3Surface& surface, const std::vector<Md3Row>& header, const kf::md3::Pointer& pointer,
                      bool desktop) {
    const bool redrawn = UpdateMd3Menu(surface, header, pointer, desktop);
    PlayMd3Sounds(surface);
    if (redrawn) {
        aurora_imgui_update_dynamic_texture(surface.texture, surface.menu->Canvas().px.data());
    }
}

// The ImGui controller pages ("Advanced mapping") with a way back, in the current context.
void DrawMd3AdvancedMapping(Md3Surface& surface) {
    if (ImGui::Button("< Back to settings")) {
        surface.advanced = false;
        RT_LOG(RT_TAG_RUNTIME) << "settings menu: advanced mapping closed" << std::endl;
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
    UpdateMd3Surface(surface, header, {pointer.valid, pointer.x, pointer.y, pointer.select, pointer.wheel, pointer.nudge}, false);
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
void FinishMd3Introduction();

std::vector<Md3Tab> BuildMd3CrashPage() {
    CrashPrompt& prompt = g_crashPrompt;
    Md3Tab tab{"Crash", Md3Icon::kBugReport, "KartFrame crashed last time", {}};
    auto& rows = tab.rows;
    if (!prompt.summary.empty()) rows.push_back(Md3Text(prompt.summary));
    rows.push_back(Md3Text(
        prompt.sendable ? "Send this report so I can fix the crash? It goes to Sentry, a crash reporting service, and "
                          "only if you choose Send report."
                        : "This build can't send reports. Run collect-logs.sh from the KartFrame tools folder and "
                          "attach the archive to a GitHub issue."));
    rows.push_back(Md3Text("It has the crash reason and stack, the KartFrame version, your GPU and driver, the VR "
                           "settings and the end of the log. Your user name, home folder, computer name and network "
                           "addresses are removed."));
    if (prompt.sendable) {
        rows.push_back(Md3Button("Send report", 0, [] { CrashPromptAnswer("send"); }, kf::md3::ButtonStyle::Filled));
    }
    rows.push_back(Md3Button(prompt.showDetails ? "Hide what's sent" : "See what's sent", 0,
                             [] { g_crashPrompt.showDetails = !g_crashPrompt.showDetails; }));
    rows.push_back(Md3Button("Don't send", 0, [] { CrashPromptAnswer("dont"); }, kf::md3::ButtonStyle::Text));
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
    if (surface.menu->Update(BuildMd3CrashPage(), {}, {pointer.valid, pointer.x, pointer.y, pointer.select, pointer.wheel, pointer.nudge})) {
        aurora_imgui_update_dynamic_texture(surface.texture, surface.menu->Canvas().px.data());
    }
    if (!CrashPromptPending()) g_introductionKind = 0;
    FinishMd3Introduction();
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

// The welcome page and the controller guide (onboarding_overlay.inl) as Material 3 pages on the
// headset panel. False draws the ImGui pages instead.
Md3Surface g_md3Intro;
int g_md3IntroShown = 0;

void FinishMd3Introduction() {
    if (g_introductionKind != 0) return;
    mkw::vr::OpenXRSetIntroductionActive(false);
    mkw::vr::MkwVRPolicySetSettingsVisible(mkw::vr::OpenXRSettingsPanelOpen());
    aurora_set_vr_ui_guide(nullptr);
}

std::vector<Md3Tab> BuildMd3WelcomePage() {
    Md3Tab tab{"Welcome", 0, "Welcome to Mario Kart Wii VR", {}};
    auto& rows = tab.rows;
    rows.push_back(Md3Text("Pick the camera races start with. Point and pull a trigger to choose. You can change it later "
                           "in the settings."));
    static const char* const kDescriptions[]{
        "Original: the game's camera behind the kart. Steer with the stick.",
        "First person: the driver's seat. Grab the wheel with a grip to steer with your hands.",
        "Diorama: the track as a miniature in front of you."};
    const int choice = std::clamp(RuntimeConfigFile::Get().vrDefaultCamera, 0, 2);
    rows.push_back(Md3Segmented("Default camera", kDescriptions[choice], kMd3Cameras,
                                [] { return RuntimeConfigFile::Get().vrDefaultCamera; },
                                [](int i) { RuntimeConfigFile::Mutable().vrDefaultCamera = i; }));
    rows.push_back(Md3Text("In a race, click the right stick for the next camera. A controls guide shows in your first "
                           "race."));
    rows.push_back(Md3Button("Save and start", Md3Icon::kPlayArrow, [] {
        const int camera = RuntimeConfigFile::Get().vrDefaultCamera;
        if (RuntimeConfigFile::WriteSetting("vr", "default_camera", std::to_string(camera)) &&
            RuntimeConfigFile::WriteSetting("vr", "welcome_complete", "true")) {
            RuntimeConfigFile::Mutable().vrWelcomeComplete = true;
            mkw::vr::MkwVRSetCameraMode(static_cast<mkw::vr::CameraMode>(camera));
            mkw::vr::OpenXRSetSettingsPanelOpen(false);
            mkw::vr::OpenXRSetIntroductionActive(false);
            g_introductionKind = 0;
            g_onboardingError.clear();
        } else {
            g_onboardingError = "Could not save your choice. Check the configuration folder permissions.";
        }
    }, kf::md3::ButtonStyle::Filled));
    if (!g_onboardingError.empty()) rows.push_back(Md3Text(g_onboardingError));
    return {tab};
}

// The controller guide's band: per hand a header, an outline of the controller and five callouts
// (key and action), lit while pressed. Aurora shows the panel above and below the band and cuts
// each callout out of it to float next to the tracked controller (AuroraVRUiGuide).
struct Md3Callout {
    std::string key, action;
    bool pressed = false;
};
constexpr float kMd3GuideHeight = 196.0f, kMd3CalloutStep = 26.0f, kMd3CalloutH = 24.0f;

kf::md3::Rect Md3CalloutBox(const kf::md3::Rect& band, int hand, int row) {
    const float column = band.W() * 0.5f, left = band.x0 + column * static_cast<float>(hand);
    const float y = band.y0 + 30.0f + kMd3CalloutStep * static_cast<float>(row);
    return {left + column * 0.43f, y, left + column - 4.0f, y + kMd3CalloutH};
}

// "STICK CLICK" as "Stick click": the button names in sentence case, single letters (A, X) as they are.
std::string Md3KeyName(std::string key) {
    bool allCaps = key.size() > 1;
    for (char ch : key) allCaps = allCaps && !(ch >= 'a' && ch <= 'z');
    if (!allCaps) return key;
    for (size_t i = 1; i < key.size(); ++i) {
        if (key[i] >= 'A' && key[i] <= 'Z') key[i] = static_cast<char>(key[i] - 'A' + 'a');
    }
    return key;
}

void DrawMd3Guide(kf::md3::Kit& kit, const kf::md3::Rect& band, const std::array<std::array<Md3Callout, 5>, 2>& callouts) {
    // Button positions on the outline, from its centre (dp), per callout row.
    static constexpr float kButtons[5][2]{{-8, -9}, {7, 6}, {12, -7}, {0, -21}, {-13, 32}};
    for (int hand = 0; hand < 2; ++hand) {
        const float column = band.W() * 0.5f, left = band.x0 + column * static_cast<float>(hand);
        const uint32_t accent = hand ? 0xF5BE50u : 0x28E1D2u;
        kit.TextSized(left + 8.0f, band.y0 + 16.0f, 10.0f, true, accent, hand ? "Right controller" : "Left controller");
        const float cx = left + column * 0.22f, cy = band.y0 + band.H() * 0.42f;
        kit.Dot(cx, cy, 23.0f, 0x364152u);
        kit.Fill({cx - 13.0f, cy + 9.0f, cx + 12.0f, cy + 66.0f}, 10.0f, 0x364152u);
        for (int row = 0; row < 5; ++row) {
            const Md3Callout& c = callouts[static_cast<size_t>(hand)][static_cast<size_t>(row)];
            const kf::md3::Rect box = Md3CalloutBox(band, hand, row);
            const float bx = cx + kButtons[row][0], by = cy + kButtons[row][1];
            kit.Line(bx, by, box.x0 - 4.0f, box.y0 + 6.0f, 1.0f, accent);
            kit.Dot(bx, by, c.pressed ? 5.0f : 3.5f, c.pressed ? 0xFFFFFFu : accent);
            kit.TextSized(box.x0, box.y0 + 9.0f, 9.0f, true, accent, Md3KeyName(c.key));
            kit.TextSized(box.x0, box.y0 + 21.0f, 11.0f, false, 0xF0F0F0u, c.action);
        }
    }
}

std::array<std::array<Md3Callout, 5>, 2> Md3GuideCallouts(const TutorialInput& input, bool cockpit) {
    const bool swap = RuntimeConfigFile::Get().vrButtonMapping.swapItemTrick;
    const bool swapDrift = RuntimeConfigFile::Get().vrButtonMapping.swapCockpitDriftBrake;
    std::array<std::array<Md3Callout, 5>, 2> c;
    c[0] = {{{ControllerKey(0, 0), "Steer / navigate", std::abs(input.steering_x) > .3f},
             {ControllerKey(0, 1), input.remote ? "Wii Minus" : swap ? "Use / hold item" : "Trick / wheelie", input.trick},
             {ControllerKey(0, 2), input.remote ? "Wii Remote Y" : swap ? "Trick / wheelie" : "Use / hold item", input.item > .5f},
             {"TRIGGER", input.remote ? "Use / hold item" : "Brake / reverse", input.reverse},
             {"GRIP", cockpit ? "Hold wheel" : "Not used", input.ui_grips[0] > .5f}}};
    c[1] = {{{ControllerKey(1, 0), "Change camera", false},
             {ControllerKey(1, 1),
              cockpit && !input.remote ? (swapDrift ? "Brake / confirm" : "Drift / confirm") : "Accelerate / confirm",
              input.confirm},
             {ControllerKey(1, 2), input.remote ? "Look behind" : cockpit && swapDrift ? "Drift / back" : "Brake / back", input.brake},
             {"TRIGGER", input.remote ? "Hop / drift" : "Accelerate", input.accelerate > .5f},
             {"GRIP", cockpit ? "Hold wheel" : "Hop / drift", input.ui_grips[1] > .5f}}};
    return c;
}

constexpr int kMd3GuideRow = 1; // the guide's row on the tutorial page
constexpr float kMd3FrameGuideHeight = 360.0f;

std::vector<Md3Tab> BuildMd3TutorialPage(const TutorialInput& input, bool cockpit) {
    Md3Tab tab{"Controls", 0, cockpit ? "First-person controls" : "Controls", {}};
    auto& rows = tab.rows;
    rows.push_back(Md3Text("The game is paused. Choose Continue when you are ready."));
    if (Md3UseFrameDiagram()) {
        // Steam Frame controllers: the game's controller, with what presses each control now (the
        // Edit controls table).
        rows.push_back(Md3PadGuideRow(input.remote ? mkw::vr::frame::Mode::WiiRemote : mkw::vr::frame::Mode::Gamepad,
                                      cockpit, kMd3FrameGuideHeight));
        rows.push_back(Md3Text(input.remote ? "Point the right controller at the screen to aim. Shake it for a trick."
                                            : "Hold View for the settings. Edit controls on the Controls tab changes the buttons."));
        if (cockpit && RuntimeConfigFile::VrHandSteering()) {
            rows.push_back(Md3Text("Hold a grip near the wheel to steer with it. Let go of both to steer with the stick."));
        }
        if (RuntimeConfigFile::VrFirstPersonToggleClick()) rows.push_back(Md3Text("Click the right stick for the next camera."));
    } else {
    const auto callouts = Md3GuideCallouts(input, cockpit);
    Md3Row guide;
    guide.kind = Md3Row::Kind::Custom;
    guide.height = kMd3GuideHeight;
    for (const auto& hand : callouts) {
        for (const auto& c : hand) guide.support += c.key + c.action + (c.pressed ? "1" : "0") + "|";
    }
    guide.draw = [callouts](kf::md3::Kit& kit, const kf::md3::Rect& band) { DrawMd3Guide(kit, band, callouts); };
    rows.push_back(std::move(guide));
    rows.push_back(Md3Text("Left X + Y: settings. Tap X for a trick, hold X to pause. Wii Remote mode: raise the right "
                           "controller for a trick."));
    if (cockpit) {
        rows.push_back(Md3Text("Hold a grip near the wheel to steer with it. Let go of both to steer with the stick."));
    }
    if (!input.ui_hands[0].valid || !input.ui_hands[1].valid) {
        rows.push_back(Md3Text("Raise your controllers to see the buttons light up."));
    }
    }
    rows.push_back(Md3Button("Continue", Md3Icon::kPlayArrow, [] {
        const unsigned completed = RuntimeConfigFile::Get().vrTutorialCompleted | g_tutorial.bit;
        if (RuntimeConfigFile::WriteSetting("vr", "tutorial_completed", std::to_string(completed))) {
            RuntimeConfigFile::Mutable().vrTutorialCompleted = completed;
            mkw::vr::OpenXRSetSettingsPanelOpen(false);
            mkw::vr::OpenXRSetIntroductionActive(false);
            g_tutorial = {};
            g_introductionKind = 0;
            g_onboardingError.clear();
            mkw::vr::OpenXRRequestTutorialPause();
        } else {
            g_onboardingError = "Could not save tutorial progress. Check the configuration folder permissions.";
        }
    }, kf::md3::ButtonStyle::Filled));
    if (!g_onboardingError.empty()) rows.push_back(Md3Text(g_onboardingError));
    return {tab};
}

bool DrawMd3Introduction(const mkw::vr::OpenXRSettingsPanelPointer& pointer) {
    if (g_introductionKind == 4) return DrawMd3CrashPrompt(pointer);
    if (LegacyMenu() || g_introductionKind < 1 || g_introductionKind > 3) return false;
    Md3Surface& surface = g_md3Intro;
    const int width = static_cast<int>(mkw::vr::kSettingsPanelWidthPixels);
    const int height = static_cast<int>(mkw::vr::kSettingsPanelHeightPixels);
    if (!EnsureMd3Surface(surface, width, height, 1.8f)) return false;
    if (g_md3IntroShown != g_introductionKind) {
        g_md3IntroShown = g_introductionKind;
        surface.menu->SetActiveTab(0); // from the top
    }
    const kf::md3::Pointer md3Pointer{pointer.valid, pointer.x, pointer.y, pointer.select, pointer.wheel, pointer.nudge};
    if (g_introductionKind == 1) {
        if (surface.menu->Update(BuildMd3WelcomePage(), {}, md3Pointer)) {
            aurora_imgui_update_dynamic_texture(surface.texture, surface.menu->Canvas().px.data());
        }
    } else {
        const bool cockpit = g_introductionKind == 3;
        const TutorialInput input = TutorialControls();
        EnsureTutorialControllerModels(input.steamvr);
        const auto page = BuildMd3TutorialPage(input, cockpit);
        if (surface.menu->Update(page, {}, md3Pointer)) {
            aurora_imgui_update_dynamic_texture(surface.texture, surface.menu->Canvas().px.data());
        }
        if (g_introductionKind != 0 && Md3UseFrameDiagram()) {
            aurora_set_vr_ui_guide(nullptr); // the Steam Frame diagram is on the page itself
        } else if (g_introductionKind != 0) {
            // Where the band and the callouts are on the panel, as fractions of it.
            const kf::md3::Rect band = surface.menu->RowBoxOf(BuildMd3TutorialPage(input, cockpit), kMd3GuideRow);
            const float w = mkw::vr::kSettingsPanelWidthPixels / 1.8f, h = mkw::vr::kSettingsPanelHeightPixels / 1.8f;
            AuroraVRUiGuide guide{};
            guide.active = band.H() > 0.0f;
            guide.headerEnd = std::clamp(band.y0 / h, 0.0f, 1.0f);
            guide.footerStart = std::clamp(band.y1 / h, guide.headerEnd, 1.0f);
            for (int hand = 0; hand < 2; ++hand) {
                for (int row = 0; row < 5; ++row) {
                    const kf::md3::Rect box = Md3CalloutBox(band, hand, row);
                    float* uv = guide.labels[hand * 5 + row];
                    uv[0] = box.x0 / w;
                    uv[1] = box.y0 / h;
                    uv[2] = box.x1 / w;
                    uv[3] = box.y1 / h;
                }
            }
            aurora_set_vr_ui_guide(guide.active ? &guide : nullptr);
        }
    }
    FinishMd3Introduction();
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->Pos, ImGuiCond_Always);
    ImGui::SetNextWindowSize(viewport->Size, ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    if (ImGui::Begin("Introduction##md3", nullptr, kMd3WindowFlags)) {
        ImGui::Image(surface.texture, ImVec2(static_cast<float>(width), static_cast<float>(height)));
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
    return true;
}

// KARTFRAME_MENU_ROW_TEST=<file> (a test run, never a player's): once the game is up, every row of
// the headset menu that has a setter is set to another value and back, and <file> gets one line per
// row: the config keys the change wrote, whether the row read the new value back, and whether
// setting the old value restored those keys. Rows that only show in another state (the Custom seat,
// hand steering, vehicle motion) are covered by passes in those states. frame/tools/menu-rows-test.sh
// compares the file with runtime/tests/md3_menu_rows.txt.
std::map<std::string, std::string> Md3ReadConfigKeys() {
    std::map<std::string, std::string> keys;
    std::ifstream file(RuntimeConfigFile::ResolveConfigPath());
    std::string line, section;
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t start = line.find_first_not_of(" \t");
        if (start == std::string::npos || line[start] == '#') continue;
        if (line[start] == '[') {
            section = line.substr(start + 1, line.find(']') - start - 1);
            continue;
        }
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = line.substr(start, eq - start);
        while (!key.empty() && (key.back() == ' ' || key.back() == '\t')) key.pop_back();
        keys[section + "." + key] = line.substr(eq + 1);
    }
    return keys;
}

const Md3Row* Md3FindRow(const std::vector<Md3Tab>& tabs, const std::string& tab, const std::string& label) {
    for (const auto& t : tabs) {
        if (t.label != tab) continue;
        for (const auto& r : t.rows) {
            if (r.label == label) return &r;
        }
    }
    return nullptr;
}

void RunMd3RowTest(const char* path) {
    static Md3Surface surface;
    std::set<std::string> done;
    std::vector<std::string> lines;
    int failures = 0;
    const auto testRow = [&](const std::string& tab, const std::string& label) {
        const std::string id = tab + " / " + label;
        if (done.count(id)) return;
        const auto tabs = BuildMd3Tabs(surface, false);
        const Md3Row* row = Md3FindRow(tabs, tab, label);
        if (row == nullptr) return;
        done.insert(id);
        RT_LOG(RT_TAG_RUNTIME) << "menu row test: " << id << std::endl;
        const auto before = Md3ReadConfigKeys();
        bool readBack = false, restored = true;
        std::function<void()> restore;
        switch (row->kind) {
        case Md3Row::Kind::Switch: {
            if (!row->get_bool || !row->set_bool) return;
            const bool old = row->get_bool();
            row->set_bool(!old);
            const auto fresh = BuildMd3Tabs(surface, false);
            const Md3Row* now = Md3FindRow(fresh, tab, label);
            readBack = now && now->get_bool && now->get_bool() == !old;
            restore = [&, old] { const auto again = BuildMd3Tabs(surface, false); if (const Md3Row* r = Md3FindRow(again, tab, label)) r->set_bool(old); };
            break;
        }
        case Md3Row::Kind::Slider: {
            if (!row->get_float || !row->set_float) return;
            const float old = row->get_float();
            const float step = row->step > 0.0f ? row->step : (row->max - row->min) / 100.0f;
            float target = old > (row->min + row->max) * 0.5f ? row->min + (row->max - row->min) * 0.25f
                                                              : row->min + (row->max - row->min) * 0.75f;
            target = row->min + std::round((target - row->min) / step) * step;
            row->set_float(target);
            const auto fresh = BuildMd3Tabs(surface, false);
            const Md3Row* now = Md3FindRow(fresh, tab, label);
            readBack = now && now->get_float && std::fabs(now->get_float() - target) <= step * 0.5f + 1.0e-3f;
            restore = [&, old] { const auto again = BuildMd3Tabs(surface, false); if (const Md3Row* r = Md3FindRow(again, tab, label)) r->set_float(old); };
            break;
        }
        case Md3Row::Kind::Segmented:
        case Md3Row::Kind::Menu: {
            if (!row->get_index || !row->set_index || row->options.size() < 2) return;
            const int old = row->get_index();
            const int target = (std::max(old, 0) + 1) % static_cast<int>(row->options.size());
            row->set_index(target);
            const auto fresh = BuildMd3Tabs(surface, false);
            const Md3Row* now = Md3FindRow(fresh, tab, label);
            readBack = now && now->get_index && now->get_index() == target;
            restore = [&, old] { const auto again = BuildMd3Tabs(surface, false); if (const Md3Row* r = Md3FindRow(again, tab, label)) r->set_index(old); };
            break;
        }
        default:
            return;
        }
        const auto after = Md3ReadConfigKeys();
        std::vector<std::string> changed;
        for (const auto& [key, value] : after) {
            const auto it = before.find(key);
            if (it == before.end() || it->second != value) changed.push_back(key);
        }
        restore();
        const auto back = Md3ReadConfigKeys();
        for (const auto& key : changed) {
            const auto was = before.find(key);
            const auto now = back.find(key);
            if (was == before.end() || (now != back.end() && now->second == was->second)) continue;
            // The same number written another way (1.0 and 1.000000) is restored too.
            char* end1 = nullptr;
            char* end2 = nullptr;
            const double a = now != back.end() ? std::strtod(now->second.c_str(), &end1) : 0.0;
            const double b = std::strtod(was->second.c_str(), &end2);
            if (now == back.end() || end1 == now->second.c_str() || end2 == was->second.c_str() || std::fabs(a - b) > 1.0e-5)
                restored = false;
        }
        if (!row->enabled) readBack = true; // greyed out: it may show something else (the Race camera outside a race)
        std::string line = id + ":";
        for (const auto& key : changed) line += " " + key;
        if (changed.empty()) line += " (no key)";
        if (!readBack) line += " READ-FAIL";
        if (!restored) line += " RESTORE-FAIL";
        if (changed.empty() || !readBack || !restored) ++failures;
        lines.push_back(line);
    };
    const auto pass = [&] {
        for (const auto& tab : BuildMd3Tabs(surface, false)) {
            for (const auto& row : tab.rows) testRow(tab.label, row.label);
        }
    };
    const auto set = [&](const char* tab, const char* label, auto apply) {
        const auto tabs = BuildMd3Tabs(surface, false);
        if (const Md3Row* r = Md3FindRow(tabs, tab, label)) apply(*r);
    };
    pass();
    // The rows of other states, each state set through its own row and put back after.
    const int seat = g_vrFirstPersonSeat;
    set("First person", "Seat", [](const Md3Row& r) { r.set_index(1); });
    pass();
    set("First person", "Seat", [](const Md3Row& r) { r.set_index(0); });
    const bool follow = RuntimeConfigFile::VrFirstPersonFollowVehicleMotion();
    set("First person", "Follow vehicle motion", [](const Md3Row& r) { r.set_bool(true); });
    const bool hand = g_vrHandSteering;
    set("Steering", "Hand steering (by heurazy)", [](const Md3Row& r) { r.set_bool(true); });
    pass();
    set("Steering", "Hand steering (by heurazy)", [hand](const Md3Row& r) { r.set_bool(hand); });
    set("First person", "Follow vehicle motion", [follow](const Md3Row& r) { r.set_bool(follow); });
    set("First person", "Seat", [seat](const Md3Row& r) { r.set_index(seat); });
    // Edit controls: one control per mode given another Steam Frame button the way a press does
    // (frame::Edit), then the table put back.
    const auto editRow = [&](mkw::vr::frame::Mode mode, mkw::vr::frame::Target target, mkw::vr::frame::Button button) {
        namespace fr = mkw::vr::frame;
        const std::string id = std::string("Edit controls / ") + Md3ModeName(mode) + " / " + Md3TargetTitle(mode, target);
        RT_LOG(RT_TAG_RUNTIME) << "menu row test: " << id << std::endl;
        const auto savedPad = RuntimeConfigFile::Get().vrFrameGamepad;
        const auto savedWii = RuntimeConfigFile::Get().vrFrameRemote;
        const auto before = Md3ReadConfigKeys();
        fr::Edit edit;
        edit.Begin(mode, Md3EditTable(mode));
        edit.Choose(target);
        const fr::Face face = RuntimeConfigFile::Get().vrFaceButtons;
        edit.Update(0, 0.011f, false, face);
        const bool pressed = edit.Update(fr::Bit(button), 0.011f, false, face) == fr::Edit::Event::Changed;
        if (pressed) RuntimeConfigFile::SetVrFrameTable(mode, edit.View().table);
        const bool readBack =
            pressed && Md3EditTable(mode)[static_cast<size_t>(target)] == fr::Bit(fr::SlotOf(button, face));
        const auto after = Md3ReadConfigKeys();
        std::vector<std::string> changed;
        for (const auto& [key, value] : after) {
            const auto it = before.find(key);
            if (it == before.end() || it->second != value) changed.push_back(key);
        }
        RuntimeConfigFile::SetVrFrameTable(mode, mode == fr::Mode::Gamepad ? savedPad : savedWii);
        const auto back = Md3ReadConfigKeys();
        bool restored = RuntimeConfigFile::Get().vrFrameGamepad == savedPad && RuntimeConfigFile::Get().vrFrameRemote == savedWii;
        for (const auto& key : changed) {
            const auto was = before.find(key);
            const auto now = back.find(key);
            if (was != before.end() && (now == back.end() || now->second != was->second)) restored = false;
        }
        std::string line = id + ":";
        for (const auto& key : changed) line += " " + key;
        if (changed.empty()) line += " (no key)";
        if (!readBack) line += " READ-FAIL";
        if (!restored) line += " RESTORE-FAIL";
        if (changed.empty() || !readBack || !restored) ++failures;
        lines.push_back(line);
    };
    editRow(mkw::vr::frame::Mode::Gamepad, mkw::vr::frame::Target::X, mkw::vr::frame::Button::RightBumper);
    editRow(mkw::vr::frame::Mode::Gamepad, mkw::vr::frame::Target::L, mkw::vr::frame::Button::Y);
    editRow(mkw::vr::frame::Mode::WiiRemote, mkw::vr::frame::Target::One, mkw::vr::frame::Button::Menu);
    std::sort(lines.begin(), lines.end());
    std::ofstream out(path, std::ios::trunc);
    for (const auto& line : lines) out << line << '\n';
    RT_LOG(RT_TAG_RUNTIME) << "menu row test: " << lines.size() << " rows, " << failures << " failing, written to "
                           << path << std::endl;
}

// KARTFRAME_MENU_RENDER=<dir> (a test run): every page of the headset menu, from the real rows and
// the current settings, written as a full-height PPM per page (no scrolling), plus the states the
// owner reviews: Diorama in and outside a race, Developer open, a held slider, the crash question,
// the welcome page and the controller guide.
void Md3WritePage(const std::string& path, const std::vector<Md3Tab>& tabs, int tab,
                  const std::vector<Md3Row>& header, const kf::md3::Pointer* press = nullptr) {
    constexpr int kWidth = 1440, kTall = 1080 * 6;
    constexpr float kPx = 1.8f;
    kf::md3::SettingsMenu menu(kWidth, kTall, kPx);
    menu.SetActiveTab(tab);
    menu.Update(tabs, header, {});
    if (press) {
        menu.Update(tabs, header, *press);
        menu.Invalidate();
        menu.Update(tabs, header, *press);
    }
    float bottom = 0.0f;
    for (int i = 0; i < static_cast<int>(tabs[static_cast<size_t>(tab)].rows.size()); ++i) {
        bottom = std::max(bottom, menu.RowBoxOf(tabs, i).y1);
    }
    const int height = std::clamp(static_cast<int>(std::ceil((bottom + 24.0f) * kPx)), 1080, kTall);
    const auto& canvas = menu.Canvas();
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << "P6\n" << canvas.w << ' ' << height << "\n255\n";
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < canvas.w; ++x) {
            const uint32_t p = canvas.px[static_cast<size_t>(y) * static_cast<size_t>(canvas.w) + static_cast<size_t>(x)];
            const char rgb[3] = {static_cast<char>(p & 255), static_cast<char>((p >> 8) & 255),
                                 static_cast<char>((p >> 16) & 255)};
            out.write(rgb, 3);
        }
    }
}

void RunMd3Render(const std::string& dir) {
    static Md3Surface surface;
    const std::vector<Md3Row> header{
        Md3Button("Close", Md3Icon::kClose, [] {}, kf::md3::ButtonStyle::Text),
        Md3Button("Recenter", Md3Icon::kRecenter, [] {}),
    };
    const char* const names[]{"01-race", "02-diorama-race", "03-first-person", "04-steering", "05-controls",
                              "06-display", "07-audio", "08-system"};
    g_md3RaceOverride = 1;
    auto tabs = BuildMd3Tabs(surface, false);
    for (int t = 0; t < static_cast<int>(std::min(tabs.size(), std::size(names))); ++t) Md3WritePage(dir + "/" + names[t] + ".ppm", tabs, t, header);
    g_md3RaceOverride = 0;
    Md3WritePage(dir + "/02b-diorama-menus.ppm", BuildMd3Tabs(surface, false), 1, header);
    g_md3RaceOverride = 1;
    const bool developer = g_md3DeveloperOpen, tuning = g_md3TuningOpen, hand = g_vrHandSteering;
    g_md3DeveloperOpen = true;
    Md3WritePage(dir + "/08b-system-developer.ppm", BuildMd3Tabs(surface, false), 7, header);
    g_md3DeveloperOpen = developer;
    g_vrHandSteering = true;
    g_md3TuningOpen = true;
    Md3WritePage(dir + "/04b-steering-hand-tuning.ppm", BuildMd3Tabs(surface, false), 3, header);
    g_vrHandSteering = hand;
    g_md3TuningOpen = tuning;
    {
        // The Master slider held at its own value (so nothing changes).
        tabs = BuildMd3Tabs(surface, false);
        kf::md3::SettingsMenu probe(1440, 1080 * 6, 1.8f);
        probe.SetActiveTab(6);
        for (const auto& item : probe.Layout(tabs, header)) {
            if (item.part != kf::md3::SettingsMenu::Item::Part::Row || item.index != 0) continue;
            const float t = static_cast<float>(g_audioVolumePercent) / 100.0f;
            const float x = item.rect.x0 + t * (item.rect.W() - (76.0f + 16.0f));
            const kf::md3::Pointer press{true, x * 1.8f, item.rect.Cy() * 1.8f, true, 0.0f, 0};
            Md3WritePage(dir + "/07b-audio-slider-held.ppm", tabs, 6, header, &press);
        }
    }
    {
        // Outside a race, the pointer on the greyed-out Race camera row: its tooltip says why.
        g_md3RaceOverride = 0;
        tabs = BuildMd3Tabs(surface, false);
        const auto& rows = tabs[0].rows;
        for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
            if (rows[static_cast<size_t>(i)].label != "Race camera") continue;
            kf::md3::SettingsMenu probe(1440, 1080 * 6, 1.8f);
            const kf::md3::Rect box = probe.RowBoxOf(tabs, i);
            const kf::md3::Pointer hover{true, (box.x0 + 150.0f) * 1.8f, box.Cy() * 1.8f, false, 0.0f, 0};
            Md3WritePage(dir + "/01b-race-tooltip.ppm", tabs, 0, header, &hover);
        }
    }
    g_md3RaceOverride = -1;
    // The crash question, as after a crash in a build that can send.
    CrashPrompt saved = g_crashPrompt;
    g_crashPrompt.loaded = g_crashPrompt.pending = g_crashPrompt.sendable = true;
    g_crashPrompt.summary = "KartFrame stopped: SIGSEGV (a crash) in the game thread, 12 minutes into the session.";
    g_crashPrompt.details = "event: crash\nsignal: SIGSEGV\nversion: KartFrame (this build)\nstack:\n  #00 ...\n  #01 ...";
    Md3WritePage(dir + "/09-crash-question.ppm", BuildMd3CrashPage(), 0, {});
    g_crashPrompt.showDetails = true;
    Md3WritePage(dir + "/09b-crash-whats-sent.ppm", BuildMd3CrashPage(), 0, {});
    g_crashPrompt = saved;
    Md3WritePage(dir + "/10-welcome.ppm", BuildMd3WelcomePage(), 0, {});
    TutorialInput input = TutorialControls();
    input.remote = false;
    Md3WritePage(dir + "/11-guide-third-person.ppm", BuildMd3TutorialPage(input, false), 0, {});
    Md3WritePage(dir + "/11b-guide-first-person.ppm", BuildMd3TutorialPage(input, true), 0, {});
    input.remote = true;
    Md3WritePage(dir + "/11c-guide-wii-remote-third-person.ppm", BuildMd3TutorialPage(input, false), 0, {});
    Md3WritePage(dir + "/11d-guide-wii-remote-first-person.ppm", BuildMd3TutorialPage(input, true), 0, {});
    // Edit controls: each mode, and a control waiting for a button.
    Md3OpenEdit();
    g_md3Edit.mode = mkw::vr::frame::Mode::Gamepad;
    g_md3Edit.edit.Begin(g_md3Edit.mode, Md3EditTable(g_md3Edit.mode));
    Md3WritePage(dir + "/12-edit-controls-gamepad.ppm", BuildMd3EditPage(), 0, Md3EditHeader());
    g_md3Edit.mode = mkw::vr::frame::Mode::WiiRemote;
    g_md3Edit.edit.Begin(g_md3Edit.mode, Md3EditTable(g_md3Edit.mode));
    Md3WritePage(dir + "/12b-edit-controls-wii-remote.ppm", BuildMd3EditPage(), 0, Md3EditHeader());
    Md3EditChoose(mkw::vr::frame::Target::Plus);
    for (int i = 0; i < 42; ++i) g_md3Edit.edit.Update(0, 0.1f, false); // into the countdown
    Md3WritePage(dir + "/12c-edit-controls-wii-remote-listening.ppm", BuildMd3EditPage(), 0, Md3EditHeader());
    g_md3Edit = {};
    RunMd3ModsRender(dir, header);
    RT_LOG(RT_TAG_RUNTIME) << "menu render: pages written to " << dir << std::endl;
}

void RunMd3RowTestOnce() {
    static bool ran = false;
    if (ran || g_presentedFrame < 300) return;
    ran = true;
    if (const char* dir = std::getenv("KARTFRAME_MENU_RENDER"); dir && *dir) RunMd3Render(dir);
    if (const char* path = std::getenv("KARTFRAME_MENU_ROW_TEST"); path && *path) RunMd3RowTest(path);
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
        Md3Button("Close", Md3Icon::kClose,
                  [] {
                      SetTopBarVisible(false);
                      RT_LOG(RT_TAG_RUNTIME) << "settings menu: desktop window closed" << std::endl;
                  },
                  kf::md3::ButtonStyle::Text),
        Md3Button("Recenter", Md3Icon::kRecenter, [] { mkw::vr::OpenXRRequestRecenter(); },
                  kf::md3::ButtonStyle::Tonal, {}, mkw::vr::OpenXRIsRunning()),
    };
    const bool redrawn = UpdateMd3Menu(surface, header, pointer, true);
    PlayMd3Sounds(surface);
    if (redrawn) {
        aurora_imgui_update_dynamic_texture(surface.texture, surface.menu->Canvas().px.data());
        // KARTFRAME_MENU_DESKTOP_DUMP=<dir> (a test run): each redraw of this window as a PPM, and where it is.
        static const char* dump = std::getenv("KARTFRAME_MENU_DESKTOP_DUMP");
        static int dumped = 0;
        if (dump && *dump && dumped < 40) {
            if (dumped == 0) {
                RT_LOG(RT_TAG_RUNTIME) << "settings menu: desktop window at " << origin.x << "," << origin.y << " scale "
                                       << scale << std::endl;
            }
            char name[32];
            std::snprintf(name, sizeof(name), "/desktop-%02d.ppm", dumped++);
            const auto& canvas = surface.menu->Canvas();
            std::ofstream out(std::string(dump) + name, std::ios::binary | std::ios::trunc);
            out << "P6\n" << canvas.w << ' ' << canvas.h << "\n255\n";
            for (uint32_t p : canvas.px) {
                const char rgb[3] = {static_cast<char>(p & 255), static_cast<char>((p >> 8) & 255),
                                     static_cast<char>((p >> 16) & 255)};
                out.write(rgb, 3);
            }
        }
    }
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
