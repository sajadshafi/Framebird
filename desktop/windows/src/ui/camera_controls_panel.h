#pragma once

#include "app/view_state.h"

#include <windows.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace framebird::ui {

// The secondary "Camera settings" window. One row per adjustment the active
// camera supports (exposure time, ISO, exposure compensation, white balance,
// tint, focus, zoom): an icon, a pencil that switches between automatic and
// manual, a slider and a number box with arrows. Below them a toolbar holds the
// phone's battery, the light (each click steps it up, then off), mirror, flip,
// camera switch, orientation and reset. Anything the camera can't do is left
// out or disabled. Like MainWindow it renders ViewState and reports changes
// through ViewActions.
class CameraControlsPanel {
public:
    CameraControlsPanel(app::ViewActions& actions, const app::ViewState& view);
    ~CameraControlsPanel();

    CameraControlsPanel(const CameraControlsPanel&) = delete;
    CameraControlsPanel& operator=(const CameraControlsPanel&) = delete;

    void show(HWND owner);
    void hide();
    [[nodiscard]] bool visible() const;
    [[nodiscard]] HWND hwnd() const { return window_; }

    // ViewState changed. Rebuilds only when the camera or what it offers changed.
    void update();

private:
    struct Row {
        protocol::ControlRange range;
        HWND icon = nullptr;
        HWND toggle = nullptr; // pencil (manual) for controls with an automatic mode, zoom factor label for zoom
        HWND slider = nullptr;
        HWND edit = nullptr;
        HWND spin = nullptr;
        bool dragging = false;
        uint64_t last_sent_ms = 0;
        // What the row shows, to skip redundant updates.
        bool automatic = false;
        int32_t current = 0;
        bool enabled = true;
    };

    static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam);
    LRESULT handle_message(UINT message, WPARAM wparam, LPARAM lparam);

    void build();
    void clear_children();
    void sync();
    void sync_toolbar();
    void on_command(int id, int code, HWND control);
    void on_scroll(HWND slider, int code);
    void on_spin(HWND spin, int delta);
    void commit_edit(Row& row);
    void send(Row& row, bool automatic, int32_t value);
    void send_toggle(protocol::CameraControl control, int32_t value);

    HWND add(const wchar_t* window_class, const wchar_t* text, DWORD style, float x, float y, float width,
             float height, int id = 0, HFONT font = nullptr);
    void tip(HWND control, const std::wstring& text);
    [[nodiscard]] int px(float dips) const;
    [[nodiscard]] const protocol::ControlRange* range(protocol::CameraControl control) const;
    [[nodiscard]] protocol::ControlValue current(const protocol::ControlRange& range) const;
    [[nodiscard]] Row* row_of(HWND control);

    app::ViewActions& actions_;
    const app::ViewState& view_;

    HWND window_ = nullptr;
    HWND tooltip_ = nullptr;
    HFONT font_ = nullptr;
    HFONT icon_font_ = nullptr;   // Segoe MDL2 Assets
    HFONT symbol_font_ = nullptr; // Segoe UI Symbol, for glyphs MDL2 lacks
    HFONT label_font_ = nullptr;  // small bold, for "ISO"
    float scale_ = 1.0f;

    // What the children were built for.
    std::optional<protocol::CameraPosition> built_camera_;
    std::vector<protocol::ControlRange> built_ranges_;
    bool built_outdated_ = false; // built for a phone app that doesn't report its camera

    std::vector<Row> rows_;
    HWND battery_icon_ = nullptr;
    HWND battery_text_ = nullptr;
    HWND light_ = nullptr;
    HWND mirror_ = nullptr;
    HWND flip_ = nullptr;
    HWND switch_camera_ = nullptr;
    HWND portrait_ = nullptr;
    std::wstring shown_light_; // light button caption, to skip redundant updates
};

} // namespace framebird::ui
