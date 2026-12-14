// Copyright 2026 LiteProcManager Authors. All rights reserved.

#ifndef LITE_PROC_MANAGER_MAIN_WINDOW_H_
#define LITE_PROC_MANAGER_MAIN_WINDOW_H_

#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "app_settings.h"
#include "icon_helper.h"
#include "main_layout.h"
#include "monitor_service.h"
#include "tray_policy.h"
#include "performance_view.h"
#include "process_item.h"
#include "process_snapshot_service.h"
#include "service_item.h"
#include "service_manager_service.h"

namespace lite_proc_manager {

enum class MainTab {
  kProcesses = 0,
  kPerformance = 1,
  kServices = 2,
};

class MainWindow {
 public:
  MainWindow();
  ~MainWindow();

  bool Create(HINSTANCE instance, int cmd_show);
  int RunMessageLoop();

  bool IsDarkMode() const { return settings_.theme == AppTheme::kDark; }
  MainTab GetCurrentTab() const { return current_tab_; }

 private:
  struct ProcessIdentity {
    uint32_t process_id{0};
    uint64_t creation_time{0};

    bool operator==(const ProcessIdentity& other) const noexcept {
      return process_id == other.process_id && creation_time == other.creation_time;
    }
  };

  struct ProcessIdentityHash {
    size_t operator()(const ProcessIdentity& identity) const noexcept;
  };

  using TreeNodeIndex =
      std::unordered_map<ProcessIdentity, HTREEITEM, ProcessIdentityHash>;

  struct ProcessListViewState {
    std::vector<ProcessIdentity> selected_items;
    std::optional<ProcessIdentity> focused_item;
    std::optional<ProcessIdentity> top_item;
  };

  struct ProcessTreeViewState {
    bool had_items{false};
    std::vector<ProcessIdentity> expanded_items;
    std::optional<ProcessIdentity> selected_item;
    std::optional<ProcessIdentity> first_visible_item;
  };

  static LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
  LRESULT HandleMessage(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);

  void InitializeComponents();
  void RebuildListViewColumns();
  void PopulateIntervalComboBox();
  void UpdateTimerInterval();
  void SetControlTooltip(HWND control_hwnd, const std::wstring& text);
  void RefreshData();
  void UpdateStatusLabels();
  void ApplyConditionFilter();
  void OnFilterConditionChanged(bool refresh_snapshot = false);
  void ShowSavedFiltersMenu();
  void ManageSavedFilters();
  void SaveSavedFilters(std::vector<SavedProcessFilter>& draft);
  SavedProcessFilter CaptureFilter() const;
  void ApplySavedFilter(const SavedProcessFilter& filter);
  void ScheduleFilterSettingsSave();
  void FlushPendingFilterSettingsSave();
  bool SaveSettingsPreservingPendingTheme();
  bool SaveSettingsWithRetry();
  void ApplyFilterAndDisplay();
  void UpdateListView(const ProcessListViewState* preserved_state = nullptr);
  void UpdateTreeView(const ProcessTreeViewState* preserved_state = nullptr);
  void AddTreeNode(HTREEITEM parent_node, const std::shared_ptr<ProcessItem>& process,
                   TreeNodeIndex& node_index);
  void SortItems();
  static std::optional<ProcessIdentity> GetProcessIdentity(const ProcessItem& process);
  ProcessListViewState CaptureListViewState() const;
  ProcessTreeViewState CaptureTreeViewState() const;

