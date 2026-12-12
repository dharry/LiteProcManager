// Copyright 2026 LiteProcManager Authors. All rights reserved.

#include "CppUnitTest.h"

#include <windows.h>
#include <aclapi.h>

#include <cmath>
#include <cstring>
#include <fstream>
#include <future>
#include <limits>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "../include/app_settings.h"
#include "../include/atomic_file_writer.h"
#include "../include/icon_helper.h"
#include "../include/json_helper.h"
#include "../include/main_layout.h"
#include "../include/language_manager.h"
#include "../include/monitor_rule.h"
#include "../include/monitor_service.h"
#include "../include/native_types.h"
#include "../include/tray_policy.h"
#include "../include/process_item.h"
#include "../include/process_export.h"
#include "../include/process_snapshot_service.h"
#include "../include/service_item.h"
#include "../include/service_enumeration_helper.h"
#include "../include/service_manager_service.h"
#include "../include/single_instance.h"
#include "../include/tsv_helper.h"
#include "../include/url_helper.h"
#include "lite_proc_manager_version.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;
using namespace lite_proc_manager;

TEST_CLASS(SingleInstanceTests) {
 public:
  TEST_METHOD(AcquireSingleInstance_RequiresOwnershipOrVerifiedWindow) {
    const auto name = L"Local\\LiteProcManager_UnitTest_" +
                      std::to_wstring(GetCurrentProcessId()) + L"_" +
                      std::to_wstring(GetTickCount64());
    const auto no_window = [] { return nullptr; };
    const auto first = AcquireSingleInstance(name.c_str(), 0, no_window);
    Assert::IsNotNull(first.mutex);

    SingleInstanceResult unverified;
    SingleInstanceResult verified;
    const HWND verified_window = GetDesktopWindow();
    std::thread contender([&] {
      unverified = AcquireSingleInstance(name.c_str(), 50, no_window);
      verified = AcquireSingleInstance(name.c_str(), 0, [=] { return verified_window; });
    });
    contender.join();

    // Keep the named object alive to test acquisition of an existing mutex.
    ReleaseMutex(first.mutex);
    const auto recovered = AcquireSingleInstance(name.c_str(), 0, no_window);
    CloseHandle(first.mutex);
    const BOOL released = recovered.mutex && ReleaseMutex(recovered.mutex);
    if (recovered.mutex) CloseHandle(recovered.mutex);

    Assert::IsTrue(unverified.mutex == nullptr && unverified.existing_window == nullptr);
    Assert::AreEqual(static_cast<DWORD>(ERROR_TIMEOUT), unverified.error);
    Assert::IsTrue(verified.mutex == nullptr && verified.existing_window == verified_window);
    Assert::AreEqual(static_cast<DWORD>(ERROR_SUCCESS), verified.error);
    Assert::IsTrue(released != FALSE);
  }
};

namespace Microsoft {
namespace VisualStudio {
namespace CppUnitTestFramework {
template <>
inline std::wstring ToString<EventLevel>(const EventLevel& q) {
  return (q == EventLevel::kCritical) ? L"Critical" : L"Warning";
}
template <>
inline std::wstring ToString<AppTheme>(const AppTheme& q) {
  return (q == AppTheme::kDark) ? L"Dark" : L"Light";
}
}  // namespace CppUnitTestFramework
}  // namespace VisualStudio
}  // namespace Microsoft

namespace lite_proc_manager {

class ProcessSnapshotServiceTestAccess {
 public:
  static void SetQuery(ProcessSnapshotService& service,
                       PfnNtQuerySystemInformation query) {
    service.pfn_nt_query_system_information_ = query;
  }

  static void SetAllocator(ProcessSnapshotService& service,
                           decltype(&VirtualAlloc) allocator) {
    service.allocate_buffer_ = allocator;
  }

  static void Enrich(ProcessSnapshotService& service, ProcessItem& item) {
    service.EnrichProcessDetails(&item, ProcessSnapshotOptions::None());
  }
};

}  // namespace lite_proc_manager

