// The Material 3 settings menu (runtime/src/md3/settings_menu.h) driven like the controller ray:
// a click toggles a switch and picks a segment, a press on a slider grabs it and dragging moves
// the value in steps, a drop-down menu opens and picks, the rail changes tab, a collapsed section
// hides its rows, a disabled row ignores clicks, an idle frame draws nothing, a Custom row's places
// click, and the game controllers' drawings stay in their area.
//   mkw_md3_menu_tests [OUT.ppm [PAD.ppm]]   also writes the canvas (and the GameCube controller drawing)
#include "md3/settings_menu.h"
#include "md3/pad_art.h"
#include "md3/md3_fonts.h"

#include <cmath>
#include <cstdio>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

using kf::md3::Pointer;
using kf::md3::Row;
using kf::md3::SettingsMenu;
using kf::md3::Tab;
using kf::md3::Rect;

namespace {
int g_failures = 0;
void Check(bool condition, const char* what) {
    std::cout << (condition ? "ok   " : "FAIL ") << what << '\n';
    if (!condition) ++g_failures;
}

struct State {
    bool sw = false, disabled_sw = false, developer = false;
    float slider = 50.0f;
    int seg = 0, menu = 0;
    int button = 0;
};

std::vector<Tab> Build(State& s) {
    Tab a{"Race", kf::md3::Icon::kSportsMotorsports, "Race", {}};
    Row r;
    r.kind = Row::Kind::Segmented;
    r.label = "Race view";
    r.options = {"Immersive", "Window", "Flat"};
    r.get_index = [&] { return s.seg; };
    r.set_index = [&](int v) { s.seg = v; };
    a.rows.push_back(r);
    r = {};
    r.kind = Row::Kind::Switch;
    r.label = "Race HUD on left hand";
    r.support = "The cockpit keeps the HUD in front of the seat.";
    r.get_bool = [&] { return s.sw; };
    r.set_bool = [&](bool v) { s.sw = v; };
    a.rows.push_back(r);
    r = {};
    r.kind = Row::Kind::Slider;
    r.label = "Master";
    r.min = 0;
    r.max = 100;
    r.step = 1;
    r.get_float = [&] { return s.slider; };
    r.set_float = [&](float v) { s.slider = v; };
    r.format = [](float v) { return std::to_string(static_cast<int>(std::lround(v))) + "%"; };
    a.rows.push_back(r);
    r = {};
    r.kind = Row::Kind::Menu;
    r.label = "Default camera";
    r.options = {"Original", "First person", "Diorama"};
    r.get_index = [&] { return s.menu; };
    r.set_index = [&](int v) { s.menu = v; };
    a.rows.push_back(r);
    r = {};
    r.kind = Row::Kind::Switch;
    r.label = "Disabled switch";
    r.tooltip = "Says why it is off.";
    r.enabled = false;
    r.get_bool = [&] { return s.disabled_sw; };
    r.set_bool = [&](bool v) { s.disabled_sw = v; };
    a.rows.push_back(r);
    r = {};
    r.kind = Row::Kind::Button;
    r.label = "Recenter view";
    r.icon = kf::md3::Icon::kRecenter;
    r.action = [&] { ++s.button; };
    a.rows.push_back(r);
    r = {};
    r.kind = Row::Kind::Section;
    r.label = "Developer";
    r.expanded = &s.developer;
    a.rows.push_back(r);
    r = {};
    r.kind = Row::Kind::Text;
    r.label = "Hidden while the section is closed.";
    a.rows.push_back(r);
    Tab b{"Audio", kf::md3::Icon::kVolumeUp, "Audio", {}};
    return {a, b};
}

const SettingsMenu::Item* Find(const std::vector<SettingsMenu::Item>& items, SettingsMenu::Item::Part part,
                               int index, int segment = -1) {
    for (const auto& it : items) {
        if (it.part == part && it.index == index && it.segment == segment) return &it;
    }
    return nullptr;
}

// A click at the centre of `r` (dp), as two frames: press, release.
void Click(SettingsMenu& m, State& s, const kf::md3::Rect& r) {
    const float px = m.Px();
    Pointer p{true, r.Cx() * px, r.Cy() * px, true, 0.0f};
    m.Update(Build(s), {}, p);
    p.down = false;
    m.Update(Build(s), {}, p);
}
} // namespace

