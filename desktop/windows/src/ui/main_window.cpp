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
using framebird::protocol::Orientation;
using framebird::vcam::CameraStatus;
using framebird::win::to_wide;

namespace {

constexpr UINT kFrameReadyMessage = WM_APP + 2;
constexpr UINT_PTR kNoticeTimer = 1;
constexpr UINT kNoticeDurationMs = 6000;

// Popup menu command ranges. Resolution and frame-rate commands are 0 for Auto,
// then 1 + the index in kResolutions / kFrameRates.
constexpr UINT kDeviceCommandBase = 1000;
constexpr UINT kCameraCommandBase = 2000;
constexpr UINT kResolutionCommandBase = 3000;
constexpr UINT kFrameRateCommandBase = 3100;
constexpr UINT kCommandAlwaysOnTop = 4001;
constexpr UINT kCommandAbout = 4002;
constexpr UINT kCommandCameraStatus = 4003;
constexpr UINT kCommandSetUpCamera = 4004;
constexpr UINT kCommandRenameCamera = 4005;
constexpr UINT kCommandCameraDetails = 4006;
constexpr UINT kCommandCameraControls = 4007;
constexpr UINT kCommandUseAuto = 4008;
constexpr UINT kCommandUseLower = 4009;
constexpr UINT kCommandRestartNote = 4010;
constexpr UINT kCommandPhoneApp = 4011;
constexpr UINT kCommandAcceptPhones = 4012;
constexpr UINT kCommandReceiverAddress = 4013;
constexpr UINT kCommandConfirmNewPhones = 4014;
constexpr UINT kForgetPhoneCommandBase = 5000;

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
        return view.devices.empty() ? L"No phone found" : L"Choose a phone";
    }
    const std::wstring transport = view.current->transport == Transport::Usb ? L"USB" : L"Wi-Fi";
    return std::format(L"{} · {}", transport, to_wide(view.device_name));
}

std::wstring resolution_text(uint16_t height) {
    return to_wide(resolution_label(height));
}

std::wstring frame_rate_text(uint16_t fps) {
    return to_wide(frame_rate_label(fps));
}

std::wstring mode_text(const protocol::SetVideoMode& mode) {
    return std::format(L"{} · {}", resolution_text(mode.height), frame_rate_text(mode.fps));
}

// Chip labels: what was chosen and, when it differs, what is actually used, so a
// quality that couldn't be delivered never looks like it's active. `compact`
// drops the Auto prefix when the bar is narrow.
std::wstring resolution_chip_label(const app::ViewState& view, const ResolvedVideo& resolved, bool compact) {
    const uint16_t used = resolved.mode.height;
    if (view.video.height == 0) {
        return compact ? resolution_text(used) : std::format(L"Auto · {}", resolution_text(used));
    }
    return view.video.height == used ? resolution_text(used)
                                     : std::format(L"{} → {}", resolution_text(view.video.height),
                                                   resolution_text(used));
}

std::wstring frame_rate_chip_label(const app::ViewState& view, const ResolvedVideo& resolved, bool compact) {
    const uint16_t used = resolved.mode.fps;
    if (view.video.fps == 0) {
        return compact ? frame_rate_text(used) : std::format(L"Auto · {}", frame_rate_text(used));
    }
    return view.video.fps == used ? frame_rate_text(used) : std::format(L"{} → {}", view.video.fps, frame_rate_text(used));
}

// The stream the phone actually sends, as a landscape-equivalent mode.
std::optional<protocol::SetVideoMode> streamed_mode(const app::ViewState& view) {
    if (view.session != SessionState::Streaming || !view.format) {
        return std::nullopt;
    }
    const auto height = std::min(view.format->width, view.format->height);
    return protocol::SetVideoMode{std::max(view.format->width, view.format->height), height, view.format->fps};
}

