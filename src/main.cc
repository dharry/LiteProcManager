#include <windows.h>
#include <commctrl.h>

#include <iterator>

#include "main_window.h"
#include "language_manager.h"
#include "single_instance.h"

#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace {
HANDLE g_single_instance_mutex = nullptr;

bool IsSameExecutableWindow(HWND hwnd) {
  DWORD window_pid = 0;
  GetWindowThreadProcessId(hwnd, &window_pid);
  if (window_pid == 0) {
    return false;
  }

  wchar_t self_path[MAX_PATH * 2] = {0};
  DWORD self_len = GetModuleFileNameW(
      nullptr, self_path, static_cast<DWORD>(std::size(self_path)));
  if (self_len == 0 || self_len >= std::size(self_path)) {
    return false;
  }

  HANDLE process =
      OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, window_pid);
  if (!process) {
    return false;
  }

  wchar_t target_path[MAX_PATH * 2] = {0};
  DWORD target_len = static_cast<DWORD>(std::size(target_path));
  BOOL queried =
      QueryFullProcessImageNameW(process, 0, target_path, &target_len);
  CloseHandle(process);
  if (!queried) {
    return false;
  }

  return _wcsicmp(self_path, target_path) == 0;
}
}  // namespace

// Releases the single-instance lock before this process relaunches itself
// (self-restart / restart-as-admin). Without this, the freshly spawned
// process can start and probe the mutex before this process has fully torn
// down, see ERROR_ALREADY_EXISTS, and quit thinking another instance is
// already running - i.e. the "restart" silently does nothing.
void ReleaseSingleInstanceLock() {
  if (g_single_instance_mutex != nullptr) {
    ReleaseMutex(g_single_instance_mutex);
    CloseHandle(g_single_instance_mutex);
    g_single_instance_mutex = nullptr;
  }
}

// Re-establishes the single-instance lock after a restart attempt was
// aborted (e.g. the UAC prompt was cancelled), so this still-running
// process stays protected against a duplicate launch.
bool RestoreSingleInstanceLock() {
  g_single_instance_mutex = lite_proc_manager::AcquireSingleInstance(
      lite_proc_manager::kSingleInstanceMutexName, 0, [] { return nullptr; }).mutex;
  return g_single_instance_mutex != nullptr;
}

int WINAPI wWinMain(_In_ HINSTANCE hInstance,
                    _In_opt_ HINSTANCE /*hPrevInstance*/,
                    _In_ LPWSTR /*pCmdLine*/,
                    _In_ int nCmdShow) {
  using namespace lite_proc_manager;
  constexpr DWORD kInstanceStartupWaitMs = 2000;
  const auto instance = AcquireSingleInstance(
      kSingleInstanceMutexName, kInstanceStartupWaitMs, [] {
        HWND hwnd = nullptr;
        while ((hwnd = FindWindowExW(nullptr, hwnd, L"LiteProcManagerMainWindow",
                                    nullptr)) != nullptr) {
          if (IsSameExecutableWindow(hwnd)) return hwnd;
        }
        return static_cast<HWND>(nullptr);
      });
  if (HWND existing_hwnd = instance.existing_window) {
    if (!IsWindowVisible(existing_hwnd) || IsIconic(existing_hwnd)) {
      ShowWindow(existing_hwnd, SW_SHOW);
      ShowWindow(existing_hwnd, SW_RESTORE);
    } else {
      ShowWindow(existing_hwnd, SW_SHOW);
    }
    SetForegroundWindow(existing_hwnd);
    return 0;
  }
  if (!instance.mutex) {
    LanguageManager::Initialize(AppLanguage::kAuto);
    const auto message = std::wstring(LanguageManager::GetString(
                             StringId::kMsgSingleInstanceFailed)) +
                         L" (" + std::to_wstring(instance.error) + L")";
    MessageBoxW(nullptr, message.c_str(), LanguageManager::GetString(StringId::kAppTitle),
                MB_OK | MB_ICONERROR);
    return 1;
  }

  g_single_instance_mutex = instance.mutex;

  HRESULT com_result = CoInitializeEx(
      nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

  int exit_code = 0;
  {
    lite_proc_manager::MainWindow main_window;
    if (main_window.Create(hInstance, nCmdShow)) {
      exit_code = main_window.RunMessageLoop();
    } else {
      exit_code = 1;
    }
  }

  // A restart flow may have already released and cleared this via
  // ReleaseSingleInstanceLock().
  ReleaseSingleInstanceLock();
  if (SUCCEEDED(com_result)) {
    CoUninitialize();
  }
  return exit_code;
}
