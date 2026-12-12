// Copyright 2026 LiteProcManager Authors. All rights reserved.

#ifndef LITE_PROC_MANAGER_ATOMIC_FILE_WRITER_H_
#define LITE_PROC_MANAGER_ATOMIC_FILE_WRITER_H_

#include <windows.h>
#include <sddl.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace lite_proc_manager {
namespace atomic_file_writer_detail {

template <typename T>
struct LocalFreeDeleter {
  void operator()(T* value) const { LocalFree(value); }
};

inline std::unique_ptr<void, LocalFreeDeleter<void>> PrivateFileSecurity() {
  HANDLE token = nullptr;
  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return {};
  std::unique_ptr<void, decltype(&CloseHandle)> token_owner(token, CloseHandle);
  DWORD size = 0;
  GetTokenInformation(token, TokenUser, nullptr, 0, &size);
  if (size == 0) return {};
  std::vector<BYTE> buffer(size);
  if (!GetTokenInformation(token, TokenUser, buffer.data(), size, &size)) {
    return {};
  }
  const auto* user = reinterpret_cast<const TOKEN_USER*>(buffer.data());
  LPWSTR sid_string = nullptr;
  if (!ConvertSidToStringSidW(user->User.Sid, &sid_string)) return {};
  std::unique_ptr<wchar_t, LocalFreeDeleter<wchar_t>> sid_owner(sid_string);

  // P prevents the directory's inheritable ACEs from widening access.
  const std::wstring sddl = std::wstring(L"D:P(A;;FA;;;SY)(A;;FA;;;") +
                            sid_string + L")";
  PSECURITY_DESCRIPTOR descriptor = nullptr;
  if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
          sddl.c_str(), SDDL_REVISION_1, &descriptor, nullptr)) {
    return {};
  }
  return std::unique_ptr<void, LocalFreeDeleter<void>>(descriptor);
}

inline HANDLE CreateStagingFile(const std::wstring& path, bool replacing,
                                std::wstring* staging_path) {
  const auto descriptor = replacing ? PrivateFileSecurity() : nullptr;
  if (replacing && !descriptor) return INVALID_HANDLE_VALUE;
  SECURITY_ATTRIBUTES attributes{sizeof(attributes), descriptor.get(), FALSE};
  static std::atomic<uint32_t> sequence{0};
  for (int attempt = 0; attempt < 16; ++attempt) {
    *staging_path = path + L".tmp." + std::to_wstring(GetCurrentProcessId()) +
                    L"." + std::to_wstring(sequence.fetch_add(
                                1, std::memory_order_relaxed));
    HANDLE file = CreateFileW(
        staging_path->c_str(), GENERIC_WRITE, 0,
        replacing ? &attributes : nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (file != INVALID_HANDLE_VALUE) return file;
    const DWORD error = GetLastError();
    if (error != ERROR_FILE_EXISTS && error != ERROR_ALREADY_EXISTS) break;
  }
  return INVALID_HANDLE_VALUE;
}

}  // namespace atomic_file_writer_detail

inline bool WriteFileAtomically(const std::wstring& path, std::string_view bytes) {
  if (path.empty()) return false;
  const DWORD attributes = GetFileAttributesW(path.c_str());
  const bool replacing = attributes != INVALID_FILE_ATTRIBUTES;
  if (replacing) {
    if (attributes & FILE_ATTRIBUTE_DIRECTORY) return false;
  } else {
    const DWORD error = GetLastError();
    if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) return false;
  }

  std::wstring staging_path;
  HANDLE file = atomic_file_writer_detail::CreateStagingFile(
      path, replacing, &staging_path);
  if (file == INVALID_HANDLE_VALUE) return false;

  bool success = true;
  while (!bytes.empty()) {
    const DWORD count = static_cast<DWORD>((std::min<size_t>)(
        bytes.size(), (std::numeric_limits<DWORD>::max)()));
    DWORD written = 0;
    if (!WriteFile(file, bytes.data(), count, &written, nullptr) || written == 0) {
      success = false;
      break;
    }
    bytes.remove_prefix(written);
  }
  if (success && !FlushFileBuffers(file)) success = false;
  if (!CloseHandle(file)) success = false;
  if (success) {
    // ReplaceFile preserves the original DACL without the ignore-ACL flags.
    // An initial save must not overwrite another writer's newly created file.
    success = replacing
                  ? ReplaceFileW(path.c_str(), staging_path.c_str(), nullptr, 0,
                                 nullptr, nullptr) != FALSE
                  : MoveFileExW(staging_path.c_str(), path.c_str(),
                                MOVEFILE_WRITE_THROUGH) != FALSE;
  }
  if (!success) DeleteFileW(staging_path.c_str());
  return success;
}

}  // namespace lite_proc_manager

#endif  // LITE_PROC_MANAGER_ATOMIC_FILE_WRITER_H_
