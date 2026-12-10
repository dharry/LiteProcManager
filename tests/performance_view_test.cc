// Copyright 2026 LiteProcManager Authors. All rights reserved.

#include "CppUnitTest.h"

#include <memory>

#include "../include/performance_view.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;
using namespace lite_proc_manager;

namespace LiteProcManagerTests {

TEST_CLASS(PerformanceViewTests) {
 public:
  TEST_METHOD(UpdateSnapshot_ShouldReleaseReplacedAndFinalSnapshots) {
    std::weak_ptr<PerformanceSnapshot> last_snapshot;
    {
      PerformanceView view;
      auto first = std::make_shared<PerformanceSnapshot>();
      std::weak_ptr<PerformanceSnapshot> first_snapshot = first;
      view.UpdateSnapshot(first);
      first.reset();
      Assert::IsFalse(first_snapshot.expired());

      auto second = std::make_shared<PerformanceSnapshot>();
      last_snapshot = second;
      view.UpdateSnapshot(second);
      second.reset();
      Assert::IsTrue(first_snapshot.expired());
      Assert::IsFalse(last_snapshot.expired());
    }
    Assert::IsTrue(last_snapshot.expired());
  }
};

}  // namespace LiteProcManagerTests