  std::shared_ptr<ProcessItem> GetSelectedProcess();
  std::vector<std::shared_ptr<ProcessItem>> GetSelectedProcesses();
  void EndSelectedProcess();
  void EndSelectedProcessTree();
  void SetSelectedProcessPriority(ProcessPriorityClass priority);
  void OpenSelectedFileLocation();
  void SearchSelectedProcessOnline();
  void ShowSelectedProcessProperties();
  void OpenMonitorSettings();
  void SaveAndApplyMonitorRules(std::vector<MonitorRule> rules);
  void OpenOptionsDialog();
  void ShowAboutDialog();
  void ApplyTheme();
  void RestartApplication();
  void RestartAsAdministrator();
  static bool IsCurrentProcessElevated();
  void UpdateLanguageAndUI();
  void ReloadDpiScaledIcons();
  void AddSelectedProcessToMonitor();
  void CopySelectedInfo(ProcessColumnId col_id);
  void CopySelectedAsJson();
  void CopySelectedAsTsv();
  void ExportSelectedAsJson();
  void ExportSelectedAsTsv();
  void SetClipboardText(const std::wstring& text);

  void ShowContextMenu(int x, int y);
  void ShowHeaderContextMenu(int x, int y, int col_index);
  void HideColumnByIndex(int visible_col_index);
  void OpenColumnSelectorDialog();
  static LRESULT CALLBACK HeaderSubclassProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam,
                                             UINT_PTR uIdSubclass, DWORD_PTR dwRefData);
  bool RegisterTrayIcon();
  void OnTaskbarCreated();
  void UpdateTrayTooltip();
  void ShowTrayContextMenu();
  void MinimizeToTray();
  void RestoreFromTray() const;
  void ResizeChildren(int width, int height);
  void RelayoutChildren();
  MainLayoutMetrics MeasureLayoutMetrics() const;
  bool MoveKeyboardFocus(bool backwards);
  int Scale(int value) const { return ScaleForDpi(value, static_cast<int>(dpi_)); }
  void OnDpiChanged(UINT dpi, const RECT* suggested_rect);

