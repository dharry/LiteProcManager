// Copyright 2026 LiteProcManager Authors. All rights reserved.

#ifndef LITE_PROC_MANAGER_SAVED_FILTER_DIALOG_H_
#define LITE_PROC_MANAGER_SAVED_FILTER_DIALOG_H_

#include "app_settings.h"

namespace lite_proc_manager {

bool SaveFilterDialog(HWND owner, AppTheme theme, HFONT font, SavedProcessFilter filter,
                      std::vector<SavedProcessFilter>& filters);
bool ManageFiltersDialog(HWND owner, AppTheme theme, HFONT font,
                         std::vector<SavedProcessFilter>& filters);

}  // namespace lite_proc_manager

#endif  // LITE_PROC_MANAGER_SAVED_FILTER_DIALOG_H_
