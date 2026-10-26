#include "ui/camera_controls_panel.h"

#include "platform/strings.h"

#include <commctrl.h>

#include <algorithm>
#include <array>
#include <format>

namespace framebird::ui {

using protocol::CameraControl;
using protocol::ControlRange;
using protocol::ControlValue;
using protocol::Orientation;

namespace {

constexpr wchar_t kWindowClass[] = L"FramebirdCameraControls";

// Child ids. Slider rows use kRowBase + 2 * row (slider) and + 1 (Auto / Reset).
constexpr int kLandscapeId = 10;
constexpr int kPortraitId = 11;
constexpr int kLightId = 12;
constexpr int kResetAllId = 13;
constexpr int kRowBase = 100;

// While a slider is dragged, changes go to the phone at most this often.
constexpr uint64_t kDragSendIntervalMs = 50;

// Layout, in DIPs.
constexpr float kMargin = 16;
constexpr float kGap = 8;
constexpr float kLabelWidth = 112;
constexpr float kSliderWidth = 230;
constexpr float kValueWidth = 84;
constexpr float kToggleWidth = 64;
constexpr float kRowHeight = 34;
constexpr float kControlHeight = 24;
constexpr float kClientWidth = kMargin + kLabelWidth + kGap + kSliderWidth + kGap + kValueWidth + kGap +
                               kToggleWidth + kMargin;

// Slider rows, top to bottom. Light has its own row above them.
constexpr std::array kSliderOrder{CameraControl::Brightness, CameraControl::Iso,   CameraControl::ExposureBias,
                                  CameraControl::WhiteBalance, CameraControl::Focus, CameraControl::Zoom};

std::wstring label_for(const ControlRange& range) {
    if (range.control == CameraControl::Zoom && (range.flags & ControlRange::kOpticalZoom) == 0) {
        return L"Zoom (digital)"; // the selected lens has no optical zoom
    }
    if (range.control == CameraControl::ExposureBias) {
        return L"Exposure comp.";
    }
    return win::to_wide(protocol::to_string(range.control));
}

std::wstring value_text(CameraControl control, int32_t value) {
    switch (control) {
    case CameraControl::ExposureBias:
        return value == 0 ? L"0.0 EV" : std::format(L"{:+.1f} EV", value / 100.0);
    case CameraControl::WhiteBalance: return std::format(L"{} K", value);
    case CameraControl::Focus: return std::format(L"{}%", value);
    case CameraControl::Zoom: return std::format(L"{:.1f}×", value / 100.0);
    case CameraControl::Iso:
    case CameraControl::Brightness:
    case CameraControl::Light: break;
    }
    return std::to_wstring(value);
}

std::wstring light_level_name(int32_t level, int32_t levels) {
    if (level == 0) {
        return L"Off";
    }
    if (levels == 1) {
        return L"On";
    }
    if (levels == 3) {
        constexpr std::array kNames{L"Low", L"Medium", L"High"};
        return kNames[static_cast<size_t>(level - 1)];
    }
    return std::format(L"Level {}", level);
}

int32_t steps_of(const ControlRange& range) {
    return std::max(1, (range.max - range.min) / std::max(1, range.step));
}

int32_t position_of(const ControlRange& range, int32_t value) {
    return std::clamp((value - range.min) / std::max(1, range.step), 0, steps_of(range));
}

int32_t value_at(const ControlRange& range, int32_t position) {
    return std::min(range.max, range.min + position * std::max(1, range.step));
}

} // namespace

CameraControlsPanel::CameraControlsPanel(app::ViewActions& actions, const app::ViewState& view)
    : actions_(actions), view_(view) {}

CameraControlsPanel::~CameraControlsPanel() {
    if (window_) {
        DestroyWindow(window_);
    }
    if (font_) {
        DeleteObject(font_);
    }
}

void CameraControlsPanel::show(HWND owner) {
    if (!view_.connected() || !view_.camera_capabilities()) {
        return;
    }
    if (!window_) {
        static const bool registered = [] {
            INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_BAR_CLASSES | ICC_STANDARD_CLASSES};
            InitCommonControlsEx(&controls);
            WNDCLASSEXW wc{sizeof(wc)};
            wc.lpfnWndProc = window_proc;
            wc.hInstance = GetModuleHandleW(nullptr);
            wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            wc.hbrBackground = GetSysColorBrush(COLOR_3DFACE);
            wc.lpszClassName = kWindowClass;
            return RegisterClassExW(&wc) != 0;
        }();
        (void)registered;

        scale_ = static_cast<float>(GetDpiForWindow(owner)) / 96.0f;
        window_ = CreateWindowExW(WS_EX_DLGMODALFRAME | WS_EX_CONTROLPARENT, kWindowClass, L"Camera controls",
                                  WS_POPUP | WS_CAPTION | WS_SYSMENU, 0, 0, px(kClientWidth), px(300), owner,
                                  nullptr, GetModuleHandleW(nullptr), this);
        if (!window_) {
            return;
        }

        // Beside the main window when there's room, otherwise over its right edge.
        RECT owner_rect{};
        GetWindowRect(owner, &owner_rect);
        MONITORINFO monitor{sizeof(monitor)};
        GetMonitorInfoW(MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST), &monitor);
        const int width = px(kClientWidth) + px(24);
        const int x = std::min<int>(owner_rect.right + px(8), monitor.rcWork.right - width);
        SetWindowPos(window_, nullptr, std::max<int>(x, monitor.rcWork.left), owner_rect.top + px(40), 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    built_camera_.reset(); // rebuild for whatever the camera offers now
    update();
    ShowWindow(window_, SW_SHOW);
    SetForegroundWindow(window_);
}

void CameraControlsPanel::hide() {
    if (window_) {
        ShowWindow(window_, SW_HIDE);
    }
}

bool CameraControlsPanel::visible() const {
    return window_ && IsWindowVisible(window_);
}

void CameraControlsPanel::update() {
    if (!window_) {
        return;
    }
    const auto* capabilities = view_.camera_capabilities();
    if (!view_.connected() || !capabilities) {
        hide(); // nothing to adjust until a phone with camera controls is connected
        return;
    }
    if (built_camera_ != view_.camera || built_ranges_ != capabilities->controls) {
        build();
    }
    sync();
}

// ---- Building ---------------------------------------------------------------

int CameraControlsPanel::px(float dips) const {
    return static_cast<int>(dips * scale_ + 0.5f);
}

HWND CameraControlsPanel::add(const wchar_t* window_class, const wchar_t* text, DWORD style, int x, int y,
                              int width, int height, int id) {
    HWND child = CreateWindowExW(0, window_class, text, WS_CHILD | WS_VISIBLE | style, px(static_cast<float>(x)),
                                 px(static_cast<float>(y)), px(static_cast<float>(width)),
                                 px(static_cast<float>(height)), window_,
                                 reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr),
                                 nullptr);
    SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font_), FALSE);
    return child;
}