// A problem with the chosen quality worth an explanation, or empty.
std::wstring quality_warning(const app::ViewState& view, const ResolvedVideo& resolved) {
    if (!resolved.fallback.empty()) {
        return std::format(L"{} · using {}", to_wide(resolved.fallback), mode_text(resolved.mode));
    }
    if (view.frames_dropping && view.format) {
        return std::format(L"Frames are dropping · {:.0f} of {} fps arrive", view.stats.fps, view.format->fps);
    }
    return {};
}

// A setting one step lighter than `mode` that the path carries: 30 fps first, then a smaller size.
std::optional<VideoChoice> lighter_choice(const app::ViewState& view, const VideoPath& path,
                                          const protocol::SetVideoMode& mode) {
    if (mode.fps > kAutoFrameRate) {
        return VideoChoice{mode.height, kAutoFrameRate, view.video.orientation};
    }
    for (auto it = kResolutions.rbegin(); it != kResolutions.rend(); ++it) {
        if (*it < mode.height && path.check(*it, mode.fps).ok()) {
            return VideoChoice{*it, mode.fps, view.video.orientation};
        }
    }
    return std::nullopt;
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

// Names come from other devices: "&" would turn into a menu shortcut.
std::wstring menu_text(const std::string& name) {
    std::wstring out;
    for (const wchar_t c : to_wide(name)) {
        out += c;
        if (c == L'&') {
            out += c;
        }
    }
    return out;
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
    : actions_(actions), view_(view), frames_(frames), dispatcher_(dispatcher), panel_(actions, view) {}

bool MainWindow::create(HINSTANCE instance, int show_command) {
    WNDCLASSEXW wc{sizeof(wc)};
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = window_proc;
    wc.hInstance = instance;
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_FRAMEBIRD));
    wc.hIconSm = wc.hIcon;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kMainWindowClass;
    RegisterClassExW(&wc);

    const float scale = static_cast<float>(GetDpiForSystem()) / 96.0f;
    window_ = CreateWindowExW(0, kMainWindowClass, L"Framebird", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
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

void MainWindow::view_changed() {
    invalidate();
    panel_.update();
}

bool MainWindow::pre_translate(MSG& message) {
    return panel_.visible() && IsDialogMessageW(panel_.hwnd(), &message);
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

    case WM_TIMER:
        if (wparam == kNoticeTimer) {
            KillTimer(window_, kNoticeTimer);
            shown_notice_.clear();
            actions_.dismiss_notice();
            return 0;
        }
        break;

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
    draw_notice(preview);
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
    const std::wstring name = view_.device_name.empty() ? L"your phone" : to_wide(view_.device_name);
    std::wstring headline;
    std::wstring body;
    wchar_t icon = theme::kIconPhone;
    D2D1_COLOR_F icon_color = theme::kTextMuted;

    switch (view_.session) {
    case SessionState::Idle:
        if (view_.cable_needs_permission) {
            headline = L"Allow this computer on your phone";
            body = L"The phone is plugged in and asks “Allow USB debugging?”. Tap Allow there. Framebird uses this "
                   L"only to reach its own app over the cable.";
            icon_color = theme::kWarning;
            break;
        }
        headline = L"Looking for your phone";
        body = L"Open Framebird on your phone, then connect it with a USB cable or join the same Wi-Fi network.";
        if (view_.accepting_phones) {
            body += L"\n\nA cable to an Android phone needs USB debugging turned on in the phone's developer options.";
        }
        if (!view_.usb_available) {
            body += L"\n\nA cable to an iPhone needs the Apple Devices app from the Microsoft Store.";
        }
        break;
    case SessionState::Connecting:
        headline = std::format(L"Connecting to {}", name);
        body = L"Keep Framebird open on your phone.";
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
        if (view_.current && view_.current->inbound()) {
            body += L" If the phone asks, allow its camera there.";
        }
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

    // Warnings, top right: heat first, then anything keeping the chosen quality from being delivered.
    const ResolvedVideo resolved = view_.video_path().resolve(view_.video);
    float top = area.top + 20;
    if (view_.device_status && view_.device_status->thermal >= protocol::ThermalState::Serious) {
        const auto streamed = streamed_mode(view_);
        const bool reduced = streamed && (streamed->height != resolved.mode.height || streamed->fps != resolved.mode.fps);
        const std::wstring warm =
            reduced ? std::format(L"Phone is warm · running at {}", mode_text(*streamed))
                    : L"Phone is warm";
        top = draw_pill(area, top, theme::kIconWarning, theme::kWarning, warm, Target::None) + 10;
    }
    if (const std::wstring warning = quality_warning(view_, resolved); !warning.empty()) {
        draw_pill(area, top, theme::kIconWarning, theme::kWarning, warning + L"  ▾", Target::QualityWarning);
    }
}

float MainWindow::draw_pill(const D2D1_RECT_F& area, float top, wchar_t icon, const D2D1_COLOR_F& icon_color,
                            const std::wstring& text, Target target) {
    const float w = std::min(canvas_.measure(text, TextStyle::Small) + 44, area.right - area.left - 44);
    const D2D1_RECT_F pill{area.right - 22 - w, top, area.right - 22, top + 30};
    canvas_.fill_rounded(pill, 15, target != Target::None && hover_ == target ? theme::kChipHover : theme::kOverlay);
    canvas_.text(std::wstring(1, icon), {pill.left + 12, pill.top, pill.left + 30, pill.bottom}, TextStyle::Icon,
                 icon_color);
    canvas_.text(text, {pill.left + 34, pill.top, pill.right - 10, pill.bottom}, TextStyle::Small,
                 theme::kTextPrimary);
    if (target != Target::None) {
        regions_.push_back({pill, target});
    }
    return pill.bottom;
}

void MainWindow::draw_notice(const D2D1_RECT_F& area) {
    // Brief explanations of automatic changes, dismissed after a few seconds.
    if (view_.notice != shown_notice_) {
        shown_notice_ = view_.notice;
        if (!shown_notice_.empty()) {
            SetTimer(window_, kNoticeTimer, kNoticeDurationMs, nullptr);
        }
    }
    if (view_.notice.empty()) {
        return;
    }
    const std::wstring text = to_wide(view_.notice);
    const float w = std::min(canvas_.measure(text, TextStyle::Small) + 24, area.right - area.left - 44);
    const D2D1_RECT_F pill{area.left + 22, area.bottom - 20 - 28, area.left + 22 + w, area.bottom - 20};
    canvas_.fill_rounded(pill, 14, theme::kOverlay);
    canvas_.text(text, inset(pill, 12, 0), TextStyle::Small, theme::kTextPrimary);
}

void MainWindow::draw_bottom_bar(const D2D1_RECT_F& bar) {
    canvas_.fill_rounded(bar, theme::kBarRadius, theme::kBar);
    canvas_.stroke_rounded(bar, theme::kBarRadius, theme::kBarStroke);

    std::wstring primary;
    switch (view_.session) {
    case SessionState::Ready: primary = L"Start camera"; break;
    case SessionState::Streaming: primary = L"Stop camera"; break;
    case SessionState::Failed: primary = L"Try again"; break;
    default: break;
    }

    float x = bar.left + 11;
    const wchar_t transport_icon =
        view_.current && view_.current->transport == Transport::WiFi ? theme::kIconWifi : theme::kIconUsb;
    x = draw_chip(x, bar, transport_icon, device_label(view_), view_.devices.size() > 1, Target::Connection);

    // Controls that can't do anything right now are hidden, not disabled.
    if (view_.connected()) {
        const ResolvedVideo resolved = view_.video_path().resolve(view_.video);
        const std::wstring camera = to_wide(protocol::to_string(view_.camera));
        const bool show_camera = view_.cameras.size() > 1;

        // Drop the Auto prefixes when the full labels would run into the primary button.
        const float primary_w = primary.empty() ? 0 : canvas_.measure(primary, TextStyle::BodyStrong) + 52 + 12;
        const float fixed = (show_camera ? chip_width(0, camera, true) + 10 : 0) + 2 * (theme::kChipHeight + 10) + 20;
        const float full = chip_width(0, resolution_chip_label(view_, resolved, false), true) +
                           chip_width(0, frame_rate_chip_label(view_, resolved, false), true) + 20;
        const bool compact = x + fixed + full + primary_w > bar.right;

        if (show_camera) {
            x = draw_chip(x + 10, bar, 0, camera, true, Target::Camera);
        }
        x = draw_chip(x + 10, bar, 0, resolution_chip_label(view_, resolved, compact), true, Target::Resolution);
        x = draw_chip(x + 10, bar, 0, frame_rate_chip_label(view_, resolved, compact), true, Target::FrameRate);
        // Always there while connected: with an outdated phone app the window says to update it.
        x = draw_chip(x + 10, bar, theme::kIconControls, L"", false, Target::Controls);
    }
    draw_chip(x + 10, bar, theme::kIconMore, L"", false, Target::More);

    if (!primary.empty()) {
        draw_primary_button(bar, primary);
    }
}

float MainWindow::chip_width(wchar_t icon, const std::wstring& label, bool dropdown) {
    const float icon_w = icon ? 22.0f : 0.0f;
    const float label_w = label.empty() ? 0.0f : canvas_.measure(label, TextStyle::Small);
    const float chevron_w = dropdown ? 20.0f : 0.0f;
    return label.empty() && !dropdown ? theme::kChipHeight : 2 * theme::kChipPadding + icon_w + label_w + chevron_w;
}

float MainWindow::draw_chip(float x, const D2D1_RECT_F& bar, wchar_t icon, const std::wstring& label,
                            bool dropdown, Target target) {
    const float pad = theme::kChipPadding;
    const float icon_w = icon ? 22.0f : 0.0f;
    const float label_w = label.empty() ? 0.0f : canvas_.measure(label, TextStyle::Small);
    const float width = chip_width(icon, label, dropdown);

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
    case Target::Resolution: show_resolution_menu(); break;
    case Target::FrameRate: show_frame_rate_menu(); break;
    case Target::Controls:
        if (panel_.visible()) {
            panel_.hide();
        } else {
            panel_.show(window_);
        }
        break;
    case Target::QualityWarning: show_quality_warning_menu(); break;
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

    // Open upwards from the chip, since the bar sits at the bottom of the window. The
    // warning pill sits at the top of the preview, so its menu opens downwards.
    const bool below = anchor == Target::QualityWarning;
    if (below) {
        point = {static_cast<LONG>(rect.left * scale), static_cast<LONG>(rect.bottom * scale)};
        ClientToScreen(window_, &point);
    }
    const UINT command =
        TrackPopupMenu(menu, TPM_RETURNCMD | TPM_LEFTALIGN | (below ? TPM_TOPALIGN : TPM_BOTTOMALIGN) | TPM_NONOTIFY,
                       point.x, point.y + static_cast<LONG>((below ? 4 : -4) * scale), 0, window_, nullptr);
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
        const std::wstring label = std::format(L"{}  ({})", menu_text(device.name),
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
    if (command >= kCameraCommandBase && command < kResolutionCommandBase) {
        actions_.select_camera(static_cast<CameraPosition>(command - kCameraCommandBase));
    }
}

namespace {

// A grey line telling the user a change restarts the video, while it's running.
void append_restart_note(HMENU menu, const app::ViewState& view) {
    if (view.session == SessionState::Streaming) {
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING | MF_GRAYED, kCommandRestartNote, L"Changing this restarts the video for a moment");
    }
}

// "4K  (UHD)" when available, otherwise greyed out with the reason, e.g. "This camera can't capture 4K".
// `short_label` is the part a reason may already name ("4K"), in which case the reason stands on its own.
void append_choice(HMENU menu, UINT command, const std::wstring& label, const std::wstring& short_label,
                   const Availability& availability, bool checked) {
    const std::wstring reason = to_wide(availability.reason);
    const std::wstring text = availability.ok()                               ? label
                              : reason.find(short_label) != std::wstring::npos ? reason
                                                                               : std::format(L"{}  —  {}", label, reason);
    AppendMenuW(menu, MF_STRING | (availability.ok() ? 0 : MF_GRAYED) | (checked ? MF_CHECKED : 0), command,
                text.c_str());
}

} // namespace

void MainWindow::show_resolution_menu() {
    const VideoPath path = view_.video_path();

    HMENU menu = CreatePopupMenu();
    const std::wstring automatic = std::format(L"Auto ({})", resolution_text(path.auto_height(view_.video.fps)));
    AppendMenuW(menu, MF_STRING | (view_.video.height == 0 ? MF_CHECKED : 0), kResolutionCommandBase,
                automatic.c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    for (size_t i = 0; i < kResolutions.size(); ++i) {
        const uint16_t height = kResolutions[i];
        const std::wstring label = std::format(L"{}  ({})", resolution_text(height), to_wide(resolution_name(height)));
        append_choice(menu, kResolutionCommandBase + 1 + static_cast<UINT>(i), label, resolution_text(height),
                      path.check(height), view_.video.height == height);
    }
    append_restart_note(menu, view_);

    const UINT command = track_menu(menu, Target::Resolution);
    if (command >= kResolutionCommandBase && command <= kResolutionCommandBase + kResolutions.size()) {
        const UINT index = command - kResolutionCommandBase;
        actions_.select_resolution(index == 0 ? uint16_t{0} : kResolutions[index - 1]);
    }
}

void MainWindow::show_frame_rate_menu() {
    const VideoPath path = view_.video_path();
    const ResolvedVideo resolved = path.resolve(view_.video);
    // Frame rates are offered for the chosen resolution. With Auto resolution, a
    // rate counts as available when Auto can pick a size that carries it.
    const uint16_t height = view_.video.height && path.check(view_.video.height).ok() ? view_.video.height : 0;

    HMENU menu = CreatePopupMenu();
    const std::wstring automatic =
        std::format(L"Auto ({})", frame_rate_text(view_.video.fps == 0 ? resolved.mode.fps : kAutoFrameRate));
    AppendMenuW(menu, MF_STRING | (view_.video.fps == 0 ? MF_CHECKED : 0), kFrameRateCommandBase, automatic.c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    for (size_t i = 0; i < kFrameRates.size(); ++i) {
        const uint16_t fps = kFrameRates[i];
        const Availability availability = path.check(height ? height : path.auto_height(fps), fps);
        append_choice(menu, kFrameRateCommandBase + 1 + static_cast<UINT>(i), frame_rate_text(fps),
                      frame_rate_text(fps), availability, view_.video.fps == fps);
    }
    append_restart_note(menu, view_);

    const UINT command = track_menu(menu, Target::FrameRate);
    if (command >= kFrameRateCommandBase && command <= kFrameRateCommandBase + kFrameRates.size()) {
        const UINT index = command - kFrameRateCommandBase;
        actions_.select_frame_rate(index == 0 ? uint16_t{0} : kFrameRates[index - 1]);
    }
}

void MainWindow::show_quality_warning_menu() {
    const VideoPath path = view_.video_path();
    const ResolvedVideo resolved = path.resolve(view_.video);
    const auto lighter = lighter_choice(view_, path, streamed_mode(view_).value_or(resolved.mode));

    HMENU menu = CreatePopupMenu();
    const bool automatic = view_.video.height == 0 && view_.video.fps == 0;
    AppendMenuW(menu, MF_STRING | (automatic ? MF_GRAYED | MF_CHECKED : 0), kCommandUseAuto, L"Use Auto quality");
    if (lighter) {
        const std::wstring label = std::format(L"Use {} · {}", resolution_text(lighter->height),
                                               frame_rate_text(lighter->fps));
        AppendMenuW(menu, MF_STRING, kCommandUseLower, label.c_str());
    }

    switch (track_menu(menu, Target::QualityWarning)) {
    case kCommandUseAuto: actions_.select_video({0, 0, view_.video.orientation}); break;
    case kCommandUseLower: actions_.select_video(*lighter); break;
    default: break;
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
    if (view_.connected()) {
        AppendMenuW(menu, MF_STRING | MF_GRAYED, kCommandPhoneApp, to_wide(view_.phone_app_summary()).c_str());
        AppendMenuW(menu, MF_STRING | (panel_.visible() ? MF_CHECKED : 0), kCommandCameraControls,
                    L"Camera settings…");
    }
    HMENU phones = CreatePopupMenu(); // destroyed together with the menu it's added to
    AppendMenuW(phones, MF_STRING | (view_.accepting_phones ? MF_CHECKED : 0), kCommandAcceptPhones,
                L"Let Android phones connect");
    AppendMenuW(phones, MF_STRING | (view_.confirms_new_phones ? MF_CHECKED : 0) | (view_.accepting_phones ? 0 : MF_GRAYED),
                kCommandConfirmNewPhones, L"Ask before a new phone connects");
    if (!view_.receiver_address.empty()) {
        AppendMenuW(phones, MF_STRING | MF_GRAYED, kCommandReceiverAddress,
                    std::format(L"This computer: {}", to_wide(view_.receiver_address)).c_str());
    }
    if (view_.confirms_new_phones && !view_.paired_phones.empty()) {
        AppendMenuW(phones, MF_SEPARATOR, 0, nullptr);
        for (size_t i = 0; i < view_.paired_phones.size(); ++i) {
            AppendMenuW(phones, MF_STRING, kForgetPhoneCommandBase + static_cast<UINT>(i),
                        std::format(L"Forget {}", menu_text(view_.paired_phones[i].name)).c_str());
        }
    }
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(phones), L"Android phones");
    AppendMenuW(menu, MF_STRING | (view_.always_on_top ? MF_CHECKED : 0), kCommandAlwaysOnTop, L"Always on top");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kCommandAbout, L"About Framebird");

    const auto paired = view_.paired_phones; // the list may change while the menu is open
    const UINT command = track_menu(menu, Target::More);
    if (command >= kForgetPhoneCommandBase && command < kForgetPhoneCommandBase + paired.size()) {
        actions_.forget_phone(paired[command - kForgetPhoneCommandBase].fingerprint);
        return;
    }
    switch (command) {
    case kCommandAcceptPhones: actions_.set_accept_phones(!view_.accepting_phones); break;
    case kCommandConfirmNewPhones: actions_.set_confirm_new_phones(!view_.confirms_new_phones); break;
    case kCommandSetUpCamera: actions_.set_up_camera(); break;
    case kCommandCameraControls: activate(Target::Controls); break;
    case kCommandRenameCamera:
        if (const auto name = ask_camera_name(window_, to_wide(view_.camera_name), vcam::kDefaultCameraName)) {
            actions_.rename_camera(win::to_utf8(*name));
        }
        break;
    case kCommandCameraDetails:
        MessageBoxW(window_, to_wide(view_.camera_detail).c_str(), L"Framebird Camera", MB_OK | MB_ICONWARNING);
        break;
    case kCommandAlwaysOnTop: actions_.set_always_on_top(!view_.always_on_top); break;
    case kCommandAbout: {
        std::wstring text = L"Framebird " FRAMEBIRD_VERSION_WSTRING
                            L"\nYour phone's camera, ready on your computer.\n\n"
                            L"Video stays between your phone and this computer.\n\nDesigned by BirdsCode.";
        if (view_.connected()) {
            text += std::format(L"\n\nConnected: {}\n{}", to_wide(view_.device_name),
                                to_wide(view_.phone_app_summary()));
        }
        MessageBoxW(window_, text.c_str(), L"About Framebird", MB_OK | MB_ICONINFORMATION);
        break;
    }
    default: break;
    }
}

} // namespace framebird::ui