  // Tab and Services Management
  void OnTabChanged();
  void UpdateTabControlStates();
  void RebuildServiceListViewColumns();
  void RefreshServicesData();
  void StartServiceRefreshWorker();
  void StopServiceRefreshWorker();
  void ServiceRefreshWorker();
  void ApplyServiceFilterAndDisplay();
  void UpdateServiceListView();
  void SortServices();
  std::shared_ptr<ServiceItem> GetSelectedService();
  void ControlSelectedService(ServiceControlAction action);
  void CompleteServiceControl();
  bool IsServiceControlPending(const std::wstring& service_name) const;
  void ChangeSelectedServiceStartupType(DWORD start_type);
  void ShowServiceContextMenu(int x, int y);
  void GoToSelectedServiceProcess();
  bool SelectProcessById(DWORD pid);
  void SelectWindowProcess(HWND target);
  static LRESULT CALLBACK WindowPickerProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam,
                                           UINT_PTR subclass_id, DWORD_PTR ref_data);
  void GoToProcessRelatedServices();
  void SelectRelatedServices(DWORD pid);
  void StartPerformanceWorker();
  void StopPerformanceWorker();
  void PerformanceWorker(HWND target);
  void UpdatePerformanceView();
  PerformanceStrings BuildPerformanceStrings() const;

  HWND hwnd_{nullptr};
  HINSTANCE instance_{nullptr};

  // Controls
  HWND search_edit_{nullptr};
  HWND interval_combo_{nullptr};
  HWND window_picker_{nullptr};
  HWND btn_tree_{nullptr};
  HWND btn_columns_{nullptr};
  HWND btn_restart_admin_{nullptr};
  HWND btn_topmost_{nullptr};
  HWND btn_options_{nullptr};
  HWND btn_monitor_{nullptr};
  HWND btn_refresh_{nullptr};
  HWND btn_endtask_{nullptr};

  // Condition Filter Controls
  HWND filter_col_combo_{nullptr};
  HWND filter_op_combo_{nullptr};
  HWND filter_val_edit_{nullptr};
  HWND saved_filters_btn_{nullptr};
  bool restoring_filter_{false};
  bool filter_value_invalid_{false};
  HWND filter_clear_btn_{nullptr};

  // Tab & Views
  HWND tab_control_{nullptr};
  HWND listview_hwnd_{nullptr};
  HWND treeview_hwnd_{nullptr};
  HWND service_list_view_{nullptr};
  PerformanceView performance_view_;
  HWND statusbar_hwnd_{nullptr};
  HWND tooltip_hwnd_{nullptr};

  UINT dpi_{96};
  NOTIFYICONDATAW notify_icon_data_{0};
  bool tray_icon_registered_{false};
  UINT taskbar_created_message_{0};
  HMENU context_menu_{nullptr};
  HMENU tray_menu_{nullptr};
  HMENU service_context_menu_{nullptr};
  int context_header_col_index_{-1};

  // Services & State
  AppSettings settings_;
  std::optional<AppTheme> pending_theme_change_;
  ProcessSnapshotService snapshot_service_;
  MonitorService monitor_service_;
  ServiceManagerService service_manager_service_;
  std::shared_ptr<const PerformanceSnapshot> performance_snapshot_{
      std::make_shared<const PerformanceSnapshot>()};
  std::shared_ptr<const PerformanceSnapshot> latest_performance_snapshot_;
  std::mutex performance_mutex_;
  std::condition_variable performance_cv_;
  bool performance_stopping_{false};
  bool performance_view_visible_{false};
  bool performance_notification_pending_{false};
  std::thread performance_thread_;
  IconHelper icon_helper_;
  bool is_elevated_{false};
  MainTab current_tab_{MainTab::kProcesses};

  std::vector<std::shared_ptr<ProcessItem>> all_processes_;
  std::vector<std::shared_ptr<ProcessItem>> display_processes_;
  std::vector<std::shared_ptr<ProcessItem>> filtered_processes_;
  // Keep TreeView item data alive until the corresponding nodes are deleted.
  std::vector<std::shared_ptr<ProcessItem>> tree_view_processes_;
  std::vector<ProcessColumnId> visible_process_columns_;
  std::optional<ProcessListViewState> saved_list_view_state_;
  std::optional<ProcessTreeViewState> saved_tree_view_state_;
  bool list_view_data_current_{false};
  bool tree_view_data_current_{false};
  bool settings_save_pending_{false};
  SystemTotals totals_;

  int sort_column_index_{0};
  bool sort_ascending_{true};

  std::vector<std::shared_ptr<ServiceItem>> all_services_;
  bool service_snapshot_loaded_{false};
  std::optional<DWORD> pending_related_service_pid_;
  std::vector<std::shared_ptr<ServiceItem>> filtered_services_;
  int service_sort_column_{0};
  bool service_sort_ascending_{true};
  std::thread service_refresh_thread_;
  std::mutex service_refresh_mutex_;
  std::condition_variable service_refresh_cv_;
  bool service_refresh_requested_{false};
  bool service_refresh_stopping_{false};
  std::atomic_bool service_refresh_cancellation_{false};
  struct ServiceRefreshResult {
    std::optional<ServiceManagerService::Snapshot> snapshot;
  };
  // Guarded by service_refresh_mutex_. One wake-up covers the pending result.
  std::optional<ServiceRefreshResult> pending_services_;
  std::optional<ServiceControlRequest> service_control_request_;
  std::optional<ServiceControlResult> service_control_result_;
  // UI-thread state, retained until the completion result is processed.
  std::wstring pending_service_control_name_;

  HBRUSH search_active_brush_{nullptr};
  HFONT list_font_{nullptr};
  HFONT ui_font_{nullptr};

  // Colorful Toolbar Icons
  HICON hicon_tree_{nullptr};
  HICON hicon_list_{nullptr};
  HICON hicon_columns_{nullptr};
  HICON hicon_shield_{nullptr};
  HICON hicon_topmost_{nullptr};
  HICON hicon_topmost_off_{nullptr};
  HICON hicon_options_{nullptr};
  HICON hicon_monitor_{nullptr};
  HICON hicon_refresh_{nullptr};
  HICON hicon_endtask_{nullptr};
};

}  // namespace lite_proc_manager

#endif  // LITE_PROC_MANAGER_MAIN_WINDOW_H_
