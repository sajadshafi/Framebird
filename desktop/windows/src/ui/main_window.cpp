#include "ui/main_window.h"

#include "platform/strings.h"
#include "resources/resource.h"
#include "ui/camera_name_dialog.h"
#include "ui/theme.h"
#include "vcam/shared_frames.h"
#include "version.h"

#include <framebird/session/quality.hpp>

#include <dwmapi.h>
#include <windowsx.h>

#include <algorithm>
#include <format>

namespace framebird::ui {

using framebird::protocol::CameraPosition;
using framebird::protocol::QualityPreset;
using framebird::vcam::CameraStatus;
using framebird::win::to_wide;

namespace {

constexpr wchar_t kWindowClass[] = L"FramebirdMainWindow";
constexpr UINT kFrameReadyMessage = WM_APP + 2;

// Popup menu command ranges
constexpr UINT kDeviceCommandBase = 1000;
constexpr UINT kCameraCommandBase = 2000;
constexpr UINT kQualityCommandBase = 3000;
constexpr UINT kCommandAlwaysOnTop = 4001;
constexpr UINT kCommandAbout = 4002;
constexpr UINT kCommandCameraStatus = 4003;
constexpr UINT kCommandSetUpCamera = 4004;
constexpr UINT kCommandRenameCamera = 4005;
constexpr UINT kCommandCameraDetails = 4006;

constexpr DWORD kDwmUseImmersiveDarkMode = 20;
constexpr DWORD kDwmCaptionColor = 35;

struct Status {
    std::wstring label;
    D2D1_COLOR_F color;
};

Status status_of(const app::ViewState& view) {
    switch (view.session) {
    case SessionState::Idle: return {L"Searching", theme::kIdle};
    case SessionState::Connecting: return {L"Connecting", theme::kWarning};
    case SessionState::Ready: return {L"Ready", theme::kReady};
    case SessionState::Streaming: return {L"Live", theme::kReady};
    case SessionState::Reconnecting: return {L"Reconnecting", theme::kWarning};
    case SessionState::Failed: return {L"Not connected", theme::kError};
    }
    return {L"", theme::kIdle};
}

std::wstring device_label(const app::ViewState& view) {
    if (!view.current) {
        return view.devices.empty() ? L"No iPhone found" : L"Choose an iPhone";
    }
    const std::wstring transport = view.current->transport == Transport::Usb ? L"USB" : L"Wi-Fi";
    return std::format(L"{} · {}", transport, to_wide(view.device_name));
}

std::wstring quality_chip_label(const app::ViewState& view) {
    if (view.quality == QualityPreset::Auto && view.format) {
        return std::format(L"Auto · {}p", view.format->height);
    }
    return to_wide(quality_label(view.quality));
}

// First line of the ⋯ menu: what other apps see.
std::wstring camera_status_label(const app::ViewState& view) {
    const std::wstring name = to_wide(view.camera_name);
    switch (view.camera_status) {
    case CameraStatus::Unsupported: return L"Using Framebird in other apps needs Windows 11";
    case CameraStatus::NotInstalled: return L"Framebird Camera isn't set up yet";
    case CameraStatus::Starting: return std::format(L"Adding “{}” to Windows…", name);
    case CameraStatus::Available: return std::format(L"Other apps list this camera as “{}”", name);
    case CameraStatus::Failed: return std::format(L"“{}” isn't available", name);
    }
    return {};
}

D2D1_RECT_F inset(const D2D1_RECT_F& r, float dx, float dy) {
    return {r.left + dx, r.top + dy, r.right - dx, r.bottom - dy};
}

bool contains(const D2D1_RECT_F& r, float x, float y) {
    return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}

} // namespace

MainWindow::MainWindow(app::ViewActions& actions, const app::ViewState& view, video::FrameStore& frames,
                       app::UiDispatcher& dispatcher)
    : actions_(actions), view_(view), frames_(frames), dispatcher_(dispatcher) {}

bool MainWindow::create(HINSTANCE instance, int show_command) {
    WNDCLASSEXW wc{sizeof(wc)};
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = window_proc;
    wc.hInstance = instance;
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_FRAMEBIRD));
    wc.hIconSm = wc.hIcon;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kWindowClass;
    RegisterClassExW(&wc);

    const float scale = static_cast<float>(GetDpiForSystem()) / 96.0f;
    window_ = CreateWindowExW(0, kWindowClass, L"Framebird", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                              static_cast<int>(theme::kDefaultWidth * scale),
                              static_cast<int>(theme::kDefaultHeight * scale), nullptr, nullptr, instance, this);
    if (!window_) {
        return false;
    }

    // Dark title bar that blends into the window (Windows 11; ignored elsewhere).
    const BOOL dark = TRUE;
    DwmSetWindowAttribute(window_, kDwmUseImmersiveDarkMode, &dark, sizeof(dark));
    const COLORREF caption = theme::kCaptionColorRef;
    DwmSetWindowAttribute(window_, kDwmCaptionColor, &caption, sizeof(caption));

    ShowWindow(window_, show_command);
    UpdateWindow(window_);
    return true;
}

