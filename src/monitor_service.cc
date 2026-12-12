#include "monitor_service.h"

#include <shellapi.h>

#include <algorithm>
#include <iterator>

#include "language_manager.h"
#include "toast_window.h"

namespace lite_proc_manager {

namespace {
std::optional<uint64_t> GetCreationTime(const ProcessItem& process) {
  if (!process.start_time) return std::nullopt;
  const auto& time = *process.start_time;
  return (static_cast<uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}

bool HasSameConditions(const MonitorRule& before, const MonitorRule& after) {
  return before.logical_op == after.logical_op &&
         std::equal(before.conditions.begin(), before.conditions.end(),
                    after.conditions.begin(), after.conditions.end(),
                    [](const MonitorCondition& lhs, const MonitorCondition& rhs) {
                      return lhs.column_id == rhs.column_id && lhs.op == rhs.op &&
                             lhs.numeric_value == rhs.numeric_value &&
                             lhs.string_value == rhs.string_value;
                    });
}
}  // namespace

MonitorService::MonitorService() = default;

void MonitorService::SetRules(const std::vector<MonitorRule>& rules) {
  std::unordered_map<std::wstring, const MonitorRule*> active_rules;
  active_rules.reserve(rules.size());
  for (const auto& rule : rules) {
    if (rule.enabled) active_rules.emplace(rule.id, &rule);
  }

  for (const auto& before : rules_) {
    auto cooldown = cooldowns_.find(before.id);
    if (cooldown == cooldowns_.end()) continue;

    auto active = active_rules.find(before.id);
    if (active == active_rules.end()) {
      cooldowns_.erase(cooldown);
      continue;
    }
    const auto& after = *active->second;
    if (before.match_target != after.match_target ||
        before.match_type != after.match_type ||
        before.target_pattern != after.target_pattern ||
        before.level != after.level) {
      cooldowns_.erase(cooldown);
      continue;
    }
    if (!HasSameConditions(before, after)) {
      cooldown->second.processes.clear();
    }
    if (before.notify_if_not_found != after.notify_if_not_found) {
      cooldown->second.not_found.reset();
    }
  }
  // Keep timestamps for name and cooldown-length edits. The next check
  // compares elapsed time with the new duration.
  rules_ = rules;
}

size_t MonitorService::GetNotifiedCacheSize() const {
  size_t size = 0;
  for (const auto& entry : cooldowns_) {
    size += entry.second.processes.size();
    if (entry.second.not_found) ++size;
  }
  return size;
}

std::vector<MonitorEvent> MonitorService::CheckProcesses(
    const std::vector<std::shared_ptr<ProcessItem>>& processes,
    HWND notify_hwnd,
    UINT notify_id) {
  std::vector<MonitorEvent> triggered_events;
  CheckProcessesImpl(processes, notify_hwnd, notify_id, &triggered_events);
  return triggered_events;
}

void MonitorService::UpdateMonitoring(
    const std::vector<std::shared_ptr<ProcessItem>>& processes,
    HWND notify_hwnd, UINT notify_id) {
  CheckProcessesImpl(processes, notify_hwnd, notify_id, nullptr);
}

std::vector<MonitorEvent> MonitorService::GetRecentEvents() const {
  std::vector<MonitorEvent> events;
  events.reserve(event_history_.size());
  std::rotate_copy(event_history_.begin(),
                   event_history_.begin() + oldest_event_index_,
                   event_history_.end(), std::back_inserter(events));
  return events;
}

void MonitorService::ClearHistory() {
  event_history_.clear();
  oldest_event_index_ = 0;
}

const MonitorEvent& MonitorService::AddToHistory(MonitorEvent event) {
  if (event_history_.size() < kMaxHistorySize) {
    event_history_.push_back(std::move(event));
    return event_history_.back();
  }
  auto& slot = event_history_[oldest_event_index_];
  slot = std::move(event);
  oldest_event_index_ = (oldest_event_index_ + 1) % kMaxHistorySize;
  return slot;
}

void MonitorService::CheckProcessesImpl(
    const std::vector<std::shared_ptr<ProcessItem>>& processes,
    HWND notify_hwnd, UINT notify_id,
    std::vector<MonitorEvent>* triggered_events) {
  auto now = std::chrono::steady_clock::now();

  size_t shown_notifications = 0;
  size_t suppressed_notifications = 0;
  EventLevel suppressed_level = EventLevel::kWarning;
  const auto notify = [&](EventLevel level, const std::wstring& title,
                          const std::wstring& message) {
    if (sink_) {
      sink_(notify_hwnd, notify_id, level, title, message);
    } else {
      ShowBalloonNotification(notify_hwnd, notify_id, level, title, message);
    }
  };

  const auto record = [&](MonitorEvent event, bool process_found) {
    if (triggered_events) triggered_events->push_back(event);
    const auto& recent = AddToHistory(std::move(event));
    if (notify_hwnd) {
      if (shown_notifications < kMaxNotificationsPerCheck) {
        ++shown_notifications;
        const std::wstring level_text = LanguageManager::GetString(
            recent.level == EventLevel::kCritical ? StringId::kLevelCritical
                                                 : StringId::kLevelWarning);
        std::wstring title = L"[" + level_text + L"] " + recent.rule_name +
                             L": " + recent.process_name;
        if (process_found) {
          title += L" (PID: " + std::to_wstring(recent.process_id) + L")";
        }
        const std::wstring message = recent.reason;
        notify(recent.level, title, message);
      } else {
        ++suppressed_notifications;
        if (recent.level == EventLevel::kCritical) {
          suppressed_level = EventLevel::kCritical;
        }
      }
    }
  };

  for (const auto& rule : rules_) {
    if (!rule.enabled) continue;

    auto& cooldown = cooldowns_[rule.id];
    const auto cooldown_duration = std::chrono::seconds(rule.cooldown_seconds);
    bool matched_any_process = false;

    for (const auto& proc : processes) {
      if (!proc || !rule.MatchesProcess(*proc)) continue;
      matched_any_process = true;

      const auto creation_time = GetCreationTime(*proc);
      const auto last = cooldown.processes.find(proc->process_id);
      if (last != cooldown.processes.end() &&
          last->second.creation_time == creation_time &&
          now - last->second.last_notified < cooldown_duration) {
        continue;
      }

      std::wstring reasons;
      if (!rule.Evaluate(*proc, &reasons)) continue;

      cooldown.processes[proc->process_id] = {creation_time, now};
      MonitorEvent event;
      event.rule_id = rule.id;
      event.rule_name = rule.name.empty()
                            ? LanguageManager::GetString(StringId::kDlgMonitorTitle)
                            : rule.name;
      event.process_id = proc->process_id;
      event.process_name = proc->name;
      event.level = rule.level;
      event.reason = std::move(reasons);
      event.timestamp = std::chrono::system_clock::now();
      record(std::move(event), true);
    }

    // Process Not Found notification (Deadman / heartbeat check)
    if (rule.notify_if_not_found && !matched_any_process &&
        !rule.target_pattern.empty()) {
      if (!cooldown.not_found || now - *cooldown.not_found >= cooldown_duration) {
        cooldown.not_found = now;

        MonitorEvent event;
        event.rule_id = rule.id;
        event.rule_name = rule.name.empty()
                              ? LanguageManager::GetString(StringId::kDlgMonitorTitle)
                              : rule.name;
        event.process_name = rule.target_pattern;
        event.level = rule.level;
        event.reason = LanguageManager::GetString(StringId::kMsgProcessNotFound);
        event.timestamp = std::chrono::system_clock::now();
        record(std::move(event), false);
      }
    }
  }

  if (suppressed_notifications > 0) {
    const std::wstring level_text =
        (suppressed_level == EventLevel::kCritical)
            ? LanguageManager::GetString(StringId::kLevelCritical)
            : LanguageManager::GetString(StringId::kLevelWarning);
    const std::wstring monitor_title = LanguageManager::GetString(StringId::kDlgMonitorTitle);
    const std::wstring count = std::to_wstring(suppressed_notifications);
    notify(suppressed_level, L"[" + level_text + L"] " + monitor_title +
                                 L" (+" + count + L")",
           monitor_title + L": +" + count);
  }

  // Prune cooldowns for processes no longer present in the snapshot.
  if (cooldowns_.empty()) return;
  std::unordered_map<uint32_t, std::optional<uint64_t>> live_processes;
  live_processes.reserve(processes.size());
  for (const auto& proc : processes) {
    if (proc) {
      live_processes.emplace(proc->process_id, GetCreationTime(*proc));
    }
  }

  for (auto& rule_cooldown : cooldowns_) {
    auto& process_cooldowns = rule_cooldown.second.processes;
    for (auto it = process_cooldowns.begin(); it != process_cooldowns.end();) {
      const auto live = live_processes.find(it->first);
      if (live == live_processes.end() || live->second != it->second.creation_time) {
        it = process_cooldowns.erase(it);
      } else {
        ++it;
      }
    }
  }
}

void MonitorService::ShowBalloonNotification(
    HWND hwnd, UINT uID, EventLevel level,
    const std::wstring& title, const std::wstring& message) {
  // 1. Try OS Native Shell_NotifyIconW Balloon/Toast
  if (hwnd) {
    NOTIFYICONDATAW nid = {0};
    nid.cbSize = sizeof(NOTIFYICONDATAW);
    nid.hWnd = hwnd;
    nid.uID = uID;
    nid.uFlags = NIF_INFO | NIF_SHOWTIP;

    wcsncpy_s(nid.szInfoTitle, title.c_str(), _TRUNCATE);
    wcsncpy_s(nid.szInfo, message.c_str(), _TRUNCATE);

    DWORD info_flags = (level == EventLevel::kCritical) ? NIIF_ERROR : NIIF_WARNING;
    info_flags |= NIIF_LARGE_ICON;
    nid.dwInfoFlags = info_flags;

    Shell_NotifyIconW(NIM_MODIFY, &nid);
  }

  // 2. Always show 100% visible Modern Custom Alert Balloon Popup in bottom-right corner
  ToastWindow::ShowToast(level, title, message, hwnd);
}

}  // namespace lite_proc_manager
