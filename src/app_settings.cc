// Copyright 2026 LiteProcManager Authors. All rights reserved.

#include "app_settings.h"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <atomic>
#include <fstream>
#include <limits>
#include <unordered_set>

#include "json_helper.h"

namespace lite_proc_manager {

namespace {
constexpr std::streamoff kMaximumJsonFileBytes = 4 * 1024 * 1024;
constexpr int kMinFontSizePt = 6;
constexpr int kMaxFontSizePt = 72;
constexpr int kMinRefreshIntervalSeconds = 0;
constexpr int kMaxRefreshIntervalSeconds = 300;
constexpr int kMinWindowWidth = 400;
constexpr int kMaxWindowWidth = 8192;
constexpr int kMinWindowHeight = 300;
constexpr int kMaxWindowHeight = 8192;
constexpr int kMinColumnWidth = 30;
constexpr int kMaxColumnWidth = 2000;
constexpr int kMinCooldownSeconds = 1;
constexpr int kMaxCooldownSeconds = 3600;
std::atomic_uint32_t g_temporary_file_sequence{0};

bool IsValidProcessColumnId(int id, const std::vector<ProcessColumnInfo>& default_cols) {
  return std::any_of(default_cols.begin(), default_cols.end(),
                     [id](const ProcessColumnInfo& c) { return static_cast<int>(c.id) == id; });
}

// An empty value represents a missing file. nullopt represents a read error.
std::optional<std::wstring> ReadUtf8File(const std::wstring& path) {
  std::ifstream file(path, std::ios::binary);
  if (!file.is_open()) {
    if (path.empty()) return std::wstring{};
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
      const DWORD error = GetLastError();
      if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) {
        return std::wstring{};
      }
    }
    return std::nullopt;
  }

  file.seekg(0, std::ios::end);
  std::streamoff file_size = file.tellg();
  if (file_size <= 0 || file_size > kMaximumJsonFileBytes) {
    return std::nullopt;
  }
  file.seekg(0, std::ios::beg);

  std::string utf8_content(static_cast<size_t>(file_size), '\0');
  if (!file.read(utf8_content.data(), file_size)) {
    return std::nullopt;
  }

  // Strip UTF-8 BOM if present
  if (utf8_content.size() >= 3 &&
      static_cast<unsigned char>(utf8_content[0]) == 0xEF &&
      static_cast<unsigned char>(utf8_content[1]) == 0xBB &&
      static_cast<unsigned char>(utf8_content[2]) == 0xBF) {
    utf8_content = utf8_content.substr(3);
  }

  if (utf8_content.size() > static_cast<size_t>(std::numeric_limits<int>::max())) {
    return std::nullopt;
  }

  int wlen = MultiByteToWideChar(
      CP_UTF8, MB_ERR_INVALID_CHARS, utf8_content.data(),
      static_cast<int>(utf8_content.size()), nullptr, 0);
  if (wlen <= 0) return std::nullopt;

  std::wstring wide_content(wlen, L'\0');
  if (MultiByteToWideChar(
          CP_UTF8, MB_ERR_INVALID_CHARS, utf8_content.data(),
          static_cast<int>(utf8_content.size()), wide_content.data(), wlen) != wlen) {
    return std::nullopt;
  }
  return wide_content;
}

