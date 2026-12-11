// Copyright 2026 LiteProcManager Authors. All rights reserved.

#ifndef LITE_PROC_MANAGER_PERFORMANCE_DATA_SERVICE_H_
#define LITE_PROC_MANAGER_PERFORMANCE_DATA_SERVICE_H_

#include <array>
#include <chrono>
#include <optional>
#include <vector>

#include "cpu_performance_collector.h"
#include "memory_network_collector.h"
#include "performance_types.h"

namespace lite_proc_manager {

class PerformanceDataService {
 public:
  PerformanceDataService() = default;
  ~PerformanceDataService() = default;

  const PerformanceSnapshot& Sample();
  const PerformanceSnapshot& GetSnapshot() const { return snapshot_; }

  // Slots are one second apart, from 60 seconds ago through the newest sample.
  // A slot with no corresponding measurement contains NaN.
  static std::array<double, 61> BuildCpuGraphSeries(
      const RingBuffer<double, 60>& values,
      const RingBuffer<std::chrono::steady_clock::time_point, 60>& times);

  // Same layout, measured back from `newest` instead of the last sample, so
  // that series with different sampling gaps share one time axis.
  static std::array<double, 61> BuildGraphSeries(
      const RingBuffer<double, 60>& values,
      const RingBuffer<std::chrono::steady_clock::time_point, 60>& times,
      std::chrono::steady_clock::time_point newest);

  static void UpdateCoreHistories(
      const std::vector<double>& per_core_usage,
      std::vector<RingBuffer<double, 60>>* core_histories);

  static void UpdateNetworkSample(
      std::optional<std::vector<NetworkAdapterSample>> sample,
      PerformanceSnapshot& snapshot,
      std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

  static void UpdateNetworkHistories(
      const std::vector<NetworkAdapterSample>& adapters,
      std::vector<NetworkAdapterHistory>* histories,
      std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

 private:
  CpuPerformanceCollector cpu_collector_;
  MemoryPerformanceCollector memory_collector_;
  NetworkPerformanceCollector network_collector_;
  PerformanceSnapshot snapshot_;
  bool static_initialized_{false};
};

}  // namespace lite_proc_manager

#endif  // LITE_PROC_MANAGER_PERFORMANCE_DATA_SERVICE_H_
