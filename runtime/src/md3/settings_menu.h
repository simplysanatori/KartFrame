// KartFrame's Material 3 settings menu: a navigation rail of tabs, each a scrolling list of rows
// (switches, sliders, segmented buttons, drop-down menus, buttons), drawn on the CPU canvas
// (md3/ui_canvas.h) with the Material 3 kit (md3/md3.h) ported from Azahar VR.
//
// The menu knows nothing about the game: the caller rebuilds the tabs every frame from the current
// settings (rows hold getters and setters) and hands in the pointer (the controller ray on the
// headset panel, the mouse on the desktop). A press and release on the same target clicks it; a
// press on a slider grabs it, and the value follows the pointer until release. Update redraws the
// canvas only when something it shows changed, so an idle menu costs no drawing.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "md3/md3.h"
#include "md3/ui_canvas.h"

namespace kf::md3 {

/// What the pointer did in the menu, for the menu sounds (md3/menu_sound.h): the menu only reports it.
enum class Event : uint8_t {
    Hover, ///< the ray came onto a control that reacts
    Tab,   ///< a tab of the rail, or a section, was pressed
    Press, ///< any other control was pressed (a slider when it is grabbed)
    Back,  ///< a control marked PressSound::Back was pressed
};

/// A trailing button of an Item row.
struct RowAction {
    std::string label;
    char32_t icon = 0;
    ButtonStyle style = ButtonStyle::Tonal;
    std::string tooltip; ///< over the button while the pointer is on it
    bool enabled = true;
    std::function<void()> action;
};

struct Row {
    enum class Kind { Section, Switch, Slider, Segmented, Menu, Button, Text, Custom, Item };
    Kind kind = Kind::Text;
    std::string label;
    std::string support; ///< a supporting line under the label (may be empty)
    std::string tooltip; ///< a plain tooltip over the row while the pointer is on it, enabled or not
    bool restart = false; ///< applies after a restart: a trailing icon, said in the tooltip
    bool enabled = true;
    /// The sound of a press on the row: Silent when its own setter plays one (Menu sounds).
    enum class PressSound : uint8_t { Click, Silent, Back };
    PressSound press_sound = PressSound::Click;

    // Switch
    std::function<bool()> get_bool;
    std::function<void(bool)> set_bool;
    // Slider: the value is snapped to `step` from `min` (0: continuous)
    float min = 0.0f, max = 1.0f, step = 0.0f;
    std::function<float()> get_float;
    std::function<void(float)> set_float;
    std::function<std::string(float)> format;
    // Segmented, Menu
    std::vector<std::string> options;
    std::vector<std::string> option_tooltips; ///< Menu: a tooltip per option, beside the open menu (may be empty)
    std::function<int()> get_index;
    std::function<void(int)> set_index;
    // Button
    std::function<void()> action;
    ButtonStyle style = ButtonStyle::Tonal;
    char32_t icon = 0;
    // Section: a collapsible one hides the rows after it, up to the next section, while closed.
    bool* expanded = nullptr;
    // Item: a list item (as Azahar VR's CTGP-7 row): the label and `support` (its status) on the
    // left, `actions` right-aligned on the same line (40 dp, 8 dp apart, the text ending 24 dp
    // before the first); `support_error` draws the status in the error colour.
    std::vector<RowAction> actions;
    bool support_error = false;
    // Custom: `height` dp drawn by `draw` (the controller guide); `support` holds what it shows, so
    // a change redraws it.
    float height = 0.0f;
    std::function<void(Kit&, const Rect&)> draw;
    // Custom: places on it the pointer can choose (dp from the row's top left), each with its own
    // tooltip; a press and release on an enabled one calls `click` with its index. `draw_hits`, when
    // set, draws the row instead of `draw`, told the place under the pointer and the one held (-1:
    // none). Edit controls' chips.
    struct Hit {
        Rect rect;
        std::string tooltip;
        bool enabled = true;
    };
    std::vector<Hit> hits;
    std::function<void(int)> click;
    std::function<void(Kit&, const Rect&, int hover, int held)> draw_hits;
};

/// A Material 3 linear progress row (24 dp, a Custom row): the indicator, a 4 dp gap, the track, the
/// stop dot, and the percentage as text after it. Never without a number: below 0 shows 0%.
Row ProgressRow(int percent);

struct Tab {
    std::string label;
    char32_t icon = 0;
    std::string title; ///< the heading over the rows (default: label)
    std::vector<Row> rows;
};

struct Pointer {
    bool valid = false;
    float x = 0.0f, y = 0.0f; ///< canvas pixels
    bool down = false;
    float wheel = 0.0f; ///< scroll steps since the last update, +up
    int nudge = 0;      ///< thumbstick left/right steps since the last update, +right
};

class SettingsMenu {
public:
    SettingsMenu(int width_px, int height_px, float px_per_dp);
    ~SettingsMenu();

