// Steam Frame controllers in the Material 3 menu (included by md3_settings_menu.inl): the diagram with
// what each input does (the controls guide and Edit controls share it), and Edit controls itself:
// choose an action, press the button that should do it. The table is frame_bindings.h's, saved in
// Config.toml ([vr_frame_gamepad], [vr_frame_wii_remote]); openxr_input.cpp maps through it.

namespace frame = mkw::vr::frame;
using kf::md3::FramePart;

// Accent colours of the two hands, as their rays in the headset.
constexpr uint32_t kMd3LeftHand = 0x28E1D2u, kMd3RightHand = 0xF5BE50u;

struct Md3FrameLabel {
    FramePart part;
    std::string key, action;
};

// The diagram's state: what each input does in `remote` mode (else Gamepad), in first person or not.
struct Md3FrameDiagram {
    std::array<std::vector<Md3FrameLabel>, 2> labels;
    std::array<uint32_t, 2> lit{};
};

const char* Md3GamepadName(frame::GamepadAction a) {
    return frame::kGamepadActionNames[static_cast<size_t>(a)].data();
}
const char* Md3RemoteName(frame::RemoteAction a) {
    return frame::kRemoteActionNames[static_cast<size_t>(a)].data();
}

// The parts a button lights.
FramePart Md3PartOf(frame::Button b) {
    switch (b) {
    case frame::Button::A: return FramePart::A;
    case frame::Button::B: return FramePart::B;
    case frame::Button::X: return FramePart::X;
    case frame::Button::Y: return FramePart::Y;
    case frame::Button::Menu: return FramePart::Menu;
    case frame::Button::LeftBumper:
    case frame::Button::RightBumper: return FramePart::Bumper;
    default: return FramePart::Dpad;
    }
}

Md3FrameDiagram Md3FrameLabels(bool remote, bool cockpit, const frame::GamepadBindings& pad,
                               const frame::RemoteBindings& wii, uint32_t held) {
    const auto name = [&](frame::Button b) -> std::string {
        const size_t i = static_cast<size_t>(b);
        return remote ? Md3RemoteName(wii[i]) : Md3GamepadName(pad[i]);
    };
    Md3FrameDiagram d;
    const bool wheel = cockpit && RuntimeConfigFile::VrHandSteering();
    const std::string grips = wheel ? "Hold the wheel" : remote ? "None" : "Drift";
    const bool camera = RuntimeConfigFile::VrFirstPersonToggleClick();
    // The D-pad: one line, its four directions.
    std::string dpad;
    const bool own = !remote && pad[7] == frame::GamepadAction::DpadUp && pad[8] == frame::GamepadAction::DpadDown &&
                     pad[9] == frame::GamepadAction::DpadLeft && pad[10] == frame::GamepadAction::DpadRight;
    bool none = true;
    for (size_t i = 7; i < 11; ++i) none = none && (remote ? wii[i] == frame::RemoteAction::None : pad[i] == frame::GamepadAction::None);
    if (own) {
        dpad = "Up: trick";
    } else if (none) {
        dpad = "None";
    } else {
        dpad = "Up: " + name(frame::Button::DpadUp) + ", down: " + name(frame::Button::DpadDown) +
               ", left: " + name(frame::Button::DpadLeft) + ", right: " + name(frame::Button::DpadRight);
    }
    d.labels[0] = {{FramePart::Bumper, "Left bumper", name(frame::Button::LeftBumper)},
                   {FramePart::Trigger, "Left trigger", remote ? "Use item (Z)" : "Reverse"},
                   {FramePart::View, "View", remote ? "Hold: settings" : "Back. Hold: settings"},
                   {FramePart::Dpad, "D-pad", dpad},
                   {FramePart::Stick, "Left stick", remote ? "Nunchuk stick" : "Steer"},
                   {FramePart::Grip, "Left grip", grips}};
    d.labels[1] = {{FramePart::Bumper, "Right bumper", name(frame::Button::RightBumper)},
                   {FramePart::Trigger, "Right trigger", remote ? "Drift (B)" : "Accelerate"},
                   {FramePart::Menu, "Menu", name(frame::Button::Menu)},
                   {FramePart::Y, "Y", name(frame::Button::Y)},
                   {FramePart::X, "X", name(frame::Button::X)},
                   {FramePart::B, "B", name(frame::Button::B)},
                   {FramePart::A, "A", name(frame::Button::A)},
                   {FramePart::Stick, "Right stick",
                    std::string(remote ? "Up: Wii 1, down: Wii 2" : "Tricks") + (camera ? ". Click: next camera" : "")},
                   {FramePart::Grip, "Right grip", grips}};
    for (size_t i = 0; i < frame::kButtons; ++i) {
        if (!(held & (1u << i))) continue;
        const auto b = static_cast<frame::Button>(i);
        const int hand = b == frame::Button::LeftBumper || i >= 7 ? 0 : 1;
        d.lit[static_cast<size_t>(hand)] |= 1u << static_cast<int>(Md3PartOf(b));
    }
    return d;
}

