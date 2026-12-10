#ifndef LITE_PROC_MANAGER_SINGLE_INSTANCE_H_
#define LITE_PROC_MANAGER_SINGLE_INSTANCE_H_

#include <windows.h>

namespace lite_proc_manager {

inline constexpr wchar_t kSingleInstanceMutexName[] =
    L"Local\\LiteProcManager_SingleInstance_Mutex";

struct SingleInstanceResult {
  HANDLE mutex = nullptr;  // Owned by the calling thread on success.
  HWND existing_window = nullptr;
  DWORD error = ERROR_SUCCESS;
};

template <typename FindVerifiedWindow>
SingleInstanceResult AcquireSingleInstance(const wchar_t* name,
                                           DWORD timeout_ms,
                                           FindVerifiedWindow find_window) {
  HANDLE mutex = nullptr;
  DWORD create_error = ERROR_SUCCESS;
  const ULONGLONG start = GetTickCount64();
  for (;;) {
    if (!mutex) {
      mutex = CreateMutexW(nullptr, TRUE, name);
      create_error = GetLastError();
      if (mutex && create_error != ERROR_ALREADY_EXISTS) return {mutex};
      if (!mutex && create_error != ERROR_ACCESS_DENIED) {
        return {nullptr, nullptr, create_error};
      }
    }
    // Existing handles from CreateMutexW do not initially grant ownership.
    if (mutex) {
      const DWORD wait = WaitForSingleObject(mutex, 0);
      if (wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED) return {mutex};
      if (wait == WAIT_FAILED) {
        const DWORD error = GetLastError();
        CloseHandle(mutex);
        return {nullptr, nullptr, error};
      }
    }
    if (HWND existing = find_window()) {
      if (mutex) CloseHandle(mutex);
      return {nullptr, existing};
    }
    const ULONGLONG elapsed = GetTickCount64() - start;
    if (elapsed >= timeout_ms) break;
    const DWORD remaining = timeout_ms - static_cast<DWORD>(elapsed);
    Sleep(remaining < 50 ? remaining : 50);
  }

  if (mutex) CloseHandle(mutex);
  return {nullptr, nullptr, mutex ? ERROR_TIMEOUT : create_error};
}

}  // namespace lite_proc_manager

#endif  // LITE_PROC_MANAGER_SINGLE_INSTANCE_H_
