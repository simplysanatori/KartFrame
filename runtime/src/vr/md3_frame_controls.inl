// Steam Frame controllers in the Material 3 menu (included by md3_settings_menu.inl): Edit controls
// and the controls guide's diagram, both showing the game's controller (the GameCube controller in
// Gamepad mode, the Wii Remote and Nunchuk in Wii Remote + Nunchuk mode) with what presses each
// control. Edit controls works as in Azahar VR and Baiji VR: choose one of the controller's controls,
// then press the Steam Frame button for it (frame_edit.h). The table is frame_bindings.h's, saved in
// Config.toml ([vr_frame_gamepad], [vr_frame_wii_remote]); openxr_input.cpp maps through it. Its A,
// B, X and Y are face slots: what the page shows is always the Frame button as printed that presses
// the control under the Face buttons setting (Md3Shown).

namespace frame = mkw::vr::frame;
namespace pad = kf::md3::pad;
using pad::PadControl;

frame::Face Md3Face() { return RuntimeConfigFile::Get().vrFaceButtons; }
// "Right trigger or A": the Frame buttons that press a target's sources now.
std::string Md3Shown(frame::Sources slots) { return frame::DescribeSources(frame::Physical(slots, Md3Face())); }

// The guide draws the game's controller unless VR runs with other controllers (those keep the 3D
// guide).
bool Md3UseFrameDiagram() {
    return !mkw::vr::OpenXRIsRunning() || mkw::vr::OpenXRReadFrameButtons().layout;
}

pad::PadKind Md3PadKind(frame::Mode mode) {
    return mode == frame::Mode::Gamepad ? pad::PadKind::GameCube : pad::PadKind::WiiNunchuk;
}

// What a control does in Mario Kart Wii (empty: nothing in a race).
const char* Md3GameAction(frame::Mode mode, PadControl control) {
    const bool gc = mode == frame::Mode::Gamepad;
    switch (control) {
    case PadControl::A: return "Accelerate";
    case PadControl::B: return gc ? "Brake" : "Drift";
    case PadControl::X: return gc ? "Look back" : "";
    case PadControl::L: return "Use item";
    case PadControl::R: return "Drift";
    case PadControl::Start:
    case PadControl::Plus: return "Pause";
    case PadControl::DPad: return gc ? "Tricks" : "";
    case PadControl::Stick:
    case PadControl::NunchukStick: return "Steer";
    case PadControl::C: return "Look back";
    case PadControl::NunchukZ: return "Use item";
    case PadControl::Shake: return "Trick";
    case PadControl::Pointer: return "Aim";
    default: return "";
    }
}

// The control a target is on the drawing.
PadControl Md3ControlOf(frame::Target t) {
    switch (t) {
    case frame::Target::A: return PadControl::A;
    case frame::Target::B: return PadControl::B;
    case frame::Target::X: return PadControl::X;
    case frame::Target::Y: return PadControl::Y;
    case frame::Target::Z: return PadControl::Z;
    case frame::Target::L: return PadControl::L;
    case frame::Target::R: return PadControl::R;
    case frame::Target::Start: return PadControl::Start;
    case frame::Target::One: return PadControl::One;
    case frame::Target::Two: return PadControl::Two;
    case frame::Target::Plus: return PadControl::Plus;
    case frame::Target::Minus: return PadControl::Minus;
    case frame::Target::C: return PadControl::C;
    case frame::Target::NunchukZ: return PadControl::NunchukZ;
    case frame::Target::Shake: return PadControl::Shake;
    default: return PadControl::DPad;
    }
}

// The D-pad's four targets as one line: "D-pad" when each is its own direction.
std::string Md3DpadSources(const frame::Table& t) {
    using frame::Target;
    using frame::Button;
    const auto at = [&t](Target x) { return t[static_cast<size_t>(x)]; };
    if (at(Target::DpadUp) == frame::Bit(Button::DpadUp) && at(Target::DpadDown) == frame::Bit(Button::DpadDown) &&
        at(Target::DpadLeft) == frame::Bit(Button::DpadLeft) && at(Target::DpadRight) == frame::Bit(Button::DpadRight)) {
        return "D-pad";
    }
    const frame::Sources all =
        static_cast<frame::Sources>(at(Target::DpadUp) | at(Target::DpadDown) | at(Target::DpadLeft) | at(Target::DpadRight));
    return all ? Md3Shown(all) : std::string();
}

