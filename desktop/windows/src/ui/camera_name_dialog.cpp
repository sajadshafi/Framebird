#include "ui/camera_name_dialog.h"

#include "resources/resource.h"

namespace framebird::ui {

namespace {

constexpr int kMaxLength = 64;

struct DialogState {
    std::wstring current;
    std::wstring fallback; // shown by "Use default"
    std::wstring result;
};

INT_PTR CALLBACK dialog_proc(HWND dialog, UINT message, WPARAM wparam, LPARAM lparam) {
    auto* state = reinterpret_cast<DialogState*>(GetWindowLongPtrW(dialog, DWLP_USER));
    switch (message) {
    case WM_INITDIALOG: {
        state = reinterpret_cast<DialogState*>(lparam);
        SetWindowLongPtrW(dialog, DWLP_USER, lparam);
        HWND edit = GetDlgItem(dialog, IDC_CAMERA_NAME_EDIT);
        SendMessageW(edit, EM_LIMITTEXT, kMaxLength, 0);
        SetWindowTextW(edit, state->current.c_str());
        SendMessageW(edit, EM_SETSEL, 0, -1);
        SetFocus(edit);
        return FALSE; // focus set by hand
    }
    case WM_COMMAND:
        switch (LOWORD(wparam)) {
        case IDC_CAMERA_NAME_RESET:
            SetDlgItemTextW(dialog, IDC_CAMERA_NAME_EDIT, state->fallback.c_str());
            return TRUE;
        case IDOK: {
            wchar_t text[kMaxLength + 1] = {};
            GetDlgItemTextW(dialog, IDC_CAMERA_NAME_EDIT, text, kMaxLength + 1);
            state->result = text;
            EndDialog(dialog, IDOK);
            return TRUE;
        }
        case IDCANCEL: EndDialog(dialog, IDCANCEL); return TRUE;
        default: break;
        }
        break;
    default: break;
    }
    return FALSE;
}

} // namespace

std::optional<std::wstring> ask_camera_name(HWND owner, const std::wstring& current, const std::wstring& fallback) {
    DialogState state{current, fallback, {}};
    const INT_PTR result = DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_CAMERA_NAME), owner,
                                           dialog_proc, reinterpret_cast<LPARAM>(&state));
    if (result != IDOK) {
        return std::nullopt;
    }
    return state.result;
}

} // namespace framebird::ui
