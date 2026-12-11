// Copyright 2026 LiteProcManager Authors. All rights reserved.

#include "performance_data_service.h"

#include <algorithm>
#include <limits>
#include <utility>

namespace lite_proc_manager {

const PerformanceSnapshot& PerformanceDataService::Sample() {
  if (!static_initialized_) {
    snapshot_.cpu_static = cpu_collector_.GetStaticInfo();
    static_initialized_ = true;
  }

  const auto cpu_sample_time = std::chrono::steady_clock::now();
  snapshot_.cpu = cpu_collector_.Sample();
  snapshot_.cpu_sample_times.Push(cpu_sample_time);
  snapshot_.memory = memory_collector_.Sample();
  UpdateNetworkSample(network_collector_.Sample(), snapshot_, cpu_sample_time);

  snapshot_.cpu_overall_history.Push(snapshot_.cpu.overall_usage_percent);
  UpdateCoreHistories(snapshot_.cpu.per_core_usage_percent,
                      &snapshot_.cpu_core_histories);
  snapshot_.memory_usage_history.Push(snapshot_.memory.usage_percent);
  return snapshot_;
}

std::array<double, 61> PerformanceDataService::BuildCpuGraphSeries(
    const RingBuffer<double, 60>& values,
    const RingBuffer<std::chrono::steady_clock::time_point, 60>& times) {
  return BuildGraphSeries(values, times, times.Latest());
}

std::array<double, 61> PerformanceDataService::BuildGraphSeries(
    const RingBuffer<double, 60>& values,
    const RingBuffer<std::chrono::steady_clock::time_point, 60>& times,
    std::chrono::steady_clock::time_point newest) {
  std::array<double, 61> graph;
  graph.fill(std::numeric_limits<double>::quiet_NaN());
  const size_t count = std::min(values.Size(), times.Size());
  for (size_t i = 0; i < count; ++i) {
    auto age = newest - times.At(times.Size() - count + i);
    if (age > std::chrono::seconds(60)) continue;
    if (age < std::chrono::steady_clock::duration::zero()) {
      age = std::chrono::steady_clock::duration::zero();
    }
    const size_t seconds = static_cast<size_t>(std::chrono::round<std::chrono::seconds>(age).count());
    graph[graph.size() - 1 - seconds] = values.At(values.Size() - count + i);
  }
  return graph;
}

void PerformanceDataService::UpdateCoreHistories(
    const std::vector<double>& per_core_usage,
    std::vector<RingBuffer<double, 60>>* core_histories) {
  if (!core_histories) return;
  if (core_histories->size() != per_core_usage.size()) {
    core_histories->assign(per_core_usage.size(), RingBuffer<double, 60>{});
  }
  for (size_t i = 0; i < per_core_usage.size(); ++i) {
    (*core_histories)[i].Push(per_core_usage[i]);
  }
}

void PerformanceDataService::UpdateNetworkSample(
    std::optional<std::vector<NetworkAdapterSample>> sample,
    PerformanceSnapshot& snapshot,
    std::chrono::steady_clock::time_point now) {
  snapshot.network_sample_available = sample.has_value();
  if (sample) {
    snapshot.network_adapters = std::move(*sample);
    UpdateNetworkHistories(snapshot.network_adapters, &snapshot.network_histories, now);
  }
}

void PerformanceDataService::UpdateNetworkHistories(
    const std::vector<NetworkAdapterSample>& adapters,
    std::vector<NetworkAdapterHistory>* histories,
    std::chrono::steady_clock::time_point now) {
  if (!histories) return;

  std::vector<NetworkAdapterHistory> updated;
  updated.reserve(adapters.size());

  for (const auto& adapter : adapters) {
    auto it = std::find_if(histories->begin(), histories->end(),
                           [&](const NetworkAdapterHistory& entry) {
                             return entry.luid_value == adapter.luid_value;
                           });
    NetworkAdapterHistory entry;
    if (it != histories->end()) {
      entry = std::move(*it);
    } else {
      entry.luid_value = adapter.luid_value;
    }
    entry.send_bps_history.Push(adapter.send_bps);
    entry.recv_bps_history.Push(adapter.recv_bps);
    entry.sample_times.Push(now);
    updated.push_back(std::move(entry));
  }

  *histories = std::move(updated);
}

}  // namespace lite_proc_manager