namespace LiteProcManagerTests {

FILETIME MakeFileTime(uint64_t value) {
  ULARGE_INTEGER time{};
  time.QuadPart = value;
  return FILETIME{time.LowPart, time.HighPart};
}

TEST_CLASS(UrlHelperTests) {
 public:
  TEST_METHOD(PercentEncode_ShouldPreserveOnlyUnreservedCharacters) {
    auto encoded = PercentEncodeUrlComponent(
        L"LiteProcManager.exe AZaz09-._~ process");
    Assert::IsTrue(encoded.has_value());
    Assert::AreEqual(
        std::wstring(L"LiteProcManager.exe%20AZaz09-._~%20process"),
        *encoded);
  }

  TEST_METHOD(PercentEncode_ShouldEncodeReservedAndUnicodeCharacters) {
    auto encoded = PercentEncodeUrlComponent(L"日本語&name#100%.exe");
    Assert::IsTrue(encoded.has_value());
    Assert::AreEqual(
        std::wstring(
            L"%E6%97%A5%E6%9C%AC%E8%AA%9E%26name%23100%25.exe"),
        *encoded);
  }

  TEST_METHOD(PercentEncode_ShouldRejectInvalidUtf16) {
    std::wstring invalid_utf16(1, static_cast<wchar_t>(0xD800));
    Assert::IsFalse(
        PercentEncodeUrlComponent(invalid_utf16).has_value());
  }
};

TEST_CLASS(IconHelperTests) {
 public:
  TEST_METHOD(CacheAndImageList_ShouldRemainBounded) {
    constexpr size_t kCacheCapacity = 3;
    IconHelper icon_helper(kCacheCapacity);
    icon_helper.Initialize(16);

    for (int i = 0; i < 20; ++i) {
      std::wstring path = L"C:\\IconCacheTest\\temporary_" +
                          std::to_wstring(i) + L".exe";
      icon_helper.GetIconIndex(path);
      Assert::IsTrue(icon_helper.GetCachedIconCount() <= kCacheCapacity);
      Assert::IsTrue(ImageList_GetImageCount(icon_helper.GetImageList()) <=
                     static_cast<int>(kCacheCapacity + 1));
    }

    int image_count = ImageList_GetImageCount(icon_helper.GetImageList());
    icon_helper.GetIconIndex(L"C:\\IconCacheTest\\temporary_0.exe");
    Assert::AreEqual(image_count,
                     ImageList_GetImageCount(icon_helper.GetImageList()));
  }

  TEST_METHOD(SameFileIdentity_ShouldReuseIconSlot) {
    std::wstring original_path = L"IconCacheIdentityTest.exe";
    std::wstring linked_path = L"IconCacheIdentityTestLink.exe";
    DeleteFileW(linked_path.c_str());
    DeleteFileW(original_path.c_str());

    HANDLE file = CreateFileW(
        original_path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    Assert::AreNotEqual(INVALID_HANDLE_VALUE, file);
    if (file == INVALID_HANDLE_VALUE) {
      return;
    }
    CloseHandle(file);
    Assert::IsTrue(CreateHardLinkW(linked_path.c_str(), original_path.c_str(),
                                  nullptr) != FALSE);

    IconHelper icon_helper(3);
    icon_helper.Initialize(16);
    int original_index = icon_helper.GetIconIndex(original_path);
    size_t original_cache_size = icon_helper.GetCachedIconCount();
    int original_image_count = ImageList_GetImageCount(icon_helper.GetImageList());

    int linked_index = icon_helper.GetIconIndex(linked_path);
    Assert::AreEqual(original_index, linked_index);
    Assert::AreEqual(original_cache_size, icon_helper.GetCachedIconCount());
    Assert::AreEqual(original_image_count,
                     ImageList_GetImageCount(icon_helper.GetImageList()));

    DeleteFileW(linked_path.c_str());
    DeleteFileW(original_path.c_str());
  }

  TEST_METHOD(Destruction_ShouldReleaseImageListAndIconsAfterEviction) {
    const auto exercise_cache = [] {
      IconHelper icons(1);
      icons.Initialize(16);
      Assert::IsNotNull(icons.GetDefaultIcon());
      Assert::IsNotNull(icons.GetImageList());
      const int first = icons.GetIconIndex(L"C:\\IconCacheTest\\first.exe");
      Assert::IsTrue(first > 0);
      Assert::AreEqual(first, icons.GetIconIndex(L"C:\\IconCacheTest\\second.txt"));
    };
    exercise_cache();  // Initialize shell and common-control caches before measuring.
    HANDLE process = GetCurrentProcess();
    const DWORD gdi_before = GetGuiResources(process, GR_GDIOBJECTS);
    const DWORD user_before = GetGuiResources(process, GR_USEROBJECTS);
    for (int i = 0; i < 32; ++i) {
      exercise_cache();
    }
    // Allow small test-host fluctuations, while catching one leak per cycle.
    Assert::IsTrue(GetGuiResources(process, GR_GDIOBJECTS) <= gdi_before + 2,
                   L"GDI objects accumulated after IconHelper destruction");
    Assert::IsTrue(GetGuiResources(process, GR_USEROBJECTS) <= user_before + 2,
                   L"USER objects accumulated after IconHelper destruction");
  }
};

NTSTATUS NTAPI QueryIdleProcess(ULONG, PVOID buffer, ULONG, PULONG length) {
  auto* entry = static_cast<SYSTEM_PROCESS_INFORMATION_DETAILED*>(buffer);
  *entry = {};
  *length = sizeof(*entry);
  return kStatusSuccess;
}

NTSTATUS NTAPI QueryGrowingProcessList(ULONG info_class, PVOID buffer,
                                      ULONG buffer_size, PULONG length) {
  constexpr ULONG kRequiredSize = 2 * 1024 * 1024;
  if (buffer_size >= kRequiredSize) {
    return QueryIdleProcess(info_class, buffer, buffer_size, length);
  }
  *length = kRequiredSize;
  return kStatusInfoLengthMismatch;
}

LPVOID WINAPI FailSnapshotAllocation(LPVOID, SIZE_T, DWORD, DWORD) {
  return nullptr;
}

TEST_CLASS(ProcessSnapshotTests) {
 public:
  TEST_METHOD(ShouldRecoverFromInitialAndGrowthAllocationFailures) {
    ProcessSnapshotService service;
    ProcessSnapshotServiceTestAccess::SetQuery(service, &QueryIdleProcess);
    ProcessSnapshotServiceTestAccess::SetAllocator(service, &FailSnapshotAllocation);
    Assert::IsFalse(service.GetSnapshot().success);

    ProcessSnapshotServiceTestAccess::SetAllocator(service, &VirtualAlloc);
    Assert::IsTrue(service.GetSnapshot().success);

    ProcessSnapshotServiceTestAccess::SetQuery(service, &QueryGrowingProcessList);
    ProcessSnapshotServiceTestAccess::SetAllocator(service, &FailSnapshotAllocation);
    const auto failed_growth = service.GetSnapshot();
    Assert::IsFalse(failed_growth.success);
    Assert::IsTrue(failed_growth.items.empty());

    ProcessSnapshotServiceTestAccess::SetQuery(service, &QueryIdleProcess);
    Assert::IsTrue(service.GetSnapshot().success);

    ProcessSnapshotServiceTestAccess::SetQuery(service, &QueryGrowingProcessList);
    ProcessSnapshotServiceTestAccess::SetAllocator(service, &VirtualAlloc);
    Assert::IsTrue(service.GetSnapshot().success);
  }

  TEST_METHOD(ShouldEnrichOnlyMatchingProcessCreationTime) {
    FILETIME creation{}, exit{}, kernel{}, user{};
    Assert::IsTrue(GetProcessTimes(GetCurrentProcess(), &creation, &exit,
                                  &kernel, &user) != FALSE);
    ProcessSnapshotService service;
    ProcessItem current;
    current.process_id = GetCurrentProcessId();
    current.start_time = creation;
    ProcessSnapshotServiceTestAccess::Enrich(service, current);
    Assert::IsFalse(current.file_path.empty());

    ProcessItem stale;
    stale.process_id = current.process_id;
    stale.start_time = FILETIME{creation.dwLowDateTime ^ 1u,
                               creation.dwHighDateTime};
    ProcessSnapshotServiceTestAccess::Enrich(service, stale);
    Assert::IsTrue(stale.file_path.empty());
    Assert::IsTrue(stale.command_line.empty());
  }

  TEST_METHOD(SnapshotOptions_ShouldIncludeOnlyRequestedDynamicColumns) {
    auto options = ProcessSnapshotOptions::None();
    Assert::IsFalse(options.query_priority);
    Assert::IsFalse(options.query_user_objects);
    Assert::IsFalse(options.query_gdi_objects);

    options.IncludeColumn(ProcessColumnId::kUserObjects);
    Assert::IsFalse(options.query_priority);
    Assert::IsTrue(options.query_user_objects);
    Assert::IsFalse(options.query_gdi_objects);

    options.IncludeColumn(ProcessColumnId::kBasePriority);
    options.IncludeColumn(ProcessColumnId::kGdiObjects);
    Assert::IsTrue(options.query_priority);
    Assert::IsTrue(options.query_user_objects);
    Assert::IsTrue(options.query_gdi_objects);
  }

  TEST_METHOD(ShouldRetrieveProcessList) {
    ProcessSnapshotService service;
    auto result = service.GetSnapshot();

    Assert::IsFalse(result.items.empty());
    Assert::IsTrue(result.totals.total_processes > 0);
    Assert::IsTrue(result.totals.total_threads > 0);
    Assert::IsTrue(result.totals.total_handles > 0);
    Assert::IsTrue(result.totals.total_physical_memory > 0);

    bool found_system_or_idle = false;
    for (const auto& item : result.items) {
      if (item->process_id == 0 || item->name.find(L"System") != std::wstring::npos) {
        found_system_or_idle = true;
        break;
      }
    }
    Assert::IsTrue(found_system_or_idle);
  }

  TEST_METHOD(MultipleSnapshots_ShouldCalculateCpuUsage) {
    ProcessSnapshotService service;

    // First snapshot (baseline)
    auto result1 = service.GetSnapshot();
    Assert::IsFalse(result1.items.empty());

    std::this_thread::sleep_for(std::chrono::milliseconds(200));

    // Second snapshot (Accurate CPU delta calculation)
    auto result2 = service.GetSnapshot();
    Assert::IsFalse(result2.items.empty());
    Assert::IsTrue(result2.totals.total_cpu_usage >= 0.0 && result2.totals.total_cpu_usage <= 100.0);

    // Verify individual process CPU usage range
    for (const auto& item : result2.items) {
      Assert::IsTrue(item->cpu_percent >= 0.0 && item->cpu_percent <= 100.0);
    }
  }
};

TEST_CLASS(ProcessItemTests) {
 public:
  TEST_METHOD(SanitizeTsvCell_ShouldPreventFormulaInjection) {
    ProcessItem untrusted_process;
    untrusted_process.name = L"=HYPERLINK(\"https://example.test\")";
    untrusted_process.description = L"+cmd|' /C calc'!A0";
    untrusted_process.file_path = L"  @SUM(1,1)";

    Assert::AreEqual(std::wstring(L"'=HYPERLINK(\"https://example.test\")"),
                     SanitizeTsvCell(untrusted_process.GetColumnValue(ProcessColumnId::kName)));
    Assert::AreEqual(std::wstring(L"'+cmd|' /C calc'!A0"),
                     SanitizeTsvCell(untrusted_process.GetColumnValue(
                         ProcessColumnId::kDescription)));
    Assert::AreEqual(std::wstring(L"'-1+1"), SanitizeTsvCell(L"-1+1"));
    Assert::AreEqual(std::wstring(L"'  @SUM(1,1)"),
                     SanitizeTsvCell(untrusted_process.GetColumnValue(
                         ProcessColumnId::kFilePath)));
    Assert::AreEqual(std::wstring(L"' =1+1"), SanitizeTsvCell(L"\t=1+1"));
    Assert::AreEqual(std::wstring(L"safe process.exe"),
                     SanitizeTsvCell(L"safe process.exe"));
    Assert::AreEqual(std::wstring(L"name description path"),
                     SanitizeTsvCell(L"name\tdescription\npath"));
  }

  TEST_METHOD(ProcessExport_ShouldUseSameVisibleColumnsForJsonAndTsv) {
    auto process = std::make_shared<ProcessItem>();
    process->name = L"=sample.exe";
    process->process_id = 42;
    process->description = L"hidden value";

    std::vector<ProcessColumnInfo> columns = {
        {ProcessColumnId::kName, L"Name", 100, ColumnAlignment::kLeft, true,
         0},
        {ProcessColumnId::kPid, L"PID", 80, ColumnAlignment::kRight, true, 1},
        {ProcessColumnId::kDescription, L"Description", 100,
         ColumnAlignment::kLeft, false, 2},
    };
    std::vector<std::shared_ptr<ProcessItem>> processes = {process};

    std::wstring json_text = BuildProcessJson(processes, columns);
    JsonValue json = JsonValue::Parse(json_text);
    Assert::IsTrue(json.is_array());
    Assert::AreEqual(1ULL, json.as_array().size());
    Assert::AreEqual(std::wstring(L"=sample.exe"),
                     json.as_array()[0][L"name"].as_string());
    Assert::AreEqual(std::wstring(L"42"),
                     json.as_array()[0][L"pid"].as_string());
    Assert::IsFalse(json.as_array()[0].has_key(L"description"));

    Assert::AreEqual(std::wstring(L"Name\tPID\r\n'=sample.exe\t42\r\n"),
                     BuildProcessTsv(processes, columns));
  }

  TEST_METHOD(ProcessStateValues_ShouldFollowCurrentLanguageWithoutMutation) {
    ProcessItem item;
    item.platform = ProcessBitness::k32Bit;
    item.os_context = ProcessBitness::k64Bit;
    item.status = ProcessExecutionStatus::kSuspended;
    item.elevated = true;
    item.uac_virtualization = ProcessPolicyStatus::kNotApplicable;
    item.dep_status = ProcessPolicyStatus::kEnabledPermanent;

    LanguageManager::SetLanguage(AppLanguage::kJapanese);
    Assert::AreEqual(std::wstring(L"32ビット"),
                     item.GetColumnValue(ProcessColumnId::kPlatform));
    Assert::AreEqual(std::wstring(L"一時停止"),
                     item.GetColumnValue(ProcessColumnId::kStatus));
    Assert::AreEqual(std::wstring(L"64ビット"),
                     item.GetColumnValue(ProcessColumnId::kOsContext));
    Assert::AreEqual(std::wstring(L"はい"),
                     item.GetColumnValue(ProcessColumnId::kElevated));
    Assert::AreEqual(
        std::wstring(L"該当なし"),
        item.GetColumnValue(ProcessColumnId::kUacVirtualization));
    Assert::AreEqual(std::wstring(L"有効 (永続的)"),
                     item.GetColumnValue(ProcessColumnId::kDepStatus));

    LanguageManager::SetLanguage(AppLanguage::kEnglish);
    Assert::AreEqual(std::wstring(L"32-bit"),
                     item.GetColumnValue(ProcessColumnId::kPlatform));
    Assert::AreEqual(std::wstring(L"Suspended"),
                     item.GetColumnValue(ProcessColumnId::kStatus));
    Assert::AreEqual(std::wstring(L"64-bit"),
                     item.GetColumnValue(ProcessColumnId::kOsContext));
    Assert::AreEqual(std::wstring(L"Yes"),
                     item.GetColumnValue(ProcessColumnId::kElevated));
    Assert::AreEqual(
        std::wstring(L"N/A"),
        item.GetColumnValue(ProcessColumnId::kUacVirtualization));
    Assert::AreEqual(std::wstring(L"Enabled (Permanent)"),
                     item.GetColumnValue(ProcessColumnId::kDepStatus));

    LanguageManager::SetLanguage(AppLanguage::kJapanese);
  }

  TEST_METHOD(Formatting_ShouldReturnValidStrings) {
    LanguageManager::SetLanguage(AppLanguage::kJapanese);
    ProcessItem item;
    item.process_id = 1234;
    item.name = L"test.exe";
    item.cpu_percent = 12.34;
    item.working_set = 1024ULL * 1024 * 50;         // 50MB
    item.private_working_set = 1024ULL * 1024 * 40; // 40MB
    item.peak_working_set = 1024ULL * 1024 * 60;    // 60MB
    item.working_set_delta = 1024 * 1024 * 2;       // +2MB
    item.commit_size = 1024ULL * 1024 * 60;         // 60MB
    item.paged_pool = 1024ULL * 512;                // 512KB
    item.non_paged_pool = 1024ULL * 256;            // 256KB
    item.thread_count = 8;
    item.handle_count = 250;
    item.user_objects = 15;
    item.gdi_objects = 25;
    item.io_read_count = 1200;
    item.io_read_bytes = 1024ULL * 1024 * 10;       // 10MB
    item.priority = ProcessPriorityClass::kHigh;
    item.architecture = L"x64";
    item.elevated = true;
    item.dep_status = ProcessPolicyStatus::kEnabledPermanent;

    Assert::AreEqual(std::wstring(L"12.3 %"), item.GetFormattedCpu());
    Assert::AreEqual(std::wstring(L"51,200 K"), item.GetFormattedWorkingSet());
    Assert::AreEqual(std::wstring(L"40,960 K"), item.GetFormattedPrivateWorkingSet());
    Assert::AreEqual(std::wstring(L"61,440 K"), item.GetFormattedPeakWorkingSet());
    Assert::AreEqual(std::wstring(L"+2,048 K"), item.GetFormattedWorkingSetDelta());
    Assert::AreEqual(std::wstring(L"61,440 K"), item.GetFormattedCommitSize());
    Assert::AreEqual(std::wstring(L"512 K"), item.GetFormattedPagedPool());
    Assert::AreEqual(std::wstring(L"256 K"), item.GetFormattedNonPagedPool());
    Assert::AreEqual(std::wstring(L"高"), item.GetFormattedPriority());
    Assert::AreEqual(std::wstring(L"1234"), item.GetColumnValue(ProcessColumnId::kPid));
    Assert::AreEqual(std::wstring(L"test.exe"), item.GetColumnValue(ProcessColumnId::kName));
    Assert::AreEqual(std::wstring(L"1,200"), item.GetColumnValue(ProcessColumnId::kIoReadCount));
    Assert::AreEqual(std::wstring(L"10,240 K"), item.GetColumnValue(ProcessColumnId::kIoReadBytes));
    Assert::AreEqual(std::wstring(L"はい"), item.GetColumnValue(ProcessColumnId::kElevated));
    Assert::AreEqual(std::wstring(L"有効 (永続的)"), item.GetColumnValue(ProcessColumnId::kDepStatus));
  }

  TEST_METHOD(Build_ShouldEstablishHierarchy) {
    std::vector<std::shared_ptr<ProcessItem>> flat_list;

    auto p1 = std::make_shared<ProcessItem>();
    p1->process_id = 1;
    p1->parent_process_id = 0;
    p1->start_time = MakeFileTime(100);
    p1->name = L"Root";
    flat_list.push_back(p1);

    auto p2 = std::make_shared<ProcessItem>();
    p2->process_id = 2;
    p2->parent_process_id = 1;
    p2->start_time = MakeFileTime(200);
    p2->name = L"Child1";
    flat_list.push_back(p2);

    auto p3 = std::make_shared<ProcessItem>();
    p3->process_id = 3;
    p3->parent_process_id = 1;
    p3->start_time = MakeFileTime(300);
    p3->name = L"Child2";
    flat_list.push_back(p3);

    auto p4 = std::make_shared<ProcessItem>();
    p4->process_id = 4;
    p4->parent_process_id = 2;
    p4->start_time = MakeFileTime(400);
    p4->name = L"GrandChild";
    flat_list.push_back(p4);

    auto roots = ProcessSnapshotService::BuildProcessTree(flat_list);

    Assert::AreEqual(1ULL, roots.size());
    Assert::AreEqual(1U, roots[0]->process_id);
    Assert::AreEqual(2ULL, roots[0]->children.size());
    Assert::AreEqual(1ULL, roots[0]->children[0]->children.size());
    Assert::AreEqual(4U, roots[0]->children[0]->children[0]->process_id);
  }

  TEST_METHOD(Build_ShouldRejectReusedParentPid) {
    auto child = std::make_shared<ProcessItem>();
    child->process_id = 20;
    child->parent_process_id = 10;
    child->start_time = MakeFileTime(100);

    auto reused_parent = std::make_shared<ProcessItem>();
    reused_parent->process_id = 10;
    reused_parent->parent_process_id = 0;
    reused_parent->start_time = MakeFileTime(200);

    auto roots = ProcessSnapshotService::BuildProcessTree({child, reused_parent});

    Assert::AreEqual(2ULL, roots.size());
    Assert::IsTrue(reused_parent->children.empty());
  }

  TEST_METHOD(Build_ShouldRejectParentCycles) {
    auto first = std::make_shared<ProcessItem>();
    first->process_id = 1;
    first->parent_process_id = 2;
    first->start_time = MakeFileTime(100);

    auto second = std::make_shared<ProcessItem>();
    second->process_id = 2;
    second->parent_process_id = 1;
    second->start_time = MakeFileTime(200);

    auto roots = ProcessSnapshotService::BuildProcessTree({first, second});

    Assert::AreEqual(2ULL, roots.size());
    Assert::IsTrue(first->children.empty());
    Assert::IsTrue(second->children.empty());
  }

  TEST_METHOD(SetPriority_ShouldRejectMismatchedStartTime) {
    ProcessItem current_process;
    current_process.process_id = GetCurrentProcessId();

    FILETIME creation_time{};
    FILETIME exit_time{};
    FILETIME kernel_time{};
    FILETIME user_time{};
    Assert::IsTrue(GetProcessTimes(GetCurrentProcess(), &creation_time, &exit_time,
                                   &kernel_time, &user_time) != FALSE);
    current_process.start_time = creation_time;

    DWORD priority = GetPriorityClass(GetCurrentProcess());
    Assert::AreNotEqual(0UL, priority);
    Assert::IsTrue(ProcessSnapshotService::SetPriority(
        current_process, static_cast<ProcessPriorityClass>(priority)));

    ULARGE_INTEGER wrong_time{};
    wrong_time.LowPart = creation_time.dwLowDateTime;
    wrong_time.HighPart = creation_time.dwHighDateTime;
    ++wrong_time.QuadPart;
    current_process.start_time = FILETIME{wrong_time.LowPart, wrong_time.HighPart};

    Assert::IsFalse(ProcessSnapshotService::SetPriority(
        current_process, static_cast<ProcessPriorityClass>(priority)));
  }

  TEST_METHOD(FormatBytes_ShouldFormatProperly) {
    Assert::AreEqual(std::wstring(L"0 K"), ProcessItem::FormatBytes(0));
    Assert::AreEqual(std::wstring(L"512 K"), ProcessItem::FormatBytes(512 * 1024));
    Assert::AreEqual(std::wstring(L"1,536 K"), ProcessItem::FormatBytes(static_cast<uint64_t>(1.5 * 1024 * 1024)));
    Assert::AreEqual(std::wstring(L"2,621,440 K"), ProcessItem::FormatBytes(static_cast<uint64_t>(2.5 * 1024 * 1024 * 1024)));

    Assert::AreEqual(std::wstring(L"+512 K"), ProcessItem::FormatDeltaBytes(512 * 1024));
    Assert::AreEqual(std::wstring(L"-1,536 K"), ProcessItem::FormatDeltaBytes(static_cast<int64_t>(-1.5 * 1024 * 1024)));
  }
};

TEST_CLASS(SettingsAndMonitorTests) {
 public:
  TEST_METHOD(Columns_ShouldExposeOnlyImplementedColumns) {
    auto columns = ProcessColumnInfo::GetDefaultColumns();
    Assert::AreEqual(36ULL, columns.size());

    bool found_name = false, found_pid = false, found_cpu = false;
    bool found_cmd = false, found_dpi = false;
    bool found_priv_ws = false, found_peak_ws = false, found_io_read = false, found_elevated = false;
    bool found_unimplemented = false;

    for (const auto& c : columns) {
      if (c.id == ProcessColumnId::kName) found_name = true;
      if (c.id == ProcessColumnId::kPid) found_pid = true;
      if (c.id == ProcessColumnId::kCpu) found_cpu = true;
      if (c.id == ProcessColumnId::kCommandLine) found_cmd = true;
      if (c.id == ProcessColumnId::kDpiAwareness) found_dpi = true;
      if (c.id == ProcessColumnId::kPrivateWorkingSet) found_priv_ws = true;
      if (c.id == ProcessColumnId::kPeakWorkingSet) found_peak_ws = true;
      if (c.id == ProcessColumnId::kIoReadCount) found_io_read = true;
      if (c.id == ProcessColumnId::kElevated) found_elevated = true;
      if (c.id == ProcessColumnId::kGpuUsage ||
          c.id == ProcessColumnId::kGpuEngine ||
          c.id == ProcessColumnId::kDedicatedGpuMemory ||
          c.id == ProcessColumnId::kSharedGpuMemory ||
          c.id == ProcessColumnId::kEnterpriseContext) {
        found_unimplemented = true;
      }
    }

    Assert::IsTrue(found_name);
    Assert::IsTrue(found_pid);
    Assert::IsTrue(found_cpu);
    Assert::IsTrue(found_cmd);
    Assert::IsTrue(found_dpi);
    Assert::IsTrue(found_priv_ws);
    Assert::IsTrue(found_peak_ws);
    Assert::IsTrue(found_io_read);
    Assert::IsTrue(found_elevated);
    Assert::IsFalse(found_unimplemented);
  }

  TEST_METHOD(MonitorRule_ProcessMatching) {
    ProcessItem item;
    item.name = L"chrome.exe";
    item.process_id = 12345;

    // 1. Process Name Exact
    MonitorRule r1;
    r1.match_target = ProcessMatchTarget::kProcessName;
    r1.match_type = ProcessMatchType::kExact;
    r1.target_pattern = L"CHROME.EXE"; // Case-insensitive
    Assert::IsTrue(r1.MatchesProcess(item));

    r1.target_pattern = L"notepad.exe";
    Assert::IsFalse(r1.MatchesProcess(item));

    // 2. Process Name Contains
    MonitorRule r2;
    r2.match_target = ProcessMatchTarget::kProcessName;
    r2.match_type = ProcessMatchType::kContains;
    r2.target_pattern = L"rom";
    Assert::IsTrue(r2.MatchesProcess(item));

    // 3. Process Name StartsWith
    MonitorRule r3;
    r3.match_target = ProcessMatchTarget::kProcessName;
    r3.match_type = ProcessMatchType::kStartsWith;
    r3.target_pattern = L"chr";
    Assert::IsTrue(r3.MatchesProcess(item));
    r3.target_pattern = L"ome";
    Assert::IsFalse(r3.MatchesProcess(item));

    // 4. Process Name EndsWith
    MonitorRule r4;
    r4.match_target = ProcessMatchTarget::kProcessName;
    r4.match_type = ProcessMatchType::kEndsWith;
    r4.target_pattern = L".EXE";
    Assert::IsTrue(r4.MatchesProcess(item));

    // 5. PID Match
    MonitorRule r5;
    r5.match_target = ProcessMatchTarget::kPid;
    r5.match_type = ProcessMatchType::kExact;
    r5.target_pattern = L"12345";
    Assert::IsTrue(r5.MatchesProcess(item));
    r5.target_pattern = L"99999";
    Assert::IsFalse(r5.MatchesProcess(item));
  }

  TEST_METHOD(MonitorRule_ConditionEvaluation) {
    ProcessItem item;
    item.name = L"svchost.exe";
    item.process_id = 2000;
    item.cpu_percent = 85.5;
    item.cpu_percent_available = true;
    item.working_set = 1024ULL * 1024 * 600; // 600MB
    item.thread_count = 120;

    // Rule 1: AND condition (CPU >= 80% && WorkingSet >= 500MB)
    MonitorRule r1;
    r1.name = L"高負荷プロセス";
    r1.match_target = ProcessMatchTarget::kProcessName;
    r1.match_type = ProcessMatchType::kContains;
    r1.target_pattern = L"svchost";
    r1.logical_op = LogicalOperator::kAnd;
    r1.level = EventLevel::kCritical;

    MonitorCondition c1;
    c1.column_id = ProcessColumnId::kCpu;
    c1.op = ComparisonOperator::kGreaterThanOrEqual;
    c1.numeric_value = 80.0;
    r1.conditions.push_back(c1);

    MonitorCondition c2;
    c2.column_id = ProcessColumnId::kWorkingSet;
    c2.op = ComparisonOperator::kGreaterThanOrEqual;
    c2.numeric_value = 1024.0 * 1024.0 * 500.0;
    r1.conditions.push_back(c2);

    std::wstring reason;
    Assert::IsTrue(r1.Evaluate(item, &reason));
    Assert::IsFalse(reason.empty());

    // Fail case for AND: CPU drops below threshold
    item.cpu_percent = 50.0;
    Assert::IsFalse(r1.Evaluate(item, &reason));

    // Rule 2: OR condition (CPU >= 80% || Threads > 100)
    MonitorRule r2;
    r2.logical_op = LogicalOperator::kOr;
    r2.conditions = {c1};
    MonitorCondition c3;
    c3.column_id = ProcessColumnId::kThreads;
    c3.op = ComparisonOperator::kGreaterThan;
    c3.numeric_value = 100;
    r2.conditions.push_back(c3);

    // Even with CPU=50%, Threads=120 > 100 should pass
    Assert::IsTrue(r2.Evaluate(item, &reason));
  }

  TEST_METHOD(MonitorCondition_FormatsSignedWorkingSetDelta) {
    ProcessItem item;
    MonitorCondition condition;
    condition.column_id = ProcessColumnId::kWorkingSetDelta;
    condition.op = ComparisonOperator::kLessThanOrEqual;
    condition.numeric_value = -1024;
    item.working_set_delta = -2048;
    std::wstring detail;
    Assert::IsTrue(condition.Evaluate(item, &detail));
    Assert::IsTrue(detail.find(L"-2 K (<= -1 K)") != std::wstring::npos);
    Assert::IsTrue(condition.ToString().find(L"<= -1 K") != std::wstring::npos);
    item.working_set_delta = std::numeric_limits<int64_t>::min();
    Assert::IsTrue(condition.Evaluate(item, &detail));
    Assert::IsTrue(detail.find(L"-9,007,199,254,740,992 K") != std::wstring::npos);
  }

  TEST_METHOD(MonitorRule_NumericColumns_AndKiBBytesCondition) {
    const auto& numeric_cols = MonitorRule::GetNumericRuleColumnIds();
    Assert::IsTrue(numeric_cols.size() >= 20);

    // Verify IsBytesColumn
    Assert::IsTrue(MonitorRule::IsBytesColumn(ProcessColumnId::kWorkingSet));
    Assert::IsTrue(MonitorRule::IsBytesColumn(ProcessColumnId::kCommitSize));
    Assert::IsTrue(MonitorRule::IsBytesColumn(ProcessColumnId::kPrivateWorkingSet));
    Assert::IsTrue(MonitorRule::IsBytesColumn(ProcessColumnId::kDedicatedGpuMemory));
    Assert::IsFalse(MonitorRule::IsBytesColumn(ProcessColumnId::kCpu));
    Assert::IsFalse(MonitorRule::IsBytesColumn(ProcessColumnId::kThreads));
    Assert::IsFalse(MonitorRule::IsBytesColumn(ProcessColumnId::kHandles));

    // Verify KiB (K) unit evaluation:
    // 50,000 KiB = 51,200,000 Bytes
    MonitorCondition cond;
    cond.column_id = ProcessColumnId::kWorkingSet;
    cond.op = ComparisonOperator::kGreaterThan;
    cond.numeric_value = 50000.0 * 1024.0; // 50,000 KiB in Bytes

    ProcessItem item;
    item.working_set = 60000ULL * 1024; // 60,000 KiB -> should pass
    Assert::IsTrue(cond.Evaluate(item));

    item.working_set = 40000ULL * 1024; // 40,000 KiB -> should fail
    Assert::IsFalse(cond.Evaluate(item));
  }

  TEST_METHOD(ProcessRefresh_ShouldCollectForEnabledRulesWithProcessListHidden) {
    AppSettings settings;
    settings.columns.clear();
    settings.display_filter_enabled = true;
    settings.display_filter_condition.column_id = ProcessColumnId::kBasePriority;
    Assert::IsFalse(settings.GetProcessSnapshotOptions(false).has_value());

    MonitorRule rule;
    rule.notify_if_not_found = true;
    settings.monitor_rules.push_back(rule);
    // An absence-only rule still needs a snapshot, even without metric columns.
    auto hidden = settings.GetProcessSnapshotOptions(false);
    Assert::IsTrue(hidden.has_value());
    Assert::IsFalse(hidden->query_priority);

    MonitorCondition condition;
    condition.column_id = ProcessColumnId::kGdiObjects;
    settings.monitor_rules.front().conditions.push_back(condition);
    hidden = settings.GetProcessSnapshotOptions(false);
    Assert::IsTrue(hidden.has_value() && hidden->query_gdi_objects);
    const auto visible = settings.GetProcessSnapshotOptions(true);
    Assert::IsTrue(visible.has_value() && visible->query_priority &&
                   visible->query_gdi_objects);

    settings.monitor_rules.front().enabled = false;
    Assert::IsFalse(settings.GetProcessSnapshotOptions(false).has_value());
    const auto display_only = settings.GetProcessSnapshotOptions(true);
    Assert::IsTrue(display_only.has_value() && !display_only->query_gdi_objects);
  }

  TEST_METHOD(MonitorRule_ShouldKeepOtherConditionsAndLogicWhenEditingFirst) {
    MonitorRule rule;
    rule.logical_op = LogicalOperator::kOr;
    MonitorCondition first;
    MonitorCondition second;
    second.column_id = ProcessColumnId::kWorkingSet;
    second.numeric_value = 1024;
    rule.conditions = {first, second};

    first.numeric_value = 50;
    rule.SetFirstCondition(first);

    Assert::IsTrue(rule.logical_op == LogicalOperator::kOr);
    Assert::AreEqual(static_cast<size_t>(2), rule.conditions.size());
    Assert::AreEqual(50.0, rule.conditions.front().numeric_value);
    Assert::IsTrue(rule.conditions.back().column_id == ProcessColumnId::kWorkingSet);
    Assert::AreEqual(1024.0, rule.conditions.back().numeric_value);
  }

  TEST_METHOD(MonitorRule_ShouldRequireCompleteFiniteThresholdInput) {
    const auto cpu = ProcessColumnId::kCpu;
    Assert::IsFalse(MonitorRule::ParseNumericThreshold(L"", cpu).has_value());
    Assert::IsFalse(MonitorRule::ParseNumericThreshold(L"   ", cpu).has_value());
    Assert::IsFalse(MonitorRule::ParseNumericThreshold(L"25xyz", cpu).has_value());
    Assert::IsFalse(MonitorRule::ParseNumericThreshold(L"nan", cpu).has_value());
    Assert::IsFalse(MonitorRule::ParseNumericThreshold(L"1e999", cpu).has_value());
    Assert::IsFalse(MonitorRule::ParseNumericThreshold(
        L"1e307", ProcessColumnId::kWorkingSet).has_value());
    Assert::AreEqual(0.0, MonitorRule::ParseNumericThreshold(L" 0 ", cpu).value());
    Assert::AreEqual(-1536.0, MonitorRule::ParseNumericThreshold(
        L"-1.5", ProcessColumnId::kWorkingSetDelta).value());
  }

  TEST_METHOD(MonitorService_MonitoringAndCooldown) {
    MonitorService service;

    MonitorRule rule;
    rule.name = L"メモリ警告";
    rule.match_target = ProcessMatchTarget::kProcessName;
    rule.match_type = ProcessMatchType::kContains;
    rule.target_pattern = L"test";
    rule.level = EventLevel::kWarning;
    rule.cooldown_seconds = 10;

    MonitorCondition cond;
    cond.column_id = ProcessColumnId::kWorkingSet;
    cond.op = ComparisonOperator::kGreaterThanOrEqual;
    cond.numeric_value = 1024.0 * 1024.0 * 100.0; // 100MB
    rule.conditions.push_back(cond);

    service.SetRules({rule});

    auto proc1 = std::make_shared<ProcessItem>();
    proc1->name = L"test_app.exe";
    proc1->process_id = 4567;
    proc1->working_set = 1024ULL * 1024 * 150; // 150MB

    std::vector<std::shared_ptr<ProcessItem>> procs = {proc1};

    // 1st Check: Should trigger 1 event
    auto events1 = service.CheckProcesses(procs);
    Assert::AreEqual(1ULL, events1.size());
    Assert::AreEqual(std::wstring(L"test_app.exe"), events1[0].process_name);
    Assert::AreEqual(EventLevel::kWarning, events1[0].level);

    // 2nd Check immediate: Should be suppressed by cooldown (0 events)
    auto events2 = service.CheckProcesses(procs);
    Assert::AreEqual(0ULL, events2.size());
  }

  TEST_METHOD(MonitorService_NotifyIfNotFound) {
    MonitorService service;

    MonitorRule rule;
    rule.id = L"rule_deadman";
    rule.name = L"死活監視テスト";
    rule.match_target = ProcessMatchTarget::kProcessName;
    rule.match_type = ProcessMatchType::kExact;
    rule.target_pattern = L"important_service.exe";
    rule.level = EventLevel::kCritical;
    rule.notify_if_not_found = true;
    rule.cooldown_seconds = 10;

    service.SetRules({rule});

    // Case 1: Process list does NOT contain important_service.exe
    auto proc_other = std::make_shared<ProcessItem>();
    proc_other->name = L"explorer.exe";
    proc_other->process_id = 1234;

    std::vector<std::shared_ptr<ProcessItem>> procs_without = {proc_other};

    auto events1 = service.CheckProcesses(procs_without);
    Assert::AreEqual(1ULL, events1.size());
    Assert::AreEqual(std::wstring(L"important_service.exe"), events1[0].process_name);
    Assert::AreEqual(EventLevel::kCritical, events1[0].level);

    // Immediate re-check: cooldown should suppress duplicate alert
    auto events2 = service.CheckProcesses(procs_without);
    Assert::AreEqual(0ULL, events2.size());

    // Case 2: Process list DOES contain important_service.exe
    auto proc_target = std::make_shared<ProcessItem>();
    proc_target->name = L"important_service.exe";
    proc_target->process_id = 9999;

    std::vector<std::shared_ptr<ProcessItem>> procs_with = {proc_other, proc_target};
    auto events3 = service.CheckProcesses(procs_with);
    // Process exists, and no resource conditions violated -> 0 events
    Assert::AreEqual(0ULL, events3.size());
  }

  TEST_METHOD(JsonHelper_ParsingAndSerialization) {
    std::wstring sample_json = LR"({
  "Name": "LiteProcManager",
  "Version": 2,
  "Active": true,
  "Threshold": 85.5,
  "Items": ["apple", "banana", "日本語テスト"],
  "Nested": {
    "Key": "Value"
  }
})";

    JsonValue val = JsonValue::Parse(sample_json);
    Assert::IsTrue(val.is_object());
    Assert::AreEqual(std::wstring(L"LiteProcManager"), val[L"Name"].as_string());
    Assert::AreEqual(2, val[L"Version"].as_int());
    Assert::IsTrue(val[L"Active"].as_bool());
    Assert::AreEqual(85.5, val[L"Threshold"].as_double());
    Assert::IsTrue(val[L"Items"].is_array());
    Assert::AreEqual(3ULL, val[L"Items"].as_array().size());
    Assert::AreEqual(std::wstring(L"日本語テスト"), val[L"Items"].as_array()[2].as_string());
    Assert::AreEqual(std::wstring(L"Value"), val[L"Nested"][L"Key"].as_string());

    // Serialize and re-parse
    std::wstring serialized = val.Serialize(2);
    JsonValue val2 = JsonValue::Parse(serialized);
    Assert::IsTrue(val2.is_object());
    Assert::AreEqual(std::wstring(L"LiteProcManager"), val2[L"Name"].as_string());
    Assert::AreEqual(std::wstring(L"日本語テスト"), val2[L"Items"].as_array()[2].as_string());
  }