// Lit triggers, grips and sticks from the controllers' own state (the guide).
void Md3LightAnalog(Md3FrameDiagram& d) {
    const auto ui = mkw::vr::OpenXRReadUiSnapshot();
    for (int hand = 0; hand < 2; ++hand) {
        const auto& b = ui.buttons[static_cast<size_t>(hand)];
        auto& lit = d.lit[static_cast<size_t>(hand)];
        if (b.trigger > 0.5f) lit |= 1u << static_cast<int>(FramePart::Trigger);
        if (b.squeeze > 0.5f) lit |= 1u << static_cast<int>(FramePart::Grip);
        if (std::fabs(b.stick_x) > 0.4f || std::fabs(b.stick_y) > 0.4f || b.thumbstick_click)
            lit |= 1u << static_cast<int>(FramePart::Stick);
    }
}

// `s` cut to `width` at `size` dp, ending in "..." when cut.
std::string Md3FitSized(kf::md3::Kit& kit, float size, bool medium, const std::string& s, float width) {
    if (kit.TextWidthSized(size, medium, s) <= width) return s;
    std::string cut = s;
    while (!cut.empty() && kit.TextWidthSized(size, medium, cut + "...") > width) cut.pop_back();
    return cut + "...";
}

// The drawing in the middle, each hand's labels on its side with a line to the part.
void DrawMd3FrameDiagram(kf::md3::Kit& kit, const kf::md3::Rect& r, const Md3FrameDiagram& d) {
    const float artW = std::min(r.W() * 0.42f, r.H() * kf::md3::FrameArtAspect());
    const kf::md3::Rect artBox{r.Cx() - artW * 0.5f, r.y0, r.Cx() + artW * 0.5f, r.y1};
    const kf::md3::FrameArt art = kf::md3::DrawFrameControllers(kit, artBox, d.lit);
    constexpr float kLabelH = 30.0f, kGap = 14.0f;
    for (int hand = 0; hand < 2; ++hand) {
        const auto& labels = d.labels[static_cast<size_t>(hand)];
        const uint32_t accent = hand ? kMd3RightHand : kMd3LeftHand;
        struct Placed {
            const Md3FrameLabel* label;
            float ax, ay, y;
        };
        std::vector<Placed> placed;
        for (const auto& l : labels) {
            const auto& p = art.anchor[static_cast<size_t>(hand)][static_cast<size_t>(l.part)];
            if (p.valid) placed.push_back({&l, p.x, p.y, p.y});
        }
        std::stable_sort(placed.begin(), placed.end(), [](const Placed& a, const Placed& b) { return a.ay < b.ay; });
        // Spread the labels so none overlap, inside the row.
        float y = r.y0 + kLabelH * 0.5f;
        for (auto& p : placed) {
            p.y = std::max(p.y, y);
            y = p.y + kLabelH;
        }
        float bottom = r.y1 - kLabelH * 0.5f;
        for (auto it = placed.rbegin(); it != placed.rend(); ++it) {
            it->y = std::min(it->y, bottom);
            bottom = it->y - kLabelH;
        }
        const float edge = hand ? art.box.x1 + kGap : art.box.x0 - kGap;
        const float textX = hand ? edge + 8.0f : edge - 8.0f;
        const int align = hand ? 0 : 2;
        const float maxW = hand ? r.x1 - textX : textX - r.x0;
        for (const auto& p : placed) {
            const bool lit = (d.lit[static_cast<size_t>(hand)] >> static_cast<int>(p.label->part)) & 1u;
            kit.Line(edge, p.y, p.ax, p.ay, 1.0f, accent, 0.8f);
            kit.Dot(p.ax, p.ay, lit ? 4.5f : 3.0f, lit ? 0xFFFFFFu : accent);
            kit.TextSized(textX, p.y - 3.0f, 10.0f, true, accent, Md3FitSized(kit, 10.0f, true, p.label->key, maxW), align);
            kit.TextSized(textX, p.y + 11.0f, 12.0f, false, 0xF0F0F0u, Md3FitSized(kit, 12.0f, false, p.label->action, maxW),
                          align);
        }
    }
}

