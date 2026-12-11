// Copyright 2026 LiteProcManager Authors. All rights reserved.

#include "CppUnitTest.h"

#include <cmath>
#include <thread>
#include <vector>

#include "../include/performance_data_service.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;
using namespace lite_proc_manager;

namespace LiteProcManagerTests {

TEST_CLASS(PerformanceDataServiceTests) {
 public:
  static NetworkAdapterSample MakeAdapter(uint64_t luid, double send, double recv) {
    NetworkAdapterSample adapter;
    adapter.luid_value = luid;
    adapter.send_bps = send;
    adapter.recv_bps = recv;
    return adapter;
  }

  TEST_METHOD(UpdateCoreHistories_ShouldResizeAndAccumulateUpTo60Samples) {
    std::vector<RingBuffer<double, 60>> histories;
    for (int step = 0; step < 65; ++step) {
      std::vector<double> cores = {
          static_cast<double>(step % 100),
          static_cast<double>((step + 10) % 100),
      };
      PerformanceDataService::UpdateCoreHistories(cores, &histories);
    }

    Assert::AreEqual(static_cast<size_t>(2), histories.size());
    Assert::AreEqual(static_cast<size_t>(60), histories[0].Size());
    Assert::AreEqual(5.0, histories[0].At(0), 0.001);
    Assert::AreEqual(64.0, histories[0].Latest(), 0.001);
    Assert::AreEqual(74.0, histories[1].Latest(), 0.001);
  }

  TEST_METHOD(UpdateNetworkHistories_ShouldPreserveExistingAndPruneStaleAdapters) {
    std::vector<NetworkAdapterHistory> histories;

    NetworkAdapterSample a1;
    a1.luid_value = 1001;
    a1.send_bps = 1200.0;
    a1.recv_bps = 3400.0;

    NetworkAdapterSample a2;
    a2.luid_value = 2002;
    a2.send_bps = 500.0;
    a2.recv_bps = 900.0;

    PerformanceDataService::UpdateNetworkHistories({a1, a2}, &histories);
    Assert::AreEqual(static_cast<size_t>(2), histories.size());

    a1.send_bps = 2400.0;
    a1.recv_bps = 6800.0;
    PerformanceDataService::UpdateNetworkHistories({a1}, &histories);

    Assert::AreEqual(static_cast<size_t>(1), histories.size());
    Assert::AreEqual(static_cast<uint64_t>(1001), histories[0].luid_value);
    Assert::AreEqual(static_cast<size_t>(2),
                     histories[0].send_bps_history.Size());
    Assert::AreEqual(1200.0, histories[0].send_bps_history.At(0), 0.001);
    Assert::AreEqual(2400.0, histories[0].send_bps_history.Latest(), 0.001);
    Assert::AreEqual(6800.0, histories[0].recv_bps_history.Latest(), 0.001);
  }

  TEST_METHOD(UpdateNetworkSample_ShouldKeepLastGoodDataOnFailure) {
    PerformanceSnapshot snapshot;
    NetworkAdapterSample adapter;
    adapter.luid_value = 1001;
    adapter.recv_bps = 1500.0;
    PerformanceDataService::UpdateNetworkSample(
        std::vector<NetworkAdapterSample>{adapter}, snapshot);
    Assert::IsTrue(snapshot.network_sample_available);

    PerformanceDataService::UpdateNetworkSample(std::nullopt, snapshot);
    Assert::IsFalse(snapshot.network_sample_available);
    Assert::AreEqual(static_cast<size_t>(1), snapshot.network_adapters.size());
    Assert::AreEqual(adapter.luid_value, snapshot.network_adapters.front().luid_value);
    Assert::AreEqual(static_cast<size_t>(1),
                     snapshot.network_histories.front().recv_bps_history.Size());

    adapter.recv_bps = 3200.0;
    PerformanceDataService::UpdateNetworkSample(
        std::vector<NetworkAdapterSample>{adapter}, snapshot);
    Assert::IsTrue(snapshot.network_sample_available);
    const auto& recovered = snapshot.network_histories.front().recv_bps_history;
    Assert::AreEqual(static_cast<size_t>(2), recovered.Size());
    Assert::AreEqual(3200.0, recovered.Latest());

    PerformanceDataService::UpdateNetworkSample(
        std::vector<NetworkAdapterSample>{}, snapshot);
    Assert::IsTrue(snapshot.network_sample_available);
    Assert::IsTrue(snapshot.network_adapters.empty());
    Assert::IsTrue(snapshot.network_histories.empty());
  }

  TEST_METHOD(BuildCpuGraphSeries_ShouldPlaceSamplesByAgeAndLeaveGaps) {
    using namespace std::chrono;
    RingBuffer<steady_clock::time_point, 60> times;
    RingBuffer<double, 60> values;
    const auto now = steady_clock::time_point{};
    times.Push(now - seconds(61));
    values.Push(10.0);
    times.Push(now - seconds(60));
    values.Push(20.0);
    times.Push(now - seconds(5));
    values.Push(30.0);
    times.Push(now);
    values.Push(40.0);

    const auto graph = PerformanceDataService::BuildCpuGraphSeries(values, times);
    Assert::AreEqual(20.0, graph.front(), 0.001);
    Assert::IsTrue(std::isnan(graph[1]));
    Assert::AreEqual(30.0, graph[55], 0.001);
    Assert::IsTrue(std::isnan(graph[59]));
    Assert::AreEqual(40.0, graph.back(), 0.001);
  }

  TEST_METHOD(BuildGraphSeries_ShouldDropStaleSamplesAndShowFailureGaps) {
    using namespace std::chrono;
    const auto t0 = steady_clock::time_point{} + hours(1);

    // Sleep/resume: five samples with a 5 minute hole. Only the post-resume
    // samples are within 60 seconds; the old ones must not sit next to them.
    PerformanceSnapshot snapshot;
    PerformanceDataService::UpdateNetworkSample(
        std::vector<NetworkAdapterSample>{MakeAdapter(1, 100.0, 200.0)}, snapshot, t0);
    PerformanceDataService::UpdateNetworkSample(
        std::vector<NetworkAdapterSample>{MakeAdapter(1, 110.0, 210.0)}, snapshot, t0 + seconds(1));
    const auto resumed = t0 + minutes(5);
    PerformanceDataService::UpdateNetworkSample(
        std::vector<NetworkAdapterSample>{MakeAdapter(1, 300.0, 400.0)}, snapshot, resumed);
    const auto& history = snapshot.network_histories.front();
    auto series = PerformanceDataService::BuildGraphSeries(
        history.recv_bps_history, history.sample_times, resumed);
    Assert::AreEqual(400.0, series.back(), 0.001);
    size_t finite = 0;
    for (double v : series) finite += std::isfinite(v) ? 1 : 0;
    Assert::AreEqual(static_cast<size_t>(1), finite);

    // Query failures for 3 seconds leave a gap, not adjacent old data.
    PerformanceDataService::UpdateNetworkSample(
        std::vector<NetworkAdapterSample>{MakeAdapter(1, 310.0, 410.0)}, snapshot, resumed + seconds(1));
    PerformanceDataService::UpdateNetworkSample(std::nullopt, snapshot, resumed + seconds(2));
    PerformanceDataService::UpdateNetworkSample(std::nullopt, snapshot, resumed + seconds(3));
    PerformanceDataService::UpdateNetworkSample(
        std::vector<NetworkAdapterSample>{MakeAdapter(1, 330.0, 430.0)}, snapshot, resumed + seconds(4));
    const auto& h2 = snapshot.network_histories.front();
    series = PerformanceDataService::BuildGraphSeries(
        h2.recv_bps_history, h2.sample_times, resumed + seconds(4));
    Assert::AreEqual(430.0, series[60], 0.001);
    Assert::IsTrue(std::isnan(series[59]));
    Assert::IsTrue(std::isnan(series[58]));
    Assert::AreEqual(410.0, series[57], 0.001);
    Assert::AreEqual(400.0, series[56], 0.001);

    // A reference older than a sample never indexes out of range.
    series = PerformanceDataService::BuildGraphSeries(
        h2.recv_bps_history, h2.sample_times, resumed);
    Assert::AreEqual(430.0, series[60], 0.001);
  }

  TEST_METHOD(LiveSample_ShouldPopulateHistoriesAndStaticInfo) {
    PerformanceDataService service;
    const auto& s1 = service.Sample();
    Assert::IsFalse(s1.cpu_static.brand_name.empty());
    Assert::IsTrue(s1.cpu_static.logical_processor_count >= 1);
    Assert::AreEqual(static_cast<size_t>(1), s1.cpu_overall_history.Size());
    Assert::AreEqual(static_cast<size_t>(1), s1.memory_usage_history.Size());
    Assert::AreEqual(static_cast<size_t>(s1.cpu_static.logical_processor_count),
                     s1.cpu_core_histories.size());

    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    const auto& s2 = service.Sample();
    Assert::AreEqual(static_cast<size_t>(2), s2.cpu_overall_history.Size());
    Assert::AreEqual(static_cast<size_t>(2), s2.memory_usage_history.Size());
    Assert::IsTrue(s2.memory.total_physical_bytes > 0);
  }
};

}  // namespace LiteProcManagerTests