void MainWindow::invalidate() {
    if (window_) {
        InvalidateRect(window_, nullptr, FALSE);
    }
}

void MainWindow::set_topmost(bool enabled) {
    SetWindowPos(window_, enabled ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
}

void MainWindow::notify_frame_ready() {
    if (window_ && !frame_pending_.exchange(true)) {
        PostMessageW(window_, kFrameReadyMessage, 0, 0);
    }
}

LRESULT CALLBACK MainWindow::window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_NCCREATE) {
        auto* self = static_cast<MainWindow*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
        self->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    return self ? self->handle_message(message, wparam, lparam) : DefWindowProcW(window, message, wparam, lparam);
}

LRESULT MainWindow::handle_message(UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
    case WM_CREATE:
        canvas_.set_dpi(static_cast<float>(GetDpiForWindow(window_)));
        return canvas_.attach(window_) ? 0 : -1;

    case WM_PAINT:
        paint();
        ValidateRect(window_, nullptr);
        return 0;

    case WM_ERASEBKGND:
        return 1; // everything is painted by Direct2D

    case WM_SIZE:
        actions_.set_preview_visible(wparam != SIZE_MINIMIZED);
        canvas_.resize(LOWORD(lparam), HIWORD(lparam));
        invalidate();
        return 0;

    case WM_DPICHANGED: {
        canvas_.set_dpi(static_cast<float>(HIWORD(wparam)));
        const auto* suggested = reinterpret_cast<const RECT*>(lparam);
        SetWindowPos(window_, nullptr, suggested->left, suggested->top, suggested->right - suggested->left,
                     suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }

    case WM_GETMINMAXINFO: {
        const float scale = static_cast<float>(GetDpiForWindow(window_)) / 96.0f;
        auto* info = reinterpret_cast<MINMAXINFO*>(lparam);
        info->ptMinTrackSize = {static_cast<LONG>(theme::kMinWidth * scale),
                                static_cast<LONG>(theme::kMinHeight * scale)};
        return 0;
    }

    case WM_MOUSEMOVE:
        if (!tracking_mouse_) {
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window_, 0};
            tracking_mouse_ = TrackMouseEvent(&track) != FALSE;
        }
        on_mouse_move(dip(GET_X_LPARAM(lparam)), dip(GET_Y_LPARAM(lparam)));
        return 0;

    case WM_MOUSELEAVE:
        tracking_mouse_ = false;
        on_mouse_move(-1, -1);
        return 0;

    case WM_LBUTTONUP:
        on_click(dip(GET_X_LPARAM(lparam)), dip(GET_Y_LPARAM(lparam)));
        return 0;

    case WM_SETCURSOR:
        if (LOWORD(lparam) == HTCLIENT) {
            SetCursor(LoadCursorW(nullptr, hover_ == Target::None ? IDC_ARROW : IDC_HAND));
            return TRUE;
        }
        break;

    case WM_KEYDOWN:
        if (wparam == VK_SPACE && view_.connected()) {
            actions_.toggle_streaming();
            return 0;
        }
        break;

    case kFrameReadyMessage:
        frame_pending_ = false;
        invalidate();
        return 0;

    case app::UiDispatcher::kMessage:
        dispatcher_.drain();
        return 0;

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;

    default:
        break;
    }
    return DefWindowProcW(window_, message, wparam, lparam);
}

float MainWindow::dip(int pixels) const {
    return static_cast<float>(pixels) * 96.0f / canvas_.dpi();
}

// ---- Painting ---------------------------------------------------------------

