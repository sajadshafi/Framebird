#include "ui/camera_controls_panel.h"

#include "platform/strings.h"

#include <commctrl.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cwctype>
#include <format>

namespace framebird::ui {

using protocol::CameraControl;
using protocol::ControlRange;
using protocol::ControlValue;
using protocol::Orientation;

namespace {

constexpr wchar_t kWindowClass[] = L"FramebirdCameraControls";

// Child ids. Row i uses kRowBase + 4 * i (slider), + 1 (pencil), + 2 (number box), + 3 (arrows).
constexpr int kLightId = 10;
constexpr int kMirrorId = 11;
constexpr int kFlipId = 12;
constexpr int kSwitchCameraId = 13;
constexpr int kPortraitId = 14;
constexpr int kResetId = 15;
constexpr int kRowBase = 100;

// While a slider is dragged, changes go to the phone at most this often.
constexpr uint64_t kDragSendIntervalMs = 50;
// Exposure time moves in thirds of a stop, like a camera's shutter dial.
constexpr double kLogStepsPerStop = 3.0;

// Layout, in DIPs, after the iVCam-style reference: icon, pencil, slider, number box with arrows.
constexpr float kMargin = 14;
constexpr float kIconX = kMargin;
constexpr float kIconWidth = 28;
constexpr float kToggleX = kIconX + kIconWidth + 2;
constexpr float kToggleWidth = 30;
constexpr float kSliderX = kToggleX + kToggleWidth + 6;
constexpr float kSliderWidth = 270;
constexpr float kEditX = kSliderX + kSliderWidth + 8;
constexpr float kEditWidth = 58;
constexpr float kSpinWidth = 18;
constexpr float kClientWidth = kEditX + kEditWidth + kSpinWidth + kMargin;
constexpr float kRowHeight = 34;
constexpr float kControlHeight = 24;
constexpr float kToolHeight = 30;

// Segoe MDL2 Assets glyphs
constexpr wchar_t kGlyphSun = L'';
constexpr wchar_t kGlyphPencil = L'';
constexpr wchar_t kGlyphThermometer = L'';
constexpr wchar_t kGlyphFocus = L'';
constexpr wchar_t kGlyphZoom = L'';
constexpr wchar_t kGlyphMirror = L'';
constexpr wchar_t kGlyphSwitchCamera = L'';
constexpr wchar_t kGlyphRotate = L'';
constexpr wchar_t kGlyphReset = L'';
constexpr wchar_t kGlyphBattery0 = L''; // E850…E859: empty to 90 %
constexpr wchar_t kGlyphBatteryFull = L'';
// Segoe UI Symbol glyphs
constexpr wchar_t kSymbolTint = L'◐';
constexpr wchar_t kSymbolFlip = L'⇅';
constexpr wchar_t kSymbolLight = L'⚡';

// Slider rows, top to bottom. Light, mirror and flip live in the toolbar.
constexpr std::array kSliderOrder{CameraControl::ExposureTime, CameraControl::Brightness, CameraControl::Iso,
                                  CameraControl::ExposureBias, CameraControl::WhiteBalance, CameraControl::Tint,
                                  CameraControl::Focus,        CameraControl::Zoom};

std::wstring description(const ControlRange& range) {
    switch (range.control) {
    case CameraControl::ExposureTime:
        return L"Exposure time (brightness). Press the pencil to set it by hand. While exposure time or ISO is "
               L"manual, the other one holds its last automatic value.";
    case CameraControl::Brightness: return L"Brightness";
    case CameraControl::Iso: return L"ISO (sensor sensitivity). Press the pencil to set it by hand.";
    case CameraControl::ExposureBias:
        return L"Exposure compensation: brighter or darker than automatic exposure. Works while exposure time and "
               L"ISO are automatic.";
    case CameraControl::WhiteBalance:
        return L"White balance (colour temperature in Kelvin). Press the pencil to set it by hand.";
    case CameraControl::Tint: return L"Tint: green (−) to magenta (+). Works while white balance is set by hand.";
    case CameraControl::Focus:
        return L"Focus: 0 is nearest, 100 farthest. Press the pencil to set it by hand.";
    case CameraControl::Zoom:
        return (range.flags & ControlRange::kOpticalZoom) ? L"Zoom" : L"Zoom (digital: this lens has no optical zoom)";
    default: break;
    }
    return win::to_wide(protocol::to_string(range.control));
}

bool log_scale(const ControlRange& range) {
    return (range.flags & ControlRange::kLogScale) != 0 && range.min > 0;
}

int32_t steps_of(const ControlRange& range) {
    if (log_scale(range)) {
        return std::max(1, static_cast<int32_t>(std::lround(
                               kLogStepsPerStop * std::log2(static_cast<double>(range.max) / range.min))));
    }
    return std::max(1, (range.max - range.min) / std::max(1, range.step));
}

int32_t position_of(const ControlRange& range, int32_t value) {
    if (log_scale(range)) {
        const double ratio = static_cast<double>(std::max(value, range.min)) / range.min;
        return std::clamp(static_cast<int32_t>(std::lround(kLogStepsPerStop * std::log2(ratio))), 0, steps_of(range));
    }
    return std::clamp((value - range.min) / std::max(1, range.step), 0, steps_of(range));
}

int32_t value_at(const ControlRange& range, int32_t position) {
    if (log_scale(range)) {
        const double value = range.min * std::pow(2.0, position / kLogStepsPerStop);
        return std::clamp(static_cast<int32_t>(std::lround(value)), range.min, range.max);
    }
    return std::min(range.max, range.min + position * std::max(1, range.step));
}

// A typed value, kept in range and on the range's steps.
int32_t snapped(const ControlRange& range, int32_t value) {
    value = std::clamp(value, range.min, range.max);
    if (log_scale(range)) {
        return value;
    }
    const int32_t step = std::max(1, range.step);
    return std::min(range.max, range.min + (value - range.min + step / 2) / step * step);
}

// What the number box shows: bare numbers like the reference, a shutter as "1/60".
std::wstring edit_text(CameraControl control, int32_t value) {
    switch (control) {
    case CameraControl::ExposureTime:
        return value > 0 ? std::format(L"1/{}", std::lround(1'000'000.0 / value)) : std::wstring{};
    case CameraControl::ExposureBias: return value == 0 ? L"0" : std::format(L"{:+.1f}", value / 100.0);
    case CameraControl::Zoom: return std::format(L"{:.1f}", value / 100.0);
    case CameraControl::Tint: return value == 0 ? L"0" : std::format(L"{:+}", value);
    default: break;
    }
    return std::to_wstring(value);
}

std::optional<int32_t> parse_text(CameraControl control, std::wstring text) {
    std::erase_if(text, [](wchar_t c) { return std::iswspace(c) || c == L'×' || c == L'x' || c == L'K'; });
    if (text.empty()) {
        return std::nullopt;
    }
    try {
        switch (control) {
        case CameraControl::ExposureTime: {
            // "1/60" or just "60" mean a sixtieth of a second.
            const double denominator = std::stod(text.starts_with(L"1/") ? text.substr(2) : text);
            if (denominator <= 0) {
                return std::nullopt;
            }
            return static_cast<int32_t>(std::lround(1'000'000.0 / denominator));
        }
        case CameraControl::ExposureBias:
        case CameraControl::Zoom: return static_cast<int32_t>(std::lround(std::stod(text) * 100));
        default: return static_cast<int32_t>(std::lround(std::stod(text)));
        }
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

std::wstring zoom_factor(int32_t value) {
    return std::format(L"{:.1f}×", value / 100.0);
}

} // namespace

CameraControlsPanel::CameraControlsPanel(app::ViewActions& actions, const app::ViewState& view)
    : actions_(actions), view_(view) {}

CameraControlsPanel::~CameraControlsPanel() {
    if (window_) {
        DestroyWindow(window_);
    }
    for (HFONT font : {font_, icon_font_, symbol_font_, label_font_}) {
        if (font) {
            DeleteObject(font);
        }
    }
}

void CameraControlsPanel::show(HWND owner) {
    if (!view_.connected()) {
        return;
    }
    if (!window_) {
        static const bool registered = [] {
            INITCOMMONCONTROLSEX controls{sizeof(controls),
                                          ICC_BAR_CLASSES | ICC_STANDARD_CLASSES | ICC_UPDOWN_CLASS};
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
        window_ = CreateWindowExW(WS_EX_DLGMODALFRAME | WS_EX_CONTROLPARENT, kWindowClass, L"Camera settings",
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
    if (!view_.connected()) {
        hide(); // nothing to adjust until a phone is connected
        return;
    }
    const auto* capabilities = view_.camera_capabilities();
    const bool outdated = capabilities == nullptr;
    if (built_camera_ != view_.camera || built_outdated_ != outdated ||
        (capabilities && built_ranges_ != capabilities->controls)) {
        build();
    }
    if (!outdated) {
        sync();
    }
}

// ---- Building ---------------------------------------------------------------

int CameraControlsPanel::px(float dips) const {
    return static_cast<int>(dips * scale_ + 0.5f);
}

HWND CameraControlsPanel::add(const wchar_t* window_class, const wchar_t* text, DWORD style, float x, float y,
                              float width, float height, int id, HFONT font) {
    HWND child = CreateWindowExW(0, window_class, text, WS_CHILD | WS_VISIBLE | style, px(x), px(y), px(width),
                                 px(height), window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                 GetModuleHandleW(nullptr), nullptr);
    SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font ? font : font_), FALSE);
    return child;
}

void CameraControlsPanel::tip(HWND control, const std::wstring& text) {
    TTTOOLINFOW tool{sizeof(tool)};
    tool.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    tool.hwnd = window_;
    tool.uId = reinterpret_cast<UINT_PTR>(control);
    tool.lpszText = const_cast<wchar_t*>(text.c_str());
    SendMessageW(tooltip_, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
}

void CameraControlsPanel::clear_children() {
    while (HWND child = GetWindow(window_, GW_CHILD)) {
        DestroyWindow(child);
    }
    if (tooltip_) {
        DestroyWindow(tooltip_);
        tooltip_ = nullptr;
    }
    rows_.clear();
    battery_icon_ = battery_text_ = light_ = mirror_ = flip_ = switch_camera_ = portrait_ = nullptr;
    shown_light_.clear();
}

const ControlRange* CameraControlsPanel::range(CameraControl control) const {
    const auto* capabilities = view_.camera_capabilities();
    const ControlRange* found = capabilities ? capabilities->control(control) : nullptr;
    return found && found->max > found->min ? found : nullptr;
}

void CameraControlsPanel::build() {
    clear_children();
    for (HFONT font : {font_, icon_font_, symbol_font_, label_font_}) {
        if (font) {
            DeleteObject(font);
        }
    }
    const auto make_font = [&](int size, int weight, const wchar_t* face) {
        return CreateFontW(-px(static_cast<float>(size)), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
    };
    font_ = make_font(12, FW_NORMAL, L"Segoe UI");
    icon_font_ = make_font(16, FW_NORMAL, L"Segoe MDL2 Assets");
    symbol_font_ = make_font(16, FW_NORMAL, L"Segoe UI Symbol");
    label_font_ = make_font(10, FW_BOLD, L"Segoe UI");

    tooltip_ = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, 0,
                               0, 0, 0, window_, nullptr, GetModuleHandleW(nullptr), nullptr);
    SendMessageW(tooltip_, TTM_SETMAXTIPWIDTH, 0, px(320));

    const auto* capabilities = view_.camera_capabilities();
    built_camera_ = view_.camera;
    built_ranges_ = capabilities ? capabilities->controls : std::vector<ControlRange>{};
    built_outdated_ = capabilities == nullptr;

    const std::wstring title = std::format(L"Camera settings · {}", win::to_wide(protocol::to_string(view_.camera)));
    SetWindowTextW(window_, title.c_str());

    const float h = kControlHeight;
    float y = 12;

    if (built_outdated_) {
        // The phone runs a Framebird from before camera settings existed: say exactly which
        // and what to do, instead of showing nothing.
        const std::string& version = view_.device_info.app_version;
        const std::wstring found =
            version.empty()
                ? std::wstring(L"The Framebird app on this iPhone is an older build: it reports neither its "
                               L"version nor its cameras, so camera settings, 1440p and 4K aren't available.")
                : std::format(L"Framebird {} on this iPhone didn't report its cameras, so camera settings, "
                              L"1440p and 4K aren't available.",
                              win::to_wide(version));
        const std::wstring text =
            found + L"\n\nInstall the newest Framebird build on the iPhone, open it, then reconnect. The "
                    L"iPhone app shows its version and build under About (the ⓘ button); any build that shows "
                    L"one supports camera settings.";
        add(WC_STATICW, text.c_str(), SS_LEFT, kMargin, y, kClientWidth - 2 * kMargin, 120);
        y += 128;
        add(WC_BUTTONW, L"OK", BS_DEFPUSHBUTTON | WS_TABSTOP, kClientWidth - kMargin - 76, y, 76, kToolHeight, IDOK);
        y += kToolHeight + 12;
        RECT frame{0, 0, px(kClientWidth), px(y)};
        AdjustWindowRectExForDpi(&frame, static_cast<DWORD>(GetWindowLongPtrW(window_, GWL_STYLE)), FALSE,
                                 static_cast<DWORD>(GetWindowLongPtrW(window_, GWL_EXSTYLE)),
                                 static_cast<UINT>(scale_ * 96.0f));
        SetWindowPos(window_, nullptr, 0, 0, frame.right - frame.left, frame.bottom - frame.top,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        return;
    }

    // Adjustment rows
    for (const CameraControl control : kSliderOrder) {
        const ControlRange* found = range(control);
        if (!found) {
            continue;
        }
        const int id = kRowBase + static_cast<int>(rows_.size()) * 4;
        Row row;
        row.range = *found;

        if (control == CameraControl::Iso || control == CameraControl::ExposureBias) {
            row.icon = add(WC_STATICW, control == CameraControl::Iso ? L"ISO" : L"EV",
                           SS_CENTER | SS_CENTERIMAGE | SS_NOTIFY, kIconX, y, kIconWidth, h, 0, label_font_);
        } else {
            wchar_t glyph = kGlyphSun;
            HFONT font = icon_font_;
            switch (control) {
            case CameraControl::WhiteBalance: glyph = kGlyphThermometer; break;
            case CameraControl::Tint:
                glyph = kSymbolTint;
                font = symbol_font_;
                break;
            case CameraControl::Focus: glyph = kGlyphFocus; break;
            case CameraControl::Zoom: glyph = kGlyphZoom; break;
            default: break;
            }
            row.icon = add(WC_STATICW, std::wstring(1, glyph).c_str(), SS_CENTER | SS_CENTERIMAGE | SS_NOTIFY,
                           kIconX, y, kIconWidth, h, 0, font);
        }
        tip(row.icon, description(row.range));

        if (row.range.has_auto()) {
            row.toggle = add(WC_BUTTONW, std::wstring(1, kGlyphPencil).c_str(),
                             BS_AUTOCHECKBOX | BS_PUSHLIKE | WS_TABSTOP | WS_GROUP, kToggleX, y, kToggleWidth, h,
                             id + 1, icon_font_);
            tip(row.toggle, L"Pressed: set by hand. Released: automatic.");
        } else if (control == CameraControl::Zoom) {
            row.toggle = add(WC_STATICW, L"", SS_CENTER | SS_CENTERIMAGE, kToggleX - 4, y, kToggleWidth + 8, h);
        }

        row.slider = add(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | TBS_BOTH | WS_TABSTOP |
                                                   (row.range.has_auto() ? 0 : WS_GROUP),
                         kSliderX, y - 2, kSliderWidth, h + 4, id);
        SendMessageW(row.slider, TBM_SETRANGEMIN, FALSE, 0);
        SendMessageW(row.slider, TBM_SETRANGEMAX, FALSE, steps_of(row.range));
        SendMessageW(row.slider, TBM_SETPAGESIZE, 0, std::max(1, steps_of(row.range) / 10));
        tip(row.slider, description(row.range));

        row.edit = add(WC_EDITW, L"", ES_RIGHT | ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP, kEditX, y, kEditWidth, h,
                       id + 2);
        row.spin = add(UPDOWN_CLASSW, L"", UDS_ARROWKEYS, kEditX + kEditWidth, y, kSpinWidth, h, id + 3);
        // The arrows step the value through the slider's notches; their own position never runs out.
        SendMessageW(row.spin, UDM_SETRANGE32, static_cast<WPARAM>(-1'000'000), 1'000'000);
        SendMessageW(row.spin, UDM_SETPOS32, 0, 0);

        row.current = INT32_MIN; // force the first sync
        rows_.push_back(row);
        y += kRowHeight;
    }
    if (rows_.empty()) {
        add(WC_STATICW, L"This camera has no manual adjustments.", SS_LEFT | SS_CENTERIMAGE, kMargin, y,
            kClientWidth - 2 * kMargin, h);
        y += kRowHeight;
    }

    // Toolbar: battery, then the light and picture toggles, then OK.
    y += 8;
    battery_icon_ = add(WC_STATICW, L"", SS_CENTER | SS_CENTERIMAGE | SS_NOTIFY, kMargin, y, 22, kToolHeight, 0,
                        icon_font_);
    battery_text_ = add(WC_STATICW, L"", SS_LEFT | SS_CENTERIMAGE, kMargin + 24, y, 42, kToolHeight);

    float x = kMargin + 72;
    const auto tool = [&](const wchar_t* text, DWORD style, int id, HFONT font, float width, const wchar_t* tooltip) {
        HWND button = add(WC_BUTTONW, text, style | WS_TABSTOP, x, y, width, kToolHeight, id, font);
        tip(button, tooltip);
        x += width + 4;
        return button;
    };
    const ControlRange* light = range(CameraControl::Light);
    light_ = tool(std::wstring(1, kSymbolLight).c_str(), BS_CHECKBOX | BS_PUSHLIKE | WS_GROUP, kLightId,
                  symbol_font_, 48,
                  light ? L"Light: each click makes it brighter, then turns it off."
                        : L"This camera has no light.");
    EnableWindow(light_, light != nullptr);
    mirror_ = tool(std::wstring(1, kGlyphMirror).c_str(), BS_CHECKBOX | BS_PUSHLIKE, kMirrorId, icon_font_, 34,
                   L"Mirror left and right");
    EnableWindow(mirror_, range(CameraControl::Mirror) != nullptr);
    flip_ = tool(std::wstring(1, kSymbolFlip).c_str(), BS_CHECKBOX | BS_PUSHLIKE, kFlipId, symbol_font_, 34,
                 L"Flip upside down");
    EnableWindow(flip_, range(CameraControl::Flip) != nullptr);
    switch_camera_ = tool(std::wstring(1, kGlyphSwitchCamera).c_str(), BS_PUSHBUTTON, kSwitchCameraId, icon_font_,
                          34, L"Switch between the rear and front camera");
    portrait_ = tool(std::wstring(1, kGlyphRotate).c_str(), BS_CHECKBOX | BS_PUSHLIKE, kPortraitId, icon_font_, 34,
                     L"Portrait video (pressed) or landscape. Changing it restarts the video for a moment.");
    tool(std::wstring(1, kGlyphReset).c_str(), BS_PUSHBUTTON, kResetId, icon_font_, 34,
         L"Reset: everything back to automatic, no zoom, light off");
    add(WC_BUTTONW, L"OK", BS_DEFPUSHBUTTON | WS_TABSTOP, kClientWidth - kMargin - 76, y, 76, kToolHeight, IDOK);
    y += kToolHeight + 12;

    RECT frame{0, 0, px(kClientWidth), px(y)};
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

CameraControlsPanel::Row* CameraControlsPanel::row_of(HWND control) {
    const auto it = std::ranges::find_if(rows_, [&](const Row& row) {
        return row.slider == control || row.toggle == control || row.edit == control || row.spin == control;
    });
    return it != rows_.end() ? &*it : nullptr;
}

void CameraControlsPanel::sync() {
    const auto manual = [&](CameraControl control) {
        const ControlRange* found = range(control);
        return found && !current(*found).automatic;
    };
    // Exposure compensation shifts automatic exposure, so it does nothing while exposure time
    // or ISO is set by hand. Tint is part of a manual white balance.
    const bool manual_exposure = manual(CameraControl::ExposureTime) || manual(CameraControl::Iso);
    const bool manual_white_balance = manual(CameraControl::WhiteBalance);

    const HWND focus = GetFocus();
    for (Row& row : rows_) {
        if (row.dragging) {
            continue; // the user's hand wins over reports that lag behind it
        }
        const ControlValue value = current(row.range);
        const bool blocked = (row.range.control == CameraControl::ExposureBias && manual_exposure) ||
                             (row.range.control == CameraControl::Tint && !manual_white_balance);
        const bool enabled = !value.automatic && !blocked;
        if (value.automatic == row.automatic && value.value == row.current && enabled == row.enabled) {
            continue;
        }
        row.automatic = value.automatic;
        row.current = value.value;
        row.enabled = enabled;

        SendMessageW(row.slider, TBM_SETPOS, TRUE, position_of(row.range, value.value));
        EnableWindow(row.slider, enabled);
        EnableWindow(row.edit, enabled);
        EnableWindow(row.spin, enabled);
        if (row.range.has_auto()) {
            SendMessageW(row.toggle, BM_SETCHECK, value.automatic ? BST_UNCHECKED : BST_CHECKED, 0);
        } else if (row.toggle) {
            SetWindowTextW(row.toggle, zoom_factor(value.value).c_str());
        }
        if (row.edit != focus) {
            SetWindowTextW(row.edit, edit_text(row.range.control, value.value).c_str());
        }
    }
    sync_toolbar();
}

void CameraControlsPanel::sync_toolbar() {
    // Battery, as the phone last reported it.
    std::wstring glyph;
    std::wstring percent;
    if (view_.device_status && view_.device_status->battery_percent != protocol::DeviceStatus::kBatteryUnknown) {
        const int level = view_.device_status->battery_percent;
        glyph = std::wstring(1, level >= 95 ? kGlyphBatteryFull
                                            : static_cast<wchar_t>(kGlyphBattery0 + std::min(9, level / 10)));
        percent = view_.device_status->charging ? std::format(L"{}%+", level) : std::format(L"{}%", level);
    }
    SetWindowTextW(battery_icon_, glyph.c_str());
    SetWindowTextW(battery_text_, percent.c_str());

    const auto set_checked = [](HWND button, bool checked) {
        if ((SendMessageW(button, BM_GETCHECK, 0, 0) == BST_CHECKED) != checked) {
            SendMessageW(button, BM_SETCHECK, checked ? BST_CHECKED : BST_UNCHECKED, 0);
        }
    };

    if (const ControlRange* light = range(CameraControl::Light)) {
        const int32_t level = std::clamp(current(*light).value, 0, light->max);
        const std::wstring caption =
            level ? std::format(L"{} {}", kSymbolLight, level) : std::wstring(1, kSymbolLight);
        if (caption != shown_light_) {
            SetWindowTextW(light_, caption.c_str());
            shown_light_ = caption;
        }
        set_checked(light_, level > 0);
    }
    if (const ControlRange* mirror = range(CameraControl::Mirror)) {
        set_checked(mirror_, current(*mirror).value != 0);
    }
    if (const ControlRange* flip = range(CameraControl::Flip)) {
        set_checked(flip_, current(*flip).value != 0);
    }
    EnableWindow(switch_camera_, view_.cameras.size() > 1);
    set_checked(portrait_, view_.video.orientation == Orientation::Portrait);
}

void CameraControlsPanel::send(Row& row, bool automatic, int32_t value) {
    row.last_sent_ms = GetTickCount64();
    actions_.set_control({row.range.control, automatic, value});
}

void CameraControlsPanel::send_toggle(CameraControl control, int32_t value) {
    actions_.set_control({control, false, value});
}

void CameraControlsPanel::on_scroll(HWND slider, int code) {
    Row* row = row_of(slider);
    if (!row || row->slider != slider) {
        return;
    }
    const auto position = static_cast<int32_t>(SendMessageW(slider, TBM_GETPOS, 0, 0));
    const int32_t value = value_at(row->range, position);
    row->current = value;
    SetWindowTextW(row->edit, edit_text(row->range.control, value).c_str());
    if (row->range.control == CameraControl::Zoom && row->toggle) {
        SetWindowTextW(row->toggle, zoom_factor(value).c_str());
    }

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

void CameraControlsPanel::on_spin(HWND spin, int delta) {
    Row* row = row_of(spin);
    if (!row || row->automatic) {
        return;
    }
    const int32_t position = std::clamp(position_of(row->range, row->current) + (delta > 0 ? 1 : -1), 0,
                                        steps_of(row->range));
    send(*row, false, value_at(row->range, position));
}

void CameraControlsPanel::commit_edit(Row& row) {
    wchar_t text[32] = {};
    GetWindowTextW(row.edit, text, static_cast<int>(std::size(text)));
    const auto parsed = parse_text(row.range.control, text);
    if (parsed && !row.automatic) {
        const int32_t value = snapped(row.range, *parsed);
        if (value != row.current) {
            send(row, false, value);
            return;
        }
    }
    // Nothing usable typed: show the value in effect again.
    SetWindowTextW(row.edit, edit_text(row.range.control, row.current).c_str());
}

void CameraControlsPanel::on_command(int id, int code, HWND control) {
    switch (id) {
    case IDOK:
        // Enter in a number box applies it; anywhere else it closes the window like OK.
        if (Row* row = row_of(GetFocus()); row && row->edit == GetFocus()) {
            commit_edit(*row);
            SendMessageW(row->edit, EM_SETSEL, 0, -1);
            return;
        }
        hide();
        return;
    case IDCANCEL: hide(); return;
    case kLightId:
        if (const ControlRange* light = range(CameraControl::Light)) {
            // Off → 1 → … → brightest → off.
            const int32_t level = std::clamp(current(*light).value, 0, light->max);
            send_toggle(CameraControl::Light, level >= light->max ? 0 : level + 1);
        }
        return;
    case kMirrorId:
        if (const ControlRange* mirror = range(CameraControl::Mirror)) {
            send_toggle(CameraControl::Mirror, current(*mirror).value ? 0 : 1);
        }
        return;
    case kFlipId:
        if (const ControlRange* flip = range(CameraControl::Flip)) {
            send_toggle(CameraControl::Flip, current(*flip).value ? 0 : 1);
        }
        return;
    case kSwitchCameraId:
        if (const auto other = std::ranges::find_if(view_.cameras, [&](auto camera) { return camera != view_.camera; });
            other != view_.cameras.end()) {
            actions_.select_camera(*other);
        }
        return;
    case kPortraitId:
        actions_.select_orientation(view_.video.orientation == Orientation::Portrait ? Orientation::Landscape
                                                                                     : Orientation::Portrait);
        return;
    case kResetId: actions_.reset_controls(); return;
    default: break;
    }

    Row* row = row_of(control);
    if (!row) {
        return;
    }
    if (control == row->toggle && code == BN_CLICKED && row->range.has_auto()) {
        const bool manual = SendMessageW(row->toggle, BM_GETCHECK, 0, 0) == BST_CHECKED;
        // Going manual starts from the value the camera was using.
        send(*row, !manual, row->current == INT32_MIN ? row->range.default_value : row->current);
    } else if (control == row->edit && code == EN_KILLFOCUS) {
        commit_edit(*row);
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
    case WM_COMMAND: on_command(LOWORD(wparam), HIWORD(wparam), reinterpret_cast<HWND>(lparam)); return 0;
    case WM_HSCROLL:
        if (lparam) {
            on_scroll(reinterpret_cast<HWND>(lparam), LOWORD(wparam));
        }
        return 0;
    case WM_NOTIFY: {
        const auto* header = reinterpret_cast<const NMHDR*>(lparam);
        if (header->code == UDN_DELTAPOS) {
            on_spin(header->hwndFrom, reinterpret_cast<const NMUPDOWN*>(lparam)->iDelta);
            return TRUE; // the arrows' own position stays put
        }
        break;
    }
    case WM_CLOSE: hide(); return 0;
    case WM_DPICHANGED: {
        scale_ = static_cast<float>(HIWORD(wparam)) / 96.0f;
        const auto* suggested = reinterpret_cast<const RECT*>(lparam);
        SetWindowPos(window_, nullptr, suggested->left, suggested->top, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        build();
        if (!built_outdated_) {
            sync();
        }
        return 0;
    }
    case WM_NCDESTROY: window_ = nullptr; break;
    default: break;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

} // namespace framebird::ui