int main(int argc, char** argv) {
    SettingsMenu menu(1440, 1080, 1.8f);
    State s;
    Pointer none;
    Check(menu.Update(Build(s), {}, none), "the first frame draws");
    Check(!menu.Update(Build(s), {}, none), "an idle frame draws nothing");

    auto items = menu.Layout(Build(s), {});
    const auto* sw = Find(items, SettingsMenu::Item::Part::Row, 1);
    Check(sw != nullptr, "the switch row is a target");
    if (sw) Click(menu, s, sw->rect);
    Check(s.sw, "a click turns the switch on");

    items = menu.Layout(Build(s), {});
    const auto* seg = Find(items, SettingsMenu::Item::Part::Row, 0, 2);
    if (seg) Click(menu, s, seg->rect);
    Check(s.seg == 2, "a click picks the third segment");

    items = menu.Layout(Build(s), {});
    const auto* slider = Find(items, SettingsMenu::Item::Part::Row, 2);
    Check(slider != nullptr, "the slider is a target");
    if (slider) {
        const float px = menu.Px();
        Pointer p{true, (slider->rect.x0 + 4.0f) * px, slider->rect.Cy() * px, true, 0.0f};
        menu.Update(Build(s), {}, p);
        Check(s.slider < 2.0f, "a press at the slider's left end grabs it near 0");
        p.x = (slider->rect.x0 + (slider->rect.W() - 132.0f) * 0.75f) * px;
        p.y += 60.0f; // dragging keeps hold even off the track
        menu.Update(Build(s), {}, p);
        Check(std::fabs(s.slider - 75.0f) <= 1.0f && s.slider == std::round(s.slider),
              "dragging moves it to 75 in whole steps");
        Check(menu.Dragging(), "the slider is held while the trigger is down");
        p.down = false;
        menu.Update(Build(s), {}, p);
        Check(!menu.Dragging(), "release lets go");
    }

    // Thumbstick left/right: a step on the slider under the pointer (on its label too), then on a
    // segmented button; with the pointer off the rows, on the row last pressed (the slider).
    items = menu.Layout(Build(s), {});
    if (const auto* sl = Find(items, SettingsMenu::Item::Part::Row, 2)) {
        const float px = menu.Px();
        const float before = s.slider;
        Pointer p{true, (sl->rect.x0 + 40.0f) * px, (sl->rect.y0 - 30.0f) * px, false, 0.0f, 1};
        menu.Update(Build(s), {}, p);
        Check(s.slider == before + 1.0f, "the stick steps the slider under the pointer by one");
        p.nudge = -2;
        menu.Update(Build(s), {}, p);
        Check(s.slider == before - 1.0f, "and back by two");
        Pointer off{false, 0.0f, 0.0f, false, 0.0f, 1};
        menu.Update(Build(s), {}, off);
        Check(s.slider == before, "with the pointer off the panel it steps the row last pressed");
    }
    if (const auto* sg = Find(items, SettingsMenu::Item::Part::Row, 0, 1)) {
        const float px = menu.Px();
        Pointer p{true, sg->rect.Cx() * px, sg->rect.Cy() * px, false, 0.0f, -1};
        menu.Update(Build(s), {}, p);
        Check(s.seg == 1, "the stick steps a segmented button");
        p.nudge = 5;
        menu.Update(Build(s), {}, p);
        Check(s.seg == 2, "and stops at its last segment");
    }

    items = menu.Layout(Build(s), {});
    const auto* mb = Find(items, SettingsMenu::Item::Part::Row, 3);
    if (mb) Click(menu, s, mb->rect);
    // The open menu's options sit under its button, 48 dp each after 8 dp.
    if (mb) {
        kf::md3::Rect option{mb->rect.x0, mb->rect.y1 + 4.0f + 8.0f + 48.0f * 2.0f, mb->rect.x1,
                             mb->rect.y1 + 4.0f + 8.0f + 48.0f * 3.0f};
        Click(menu, s, option);
    }
    Check(s.menu == 2, "the drop-down menu opens and picks Diorama");

    items = menu.Layout(Build(s), {});
    const auto* dis = Find(items, SettingsMenu::Item::Part::Row, 4);
    if (dis) Click(menu, s, dis->rect);
    Check(!s.disabled_sw, "a disabled switch ignores a click");
    if (dis) {
        const float px = menu.Px();
        Pointer away{true, 10.0f, 10.0f, false, 0.0f, 0};
        menu.Update(Build(s), {}, away);
        Pointer on{true, dis->rect.Cx() * px, dis->rect.Cy() * px, false, 0.0f, 0};
        Check(menu.Update(Build(s), {}, on), "pointing at a disabled row shows its tooltip");
        Check(!menu.Update(Build(s), {}, on), "and holding still draws nothing more");
    }

    items = menu.Layout(Build(s), {});
    const auto* btn = Find(items, SettingsMenu::Item::Part::Row, 5);
    if (btn) Click(menu, s, btn->rect);
    Check(s.button == 1, "a button runs its action once");

    items = menu.Layout(Build(s), {});
    Check(Find(items, SettingsMenu::Item::Part::Row, 6) != nullptr, "the collapsed section header is a target");
    if (const auto* sec = Find(items, SettingsMenu::Item::Part::Row, 6)) Click(menu, s, sec->rect);
    Check(s.developer, "a click opens the section");

    items = menu.Layout(Build(s), {});
    if (const auto* rail = Find(items, SettingsMenu::Item::Part::Rail, 1)) Click(menu, s, rail->rect);
    Check(menu.ActiveTab() == 1, "the rail changes tab");
    if (const auto* rail = Find(menu.Layout(Build(s), {}), SettingsMenu::Item::Part::Rail, 0)) Click(menu, s, rail->rect);

    {
        // A single page (the crash question): no rail, the rows start at the left margin.
        SettingsMenu page(1440, 1080, 1.8f);
        int answered = 0;
        const auto build = [&] {
            Tab t{"Crash", 0, "KartFrame closed unexpectedly", {}};
            Row text;
            text.kind = Row::Kind::Text;
            text.label = "A long line of text that wraps over more than one line on the page, because it goes on "
                         "and on, and is measured once and kept.";
            t.rows.push_back(text);
            Row send;
            send.kind = Row::Kind::Button;
            send.label = "Send Report";
            send.action = [&] { ++answered; };
            t.rows.push_back(send);
            return std::vector<Tab>{t};
        };
        page.Update(build(), {}, none);
        const auto page_items = page.Layout(build(), {});
        bool rail = false;
        const SettingsMenu::Item* button = nullptr;
        for (const auto& it : page_items) {
            if (it.part == SettingsMenu::Item::Part::Rail) rail = true;
            if (it.part == SettingsMenu::Item::Part::Row && it.index == 1) button = &it;
        }
        Check(!rail && button != nullptr && button->rect.x0 < 30.0f, "a single page has no rail");
        if (button) {
            const float px = page.Px();
            Pointer p{true, button->rect.Cx() * px, button->rect.Cy() * px, true, 0.0f};
            page.Update(build(), {}, p);
            p.down = false;
            page.Update(build(), {}, p);
        }
        Check(answered == 1, "a single page's button clicks");
    }

    {   // A list item with trailing buttons (the Mods tab's packs): right-aligned, 40 dp, 8 dp apart.
        SettingsMenu page(1440, 1080, 1.8f);
        int play = 0, update = 0, removed = 0;
        const auto build = [&](bool remove_enabled) {
            Row item;
            item.kind = Row::Kind::Item;
            item.label = "Retro Rewind";
            item.support = "Installed: 6.13.5";
            kf::md3::RowAction a;
            a.label = "Play";
            a.style = kf::md3::ButtonStyle::Filled;
            a.action = [&] { ++play; };
            a.tooltip = "Restarts the game.";
            item.actions.push_back(a);
            a.label = "Update";
            a.style = kf::md3::ButtonStyle::Outlined;
            a.action = [&] { ++update; };
            item.actions.push_back(a);
            a.label = "Remove";
            a.style = kf::md3::ButtonStyle::ErrorText;
            a.action = [&] { ++removed; };
            a.enabled = remove_enabled;
            item.actions.push_back(a);
            return std::vector<Tab>{Tab{"Mods", 0, "Mods", {item}}};
        };
        page.Update(build(true), {}, none);
        std::vector<SettingsMenu::Item> hits;
        for (const auto& it : page.Layout(build(true), {})) {
            if (it.part == SettingsMenu::Item::Part::Row && it.index == 0) hits.push_back(it);
        }
        const Rect box = page.RowBoxOf(build(true), 0);
        bool order = hits.size() == 3;
        for (std::size_t i = 0; order && i < hits.size(); i++) order = hits[i].segment == static_cast<int>(i);
        Check(order, "list item: one target per button, in order");
        if (hits.size() == 3) {
            Check(box.H() == 72.0f && std::fabs(hits[0].rect.H() - 48.0f) < 0.01f, "list item: 72 dp, 48 dp targets");
            Check(std::fabs(hits[1].rect.x0 - hits[0].rect.x1 - 8.0f) < 0.01f && std::fabs(hits[2].rect.x0 - hits[1].rect.x1 - 8.0f) < 0.01f,
                  "list item: 8 dp between buttons");
            Check(std::fabs(hits[2].rect.x1 - (box.x1 + 12.0f)) < 0.01f, "list item: a text button at the end lines its label up with the edge");
            const float px = page.Px();
            const auto click = [&](const Rect& r, bool enabled) {
                Pointer p{true, r.Cx() * px, r.Cy() * px, true, 0.0f};
                page.Update(build(enabled), {}, p);
                p.down = false;
                page.Update(build(enabled), {}, p);
            };
            click(hits[0].rect, true);
            click(hits[1].rect, true);
            Check(play == 1 && update == 1 && removed == 0, "list item: each button runs its own action");
            click(hits[2].rect, false);
            Check(removed == 0, "list item: a disabled button ignores clicks");
            click(hits[2].rect, true);
            Check(removed == 1, "list item: an enabled one clicks");
        }
    }

    {   // A progress bar always has its percentage, after the bar; none yet reads 0%.
        bool ok = true;
        for (const auto& [in, want] : std::vector<std::pair<int, std::string>>{{42, "42%"}, {-1, "0%"}, {150, "100%"}}) {
            const Row row = kf::md3::ProgressRow(in);
            kf::ui::Canvas cv;
            cv.Init(800, 100);
            kf::md3::Kit kit(1.0f);
            kit.Begin(cv);
            std::vector<kf::md3::DrawnText> drawn;
            kit.RecordText(&drawn);
            const Rect r{24.0f, 10.0f, 600.0f, 10.0f + row.height};
            if (row.draw) row.draw(kit, r);
            ok = ok && drawn.size() == 1 && drawn[0].text == want && drawn[0].box.x1 <= r.x1 + 0.5f && drawn[0].box.x0 > r.x1 - 48.0f;
        }
        Check(ok, "progress bar: its percentage as text after the bar, 0% before the first value");
    }

    {   // A Custom row's places (Edit controls' chips): hover, click, a disabled place, its tooltip.
        kf::md3::SettingsMenu page(1440, 1080, 1.8f);
        int clicked = -1, hovered = -2, held = -2;
        Row custom;
        custom.kind = Row::Kind::Custom;
        custom.height = 300.0f;
        custom.hits = {{{0.0f, 0.0f, 100.0f, 40.0f}, "", true}, {{0.0f, 60.0f, 100.0f, 100.0f}, "Fixed.", false}};
        custom.click = [&clicked](int i) { clicked = i; };
        custom.draw_hits = [&hovered, &held](kf::md3::Kit&, const kf::md3::Rect&, int hover, int down) {
            hovered = hover;
            held = down;
        };
        const auto build = [&custom] { return std::vector<Tab>{Tab{"Edit", 0, "Edit controls", {custom}}}; };
        page.Update(build(), {}, none);
        const auto items = page.Layout(build(), {});
        const auto* first = Find(items, SettingsMenu::Item::Part::Row, 0, 0);
        const auto* second = Find(items, SettingsMenu::Item::Part::Row, 0, 1);
        Check(first && second && second->rect.y0 - first->rect.y0 == 60.0f, "a Custom row's places are targets");
        if (first && second) {
            const float px = page.Px();
            Pointer p{true, first->rect.Cx() * px, first->rect.Cy() * px, false, 0.0f};
            page.Update(build(), {}, p);
            Check(hovered == 0 && held == -1, "the drawing is told the place under the pointer");
            p.down = true;
            page.Update(build(), {}, p);
            Check(held == 0, "and the place held");
            p.down = false;
            page.Update(build(), {}, p);
            Check(clicked == 0, "a click on a place calls back with it");
            clicked = -1;
            p = {true, second->rect.Cx() * px, second->rect.Cy() * px, true, 0.0f};
            page.Update(build(), {}, p);
            p.down = false;
            page.Update(build(), {}, p);
            Check(clicked == -1 && hovered == 1, "a disabled place shows but does not click");
        }
    }

    {   // The game controllers' drawings (pad_art.cpp): each draws inside its area, with callouts.
        kf::md3::SettingsMenu page(1440, 1080, 1.8f);
        const kf::md3::Rect inner{40.0f, 10.0f, 700.0f, 340.0f};
        Row custom;
        custom.kind = Row::Kind::Custom;
        custom.height = 360.0f;
        bool drawn = false;
        for (const auto kind : {kf::md3::pad::PadKind::GameCube, kf::md3::pad::PadKind::WiiNunchuk}) {
            custom.support = std::to_string(static_cast<int>(kind));
            custom.draw = [kind, inner, &drawn](kf::md3::Kit& kit, const kf::md3::Rect& r) {
                kf::md3::pad::PadLabels labels;
                labels[kf::md3::pad::PadControl::A] = "Right trigger or A";
                const kf::md3::Rect area{r.x0 + inner.x0, r.y0 + inner.y0, r.x0 + inner.x1, r.y0 + inner.y1};
                kf::md3::pad::DrawPad(&kit, area, kind, labels);
                drawn = kit.Target() != nullptr;
            };
            page.Invalidate();
            page.Update({Tab{"Art", 0, "Controller", {custom}}}, {}, none);
            const auto& cv = page.Canvas();
            const kf::md3::Rect box = page.RowBoxOf({Tab{"Art", 0, "Controller", {custom}}}, 0);
            const float px = page.Px();
            int inside = 0, outside = 0;
            const uint32_t background = cv.px[static_cast<size_t>(cv.w) * static_cast<size_t>(cv.h - 2) + 2];
            for (int y = static_cast<int>(box.y0 * px); y < static_cast<int>(box.y1 * px) && y < cv.h; ++y) {
                for (int x = 0; x < cv.w; ++x) {
                    if (cv.px[static_cast<size_t>(y) * static_cast<size_t>(cv.w) + static_cast<size_t>(x)] == background) continue;
                    const float dx = x / px - box.x0, dy = y / px - box.y0;
                    (inner.Contains(dx, dy) ? inside : outside)++;
                }
            }
            Check(drawn && inside > 2000 && outside == 0, kind == kf::md3::pad::PadKind::GameCube
                                                              ? "the GameCube controller draws inside its area"
                                                              : "the Wii Remote and Nunchuk draw inside their area");
            if (argc > 2 && kind == kf::md3::pad::PadKind::GameCube) {
                if (FILE* f = std::fopen(argv[2], "wb")) {
                    std::fprintf(f, "P6\n%d %d\n255\n", cv.w, cv.h);
                    for (uint32_t p : cv.px) {
                        const unsigned char rgb[3] = {static_cast<unsigned char>(p & 255),
                                                      static_cast<unsigned char>((p >> 8) & 255),
                                                      static_cast<unsigned char>((p >> 16) & 255)};
                        std::fwrite(rgb, 1, 3, f);
                    }
                    std::fclose(f);
                }
            }
        }
    }

    if (argc > 1) {
        menu.Invalidate();
        menu.Update(Build(s), {}, none);
        const auto& cv = menu.Canvas();
        if (FILE* f = std::fopen(argv[1], "wb")) {
            std::fprintf(f, "P6\n%d %d\n255\n", cv.w, cv.h);
            for (uint32_t px : cv.px) {
                const unsigned char rgb[3] = {static_cast<unsigned char>(px & 255),
                                              static_cast<unsigned char>((px >> 8) & 255),
                                              static_cast<unsigned char>((px >> 16) & 255)};
                std::fwrite(rgb, 1, 3, f);
            }
            std::fclose(f);
        }
    }
    std::cout << g_failures << " failure(s)\n";
    return g_failures == 0 ? 0 : 1;
}