  TEST_METHOD(JsonHelper_ShouldEnforceStandardJsonSyntax) {
    const std::vector<std::wstring> invalid_json = {
        L"{\"value\": 1} trailing",
        L"{\"value\": 1",
        L"\"unterminated",
        L"{\"value\": 1,}",
        L"[1,,2]",
        L"\"\\q\"",
        L"\"line\nbreak\"",
        L"{\"duplicate\": 1, \"duplicate\": 2}",
        L"01",
        L"1.",
        L"1e",
    };

    for (const auto& input : invalid_json) {
      JsonValue parsed;
      std::wstring error;
      Assert::IsFalse(JsonValue::TryParse(input, &parsed, &error),
                      input.c_str());
      Assert::IsFalse(error.empty(), input.c_str());
    }

    JsonValue unicode;
    Assert::IsTrue(JsonValue::TryParse(
        L"\"\\u65e5\\u672c\\ud83d\\ude00\"", &unicode));
    Assert::AreEqual(std::wstring(L"日本😀"), unicode.as_string());

    JsonValue scalar;
    Assert::IsTrue(JsonValue::TryParse(L"42", &scalar));
    Assert::AreEqual(42, scalar.as_int());

    JsonValue maximum_integer;
    Assert::IsTrue(JsonValue::TryParse(
        L"18446744073709551615", &maximum_integer));
    Assert::AreEqual(std::wstring(L"18446744073709551615"),
                     maximum_integer.Serialize(0));

    JsonValue non_finite(std::numeric_limits<double>::infinity());
    Assert::AreEqual(std::wstring(L"null"), non_finite.Serialize(0));
  }

  TEST_METHOD(JsonHelper_ShouldRejectExcessiveNestingAndInputSize) {
    std::wstring nested(129, L'[');
    nested += L"0";
    nested.append(129, L']');

    JsonValue parsed;
    std::wstring error;
    Assert::IsFalse(JsonValue::TryParse(nested, &parsed, &error));
    Assert::IsFalse(error.empty());

    std::wstring oversized = L"\"";
    oversized.append(4 * 1024 * 1024, L'a');
    oversized += L"\"";
    error.clear();
    Assert::IsFalse(JsonValue::TryParse(oversized, &parsed, &error));
    Assert::IsFalse(error.empty());
  }

  TEST_METHOD(AppSettings_JsonSaveAndLoad) {
    std::wstring test_settings_path = L"Test_LPMSettings.json";
    std::wstring test_rules_path = L"Test_LPMMonitorRules.json";

    DeleteFileW(test_settings_path.c_str());
    DeleteFileW(test_rules_path.c_str());

    AppSettings settings;
    Assert::AreEqual(AppTheme::kLight, settings.theme);
    settings.theme = AppTheme::kDark;
    settings.list_font_name = L"Segoe UI";
    settings.list_font_size = 10;
    settings.ui_font_name = L"Meiryo";
    settings.ui_font_size = 11;
    settings.refresh_interval_seconds = 5;
    settings.always_on_top = true;

    MonitorRule rule;
    rule.id = L"test_rule_1";
    rule.name = L"テスト高負荷監視";
    rule.level = EventLevel::kCritical;
    rule.cooldown_seconds = 45;

    MonitorCondition cond;
    cond.column_id = ProcessColumnId::kCpu;
    cond.op = ComparisonOperator::kGreaterThanOrEqual;
    cond.numeric_value = 90.0;
    rule.conditions.push_back(cond);

    settings.monitor_rules.push_back(rule);
    settings.excluded_processes = {L"Memory Compression", L"Secure System", L"CustomProc.exe"};

    settings.SaveSettingsTo(test_settings_path);
    Assert::IsTrue(settings.SaveMonitorRulesTo(test_rules_path));

    AppSettings loaded = AppSettings::LoadFrom(test_settings_path, test_rules_path);
    Assert::AreEqual(AppTheme::kDark, loaded.theme);
    Assert::AreEqual(std::wstring(L"Segoe UI"), loaded.list_font_name);
    Assert::AreEqual(10, loaded.list_font_size);
    Assert::AreEqual(std::wstring(L"Meiryo"), loaded.ui_font_name);
    Assert::AreEqual(11, loaded.ui_font_size);
    Assert::AreEqual(5, loaded.refresh_interval_seconds);
    Assert::IsTrue(loaded.always_on_top);

    // Verify excluded processes
    Assert::AreEqual(3ULL, loaded.excluded_processes.size());
    Assert::AreEqual(std::wstring(L"Memory Compression"), loaded.excluded_processes[0]);
    Assert::AreEqual(std::wstring(L"Secure System"), loaded.excluded_processes[1]);
    Assert::AreEqual(std::wstring(L"CustomProc.exe"), loaded.excluded_processes[2]);

    bool found_rule = false;
    for (const auto& r : loaded.monitor_rules) {
      if (r.id == L"test_rule_1") {
        found_rule = true;
        Assert::AreEqual(std::wstring(L"テスト高負荷監視"), r.name);
        Assert::AreEqual(EventLevel::kCritical, r.level);
        Assert::AreEqual(45, r.cooldown_seconds);
        Assert::AreEqual(1ULL, r.conditions.size());
        Assert::AreEqual(90.0, r.conditions[0].numeric_value);
        break;
      }
    }
    Assert::IsTrue(found_rule);

    // Saving to an existing file must atomically replace its contents.
    settings.refresh_interval_seconds = 17;
    settings.display_filter_enabled = true;
    settings.display_filter_condition.column_id = ProcessColumnId::kName;
    settings.display_filter_condition.op = ComparisonOperator::kEqual;
    settings.display_filter_condition.string_value = L"日本語フィルター";
    settings.SaveSettingsTo(test_settings_path);

    AppSettings replaced = AppSettings::LoadFrom(test_settings_path, test_rules_path);
    Assert::AreEqual(17, replaced.refresh_interval_seconds);
    Assert::IsTrue(replaced.display_filter_enabled);
    Assert::IsTrue(replaced.display_filter_condition.op ==
                   ComparisonOperator::kEqual);
    Assert::AreEqual(std::wstring(L"日本語フィルター"),
                     replaced.display_filter_condition.string_value);

    WIN32_FIND_DATAW find_data{};
    HANDLE temporary_file = FindFirstFileW(
        (test_settings_path + L".tmp.*").c_str(), &find_data);
    Assert::AreEqual(INVALID_HANDLE_VALUE, temporary_file);
    if (temporary_file != INVALID_HANDLE_VALUE) {
      FindClose(temporary_file);
    }

    DeleteFileW(test_settings_path.c_str());
    DeleteFileW(test_rules_path.c_str());
  }
};