    /// One frame: input against the layout of `tabs`, then a redraw when anything shown changed.
    /// `header` holds the buttons at the top right (Recenter, Close). True when the canvas changed.
    bool Update(const std::vector<Tab>& tabs, const std::vector<Row>& header, const Pointer& pointer);

    const kf::ui::Canvas& Canvas() const {
        return canvas;
    }
    int ActiveTab() const {
        return active_tab;
    }
    void SetActiveTab(int tab) {
        active_tab = tab;
        focus_row = -1;
        scroll = 0.0f;
        dirty = true;
    }
    /// The events since the last call, oldest first (the caller plays their sounds).
    std::vector<Event> TakeEvents() {
        std::vector<Event> out;
        out.swap(events);
        return out;
    }
    /// Whether the pointer is holding something (a slider), so the caller can keep the menu up.
    bool Dragging() const {
        return drag_row >= 0;
    }
    /// Forces a redraw on the next Update (e.g. after the texture was recreated).
    void Invalidate() {
        dirty = true;
    }

    // Layout, in dp, for tests and for the caller's own hit tests.
    struct Item {
        enum class Part { Rail, Header, Row, MenuOption } part = Part::Row;
        int index = -1;   ///< the tab, header button or row
        int segment = -1; ///< a segment, a menu option, or a Custom row's place
        Rect rect;
    };
    std::vector<Item> Layout(const std::vector<Tab>& tabs, const std::vector<Row>& header) const;
    /// Where row `row` of the shown tab is now (dp; empty when it is hidden).
    Rect RowBoxOf(const std::vector<Tab>& tabs, int row) const;
    float Px() const {
        return kit.Px();
    }

private:
    struct RowBox {
        int row = -1;
        Rect box;     ///< the whole row
        Rect control; ///< the switch, slider track, segmented button, menu button or button
    };
    std::vector<RowBox> LayoutRows(const Tab& tab, float& content_height) const;
    float RowHeight(const Row& row) const;
    Rect HeaderButton(const std::vector<Row>& header, int i) const;
    Rect RailItem(int i, int count) const;
    float SliderT(const Row& row, float value) const;
    /// An Item row's buttons in `box`, in the order of its actions (laid out right to left).
    std::vector<Rect> ItemButtons(const Row& row, const Rect& box) const;
    float SliderValue(const Row& row, const Rect& control, float x_dp) const;
    void Draw(const std::vector<Tab>& tabs, const std::vector<Row>& header,
              const std::vector<RowBox>& rows, const Item& hover);
    std::string Signature(const std::vector<Tab>& tabs, const std::vector<Row>& header,
                          const Item& hover) const;

    kf::ui::Canvas canvas;
    Kit kit;
    float width_dp, height_dp;
    int active_tab = 0;
    float scroll = 0.0f;
    bool dirty = true;
    bool was_down = false;
    Item pressed;      ///< what the press started on
    int drag_row = -1; ///< a slider being dragged
    int open_menu = -1; ///< the row whose drop-down menu is open
    int tip_row = -1;   ///< the row whose tooltip shows
    int tip_action = -1; ///< an Item row's button whose tooltip shows (else the row's)
    int focus_row = -1; ///< the row last pressed: thumbstick steps go to it when the pointer is off the rows
    std::string last_signature;
    std::vector<Event> events;
    /// Keeps the event for the caller; a page nobody drains (a dialog) cannot grow it past 64.
    void Emit(Event event) {
        if (events.size() < 64) events.push_back(event);
    }
    Item prev_hover;   ///< what the pointer was on in the last Update
    mutable float rail_w = 96.0f; ///< the rail's width: none for a single page (a dialog)
    mutable std::unordered_map<std::string, std::size_t> text_lines; ///< wrapped line counts of Text rows
};

} // namespace kf::md3