void MainWindow::paint() {
    if (!canvas_.begin()) {
        return;
    }

    // Pull the newest decoded frame, if any, into the GPU bitmap.
    if (!frames_.read_if_newer(frame_sequence_, [&](const video::FrameStore::Image& image) {
            canvas_.upload_image(image.width, image.height, image.pixels.data());
        }) &&
        !frames_.has_frame()) {
        canvas_.release_image();
    }

    regions_.clear();
    const auto size = canvas_.size();
    canvas_.clear(theme::kBackground);

    const float m = theme::kMargin;
    const D2D1_RECT_F header{m, 0, size.width - m, theme::kHeaderHeight + m / 2};
    const D2D1_RECT_F bar{m, size.height - m - theme::kBarHeight, size.width - m, size.height - m};
    const D2D1_RECT_F preview{m, header.bottom, size.width - m, bar.top - theme::kGap};

    draw_header(header);
    draw_preview(preview);
    draw_bottom_bar(bar);

    canvas_.end();
}

void MainWindow::draw_header(const D2D1_RECT_F& area) {
    const float cy = (area.top + area.bottom) / 2 + 2;

    // Logo mark: lens inside a rounded tile, as in the brand concept.
    const D2D1_RECT_F tile{area.left, cy - 13, area.left + 24, cy + 13};
    canvas_.fill_rounded(tile, 7, theme::kAccent);
    canvas_.stroke_circle({tile.left + 12, cy}, 6.2f, theme::kOnAccent, 2.0f);
    canvas_.fill_circle({tile.left + 12, cy}, 2.5f, theme::kOnAccent);
    canvas_.text(L"Framebird", {tile.right + 10, area.top, area.right / 2, area.bottom + 4}, TextStyle::Title,
                 theme::kTextPrimary);

    const Status status = status_of(view_);
    const float text_w = canvas_.measure(status.label, TextStyle::Body);
    const float text_left = area.right - text_w;
    canvas_.fill_circle({text_left - 12, cy}, 5, status.color);
    canvas_.text(status.label, {text_left, area.top, area.right, area.bottom + 4}, TextStyle::Body,
                 theme::kTextSecondary);
}

void MainWindow::draw_preview(const D2D1_RECT_F& area) {
    canvas_.fill_rounded(area, theme::kPreviewRadius, theme::kPreview);

    const bool showing_video = view_.session == SessionState::Streaming && canvas_.has_image();
    if (showing_video) {
        canvas_.draw_image_fit(area, theme::kPreviewRadius);
        draw_preview_overlays(area);
    } else {
        draw_preview_message(area);
    }
}

void MainWindow::draw_preview_message(const D2D1_RECT_F& area) {
    const std::wstring name = to_wide(view_.device_name.empty() ? "your iPhone" : view_.device_name);
    std::wstring headline;
    std::wstring body;
    wchar_t icon = theme::kIconPhone;
    D2D1_COLOR_F icon_color = theme::kTextMuted;

    switch (view_.session) {
    case SessionState::Idle:
        headline = L"Looking for your iPhone";
        body = L"Open Framebird on your iPhone, then connect it with a USB cable or join the same Wi-Fi network.";
        if (!view_.usb_available) {
            body += L"\n\nUSB connections need the Apple Devices app from the Microsoft Store.";
        }
        break;
    case SessionState::Connecting:
        headline = std::format(L"Connecting to {}", name);
        body = L"Keep Framebird open on your iPhone.";
        icon_color = theme::kWarning;
        break;
    case SessionState::Ready:
        headline = std::format(L"{} is ready", name);
        body = L"Press Start camera to see the live preview.";
        if (view_.camera_status == CameraStatus::Available) {
            body += std::format(L" Then choose “{}” as the camera in Teams, Meet, Zoom or OBS.",
                                to_wide(view_.camera_name));
        }
        icon = theme::kIconCamera;
        icon_color = theme::kReady;
        break;
    case SessionState::Streaming:
        headline = L"Starting camera…";
        body = L"The first picture usually arrives within a second.";
        icon = theme::kIconCamera;
        icon_color = theme::kReady;
        break;
    case SessionState::Reconnecting:
        headline = std::format(L"Reconnecting to {}", name);
        body = to_wide(view_.detail);
        icon_color = theme::kWarning;
        break;
    case SessionState::Failed:
        headline = L"Not connected";
        body = to_wide(view_.detail);
        icon = theme::kIconWarning;
        icon_color = theme::kError;
        break;
    }

    const float cx = (area.left + area.right) / 2;
    const float cy = (area.top + area.bottom) / 2;
    const float width = std::min(440.0f, area.right - area.left - 40);
    canvas_.text(std::wstring(1, icon), {cx - 40, cy - 92, cx + 40, cy - 36}, TextStyle::IconLarge, icon_color,
                 Align::Center);
    canvas_.text(headline, {area.left + 20, cy - 26, area.right - 20, cy + 2}, TextStyle::Headline,
                 theme::kTextPrimary, Align::Center);
    canvas_.paragraph(body, {cx - width / 2, cy + 10, cx + width / 2, area.bottom - 16}, TextStyle::Body,
                      theme::kTextSecondary);
}

