#pragma once

#include <d2d1.h>
#include <dwrite.h>
#include <windows.h>
#include <wrl/client.h>

#include <array>
#include <cstdint>
#include <string_view>

namespace framebird::ui {

enum class TextStyle { Headline, Title, Body, BodyStrong, Small, Caption, IconSmall, Icon, IconLarge, Count };

enum class Align { Leading, Center, Trailing };

// Thin drawing layer over Direct2D and DirectWrite. All coordinates are DIPs.
// Recreates device resources transparently when the GPU device is lost.
class Canvas {
public:
    bool attach(HWND window);

    // Returns false if drawing isn't possible right now.
    bool begin();
    void end();

    void resize(uint32_t width_px, uint32_t height_px);
    void set_dpi(float dpi);
    [[nodiscard]] float dpi() const { return dpi_; }
    [[nodiscard]] D2D1_SIZE_F size() const;

    void clear(const D2D1_COLOR_F& color);
    void fill_rounded(const D2D1_RECT_F& rect, float radius, const D2D1_COLOR_F& color);
    void stroke_rounded(const D2D1_RECT_F& rect, float radius, const D2D1_COLOR_F& color, float width = 1.0f);
    void fill_circle(D2D1_POINT_2F center, float radius, const D2D1_COLOR_F& color);
    void stroke_circle(D2D1_POINT_2F center, float radius, const D2D1_COLOR_F& color, float width);

    void text(std::wstring_view text, const D2D1_RECT_F& rect, TextStyle style, const D2D1_COLOR_F& color,
              Align align = Align::Leading);
    // Wrapping paragraph text; returns the height used.
    float paragraph(std::wstring_view text, const D2D1_RECT_F& rect, TextStyle style, const D2D1_COLOR_F& color,
                    Align align = Align::Center);
    [[nodiscard]] float measure(std::wstring_view text, TextStyle style);

    // Preview image: upload a BGRA frame, then draw it aspect-fit inside a rounded rect.
    void upload_image(uint32_t width, uint32_t height, const uint8_t* bgra);
    void release_image() { image_.Reset(); }
    [[nodiscard]] bool has_image() const { return image_ != nullptr; }
    void draw_image_fit(const D2D1_RECT_F& rect, float radius);

private:
    bool create_device_resources();
    void discard_device_resources();
    void create_text_formats();
    ID2D1SolidColorBrush* brush(const D2D1_COLOR_F& color);

    HWND window_ = nullptr;
    float dpi_ = 96.0f;

    Microsoft::WRL::ComPtr<ID2D1Factory> factory_;
    Microsoft::WRL::ComPtr<IDWriteFactory> dwrite_;
    std::array<Microsoft::WRL::ComPtr<IDWriteTextFormat>, static_cast<size_t>(TextStyle::Count)> formats_;

    Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> target_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap> image_;
};

} // namespace framebird::ui