// The guide's callouts: what presses each control now, and what it does in the game.
void Md3PadLabels(frame::Mode mode, bool cockpit, pad::PadLabels& keys, pad::PadLabels& actions) {
    const auto& c = RuntimeConfigFile::Get();
    const bool gc = mode == frame::Mode::Gamepad;
    const frame::Table& t = gc ? c.vrFrameGamepad : c.vrFrameRemote;
    const auto sources = [&t](frame::Target x) {
        const frame::Sources s = t[static_cast<size_t>(x)];
        return s ? Md3Shown(s) : std::string();
    };
    // "A or right stick", or "Right stick" alone.
    const auto join = [](std::string a, std::string b) {
        if (!a.empty()) return a + " or " + b;
        if (!b.empty()) b[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(b[0])));
        return b;
    };
    for (frame::Target target : frame::TargetsOf(mode)) {
        const PadControl control = Md3ControlOf(target);
        if (control != PadControl::DPad) keys[control] = sources(target);
    }
    keys[PadControl::DPad] = Md3DpadSources(t);
    if (gc) {
        keys[PadControl::Stick] = "Left stick";
        keys[PadControl::DPad] = join(keys[PadControl::DPad], "right stick");
        if (!(cockpit && RuntimeConfigFile::VrHandSteering())) keys[PadControl::R] = join(keys[PadControl::R], "grips");
    } else {
        keys[PadControl::NunchukStick] = "Left stick";
        keys[PadControl::One] = join(keys[PadControl::One], "right stick up");
        keys[PadControl::Two] = join(keys[PadControl::Two], "right stick down");
        keys[PadControl::Shake] = join(keys[PadControl::Shake], "shake");
        keys[PadControl::Minus] = join(keys[PadControl::Minus], "View tap");
        keys[PadControl::Pointer] = "Point the right controller";
    }
    for (size_t i = 0; i < static_cast<size_t>(PadControl::Count); ++i) {
        const auto control = static_cast<PadControl>(i);
        actions[control] = Md3GameAction(mode, control);
    }
}

// The controls guide's diagram as a row; its support string carries what it shows.
Md3Row Md3PadGuideRow(frame::Mode mode, bool cockpit, float height) {
    pad::PadLabels keys, actions;
    Md3PadLabels(mode, cockpit, keys, actions);
    Md3Row row;
    row.kind = Md3Row::Kind::Custom;
    row.height = height;
    row.support = std::to_string(static_cast<int>(mode));
    for (const auto& k : keys.text) row.support += "|" + k;
    const pad::PadKind kind = Md3PadKind(mode);
    row.draw = [kind, keys, actions](kf::md3::Kit& kit, const kf::md3::Rect& r) {
        pad::DrawPad(&kit, r, kind, keys, actions);
    };
    return row;
}

// ---- Edit controls ----

// A chip beside the drawing: a target, or a control with a fixed job (`fixed` says what does it).
struct Md3Chip {
    PadControl control;
    frame::Target target = frame::Target::Count;
    const char* fixed = nullptr;
    const char* tooltip = nullptr;
};
struct Md3ChipSides {
    std::vector<Md3Chip> left, right;
};

// Each chip where its control is on the drawing, so the lines do not cross (Baiji VR's GetSides).
const Md3ChipSides& Md3Chips(frame::Mode mode) {
    using frame::Target;
    static const Md3ChipSides gamecube{
        {{PadControl::L, Target::L},
         {PadControl::Start, Target::Start},
         {PadControl::Stick, Target::Count, "Left stick"},
         {PadControl::DPad, Target::DpadUp, nullptr, "The right stick does tricks too."},
         {PadControl::DPad, Target::DpadLeft, nullptr, "The right stick does tricks too."},
         {PadControl::DPad, Target::DpadRight, nullptr, "The right stick does tricks too."},
         {PadControl::DPad, Target::DpadDown, nullptr, "The right stick does tricks too."}},
        {{PadControl::R, Target::R, nullptr, "The grips drift too, unless they hold the wheel."},
         {PadControl::Z, Target::Z},
         {PadControl::Y, Target::Y},
         {PadControl::X, Target::X},
         {PadControl::A, Target::A},
         {PadControl::B, Target::B, nullptr, "A trigger here reverses, even while accelerating. A View tap is B too."}}};
    static const Md3ChipSides wii{
        {{PadControl::NunchukStick, Target::Count, "Left stick"},
         {PadControl::C, Target::C},
         {PadControl::NunchukZ, Target::NunchukZ},
         {PadControl::DPad, Target::DpadUp},
         {PadControl::DPad, Target::DpadLeft},
         {PadControl::DPad, Target::DpadRight},
         {PadControl::DPad, Target::DpadDown}},
        {{PadControl::B, Target::B},
         {PadControl::A, Target::A},
         {PadControl::Plus, Target::Plus},
         {PadControl::Minus, Target::Minus, nullptr, "A View tap is Minus too."},
         {PadControl::One, Target::One, nullptr, "Pushing the right stick up presses 1 too."},
         {PadControl::Two, Target::Two, nullptr, "Pushing the right stick down presses 2 too."},
         {PadControl::Shake, Target::Shake, nullptr, "Shaking the right controller shakes it too."}}};
    return mode == frame::Mode::Gamepad ? gamecube : wii;
}