bool WriteUtf8File(const std::wstring& path, const std::wstring& wide_content) {
  if (path.empty()) return false;
  if (wide_content.size() > static_cast<size_t>(std::numeric_limits<int>::max())) {
    return false;
  }

  int ulen = WideCharToMultiByte(
      CP_UTF8, WC_ERR_INVALID_CHARS, wide_content.data(),
      static_cast<int>(wide_content.size()), nullptr, 0, nullptr, nullptr);
  if (ulen <= 0 || ulen > kMaximumJsonFileBytes) return false;

  std::string utf8_content(ulen, '\0');
  if (WideCharToMultiByte(
          CP_UTF8, WC_ERR_INVALID_CHARS, wide_content.data(),
          static_cast<int>(wide_content.size()), utf8_content.data(), ulen,
          nullptr, nullptr) != ulen) {
    return false;
  }

  std::wstring temporary_path;
  HANDLE temporary_file = INVALID_HANDLE_VALUE;
  for (int attempt = 0; attempt < 16; ++attempt) {
    uint32_t sequence = g_temporary_file_sequence.fetch_add(1, std::memory_order_relaxed);
    temporary_path = path + L".tmp." + std::to_wstring(GetCurrentProcessId()) +
                     L"." + std::to_wstring(sequence);
    temporary_file = CreateFileW(
        temporary_path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (temporary_file != INVALID_HANDLE_VALUE) {
      break;
    }
    DWORD create_error = GetLastError();
    if (create_error != ERROR_FILE_EXISTS &&
        create_error != ERROR_ALREADY_EXISTS) {
      return false;
    }
  }
  if (temporary_file == INVALID_HANDLE_VALUE) {
    return false;
  }

  bool write_succeeded = true;
  size_t written_total = 0;
  while (written_total < utf8_content.size()) {
    size_t remaining = utf8_content.size() - written_total;
    DWORD write_size = static_cast<DWORD>(std::min<size_t>(
        remaining, std::numeric_limits<DWORD>::max()));
    DWORD bytes_written = 0;
    if (!WriteFile(temporary_file, utf8_content.data() + written_total,
                   write_size, &bytes_written, nullptr) ||
        bytes_written == 0) {
      write_succeeded = false;
      break;
    }
    written_total += bytes_written;
  }

  if (write_succeeded && !FlushFileBuffers(temporary_file)) {
    write_succeeded = false;
  }
  if (!CloseHandle(temporary_file)) {
    write_succeeded = false;
  }

  if (!write_succeeded) {
    DeleteFileW(temporary_path.c_str());
    return false;
  }

  if (ReplaceFileW(path.c_str(), temporary_path.c_str(), nullptr, 0,
                   nullptr, nullptr)) {
    return true;
  }

  DWORD replace_error = GetLastError();
  if ((replace_error == ERROR_FILE_NOT_FOUND ||
       replace_error == ERROR_PATH_NOT_FOUND) &&
      MoveFileExW(temporary_path.c_str(), path.c_str(),
                  MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    return true;
  }

  DeleteFileW(temporary_path.c_str());
  return false;
}
}  // namespace

AppSettings::AppSettings() : columns(ProcessColumnInfo::GetDefaultColumns()) {}

std::optional<MonitorCondition> SavedProcessFilter::ParseCondition() const {
  MonitorCondition condition{column, op, 0.0, value};
  if (value.empty() || !MonitorRule::IsNumericColumn(column)) return condition;
  if (op == ComparisonOperator::kContains) return std::nullopt;

  // Display filters have historically taken working-set differences in bytes.
  const auto threshold = MonitorRule::ParseNumericThreshold(
      value, column, column != ProcessColumnId::kWorkingSetDelta);
  if (!threshold) return std::nullopt;
  condition.numeric_value = *threshold;
  return condition;
}

std::optional<ProcessSnapshotOptions> AppSettings::GetProcessSnapshotOptions(
    bool process_list_visible) const {
  auto options = ProcessSnapshotOptions::None();
  bool needs_snapshot = process_list_visible;
  if (process_list_visible) {
    for (const auto& column : columns) {
      if (column.visible) options.IncludeColumn(column.id);
    }
    if (display_filter_enabled) {
      options.IncludeColumn(display_filter_condition.column_id);
    }
  }
  for (const auto& rule : monitor_rules) {
    if (!rule.enabled) continue;
    needs_snapshot = true;
    for (const auto& condition : rule.conditions) {
      options.IncludeColumn(condition.column_id);
    }
  }
  if (!needs_snapshot) return std::nullopt;
  return options;
}

std::optional<std::wstring> AppSettings::GetExecutablePath() {
  std::wstring path(MAX_PATH, L'\0');
  for (int attempt = 0; attempt < 8; ++attempt) {
    const DWORD length = GetModuleFileNameW(
        nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (length == 0) return std::nullopt;
    if (length < path.size()) {
      path.resize(length);
      return path;
    }
    if (path.size() > std::numeric_limits<DWORD>::max() / 2) break;
    path.assign(path.size() * 2, L'\0');
  }
  return std::nullopt;
}

std::optional<std::wstring> AppSettings::GetAppDataDirectory() {
  wchar_t app_data[MAX_PATH];
  if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, app_data))) {
    std::wstring dir = std::wstring(app_data) + L"\\LiteProcManager";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
  }
  return std::nullopt;
}