TEST_CLASS(LanguageManagerTests) {
 public:
  TEST_METHOD(LanguageManager_JapaneseAndEnglishStrings) {
    LanguageManager::SetLanguage(AppLanguage::kJapanese);
    Assert::IsTrue(LanguageManager::IsJapanese());
    Assert::AreEqual(std::wstring(L"LiteProcManager"), std::wstring(LanguageManager::GetString(StringId::kAppTitle)));
    Assert::AreEqual(std::wstring(L"名前"), LanguageManager::GetColumnHeaderText(ProcessColumnId::kName));
    Assert::AreEqual(std::wstring(L"CPU"), LanguageManager::GetColumnHeaderText(ProcessColumnId::kCpu));
    Assert::AreEqual(std::wstring(L"完全一致"), MonitorRule::MatchTypeToString(ProcessMatchType::kExact));
    Assert::AreEqual(std::wstring(L"部分一致"), MonitorRule::MatchTypeToString(ProcessMatchType::kContains));
    Assert::AreEqual(std::wstring(L"前方一致"), MonitorRule::MatchTypeToString(ProcessMatchType::kStartsWith));
    Assert::AreEqual(std::wstring(L"後方一致"), MonitorRule::MatchTypeToString(ProcessMatchType::kEndsWith));
    Assert::AreEqual(std::wstring(L"異常"), MonitorRule::EventLevelToString(EventLevel::kCritical));
    Assert::AreEqual(std::wstring(L"警告"), MonitorRule::EventLevelToString(EventLevel::kWarning));
    Assert::AreEqual(std::wstring(L"含む"), MonitorRule::OperatorToString(ComparisonOperator::kContains));

    ProcessItem proc_ja;
    proc_ja.priority = ProcessPriorityClass::kHigh;
    Assert::AreEqual(std::wstring(L"高"), proc_ja.GetFormattedPriority());
    Assert::AreEqual(std::wstring(L"上へ"), std::wstring(LanguageManager::GetString(StringId::kBtnMoveUp)));
    Assert::AreEqual(std::wstring(L"下へ"), std::wstring(LanguageManager::GetString(StringId::kBtnMoveDown)));
    Assert::AreEqual(std::wstring(L"デフォルト"), std::wstring(LanguageManager::GetString(StringId::kBtnDefault)));
    Assert::AreEqual(std::wstring(L"プロセスの終了 (Delete)"), std::wstring(LanguageManager::GetString(StringId::kTooltipEndProcess)));
    Assert::AreEqual(std::wstring(L"ファイル(&F)"), std::wstring(LanguageManager::GetString(StringId::kMenuFile)));
    Assert::AreEqual(std::wstring(L"🔍 検索:"), std::wstring(LanguageManager::GetString(StringId::kLabelSearch)));
    Assert::AreEqual(std::wstring(L"更新頻度:"), std::wstring(LanguageManager::GetString(StringId::kLabelInterval)));
    Assert::AreEqual(std::wstring(L"一時停止"), std::wstring(LanguageManager::GetString(StringId::kIntervalPause)));
    Assert::AreEqual(std::wstring(L"ライト (Light)"), std::wstring(LanguageManager::GetString(StringId::kThemeLight)));
    Assert::AreEqual(std::wstring(L"ダーク (Dark)"), std::wstring(LanguageManager::GetString(StringId::kThemeDark)));
    Assert::AreEqual(std::wstring(L"メモリ (ワーキングセット)"), LanguageManager::GetColumnHeaderText(ProcessColumnId::kWorkingSet));
    Assert::AreEqual(std::wstring(L"含む"), std::wstring(LanguageManager::GetString(StringId::kOpContains)));
    Assert::AreEqual(std::wstring(L"LiteProcManagerを終了しますか？"), std::wstring(LanguageManager::GetString(StringId::kMsgConfirmExit)));
    Assert::AreEqual(
        std::wstring(L"アプリケーションを再起動できませんでした。現在のプロセスは実行を継続します。"),
        std::wstring(LanguageManager::GetString(StringId::kMsgRestartFailed)));
    Assert::AreEqual(std::wstring(L"追加"), std::wstring(LanguageManager::GetString(StringId::kBtnAdd)));
    Assert::AreEqual(std::wstring(L"削除"), std::wstring(LanguageManager::GetString(StringId::kBtnRemove)));
    Assert::AreEqual(std::wstring(L"削除"), std::wstring(LanguageManager::GetString(StringId::kBtnDelete)));
    Assert::AreEqual(std::wstring(L"ファイルへ出力 (JSON)(&F)..."),
                     std::wstring(LanguageManager::GetString(
                         StringId::kMenuExportJson)));
    Assert::AreEqual(std::wstring(L"TSV ファイル (*.tsv)"),
                     std::wstring(LanguageManager::GetString(
                         StringId::kFileFilterTsv)));
    Assert::AreEqual(
        std::wstring(
            L"このプロセスに関連付けられたサービスは見つかりませんでした。"),
        std::wstring(LanguageManager::GetString(
            StringId::kMsgNoRelatedServices)));
    Assert::AreEqual(
        std::wstring(L"サービスの停止に失敗しました:"),
        std::wstring(LanguageManager::GetString(
            StringId::kMsgServiceStopFailed)));
    Assert::AreEqual(
        std::wstring(L"監視ルール"),
        std::wstring(LanguageManager::GetString(
            StringId::kDefaultMonitorRuleName)));

    LanguageManager::SetLanguage(AppLanguage::kEnglish);
    Assert::IsFalse(LanguageManager::IsJapanese());
    Assert::AreEqual(std::wstring(L"LiteProcManager"), std::wstring(LanguageManager::GetString(StringId::kAppTitle)));
    Assert::AreEqual(std::wstring(L"Name"), LanguageManager::GetColumnHeaderText(ProcessColumnId::kName));
    Assert::AreEqual(std::wstring(L"CPU"), LanguageManager::GetColumnHeaderText(ProcessColumnId::kCpu));
    Assert::AreEqual(std::wstring(L"Memory (Working Set)"), LanguageManager::GetColumnHeaderText(ProcessColumnId::kWorkingSet));
    Assert::AreEqual(std::wstring(L"Contains"), std::wstring(LanguageManager::GetString(StringId::kOpContains)));
    Assert::AreEqual(std::wstring(L"Export JSON to &File..."),
                     std::wstring(LanguageManager::GetString(
                         StringId::kMenuExportJson)));
    Assert::AreEqual(std::wstring(L"Do you want to exit LiteProcManager?"), std::wstring(LanguageManager::GetString(StringId::kMsgConfirmExit)));
    Assert::AreEqual(
        std::wstring(L"Failed to restart the application. The current process will continue running."),
        std::wstring(LanguageManager::GetString(StringId::kMsgRestartFailed)));
    Assert::AreEqual(std::wstring(L"Exact Match"), MonitorRule::MatchTypeToString(ProcessMatchType::kExact));
    Assert::AreEqual(std::wstring(L"Contains"), MonitorRule::MatchTypeToString(ProcessMatchType::kContains));
    Assert::AreEqual(std::wstring(L"Starts With"), MonitorRule::MatchTypeToString(ProcessMatchType::kStartsWith));
    Assert::AreEqual(std::wstring(L"Ends With"), MonitorRule::MatchTypeToString(ProcessMatchType::kEndsWith));
    Assert::AreEqual(std::wstring(L"Critical"), MonitorRule::EventLevelToString(EventLevel::kCritical));
    Assert::AreEqual(std::wstring(L"Warning"), MonitorRule::EventLevelToString(EventLevel::kWarning));
    Assert::AreEqual(std::wstring(L"Contains"), MonitorRule::OperatorToString(ComparisonOperator::kContains));

    ProcessItem proc_en;
    proc_en.priority = ProcessPriorityClass::kHigh;
    Assert::AreEqual(std::wstring(L"High"), proc_en.GetFormattedPriority());
    Assert::AreEqual(std::wstring(L"Move Up"), std::wstring(LanguageManager::GetString(StringId::kBtnMoveUp)));
    Assert::AreEqual(std::wstring(L"Move Down"), std::wstring(LanguageManager::GetString(StringId::kBtnMoveDown)));
    Assert::AreEqual(std::wstring(L"Default"), std::wstring(LanguageManager::GetString(StringId::kBtnDefault)));
    Assert::AreEqual(std::wstring(L"Add"), std::wstring(LanguageManager::GetString(StringId::kBtnAdd)));
    Assert::AreEqual(std::wstring(L"Remove"), std::wstring(LanguageManager::GetString(StringId::kBtnRemove)));
    Assert::AreEqual(std::wstring(L"Remove"), std::wstring(LanguageManager::GetString(StringId::kBtnDelete)));
    Assert::AreEqual(std::wstring(L"Start automatically with Windows(&A)"), std::wstring(LanguageManager::GetString(StringId::kLabelAutoStart)));
    Assert::AreEqual(std::wstring(L"End Process (Delete)"), std::wstring(LanguageManager::GetString(StringId::kTooltipEndProcess)));
    Assert::AreEqual(std::wstring(L"&File"), std::wstring(LanguageManager::GetString(StringId::kMenuFile)));
    Assert::AreEqual(std::wstring(L"🔍 Search:"), std::wstring(LanguageManager::GetString(StringId::kLabelSearch)));
    Assert::AreEqual(std::wstring(L"Interval:"), std::wstring(LanguageManager::GetString(StringId::kLabelInterval)));
    Assert::AreEqual(std::wstring(L"Pause"), std::wstring(LanguageManager::GetString(StringId::kIntervalPause)));
    Assert::AreEqual(std::wstring(L"Light"), std::wstring(LanguageManager::GetString(StringId::kThemeLight)));
    Assert::AreEqual(std::wstring(L"Dark"), std::wstring(LanguageManager::GetString(StringId::kThemeDark)));
    Assert::AreEqual(std::wstring(L"sec"), std::wstring(LanguageManager::GetString(StringId::kSecondsUnit)));
    Assert::AreEqual(
        std::wstring(L"No services associated with this process were found."),
        std::wstring(LanguageManager::GetString(
            StringId::kMsgNoRelatedServices)));
    Assert::AreEqual(
        std::wstring(L"Failed to stop the service:"),
        std::wstring(LanguageManager::GetString(
            StringId::kMsgServiceStopFailed)));
    Assert::AreEqual(
        std::wstring(L"Monitor Rule"),
        std::wstring(LanguageManager::GetString(
            StringId::kDefaultMonitorRuleName)));
  }

  TEST_METHOD(LanguageManager_StringsRemainValidAcrossLanguageChanges) {
    const auto previous_language = LanguageManager::GetConfiguredLanguage();
    LanguageManager::SetLanguage(AppLanguage::kJapanese);
    constexpr auto id = StringId::kDefaultMonitorRuleName;
    const wchar_t* japanese = LanguageManager::GetString(id);
    const std::wstring expected_japanese(japanese);
    LanguageManager::SetLanguage(AppLanguage::kEnglish);
    const wchar_t* english = LanguageManager::GetString(id);
    const std::wstring expected_english(english);
    LanguageManager::SetLanguage(AppLanguage::kJapanese);
    const bool same_japanese = japanese == LanguageManager::GetString(id);
    LanguageManager::SetLanguage(AppLanguage::kEnglish);
    const bool same_english = english == LanguageManager::GetString(id);
    LanguageManager::SetLanguage(previous_language);

    Assert::IsTrue(same_japanese);
    Assert::IsTrue(same_english);
    Assert::IsTrue(expected_japanese != expected_english);
    Assert::AreEqual(expected_japanese, std::wstring(japanese));
    Assert::AreEqual(expected_english, std::wstring(english));
  }

  TEST_METHOD(LanguageManager_AutoDetect) {
    LanguageManager::SetLanguage(AppLanguage::kAuto);
    Assert::AreEqual(static_cast<int>(AppLanguage::kAuto), static_cast<int>(LanguageManager::GetConfiguredLanguage()));
    // In Japanese Windows OS (CodePage 932), IsJapanese() returns true
    if (GetACP() == 932) {
      Assert::IsTrue(LanguageManager::IsJapanese());
    }
  }

  TEST_METHOD(Version_ShouldNotBeEmptyAndFormatCorrectly) {
    std::wstring ver_str = APP_VERSION_STR;
    Assert::IsFalse(ver_str.empty());
    Assert::IsTrue(ver_str.find(L'.') != std::wstring::npos);
  }

  TEST_METHOD(AutoStart_RegistryOperations) {
    constexpr const wchar_t* kTestRootKey = L"Software\\LiteProcManager_UnitTest";
    constexpr const wchar_t* kTestSubkey = L"Software\\LiteProcManager_UnitTest\\Run";
    constexpr const wchar_t* kTestValueName = L"LiteProcManagerTest";

    struct RegistryCleanupGuard {
      const wchar_t* root_key;
      ~RegistryCleanupGuard() {
        RegDeleteTreeW(HKEY_CURRENT_USER, root_key);
      }
    } cleanup{kTestRootKey};

    RegDeleteTreeW(HKEY_CURRENT_USER, kTestRootKey);
    Assert::IsFalse(AppSettings::IsAutoStartConfigured(kTestSubkey, kTestValueName));

    // Enabling auto start writes REG_SZ and reports configured
    Assert::IsTrue(AppSettings::SetAutoStart(true, kTestSubkey, kTestValueName));
    Assert::IsTrue(AppSettings::IsAutoStartConfigured(kTestSubkey, kTestValueName));

    // Disabling auto start removes value
    Assert::IsTrue(AppSettings::SetAutoStart(false, kTestSubkey, kTestValueName));
    Assert::IsFalse(AppSettings::IsAutoStartConfigured(kTestSubkey, kTestValueName));

    // Non-REG_SZ or empty REG_SZ values must be rejected (BUG-05)
    HKEY hkey = nullptr;
    Assert::AreEqual(
        static_cast<LSTATUS>(ERROR_SUCCESS),
        RegCreateKeyExW(HKEY_CURRENT_USER, kTestSubkey, 0, nullptr,
                        REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, nullptr,
                        &hkey, nullptr));
    DWORD dword_val = 1;
    Assert::AreEqual(
        static_cast<LSTATUS>(ERROR_SUCCESS),
        RegSetValueExW(hkey, kTestValueName, 0, REG_DWORD,
                       reinterpret_cast<const BYTE*>(&dword_val),
                       sizeof(dword_val)));
    RegCloseKey(hkey);
    Assert::IsFalse(AppSettings::IsAutoStartConfigured(kTestSubkey, kTestValueName));

    Assert::AreEqual(
        static_cast<LSTATUS>(ERROR_SUCCESS),
        RegCreateKeyExW(HKEY_CURRENT_USER, kTestSubkey, 0, nullptr,
                        REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, nullptr,
                        &hkey, nullptr));
    const wchar_t empty_str[] = L"";
    Assert::AreEqual(
        static_cast<LSTATUS>(ERROR_SUCCESS),
        RegSetValueExW(hkey, kTestValueName, 0, REG_SZ,
                       reinterpret_cast<const BYTE*>(empty_str),
                       sizeof(empty_str)));
    RegCloseKey(hkey);
    Assert::IsFalse(AppSettings::IsAutoStartConfigured(kTestSubkey, kTestValueName));
  }

  TEST_METHOD(ServiceEnumeration_ShouldGrowBufferAndFollowResumeHandle) {
    int call_count = 0;
    EnumServiceStatusPageCallback callback =
        [&call_count](BYTE* buffer, DWORD buffer_size, DWORD* bytes_needed,
                      DWORD* services_returned,
                      DWORD* resume_handle) -> DWORD {
      ++call_count;
      if (call_count == 1) {
        Assert::AreEqual(0UL, *resume_handle);
        *bytes_needed = 128 * 1024;
        *services_returned = 0;
        *resume_handle = 999;  // Ignore because no entry was consumed.
        return ERROR_MORE_DATA;
      }

      Assert::IsTrue(buffer_size >= 128 * 1024);
      auto* status =
          reinterpret_cast<ENUM_SERVICE_STATUS_PROCESSW*>(buffer);
      *status = {};
      if (call_count == 2) {
        Assert::AreEqual(0UL, *resume_handle);
        status->lpServiceName = const_cast<LPWSTR>(L"FirstService");
        status->lpDisplayName = const_cast<LPWSTR>(L"First Service");
        status->ServiceStatusProcess.dwCurrentState = SERVICE_RUNNING;
        status->ServiceStatusProcess.dwProcessId = 101;
        *bytes_needed = 64 * 1024;
        *services_returned = 1;
        *resume_handle = 77;
        return ERROR_MORE_DATA;
      }

      Assert::AreEqual(3, call_count);
      Assert::AreEqual(77UL, *resume_handle);
      status->lpServiceName = const_cast<LPWSTR>(L"SecondService");
      status->lpDisplayName = const_cast<LPWSTR>(L"Second Service");
      status->ServiceStatusProcess.dwCurrentState = SERVICE_STOPPED;
      status->ServiceStatusProcess.dwProcessId = 0;
      *bytes_needed = 0;
      *services_returned = 1;
      *resume_handle = 0;
      return ERROR_SUCCESS;
    };

    std::vector<ServiceStatusRecord> records;
    Assert::IsTrue(
        EnumerateServiceStatusRecords(callback, nullptr, &records));
    Assert::AreEqual(3, call_count);
    Assert::AreEqual(2ULL, records.size());
    Assert::AreEqual(std::wstring(L"FirstService"), records[0].service_name);
    Assert::AreEqual(std::wstring(L"First Service"),
                     records[0].display_name);
    Assert::AreEqual(static_cast<DWORD>(SERVICE_RUNNING), records[0].state);
    Assert::AreEqual(101UL, records[0].pid);
    Assert::AreEqual(std::wstring(L"SecondService"),
                     records[1].service_name);
    Assert::AreEqual(static_cast<DWORD>(SERVICE_STOPPED), records[1].state);
  }

  TEST_METHOD(ServiceEnumeration_ShouldOwnNamesAfterPageBufferReuse) {
    const auto enumerate_page = [](BYTE* buffer, DWORD size, DWORD* needed,
                                   DWORD* returned, DWORD* resume) -> DWORD {
      struct Page {
        ENUM_SERVICE_STATUS_PROCESSW status;
        wchar_t name[32];
        wchar_t display[32];
      } page{};
      Assert::IsTrue(size >= sizeof(page));
      const bool first = *resume == 0;
      wcscpy_s(page.name, first ? L"Alpha" : L"Bravo");
      wcscpy_s(page.display, first ? L"Alpha service" : L"Bravo service");
      auto* destination = reinterpret_cast<Page*>(buffer);
      page.status.lpServiceName = destination->name;
      page.status.lpDisplayName = destination->display;
      std::memcpy(buffer, &page, sizeof(page));
      *needed = 0;
      *returned = 1;
      *resume = first ? 1 : 0;
      return ERROR_SUCCESS;
    };

    std::vector<ServiceStatusRecord> records;
    Assert::IsTrue(EnumerateServiceStatusRecords(enumerate_page, nullptr, &records));
    Assert::AreEqual(size_t{2}, records.size());
    Assert::AreEqual(std::wstring(L"Alpha"), records[0].service_name);
    Assert::AreEqual(std::wstring(L"Alpha service"), records[0].display_name);
    Assert::AreEqual(std::wstring(L"Bravo"), records[1].service_name);
    Assert::AreEqual(std::wstring(L"Bravo service"), records[1].display_name);
  }

  TEST_METHOD(ServiceManagerService_EnumServices_ReturnsItems) {
    ServiceManagerService service;
    auto snapshot = service.GetServicesSnapshot();
    Assert::IsTrue(snapshot.has_value());
    const auto& services = *snapshot;

    // In a typical Windows system, there are at least dozens of services
    Assert::IsTrue(services.size() > 10);

    // Look for well-known services (RpcSs, EventLog, etc.)
    bool found_rpcss = false;
    for (const auto& s : services) {
      Assert::IsFalse(s->service_name.empty());
      if (_wcsicmp(s->service_name.c_str(), L"RpcSs") == 0) {
        found_rpcss = true;
        Assert::IsFalse(s->display_name.empty());
        Assert::AreEqual(static_cast<DWORD>(SERVICE_RUNNING), s->state);
        Assert::IsTrue(s->start_type == static_cast<DWORD>(SERVICE_AUTO_START));
        break;
      }
    }
    Assert::IsTrue(found_rpcss);

    auto warm_start = std::chrono::steady_clock::now();
    auto warm_services = service.GetServicesSnapshot();
    auto warm_elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - warm_start);

    Assert::IsTrue(warm_services.has_value());
    Assert::AreEqual(services.size(), warm_services->size());
    Assert::IsTrue(warm_elapsed < std::chrono::milliseconds(500));
  }

  TEST_METHOD(ServiceManagerService_CancelledSnapshotStopsEarly) {
    ServiceManagerService service;
    std::atomic_bool cancellation{true};

    auto services = service.GetServicesSnapshot(&cancellation);

    Assert::IsFalse(services.has_value());
  }

  TEST_METHOD(ServiceItem_UnknownStartupTypeIsDistinctFromManual) {
    ServiceItem item;
    Assert::IsFalse(item.start_type.has_value());
    Assert::AreEqual(std::wstring(LanguageManager::GetString(StringId::kServiceStartTypeUnknown)),
                     item.GetStartTypeString());
    item.start_type = SERVICE_DEMAND_START;
    Assert::AreEqual(std::wstring(LanguageManager::GetString(StringId::kServiceStartTypeManual)),
                     item.GetStartTypeString());
  }

  TEST_METHOD(ServiceItem_StateAndStartTypeStrings_ReturnNonEmpty) {
    ServiceItem item;
    item.service_name = L"TestService";
    item.state = SERVICE_RUNNING;
    item.start_type = SERVICE_AUTO_START;

    std::wstring state_str = item.GetStateString();
    std::wstring start_str = item.GetStartTypeString();

    Assert::IsFalse(state_str.empty());
    Assert::IsFalse(start_str.empty());

    item.state = SERVICE_STOPPED;
    item.start_type = SERVICE_DISABLED;
    Assert::IsFalse(item.GetStateString().empty());
    Assert::IsFalse(item.GetStartTypeString().empty());
  }

  TEST_METHOD(AppSettings_MonitorRulesSaveReportsFailure) {
    AppSettings settings;
    Assert::IsFalse(settings.SaveMonitorRulesTo(L"?:\\monitor-rules.json"));
  }

  TEST_METHOD(AppSettings_RefreshIntervalSeconds_Range0to30_Persists) {
    std::wstring test_settings_path = L"test_interval_settings.json";
    std::wstring test_rules_path = L"test_interval_rules.json";

    // Test with 0 (pause)
    {
      AppSettings settings;
      settings.refresh_interval_seconds = 0;
      settings.SaveSettingsTo(test_settings_path);

      AppSettings loaded = AppSettings::LoadFrom(test_settings_path, test_rules_path);
      Assert::AreEqual(0, loaded.refresh_interval_seconds);
    }

    // Test with arbitrary value (7 sec)
    {
      AppSettings settings;
      settings.refresh_interval_seconds = 7;
      settings.SaveSettingsTo(test_settings_path);

      AppSettings loaded = AppSettings::LoadFrom(test_settings_path, test_rules_path);
      Assert::AreEqual(7, loaded.refresh_interval_seconds);
    }

    // Test with max gauge value (30 sec)
    {
      AppSettings settings;
      settings.refresh_interval_seconds = 30;
      settings.SaveSettingsTo(test_settings_path);

      AppSettings loaded = AppSettings::LoadFrom(test_settings_path, test_rules_path);
      Assert::AreEqual(30, loaded.refresh_interval_seconds);
    }

    DeleteFileW(test_settings_path.c_str());
    DeleteFileW(test_rules_path.c_str());
  }

  TEST_METHOD(MonitorRule_CooldownSeconds_Range1to60) {
    std::wstring test_rules_path = L"test_cooldown_rules.json";

    std::vector<MonitorRule> rules;
    MonitorRule r1;
    r1.id = L"r1";
    r1.name = L"Min Cooldown";
    r1.cooldown_seconds = 1;
    r1.notify_if_not_found = true;

    MonitorRule r2;
    r2.id = L"r2";
    r2.name = L"Max Cooldown";
    r2.cooldown_seconds = 60;
    r2.notify_if_not_found = false;

    rules.push_back(r1);
    rules.push_back(r2);

    AppSettings s;
    s.monitor_rules = rules;
    s.SaveMonitorRulesTo(test_rules_path);

    std::wstring dummy_settings = L"test_dummy_settings.json";
    AppSettings loaded = AppSettings::LoadFrom(dummy_settings, test_rules_path);

    Assert::AreEqual(2ULL, loaded.monitor_rules.size());
    Assert::AreEqual(1, loaded.monitor_rules[0].cooldown_seconds);
    Assert::IsTrue(loaded.monitor_rules[0].notify_if_not_found);
    Assert::AreEqual(60, loaded.monitor_rules[1].cooldown_seconds);
    Assert::IsFalse(loaded.monitor_rules[1].notify_if_not_found);

    DeleteFileW(test_rules_path.c_str());
  }
};

