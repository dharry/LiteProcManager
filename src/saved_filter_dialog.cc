// Copyright 2026 LiteProcManager Authors. All rights reserved.

#include "saved_filter_dialog.h"

#include <algorithm>
#include <cwctype>
#include <iterator>

#include "language_manager.h"
#include "resource.h"
#include "theme_manager.h"

namespace lite_proc_manager {
namespace {

const wchar_t* Label(StringId id) { return LanguageManager::GetString(id); }

struct DialogState {
  AppTheme theme;
  HFONT font;
  std::vector<SavedProcessFilter>& filters;
};

struct NameDialogState : DialogState {
  SavedProcessFilter filter;
  bool renaming;
};

void InitializeDialog(HWND hwnd, DialogState& state, StringId title) {
  SetWindowTextW(hwnd, Label(title));
  SetDlgItemTextW(hwnd, IDCANCEL, Label(StringId::kBtnCancel));
  ThemeManager::ApplyTheme(hwnd, state.theme);
  ThemeManager::ApplyFontToWindowTree(hwnd, state.font);
  for (HWND child = GetWindow(hwnd, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
    SetWindowTheme(child, state.theme == AppTheme::kDark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
  }
}

INT_PTR DialogColor(AppTheme theme, UINT msg, WPARAM wparam) {
  const auto& palette = ThemeManager::GetPalette(theme);
  switch (msg) {
    case WM_CTLCOLORDLG:
      return reinterpret_cast<INT_PTR>(palette.window_brush);
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
      SetTextColor(reinterpret_cast<HDC>(wparam), palette.text_primary);
      SetBkColor(reinterpret_cast<HDC>(wparam), palette.window_background);
      return reinterpret_cast<INT_PTR>(palette.window_brush);
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
      SetTextColor(reinterpret_cast<HDC>(wparam), palette.text_primary);
      SetBkColor(reinterpret_cast<HDC>(wparam), palette.control_background);
      return reinterpret_cast<INT_PTR>(palette.control_brush);
  }
  return FALSE;
}

std::wstring Summary(const SavedProcessFilter& filter) {
  std::wstring condition = L"—";
  if (!filter.value.empty()) {
    condition = LanguageManager::GetColumnHeaderText(filter.column) + L" " +
                MonitorRule::OperatorToString(filter.op) + L" " + filter.value;
  }
  std::wstring sort = L"—";
  if (filter.sort_column) {
    sort = LanguageManager::GetColumnHeaderText(*filter.sort_column) +
           (filter.ascending ? L" ↑" : L" ↓");
  }
  const auto* format = Label(StringId::kFilterSummary);
  const auto* query = filter.query.empty() ? L"—" : filter.query.c_str();
  std::wstring summary(wcslen(format) + wcslen(query) + condition.size() + sort.size() + 1, L'\0');
  int size = swprintf_s(summary.data(), summary.size(), format, query, condition.c_str(), sort.c_str());
  if (size < 0) return {};
  summary.resize(size);
  return summary;
}

std::wstring ReadName(HWND hwnd) {
  wchar_t text[256]{};
  GetDlgItemTextW(hwnd, IDC_PRESET_NAME, text, static_cast<int>(std::size(text)));
  std::wstring name(text);
  auto nonspace = [](wchar_t c) { return !std::iswspace(c); };
  auto first = std::find_if(name.begin(), name.end(), nonspace);
  auto last = std::find_if(name.rbegin(), name.rend(), nonspace).base();
  return first < last ? std::wstring(first, last) : std::wstring();
}

INT_PTR CALLBACK NameProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
  auto* state = reinterpret_cast<NameDialogState*>(GetWindowLongPtrW(hwnd, DWLP_USER));
  if (msg == WM_INITDIALOG) {
    state = reinterpret_cast<NameDialogState*>(lparam);
    SetWindowLongPtrW(hwnd, DWLP_USER, lparam);
    InitializeDialog(hwnd, *state, state->renaming ? StringId::kRenameFilter : StringId::kSaveFilter);
    SetDlgItemTextW(hwnd, IDC_PRESET_NAME_LABEL, Label(StringId::kFilterName));
    SetDlgItemTextW(hwnd, IDOK, Label(StringId::kBtnSave));
    SendDlgItemMessageW(hwnd, IDC_PRESET_NAME, EM_SETLIMITTEXT, 255, 0);
    SetDlgItemTextW(hwnd, IDC_PRESET_NAME, state->filter.name.c_str());
    SetDlgItemTextW(hwnd, IDC_PRESET_SUMMARY, Summary(state->filter).c_str());
    EnableWindow(GetDlgItem(hwnd, IDOK), !state->filter.name.empty());
    return TRUE;
  }
  if (!state) return FALSE;
  if (msg == WM_COMMAND) {
    switch (LOWORD(wparam)) {
      case IDC_PRESET_NAME:
        if (HIWORD(wparam) == EN_CHANGE) EnableWindow(GetDlgItem(hwnd, IDOK), !ReadName(hwnd).empty());
        return TRUE;
      case IDOK: {
        auto name = ReadName(hwnd);
        if (name.empty()) return TRUE;
        auto duplicate = std::find_if(state->filters.begin(), state->filters.end(),
                                      [&](const auto& f) { return f.name == name; });
        if (duplicate != state->filters.end() && (!state->renaming || state->filter.name != name)) {
          if (state->renaming) {
            MessageBoxW(hwnd, Label(StringId::kDuplicateFilter), Label(StringId::kRenameFilter), MB_OK);
            return TRUE;
          }
          if (MessageBoxW(hwnd, Label(StringId::kOverwriteFilter), name.c_str(),
                          MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDYES) return TRUE;
        }
        state->filter.name = std::move(name);
        EndDialog(hwnd, IDOK);
        return TRUE;
      }
      case IDCANCEL:
        EndDialog(hwnd, IDCANCEL);
        return TRUE;
    }
  }
  return DialogColor(state->theme, msg, wparam);
}

bool EditName(HWND owner, NameDialogState& state) {
  return DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_FILTER_NAME), owner,
                         NameProc, reinterpret_cast<LPARAM>(&state)) == IDOK;
}

void PopulateList(HWND hwnd, const DialogState& state, int index) {
  HWND list = GetDlgItem(hwnd, IDC_PRESET_LIST);
  SendMessageW(list, LB_RESETCONTENT, 0, 0);
  for (const auto& filter : state.filters) {
    SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(filter.name.c_str()));
  }
  const bool populated = !state.filters.empty();
  if (populated) SendMessageW(list, LB_SETCURSEL, (std::min)(index, static_cast<int>(state.filters.size()) - 1), 0);
  EnableWindow(GetDlgItem(hwnd, IDC_PRESET_RENAME), populated);
  EnableWindow(GetDlgItem(hwnd, IDC_PRESET_DELETE), populated);
}

INT_PTR CALLBACK ManagerProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
  auto* state = reinterpret_cast<DialogState*>(GetWindowLongPtrW(hwnd, DWLP_USER));
  if (msg == WM_INITDIALOG) {
    state = reinterpret_cast<DialogState*>(lparam);
    SetWindowLongPtrW(hwnd, DWLP_USER, lparam);
    InitializeDialog(hwnd, *state, StringId::kManageFilters);
    SetDlgItemTextW(hwnd, IDOK, Label(StringId::kBtnOk));
    SetDlgItemTextW(hwnd, IDC_PRESET_RENAME, Label(StringId::kRenameFilter));
    SetDlgItemTextW(hwnd, IDC_PRESET_DELETE, Label(StringId::kBtnDelete));
    PopulateList(hwnd, *state, 0);
    return TRUE;
  }
  if (!state) return FALSE;
  if (msg == WM_COMMAND) {
    const int id = LOWORD(wparam);
    if (id == IDOK || id == IDCANCEL) {
      EndDialog(hwnd, id);
      return TRUE;
    }
    if (id == IDC_PRESET_RENAME || id == IDC_PRESET_DELETE) {
      int index = static_cast<int>(SendDlgItemMessageW(hwnd, IDC_PRESET_LIST, LB_GETCURSEL, 0, 0));
      if (index < 0 || static_cast<size_t>(index) >= state->filters.size()) return TRUE;
      auto& filter = state->filters[index];
      if (id == IDC_PRESET_RENAME) {
        NameDialogState edit{*state, filter, true};
        if (!EditName(hwnd, edit)) return TRUE;
        filter.name = std::move(edit.filter.name);
      } else {
        if (MessageBoxW(hwnd, Label(StringId::kDeleteFilter), filter.name.c_str(),
                        MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDYES) return TRUE;
        state->filters.erase(state->filters.begin() + index);
      }
      PopulateList(hwnd, *state, index);
      return TRUE;
    }
  }
  return DialogColor(state->theme, msg, wparam);
}

}  // namespace

bool SaveFilterDialog(HWND owner, AppTheme theme, HFONT font, SavedProcessFilter filter,
                      std::vector<SavedProcessFilter>& filters) {
  NameDialogState state{{theme, font, filters}, std::move(filter), false};
  if (!EditName(owner, state)) return false;
  auto existing = std::find_if(filters.begin(), filters.end(),
                               [&](const auto& f) { return f.name == state.filter.name; });
  if (existing == filters.end()) filters.push_back(std::move(state.filter));
  else *existing = std::move(state.filter);
  return true;
}

bool ManageFiltersDialog(HWND owner, AppTheme theme, HFONT font,
                         std::vector<SavedProcessFilter>& filters) {
  DialogState state{theme, font, filters};
  return DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_FILTER_MANAGER), owner,
                         ManagerProc, reinterpret_cast<LPARAM>(&state)) == IDOK;
}

}  // namespace lite_proc_manager