std::wstring AppSettings::ResolveConfigPath(
    const std::optional<std::wstring>& executable_path,
    const std::optional<std::wstring>& app_data_directory,
    const wchar_t* file_name, const wchar_t* legacy_file_name) {
  const auto exists = [](const std::wstring& path) {
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
  };
  if (executable_path) {
    const size_t slash = executable_path->find_last_of(L'\\');
    if (slash != std::wstring::npos && slash > 0) {
      const std::wstring directory = executable_path->substr(0, slash);
      const std::wstring local_path = directory + L"\\" + file_name;
      if (exists(local_path)) return local_path;
      const std::wstring legacy_local = directory + L"\\" + legacy_file_name;
      if (exists(legacy_local)) return legacy_local;
    }
  }

  // Never fall back to the working directory: an unresolved location means
  // that the settings can be neither trusted nor written.
  if (!app_data_directory || app_data_directory->empty()) return std::wstring{};
  const std::wstring appdata_path = *app_data_directory + L"\\" + file_name;
  if (exists(appdata_path)) return appdata_path;
  const std::wstring legacy_appdata = *app_data_directory + L"\\" + legacy_file_name;
  if (exists(legacy_appdata)) return legacy_appdata;
  return appdata_path;
}

std::wstring AppSettings::GetSettingsJsonPath() {
  return ResolveConfigPath(GetExecutablePath(), GetAppDataDirectory(),
                           L"LPMSettings.json", L"PMSettings.json");
}

std::wstring AppSettings::GetMonitorRulesJsonPath() {
  return ResolveConfigPath(GetExecutablePath(), GetAppDataDirectory(),
                           L"LPMMonitorRules.json", L"PMMonitorRules.json");
}

AppSettings AppSettings::Load() {
  return LoadFrom(GetSettingsJsonPath(), GetMonitorRulesJsonPath());
}