// A target's name on the page: "Nunchuk C" for the Nunchuk's.
std::string Md3TargetTitle(frame::Mode mode, frame::Target target) {
    std::string name(frame::TargetName(target));
    if (mode == frame::Mode::WiiRemote && (target == frame::Target::C || target == frame::Target::NunchukZ))
        name = "Nunchuk " + name;
    return name;
}

// The chip's title: the control, and what it does in the game.
std::string Md3ChipLabel(frame::Mode mode, const Md3Chip& chip) {
    std::string name;
    if (chip.target != frame::Target::Count) {
        name = Md3TargetTitle(mode, chip.target);
    } else {
        name = chip.control == PadControl::Stick ? "Control stick" : "Nunchuk stick";
    }
    const char* action = Md3GameAction(mode, chip.control);
    if (chip.control == PadControl::DPad && *action) action = "Trick";
    return *action ? name + " · " + action : name;
}

// Chip geometry, after Baiji VR's GetPadChips and GetPadEditArt (dp).
constexpr float kMd3ChipW = 172.0f, kMd3ChipH = 42.0f, kMd3ChipGap = 8.0f, kMd3ArtGap = 20.0f, kMd3GuideBarH = 44.0f;

struct Md3PlacedChip {
    const Md3Chip* chip;
    kf::md3::Rect rect;
    bool left;
};
std::vector<Md3PlacedChip> Md3PlaceChips(frame::Mode mode, const kf::md3::Rect& area) {
    const Md3ChipSides& sides = Md3Chips(mode);
    std::vector<Md3PlacedChip> out;
    for (const bool left : {true, false}) {
        const auto& chips = left ? sides.left : sides.right;
        const float count = static_cast<float>(chips.size());
        const float pitch = std::min(kMd3ChipH + kMd3ChipGap, area.H() / count);
        const float x = left ? area.x0 : area.x1 - kMd3ChipW;
        float y = area.Cy() - (count * pitch - (pitch - kMd3ChipH)) * 0.5f;
        for (const Md3Chip& chip : chips) {
            out.push_back({&chip, {x, y, x + kMd3ChipW, y + kMd3ChipH}, left});
            y += pitch;
        }
    }
    return out;
}

struct Md3EditState {
    bool open = false;
    frame::Mode mode = frame::Mode::Gamepad;
    frame::Edit edit;
    bool hold_select = false; // the button that answered also selects: hold the pointer until it is let go
    bool was_down = false;    // the pointer, for a click on Cancel (the desktop's mouse)
    std::chrono::steady_clock::time_point last{};
    int edit_row = -1;   // the page's Edit row and its Cancel place, for the pointer
    int cancel_hit = -1;
};
Md3EditState g_md3Edit;

const frame::Table& Md3EditTable(frame::Mode mode) {
    const auto& c = RuntimeConfigFile::Get();
    return mode == frame::Mode::Gamepad ? c.vrFrameGamepad : c.vrFrameRemote;
}

const char* Md3ModeName(frame::Mode mode) {
    return mode == frame::Mode::Gamepad ? "Gamepad" : "Wii Remote + Nunchuk";
}

// `target` listens (or stops, chosen again).
void Md3EditChoose(frame::Target target) {
    auto& e = g_md3Edit;
    if (!e.edit.IsListening()) e.edit.Begin(e.mode, Md3EditTable(e.mode));
    e.edit.Choose(target);
    e.last = std::chrono::steady_clock::now();
    if (e.edit.IsListening()) {
        RT_LOG(RT_TAG_RUNTIME) << "edit controls: " << Md3ModeName(e.mode) << " " << frame::TargetName(target)
                               << " listening" << std::endl;
    }
}

