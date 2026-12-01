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

struct Row {
    enum class Kind { Section, Switch, Slider, Segmented, Menu, Button, Text };
    Kind kind = Kind::Text;
    std::string label;
    std::string support; ///< a supporting line under the label (may be empty)
    bool enabled = true;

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
    std::function<int()> get_index;
    std::function<void(int)> set_index;
    // Button
    std::function<void()> action;
    ButtonStyle style = ButtonStyle::Tonal;
    char32_t icon = 0;
    // Section: a collapsible one hides the rows after it, up to the next section, while closed.
    bool* expanded = nullptr;
};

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
        scroll = 0.0f;
        dirty = true;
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
        int segment = -1; ///< a segment, or a menu option
        Rect rect;
    };
    std::vector<Item> Layout(const std::vector<Tab>& tabs, const std::vector<Row>& header) const;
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
    std::string last_signature;
    mutable float rail_w = 96.0f; ///< the rail's width: none for a single page (a dialog)
    mutable std::unordered_map<std::string, std::size_t> text_lines; ///< wrapped line counts of Text rows
};

} // namespace kf::md3