AppSettings AppSettings::LoadFrom(const std::wstring& settings_path, const std::wstring& rules_path) {
  AppSettings settings;

  // 1. Load LPMSettings.json (General and Columns)
  const auto settings_json_str = ReadUtf8File(settings_path);
  settings.settings_load_failed_ = !settings_json_str;

  if (settings_json_str && !settings_json_str->empty()) {
    JsonValue root = JsonValue::Parse(*settings_json_str);
    settings.settings_load_failed_ = !root.is_object();
    if (root.is_object()) {
      // General
      if (root.has_key(L"General")) {
        const auto& gen = root[L"General"];
        std::wstring lang_str = gen[L"Language"].as_string(L"Auto");
        if (lang_str == L"Japanese") settings.language = AppLanguage::kJapanese;
        else if (lang_str == L"English") settings.language = AppLanguage::kEnglish;
        else settings.language = AppLanguage::kAuto;

        std::wstring theme_str = gen[L"Theme"].as_string(L"Light");
        settings.theme = (theme_str == L"Dark") ? AppTheme::kDark : AppTheme::kLight;

        // List Font (Mono font preferred for table alignment)
        if (gen.has_key(L"ListFontName")) {
          settings.list_font_name = gen[L"ListFontName"].as_string(L"Segoe UI");
        } else if (gen.has_key(L"FontName")) {
          settings.list_font_name = gen[L"FontName"].as_string(L"Segoe UI");
        } else {
          settings.list_font_name = L"Segoe UI";
        }

        if (gen.has_key(L"ListFontSize")) {
          settings.list_font_size = gen[L"ListFontSize"].as_int(9);
        } else if (gen.has_key(L"FontSize")) {
          settings.list_font_size = gen[L"FontSize"].as_int(9);
        } else {
          settings.list_font_size = 9;
        }

        // UI Font
        if (gen.has_key(L"UIFontName")) {
          settings.ui_font_name = gen[L"UIFontName"].as_string(L"Yu Gothic UI");
        } else if (gen.has_key(L"FontName")) {
          settings.ui_font_name = gen[L"FontName"].as_string(L"Yu Gothic UI");
        } else {
          settings.ui_font_name = L"Yu Gothic UI";
        }

        if (gen.has_key(L"UIFontSize")) {
          settings.ui_font_size = gen[L"UIFontSize"].as_int(9);
        } else if (gen.has_key(L"FontSize")) {
          settings.ui_font_size = gen[L"FontSize"].as_int(9);
        } else {
          settings.ui_font_size = 9;
        }

        settings.list_font_size = std::clamp(settings.list_font_size, kMinFontSizePt, kMaxFontSizePt);
        settings.ui_font_size = std::clamp(settings.ui_font_size, kMinFontSizePt, kMaxFontSizePt);

        std::wstring mode_str = gen[L"DisplayMode"].as_string(L"FlatList");
        settings.display_mode = (mode_str == L"ProcessTree") ? ViewDisplayMode::kProcessTree : ViewDisplayMode::kFlatList;

        settings.refresh_interval_seconds = std::clamp(
            gen[L"RefreshIntervalSeconds"].as_int(2),
            kMinRefreshIntervalSeconds, kMaxRefreshIntervalSeconds);
        settings.always_on_top = gen[L"AlwaysOnTop"].as_bool(false);
        settings.minimize_to_tray = gen[L"MinimizeToTray"].as_bool(true);
        settings.auto_start = IsAutoStartConfigured();
        settings.window_width = std::clamp(
            gen[L"WindowWidth"].as_int(1150), kMinWindowWidth, kMaxWindowWidth);
        settings.window_height = std::clamp(
            gen[L"WindowHeight"].as_int(700), kMinWindowHeight, kMaxWindowHeight);
        settings.is_maximized = gen[L"IsMaximized"].as_bool(false);
      }

      // Columns
      const auto default_cols = ProcessColumnInfo::GetDefaultColumns();
      if (root.has_key(L"Columns") && root[L"Columns"].is_array()) {
        const auto& cols_arr = root[L"Columns"].as_array();
        std::vector<ProcessColumnInfo> loaded_cols;
        std::unordered_set<int> seen_ids;

        for (const auto& col_val : cols_arr) {
          int id = col_val[L"Id"].as_int(-1);
          if (id < 0 || !seen_ids.insert(id).second) continue;

          auto it = std::find_if(default_cols.begin(), default_cols.end(),
                                 [id](const ProcessColumnInfo& c) { return static_cast<int>(c.id) == id; });
          if (it != default_cols.end()) {
            ProcessColumnInfo info = *it;
            info.visible = col_val[L"Visible"].as_bool(info.visible);
            info.default_width = std::clamp(
                col_val[L"Width"].as_int(info.default_width),
                kMinColumnWidth, kMaxColumnWidth);
            info.order = col_val[L"Order"].as_int(info.order);
            loaded_cols.push_back(info);
          }
        }

        // Add any missing columns from defaults
        for (const auto& def_col : default_cols) {
          auto it = std::find_if(loaded_cols.begin(), loaded_cols.end(),
                                 [&def_col](const ProcessColumnInfo& c) { return c.id == def_col.id; });
          if (it == loaded_cols.end()) {
            loaded_cols.push_back(def_col);
          }
        }

        std::sort(loaded_cols.begin(), loaded_cols.end(),
                  [](const ProcessColumnInfo& a, const ProcessColumnInfo& b) { return a.order < b.order; });

        bool any_visible = std::any_of(
            loaded_cols.begin(), loaded_cols.end(),
            [](const ProcessColumnInfo& c) { return c.visible; });
        if (!any_visible && !loaded_cols.empty()) {
          auto name_it = std::find_if(
              loaded_cols.begin(), loaded_cols.end(),
              [](const ProcessColumnInfo& c) { return c.id == ProcessColumnId::kName; });
          if (name_it != loaded_cols.end()) {
            name_it->visible = true;
          } else {
            loaded_cols[0].visible = true;
          }
        }

        settings.columns = loaded_cols;
      }

      // DisplayFilter
      if (root.has_key(L"DisplayFilter")) {
        const auto& df = root[L"DisplayFilter"];
        settings.display_filter_enabled = df[L"Enabled"].as_bool(false);
        int filter_col_id = df[L"ColumnId"].as_int(static_cast<int>(ProcessColumnId::kCpu));
        settings.display_filter_condition.column_id =
            IsValidProcessColumnId(filter_col_id, default_cols)
                ? static_cast<ProcessColumnId>(filter_col_id)
                : ProcessColumnId::kCpu;

        std::wstring op_str = df[L"Operator"].as_string(L">");
        if (op_str == L">") settings.display_filter_condition.op = ComparisonOperator::kGreaterThan;
        else if (op_str == L">=") settings.display_filter_condition.op = ComparisonOperator::kGreaterThanOrEqual;
        else if (op_str == L"<") settings.display_filter_condition.op = ComparisonOperator::kLessThan;
        else if (op_str == L"<=") settings.display_filter_condition.op = ComparisonOperator::kLessThanOrEqual;
        else if (op_str == L"==") settings.display_filter_condition.op = ComparisonOperator::kEqual;
        else if (op_str == L"!=") settings.display_filter_condition.op = ComparisonOperator::kNotEqual;
        else if (op_str == L"Contains" || op_str == L"含む") settings.display_filter_condition.op = ComparisonOperator::kContains;

        settings.display_filter_condition.numeric_value = df[L"NumericValue"].as_double(0.0);
        settings.display_filter_condition.string_value = df[L"StringValue"].as_string(L"");
        auto& condition = settings.display_filter_condition;
        if (settings.display_filter_enabled && MonitorRule::IsNumericColumn(condition.column_id)) {
          SavedProcessFilter filter;
          filter.column = condition.column_id;
          filter.op = condition.op;
          filter.value = condition.string_value;
          if (filter.op == ComparisonOperator::kContains) {
            settings.display_filter_enabled = false;
          } else if (!filter.value.empty()) {
            const auto parsed = filter.ParseCondition();
            settings.display_filter_enabled = parsed.has_value();
            if (parsed) condition = *parsed;
          } else if (!df[L"NumericValue"].is_number()) {
            settings.display_filter_enabled = false;
          }
        }
      }

      if (root[L"SavedFilters"].is_array()) {
        std::unordered_set<std::wstring> preset_names;
        for (const auto& entry : root[L"SavedFilters"].as_array()) {
          SavedProcessFilter filter;
          filter.name = entry[L"Name"].as_string();
          int column = entry[L"Column"].as_int(-1);
          int op = entry[L"Operator"].as_int(-1);
          if (filter.name.empty() || !IsValidProcessColumnId(column, default_cols) ||
              op < 0 || op > static_cast<int>(ComparisonOperator::kContains) ||
              !preset_names.insert(filter.name).second) continue;
          filter.query = entry[L"Query"].as_string();
          filter.column = static_cast<ProcessColumnId>(column);
          filter.op = static_cast<ComparisonOperator>(op);
          filter.value = entry[L"Value"].as_string();
          int sort = entry[L"SortColumn"].as_int(-1);
          if (IsValidProcessColumnId(sort, default_cols)) {
            filter.sort_column = static_cast<ProcessColumnId>(sort);
          }
          filter.ascending = entry[L"Ascending"].as_bool(true);
          settings.saved_filters.push_back(std::move(filter));
        }
      }

      // ExcludedProcesses
      if (root.has_key(L"ExcludedProcesses") && root[L"ExcludedProcesses"].is_array()) {
        std::vector<std::wstring> loaded_excl;
        for (const auto& item : root[L"ExcludedProcesses"].as_array()) {
          if (item.is_string() && !item.as_string().empty()) {
            loaded_excl.push_back(item.as_string());
          }
        }
        settings.excluded_processes = loaded_excl;
      }
    }
  }

  // 2. Load LPMMonitorRules.json (MonitorRules)
  const auto rules_json_str = ReadUtf8File(rules_path);
  settings.monitor_rules_load_failed_ = !rules_json_str;

  if (rules_json_str && !rules_json_str->empty()) {
    JsonValue rules_root = JsonValue::Parse(*rules_json_str);
    settings.monitor_rules_load_failed_ =
        !rules_root.is_object() || !rules_root[L"MonitorRules"].is_array();
    if (!settings.monitor_rules_load_failed_) {
      const auto& rules_arr = rules_root[L"MonitorRules"].as_array();
      std::unordered_set<std::wstring> used_rule_ids;
      for (const auto& r_val : rules_arr) {
        MonitorRule rule;
        rule.id = r_val[L"Id"].as_string(rule.id);
        // Cooldown state is keyed by rule ID, so IDs must be non-empty and
        // unique. Keep the first occurrence and give later ones a new ID.
        while (rule.id.empty() || !used_rule_ids.insert(rule.id).second) {
          rule.id = MonitorRule::GenerateId();
        }
        rule.name = r_val[L"Name"].as_string(L"");
        rule.enabled = r_val[L"Enabled"].as_bool(true);

        std::wstring target_str = r_val[L"MatchTarget"].as_string(L"ProcessName");
        rule.match_target = (target_str == L"Pid") ? ProcessMatchTarget::kPid : ProcessMatchTarget::kProcessName;

        std::wstring match_str = r_val[L"MatchType"].as_string(L"Contains");
        if (match_str == L"Exact") rule.match_type = ProcessMatchType::kExact;
        else if (match_str == L"StartsWith") rule.match_type = ProcessMatchType::kStartsWith;
        else if (match_str == L"EndsWith") rule.match_type = ProcessMatchType::kEndsWith;
        else rule.match_type = ProcessMatchType::kContains;

        rule.target_pattern = r_val[L"Pattern"].as_string(L"");

        std::wstring level_str = r_val[L"Level"].as_string(L"Warning");
        rule.level = (level_str == L"Critical") ? EventLevel::kCritical : EventLevel::kWarning;

        std::wstring logic_str = r_val[L"Logic"].as_string(L"And");
        rule.logical_op = (logic_str == L"Or") ? LogicalOperator::kOr : LogicalOperator::kAnd;

        rule.cooldown_seconds = std::clamp(
            r_val[L"CooldownSeconds"].as_int(30),
            kMinCooldownSeconds, kMaxCooldownSeconds);
        rule.notify_if_not_found = r_val[L"NotifyIfNotFound"].as_bool(false);

        if (r_val.has_key(L"Conditions") && r_val[L"Conditions"].is_array()) {
          const auto default_cols = ProcessColumnInfo::GetDefaultColumns();
          const auto& conds_arr = r_val[L"Conditions"].as_array();
          for (const auto& c_val : conds_arr) {
            MonitorCondition cond;
            int cond_col_id = c_val[L"ColumnId"].as_int(static_cast<int>(ProcessColumnId::kCpu));
            cond.column_id = IsValidProcessColumnId(cond_col_id, default_cols)
                                 ? static_cast<ProcessColumnId>(cond_col_id)
                                 : ProcessColumnId::kCpu;

            std::wstring op_str = c_val[L"Operator"].as_string(L">=");
            if (op_str == L">") cond.op = ComparisonOperator::kGreaterThan;
            else if (op_str == L">=") cond.op = ComparisonOperator::kGreaterThanOrEqual;
            else if (op_str == L"<") cond.op = ComparisonOperator::kLessThan;
            else if (op_str == L"<=") cond.op = ComparisonOperator::kLessThanOrEqual;
            else if (op_str == L"==") cond.op = ComparisonOperator::kEqual;
            else if (op_str == L"!=") cond.op = ComparisonOperator::kNotEqual;
            else if (op_str == L"Contains" || op_str == L"含む") cond.op = ComparisonOperator::kContains;

            cond.numeric_value = c_val[L"NumericValue"].as_double(80.0);
            cond.string_value = c_val[L"StringValue"].as_string(L"");

            rule.conditions.push_back(cond);
          }
        }

        settings.monitor_rules.push_back(rule);
      }
    }
  }

  return settings;
}

