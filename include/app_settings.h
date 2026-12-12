// Copyright 2026 LiteProcManager Authors. All rights reserved.

#ifndef LITE_PROC_MANAGER_APP_SETTINGS_H_
#define LITE_PROC_MANAGER_APP_SETTINGS_H_

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "monitor_rule.h"
#include "process_column.h"
#include "process_snapshot_service.h"

namespace lite_proc_manager {

enum class AppTheme {
  kLight,
  kDark,
};

enum class AppLanguage {
  kAuto,
  kJapanese,
  kEnglish,
};

enum class ViewDisplayMode {
  kFlatList,
  kProcessTree,
};

struct SavedProcessFilter {
  std::wstring name;
  std::wstring query;
  ProcessColumnId column{ProcessColumnId::kCpu};
  ComparisonOperator op{ComparisonOperator::kGreaterThanOrEqual};
  std::wstring value;  // Text in the filter edit, including the displayed unit convention.
  std::optional<ProcessColumnId> sort_column;
  bool ascending{true};

  std::optional<MonitorCondition> ParseCondition() const;
};

class AppSettings {
 public:
  AppSettings();
  ~AppSettings() = default;

  AppTheme theme{AppTheme::kLight};
  AppLanguage language{AppLanguage::kAuto};
  std::wstring list_font_name{L"Segoe UI"};
  int list_font_size{9};
  std::wstring ui_font_name{L"Yu Gothic UI"};
  int ui_font_size{9};
  ViewDisplayMode display_mode{ViewDisplayMode::kFlatList};
  int refresh_interval_seconds{5};
  bool always_on_top{false};
  bool minimize_to_tray{true};
  bool auto_start{false};
  // Outer dimensions of the window in its restored state.
  int window_width{1150};
  int window_height{700};
  bool is_maximized{false};
  std::vector<ProcessColumnInfo> columns;
  std::vector<MonitorRule> monitor_rules;
  std::vector<SavedProcessFilter> saved_filters;
  bool display_filter_enabled{false};
  MonitorCondition display_filter_condition;
  std::vector<std::wstring> excluded_processes{L"Memory Compression", L"Secure System", L"System Idle Process"};

  static AppSettings Load();
  std::optional<ProcessSnapshotOptions> GetProcessSnapshotOptions(
      bool process_list_visible) const;
  static AppSettings LoadFrom(const std::wstring& settings_path, const std::wstring& rules_path);
  void UpdateWindowPlacement(const WINDOWPLACEMENT& placement);
  bool SaveSettings(std::optional<AppTheme> theme_override = std::nullopt) const;
  bool SaveMonitorRules() const;
  bool MonitorRulesLoadFailed() const { return monitor_rules_load_failed_; }
  void Save() const;

  bool SaveSettingsTo(const std::wstring& path,
                      std::optional<AppTheme> theme_override = std::nullopt) const;
  bool SaveMonitorRulesTo(const std::wstring& path) const;

  static constexpr const wchar_t* kAutoStartRegistrySubkey =
      L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
  static constexpr const wchar_t* kAutoStartRegistryValueName =
      L"LiteProcManager";

  // True when an autostart command line launches executable_path (quoted or
  // bare, compared case-insensitively).
  static bool AutoStartCommandTargetsExecutable(
      const std::wstring& command, const std::wstring& executable_path);
  // Runs apply(desired). Reports the state the UI must show: desired on
  // success, otherwise whatever query() says is really in effect.
  static bool TryApplyAutoStart(bool desired,
                                const std::function<bool(bool)>& apply,
                                const std::function<bool()>& query,
                                bool* resulting_state);

  static bool IsAutoStartConfigured();
  static bool SetAutoStart(bool enable);
  static bool IsAutoStartConfigured(const wchar_t* subkey,
                                    const wchar_t* value_name);
  static bool SetAutoStart(bool enable, const wchar_t* subkey,
                           const wchar_t* value_name);

  static std::wstring GetSettingsJsonPath();
  static std::wstring GetMonitorRulesJsonPath();

  // Absolute path of the running executable. Retries with larger buffers when
  // the path is truncated; nullopt when it cannot be determined.
  static std::optional<std::wstring> GetExecutablePath();
  // Resolves a configuration file next to the executable, then under AppData.
  // Returns an empty string when neither location is known, so that callers
  // neither read from nor write to the working directory.
  static std::wstring ResolveConfigPath(
      const std::optional<std::wstring>& executable_path,
      const std::optional<std::wstring>& app_data_directory,
      const wchar_t* file_name, const wchar_t* legacy_file_name);

 private:
  bool settings_load_failed_ = false;
  bool monitor_rules_load_failed_ = false;
  static std::optional<std::wstring> GetAppDataDirectory();
};

}  // namespace lite_proc_manager

#endif  // LITE_PROC_MANAGER_APP_SETTINGS_H_