// The diagram as a row; its support string carries what it shows, so it redraws when that changes.
Md3Row Md3FrameDiagramRow(const Md3FrameDiagram& d, float height) {
    Md3Row row;
    row.kind = Md3Row::Kind::Custom;
    row.height = height;
    for (const auto& hand : d.labels) {
        for (const auto& l : hand) row.support += l.key + ":" + l.action + "|";
    }
    row.support += std::to_string(d.lit[0]) + "," + std::to_string(d.lit[1]);
    row.draw = [d](kf::md3::Kit& kit, const kf::md3::Rect& r) { DrawMd3FrameDiagram(kit, r, d); };
    return row;
}

// The Steam Frame diagram is used unless VR runs with other controllers (those keep the 3D guide).
bool Md3UseFrameDiagram() {
    return !mkw::vr::OpenXRIsRunning() || mkw::vr::OpenXRReadFrameButtons().layout;
}

// ---- Edit controls ----

struct Md3EditState {
    bool open = false;
    int mode = 1;          // 0 Wii Remote + Nunchuk, 1 Gamepad (as the VR controllers row)
    int listening = -1;    // the action waiting for a button
    bool armed = false;    // every button was released since listening began
    bool hold_select = false; // the button that answered also selects: hold the pointer until it is let go
    std::chrono::steady_clock::time_point since{};
    std::string note;      // what the last change left without a button
};
Md3EditState g_md3Edit;
constexpr float kMd3ListenSeconds = 6.0f;