bool AppSettings::SaveSettings(std::optional<AppTheme> theme_override) const {
  return SaveSettingsTo(GetSettingsJsonPath(), theme_override);
}

bool AppSettings::SaveSettingsTo(const std::wstring& path,
                                 std::optional<AppTheme> theme_override) const {
  if (settings_load_failed_) return false;

  JsonObject root_obj;

  // General Object
  JsonObject gen_obj;
  std::wstring lang_str = L"Auto";
  if (language == AppLanguage::kJapanese) lang_str = L"Japanese";
  else if (language == AppLanguage::kEnglish) lang_str = L"English";
  gen_obj.push_back({L"Language", lang_str});
  const auto saved_theme = theme_override.value_or(theme);
  gen_obj.push_back({L"Theme", saved_theme == AppTheme::kLight ? L"Light" : L"Dark"});
  gen_obj.push_back({L"ListFontName", list_font_name});
  gen_obj.push_back({L"ListFontSize", list_font_size});
  gen_obj.push_back({L"UIFontName", ui_font_name});
  gen_obj.push_back({L"UIFontSize", ui_font_size});
  gen_obj.push_back({L"DisplayMode", (display_mode == ViewDisplayMode::kProcessTree) ? L"ProcessTree" : L"FlatList"});
  gen_obj.push_back({L"RefreshIntervalSeconds", refresh_interval_seconds});
  gen_obj.push_back({L"AlwaysOnTop", always_on_top});
  gen_obj.push_back({L"MinimizeToTray", minimize_to_tray});
  gen_obj.push_back({L"AutoStart", auto_start});
  gen_obj.push_back({L"WindowWidth", window_width});
  gen_obj.push_back({L"WindowHeight", window_height});
  gen_obj.push_back({L"IsMaximized", is_maximized});
  root_obj.push_back({L"General", JsonValue(gen_obj)});

  // Columns Array
  JsonArray cols_arr;
  for (size_t i = 0; i < columns.size(); ++i) {
    const auto& col = columns[i];
    JsonObject col_obj;
    col_obj.push_back({L"Id", static_cast<int>(col.id)});
    col_obj.push_back({L"Name", col.header_text});
    col_obj.push_back({L"Visible", col.visible});
    col_obj.push_back({L"Width", col.default_width});
    col_obj.push_back({L"Order", col.order});
    cols_arr.push_back(JsonValue(col_obj));
  }
  root_obj.push_back({L"Columns", JsonValue(cols_arr)});

  // DisplayFilter Object
  {
    std::wstring op_str = MonitorRule::OperatorToConfigString(display_filter_condition.op);
    JsonObject df_obj;
    df_obj.push_back({L"Enabled", display_filter_enabled});
    df_obj.push_back({L"ColumnId", static_cast<int>(display_filter_condition.column_id)});
    df_obj.push_back({L"Operator", op_str});
    df_obj.push_back({L"NumericValue", display_filter_condition.numeric_value});
    df_obj.push_back({L"StringValue", display_filter_condition.string_value});
    root_obj.push_back({L"DisplayFilter", JsonValue(df_obj)});
  }

  JsonArray presets;
  for (const auto& filter : saved_filters) {
    presets.emplace_back(JsonObject{
        {L"Name", filter.name}, {L"Query", filter.query},
        {L"Column", static_cast<int>(filter.column)}, {L"Operator", static_cast<int>(filter.op)},
        {L"Value", filter.value}, {L"Ascending", filter.ascending},
        {L"SortColumn", filter.sort_column ? static_cast<int>(*filter.sort_column) : -1}});
  }
  root_obj.push_back({L"SavedFilters", JsonValue(std::move(presets))});

  // ExcludedProcesses Array
  {
    JsonArray excl_arr;
    for (const auto& proc_name : excluded_processes) {
      if (!proc_name.empty()) {
        excl_arr.push_back(JsonValue(proc_name));
      }
    }
    root_obj.push_back({L"ExcludedProcesses", JsonValue(excl_arr)});
  }

  JsonValue root(root_obj);
  std::wstring json_str = root.Serialize(2);
  return WriteUtf8File(path, json_str);
}