TEST_CLASS(ColumnMenuTests) {
 public:
  TEST_METHOD(ShouldHaveLanguageStringsForHideAndSelectColumns) {
    LanguageManager::SetLanguage(AppLanguage::kJapanese);
    std::wstring ja_hide = LanguageManager::GetString(StringId::kMenuHideColumn);
    std::wstring ja_select = LanguageManager::GetString(StringId::kMenuSelectColumns);
    Assert::IsTrue(ja_hide.find(L"列の非表示") != std::wstring::npos);
    Assert::IsTrue(ja_select.find(L"列の選択") != std::wstring::npos);

    LanguageManager::SetLanguage(AppLanguage::kEnglish);
    std::wstring en_hide = LanguageManager::GetString(StringId::kMenuHideColumn);
    std::wstring en_select = LanguageManager::GetString(StringId::kMenuSelectColumns);
    Assert::IsTrue(en_hide.find(L"Hide Column") != std::wstring::npos);
    Assert::IsTrue(en_select.find(L"Columns") != std::wstring::npos);
  }

  TEST_METHOD(ShouldManageColumnVisibilityCorrectly) {
    auto columns = ProcessColumnInfo::GetDefaultColumns();
    Assert::IsTrue(columns.size() > 1);

    size_t initial_visible = 0;
    for (const auto& col : columns) {
      if (col.visible) initial_visible++;
    }
    Assert::IsTrue(initial_visible > 1);

    // Hide first visible column
    size_t first_visible_idx = 0;
    for (size_t i = 0; i < columns.size(); ++i) {
      if (columns[i].visible) {
        first_visible_idx = i;
        break;
      }
    }

    columns[first_visible_idx].visible = false;
    size_t new_visible = 0;
    for (const auto& col : columns) {
      if (col.visible) new_visible++;
    }
    Assert::AreEqual(initial_visible - 1, new_visible);
  }

  TEST_METHOD(SortIndexFollowsTheColumnThroughVisibilityAndOrderChanges) {
    using Id = ProcessColumnId;
    const std::vector<Id> previous{Id::kName, Id::kPid, Id::kStatus, Id::kUserName,
                                   Id::kCpu, Id::kPrivateWorkingSet};
    const std::vector<Id> without_user{Id::kName, Id::kPid, Id::kStatus, Id::kCpu,
                                       Id::kPrivateWorkingSet};
    const std::vector<Id> moved{Id::kName, Id::kCpu, Id::kPid, Id::kStatus,
                                Id::kPrivateWorkingSet};
    const std::vector<Id> without_cpu{Id::kName, Id::kPid, Id::kStatus,
                                      Id::kPrivateWorkingSet};
    const int cpu_after_hide = ProcessColumnInfo::RemapSortIndex(previous, without_user, 4);
    Assert::AreEqual(3, cpu_after_hide);
    const int cpu_after_move = ProcessColumnInfo::RemapSortIndex(without_user, moved, cpu_after_hide);
    Assert::AreEqual(1, cpu_after_move);
    const int cleared = ProcessColumnInfo::RemapSortIndex(moved, without_cpu, cpu_after_move);
    Assert::AreEqual(-1, cleared);
    Assert::AreEqual(-1, ProcessColumnInfo::RemapSortIndex(without_cpu, previous, cleared));
  }
};

TEST_CLASS(TrayTooltipTests) {
 public:
  TEST_METHOD(ShouldFormatTrayTooltipCorrectly) {
    auto format_tooltip = [](double cpu_usage, uint64_t used_mem, uint64_t total_mem) -> std::wstring {
      double cpu = cpu_usage;
      if (cpu < 0.0) cpu = 0.0;
      if (cpu > 100.0) cpu = 100.0;

      double mem_percent = 0.0;
      if (total_mem > 0) {
        mem_percent = (static_cast<double>(used_mem) * 100.0) / static_cast<double>(total_mem);
        if (mem_percent < 0.0) mem_percent = 0.0;
        if (mem_percent > 100.0) mem_percent = 100.0;
      }

      std::wstring mem_label = LanguageManager::IsJapanese() ? L"メモリ" : L"Memory";
      wchar_t tip[128];
      swprintf_s(tip, L"CPU %.1f%%\n%s %.1f%%", cpu, mem_label.c_str(), mem_percent);
      return tip;
    };

    LanguageManager::SetLanguage(AppLanguage::kJapanese);
    std::wstring tip_ja = format_tooltip(2.5, 560, 1000);
    Assert::AreEqual(std::wstring(L"CPU 2.5%\nメモリ 56.0%"), tip_ja);

    LanguageManager::SetLanguage(AppLanguage::kEnglish);
    std::wstring tip_en = format_tooltip(2.5, 560, 1000);
    Assert::AreEqual(std::wstring(L"CPU 2.5%\nMemory 56.0%"), tip_en);

    // Edge cases: clamp to 0.0-100.0% and 0 total memory
    LanguageManager::SetLanguage(AppLanguage::kJapanese);
    std::wstring tip_zero = format_tooltip(-5.0, 0, 0);
    Assert::AreEqual(std::wstring(L"CPU 0.0%\nメモリ 0.0%"), tip_zero);

    std::wstring tip_max = format_tooltip(150.0, 2000, 1000);
    Assert::AreEqual(std::wstring(L"CPU 100.0%\nメモリ 100.0%"), tip_max);
  }
};

