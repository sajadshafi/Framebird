#pragma once

#include "app/view_state.h"

#include <windows.h>

#include <cstdint>
#include <optional>
#include <vector>

namespace framebird::ui {

// The secondary "Camera controls" window: orientation, light and the manual
// adjustments the active camera supports, each with its current value and an
// automatic or reset option. Controls the camera can't adjust aren't shown.
// Like MainWindow it renders ViewState and reports changes through ViewActions.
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
        HWND label = nullptr;
        HWND slider = nullptr;
        HWND value = nullptr;
        HWND toggle = nullptr; // "Auto" checkbox, or "Reset" for controls without automatic mode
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
    void on_command(int id, int code);
    void on_scroll(HWND slider, int code);
    void send(Row& row, bool automatic, int32_t value);

    HWND add(const wchar_t* window_class, const wchar_t* text, DWORD style, int x, int y, int width, int height,
             int id = 0);
    [[nodiscard]] int px(float dips) const;
    [[nodiscard]] std::vector<protocol::ControlRange> slider_ranges() const;
    [[nodiscard]] const protocol::ControlRange* light_range() const;
    [[nodiscard]] protocol::ControlValue current(const protocol::ControlRange& range) const;

    app::ViewActions& actions_;
    const app::ViewState& view_;

    HWND window_ = nullptr;
    HFONT font_ = nullptr;
    float scale_ = 1.0f;

    // What the children were built for.
    std::optional<protocol::CameraPosition> built_camera_;
    std::vector<protocol::ControlRange> built_ranges_;

    std::vector<Row> rows_;
    HWND landscape_ = nullptr;
    HWND portrait_ = nullptr;
    HWND light_ = nullptr; // combo box, absent when the camera has no light
};

} // namespace framebird::ui