// What a press made of the table: saved.
void Md3EditSave() {
    auto& e = g_md3Edit;
    const auto changes = e.edit.TakeChanges();
    if (changes.empty()) return;
    RuntimeConfigFile::SetVrFrameTable(e.mode, e.edit.View().table);
    for (const frame::Target t : changes) {
        RT_LOG(RT_TAG_RUNTIME) << "edit controls: " << Md3ModeName(e.mode) << " " << frame::TargetName(t) << " <- "
                               << Md3Shown(e.edit.View().table[static_cast<size_t>(t)]) << std::endl;
    }
}

void Md3EditReset() {
    auto& e = g_md3Edit;
    RuntimeConfigFile::SetVrFrameTable(e.mode, frame::DefaultsOf(e.mode));
    e.edit.Begin(e.mode, frame::DefaultsOf(e.mode));
    RT_LOG(RT_TAG_RUNTIME) << "edit controls: " << Md3ModeName(e.mode) << " reset to defaults" << std::endl;
}

// Each frame: a listening control takes the first Frame button pressed after it began, or gives up.
// `on_cancel`: the pointer is on Cancel.
void UpdateMd3Edit(const kf::md3::Pointer& pointer, bool on_cancel) {
    auto& e = g_md3Edit;
    const auto buttons = mkw::vr::OpenXRReadFrameButtons();
    const frame::Sources held = static_cast<frame::Sources>(buttons.held);
    if (e.hold_select && held == 0 && !pointer.down) e.hold_select = false;
    const bool click = pointer.valid && pointer.down && !e.was_down;
    e.was_down = pointer.valid && pointer.down;
    if (!e.edit.IsListening()) return;
    const auto now = std::chrono::steady_clock::now();
    const float seconds = std::min(std::chrono::duration<float>(now - e.last).count(), 0.25f);
    e.last = now;
    frame::Edit::Event event =
        e.edit.Update(held, seconds, on_cancel, Md3Face(), RuntimeConfigFile::Get().vrShareButtons);
    // The mouse on Cancel (the headset's trigger there is handled by Update).
    if (event == frame::Edit::Event::None && click && on_cancel) event = e.edit.Cancel();
    if (event == frame::Edit::Event::Changed) Md3EditSave();
    if (event != frame::Edit::Event::None) e.hold_select = held != 0 || pointer.down;
}

// While a control listens, and until the button that answered is let go, the pointer does not click
// (A and the triggers also select).
kf::md3::Pointer Md3EditPointer(kf::md3::Pointer p) {
    if (g_md3Edit.edit.IsListening() || g_md3Edit.hold_select) p.down = false;
    return p;
}

void Md3OpenEdit() {
    g_md3Edit = {};
    g_md3Edit.open = true;
    g_md3Edit.mode = g_vrControllerMode == 0 ? frame::Mode::WiiRemote : frame::Mode::Gamepad;
    g_md3Edit.edit.Begin(g_md3Edit.mode, Md3EditTable(g_md3Edit.mode));
    RT_LOG(RT_TAG_RUNTIME) << "settings menu: edit controls opened" << std::endl;
}

