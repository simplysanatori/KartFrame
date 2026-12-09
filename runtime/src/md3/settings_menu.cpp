// KartFrame's Material 3 settings menu (settings_menu.h).
#include "md3/settings_menu.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "md3/md3_fonts.h"

namespace kf::md3 {

namespace {
constexpr float kRailW = 96.0f;     ///< the navigation rail
constexpr float kPad = 24.0f;       ///< the content's side margins
constexpr float kHeaderH = 76.0f;   ///< the title and the header buttons
constexpr float kSupportH = 22.0f;  ///< a supporting line
constexpr float kValueW = 116.0f;   ///< a slider's value column
constexpr float kMenuW = 300.0f;    ///< a drop-down menu button
constexpr float kScrollStep = 64.0f; ///< dp per scroll step

bool Same(const SettingsMenu::Item& a, const SettingsMenu::Item& b) {
    return a.part == b.part && a.index == b.index && a.segment == b.segment && a.index >= 0;
}

std::string FormatValue(const Row& row, float value) {
    if (row.format) {
        return row.format(value);
    }
    char text[32];
    std::snprintf(text, sizeof(text), "%.2f", static_cast<double>(value));
    return text;
}
} // namespace

Row ProgressRow(int percent) {
    percent = std::clamp(percent, 0, 100);
    Row row;
    row.kind = Row::Kind::Custom;
    row.height = 24.0f;
    row.support = std::to_string(percent) + "%"; // what it shows, so a change redraws it
    row.draw = [percent, text = row.support](Kit& kit, const Rect& r) {
        constexpr float kH = 4.0f, kTextW = 48.0f;
        const float cy = r.Cy();
        const float x0 = r.x0, x1 = r.x1 - kTextW, y = cy - kH * 0.5f;
        const float f = static_cast<float>(percent) / 100.0f;
        const float split = x0 + (x1 - x0) * f;
        if (f > 0.0f) kit.Fill({x0, y, split, y + kH}, kH * 0.5f, Tok::kPrimary);
        const float t0 = f > 0.0f ? split + 4.0f : x0;
        if (t0 < x1) {
            kit.Fill({t0, y, x1, y + kH}, kH * 0.5f, Tok::kSecondaryContainer);
            kit.Fill({x1 - kH, y, x1, y + kH}, kH * 0.5f, Tok::kPrimary);
        }
        kit.TextMid(r.x1, cy, Type::Label, Tok::kOnSurfaceVariant, text, 2);
    };
    return row;
}

SettingsMenu::SettingsMenu(int width_px, int height_px, float px_per_dp)
    : kit(px_per_dp), width_dp(static_cast<float>(width_px) / px_per_dp),
      height_dp(static_cast<float>(height_px) / px_per_dp) {
    canvas.Init(width_px, height_px);
}

SettingsMenu::~SettingsMenu() = default;

float SettingsMenu::RowHeight(const Row& row) const {
    const float support = row.support.empty() ? 0.0f : kSupportH;
    switch (row.kind) {
    case Row::Kind::Section:
        return 52.0f;
    case Row::Kind::Switch:
    case Row::Kind::Menu:
        return 60.0f + support;
    case Row::Kind::Button:
        return 64.0f + support;
    case Row::Kind::Slider:
    case Row::Kind::Segmented:
        return 96.0f + support;
    case Row::Kind::Custom:
        return row.height;
    case Row::Kind::Item:
        return row.support.empty() ? 56.0f : 72.0f; // a one- or two-line list item
    case Row::Kind::Text: {
        const float width = width_dp - rail_w - kPad * 2.0f;
        // Long pages (a crash report) are laid out several times a frame: wrap each text once.
        if (text_lines.size() > 4096) text_lines.clear();
        auto found = text_lines.find(row.label);
        if (found == text_lines.end()) {
            found = text_lines.emplace(row.label, std::max<std::size_t>(kit.TooltipLines(row.label, width).size(), 1)).first;
        }
        return 12.0f + kSupportH * static_cast<float>(found->second);
    }
    }
    return 56.0f;
}

std::vector<SettingsMenu::RowBox> SettingsMenu::LayoutRows(const Tab& tab, float& content_height) const {
    std::vector<RowBox> out;
    const float x0 = rail_w + kPad, x1 = width_dp - kPad;
    float y = kHeaderH - scroll;
    bool collapsed = false;
    for (int i = 0; i < static_cast<int>(tab.rows.size()); i++) {
        const Row& row = tab.rows[static_cast<std::size_t>(i)];
        if (row.kind == Row::Kind::Section) {
            collapsed = false;
        } else if (collapsed) {
            continue;
        }
        const float h = RowHeight(row);
        RowBox b;
        b.row = i;
        b.box = {x0, y, x1, y + h};
        const float support = row.support.empty() ? 0.0f : kSupportH;
        switch (row.kind) {
        case Row::Kind::Switch:
            b.control = {x1 - 60.0f, y, x1, y + h};
            break;
        case Row::Kind::Slider: {
            const float cy = y + h - 32.0f;
            b.control = {x0, cy - 24.0f, x1, cy + 24.0f};
            break;
        }
        case Row::Kind::Segmented: {
            const float w = kit.SegmentedWidth(row.options, x1 - x0);
            b.control = {x0, y + h - 54.0f, x0 + w, y + h - 14.0f};
            break;
        }
        case Row::Kind::Menu: {
            const float cy = y + 30.0f;
            b.control = {x1 - kMenuW, cy - 20.0f, x1, cy + 20.0f};
            break;
        }
        case Row::Kind::Button: {
            const float w = kit.TextWidth(Type::Label, row.label) + (row.icon != 0 ? 32.0f : 0.0f) + 48.0f;
            b.control = {x0, y + 10.0f, x0 + w, y + 50.0f};
            break;
        }
        default:
            b.control = b.box;
            break;
        }
        (void)support;
        out.push_back(b);
        y += h;
        if (row.kind == Row::Kind::Section && row.expanded != nullptr && !*row.expanded) {
            collapsed = true;
        }
    }
    content_height = y + scroll - kHeaderH;
    return out;
}

Rect SettingsMenu::RailItem(int i, int count) const {
    const float h = std::min(72.0f, (height_dp - 16.0f) / static_cast<float>(std::max(count, 1)));
    const float top = 12.0f;
    return {0.0f, top + h * static_cast<float>(i), rail_w, top + h * static_cast<float>(i + 1)};
}

Rect SettingsMenu::HeaderButton(const std::vector<Row>& header, int i) const {
    // Right to left from the content's right margin.
    float x1 = width_dp - kPad;
    for (int k = static_cast<int>(header.size()) - 1; k >= 0; k--) {
        const Row& b = header[static_cast<std::size_t>(k)];
        const float w = kit.TextWidth(Type::Label, b.label) + (b.icon != 0 ? 32.0f : 0.0f) + 48.0f;
        const Rect r{x1 - w, 18.0f, x1, 58.0f};
        if (k == i) {
            return r;
        }
        x1 = r.x0 - 12.0f;
    }
    return {};
}

float SettingsMenu::SliderT(const Row& row, float value) const {
    return row.max > row.min ? (value - row.min) / (row.max - row.min) : 0.0f;
}

float SettingsMenu::SliderValue(const Row& row, const Rect& control, float x_dp) const {
    const float x0 = control.x0, x1 = control.x1 - (kValueW + 16.0f);
    const float t = std::clamp((x_dp - x0) / std::max(x1 - x0, 1.0f), 0.0f, 1.0f);
    float v = row.min + t * (row.max - row.min);
    if (row.step > 0.0f) {
        v = row.min + std::round((v - row.min) / row.step) * row.step;
    }
    return std::clamp(v, std::min(row.min, row.max), std::max(row.min, row.max));
}

std::vector<Rect> SettingsMenu::ItemButtons(const Row& row, const Rect& box) const {
    // As Azahar VR's CTGP-7 row: 40 dp buttons, 8 dp apart, right-aligned; a text button's own
    // 12 dp padding lines its label up with the pane's edge.
    std::vector<Rect> out(row.actions.size());
    const float cy = box.Cy();
    float right = box.x1;
    for (int i = static_cast<int>(row.actions.size()) - 1; i >= 0; i--) {
        const RowAction& a = row.actions[static_cast<std::size_t>(i)];
        const bool text = a.style == ButtonStyle::Text || a.style == ButtonStyle::ErrorText;
        const float side = text ? 12.0f : 24.0f;
        const float w = kit.TextWidth(Type::Label, a.label) + (a.icon != 0 ? 28.0f : 0.0f) + side * 2.0f;
        const float edge = text && right == box.x1 ? right + 12.0f : right;
        out[static_cast<std::size_t>(i)] = {edge - w, cy - 20.0f, edge, cy + 20.0f};
        right = edge - w - 8.0f;
    }
    return out;
}

Rect SettingsMenu::RowBoxOf(const std::vector<Tab>& tabs, int row) const {
    if (tabs.empty()) return {};
    rail_w = tabs.size() > 1 ? kRailW : 0.0f;
    const Tab& tab = tabs[static_cast<std::size_t>(std::clamp(active_tab, 0, static_cast<int>(tabs.size()) - 1))];
    float content_h = 0.0f;
    for (const RowBox& b : LayoutRows(tab, content_h)) {
        if (b.row == row) return b.box;
    }
    return {};
}

std::vector<SettingsMenu::Item> SettingsMenu::Layout(const std::vector<Tab>& tabs,
                                                     const std::vector<Row>& header) const {
    std::vector<Item> items;
    rail_w = tabs.size() > 1 ? kRailW : 0.0f;
    for (int i = 0; i < static_cast<int>(tabs.size()) && tabs.size() > 1; i++) {
        items.push_back({Item::Part::Rail, i, -1, RailItem(i, static_cast<int>(tabs.size()))});
    }
    for (int i = 0; i < static_cast<int>(header.size()); i++) {
        items.push_back({Item::Part::Header, i, -1, HeaderButton(header, i)});
    }
    if (tabs.empty()) {
        return items;
    }
    const Tab& tab = tabs[static_cast<std::size_t>(std::clamp(active_tab, 0, static_cast<int>(tabs.size()) - 1))];
    float content_h = 0.0f;
    for (const RowBox& b : LayoutRows(tab, content_h)) {
        const Row& row = tab.rows[static_cast<std::size_t>(b.row)];
        if (b.box.y1 <= kHeaderH || b.box.y0 >= height_dp) {
            continue;
        }
        if (row.kind == Row::Kind::Segmented) {
            const auto edges = kit.SegmentEdges(b.control, row.options);
            for (int s = 0; s + 1 < static_cast<int>(edges.size()); s++) {
                items.push_back({Item::Part::Row, b.row, s,
                                 {edges[static_cast<std::size_t>(s)], b.control.y0,
                                  edges[static_cast<std::size_t>(s + 1)], b.control.y1}});
            }
        } else if (row.kind == Row::Kind::Item) {
            const auto buttons = ItemButtons(row, b.box);
            for (int s = 0; s < static_cast<int>(buttons.size()); s++) {
                const Rect& r = buttons[static_cast<std::size_t>(s)];
                items.push_back({Item::Part::Row, b.row, s, {r.x0, r.Cy() - 24.0f, r.x1, r.Cy() + 24.0f}});
            }
        } else if (row.kind == Row::Kind::Switch || row.kind == Row::Kind::Section) {
            items.push_back({Item::Part::Row, b.row, -1, b.box});
        } else if (row.kind == Row::Kind::Slider || row.kind == Row::Kind::Menu ||
                   row.kind == Row::Kind::Button) {
            items.push_back({Item::Part::Row, b.row, -1, b.control});
        } else if (row.kind == Row::Kind::Custom) {
            for (int h = 0; h < static_cast<int>(row.hits.size()); h++) {
                const Rect& r = row.hits[static_cast<std::size_t>(h)].rect;
                items.push_back({Item::Part::Row, b.row, h,
                                 {b.box.x0 + r.x0, b.box.y0 + r.y0, b.box.x0 + r.x1, b.box.y0 + r.y1}});
            }
        }
    }
    return items;
}

std::string SettingsMenu::Signature(const std::vector<Tab>& tabs, const std::vector<Row>& header,
                                    const Item& hover) const {
    std::string s;
    s.reserve(1024);
    char head[160];
    std::snprintf(head, sizeof(head), "%d.%d|%d|%.1f|%d,%d,%d|%d,%d,%d|%d|%d|%d|", tip_row, tip_action, active_tab,
                  static_cast<double>(scroll), static_cast<int>(hover.part), hover.index, hover.segment,
                  static_cast<int>(pressed.part), pressed.index, pressed.segment, was_down ? 1 : 0, drag_row,
                  open_menu);
    s += head;
    for (const Row& b : header) {
        s += b.label;
        s += b.enabled ? '1' : '0';
    }
    for (const Tab& t : tabs) {
        s += t.label;
        s += '|';
    }
    if (tabs.empty()) {
        return s;
    }
    const Tab& tab = tabs[static_cast<std::size_t>(std::clamp(active_tab, 0, static_cast<int>(tabs.size()) - 1))];
    s += tab.title;
    for (const Row& row : tab.rows) {
        s += '\n';
        s += static_cast<char>('0' + static_cast<int>(row.kind));
        s += row.enabled ? '1' : '0';
        s += row.label;
        s += '/';
        s += row.support;
        s += '/';
        s += row.tooltip;
        s += row.restart ? '!' : '-';
        s += '=';
        switch (row.kind) {
        case Row::Kind::Switch:
            s += row.get_bool && row.get_bool() ? '1' : '0';
            break;
        case Row::Kind::Slider:
            if (row.get_float) {
                s += FormatValue(row, row.get_float());
                char v[32];
                std::snprintf(v, sizeof(v), ":%.4f", static_cast<double>(row.get_float()));
                s += v;
            }
            break;
        case Row::Kind::Segmented:
        case Row::Kind::Menu:
            s += std::to_string(row.get_index ? row.get_index() : -1);
            for (const auto& o : row.option_tooltips) {
                s += o;
                s += '/';
            }
            for (const auto& o : row.options) {
                s += o;
                s += ',';
            }
            break;
        case Row::Kind::Section:
            s += row.expanded != nullptr && *row.expanded ? '1' : '0';
            break;
        case Row::Kind::Item:
            s += row.support_error ? 'e' : '-';
            for (const RowAction& a : row.actions) {
                s += a.label;
                s += static_cast<char>('0' + static_cast<int>(a.style));
                s += a.enabled ? '1' : '0';
                s += a.tooltip;
                s += ',';
            }
            break;
        default:
            break;
        }
    }
    return s;
}

bool SettingsMenu::Update(const std::vector<Tab>& tabs, const std::vector<Row>& header,
                          const Pointer& pointer) {
    if (tabs.empty()) {
        return false;
    }
    rail_w = tabs.size() > 1 ? kRailW : 0.0f;
    if (active_tab < 0 || active_tab >= static_cast<int>(tabs.size())) {
        SetActiveTab(0);
    }
    const Tab& tab = tabs[static_cast<std::size_t>(active_tab)];
    float content_h = 0.0f;
    auto rows = LayoutRows(tab, content_h);
    const float max_scroll = std::max(0.0f, content_h - (height_dp - kHeaderH) + 24.0f);
    if (pointer.wheel != 0.0f && open_menu < 0 && drag_row < 0) {
        scroll -= pointer.wheel * kScrollStep;
    }
    const float clamped = std::clamp(scroll, 0.0f, max_scroll);
    if (clamped != scroll) {
        scroll = clamped;
    }
    rows = LayoutRows(tab, content_h);
    const auto box_of = [&](int row) -> const RowBox* {
        for (const RowBox& b : rows) {
            if (b.row == row) return &b;
        }
        return nullptr;
    };

    // The open drop-down menu's options: below its button, or above it when they do not fit.
    std::vector<Item> menu_items;
    Rect menu_box;
    if (open_menu >= 0) {
        const RowBox* b = box_of(open_menu);
        if (b == nullptr || open_menu >= static_cast<int>(tab.rows.size())) {
            open_menu = -1;
        } else {
            const Row& row = tab.rows[static_cast<std::size_t>(open_menu)];
            const float h = 16.0f + Kit::MenuItemHeight() * static_cast<float>(row.options.size());
            float y0 = b->control.y1 + 4.0f;
            if (y0 + h > height_dp - 8.0f) {
                y0 = std::max(8.0f, b->control.y0 - 4.0f - h);
            }
            menu_box = {b->control.x0, y0, b->control.x1, y0 + h};
            for (int i = 0; i < static_cast<int>(row.options.size()); i++) {
                const float iy = y0 + 8.0f + Kit::MenuItemHeight() * static_cast<float>(i);
                menu_items.push_back({Item::Part::MenuOption, open_menu, i,
                                      {menu_box.x0, iy, menu_box.x1, iy + Kit::MenuItemHeight()}});
            }
        }
    }

    Item hover;
    const float px = pointer.x / kit.Px(), py = pointer.y / kit.Px();
    if (pointer.valid) {
        for (const Item& it : menu_items) {
            if (it.rect.Contains(px, py)) hover = it;
        }
        if (hover.index < 0 && !(open_menu >= 0 && menu_box.Contains(px, py))) {
            for (const Item& it : Layout(tabs, header)) {
                if (it.part == Item::Part::Row && (py < kHeaderH || px < rail_w)) continue;
                if (it.rect.Contains(px, py)) {
                    hover = it;
                }
            }
        }
        // A disabled row, or a disabled button of an Item row, does not react.
        if (hover.part == Item::Part::Row && hover.index >= 0) {
            const Row& row = tab.rows[static_cast<std::size_t>(hover.index)];
            if (!row.enabled || (row.kind == Row::Kind::Item && hover.segment >= 0 &&
                                 hover.segment < static_cast<int>(row.actions.size()) &&
                                 !row.actions[static_cast<std::size_t>(hover.segment)].enabled)) {
                hover = {};
            }
        }
        if (hover.part == Item::Part::Header && !header[static_cast<std::size_t>(hover.index)].enabled) {
            hover = {};
        }
    }

    // Menu sounds: a tick when the ray comes onto a control that reacts (not while a slider is held).
    if (pointer.valid && drag_row < 0 && !Same(hover, prev_hover) && hover.index >= 0) {
        bool reacts = true;
        if (hover.part == Item::Part::Row) {
            const Row::Kind kind = tab.rows[static_cast<std::size_t>(hover.index)].kind;
            reacts = kind != Row::Kind::Text && !(kind == Row::Kind::Custom && hover.segment < 0);
        }
        if (reacts) Emit(Event::Hover);
    }
    prev_hover = pointer.valid ? hover : Item{};

    const bool down = pointer.valid && pointer.down;
    if (down && !was_down) {
        pressed = hover;
        if (open_menu >= 0 && hover.part != Item::Part::MenuOption &&
            !(hover.part == Item::Part::Row && hover.index == open_menu)) {
            open_menu = -1; // a press anywhere else closes the menu and does nothing more
            pressed = {};
        } else if (hover.part == Item::Part::Row && hover.index >= 0 &&
                   tab.rows[static_cast<std::size_t>(hover.index)].kind == Row::Kind::Slider) {
            drag_row = hover.index;
            Emit(Event::Press);
        }
        if (hover.part == Item::Part::Row) focus_row = hover.index;
    }
    // The tooltip of the row under the pointer, disabled rows included (they say why).
    tip_row = -1;
    tip_action = -1;
    if (pointer.valid && open_menu < 0 && drag_row < 0 && py >= kHeaderH && px >= rail_w) {
        for (const RowBox& b : rows) {
            if (!b.box.Contains(px, py)) continue;
            const Row& row = tab.rows[static_cast<std::size_t>(b.row)];
            if (!row.tooltip.empty() || row.restart) tip_row = b.row;
            if (row.kind == Row::Kind::Item) { // a button's own tooltip, disabled ones included
                const auto buttons = ItemButtons(row, b.box);
                for (int i = 0; i < static_cast<int>(buttons.size()); i++) {
                    if (buttons[static_cast<std::size_t>(i)].Contains(px, py) &&
                        !row.actions[static_cast<std::size_t>(i)].tooltip.empty()) {
                        tip_row = b.row;
                        tip_action = i;
                    }
                }
            }
        }
    }
    // Thumbstick left/right: one step on the slider, segmented button or menu under the pointer
    // (anywhere on its row), else on the row last pressed.
    if (pointer.nudge != 0 && open_menu < 0 && drag_row < 0) {
        int target = -1;
        if (pointer.valid && py >= kHeaderH && px >= rail_w) {
            for (const RowBox& b : rows) {
                if (b.box.Contains(px, py)) target = b.row;
            }
        }
        if (target < 0) target = focus_row;
        if (target >= 0 && target < static_cast<int>(tab.rows.size())) {
            const Row& row = tab.rows[static_cast<std::size_t>(target)];
            if (row.enabled && row.kind == Row::Kind::Slider && row.get_float && row.set_float) {
                const float step = row.step > 0.0f ? row.step : (row.max - row.min) / 100.0f;
                const float now = row.get_float();
                float v = row.step > 0.0f ? row.min + std::round((now - row.min) / step) * step : now;
                v = std::clamp(v + step * static_cast<float>(pointer.nudge), std::min(row.min, row.max),
                               std::max(row.min, row.max));
                if (std::fabs(v - now) > 1.0e-6f) row.set_float(v);
                focus_row = target;
            } else if (row.enabled && (row.kind == Row::Kind::Segmented || row.kind == Row::Kind::Menu) &&
                       row.get_index && row.set_index && !row.options.empty()) {
                const int now = row.get_index();
                const int v = std::clamp(now + pointer.nudge, 0, static_cast<int>(row.options.size()) - 1);
                if (v != now) row.set_index(v);
                focus_row = target;
            }
        }
    }
    if (drag_row >= 0) {
        const RowBox* b = drag_row < static_cast<int>(tab.rows.size()) ? box_of(drag_row) : nullptr;
        if (b == nullptr || !down) {
            drag_row = -1;
        } else {
            const Row& row = tab.rows[static_cast<std::size_t>(drag_row)];
            if (row.enabled && row.get_float && row.set_float && pointer.valid) {
                const float v = SliderValue(row, b->control, px);
                if (std::fabs(v - row.get_float()) > 1.0e-6f) {
                    row.set_float(v);
                }
            }
        }
    }
    if (!down && was_down) {
        if (Same(hover, pressed)) {
            switch (hover.part) {
            case Item::Part::Rail:
                Emit(Event::Tab);
                if (hover.index != active_tab) {
                    SetActiveTab(hover.index);
                    focus_row = -1;
                    open_menu = -1;
                }
                break;
            case Item::Part::Header: {
                const Row& b = header[static_cast<std::size_t>(hover.index)];
                if (b.press_sound == Row::PressSound::Back) Emit(Event::Back);
                else if (b.press_sound == Row::PressSound::Click) Emit(Event::Press);
                if (b.action) b.action();
                break;
            }
            case Item::Part::MenuOption: {
                const Row& row = tab.rows[static_cast<std::size_t>(hover.index)];
                Emit(Event::Press);
                if (row.set_index && (!row.get_index || row.get_index() != hover.segment)) {
                    row.set_index(hover.segment);
                }
                open_menu = -1;
                break;
            }
            case Item::Part::Row: {
                const Row& row = tab.rows[static_cast<std::size_t>(hover.index)];
                // Sliders sounded when grabbed; Text rows and a Custom row's dead places do nothing.
                if (row.kind == Row::Kind::Section) {
                    Emit(Event::Tab);
                } else if (row.press_sound == Row::PressSound::Back) {
                    Emit(Event::Back);
                } else if (row.press_sound == Row::PressSound::Click && row.kind != Row::Kind::Slider &&
                           row.kind != Row::Kind::Text &&
                           (row.kind != Row::Kind::Custom ||
                            (hover.segment >= 0 && hover.segment < static_cast<int>(row.hits.size()) &&
                             row.hits[static_cast<std::size_t>(hover.segment)].enabled))) {
                    Emit(Event::Press);
                }
                switch (row.kind) {
                case Row::Kind::Section:
                    if (row.expanded != nullptr) *row.expanded = !*row.expanded;
                    break;
                case Row::Kind::Switch:
                    if (row.get_bool && row.set_bool) row.set_bool(!row.get_bool());
                    break;
                case Row::Kind::Segmented:
                    if (row.set_index && hover.segment >= 0 &&
                        (!row.get_index || row.get_index() != hover.segment)) {
                        row.set_index(hover.segment);
                    }
                    break;
                case Row::Kind::Menu:
                    open_menu = open_menu == hover.index ? -1 : hover.index;
                    break;
                case Row::Kind::Button:
                    if (row.action) row.action();
                    break;
                case Row::Kind::Custom:
                    if (row.click && hover.segment >= 0 && hover.segment < static_cast<int>(row.hits.size()) &&
                        row.hits[static_cast<std::size_t>(hover.segment)].enabled) {
                        row.click(hover.segment);
                    }
                    break;
                case Row::Kind::Item:
                    if (hover.segment >= 0 && hover.segment < static_cast<int>(row.actions.size())) {
                        const RowAction& a = row.actions[static_cast<std::size_t>(hover.segment)];
                        if (a.enabled && a.action) a.action();
                    }
                    break;
                default:
                    break;
                }
                break;
            }
            }
        }
        pressed = {};
    }
    was_down = down;

    const std::string signature = Signature(tabs, header, hover);
    if (!dirty && signature == last_signature) {
        return false;
    }
    last_signature = signature;
    dirty = false;
    // A tab switch or a setter above may have changed the rows: lay out again for drawing.
    const Tab& shown = tabs[static_cast<std::size_t>(std::clamp(active_tab, 0, static_cast<int>(tabs.size()) - 1))];
    rows = LayoutRows(shown, content_h);
    Draw(tabs, header, rows, hover);
    return true;
}

void SettingsMenu::Draw(const std::vector<Tab>& tabs, const std::vector<Row>& header,
                        const std::vector<RowBox>& rows, const Item& hover) {
    kit.Begin(canvas);
    canvas.Clear(Rgb(Tok::kSurface));
    const Tab& tab = tabs[static_cast<std::size_t>(std::clamp(active_tab, 0, static_cast<int>(tabs.size()) - 1))];
    const auto state_of = [&](const Item& item, bool enabled) {
        if (!enabled) return State::Disabled;
        if (Same(pressed, item) && was_down) return State::Pressed;
        if (Same(hover, item)) return State::Hover;
        return State::Rest;
    };

    // The rail.
    if (rail_w > 0.0f) kit.Fill({0.0f, 0.0f, rail_w, height_dp}, 0.0f, Tok::kSurfaceContainer);
    for (int i = 0; i < static_cast<int>(tabs.size()) && rail_w > 0.0f; i++) {
        const Item item{Item::Part::Rail, i, -1, {}};
        kit.RailItem(RailItem(i, static_cast<int>(tabs.size())), tabs[static_cast<std::size_t>(i)].icon,
                     tabs[static_cast<std::size_t>(i)].label, i == active_tab, state_of(item, true));
    }

    // The rows, clipped under the header.
    const float x0 = rail_w + kPad, x1 = width_dp - kPad;
    kit.Clip({rail_w, kHeaderH, width_dp, height_dp});
    for (const RowBox& b : rows) {
        if (b.box.y1 <= kHeaderH || b.box.y0 >= height_dp) continue;
        const Row& row = tab.rows[static_cast<std::size_t>(b.row)];
        const Item item{Item::Part::Row, b.row, -1, {}};
        const State st = state_of(item, row.enabled);
        const float op = row.enabled ? 1.0f : kDisabledContent;
        const bool has_support = !row.support.empty();
        const auto label_and_support = [&](float label_cy, float width) {
            const std::string label = kit.Fit(Type::Body, row.label, width - (row.restart ? 28.0f : 0.0f));
            const float label_w = kit.TextMid(x0, label_cy, Type::Body, Tok::kOnSurface, label, 0, op);
            if (row.restart) {
                kit.Icon(x0 + label_w + 16.0f, label_cy, 18.0f, Icon::kRestartAlt, false, Tok::kOnSurfaceVariant, op);
            }
            if (has_support) {
                kit.TextMid(x0, label_cy + kSupportH + 2.0f, Type::Tooltip, Tok::kOnSurfaceVariant,
                            kit.Fit(Type::Tooltip, row.support, width), 0, op);
            }
        };
        switch (row.kind) {
        case Row::Kind::Section: {
            const Rect line{x0 - 12.0f, b.box.y0 + 6.0f, x1 + 12.0f, b.box.y1 - 2.0f};
            if (row.expanded != nullptr) {
                kit.StateLayer(line, 14.0f, Tok::kOnSurface, st);
                kit.Icon(x1 - 12.0f, b.box.y0 + 30.0f, 24.0f, *row.expanded ? Icon::kExpandLess : Icon::kExpandMore,
                         false, Tok::kOnSurfaceVariant);
            }
            kit.Line(x0, b.box.y0 + 8.0f, x1, b.box.y0 + 8.0f, 1.0f, Tok::kOutlineVariant);
            kit.TextMid(x0, b.box.y0 + 30.0f, Type::Label, Tok::kPrimary, row.label);
            break;
        }
        case Row::Kind::Switch: {
            const Rect line{x0 - 12.0f, b.box.y0 + 2.0f, x1 + 12.0f, b.box.y1 - 2.0f};
            kit.StateLayer(line, 16.0f, Tok::kOnSurface, st);
            const float cy = b.box.y0 + (has_support ? 26.0f : b.box.H() * 0.5f);
            label_and_support(cy, x1 - x0 - 76.0f);
            kit.Switch({b.control.x0, b.box.y0, b.control.x1, b.box.y0 + (has_support ? 52.0f : b.box.H())},
                       row.get_bool && row.get_bool(), st);
            break;
        }
        case Row::Kind::Slider: {
            label_and_support(b.box.y0 + 22.0f, x1 - x0);
            const float v = row.get_float ? row.get_float() : row.min;
            const State sst = drag_row == b.row ? State::Pressed : st;
            int stops = 0;
            if (row.step > 0.0f) {
                const float n = (row.max - row.min) / row.step;
                if (n >= 2.0f && n <= 12.0f) stops = static_cast<int>(std::lround(n));
            }
            kit.Slider(b.control, SliderT(row, v), FormatValue(row, v), sst, stops, kValueW);
            break;
        }
        case Row::Kind::Segmented: {
            label_and_support(b.box.y0 + 22.0f, x1 - x0);
            int hs = -1, ps = -1;
            if (hover.part == Item::Part::Row && hover.index == b.row) hs = hover.segment;
            if (pressed.part == Item::Part::Row && pressed.index == b.row && was_down) ps = pressed.segment;
            kit.Segmented(b.control, row.options, row.get_index ? row.get_index() : -1, hs, ps, !row.enabled);
            break;
        }
        case Row::Kind::Menu: {
            label_and_support(b.box.y0 + 30.0f, x1 - x0 - kMenuW - 16.0f);
            const int sel = row.get_index ? row.get_index() : -1;
            const std::string value =
                sel >= 0 && sel < static_cast<int>(row.options.size()) ? row.options[static_cast<std::size_t>(sel)] : "";
            kit.MenuButton(b.control, value, open_menu == b.row, st);
            break;
        }
        case Row::Kind::Button: {
            kit.Button(b.control, row.style, row.icon, row.label, st);
            if (has_support) {
                kit.TextMid(x0, b.control.y1 + 14.0f, Type::Tooltip, Tok::kOnSurfaceVariant,
                            kit.Fit(Type::Tooltip, row.support, x1 - x0), 0, op);
            }
            break;
        }
        case Row::Kind::Item: {
            const auto buttons = ItemButtons(row, b.box);
            float right = x1;
            for (int i = 0; i < static_cast<int>(buttons.size()); i++) {
                const RowAction& a = row.actions[static_cast<std::size_t>(i)];
                const Item bi{Item::Part::Row, b.row, i, {}};
                kit.Button(buttons[static_cast<std::size_t>(i)], a.style, a.icon, a.label, state_of(bi, row.enabled && a.enabled));
                right = std::min(right, buttons[static_cast<std::size_t>(i)].x0);
            }
            const float text_w = (buttons.empty() ? x1 : right - 24.0f) - x0; // 24 dp before the first button
            const float cy = b.box.Cy();
            if (has_support) {
                kit.TextMid(x0, cy - 11.0f, Type::Body, Tok::kOnSurface, kit.Fit(Type::Body, row.label, text_w), 0, op);
                kit.TextMid(x0, cy + 13.0f, Type::Tooltip, row.support_error ? Tok::kError : Tok::kOnSurfaceVariant,
                            kit.Fit(Type::Tooltip, row.support, text_w), 0, op);
            } else {
                kit.TextMid(x0, cy, Type::Body, Tok::kOnSurface, kit.Fit(Type::Body, row.label, text_w), 0, op);
            }
            break;
        }
        case Row::Kind::Custom:
            if (row.draw_hits) {
                const bool here = hover.part == Item::Part::Row && hover.index == b.row;
                const bool held = was_down && pressed.part == Item::Part::Row && pressed.index == b.row;
                row.draw_hits(kit, b.box, here ? hover.segment : -1, held ? pressed.segment : -1);
            } else if (row.draw) {
                row.draw(kit, b.box);
            }
            break;
        case Row::Kind::Text: {
            const auto lines = kit.TooltipLines(row.label, x1 - x0);
            float y = b.box.y0 + 6.0f;
            for (const auto& l : lines) {
                kit.TextMid(x0, y + kSupportH * 0.5f, Type::Tooltip, Tok::kOnSurfaceVariant, l, 0, op);
                y += kSupportH;
            }
            break;
        }
        }
    }
    kit.ClearClip();

    // A scroll bar when the rows run past the panel.
    float content_h = 0.0f;
    (void)LayoutRows(tab, content_h);
    const float view_h = height_dp - kHeaderH;
    if (content_h > view_h) {
        const float bar_h = std::max(32.0f, view_h * view_h / content_h);
        const float t = scroll / std::max(content_h - view_h + 24.0f, 1.0f);
        const float y = kHeaderH + t * (view_h - bar_h);
        kit.Fill({width_dp - 8.0f, y, width_dp - 4.0f, y + bar_h}, 2.0f, Tok::kOutline, 0.6f);
    }

    // The header over the rows.
    kit.Fill({rail_w, 0.0f, width_dp, kHeaderH}, 0.0f, Tok::kSurface);
    kit.Text(x0, 48.0f, Type::Headline, Tok::kOnSurface, tab.title.empty() ? tab.label : tab.title);
    for (int i = 0; i < static_cast<int>(header.size()); i++) {
        const Row& b = header[static_cast<std::size_t>(i)];
        const Item item{Item::Part::Header, i, -1, {}};
        kit.Button(HeaderButton(header, i), b.style, b.icon, b.label, state_of(item, b.enabled));
    }

    // The tooltip of the place under the pointer on a Custom row, above it (or below).
    const Row* hit_row = hover.part == Item::Part::Row && hover.index >= 0 && hover.segment >= 0 &&
                                 hover.index < static_cast<int>(tab.rows.size())
                             ? &tab.rows[static_cast<std::size_t>(hover.index)]
                             : nullptr;
    if (hit_row && hit_row->kind == Row::Kind::Custom && hover.segment < static_cast<int>(hit_row->hits.size()) &&
        !hit_row->hits[static_cast<std::size_t>(hover.segment)].tooltip.empty()) {
        const std::string& text = hit_row->hits[static_cast<std::size_t>(hover.segment)].tooltip;
        constexpr float kTipW = 320.0f;
        const float lines = static_cast<float>(std::max<std::size_t>(kit.TooltipLines(text, kTipW - 20.0f).size(), 1));
        const Rect& r = hover.rect;
        const bool above = r.y0 - (20.0f * lines + 14.0f) >= kHeaderH;
        const float cx = std::clamp(r.Cx(), rail_w + kTipW * 0.5f, width_dp - kTipW * 0.5f);
        kit.TooltipWrapped(cx, above ? r.y0 - 2.0f : r.y1 + 2.0f, text, above, kTipW);
    } else if (tip_row >= 0 && tip_row < static_cast<int>(tab.rows.size())) {
    // The tooltip over the row under the pointer: above it, or below when the header is in the way.
        const Row& row = tab.rows[static_cast<std::size_t>(tip_row)];
        std::string text = row.tooltip;
        if (row.restart) text += std::string(text.empty() ? "" : " ") + "Applies after a restart.";
        for (const RowBox& b : rows) {
            if (b.row != tip_row) continue;
            constexpr float kTipW = 420.0f;
            if (tip_action >= 0 && tip_action < static_cast<int>(row.actions.size())) {
                // A button's tooltip: above the button, kept inside the pane.
                const std::string& t = row.actions[static_cast<std::size_t>(tip_action)].tooltip;
                const Rect r = ItemButtons(row, b.box)[static_cast<std::size_t>(tip_action)];
                float widest = 0.0f;
                for (const auto& l : kit.TooltipLines(t, kTipW - 20.0f)) widest = std::max(widest, kit.TextWidth(Type::Tooltip, l));
                const float half = (widest + 20.0f) * 0.5f;
                const float cx = std::clamp(r.Cx(), x0 + half, x1 - half);
                const float lines = static_cast<float>(std::max<std::size_t>(kit.TooltipLines(t, kTipW - 20.0f).size(), 1));
                const bool above = r.y0 - (20.0f * lines + 14.0f) >= kHeaderH;
                kit.TooltipWrapped(cx, above ? r.y0 - 2.0f : r.y1 + 2.0f, t, above, kTipW);
                continue;
            }
            const float lines = static_cast<float>(std::max<std::size_t>(kit.TooltipLines(text, kTipW - 20.0f).size(), 1));
            const bool above = b.box.y0 - (20.0f * lines + 14.0f) >= kHeaderH;
            kit.TooltipWrapped(x0 + kTipW * 0.5f, above ? b.box.y0 + 6.0f : b.box.y1 - 6.0f, text, above, kTipW);
        }
    }

    // The open drop-down menu on top of everything.
    if (open_menu >= 0) {
        for (const RowBox& b : rows) {
            if (b.row != open_menu) continue;
            const Row& row = tab.rows[static_cast<std::size_t>(open_menu)];
            const float h = 16.0f + Kit::MenuItemHeight() * static_cast<float>(row.options.size());
            float y0 = b.control.y1 + 4.0f;
            if (y0 + h > height_dp - 8.0f) y0 = std::max(8.0f, b.control.y0 - 4.0f - h);
            const int hv = hover.part == Item::Part::MenuOption ? hover.segment : -1;
            kit.Menu({b.control.x0, y0, b.control.x1, y0 + h}, row.options, row.get_index ? row.get_index() : -1, hv);
            // The option under the pointer: its own tooltip, to the left of the menu, level with it.
            if (hv >= 0 && hv < static_cast<int>(row.option_tooltips.size()) &&
                !row.option_tooltips[static_cast<std::size_t>(hv)].empty()) {
                const std::string& text = row.option_tooltips[static_cast<std::size_t>(hv)];
                constexpr float kTipW = 420.0f;
                float widest = 0.0f;
                for (const auto& l : kit.TooltipLines(text, kTipW - 20.0f)) widest = std::max(widest, kit.TextWidth(Type::Tooltip, l));
                const float w = widest + 20.0f;
                const float iy = y0 + 8.0f + Kit::MenuItemHeight() * static_cast<float>(hv);
                kit.TooltipWrapped(b.control.x0 - 8.0f - w * 0.5f, iy, text, false, kTipW);
            }
        }
    }
}

} // namespace kf::md3