bool AppSettings::SaveMonitorRules() const {
  return SaveMonitorRulesTo(GetMonitorRulesJsonPath());
}

bool AppSettings::SaveMonitorRulesTo(const std::wstring& path) const {
  if (monitor_rules_load_failed_) return false;

  JsonObject root_obj;
  JsonArray rules_arr;

  for (const auto& rule : monitor_rules) {
    JsonObject r_obj;
    r_obj.push_back({L"Id", rule.id});
    r_obj.push_back({L"Name", rule.name});
    r_obj.push_back({L"Enabled", rule.enabled});
    r_obj.push_back({L"MatchTarget", (rule.match_target == ProcessMatchTarget::kPid) ? L"Pid" : L"ProcessName"});

    std::wstring match_str = L"Contains";
    if (rule.match_type == ProcessMatchType::kExact) match_str = L"Exact";
    else if (rule.match_type == ProcessMatchType::kStartsWith) match_str = L"StartsWith";
    else if (rule.match_type == ProcessMatchType::kEndsWith) match_str = L"EndsWith";
    r_obj.push_back({L"MatchType", match_str});

    r_obj.push_back({L"Pattern", rule.target_pattern});
    r_obj.push_back({L"Level", (rule.level == EventLevel::kCritical) ? L"Critical" : L"Warning"});
    r_obj.push_back({L"Logic", (rule.logical_op == LogicalOperator::kOr) ? L"Or" : L"And"});
    r_obj.push_back({L"CooldownSeconds", rule.cooldown_seconds});
    r_obj.push_back({L"NotifyIfNotFound", rule.notify_if_not_found});

    JsonArray conds_arr;
    for (const auto& cond : rule.conditions) {
      JsonObject c_obj;
      c_obj.push_back({L"ColumnId", static_cast<int>(cond.column_id)});
      c_obj.push_back({L"Operator", MonitorRule::OperatorToConfigString(cond.op)});
      c_obj.push_back({L"NumericValue", cond.numeric_value});
      c_obj.push_back({L"StringValue", cond.string_value});
      conds_arr.push_back(JsonValue(c_obj));
    }
    r_obj.push_back({L"Conditions", JsonValue(conds_arr)});

    rules_arr.push_back(JsonValue(r_obj));
  }
  root_obj.push_back({L"MonitorRules", JsonValue(rules_arr)});

  JsonValue root(root_obj);
  std::wstring json_str = root.Serialize(2);
  return WriteUtf8File(path, json_str);
}