// The actions Edit controls lists, per mode.
const std::vector<int>& Md3EditActions(int mode) {
    static const std::vector<int> gamepad{1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    static const std::vector<int> remote{1, 2, 3, 4, 5, 6};
    return mode == 0 ? remote : gamepad;
}
std::string Md3EditActionName(int mode, int action) {
    return mode == 0 ? Md3RemoteName(static_cast<frame::RemoteAction>(action))
                     : Md3GamepadName(static_cast<frame::GamepadAction>(action));
}
uint32_t Md3EditButtonsFor(int mode, int action) {
    const auto& c = RuntimeConfigFile::Get();
    return mode == 0 ? frame::ButtonsFor(c.vrFrameRemote, static_cast<frame::RemoteAction>(action))
                     : frame::ButtonsFor(c.vrFrameGamepad, static_cast<frame::GamepadAction>(action));
}
std::string Md3ButtonList(uint32_t mask) {
    std::string out;
    for (size_t i = 0; i < frame::kButtons; ++i) {
        if (!(mask & (1u << i))) continue;
        if (!out.empty()) out += " or ";
        out += frame::kButtonNames[i];
    }
    return out.empty() ? "none" : out;
}

// `button` now does `action` in `mode`, saved. Returns what lost its only button, for the note.
std::string Md3EditBind(int mode, int action, frame::Button button) {
    auto& c = RuntimeConfigFile::Mutable();
    const size_t i = static_cast<size_t>(button);
    int before = 0;
    if (mode == 0) {
        auto table = c.vrFrameRemote;
        before = static_cast<int>(table[i]);
        frame::Bind(table, static_cast<frame::RemoteAction>(action), button);
        RuntimeConfigFile::SetVrFrameRemote(table);
    } else {
        auto table = c.vrFrameGamepad;
        before = static_cast<int>(table[i]);
        frame::Bind(table, static_cast<frame::GamepadAction>(action), button);
        RuntimeConfigFile::SetVrFrameGamepad(table);
    }
    RT_LOG(RT_TAG_RUNTIME) << "edit controls: " << (mode == 0 ? "Wii Remote" : "Gamepad") << " "
                           << frame::kButtonNames[i] << " -> " << Md3EditActionName(mode, action) << std::endl;
    if (before != 0 && before != action && Md3EditButtonsFor(mode, before) == 0) {
        return Md3EditActionName(mode, before) + " has no button now.";
    }
    return {};
}

void Md3EditReset(int mode) {
    if (mode == 0) {
        RuntimeConfigFile::SetVrFrameRemote(frame::kRemoteDefaults);
    } else {
        RuntimeConfigFile::SetVrFrameGamepad(frame::kGamepadDefaults);
    }
    g_md3Edit.listening = -1;
    g_md3Edit.note.clear();
    RT_LOG(RT_TAG_RUNTIME) << "edit controls: " << (mode == 0 ? "Wii Remote" : "Gamepad") << " reset to defaults"
                           << std::endl;
}

// Each frame: a listening action takes the first button pressed after all were let go, or gives up.
void UpdateMd3Edit() {
    auto& e = g_md3Edit;
    const auto buttons = mkw::vr::OpenXRReadFrameButtons();
    if (e.hold_select && buttons.held == 0) e.hold_select = false;
    if (e.listening < 0) return;
    if (std::chrono::duration<float>(std::chrono::steady_clock::now() - e.since).count() > kMd3ListenSeconds) {
        e.listening = -1;
        return;
    }
    if (!e.armed) {
        e.armed = buttons.held == 0;
        return;
    }
    if (buttons.held == 0) return;
    for (size_t i = 0; i < frame::kButtons; ++i) {
        if (buttons.held & (1u << i)) {
            e.note = Md3EditBind(e.mode, e.listening, static_cast<frame::Button>(i));
            break;
        }
    }
    e.listening = -1;
    e.hold_select = true;
}

// While an action listens, and until the button that answered is let go, the pointer does not click
// (A and the triggers also select).
kf::md3::Pointer Md3EditPointer(kf::md3::Pointer p) {
    if (g_md3Edit.listening >= 0 || g_md3Edit.hold_select) p.down = false;
    return p;
}

void Md3OpenEdit() {
    g_md3Edit = {};
    g_md3Edit.open = true;
    g_md3Edit.mode = g_vrControllerMode == 0 ? 0 : 1;
    RT_LOG(RT_TAG_RUNTIME) << "settings menu: edit controls opened" << std::endl;
}

std::vector<Md3Tab> BuildMd3EditPage() {
    auto& e = g_md3Edit;
    Md3Tab tab{"Edit controls", Md3Icon::kStadiaController, "Edit controls", {}};
    auto& rows = tab.rows;
    rows.push_back(Md3Segmented("Controller mode", "Which mode's buttons to change. The VR controllers row picks the one in use.",
                                {"Wii Remote + Nunchuk", "Gamepad"}, [] { return g_md3Edit.mode; },
                                [](int i) {
                                    g_md3Edit.mode = i;
                                    g_md3Edit.listening = -1;
                                    g_md3Edit.note.clear();
                                }));
    const auto& c = RuntimeConfigFile::Get();
    const bool frameLayout = mkw::vr::OpenXRReadFrameButtons().layout;
    auto diagram = Md3FrameLabels(e.mode == 0, false, c.vrFrameGamepad, c.vrFrameRemote,
                                  mkw::vr::OpenXRReadFrameButtons().held);
    rows.push_back(Md3FrameDiagramRow(diagram, 330.0f));
    rows.push_back(Md3Section("Buttons"));
    const int remaining = e.listening >= 0
                              ? std::max(0, static_cast<int>(std::ceil(
                                                kMd3ListenSeconds - std::chrono::duration<float>(
                                                                        std::chrono::steady_clock::now() - e.since)
                                                                        .count())))
                              : 0;
    for (int action : Md3EditActions(e.mode)) {
        const std::string name = Md3EditActionName(e.mode, action);
        const uint32_t mask = Md3EditButtonsFor(e.mode, action);
        std::string label = e.listening == action
                                ? name + ": press a button (" + std::to_string(remaining) + ")"
                                : name + ": " + Md3ButtonList(mask);
        std::string tip;
        if (!frameLayout) {
            tip = "Needs the Steam Frame controllers.";
        } else if (e.mode == 1 && action == static_cast<int>(frame::GamepadAction::Accelerate)) {
            tip = "The right trigger accelerates too.";
        } else if (e.mode == 1 && action == static_cast<int>(frame::GamepadAction::Brake)) {
            tip = "A View tap goes back too.";
        } else if (e.mode == 1 && action == static_cast<int>(frame::GamepadAction::Drift)) {
            tip = "The grips drift too, unless they hold the wheel.";
        } else if (mask == 0) {
            tip = "No button does this.";
        }
        rows.push_back(Md3Button(std::move(label), 0,
                                 [action] {
                                     auto& s = g_md3Edit;
                                     if (s.listening == action) {
                                         s.listening = -1;
                                         return;
                                     }
                                     s.listening = action;
                                     s.armed = false;
                                     s.since = std::chrono::steady_clock::now();
                                     s.note.clear();
                                 },
                                 e.listening == action ? kf::md3::ButtonStyle::Filled : kf::md3::ButtonStyle::Tonal,
                                 std::move(tip), frameLayout));
    }
    if (!e.note.empty()) rows.push_back(Md3Text(e.note));
    rows.push_back(Md3Button("Reset to defaults", Md3Icon::kRestartAlt, [] { Md3EditReset(g_md3Edit.mode); },
                             kf::md3::ButtonStyle::Text));
    return {tab};
}

std::vector<Md3Row> Md3EditHeader() {
    return {Md3Button("Done", Md3Icon::kCheck,
                      [] {
                          g_md3Edit = {};
                          RT_LOG(RT_TAG_RUNTIME) << "settings menu: edit controls closed" << std::endl;
                      },
                      kf::md3::ButtonStyle::Filled)};
}

// The menu's page on `surface` this frame: Edit controls when it is open (from the top; the tab the
// menu was on comes back after), else the tabs.
bool UpdateMd3Menu(Md3Surface& surface, const std::vector<Md3Row>& header, const kf::md3::Pointer& pointer, bool desktop) {
    if (g_md3Edit.open) {
        UpdateMd3Edit();
        if (!surface.editing) {
            surface.editing = true;
            surface.tab_before_edit = surface.menu->ActiveTab();
            surface.menu->SetActiveTab(0);
        }
        return surface.menu->Update(BuildMd3EditPage(), Md3EditHeader(), Md3EditPointer(pointer));
    }
    if (surface.editing) {
        surface.editing = false;
        surface.menu->SetActiveTab(surface.tab_before_edit);
    }
    return surface.menu->Update(BuildMd3Tabs(surface, desktop), header, pointer);
}
