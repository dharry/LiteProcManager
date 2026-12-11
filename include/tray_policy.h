// Copyright 2026 LiteProcManager Authors. All rights reserved.

#ifndef LITE_PROC_MANAGER_TRAY_POLICY_H_
#define LITE_PROC_MANAGER_TRAY_POLICY_H_

namespace lite_proc_manager {

enum class MinimizeAction {
  kHideToTray,     // Hide the window; the tray icon restores it.
  kNormalMinimize  // Leave it minimized on the taskbar.
};

// The window may only be hidden while a tray icon exists to bring it back.
inline MinimizeAction ChooseMinimizeAction(bool tray_icon_registered) {
  return tray_icon_registered ? MinimizeAction::kHideToTray
                              : MinimizeAction::kNormalMinimize;
}

// After the shell recreates the taskbar the icon must be added again. If that
// fails while the window is hidden, the user has no way back, so show it.
inline bool ShouldRestoreWindowAfterTrayRecreate(bool window_hidden,
                                                 bool icon_registered) {
  return window_hidden && !icon_registered;
}

}  // namespace lite_proc_manager

#endif  // LITE_PROC_MANAGER_TRAY_POLICY_H_