void AppSettings::Save() const {
  SaveSettings();
  SaveMonitorRules();
}

bool AppSettings::IsAutoStartConfigured() {
  return IsAutoStartConfigured(kAutoStartRegistrySubkey,
                               kAutoStartRegistryValueName);
}

bool AppSettings::SetAutoStart(bool enable) {
  return SetAutoStart(enable, kAutoStartRegistrySubkey,
                      kAutoStartRegistryValueName);
}

bool AppSettings::AutoStartCommandTargetsExecutable(
    const std::wstring& command, const std::wstring& executable_path) {
  if (command.empty() || executable_path.empty()) return false;
  std::wstring target;
  if (command[0] == L'"') {
    const size_t closing = command.find(L'"', 1);
    if (closing == std::wstring::npos) return false;
    target = command.substr(1, closing - 1);
  } else {
    target = command;
  }
  return CompareStringOrdinal(
             target.c_str(), static_cast<int>(target.size()),
             executable_path.c_str(), static_cast<int>(executable_path.size()),
             TRUE) == CSTR_EQUAL;
}

bool AppSettings::IsAutoStartConfigured(const wchar_t* subkey,
                                        const wchar_t* value_name) {
  if (!subkey || !value_name) return false;

  DWORD size = 0;
  if (RegGetValueW(HKEY_CURRENT_USER, subkey, value_name, RRF_RT_REG_SZ,
                   nullptr, nullptr, &size) != ERROR_SUCCESS ||
      size < sizeof(wchar_t) || size > 64 * 1024) {
    return false;
  }
  std::wstring command(size / sizeof(wchar_t), L'\0');
  if (RegGetValueW(HKEY_CURRENT_USER, subkey, value_name, RRF_RT_REG_SZ,
                   nullptr, command.data(), &size) != ERROR_SUCCESS) {
    return false;
  }
  command.resize(wcsnlen(command.c_str(), command.size()));

  // A value that points at a moved or replaced executable would not start
  // this copy at logon, so it is not reported as configured.
  const auto executable_path = GetExecutablePath();
  return executable_path &&
         AutoStartCommandTargetsExecutable(command, *executable_path);
}