// The chips, the drawing between them and the bar under them, as one row of `height` dp.
Md3Row Md3EditRow(float width, float height) {
    auto& e = g_md3Edit;
    const frame::Mode mode = e.mode;
    const bool frameLayout = mkw::vr::OpenXRReadFrameButtons().layout;
    const frame::EditView& view = e.edit.View();
    const bool listening = e.edit.IsListening();
    const frame::Table table = listening ? view.table : Md3EditTable(mode);
    const kf::md3::Rect area{0.0f, 4.0f, width, height - kMd3GuideBarH - 12.0f};
    const kf::md3::Rect bar{0.0f, height - kMd3GuideBarH, width, height};

    struct Shown {
        kf::md3::Rect rect;
        bool left, fixed, active;
        PadControl control;
        frame::Target target;
        std::string label, value;
    };
    std::vector<Shown> shown;
    Md3Row row;
    row.kind = Md3Row::Kind::Custom;
    row.height = height;
    for (const Md3PlacedChip& p : Md3PlaceChips(mode, area)) {
        Shown s{p.rect, p.left, p.chip->target == frame::Target::Count,
                listening && view.listening == p.chip->target, p.chip->control, p.chip->target,
                Md3ChipLabel(mode, *p.chip), {}};
        s.value = s.fixed ? p.chip->fixed : Md3Shown(table[static_cast<size_t>(p.chip->target)]);
        std::string tip = p.chip->tooltip ? p.chip->tooltip : "";
        if (!frameLayout && !s.fixed) tip = "Needs the Steam Frame controllers.";
        if (tip.empty() && s.value.size() > 18) tip = s.value; // all of it, where the chip is too small
        row.hits.push_back({p.rect, tip, !s.fixed && !listening && frameLayout});
        shown.push_back(std::move(s));
    }
    // The bar: what to do, and Cancel while a control listens.
    const std::string guide = listening ? Md3TargetTitle(mode, view.listening) + ": " + frame::EditPrompt(view)
                                        : "Choose a control to change";
    const kf::md3::Rect cancel{bar.x1 - 112.0f, bar.y0 + 2.0f, bar.x1, bar.y1 - 2.0f};
    row.hits.push_back({{bar.x0, bar.y0, listening ? cancel.x0 - 12.0f : bar.x1, bar.y1},
                        "On your Steam Frame controllers. The grips, the sticks and View keep their own jobs.", false});
    e.cancel_hit = -1;
    if (listening) {
        e.cancel_hit = static_cast<int>(row.hits.size());
        row.hits.push_back({cancel, {}, true});
    }
    row.support = std::to_string(static_cast<int>(mode)) + "|" + guide;
    for (const auto& s : shown) row.support += "|" + s.value + (s.active ? "*" : "");
    const pad::PadKind kind = Md3PadKind(mode);
    const kf::md3::Rect art{area.x0 + kMd3ChipW + kMd3ArtGap, area.y0, area.x1 - kMd3ChipW - kMd3ArtGap, area.y1};
    const int cancelHit = e.cancel_hit;
    row.click = [shown, cancelHit](int i) {
        if (i == cancelHit) {
            g_md3Edit.edit.Cancel();
            return;
        }
        if (i >= 0 && i < static_cast<int>(shown.size()) && !shown[static_cast<size_t>(i)].fixed)
            Md3EditChoose(shown[static_cast<size_t>(i)].target);
    };
    row.draw_hits = [shown, kind, art, bar, cancel, guide, listening](kf::md3::Kit& kit, const kf::md3::Rect& r,
                                                                       int hover, int held) {
        using namespace kf::md3;
        const auto at = [&r](const Rect& x) { return Rect{r.x0 + x.x0, r.y0 + x.y0, r.x0 + x.x1, r.y0 + x.y1}; };
        // The drawing, with a line to each lit chip (the one listening, else the one pointed at).
        std::vector<pad::PadLink> links;
        for (size_t i = 0; i < shown.size(); ++i) {
            const Shown& s = shown[i];
            const bool lit = listening ? s.active : static_cast<int>(i) == hover;
            if (!lit) continue;
            const Rect c = at(s.rect);
            pad::PadLink link{s.control, s.left ? c.x1 : c.x0, c.Cy()};
            link.arm_x = s.target == frame::Target::DpadLeft ? -1.0f : s.target == frame::Target::DpadRight ? 1.0f : 0.0f;
            link.arm_y = s.target == frame::Target::DpadUp ? -1.0f : s.target == frame::Target::DpadDown ? 1.0f : 0.0f;
            links.push_back(link);
        }
        pad::DrawPadArt(&kit, at(art), kind, links);
        // The chips (Baiji VR's Kind::Chip).
        for (size_t i = 0; i < shown.size(); ++i) {
            const Shown& s = shown[i];
            const Rect c = at(s.rect);
            const bool dim = listening && !s.active;
            const float op = dim ? kDisabledContent : 1.0f;
            const uint32_t text = s.active ? Tok::kOnPrimaryContainer : Tok::kOnSurface;
            if (s.fixed) {
                kit.Stroke(c, 12.0f, 1.0f, Tok::kOutlineVariant, op);
            } else {
                kit.Fill(c, 12.0f, s.active ? Tok::kPrimaryContainer : Tok::kSurfaceContainerHigh, dim ? 0.6f : 1.0f);
                if (!listening) {
                    const int idx = static_cast<int>(i);
                    kit.StateLayer(c, 12.0f, Tok::kOnSurface,
                                   idx == held ? State::Pressed : idx == hover ? State::Hover : State::Rest);
                }
            }
            kit.TextMid(c.x0 + 12.0f, c.y0 + 13.0f, Type::Tooltip, s.active ? text : Tok::kOnSurfaceVariant,
                        kit.Fit(Type::Tooltip, s.label, c.W() - 24.0f), 0, op);
            kit.TextMid(c.x0 + 12.0f, c.y0 + 29.0f, Type::RailLabel, s.fixed ? Tok::kOnSurfaceVariant : text,
                        kit.Fit(Type::RailLabel, s.value, c.W() - 24.0f), 0, op);
        }
        // The bar.
        const Rect b = at(bar);
        kit.TextMid(b.x0, b.Cy(), Type::Label, listening ? Tok::kPrimary : Tok::kOnSurface,
                    kit.Fit(Type::Label, guide, (listening ? at(cancel).x0 - 12.0f : b.x1) - b.x0));
        if (listening) {
            const int cancelIdx = static_cast<int>(shown.size()) + 1;
            kit.Button(at(cancel), ButtonStyle::Text, 0, "Cancel",
                       cancelIdx == held ? State::Pressed : cancelIdx == hover ? State::Hover : State::Rest);
        }
    };
    return row;
}

