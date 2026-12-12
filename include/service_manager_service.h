// Copyright 2026 LiteProcManager Authors. All rights reserved.

#ifndef LITE_PROC_MANAGER_SERVICE_MANAGER_SERVICE_H_
#define LITE_PROC_MANAGER_SERVICE_MANAGER_SERVICE_H_

#include <windows.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "service_item.h"

namespace lite_proc_manager {

enum class ServiceControlAction { kStart, kStop, kRestart };

struct ServiceControlRequest {
  ServiceControlAction action;
  std::wstring service_name;
};

struct ServiceControlResult {
  ServiceControlRequest request;
  bool succeeded{false};
  std::wstring error;
};

template <typename ServiceManager>
ServiceControlResult ExecuteServiceControl(ServiceManager& manager,
                                           ServiceControlRequest request) {
  ServiceControlResult result{std::move(request), false, {}};
  const auto& name = result.request.service_name;
  switch (result.request.action) {
    case ServiceControlAction::kStart:
      result.succeeded = manager.StartServiceByName(name, &result.error);
      break;
    case ServiceControlAction::kStop:
      result.succeeded = manager.StopServiceByName(name, &result.error);
      break;
    case ServiceControlAction::kRestart:
      result.succeeded = manager.RestartServiceByName(name, &result.error);
      break;
  }
  return result;
}

class ServiceManagerService {
 public:
  ServiceManagerService() = default;
  ~ServiceManagerService() = default;

  using Snapshot = std::vector<std::shared_ptr<ServiceItem>>;

  // An absent result denotes failure or cancellation. A successful snapshot can be empty.
  std::optional<Snapshot> GetServicesSnapshot(
      const std::atomic_bool* cancellation = nullptr);

  // Control operations
  bool StartServiceByName(const std::wstring& service_name, std::wstring* error_msg = nullptr);
  bool StopServiceByName(const std::wstring& service_name, std::wstring* error_msg = nullptr);
  bool RestartServiceByName(const std::wstring& service_name, std::wstring* error_msg = nullptr);
  bool ChangeStartupType(const std::wstring& service_name, DWORD new_start_type, std::wstring* error_msg = nullptr);

  struct RestartCallbacks {
    std::function<DWORD()> stop_service;
    std::function<DWORD(DWORD* current_state)> query_state;
    std::function<DWORD()> start_service;
    std::function<void(DWORD milliseconds)> sleep;
    int max_wait_iterations{50};
    DWORD poll_interval_ms{100};
  };

  static bool ExecuteServiceRestart(const RestartCallbacks& callbacks,
                                    std::wstring* error_msg = nullptr);

 private:
  struct CachedServiceConfig {
    std::optional<DWORD> start_type;
    std::wstring account_name;
    std::wstring description;
    std::chrono::steady_clock::time_point refreshed_at;
  };

  std::mutex config_cache_mutex_;
  std::unordered_map<std::wstring, CachedServiceConfig> config_cache_;
  uint64_t config_cache_revision_{0};
};

}  // namespace lite_proc_manager

#endif  // LITE_PROC_MANAGER_SERVICE_MANAGER_SERVICE_H_