bool AppSettings::TryApplyAutoStart(
    bool desired, const std::function<bool(bool)>& apply,
    const std::function<bool()>& query, bool* resulting_state) {
  const bool applied = apply(desired);
  *resulting_state = applied ? desired : query();
  return applied;
}

bool AppSettings::SetAutoStart(bool enable, const wchar_t* subkey,
                               const wchar_t* value_name) {
  if (!subkey || !value_name) return false;

  HKEY hkey = nullptr;
  LSTATUS open_status = ERROR_SUCCESS;
  if (enable) {
    open_status = RegCreateKeyExW(
        HKEY_CURRENT_USER, subkey, 0, nullptr, REG_OPTION_NON_VOLATILE,
        KEY_SET_VALUE, nullptr, &hkey, nullptr);
  } else {
    open_status = RegOpenKeyExW(
        HKEY_CURRENT_USER, subkey, 0, KEY_SET_VALUE, &hkey);
    if (open_status == ERROR_FILE_NOT_FOUND) {
      return true;
    }
  }
  if (open_status != ERROR_SUCCESS) {
    return false;
  }

  LSTATUS status = ERROR_SUCCESS;
  if (enable) {
    const auto exe_path = GetExecutablePath();
    if (exe_path) {
      std::wstring cmd = L"\"" + *exe_path + L"\"";
      status = RegSetValueExW(
          hkey, value_name, 0, REG_SZ,
          reinterpret_cast<const BYTE*>(cmd.c_str()),
          static_cast<DWORD>((cmd.length() + 1) * sizeof(wchar_t)));
    } else {
      status = ERROR_FILE_NOT_FOUND;
    }
  } else {
    status = RegDeleteValueW(hkey, value_name);
    if (status == ERROR_FILE_NOT_FOUND) {
      status = ERROR_SUCCESS;
    }
  }

  RegCloseKey(hkey);
  return (status == ERROR_SUCCESS);
}

}  // namespace lite_proc_manager