void MainWindow::draw_preview_overlays(const D2D1_RECT_F& area) {
    // "LIVE PREVIEW" pill, top left
    const D2D1_RECT_F live{area.left + 22, area.top + 20, area.left + 22 + 116, area.top + 20 + 30};
    canvas_.fill_rounded(live, 15, theme::kOverlay);
    canvas_.fill_circle({live.left + 18, (live.top + live.bottom) / 2}, 4.5f, theme::kReady);
    canvas_.text(L"LIVE PREVIEW", {live.left + 30, live.top, live.right, live.bottom}, TextStyle::Caption,
                 theme::kTextPrimary);

    // Connection health, bottom right
    if (view_.format && view_.stats.fps > 0) {
        const double kbps = view_.stats.bitrate_kbps;
        const std::wstring rate =
            kbps >= 1000 ? std::format(L"{:.1f} Mbps", kbps / 1000) : std::format(L"{:.0f} kbps", kbps);
        const std::wstring stats = std::format(L"{}×{} · {:.0f} fps · {} · {:.0f} ms", view_.format->width,
                                               view_.format->height, view_.stats.fps, rate, view_.stats.rtt_ms);
        const float w = canvas_.measure(stats, TextStyle::Small) + 24;
        const D2D1_RECT_F pill{area.right - 20 - w, area.bottom - 20 - 28, area.right - 20, area.bottom - 20};
        canvas_.fill_rounded(pill, 14, theme::kOverlay);
        canvas_.text(stats, inset(pill, 12, 0), TextStyle::Small, theme::kTextSecondary, Align::Center);
    }

    // Thermal warning, top right
    if (view_.device_status && view_.device_status->thermal >= protocol::ThermalState::Serious) {
        const std::wstring warm = L"iPhone is warm · quality reduced";
        const float w = canvas_.measure(warm, TextStyle::Small) + 44;
        const D2D1_RECT_F pill{area.right - 22 - w, area.top + 20, area.right - 22, area.top + 50};
        canvas_.fill_rounded(pill, 15, theme::kOverlay);
        canvas_.text(std::wstring(1, theme::kIconWarning), {pill.left + 12, pill.top, pill.left + 30, pill.bottom},
                     TextStyle::Icon, theme::kWarning);
        canvas_.text(warm, {pill.left + 34, pill.top, pill.right, pill.bottom}, TextStyle::Small,
                     theme::kTextPrimary);
    }
}

void MainWindow::draw_bottom_bar(const D2D1_RECT_F& bar) {
    canvas_.fill_rounded(bar, theme::kBarRadius, theme::kBar);
    canvas_.stroke_rounded(bar, theme::kBarRadius, theme::kBarStroke);

    float x = bar.left + 11;
    const wchar_t transport_icon =
        view_.current && view_.current->transport == Transport::WiFi ? theme::kIconWifi : theme::kIconUsb;
    x = draw_chip(x, bar, transport_icon, device_label(view_), view_.devices.size() > 1, Target::Connection);

    // Controls that can't do anything right now are hidden, not disabled.
    if (view_.connected()) {
        if (view_.cameras.size() > 1) {
            x = draw_chip(x + 10, bar, 0, to_wide(protocol::to_string(view_.camera)), true, Target::Camera);
        }
        x = draw_chip(x + 10, bar, 0, quality_chip_label(view_), true, Target::Quality);
    }
    draw_chip(x + 10, bar, theme::kIconMore, L"", false, Target::More);

    switch (view_.session) {
    case SessionState::Ready: draw_primary_button(bar, L"Start camera"); break;
    case SessionState::Streaming: draw_primary_button(bar, L"Stop camera"); break;
    case SessionState::Failed: draw_primary_button(bar, L"Try again"); break;
    default: break;
    }
}