std::vector<Md3Tab> BuildMd3EditPage() {
    auto& e = g_md3Edit;
    Md3Tab tab{"Edit controls", Md3Icon::kStadiaController, "Edit controls", {}};
    auto& rows = tab.rows;
    const bool listening = e.edit.IsListening();
    rows.push_back(Md3Segmented("Controller mode", "Which mode's controller to change. The VR controllers row picks the one in use.",
                                {"Wii Remote + Nunchuk", "Gamepad"}, [] { return static_cast<int>(g_md3Edit.mode); },
                                [](int i) {
                                    auto& s = g_md3Edit;
                                    s.mode = i == 0 ? frame::Mode::WiiRemote : frame::Mode::Gamepad;
                                    s.edit.Begin(s.mode, Md3EditTable(s.mode));
                                },
                                !listening));
    // The page has no rail: the rows are as wide as the panel less its margins (settings_menu.cpp).
    constexpr float kWidth = 800.0f - 48.0f, kHeight = 600.0f - 76.0f - 96.0f - 28.0f;
    e.edit_row = static_cast<int>(rows.size());
    rows.push_back(Md3EditRow(kWidth, kHeight));
    return {tab};
}

std::vector<Md3Row> Md3EditHeader() {
    const bool listening = g_md3Edit.edit.IsListening();
    return {Md3Button("Reset to defaults", Md3Icon::kRestartAlt, [] { Md3EditReset(); }, kf::md3::ButtonStyle::Text,
                      {}, !listening),
            Md3Button("Done", Md3Icon::kCheck,
                      [] {
                          g_md3Edit = {};
                          RT_LOG(RT_TAG_RUNTIME) << "settings menu: edit controls closed" << std::endl;
                      },
                      kf::md3::ButtonStyle::Filled, {}, !listening)};
}

// The menu's page on `surface` this frame: Edit controls when it is open (from the top; the tab the
// menu was on comes back after), else the tabs.
bool UpdateMd3Menu(Md3Surface& surface, const std::vector<Md3Row>& header, const kf::md3::Pointer& pointer, bool desktop) {
    if (g_md3Edit.open) {
        if (!surface.editing) {
            surface.editing = true;
            surface.tab_before_edit = surface.menu->ActiveTab();
            surface.menu->SetActiveTab(0);
        }
        // Is the pointer on Cancel? (From the page as it was last drawn.)
        bool onCancel = false;
        if (g_md3Edit.cancel_hit >= 0 && pointer.valid) {
            const auto before = BuildMd3EditPage();
            const float px = surface.menu->Px();
            for (const auto& item : surface.menu->Layout(before, Md3EditHeader())) {
                if (item.part == kf::md3::SettingsMenu::Item::Part::Row && item.index == g_md3Edit.edit_row &&
                    item.segment == g_md3Edit.cancel_hit && item.rect.Contains(pointer.x / px, pointer.y / px)) {
                    onCancel = true;
                }
            }
        }
        UpdateMd3Edit(pointer, onCancel);
        return surface.menu->Update(BuildMd3EditPage(), Md3EditHeader(), Md3EditPointer(pointer));
    }
    if (surface.editing) {
        surface.editing = false;
        surface.menu->SetActiveTab(surface.tab_before_edit);
    }
    if (bool changed = false; UpdateMd3ProblemReport(surface, header, pointer, &changed)) return changed;
    return surface.menu->Update(BuildMd3Tabs(surface, desktop), header, pointer);
}
