#include "ui/canvas.h"

#include <algorithm>

namespace framebird::ui {

using Microsoft::WRL::ComPtr;

namespace {

struct FormatSpec {
    const wchar_t* family;
    float size;
    DWRITE_FONT_WEIGHT weight;
};

constexpr FormatSpec kFormats[] = {
    {L"Segoe UI", 20.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD},  // Headline
    {L"Segoe UI", 16.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD},  // Title
    {L"Segoe UI", 13.0f, DWRITE_FONT_WEIGHT_NORMAL},     // Body
    {L"Segoe UI", 13.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD},  // BodyStrong
    {L"Segoe UI", 12.0f, DWRITE_FONT_WEIGHT_NORMAL},     // Small
    {L"Segoe UI", 11.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD},  // Caption
    {L"Segoe MDL2 Assets", 9.0f, DWRITE_FONT_WEIGHT_NORMAL},  // IconSmall
    {L"Segoe MDL2 Assets", 14.0f, DWRITE_FONT_WEIGHT_NORMAL}, // Icon
    {L"Segoe MDL2 Assets", 40.0f, DWRITE_FONT_WEIGHT_NORMAL}, // IconLarge
};

DWRITE_TEXT_ALIGNMENT to_dwrite(Align align) {
    switch (align) {
    case Align::Center: return DWRITE_TEXT_ALIGNMENT_CENTER;
    case Align::Trailing: return DWRITE_TEXT_ALIGNMENT_TRAILING;
    case Align::Leading: break;
    }
    return DWRITE_TEXT_ALIGNMENT_LEADING;
}

} // namespace

bool Canvas::attach(HWND window) {
    window_ = window;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory_.GetAddressOf()))) {
        return false;
    }
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(dwrite_.GetAddressOf())))) {
        return false;
    }
    create_text_formats();
    return true;
}

void Canvas::create_text_formats() {
    for (size_t i = 0; i < formats_.size(); ++i) {
        const auto& spec = kFormats[i];
        dwrite_->CreateTextFormat(spec.family, nullptr, spec.weight, DWRITE_FONT_STYLE_NORMAL,
                                  DWRITE_FONT_STRETCH_NORMAL, spec.size, L"", &formats_[i]);
        formats_[i]->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        formats_[i]->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }
}

bool Canvas::create_device_resources() {
    if (target_) {
        return true;
    }
    RECT client{};
    GetClientRect(window_, &client);
    const auto size = D2D1::SizeU(static_cast<UINT32>(client.right - client.left),
                                  static_cast<UINT32>(client.bottom - client.top));

    const auto properties = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
                                                         D2D1::PixelFormat(), dpi_, dpi_);
    // IMMEDIATELY keeps the UI thread from blocking on vsync while video is flowing.
    const auto hwnd_properties = D2D1::HwndRenderTargetProperties(window_, size, D2D1_PRESENT_OPTIONS_IMMEDIATELY);
    if (FAILED(factory_->CreateHwndRenderTarget(properties, hwnd_properties, &target_))) {
        return false;
    }
    target_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    return SUCCEEDED(target_->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::White), &brush_));
}

void Canvas::discard_device_resources() {
    image_.Reset();
    brush_.Reset();
    target_.Reset();
}

bool Canvas::begin() {
    if (!create_device_resources()) {
        return false;
    }
    target_->BeginDraw();
    target_->SetTransform(D2D1::Matrix3x2F::Identity());
    return true;
}

void Canvas::end() {
    if (target_->EndDraw() == D2DERR_RECREATE_TARGET) {
        discard_device_resources();
    }
}

void Canvas::resize(uint32_t width_px, uint32_t height_px) {
    if (target_) {
        target_->Resize(D2D1::SizeU(width_px, height_px));
    }
}

void Canvas::set_dpi(float dpi) {
    dpi_ = dpi;
    if (target_) {
        target_->SetDpi(dpi, dpi);
    }
}

D2D1_SIZE_F Canvas::size() const {
    if (target_) {
        return target_->GetSize();
    }
    RECT client{};
    GetClientRect(window_, &client);
    const float scale = 96.0f / dpi_;
    return {static_cast<float>(client.right) * scale, static_cast<float>(client.bottom) * scale};
}

ID2D1SolidColorBrush* Canvas::brush(const D2D1_COLOR_F& color) {
    brush_->SetColor(color);
    return brush_.Get();
}

void Canvas::clear(const D2D1_COLOR_F& color) {
    target_->Clear(color);
}