float MainWindow::draw_chip(float x, const D2D1_RECT_F& bar, wchar_t icon, const std::wstring& label,
                            bool dropdown, Target target) {
    const float pad = theme::kChipPadding;
    const float icon_w = icon ? 22.0f : 0.0f;
    const float label_w = label.empty() ? 0.0f : canvas_.measure(label, TextStyle::Small);
    const float chevron_w = dropdown ? 20.0f : 0.0f;
    const float width = label.empty() && !dropdown ? theme::kChipHeight : pad + icon_w + label_w + chevron_w + pad;

    const float cy = (bar.top + bar.bottom) / 2;
    const D2D1_RECT_F chip{x, cy - theme::kChipHeight / 2, x + width, cy + theme::kChipHeight / 2};
    canvas_.fill_rounded(chip, theme::kChipRadius, hover_ == target ? theme::kChipHover : theme::kChip);

    float cursor = chip.left + pad;
    if (label.empty() && !dropdown) {
        canvas_.text(std::wstring(1, icon), chip, TextStyle::Icon, theme::kTextSecondary, Align::Center);
    } else {
        if (icon) {
            canvas_.text(std::wstring(1, icon), {cursor, chip.top, cursor + icon_w, chip.bottom}, TextStyle::Icon,
                         theme::kTextSecondary);
            cursor += icon_w;
        }
        canvas_.text(label, {cursor, chip.top, cursor + label_w + 1, chip.bottom}, TextStyle::Small,
                     theme::kTextPrimary);
        if (dropdown) {
            canvas_.text(std::wstring(1, theme::kIconChevronDown),
                         {chip.right - pad - 12, chip.top, chip.right - pad + 2, chip.bottom}, TextStyle::IconSmall,
                         theme::kTextMuted);
        }
    }

    regions_.push_back({chip, target});
    return chip.right;
}

void MainWindow::draw_primary_button(const D2D1_RECT_F& bar, const std::wstring& label) {
    const float width = canvas_.measure(label, TextStyle::BodyStrong) + 52;
    const float cy = (bar.top + bar.bottom) / 2;
    const D2D1_RECT_F button{bar.right - 12 - width, cy - 17, bar.right - 12, cy + 17};

    canvas_.fill_rounded(button, 17, hover_ == Target::Primary ? theme::kAccentHover : theme::kAccent);
    canvas_.fill_circle({button.left + 21, cy}, 5, theme::kOnAccent);
    canvas_.text(label, {button.left + 34, button.top, button.right - 14, button.bottom}, TextStyle::BodyStrong,
                 theme::kOnAccent);
    regions_.push_back({button, Target::Primary});
}

// ---- Input ------------------------------------------------------------------

MainWindow::Target MainWindow::hit_test(float x, float y) const {
    for (const auto& region : regions_) {
        if (contains(region.rect, x, y)) {
            return region.target;
        }
    }
    return Target::None;
}

D2D1_RECT_F MainWindow::region_of(Target target) const {
    for (const auto& region : regions_) {
        if (region.target == target) {
            return region.rect;
        }
    }
    return {};
}

void MainWindow::on_mouse_move(float x, float y) {
    const Target target = hit_test(x, y);
    if (target != hover_) {
        hover_ = target;
        invalidate();
    }
}

void MainWindow::on_click(float x, float y) {
    activate(hit_test(x, y));
}

void MainWindow::activate(Target target) {
    switch (target) {
    case Target::Connection:
        if (view_.devices.size() > 1) {
            show_device_menu();
        }
        break;
    case Target::Camera: show_camera_menu(); break;
    case Target::Quality: show_quality_menu(); break;
    case Target::More: show_more_menu(); break;
    case Target::Primary:
        if (view_.session == SessionState::Failed) {
            actions_.retry();
        } else {
            actions_.toggle_streaming();
        }
        break;
    case Target::None: break;
    }
}

UINT MainWindow::track_menu(HMENU menu, Target anchor) {
    const D2D1_RECT_F rect = region_of(anchor);
    const float scale = canvas_.dpi() / 96.0f;
    POINT point{static_cast<LONG>(rect.left * scale), static_cast<LONG>(rect.top * scale)};
    ClientToScreen(window_, &point);

    // Open upwards from the chip, since the bar sits at the bottom of the window.
    const UINT command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_BOTTOMALIGN | TPM_NONOTIFY,
                                        point.x, point.y - static_cast<LONG>(4 * scale), 0, window_, nullptr);
    DestroyMenu(menu);
    hover_ = Target::None;
    invalidate();
    return command;
}