TEST_CLASS(AuditFixRegressionTests) {
 public:
  TEST_METHOD(ServiceControl_DispatchesDelayedCallsForTheCapturedService) {
    struct FakeServiceManager {
      std::promise<void>& entered;
      std::shared_future<void> finish;
      std::optional<ServiceControlAction> action;
      std::wstring name;

      bool Record(ServiceControlAction requested_action,
                  const std::wstring& requested_name, std::wstring* error) {
        action = requested_action;
        name = requested_name;
        entered.set_value();
        finish.wait();
        if (requested_action == ServiceControlAction::kStop) {
          *error = L"Simulated timeout";
          return false;
        }
        return true;
      }

      bool StartServiceByName(const std::wstring& selected, std::wstring* error) {
        return Record(ServiceControlAction::kStart, selected, error);
      }
      bool StopServiceByName(const std::wstring& selected, std::wstring* error) {
        return Record(ServiceControlAction::kStop, selected, error);
      }
      bool RestartServiceByName(const std::wstring& selected, std::wstring* error) {
        return Record(ServiceControlAction::kRestart, selected, error);
      }
    };

    for (const auto action : {ServiceControlAction::kStart, ServiceControlAction::kStop,
                              ServiceControlAction::kRestart}) {
      std::promise<void> entered;
      std::promise<void> finish;
      auto entered_future = entered.get_future();
      FakeServiceManager manager{entered, finish.get_future().share(), std::nullopt, {}};
      std::wstring selected_name = L"OriginalService";
      auto work = std::async(std::launch::async,
                             [&manager, request = ServiceControlRequest{action, selected_name}] {
        return ExecuteServiceControl(manager, request);
      });

      const bool started = entered_future.wait_for(std::chrono::seconds(5)) ==
                           std::future_status::ready;
      selected_name = L"OtherService";
      const bool blocked = work.wait_for(std::chrono::milliseconds(0)) ==
                           std::future_status::timeout;
      finish.set_value();
      const auto result = work.get();

      Assert::IsTrue(started && blocked);
      Assert::IsTrue(manager.action == action);
      Assert::AreEqual(std::wstring(L"OriginalService"), manager.name);
      Assert::IsTrue(result.request.action == action);
      Assert::AreEqual(std::wstring(L"OriginalService"), result.request.service_name);
      Assert::IsTrue(result.request.service_name != selected_name);
      if (action == ServiceControlAction::kStop) {
        Assert::IsFalse(result.succeeded);
        Assert::AreEqual(std::wstring(L"Simulated timeout"), result.error);
      } else {
        Assert::IsTrue(result.succeeded);
        Assert::IsTrue(result.error.empty());
      }
    }
  }

  TEST_METHOD(ServiceRestart_ShouldFailOnStopErrorAndTimeoutWithoutStarting) {
    // 1. Stop request fails -> must return false and never call start_service
    {
      bool start_called = false;
      ServiceManagerService::RestartCallbacks cb;
      cb.stop_service = []() -> DWORD { return ERROR_ACCESS_DENIED; };
      cb.query_state = [](DWORD* state) -> DWORD {
        if (state) *state = SERVICE_RUNNING;
        return ERROR_SUCCESS;
      };
      cb.start_service = [&start_called]() -> DWORD {
        start_called = true;
        return ERROR_SUCCESS;
      };
      cb.sleep = [](DWORD) {};
      cb.max_wait_iterations = 3;

      std::wstring err;
      Assert::IsFalse(ServiceManagerService::ExecuteServiceRestart(cb, &err));
      Assert::IsFalse(start_called);
      Assert::IsFalse(err.empty());
    }

    // 2. Stop times out (never reaches SERVICE_STOPPED) -> must return false and never start
    {
      bool start_called = false;
      ServiceManagerService::RestartCallbacks cb;
      cb.stop_service = []() -> DWORD { return ERROR_SUCCESS; };
      cb.query_state = [](DWORD* state) -> DWORD {
        if (state) *state = SERVICE_STOP_PENDING;
        return ERROR_SUCCESS;
      };
      cb.start_service = [&start_called]() -> DWORD {
        start_called = true;
        return ERROR_SERVICE_ALREADY_RUNNING;
      };
      cb.sleep = [](DWORD) {};
      cb.max_wait_iterations = 3;

      std::wstring err;
      Assert::IsFalse(ServiceManagerService::ExecuteServiceRestart(cb, &err));
      Assert::IsFalse(start_called);
      Assert::IsFalse(err.empty());
    }

    // 3. Already stopped (ERROR_SERVICE_NOT_ACTIVE) -> starts cleanly
    {
      bool start_called = false;
      ServiceManagerService::RestartCallbacks cb;
      cb.stop_service = []() -> DWORD { return ERROR_SERVICE_NOT_ACTIVE; };
      cb.query_state = [](DWORD* state) -> DWORD {
        if (state) *state = SERVICE_STOPPED;
        return ERROR_SUCCESS;
      };
      cb.start_service = [&start_called]() -> DWORD {
        start_called = true;
        return ERROR_SUCCESS;
      };
      cb.sleep = [](DWORD) {};

      std::wstring err;
      Assert::IsTrue(ServiceManagerService::ExecuteServiceRestart(cb, &err));
      Assert::IsTrue(start_called);
    }

    // 4. Transitions to SERVICE_STOPPED on 2nd poll -> starts cleanly
    {
      int poll_count = 0;
      bool start_called = false;
      ServiceManagerService::RestartCallbacks cb;
      cb.stop_service = []() -> DWORD { return ERROR_SUCCESS; };
      cb.query_state = [&poll_count](DWORD* state) -> DWORD {
        ++poll_count;
        if (state) *state = (poll_count >= 2) ? SERVICE_STOPPED : SERVICE_STOP_PENDING;
        return ERROR_SUCCESS;
      };
      cb.start_service = [&start_called]() -> DWORD {
        start_called = true;
        return ERROR_SUCCESS;
      };
      cb.sleep = [](DWORD) {};
      cb.max_wait_iterations = 5;

      std::wstring err;
      Assert::IsTrue(ServiceManagerService::ExecuteServiceRestart(cb, &err));
      Assert::IsTrue(start_called);
      Assert::AreEqual(2, poll_count);
    }
  }

  TEST_METHOD(SavedFilters_ValidateNumericInputAndPreserveDisplayUnits) {
    SavedProcessFilter filter;
    filter.column = ProcessColumnId::kPid;
    for (const auto* invalid : {L"12x", L"abc", L"nan", L"inf", L" "}) {
      filter.value = invalid;
      Assert::IsFalse(filter.ParseCondition().has_value());
    }
    filter.value = L"0";
    Assert::AreEqual(0.0, filter.ParseCondition().value().numeric_value);
    filter.column = ProcessColumnId::kWorkingSet;
    filter.value = L"1.5";
    Assert::AreEqual(1536.0, filter.ParseCondition().value().numeric_value);
    filter.value = L"1e308";
    Assert::IsFalse(filter.ParseCondition().has_value());
    filter.column = ProcessColumnId::kWorkingSetDelta;
    filter.value = L"-1024";
    Assert::AreEqual(-1024.0, filter.ParseCondition().value().numeric_value);
    filter.op = ComparisonOperator::kContains;
    Assert::IsFalse(filter.ParseCondition().has_value());
    filter.column = ProcessColumnId::kName;
    Assert::AreEqual(filter.value, filter.ParseCondition().value().string_value);
  }

  TEST_METHOD(AtomicFileWriter_ProtectsStagingAndPreservesDestinationDacl) {
    wchar_t directory[MAX_PATH]{};
    wchar_t path[MAX_PATH]{};
    const DWORD length = GetTempPathW(MAX_PATH, directory);
    Assert::IsTrue(length > 0 && length < MAX_PATH);
    Assert::IsTrue(GetTempFileNameW(directory, L"lpm", 0, path) != 0);
    struct Cleanup {
      std::wstring path;
      ~Cleanup() { if (!path.empty()) DeleteFileW(path.c_str()); }
    } target{path}, staging{};

    using atomic_file_writer_detail::LocalFreeDeleter;
    HANDLE staged = atomic_file_writer_detail::CreateStagingFile(
        target.path, true, &staging.path);
    Assert::IsTrue(staged != INVALID_HANDLE_VALUE);
    Assert::IsTrue(CloseHandle(staged) != FALSE);

    PACL staging_dacl = nullptr;
    PSECURITY_DESCRIPTOR staging_security = nullptr;
    Assert::AreEqual(static_cast<DWORD>(ERROR_SUCCESS), GetNamedSecurityInfoW(
        staging.path.c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION,
        nullptr, nullptr, &staging_dacl, nullptr, &staging_security));
    std::unique_ptr<void, LocalFreeDeleter<void>> staging_owner(staging_security);
    SECURITY_DESCRIPTOR_CONTROL control{};
    DWORD revision = 0;
    Assert::IsTrue(GetSecurityDescriptorControl(
        staging_security, &control, &revision) != FALSE);
    Assert::IsTrue((control & SE_DACL_PROTECTED) != 0);
    Assert::IsTrue(staging_dacl && staging_dacl->AceCount == 2);
    void* system_ace = nullptr;
    Assert::IsTrue(GetAce(staging_dacl, 0, &system_ace) != FALSE);
    Assert::IsTrue(static_cast<const ACE_HEADER*>(system_ace)->AceType ==
                   ACCESS_ALLOWED_ACE_TYPE);
    auto* allowed_ace = static_cast<ACCESS_ALLOWED_ACE*>(system_ace);
    Assert::IsTrue(IsWellKnownSid(&allowed_ace->SidStart, WinLocalSystemSid) != FALSE);

    // Give the target an ACL distinct from staging by keeping only the user ACE.
    Assert::IsTrue(DeleteAce(staging_dacl, 0) != FALSE);
    Assert::AreEqual(static_cast<DWORD>(ERROR_SUCCESS), SetNamedSecurityInfoW(
        path, SE_FILE_OBJECT,
        DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
        nullptr, nullptr, staging_dacl, nullptr));
    Assert::IsTrue(WriteFileAtomically(target.path, "updated"));

    PACL final_dacl = nullptr;
    PSECURITY_DESCRIPTOR final_security = nullptr;
    Assert::AreEqual(static_cast<DWORD>(ERROR_SUCCESS), GetNamedSecurityInfoW(
        path, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr,
        &final_dacl, nullptr, &final_security));
    std::unique_ptr<void, LocalFreeDeleter<void>> final_owner(final_security);
    Assert::IsTrue(final_dacl && final_dacl->AceCount == 1);
    void* expected_ace = nullptr;
    void* actual_ace = nullptr;
    Assert::IsTrue(GetAce(staging_dacl, 0, &expected_ace) != FALSE);
    Assert::IsTrue(GetAce(final_dacl, 0, &actual_ace) != FALSE);
    const auto ace_size = static_cast<const ACE_HEADER*>(expected_ace)->AceSize;
    Assert::IsTrue(ace_size == static_cast<const ACE_HEADER*>(actual_ace)->AceSize);
    Assert::IsTrue(std::memcmp(expected_ace, actual_ace, ace_size) == 0);

    HANDLE locked = CreateFileW(path, GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
    Assert::IsTrue(locked != INVALID_HANDLE_VALUE);
    const bool replaced_locked = WriteFileAtomically(target.path, "unsaved");
    CloseHandle(locked);
    Assert::IsFalse(replaced_locked);
    std::ifstream file(path, std::ios::binary);
    const std::string contents{std::istreambuf_iterator<char>(file), {}};
    Assert::AreEqual(std::string{"updated"}, contents);
  }

  TEST_METHOD(SettingsLoadFailure_PreservesOriginalFile) {
    wchar_t directory[MAX_PATH]{};
    wchar_t path[MAX_PATH]{};
    const DWORD length = GetTempPathW(MAX_PATH, directory);
    Assert::IsTrue(length > 0 && length < MAX_PATH);
    Assert::IsTrue(GetTempFileNameW(directory, L"lpm", 0, path) != 0);
    struct Cleanup {
      const wchar_t* path;
      ~Cleanup() { DeleteFileW(path); }
    } cleanup{path};

    for (const auto& original : {std::string{}, std::string{"{"},
                                 std::string{"[]"}, std::string(1, '\xff'),
                                 std::string(4 * 1024 * 1024 + 1, ' ')}) {
      {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file.write(original.data(), original.size());
        Assert::IsTrue(file.good());
      }
      auto settings = AppSettings::LoadFrom(path, L"");
      Assert::IsFalse(settings.SaveSettingsTo(path));
      std::ifstream file(path, std::ios::binary);
      Assert::IsTrue(file.is_open());
      const std::string contents{std::istreambuf_iterator<char>(file), {}};
      Assert::IsTrue(contents == original);
    }

    Assert::IsTrue(DeleteFileW(path) != FALSE);
    auto first_run = AppSettings::LoadFrom(path, L"");
    Assert::IsTrue(first_run.SaveSettingsTo(path));
    auto reloaded = AppSettings::LoadFrom(path, L"");
    Assert::IsTrue(reloaded.SaveSettingsTo(path));
  }

  TEST_METHOD(MonitorRulesLoadFailure_PreservesOriginalFile) {
    wchar_t directory[MAX_PATH]{};
    wchar_t path[MAX_PATH]{};
    const DWORD length = GetTempPathW(MAX_PATH, directory);
    Assert::IsTrue(length > 0 && length < MAX_PATH);
    Assert::IsTrue(GetTempFileNameW(directory, L"lpm", 0, path) != 0);
    struct Cleanup {
      const wchar_t* path;
      ~Cleanup() { DeleteFileW(path); }
    } cleanup{path};

    for (const auto& original : {
             std::string{}, std::string{"{"}, std::string{"[]"},
             std::string{"{}"}, std::string{R"({"MonitorRules":{}})"},
             std::string(1, '\xff'), std::string(4 * 1024 * 1024 + 1, ' ')}) {
      {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file.write(original.data(), original.size());
        Assert::IsTrue(file.good());
      }
      auto settings = AppSettings::LoadFrom(L"", path);
      Assert::IsTrue(settings.MonitorRulesLoadFailed());
      settings.monitor_rules.emplace_back();
      Assert::IsFalse(settings.SaveMonitorRulesTo(path));
      // A monitor read error does not disable saving general settings.
      const std::wstring settings_path = std::wstring(path) + L".settings";
      Cleanup settings_cleanup{settings_path.c_str()};
      Assert::IsTrue(settings.SaveSettingsTo(settings_path));
      std::ifstream file(path, std::ios::binary);
      Assert::IsTrue(file.is_open());
      const std::string contents{std::istreambuf_iterator<char>(file), {}};
      Assert::IsTrue(contents == original);
    }

    Assert::IsTrue(DeleteFileW(path) != FALSE);
    auto first_run = AppSettings::LoadFrom(L"", path);
    Assert::IsFalse(first_run.MonitorRulesLoadFailed());
    Assert::IsTrue(first_run.SaveMonitorRulesTo(path));

    // A temporarily unavailable valid file stays protected even if the
    // sharing violation clears before the save is requested.
    auto locked = CreateFileW(path, GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    Assert::IsTrue(locked != INVALID_HANDLE_VALUE);
    auto unreadable = AppSettings::LoadFrom(L"", path);
    CloseHandle(locked);
    Assert::IsTrue(unreadable.MonitorRulesLoadFailed());
    unreadable.monitor_rules.emplace_back();
    Assert::IsFalse(unreadable.SaveMonitorRulesTo(path));

    auto reloaded = AppSettings::LoadFrom(L"", path);
    Assert::IsFalse(reloaded.MonitorRulesLoadFailed());
    Assert::IsTrue(reloaded.monitor_rules.empty());
    reloaded.monitor_rules.emplace_back();
    Assert::IsTrue(reloaded.SaveMonitorRulesTo(path));
    Assert::IsTrue(AppSettings::LoadFrom(L"", path).monitor_rules.size() == 1);
  }

  TEST_METHOD(SettingsWindowPlacement_PreservesRestoredSizeAcrossRestarts) {
    wchar_t directory[MAX_PATH]{};
    wchar_t path[MAX_PATH]{};
    const DWORD length = GetTempPathW(MAX_PATH, directory);
    Assert::IsTrue(length > 0 && length < MAX_PATH);
    Assert::IsTrue(GetTempFileNameW(directory, L"lpm", 0, path) != 0);
    struct FileCleanup {
      const wchar_t* path;
      ~FileCleanup() { DeleteFileW(path); }
    } file_cleanup{path};

    AppSettings settings;
    settings.window_width = 900;
    settings.window_height = 650;
    for (int restart = 0; restart < 5; ++restart) {
      struct WindowCleanup {
        HWND hwnd;
        ~WindowCleanup() { if (hwnd) DestroyWindow(hwnd); }
      } window{CreateWindowExW(0, L"Static", L"", WS_OVERLAPPEDWINDOW,
                               20, 20, settings.window_width, settings.window_height,
                               nullptr, nullptr, GetModuleHandleW(nullptr), nullptr)};
      Assert::IsNotNull(window.hwnd);
      RECT client{};
      Assert::IsTrue(GetClientRect(window.hwnd, &client) != FALSE);
      Assert::IsTrue(client.right < settings.window_width);

      WINDOWPLACEMENT placement{sizeof(placement)};
      Assert::IsTrue(GetWindowPlacement(window.hwnd, &placement) != FALSE);
      if (restart == 3) placement.showCmd = SW_SHOWMAXIMIZED;
      if (restart == 4) placement.showCmd = SW_SHOWMINIMIZED;
      settings.UpdateWindowPlacement(placement);
      Assert::IsTrue(settings.SaveSettingsTo(path));
      settings = AppSettings::LoadFrom(path, L"");
      Assert::AreEqual(900, settings.window_width);
      Assert::AreEqual(650, settings.window_height);
      Assert::AreEqual(restart >= 3, settings.is_maximized);
    }
  }

  TEST_METHOD(SettingsSaveWithTheme_CanRetryAfterFileIsUnlocked) {
    wchar_t directory[MAX_PATH]{};
    wchar_t path[MAX_PATH]{};
    const DWORD length = GetTempPathW(MAX_PATH, directory);
    Assert::IsTrue(length > 0 && length < MAX_PATH);
    Assert::IsTrue(GetTempFileNameW(directory, L"lpm", 0, path) != 0);
    struct Cleanup {
      const wchar_t* path;
      ~Cleanup() { DeleteFileW(path); }
    } cleanup{path};

    AppSettings settings;
    Assert::IsTrue(settings.SaveSettingsTo(path));
    {
      struct FileLock {
        HANDLE handle;
        ~FileLock() {
          if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle);
        }
      } lock{CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr,
                         OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
      Assert::IsTrue(lock.handle != INVALID_HANDLE_VALUE);
      Assert::IsFalse(settings.SaveSettingsTo(path, AppTheme::kDark));
    }
    Assert::IsTrue(AppSettings::LoadFrom(path, L"").theme == AppTheme::kLight);
    Assert::IsTrue(settings.SaveSettingsTo(path, AppTheme::kDark));
    Assert::IsTrue(settings.theme == AppTheme::kLight);
    Assert::IsTrue(AppSettings::LoadFrom(path, L"").theme == AppTheme::kDark);
  }

  TEST_METHOD(ConfigPath_UnresolvedLocationNeverUsesWorkingDirectory) {
    const wchar_t* name = L"lpm_unresolved_probe.json";
    {
      std::ofstream file(name, std::ios::binary | std::ios::trunc);
      file << "{}";
    }
    struct Cleanup {
      const wchar_t* path;
      ~Cleanup() { DeleteFileW(path); }
    } cleanup{name};

    // No AppData and no usable executable path: nothing may be resolved,
    // even though a same-named file exists in the working directory.
    Assert::IsTrue(AppSettings::ResolveConfigPath(
                       std::nullopt, std::nullopt, name, name).empty());
    Assert::IsTrue(AppSettings::ResolveConfigPath(
                       std::wstring{L"LiteProcManager.exe"}, std::nullopt,
                       name, name).empty());
    Assert::IsTrue(AppSettings::ResolveConfigPath(
                       std::nullopt, std::wstring{}, name, name).empty());

    // With an AppData directory the path is resolved under it.
    const std::wstring resolved = AppSettings::ResolveConfigPath(
        std::nullopt, std::wstring{L"C:\\lpm_no_such_dir"}, L"x.json", L"y.json");
    Assert::AreEqual(std::wstring{L"C:\\lpm_no_such_dir\\x.json"}, resolved);

    // An unresolved location blocks reads and writes.
    AppSettings settings;
    Assert::IsFalse(settings.SaveSettingsTo(L""));
    Assert::IsFalse(settings.SaveMonitorRulesTo(L""));
    Assert::IsTrue(GetFileAttributesW(L"x.json") == INVALID_FILE_ATTRIBUTES);
    std::ifstream file(name, std::ios::binary);
    const std::string contents{std::istreambuf_iterator<char>(file), {}};
    Assert::AreEqual(std::string{"{}"}, contents);
  }

  TEST_METHOD(ExecutablePath_IsAbsoluteAndUntruncated) {
    const auto path = AppSettings::GetExecutablePath();
    Assert::IsTrue(path.has_value());
    Assert::IsTrue(path->size() > 3 && (*path)[1] == L':');
    Assert::IsTrue(GetFileAttributesW(path->c_str()) != INVALID_FILE_ATTRIBUTES);
  }

  TEST_METHOD(MonitorRules_DuplicateOrEmptyIdsGetUniqueIds) {
    const std::wstring rules_path = L"test_duplicate_rule_ids.json";
    struct Cleanup {
      const wchar_t* path;
      ~Cleanup() { DeleteFileW(path); }
    } cleanup{rules_path.c_str()};

    AppSettings settings;
    for (const wchar_t* id : {L"dup", L"dup", L"", L"unique"}) {
      MonitorRule rule;
      rule.id = id;
      rule.target_pattern = L"test";
      rule.level = rule.id == L"dup" && settings.monitor_rules.empty()
                       ? EventLevel::kWarning : EventLevel::kCritical;
      MonitorCondition cond;
      cond.column_id = ProcessColumnId::kWorkingSet;
      cond.op = ComparisonOperator::kGreaterThanOrEqual;
      cond.numeric_value = 1024.0;
      rule.conditions.push_back(cond);
      settings.monitor_rules.push_back(rule);
    }
    Assert::IsTrue(settings.SaveMonitorRulesTo(rules_path));

    const auto loaded = AppSettings::LoadFrom(L"", rules_path);
    Assert::AreEqual(4ULL, loaded.monitor_rules.size());
    std::set<std::wstring> ids;
    for (const auto& rule : loaded.monitor_rules) {
      Assert::IsFalse(rule.id.empty());
      ids.insert(rule.id);
    }
    Assert::AreEqual(4ULL, ids.size());
    Assert::AreEqual(std::wstring(L"dup"), loaded.monitor_rules[0].id);
    Assert::AreEqual(std::wstring(L"unique"), loaded.monitor_rules[3].id);

    // Two rules matching the same process both notify once, then both are
    // suppressed by their own cooldown.
    MonitorService service;
    service.SetRules({loaded.monitor_rules[0], loaded.monitor_rules[1]});
    auto proc = std::make_shared<ProcessItem>();
    proc->name = L"test_app.exe";
    proc->process_id = 4567;
    proc->working_set = 1024ULL * 1024;
    const std::vector<std::shared_ptr<ProcessItem>> procs = {proc};
    const auto first = service.CheckProcesses(procs);
    Assert::AreEqual(2ULL, first.size());
    Assert::IsTrue(first[0].level != first[1].level);
    Assert::AreEqual(0ULL, service.CheckProcesses(procs).size());
  }

  TEST_METHOD(MonitorService_ManyMatchesAreBoundedAndSummarized) {
    MonitorService service;
    MonitorRule warning;
    warning.target_pattern = L"test";
    warning.level = EventLevel::kWarning;
    warning.notify_if_not_found = true;
    MonitorRule critical = warning;
    critical.id = L"critical_rule";
    critical.level = EventLevel::kCritical;
    MonitorCondition cond;
    cond.column_id = ProcessColumnId::kWorkingSet;
    cond.op = ComparisonOperator::kGreaterThanOrEqual;
    cond.numeric_value = 1024.0;
    warning.conditions.push_back(cond);
    critical.conditions.push_back(cond);
    service.SetRules({warning, critical});

    std::vector<std::shared_ptr<ProcessItem>> procs;
    for (uint32_t i = 0; i < 80; ++i) {
      auto proc = std::make_shared<ProcessItem>();
      proc->name = L"test_app.exe";
      proc->process_id = 1000 + i;
      proc->working_set = 1024ULL * 1024;
      procs.push_back(proc);
    }

    std::vector<EventLevel> shown;
    std::vector<std::wstring> titles;
    service.SetNotificationSink([&](HWND, UINT, EventLevel level,
                                    const std::wstring& title,
                                    const std::wstring&) {
      shown.push_back(level);
      titles.push_back(title);
    });

    const auto events = service.CheckProcesses(procs, reinterpret_cast<HWND>(1));
    // Existing callers still receive every event in evaluation order.
    Assert::AreEqual(160ULL, events.size());
    Assert::AreEqual(MonitorService::kMaxNotificationsPerCheck + 1, shown.size());
    // 5 individual warnings were shown first, so the summary has to carry the
    // critical events that were folded into it.
    Assert::IsTrue(shown.back() == EventLevel::kCritical);
    Assert::IsTrue(titles.back().find(L"+155") != std::wstring::npos);

    shown.clear();
    service.ClearHistory();
    service.UpdateMonitoring(procs, reinterpret_cast<HWND>(1));
    Assert::AreEqual(0ULL, shown.size());
    Assert::IsTrue(service.GetRecentEvents().empty());

    // Exercise the UI's history-only path with a second unsuppressed burst.
    service.SetRules({});
    service.SetRules({warning, critical});
    service.UpdateMonitoring(procs, reinterpret_cast<HWND>(1));
    const auto recent = service.GetRecentEvents();
    Assert::AreEqual(100ULL, recent.size());
    Assert::AreEqual(MonitorService::kMaxNotificationsPerCheck + 1, shown.size());
    Assert::IsTrue(shown.back() == EventLevel::kCritical);
    Assert::IsTrue(titles.back().find(L"+155") != std::wstring::npos);
    for (size_t i = 0; i < recent.size(); ++i) {
      Assert::AreEqual(events[i + 60].rule_id, recent[i].rule_id);
      Assert::AreEqual(events[i + 60].process_id, recent[i].process_id);
      Assert::AreEqual(events[i + 60].reason, recent[i].reason);
    }
  }

  TEST_METHOD(TrayPolicy_AlwaysLeavesUserAWayBack) {
    // Hiding is only allowed while the tray icon is registered.
    Assert::IsTrue(ChooseMinimizeAction(true) == MinimizeAction::kHideToTray);
    Assert::IsTrue(ChooseMinimizeAction(false) == MinimizeAction::kNormalMinimize);

    // After TaskbarCreated: hidden window + failed re-registration -> show it.
    Assert::IsTrue(ShouldRestoreWindowAfterTrayRecreate(true, false));
    Assert::IsFalse(ShouldRestoreWindowAfterTrayRecreate(true, true));
    Assert::IsFalse(ShouldRestoreWindowAfterTrayRecreate(false, false));
    Assert::IsFalse(ShouldRestoreWindowAfterTrayRecreate(false, true));

    // Every (registered, hidden) state keeps either a visible window or an icon.
    for (bool hidden : {false, true}) {
      for (bool registered : {false, true}) {
        const bool window_stays_hidden =
            hidden && !ShouldRestoreWindowAfterTrayRecreate(hidden, registered);
        Assert::IsTrue(!window_stays_hidden || registered);
      }
    }
  }

  TEST_METHOD(AutoStart_StaleOrDifferentPathIsNotConfigured) {
    Assert::IsTrue(AppSettings::AutoStartCommandTargetsExecutable(
        L"\"C:\\Apps\\LPM\\LiteProcManager.exe\"", L"c:\\apps\\lpm\\liteprocmanager.exe"));
    Assert::IsTrue(AppSettings::AutoStartCommandTargetsExecutable(
        L"C:\\Apps\\LPM\\LiteProcManager.exe", L"C:\\Apps\\LPM\\LiteProcManager.exe"));
    Assert::IsFalse(AppSettings::AutoStartCommandTargetsExecutable(
        L"\"C:\\Old\\LiteProcManager.exe\"", L"C:\\Apps\\LPM\\LiteProcManager.exe"));
    Assert::IsFalse(AppSettings::AutoStartCommandTargetsExecutable(
        L"\"C:\\Apps\\LPM\\LiteProcManager.exe", L"C:\\Apps\\LPM\\LiteProcManager.exe"));
    Assert::IsFalse(AppSettings::AutoStartCommandTargetsExecutable(L"", L"C:\\x.exe"));

    constexpr const wchar_t* kRoot = L"Software\\LiteProcManager_UnitTest_Stale";
    constexpr const wchar_t* kSubkey = L"Software\\LiteProcManager_UnitTest_Stale\\Run";
    constexpr const wchar_t* kName = L"LiteProcManagerTest";
    struct Cleanup {
      const wchar_t* root;
      ~Cleanup() { RegDeleteTreeW(HKEY_CURRENT_USER, root); }
    } cleanup{kRoot};
    RegDeleteTreeW(HKEY_CURRENT_USER, kRoot);

    HKEY hkey = nullptr;
    Assert::AreEqual(
        static_cast<LSTATUS>(ERROR_SUCCESS),
        RegCreateKeyExW(HKEY_CURRENT_USER, kSubkey, 0, nullptr,
                        REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, nullptr,
                        &hkey, nullptr));
    const wchar_t stale[] = L"\"C:\\Moved\\Away\\LiteProcManager.exe\"";
    Assert::AreEqual(
        static_cast<LSTATUS>(ERROR_SUCCESS),
        RegSetValueExW(hkey, kName, 0, REG_SZ,
                       reinterpret_cast<const BYTE*>(stale), sizeof(stale)));
    RegCloseKey(hkey);
    Assert::IsFalse(AppSettings::IsAutoStartConfigured(kSubkey, kName));
    Assert::IsTrue(AppSettings::SetAutoStart(true, kSubkey, kName));
    Assert::IsTrue(AppSettings::IsAutoStartConfigured(kSubkey, kName));
  }

  TEST_METHOD(AutoStart_FailedChangeReportsActualState) {
    bool state = true;
    // Enabling fails: the UI must show the real (still disabled) state.
    Assert::IsFalse(AppSettings::TryApplyAutoStart(
        true, [](bool) { return false; }, [] { return false; }, &state));
    Assert::IsFalse(state);
    // Disabling fails while still enabled: the UI must stay checked.
    state = false;
    Assert::IsFalse(AppSettings::TryApplyAutoStart(
        false, [](bool) { return false; }, [] { return true; }, &state));
    Assert::IsTrue(state);
    // Success adopts the requested state without consulting the registry.
    state = false;
    Assert::IsTrue(AppSettings::TryApplyAutoStart(
        true, [](bool) { return true; },
        []() -> bool { Assert::Fail(L"query must not run"); return false; }, &state));
    Assert::IsTrue(state);
  }

  TEST_METHOD(MainLayout_MatchesOriginalPlacementAt96Dpi) {
    const MainLayout l = ComputeMainLayout(1150, MainLayoutMetrics{96, 24, 22});
    Assert::AreEqual(10, l.search.x);
    Assert::AreEqual(8, l.search.y);
    Assert::AreEqual(262, l.interval.x);
    Assert::AreEqual(350, l.tree_button.x);
    Assert::AreEqual(458, l.picker_button.x);
    Assert::AreEqual(1150 - 10 - 32, l.endtask_button.x);
    Assert::AreEqual(36, l.tab.y);
    Assert::AreEqual(26, l.tab.height);
    Assert::AreEqual(64, l.filter_column.y);
    Assert::AreEqual(62, l.other_content_top);
    Assert::AreEqual(92, l.process_content_top);
  }

  TEST_METHOD(MainLayout_FitsClientWidthAtHighDpiOrLargeFonts) {
    struct Case { int dpi; int control_h; int tab_h; int width; };
    const Case cases[] = {
        {96, 24, 22, 1150}, {120, 30, 28, 900}, {144, 36, 34, 700},
        {192, 48, 44, 600}, {192, 48, 44, 1150},
        {96, 40, 38, 1150}, {192, 200, 208, 600},
        {144, 0, 0, 1150}, {192, 48, 44, 40}, {192, 48, 44, 0},
    };
    for (const auto& c : cases) {
      const MainLayout l = ComputeMainLayout(
          c.width, MainLayoutMetrics{c.dpi, c.control_h, c.tab_h});
      const LayoutRect toolbar[] = {l.search, l.interval, l.tree_button,
                                    l.columns_button, l.admin_button, l.picker_button,
                                    l.topmost_button, l.options_button, l.monitor_button,
                                    l.refresh_button, l.endtask_button};
      const LayoutRect filters[] = {l.filter_column, l.filter_operator,
                                    l.filter_value, l.filter_clear, l.saved_filters};
      const auto check_row_group = [&](const auto& controls, int top, int bottom) {
        for (size_t i = 0; i < std::size(controls); ++i) {
          const auto& r = controls[i];
          Assert::IsTrue(r.x >= 0 && r.right() <= c.width, L"control outside client width");
          Assert::IsTrue(c.width == 0 ? r.width == 0 : r.width > 0);
          Assert::IsTrue(r.height >= c.control_h, L"control shorter than its font");
          Assert::IsTrue(r.y >= top && r.bottom() <= bottom, L"control outside its section");
          for (size_t j = 0; j < i; ++j) {
            const auto& prev = controls[j];
            Assert::IsTrue(prev.right() <= r.x || prev.bottom() <= r.y,
                           L"overlap or change in control order");
          }
        }
      };
      check_row_group(toolbar, 0, l.tab.y);
      check_row_group(filters, l.tab.bottom(), l.process_content_top);
      Assert::IsTrue(l.tab.height >= c.tab_h, L"tab header clipped");
      Assert::IsTrue(l.other_content_top >= l.tab.bottom());
    }
  }

  TEST_METHOD(MainLayout_WrapsControlsAt600PixelsAndKeepsWideToolbarOnOneRow) {
    const MainLayout narrow = ComputeMainLayout(600, MainLayoutMetrics{192, 48, 44});
    Assert::IsTrue(narrow.endtask_button.y > narrow.tree_button.y);
    Assert::IsTrue(narrow.saved_filters.y > narrow.filter_column.y);
    Assert::AreEqual(200, narrow.saved_filters.width);

    const MainLayout wide = ComputeMainLayout(1150, MainLayoutMetrics{192, 48, 44});
    Assert::AreEqual(wide.tree_button.y, wide.endtask_button.y);
    Assert::AreEqual(wide.filter_column.y, wide.saved_filters.y);
    Assert::IsTrue(wide.search.width < 488);

    const MainLayout large_font =
        ComputeMainLayout(600, MainLayoutMetrics{192, 200, 208, 440});
    Assert::AreEqual(440, large_font.saved_filters.width);
    Assert::IsTrue(large_font.saved_filters.right() <= 600);
  }

  TEST_METHOD(SavedFilters_RoundTripNamesUnitsAndStableSortColumn) {
    const std::wstring path = L"test_saved_filters.json";
    AppSettings settings;
    SavedProcessFilter memory;
    memory.name = L"メモリ & CPU";
    memory.query = L"chrome";
    memory.column = ProcessColumnId::kWorkingSet;
    memory.op = ComparisonOperator::kLessThan;
    memory.value = L"0.50";
    memory.sort_column = ProcessColumnId::kCpu;
    memory.ascending = false;
    SavedProcessFilter search;
    search.name = L"Search only";
    search.query = L"worker";
    settings.saved_filters = {memory, search};
    Assert::IsTrue(settings.SaveSettingsTo(path));
    auto loaded = AppSettings::LoadFrom(path, L"");
    DeleteFileW(path.c_str());
    Assert::AreEqual(2ULL, loaded.saved_filters.size());
    const auto& first = loaded.saved_filters[0];
    Assert::AreEqual(memory.name, first.name);
    Assert::AreEqual(memory.query, first.query);
    Assert::IsTrue(memory.column == first.column && memory.op == first.op);
    Assert::AreEqual(memory.value, first.value);
    Assert::IsTrue(memory.sort_column == first.sort_column);
    Assert::IsFalse(first.ascending);
    Assert::IsTrue(loaded.saved_filters[1].value.empty());
    Assert::IsFalse(loaded.saved_filters[1].sort_column.has_value());
  }

  TEST_METHOD(AppSettings_ShouldPersistContainsOperatorInJapaneseLocale) {
    LanguageManager::SetLanguage(AppLanguage::kJapanese);
    std::wstring test_settings = L"test_ja_contains_settings.json";
    std::wstring test_rules = L"test_ja_contains_rules.json";
    DeleteFileW(test_settings.c_str());
    DeleteFileW(test_rules.c_str());

    AppSettings settings;
    settings.display_filter_enabled = true;
    settings.display_filter_condition.column_id = ProcessColumnId::kName;
    settings.display_filter_condition.op = ComparisonOperator::kContains;
    settings.display_filter_condition.string_value = L"chrome";

    MonitorRule rule;
    rule.id = L"rule_contains_ja";
    rule.name = L"含むテスト";
    MonitorCondition cond;
    cond.column_id = ProcessColumnId::kName;
    cond.op = ComparisonOperator::kContains;
    cond.string_value = L"svchost";
    rule.conditions.push_back(cond);
    settings.monitor_rules.push_back(rule);

    settings.SaveSettingsTo(test_settings);
    settings.SaveMonitorRulesTo(test_rules);

    AppSettings loaded = AppSettings::LoadFrom(test_settings, test_rules);
    Assert::IsTrue(loaded.display_filter_condition.op == ComparisonOperator::kContains);
    Assert::AreEqual(1ULL, loaded.monitor_rules.size());
    Assert::AreEqual(1ULL, loaded.monitor_rules[0].conditions.size());
    Assert::IsTrue(loaded.monitor_rules[0].conditions[0].op == ComparisonOperator::kContains);

    // Also verify backward compatibility for legacy localized "含む" JSON
    {
      std::ofstream out(test_settings, std::ios::binary | std::ios::trunc);
      const char* legacy_json =
          "{\"DisplayFilter\":{\"Enabled\":true,\"ColumnId\":0,\"Operator\":\"\xE5\x90\xAB\xE3\x82\x80\",\"NumericValue\":0,\"StringValue\":\"test\"}}";
      out.write(legacy_json, strlen(legacy_json));
    }
    AppSettings legacy_loaded = AppSettings::LoadFrom(test_settings, test_rules);
    Assert::IsTrue(legacy_loaded.saved_filters.empty());
    Assert::IsTrue(legacy_loaded.display_filter_condition.op == ComparisonOperator::kContains);

    DeleteFileW(test_settings.c_str());
    DeleteFileW(test_rules.c_str());
  }

  TEST_METHOD(AppSettings_ShouldClampOutOfRangeValuesAndEnsureVisibleColumn) {
    std::wstring test_settings = L"test_schema_bounds_settings.json";
    std::wstring test_rules = L"test_schema_bounds_rules.json";
    DeleteFileW(test_settings.c_str());
    DeleteFileW(test_rules.c_str());

    // Build JSON with all default columns set to Visible: false plus a duplicate ID 0
    {
      auto default_cols = ProcessColumnInfo::GetDefaultColumns();
      std::string cols_json = "[";
      cols_json += "{\"Id\":0,\"Visible\":false,\"Width\":5,\"Order\":0},";
      for (size_t i = 0; i < default_cols.size(); ++i) {
        if (i > 0) cols_json += ",";
        cols_json += "{\"Id\":" + std::to_string(static_cast<int>(default_cols[i].id)) +
                     ",\"Visible\":false,\"Width\":5000,\"Order\":" + std::to_string(i + 1) + "}";
      }
      cols_json += "]";

      std::string malformed_json =
          "{\"General\":{\"ListFontSize\":-50,\"UIFontSize\":999,"
          "\"RefreshIntervalSeconds\":99999999,\"WindowWidth\":10,\"WindowHeight\":99999},"
          "\"Columns\":" + cols_json +
          ",\"DisplayFilter\":{\"Enabled\":true,\"ColumnId\":99999,\"Operator\":\">\"}}";

      std::ofstream out(test_settings, std::ios::binary | std::ios::trunc);
      out.write(malformed_json.data(), malformed_json.size());
    }

    {
      std::ofstream out(test_rules, std::ios::binary | std::ios::trunc);
      const char* rules_json =
          "{\"MonitorRules\":[{\"Id\":\"r_bounds\",\"Name\":\"Bounds\","
          "\"CooldownSeconds\":999999,\"Conditions\":[{\"ColumnId\":99999,\"Operator\":\">=\",\"NumericValue\":50}]}]}";
      out.write(rules_json, strlen(rules_json));
    }

    AppSettings loaded = AppSettings::LoadFrom(test_settings, test_rules);
    Assert::AreEqual(6, loaded.list_font_size);
    Assert::AreEqual(72, loaded.ui_font_size);
    Assert::AreEqual(300, loaded.refresh_interval_seconds);
    Assert::AreEqual(400, loaded.window_width);
    Assert::AreEqual(8192, loaded.window_height);

    // Ensure duplicate column IDs were deduplicated
    Assert::AreEqual(ProcessColumnInfo::GetDefaultColumns().size(), loaded.columns.size());

    // Ensure at least one column is visible even when all columns were hidden, and widths are clamped
    bool any_visible = false;
    for (const auto& col : loaded.columns) {
      Assert::IsTrue(col.default_width >= 30 && col.default_width <= 2000);
      if (col.visible) any_visible = true;
    }
    Assert::IsTrue(any_visible);

    // Invalid column IDs fall back to kCpu
    Assert::IsTrue(loaded.display_filter_condition.column_id == ProcessColumnId::kCpu);
    Assert::AreEqual(1ULL, loaded.monitor_rules.size());
    Assert::AreEqual(3600, loaded.monitor_rules[0].cooldown_seconds);
    Assert::IsTrue(loaded.monitor_rules[0].conditions[0].column_id == ProcessColumnId::kCpu);

    DeleteFileW(test_settings.c_str());
    DeleteFileW(test_rules.c_str());
  }

  TEST_METHOD(MonitorService_ShouldNotifyWhenProcessIdentityChanges) {
    MonitorService service;
    MonitorRule rule;
    rule.match_type = ProcessMatchType::kExact;
    rule.target_pattern = L"worker.exe";
    rule.cooldown_seconds = 60;
    rule.notify_if_not_found = true;
    MonitorCondition condition;
    condition.numeric_value = 10.0;
    rule.conditions.push_back(condition);
    service.SetRules({rule});

    auto first = std::make_shared<ProcessItem>();
    first->process_id = 42;
    first->name = L"worker.exe";
    first->cpu_percent = 25.0;
    first->cpu_percent_available = true;
    first->start_time = MakeFileTime(100);
    Assert::AreEqual(size_t{1}, service.CheckProcesses({first}).size());
    Assert::IsTrue(service.CheckProcesses({first}).empty());

    auto replacement = std::make_shared<ProcessItem>(*first);
    replacement->start_time = MakeFileTime(200);
    Assert::AreEqual(size_t{1}, service.CheckProcesses({replacement}).size());
    Assert::IsTrue(service.CheckProcesses({replacement}).empty());
    Assert::AreEqual(size_t{1}, service.GetNotifiedCacheSize());

    replacement->start_time.reset();
    Assert::AreEqual(size_t{1}, service.CheckProcesses({replacement}).size());
    Assert::IsTrue(service.CheckProcesses({replacement}).empty());

    Assert::AreEqual(size_t{1}, service.CheckProcesses({}).size());
    Assert::AreEqual(size_t{1}, service.GetNotifiedCacheSize());
    Assert::AreEqual(size_t{1}, service.CheckProcesses({replacement}).size());
    Assert::AreEqual(size_t{2}, service.GetNotifiedCacheSize());
  }

  TEST_METHOD(MonitorService_RefreshesCooldownForEditedRuleOnly) {
    MonitorService service;
    MonitorRule edited;
    edited.match_type = ProcessMatchType::kExact;
    edited.target_pattern = L"worker.exe";
    edited.cooldown_seconds = 3600;
    edited.conditions.emplace_back();
    MonitorRule unchanged = edited;
    unchanged.id = MonitorRule::GenerateId();
    service.SetRules({edited, unchanged});

    auto process = std::make_shared<ProcessItem>();
    process->process_id = 42;
    process->name = L"worker.exe";
    process->start_time = MakeFileTime(100);
    process->cpu_percent = 90.0;
    process->cpu_percent_available = true;
    Assert::AreEqual(size_t{2}, service.CheckProcesses({process}).size());

    edited.name = L"Renamed rule";
    service.SetRules({unchanged, edited});
    Assert::IsTrue(service.CheckProcesses({process}).empty());

    edited.level = EventLevel::kCritical;
    service.SetRules({edited, unchanged});
    const auto critical = service.CheckProcesses({process});
    Assert::AreEqual(size_t{1}, critical.size());
    Assert::AreEqual(edited.id, critical.front().rule_id);
    Assert::IsTrue(critical.front().level == EventLevel::kCritical);
    Assert::IsTrue(service.CheckProcesses({process}).empty());

    edited.conditions.front().numeric_value = 85.0;
    service.SetRules({edited, unchanged});
    const auto changed_threshold = service.CheckProcesses({process});
    Assert::AreEqual(size_t{1}, changed_threshold.size());
    Assert::AreEqual(edited.id, changed_threshold.front().rule_id);

    edited.enabled = false;
    service.SetRules({edited, unchanged});
    Assert::IsTrue(service.CheckProcesses({process}).empty());
    edited.enabled = true;
    service.SetRules({edited, unchanged});
    const auto reenabled = service.CheckProcesses({process});
    Assert::AreEqual(size_t{1}, reenabled.size());
    Assert::AreEqual(edited.id, reenabled.front().rule_id);
  }

  TEST_METHOD(MonitorService_RefreshesMissingProcessCooldownByTarget) {
    MonitorService service;
    MonitorRule rule;
    rule.target_pattern = L"old-worker.exe";
    rule.notify_if_not_found = true;
    rule.cooldown_seconds = 3600;
    service.SetRules({rule});
    Assert::AreEqual(size_t{1}, service.CheckProcesses({}).size());

    rule.conditions.emplace_back();
    service.SetRules({rule});
    Assert::IsTrue(service.CheckProcesses({}).empty());

    rule.target_pattern = L"new-worker.exe";
    service.SetRules({rule});
    const auto missing = service.CheckProcesses({});
    Assert::AreEqual(size_t{1}, missing.size());
    Assert::AreEqual(rule.target_pattern, missing.front().process_name);
    Assert::IsTrue(service.CheckProcesses({}).empty());

    rule.notify_if_not_found = false;
    service.SetRules({rule});
    Assert::IsTrue(service.CheckProcesses({}).empty());
    rule.notify_if_not_found = true;
    service.SetRules({rule});
    Assert::AreEqual(size_t{1}, service.CheckProcesses({}).size());
  }

  TEST_METHOD(MonitorService_SkipsUnmeasuredDeltasAndAlertsForMeasuredZero) {
    MonitorCondition low_cpu;
    low_cpu.op = ComparisonOperator::kLessThan;
    low_cpu.numeric_value = 1.0;
    MonitorCondition unchanged_memory;
    unchanged_memory.column_id = ProcessColumnId::kWorkingSetDelta;
    unchanged_memory.op = ComparisonOperator::kEqual;
    unchanged_memory.numeric_value = 0.0;

    MonitorRule cpu_rule;
    cpu_rule.conditions = {low_cpu};
    MonitorRule memory_rule;
    memory_rule.conditions = {unchanged_memory};
    MonitorService service;
    service.SetRules({cpu_rule, memory_rule});

    auto process = std::make_shared<ProcessItem>();
    process->process_id = 42;
    process->start_time = MakeFileTime(200);
    ProcessSnapshotService::ProcessTimeTrack current{
        process->start_time, 100, 100, 0, 4096};
    ProcessSnapshotService::ApplyProcessMetricsDelta(nullptr, current, 1000, process.get());
    Assert::IsTrue(service.CheckProcesses({process}).empty());
    Assert::IsTrue(low_cpu.Evaluate(*process));
    Assert::IsTrue(unchanged_memory.Evaluate(*process));

    auto previous = current;
    previous.start_time = MakeFileTime(100);
    ProcessSnapshotService::ApplyProcessMetricsDelta(&previous, current, 1000, process.get());
    Assert::IsTrue(service.CheckProcesses({process}).empty());

    ProcessSnapshotService::ApplyProcessMetricsDelta(&current, current, 0, process.get());
    const auto without_cpu = service.CheckProcesses({process});
    Assert::AreEqual(size_t{1}, without_cpu.size());
    Assert::AreEqual(memory_rule.id, without_cpu[0].rule_id);

    ProcessSnapshotService::ApplyProcessMetricsDelta(&current, current, 1000, process.get());
    const auto with_cpu = service.CheckProcesses({process});
    Assert::AreEqual(size_t{1}, with_cpu.size());
    Assert::AreEqual(cpu_rule.id, with_cpu[0].rule_id);
  }

  TEST_METHOD(MonitorRule_UnmeasuredConditionDoesNotPreventOtherOrMatch) {
    ProcessItem item;
    item.thread_count = 12;
    MonitorCondition low_cpu;
    low_cpu.op = ComparisonOperator::kLessThan;
    low_cpu.numeric_value = 1.0;
    MonitorCondition many_threads;
    many_threads.column_id = ProcessColumnId::kThreads;
    many_threads.numeric_value = 10.0;
    MonitorRule rule;
    rule.conditions = {low_cpu, many_threads};
    Assert::IsFalse(rule.Evaluate(item, nullptr));

    rule.logical_op = LogicalOperator::kOr;
    std::wstring reason;
    Assert::IsTrue(rule.Evaluate(item, &reason));
    std::wstring thread_reason;
    Assert::IsTrue(many_threads.Evaluate(item, &thread_reason));
    Assert::AreEqual(thread_reason, reason);
  }

  TEST_METHOD(MonitorService_ShouldPruneCooldownCacheOnExitAndRuleRemoval) {
    MonitorService service;

    MonitorRule r1;
    r1.id = L"rule_prune_1";
    r1.name = L"Rule 1";
    r1.target_pattern = L"app";
    r1.cooldown_seconds = 60;
    MonitorCondition c1;
    c1.column_id = ProcessColumnId::kCpu;
    c1.op = ComparisonOperator::kGreaterThanOrEqual;
    c1.numeric_value = 50.0;
    r1.conditions.push_back(c1);

    MonitorRule r2 = r1;
    r2.id = L"rule_prune_2";
    r2.name = L"Rule 2";

    service.SetRules({r1, r2});

    auto p1 = std::make_shared<ProcessItem>();
    p1->name = L"app1.exe";
    p1->process_id = 1001;
    p1->cpu_percent = 90.0;
    p1->cpu_percent_available = true;

    auto p2 = std::make_shared<ProcessItem>();
    p2->name = L"app2.exe";
    p2->process_id = 1002;
    p2->cpu_percent = 90.0;
    p2->cpu_percent_available = true;

    auto events = service.CheckProcesses({p1, p2});
    Assert::AreEqual(4ULL, events.size());
    Assert::AreEqual(4ULL, service.GetNotifiedCacheSize());

    // p2 terminates -> 2 entries for PID 1002 must be pruned
    service.CheckProcesses({p1});
    Assert::AreEqual(2ULL, service.GetNotifiedCacheSize());

    // Remove r2 -> entry for r2 must be pruned
    service.SetRules({r1});
    Assert::AreEqual(1ULL, service.GetNotifiedCacheSize());
  }

  TEST_METHOD(ProcessSnapshot_ShouldPopulateCommandLineAndDpiForCurrentProcess) {
    ProcessSnapshotService service;
    auto result = service.GetSnapshot();
    const uint32_t current_pid = GetCurrentProcessId();

    std::shared_ptr<ProcessItem> self_item;
    for (const auto& item : result.items) {
      if (item && item->process_id == current_pid) {
        self_item = item;
        break;
      }
    }

    Assert::IsTrue(self_item != nullptr);
    Assert::IsFalse(self_item->command_line.empty());
    Assert::IsTrue(self_item->dpi_awareness == L"Unaware" ||
                   self_item->dpi_awareness == L"System" ||
                   self_item->dpi_awareness == L"Per-Monitor");
    Assert::IsTrue(self_item->status == ProcessExecutionStatus::kRunning);
  }

  TEST_METHOD(ProcessSnapshot_CpuDeltaShouldIgnoreRecycledPid) {
    ProcessSnapshotService::ProcessTimeTrack prev{};
    prev.start_time = MakeFileTime(1000);
    prev.kernel_time = 100;
    prev.user_time = 200;
    prev.working_set = 4096;

    // 1. Same start_time -> delta is calculated accurately
    ProcessSnapshotService::ProcessTimeTrack same_proc{};
    same_proc.start_time = MakeFileTime(1000);
    same_proc.kernel_time = 200;
    same_proc.user_time = 300;
    same_proc.working_set = 8192;

    ProcessItem item_same;
    ProcessSnapshotService::ApplyProcessMetricsDelta(&prev, same_proc, 1000, &item_same);
    Assert::AreEqual(20.0, item_same.cpu_percent, 0.001);
    Assert::AreEqual(4096LL, item_same.working_set_delta);

    // 2. Different start_time (PID recycled) -> delta must reset to 0
    ProcessSnapshotService::ProcessTimeTrack recycled_proc{};
    recycled_proc.start_time = MakeFileTime(2000);
    recycled_proc.kernel_time = 500;
    recycled_proc.user_time = 500;
    recycled_proc.working_set = 16384;

    ProcessItem item_recycled;
    item_recycled.cpu_percent = 99.0;
    item_recycled.working_set_delta = 999;
    ProcessSnapshotService::ApplyProcessMetricsDelta(&prev, recycled_proc, 1000, &item_recycled);
    Assert::AreEqual(0.0, item_recycled.cpu_percent, 0.001);
    Assert::AreEqual(0LL, item_recycled.working_set_delta);
  }
};
}  // namespace LiteProcManagerTests
