#pragma once

#include "app/ui_dispatcher.h"
#include "app/view_state.h"
#include "ui/camera_controls_panel.h"
#include "ui/canvas.h"
#include "video/frame_store.h"

#include <windows.h>

#include <atomic>
#include <string>
#include <vector>

namespace framebird::ui {

inline constexpr wchar_t kMainWindowClass[] = L"FramebirdMainWindow";

// The single compact Framebird window: header with status, a large preview and
// a bottom bar with the connection, camera, resolution, frame rate and start/stop
// controls. Detailed camera adjustments live in the secondary CameraControlsPanel.
// It renders ViewState and reports user intent through ViewActions; it holds no
// application state of its own beyond hover feedback.
class MainWindow {
public:
    MainWindow(app::ViewActions& actions, const app::ViewState& view, video::FrameStore& frames,
               app::UiDispatcher& dispatcher);

    bool create(HINSTANCE instance, int show_command);
    [[nodiscard]] HWND hwnd() const { return window_; }

    void invalidate();
    // ViewState changed: repaint, and bring the controls panel up to date.
    void view_changed();
    void set_topmost(bool enabled);
    // Lets the controls panel handle keyboard navigation. Returns true if it took the message.
    bool pre_translate(MSG& message);

    // Safe from any thread. Coalesces repaints to one per displayed frame.
    void notify_frame_ready();

private:
    enum class Target { None, Connection, Camera, Resolution, FrameRate, Controls, QualityWarning, More, Primary };

    struct HitRegion {
        D2D1_RECT_F rect;
        Target target;
    };

    static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam);
    LRESULT handle_message(UINT message, WPARAM wparam, LPARAM lparam);

    void paint();
    void draw_header(const D2D1_RECT_F& area);
    void draw_preview(const D2D1_RECT_F& area);
    void draw_preview_message(const D2D1_RECT_F& area);
    void draw_preview_overlays(const D2D1_RECT_F& area);
    void draw_bottom_bar(const D2D1_RECT_F& area);
    void draw_notice(const D2D1_RECT_F& area);
    float draw_pill(const D2D1_RECT_F& area, float top, wchar_t icon, const D2D1_COLOR_F& icon_color,
                    const std::wstring& text, Target target);
    [[nodiscard]] float chip_width(wchar_t icon, const std::wstring& label, bool dropdown);
    float draw_chip(float x, const D2D1_RECT_F& bar, wchar_t icon, const std::wstring& label, bool dropdown,
                    Target target);
    void draw_primary_button(const D2D1_RECT_F& bar, const std::wstring& label);

    [[nodiscard]] Target hit_test(float x, float y) const;
    [[nodiscard]] D2D1_RECT_F region_of(Target target) const;
    void on_mouse_move(float x, float y);
    void on_click(float x, float y);
    void activate(Target target);

    void show_device_menu();
    void show_camera_menu();
    void show_resolution_menu();
    void show_frame_rate_menu();
    void show_quality_warning_menu();
    void show_more_menu();
    UINT track_menu(HMENU menu, Target anchor);

    // Converts a client-area pixel coordinate to DIPs.
    [[nodiscard]] float dip(int pixels) const;

    app::ViewActions& actions_;
    const app::ViewState& view_;
    video::FrameStore& frames_;
    app::UiDispatcher& dispatcher_;

    HWND window_ = nullptr;
    Canvas canvas_;
    CameraControlsPanel panel_;
    std::string shown_notice_; // the notice the dismiss timer runs for
    std::vector<HitRegion> regions_;
    Target hover_ = Target::None;
    bool tracking_mouse_ = false;
    uint64_t frame_sequence_ = 0;
    std::atomic<bool> frame_pending_{false};
};

} // namespace framebird::ui
