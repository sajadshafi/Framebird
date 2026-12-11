#pragma once

#include <d2d1.h>

#include <cstdint>

// Visual tokens taken from the Framebird interface concept (assets/brand).
namespace framebird::ui::theme {

constexpr D2D1_COLOR_F rgb(uint32_t hex, float alpha = 1.0f) {
    return {static_cast<float>((hex >> 16) & 0xFF) / 255.0f, static_cast<float>((hex >> 8) & 0xFF) / 255.0f,
            static_cast<float>(hex & 0xFF) / 255.0f, alpha};
}

// Surfaces
constexpr auto kBackground = rgb(0x141D26);
constexpr auto kPreview = rgb(0x0B1117);
constexpr auto kBar = rgb(0x18232C);
constexpr auto kBarStroke = rgb(0x34434C);
constexpr auto kChip = rgb(0x23313A);
constexpr auto kChipHover = rgb(0x2C3D47);
constexpr auto kOverlay = rgb(0x101A20, 0.72f);

// Text
constexpr auto kTextPrimary = rgb(0xEEF4F3);
constexpr auto kTextSecondary = rgb(0xA9C3BC);
constexpr auto kTextMuted = rgb(0x7D8F93);

// Accent and status
constexpr auto kAccent = rgb(0x46C5AE);
constexpr auto kAccentHover = rgb(0x5AD4BE);
constexpr auto kOnAccent = rgb(0x102B29);
constexpr auto kReady = rgb(0x54D6AD);
constexpr auto kWarning = rgb(0xE6BD68);
constexpr auto kError = rgb(0xF27770);
constexpr auto kIdle = rgb(0x7D8F93);

// The title bar colour on Windows 11, as a COLORREF (0x00BBGGRR).
constexpr uint32_t kCaptionColorRef = 0x00261D14;

// Layout, in device-independent pixels
constexpr float kMargin = 20.0f;
constexpr float kHeaderHeight = 44.0f;
constexpr float kBarHeight = 56.0f;
constexpr float kGap = 14.0f;
constexpr float kPreviewRadius = 16.0f;
constexpr float kBarRadius = 13.0f;
constexpr float kChipHeight = 34.0f;
constexpr float kChipRadius = 8.0f;
constexpr float kChipPadding = 14.0f;

constexpr int kDefaultWidth = 960;
constexpr int kDefaultHeight = 620;
constexpr int kMinWidth = 760;
constexpr int kMinHeight = 460;

// Segoe MDL2 Assets glyphs (present on Windows 10 and 11)
constexpr wchar_t kIconUsb = L'';
constexpr wchar_t kIconWifi = L'';
constexpr wchar_t kIconCamera = L'';
constexpr wchar_t kIconChevronDown = L'';
constexpr wchar_t kIconMore = L'';
constexpr wchar_t kIconPhone = L'';
constexpr wchar_t kIconWarning = L'';
constexpr wchar_t kIconControls = L''; // Equalizer: the Camera controls panel

} // namespace framebird::ui::theme
