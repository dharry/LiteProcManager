// Copyright 2026 LiteProcManager Authors. All rights reserved.

#ifndef LITE_PROC_MANAGER_MONITOR_SERVICE_H_
#define LITE_PROC_MANAGER_MONITOR_SERVICE_H_

#include <windows.h>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "monitor_rule.h"
#include "process_item.h"

namespace lite_proc_manager {

struct MonitorEvent {
  std::wstring rule_id;
  std::wstring rule_name;
  uint32_t process_id{0};
  std::wstring process_name;
  EventLevel level{EventLevel::kWarning};
  std::wstring reason;
  std::chrono::system_clock::time_point timestamp;
};

class MonitorService {
 public:
  // Individual notifications shown per CheckProcesses call. Further matches
  // are folded into one summary that carries the count and highest level.
  static constexpr size_t kMaxNotificationsPerCheck = 5;

  using NotificationSink = std::function<void(
      HWND hwnd, UINT id, EventLevel level, const std::wstring& title,
      const std::wstring& message)>;

  MonitorService();
  ~MonitorService() = default;

  void SetRules(const std::vector<MonitorRule>& rules);
  const std::vector<MonitorRule>& GetRules() const { return rules_; }

  std::vector<MonitorEvent> CheckProcesses(
      const std::vector<std::shared_ptr<ProcessItem>>& processes,
      HWND notify_hwnd = nullptr,
      UINT notify_id = 1);

  // Replaces the notification destination (the default shows balloon + toast).
  void SetNotificationSink(NotificationSink sink) { sink_ = std::move(sink); }

  const std::vector<MonitorEvent>& GetRecentEvents() const { return event_history_; }
  void ClearHistory() { event_history_.clear(); }
  size_t GetNotifiedCacheSize() const;

  static void ShowBalloonNotification(
      HWND hwnd, UINT uID, EventLevel level,
      const std::wstring& title, const std::wstring& message);

 private:
  using NotificationTime = std::chrono::steady_clock::time_point;

  struct ProcessCooldown {
    std::optional<uint64_t> creation_time;
    NotificationTime last_notified;
  };

  struct RuleCooldown {
    std::unordered_map<uint32_t, ProcessCooldown> processes;
    std::optional<NotificationTime> not_found;
  };

  std::vector<MonitorRule> rules_;
  NotificationSink sink_;
  std::vector<MonitorEvent> event_history_;
  std::unordered_map<std::wstring, RuleCooldown> cooldowns_;
};

}  // namespace lite_proc_manager

#endif  // LITE_PROC_MANAGER_MONITOR_SERVICE_H_