void Canvas::fill_rounded(const D2D1_RECT_F& rect, float radius, const D2D1_COLOR_F& color) {
    target_->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), brush(color));
}

void Canvas::stroke_rounded(const D2D1_RECT_F& rect, float radius, const D2D1_COLOR_F& color, float width) {
    // Inset by half the stroke so a 1-DIP line stays crisp inside the shape.
    const D2D1_RECT_F inner{rect.left + width / 2, rect.top + width / 2, rect.right - width / 2,
                            rect.bottom - width / 2};
    target_->DrawRoundedRectangle(D2D1::RoundedRect(inner, radius, radius), brush(color), width);
}

void Canvas::fill_circle(D2D1_POINT_2F center, float radius, const D2D1_COLOR_F& color) {
    target_->FillEllipse(D2D1::Ellipse(center, radius, radius), brush(color));
}

void Canvas::stroke_circle(D2D1_POINT_2F center, float radius, const D2D1_COLOR_F& color, float width) {
    target_->DrawEllipse(D2D1::Ellipse(center, radius, radius), brush(color), width);
}

void Canvas::text(std::wstring_view text, const D2D1_RECT_F& rect, TextStyle style, const D2D1_COLOR_F& color,
                  Align align) {
    auto* format = formats_[static_cast<size_t>(style)].Get();
    format->SetTextAlignment(to_dwrite(align));
    target_->DrawText(text.data(), static_cast<UINT32>(text.size()), format, rect, brush(color),
                      D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

float Canvas::paragraph(std::wstring_view text, const D2D1_RECT_F& rect, TextStyle style,
                        const D2D1_COLOR_F& color, Align align) {
    ComPtr<IDWriteTextLayout> layout;
    if (FAILED(dwrite_->CreateTextLayout(text.data(), static_cast<UINT32>(text.size()),
                                         formats_[static_cast<size_t>(style)].Get(), rect.right - rect.left,
                                         rect.bottom - rect.top, &layout))) {
        return 0;
    }
    layout->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    layout->SetTextAlignment(to_dwrite(align));
    layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    target_->DrawTextLayout({rect.left, rect.top}, layout.Get(), brush(color));

    DWRITE_TEXT_METRICS metrics{};
    layout->GetMetrics(&metrics);
    return metrics.height;
}

float Canvas::measure(std::wstring_view text, TextStyle style) {
    ComPtr<IDWriteTextLayout> layout;
    if (FAILED(dwrite_->CreateTextLayout(text.data(), static_cast<UINT32>(text.size()),
                                         formats_[static_cast<size_t>(style)].Get(), 10000.0f, 100.0f, &layout))) {
        return 0;
    }
    DWRITE_TEXT_METRICS metrics{};
    layout->GetMetrics(&metrics);
    return metrics.widthIncludingTrailingWhitespace;
}

void Canvas::upload_image(uint32_t width, uint32_t height, const uint8_t* bgra) {
    if (!target_) {
        return;
    }
    if (image_) {
        const auto current = image_->GetPixelSize();
        if (current.width != width || current.height != height) {
            image_.Reset();
        }
    }
    if (!image_) {
        const auto properties = D2D1::BitmapProperties(
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96.0f, 96.0f);
        if (FAILED(target_->CreateBitmap(D2D1::SizeU(width, height), properties, &image_))) {
            return;
        }
    }
    image_->CopyFromMemory(nullptr, bgra, width * 4);
}

void Canvas::draw_image_fit(const D2D1_RECT_F& rect, float radius) {
    if (!image_) {
        return;
    }
    const auto source = image_->GetPixelSize();
    const float box_w = rect.right - rect.left;
    const float box_h = rect.bottom - rect.top;
    const float scale = std::min(box_w / static_cast<float>(source.width), box_h / static_cast<float>(source.height));
    const float w = static_cast<float>(source.width) * scale;
    const float h = static_cast<float>(source.height) * scale;
    const float x = rect.left + (box_w - w) / 2;
    const float y = rect.top + (box_h - h) / 2;

    ComPtr<ID2D1RoundedRectangleGeometry> clip;
    factory_->CreateRoundedRectangleGeometry(D2D1::RoundedRect(rect, radius, radius), &clip);
    target_->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), clip.Get()), nullptr);
    target_->DrawBitmap(image_.Get(), D2D1::RectF(x, y, x + w, y + h), 1.0f,
                        D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    target_->PopLayer();
}

} // namespace framebird::ui
