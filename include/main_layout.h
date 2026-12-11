// Copyright 2026 LiteProcManager Authors. All rights reserved.

#ifndef LITE_PROC_MANAGER_MAIN_LAYOUT_H_
#define LITE_PROC_MANAGER_MAIN_LAYOUT_H_

#include <algorithm>

namespace lite_proc_manager {

// Scales a length designed at 96 DPI to the given DPI, rounding to nearest.
inline int ScaleForDpi(int value, int dpi) {
  if (dpi <= 0) dpi = 96;
  return (value * dpi + (value >= 0 ? 48 : -48)) / 96;
}

struct LayoutRect {
  int x{0};
  int y{0};
  int width{0};
  int height{0};
  int right() const { return x + width; }
  int bottom() const { return y + height; }
};

// Sizes measured from the live controls, in physical pixels. Zero means
// "not measured"; the 96-DPI design size scaled to `dpi` is used instead.
struct MainLayoutMetrics {
  int dpi{96};
  int control_height{0};      // Tallest edit/combo with the current UI font.
  int tab_header_height{0};   // Height of the tab row with the current font.
};

// Placement of the main window's fixed chrome. Rows are stacked from measured
// heights so that a larger DPI or UI font can never make them overlap.
struct MainLayout {
  LayoutRect search;
  LayoutRect interval;
  LayoutRect tree_button;
  LayoutRect columns_button;
  LayoutRect admin_button;
  LayoutRect picker_button;
  LayoutRect topmost_button;
  LayoutRect options_button;
  LayoutRect monitor_button;
  LayoutRect refresh_button;
  LayoutRect endtask_button;
  LayoutRect tab;
  LayoutRect filter_column;
  LayoutRect filter_operator;
  LayoutRect filter_value;
  LayoutRect filter_clear;
  LayoutRect saved_filters;
  int combo_drop_height{0};
  int process_content_top{0};  // Below the filter row (Processes tab).
  int other_content_top{0};    // Directly below the tabs (other tabs).
};

inline MainLayout ComputeMainLayout(int client_width,
                                    const MainLayoutMetrics& metrics) {
  const int dpi = metrics.dpi > 0 ? metrics.dpi : 96;
  const auto s = [dpi](int value) { return ScaleForDpi(value, dpi); };

  MainLayout l;
  const int margin = s(10);
  const int control_h = (std::max)(s(24), metrics.control_height);
  const int button_h = (std::max)(s(26), control_h);
  const int button_w = (std::max)(s(32), button_h + s(4));
  const int button_gap = s(4);
  const int row_y = s(7);
  const int control_y = row_y + (button_h - control_h) / 2;
  l.combo_drop_height = s(300);

  // Row 1, left group.
  l.search = {margin, control_y, s(244), control_h};
  l.interval = {l.search.right() + s(8), control_y, s(80), control_h};
  l.tree_button = {l.interval.right() + s(8), row_y, button_w, button_h};
  l.columns_button = {l.tree_button.right() + button_gap, row_y, button_w, button_h};
  l.admin_button = {l.columns_button.right() + button_gap, row_y, button_w, button_h};
  l.picker_button = {l.admin_button.right() + button_gap, row_y, button_w, button_h};

  // Row 1, right group: anchored to the right edge, but never over the left.
  const int right_group_w = button_w * 5 + button_gap * 4;
  const int right_group_x = (std::max)(l.picker_button.right() + s(6),
                                       client_width - margin - right_group_w);
  LayoutRect* right_group[] = {&l.topmost_button, &l.options_button,
                               &l.monitor_button, &l.refresh_button,
                               &l.endtask_button};
  int x = right_group_x;
  for (LayoutRect* button : right_group) {
    *button = {x, row_y, button_w, button_h};
    x += button_w + button_gap;
  }

  // Row 2: tabs, as tall as their measured header.
  const int tab_h = (std::max)(s(26), metrics.tab_header_height + s(2));
  l.tab = {0, row_y + button_h + s(3), (std::max)(0, client_width), tab_h};
  l.other_content_top = l.tab.bottom();

  // Row 3: condition filter (Processes tab). Shrinks on narrow windows so the
  // saved-filter menu stays reachable.
  const int filter_y = l.tab.bottom() + s(2);
  const int shortfall = (std::max)(0, s(690) - client_width);
  const int column_w = (std::max)(s(76), s(220) - shortfall / 2);
  const int value_w = (std::max)(s(48), s(200) - (shortfall + 1) / 2);
  l.filter_column = {margin, filter_y, column_w, control_h};
  l.filter_operator = {l.filter_column.right() + s(8), filter_y, s(90), control_h};
  l.filter_value = {l.filter_operator.right() + s(8), filter_y, value_w, control_h};
  l.filter_clear = {l.filter_value.right() + s(8), filter_y,
                    (std::max)(s(28), control_h), control_h};
  l.saved_filters = {l.filter_clear.right() + s(8), filter_y, s(100), control_h};
  l.process_content_top = filter_y + control_h + s(4);
  return l;
}

}  // namespace lite_proc_manager

#endif  // LITE_PROC_MANAGER_MAIN_LAYOUT_H_
