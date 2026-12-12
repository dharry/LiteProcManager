// Copyright 2026 LiteProcManager Authors. All rights reserved.

#ifndef LITE_PROC_MANAGER_MAIN_LAYOUT_H_
#define LITE_PROC_MANAGER_MAIN_LAYOUT_H_

#include <algorithm>
#include <initializer_list>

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
  int saved_filters_width{0};  // Width needed for the localized button label.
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
  client_width = (std::max)(0, client_width);
  const int margin = (std::min)(s(10), client_width / 4);
  const int right_edge = client_width - margin;
  const int row_width = right_edge - margin;
  const int control_h = (std::max)(s(24), metrics.control_height);
  const int button_h = (std::max)(s(26), control_h);
  const int button_w = (std::max)(s(32), button_h + s(4));
  const int button_gap = s(4);
  int row_y = s(7);
  int x = margin;
  l.combo_drop_height = s(300);

  const auto place = [&](LayoutRect& rect, int preferred_width, int height,
                         int row_height, int gap) {
    const int width = (std::min)(preferred_width, row_width);
    if (x > margin && x + gap + width > right_edge) {
      x = margin;
      row_y += row_height + button_gap;
    } else if (x > margin) {
      x += gap;
    }
    rect = {x, row_y + (row_height - height) / 2, width, height};
    x += width;
  };

  // Shrink the search box first. If a single row still cannot fit, keep
  // controls in the same order and wrap at the right edge.
  const int right_group_w = button_w * 5 + button_gap * 4;
  const int interval_w = s(80);
  const int single_row_search_w = row_width - interval_w - s(8) * 2 -
      button_w * 4 - button_gap * 3 - s(6) - right_group_w;
  const int search_w = std::clamp(single_row_search_w, s(96), s(244));
  place(l.search, search_w, control_h, button_h, 0);
  place(l.interval, interval_w, control_h, button_h, s(8));
  place(l.tree_button, button_w, button_h, button_h, s(8));
  for (auto* button : {&l.columns_button, &l.admin_button, &l.picker_button}) {
    place(*button, button_w, button_h, button_h, button_gap);
  }

  const bool align_right = row_y == s(7) && x + s(6) + right_group_w <= right_edge;
  if (align_right) {
    x = right_edge - right_group_w;
  }
  place(l.topmost_button, button_w, button_h, button_h, align_right ? 0 : s(6));
  for (auto* button : {&l.options_button, &l.monitor_button,
                       &l.refresh_button, &l.endtask_button}) {
    place(*button, button_w, button_h, button_h, button_gap);
  }

  // Tabs follow the final toolbar row.
  const int tab_h = (std::max)(s(26), metrics.tab_header_height + s(2));
  l.tab = {0, row_y + button_h + s(3), (std::max)(0, client_width), tab_h};
  l.other_content_top = l.tab.bottom();

  // Condition filter (Processes tab). Shrink the wide fields before wrapping.
  row_y = l.tab.bottom() + s(2);
  x = margin;
  const int clear_w = (std::max)(s(28), control_h);
  const int saved_w = (std::max)(s(100), metrics.saved_filters_width);
  const int shortfall = (std::max)(0, s(220) + s(90) + s(200) +
      clear_w + saved_w + s(8) * 4 - row_width);
  const int column_w = (std::max)(s(76), s(220) - shortfall / 2);
  const int value_w = (std::max)(s(48), s(200) - (shortfall + 1) / 2);
  place(l.filter_column, column_w, control_h, control_h, 0);
  place(l.filter_operator, s(90), control_h, control_h, s(8));
  place(l.filter_value, value_w, control_h, control_h, s(8));
  place(l.filter_clear, clear_w, control_h, control_h, s(8));
  place(l.saved_filters, saved_w, control_h, control_h, s(8));
  l.process_content_top = row_y + control_h + s(4);
  return l;
}

}  // namespace lite_proc_manager

#endif  // LITE_PROC_MANAGER_MAIN_LAYOUT_H_