void CameraControlsPanel::clear_children() {
    while (HWND child = GetWindow(window_, GW_CHILD)) {
        DestroyWindow(child);
    }
    rows_.clear();
    landscape_ = portrait_ = light_ = nullptr;
}

std::vector<ControlRange> CameraControlsPanel::slider_ranges() const {
    std::vector<ControlRange> ranges;
    if (const auto* capabilities = view_.camera_capabilities()) {
        for (const CameraControl control : kSliderOrder) {
            if (const ControlRange* range = capabilities->control(control); range && range->max > range->min) {
                ranges.push_back(*range);
            }
        }
    }
    return ranges;
}

const ControlRange* CameraControlsPanel::light_range() const {
    const auto* capabilities = view_.camera_capabilities();
    const ControlRange* range = capabilities ? capabilities->control(CameraControl::Light) : nullptr;
    return range && range->max > 0 ? range : nullptr;
}

void CameraControlsPanel::build() {
    clear_children();
    if (font_) {
        DeleteObject(font_);
    }
    font_ = CreateFontW(-px(12), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                        CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");

    const auto* capabilities = view_.camera_capabilities();
    built_camera_ = view_.camera;
    built_ranges_ = capabilities ? capabilities->controls : std::vector<ControlRange>{};

    const std::wstring title = std::format(L"Camera controls · {}", win::to_wide(protocol::to_string(view_.camera)));
    SetWindowTextW(window_, title.c_str());

    constexpr int m = static_cast<int>(kMargin);
    constexpr int field = static_cast<int>(kMargin + kLabelWidth + kGap);
    constexpr int full = static_cast<int>(kClientWidth - 2 * kMargin);
    constexpr int h = static_cast<int>(kControlHeight);
    int y = 14;

    // Orientation
    add(WC_STATICW, L"Orientation", SS_LEFT | SS_CENTERIMAGE, m, y, static_cast<int>(kLabelWidth), h);
    landscape_ = add(WC_BUTTONW, L"Landscape", BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP, field, y, 110, h,
                     kLandscapeId);
    portrait_ = add(WC_BUTTONW, L"Portrait", BS_AUTORADIOBUTTON, field + 116, y, 110, h, kPortraitId);
    y += static_cast<int>(kRowHeight);

    // Light: the rear camera's torch. The front camera has none, and Framebird
    // doesn't fake one, so it's explained rather than shown as a broken control.
    add(WC_STATICW, L"Light", SS_LEFT | SS_CENTERIMAGE, m, y, static_cast<int>(kLabelWidth), h);
    if (const ControlRange* light = light_range()) {
        light_ = add(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP | WS_GROUP, field, y, 150, 200,
                     kLightId);
        for (int32_t level = 0; level <= light->max; ++level) {
            SendMessageW(light_, CB_ADDSTRING, 0,
                         reinterpret_cast<LPARAM>(light_level_name(level, light->max).c_str()));
        }
    } else {
        const wchar_t* note = view_.camera == protocol::CameraPosition::Front ? L"The front camera has no light."
                                                                               : L"This camera has no light.";
        add(WC_STATICW, note, SS_LEFT | SS_CENTERIMAGE, field, y, full - field + m, h);
    }
    y += static_cast<int>(kRowHeight) + 4;

    add(WC_STATICW, L"", SS_ETCHEDHORZ, m, y, full, 2);
    y += 12;

    // Manual adjustments
    const auto ranges = slider_ranges();
    if (ranges.empty()) {
        add(WC_STATICW, L"This camera has no manual adjustments.", SS_LEFT | SS_CENTERIMAGE, m, y, full, h);
        y += static_cast<int>(kRowHeight);
    }
    constexpr int value_x = static_cast<int>(kMargin + kLabelWidth + kGap + kSliderWidth + kGap);
    constexpr int toggle_x = static_cast<int>(value_x + kValueWidth + kGap);
    for (const ControlRange& range : ranges) {
        const int id = kRowBase + static_cast<int>(rows_.size()) * 2;
        Row row;
        row.range = range;
        row.label = add(WC_STATICW, label_for(range).c_str(), SS_LEFT | SS_CENTERIMAGE, m, y,
                        static_cast<int>(kLabelWidth), h);
        row.slider = add(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | TBS_BOTH | WS_TABSTOP | WS_GROUP, field,
                         y - 2, static_cast<int>(kSliderWidth), h + 4, id);
        SendMessageW(row.slider, TBM_SETRANGEMIN, FALSE, 0);
        SendMessageW(row.slider, TBM_SETRANGEMAX, FALSE, steps_of(range));
        SendMessageW(row.slider, TBM_SETPAGESIZE, 0, std::max(1, steps_of(range) / 10));
        row.value = add(WC_STATICW, L"", SS_RIGHT | SS_CENTERIMAGE, value_x, y, static_cast<int>(kValueWidth), h);
        row.toggle = range.has_auto()
                         ? add(WC_BUTTONW, L"Auto", BS_AUTOCHECKBOX | WS_TABSTOP, toggle_x, y,
                               static_cast<int>(kToggleWidth), h, id + 1)
                         : add(WC_BUTTONW, L"Reset", BS_PUSHBUTTON | WS_TABSTOP, toggle_x, y,
                               static_cast<int>(kToggleWidth), h, id + 1);
        row.current = INT32_MIN; // force the first sync
        rows_.push_back(row);
        y += static_cast<int>(kRowHeight);
    }

    y += 4;
    add(WC_STATICW, L"Changes apply live. Orientation and quality changes restart the video for a moment.",
        SS_LEFT, m, y, full, 32);
    y += 40;

    add(WC_BUTTONW, L"Reset all", BS_PUSHBUTTON | WS_TABSTOP | WS_GROUP, m, y, 90, 26, kResetAllId);
    add(WC_BUTTONW, L"Close", BS_DEFPUSHBUTTON | WS_TABSTOP, static_cast<int>(kClientWidth - kMargin) - 80, y, 80,
        26, IDCANCEL);
    y += 26 + 14;

    RECT frame{0, 0, px(kClientWidth), px(static_cast<float>(y))};
    AdjustWindowRectExForDpi(&frame, static_cast<DWORD>(GetWindowLongPtrW(window_, GWL_STYLE)), FALSE,
                             static_cast<DWORD>(GetWindowLongPtrW(window_, GWL_EXSTYLE)),
                             static_cast<UINT>(scale_ * 96.0f));
    SetWindowPos(window_, nullptr, 0, 0, frame.right - frame.left, frame.bottom - frame.top,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

// ---- Values -----------------------------------------------------------------

ControlValue CameraControlsPanel::current(const ControlRange& range) const {
    if (view_.camera_state && view_.camera_state->camera == view_.camera) {
        if (const ControlValue* value = view_.camera_state->control(range.control)) {
            return *value;
        }
    }
    return {range.control, range.has_auto(), range.default_value};
}

void CameraControlsPanel::sync() {
    const bool portrait = view_.video.orientation == Orientation::Portrait;
    SendMessageW(landscape_, BM_SETCHECK, portrait ? BST_UNCHECKED : BST_CHECKED, 0);
    SendMessageW(portrait_, BM_SETCHECK, portrait ? BST_CHECKED : BST_UNCHECKED, 0);

    if (const ControlRange* light = light_range(); light && light_ &&
                                                   !SendMessageW(light_, CB_GETDROPPEDSTATE, 0, 0)) {
        const int32_t level = std::clamp(current(*light).value, 0, light->max);
        if (SendMessageW(light_, CB_GETCURSEL, 0, 0) != level) {
            SendMessageW(light_, CB_SETCURSEL, static_cast<WPARAM>(level), 0);
        }
    }

    // Exposure compensation shifts automatic exposure, so it does nothing while ISO is manual.
    bool manual_iso = false;
    for (const Row& row : rows_) {
        if (row.range.control == CameraControl::Iso) {
            manual_iso = !current(row.range).automatic;
        }
    }

    for (Row& row : rows_) {
        if (row.dragging) {
            continue; // the user's hand wins over reports that lag behind it
        }
        const ControlValue value = current(row.range);
        const bool blocked = row.range.control == CameraControl::ExposureBias && manual_iso;
        const bool enabled = !value.automatic && !blocked;
        if (value.automatic == row.automatic && value.value == row.current && enabled == row.enabled) {
            continue;
        }
        row.automatic = value.automatic;
        row.current = value.value;
        row.enabled = enabled;

        SendMessageW(row.slider, TBM_SETPOS, TRUE, position_of(row.range, value.value));
        EnableWindow(row.slider, enabled);
        EnableWindow(row.toggle, !blocked);
        if (row.range.has_auto()) {
            SendMessageW(row.toggle, BM_SETCHECK, value.automatic ? BST_CHECKED : BST_UNCHECKED, 0);
        }
        const std::wstring text = blocked ? L"Needs Auto ISO" : value_text(row.range.control, value.value);
        SetWindowTextW(row.value, text.c_str());
    }
}

void CameraControlsPanel::send(Row& row, bool automatic, int32_t value) {
    row.last_sent_ms = GetTickCount64();
    actions_.set_control({row.range.control, automatic, value});
}

void CameraControlsPanel::on_scroll(HWND slider, int code) {
    const auto row = std::ranges::find(rows_, slider, &Row::slider);
    if (row == rows_.end()) {
        return;
    }
    const auto position = static_cast<int32_t>(SendMessageW(slider, TBM_GETPOS, 0, 0));
    const int32_t value = value_at(row->range, position);
    row->current = value;
    SetWindowTextW(row->value, value_text(row->range.control, value).c_str());

    switch (code) {
    case TB_THUMBTRACK:
        row->dragging = true;
        if (GetTickCount64() - row->last_sent_ms >= kDragSendIntervalMs) {
            send(*row, false, value);
        }
        break;
    case TB_ENDTRACK:
        // Ends both a drag and every keyboard or click step: send where it settled.
        row->dragging = false;
        send(*row, false, value);
        break;
    default: break;
    }
}

void CameraControlsPanel::on_command(int id, int code) {
    switch (id) {
    case kLandscapeId: actions_.select_orientation(Orientation::Landscape); return;
    case kPortraitId: actions_.select_orientation(Orientation::Portrait); return;
    case kLightId:
        if (code == CBN_SELCHANGE) {
            const auto level = static_cast<int32_t>(SendMessageW(light_, CB_GETCURSEL, 0, 0));
            actions_.set_control({CameraControl::Light, false, std::max(0, level)});
        }
        return;
    case kResetAllId: actions_.reset_controls(); return;
    case IDOK:
    case IDCANCEL: hide(); return;
    default: break;
    }

    if (id >= kRowBase && (id - kRowBase) % 2 == 1) {
        const auto index = static_cast<size_t>((id - kRowBase) / 2);
        if (index >= rows_.size()) {
            return;
        }
        Row& row = rows_[index];
        if (row.range.has_auto()) {
            const bool automatic = SendMessageW(row.toggle, BM_GETCHECK, 0, 0) == BST_CHECKED;
            // Turning Auto off starts from the value the camera was using.
            send(row, automatic, current(row.range).value);
        } else {
            send(row, false, row.range.default_value);
        }
    }
}

// ---- Window procedure -------------------------------------------------------

LRESULT CALLBACK CameraControlsPanel::window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_NCCREATE) {
        auto* self = static_cast<CameraControlsPanel*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
        self->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<CameraControlsPanel*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    return self ? self->handle_message(message, wparam, lparam) : DefWindowProcW(window, message, wparam, lparam);
}

LRESULT CameraControlsPanel::handle_message(UINT message, WPARAM wparam, LPARAM lparam) {
    const HWND window = window_;
    switch (message) {
    case WM_COMMAND: on_command(LOWORD(wparam), HIWORD(wparam)); return 0;
    case WM_HSCROLL:
        if (lparam) {
            on_scroll(reinterpret_cast<HWND>(lparam), LOWORD(wparam));
        }
        return 0;
    case WM_CLOSE: hide(); return 0;
    case WM_DPICHANGED: {
        scale_ = static_cast<float>(HIWORD(wparam)) / 96.0f;
        const auto* suggested = reinterpret_cast<const RECT*>(lparam);
        SetWindowPos(window_, nullptr, suggested->left, suggested->top, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        build();
        sync();
        return 0;
    }
    case WM_NCDESTROY: window_ = nullptr; break;
    default: break;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

} // namespace framebird::ui