void MainWindow::show_device_menu() {
    HMENU menu = CreatePopupMenu();
    for (size_t i = 0; i < view_.devices.size(); ++i) {
        const auto& device = view_.devices[i];
        const bool current = view_.current && view_.current->id == device.id;
        const std::wstring label = std::format(L"{}  ({})", to_wide(device.name),
                                               device.transport == Transport::Usb ? L"USB" : L"Wi-Fi");
        AppendMenuW(menu, MF_STRING | (current ? MF_CHECKED : 0), kDeviceCommandBase + static_cast<UINT>(i),
                    label.c_str());
    }
    const UINT command = track_menu(menu, Target::Connection);
    if (command >= kDeviceCommandBase && command < kDeviceCommandBase + view_.devices.size()) {
        actions_.select_device(view_.devices[command - kDeviceCommandBase].id);
    }
}

void MainWindow::show_camera_menu() {
    HMENU menu = CreatePopupMenu();
    for (const CameraPosition camera : view_.cameras) {
        const std::wstring label = to_wide(protocol::to_string(camera));
        AppendMenuW(menu, MF_STRING | (camera == view_.camera ? MF_CHECKED : 0),
                    kCameraCommandBase + static_cast<UINT>(camera), label.c_str());
    }
    const UINT command = track_menu(menu, Target::Camera);
    if (command >= kCameraCommandBase && command < kQualityCommandBase) {
        actions_.select_camera(static_cast<CameraPosition>(command - kCameraCommandBase));
    }
}

void MainWindow::show_quality_menu() {
    // Offer what the phone reports; fall back to the standard set for older phones.
    std::vector<QualityPreset> presets = view_.presets;
    if (presets.empty()) {
        presets = {QualityPreset::Auto, QualityPreset::HD720p30, QualityPreset::HD1080p30};
    }

    HMENU menu = CreatePopupMenu();
    for (const QualityPreset preset : presets) {
        const std::wstring label = to_wide(quality_label(preset));
        AppendMenuW(menu, MF_STRING | (preset == view_.quality ? MF_CHECKED : 0),
                    kQualityCommandBase + static_cast<UINT>(preset), label.c_str());
        if (preset == QualityPreset::Auto) {
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        }
    }
    const UINT command = track_menu(menu, Target::Quality);
    if (command >= kQualityCommandBase && command < kCommandAlwaysOnTop) {
        actions_.select_quality(static_cast<QualityPreset>(command - kQualityCommandBase));
    }
}

void MainWindow::show_more_menu() {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING | MF_GRAYED, kCommandCameraStatus, camera_status_label(view_).c_str());
    switch (view_.camera_status) {
    case CameraStatus::NotInstalled:
        AppendMenuW(menu, MF_STRING, kCommandSetUpCamera, L"Set up Framebird Camera…");
        break;
    case CameraStatus::Failed:
        AppendMenuW(menu, MF_STRING, kCommandCameraDetails, L"Show details…");
        AppendMenuW(menu, MF_STRING, kCommandSetUpCamera, L"Try again");
        break;
    default: break;
    }
    if (view_.camera_status != CameraStatus::Unsupported) {
        AppendMenuW(menu, MF_STRING, kCommandRenameCamera, L"Rename camera…");
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (view_.always_on_top ? MF_CHECKED : 0), kCommandAlwaysOnTop, L"Always on top");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kCommandAbout, L"About Framebird");

    switch (track_menu(menu, Target::More)) {
    case kCommandSetUpCamera: actions_.set_up_camera(); break;
    case kCommandRenameCamera:
        if (const auto name = ask_camera_name(window_, to_wide(view_.camera_name), vcam::kDefaultCameraName)) {
            actions_.rename_camera(win::to_utf8(*name));
        }
        break;
    case kCommandCameraDetails:
        MessageBoxW(window_, to_wide(view_.camera_detail).c_str(), L"Framebird Camera", MB_OK | MB_ICONWARNING);
        break;
    case kCommandAlwaysOnTop: actions_.set_always_on_top(!view_.always_on_top); break;
    case kCommandAbout:
        MessageBoxW(window_,
                    L"Framebird " FRAMEBIRD_VERSION_WSTRING
                    L"\nYour iPhone camera, ready on your computer.\n\n"
                    L"Video stays between your iPhone and this computer.\n\nDesigned by BirdsCode.",
                    L"About Framebird", MB_OK | MB_ICONINFORMATION);
        break;
    default: break;
    }
}

} // namespace framebird::ui
