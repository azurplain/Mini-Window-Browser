#pragma once

#include "AppModel.h"

#include <d2d1.h>
#include <dwrite.h>
#include <windows.h>
#include <wrl/client.h>

namespace xiaochuang {

// Shared Fluent-inspired design tokens for all native windows. Keep opaque
// surfaces: the main window's layered/region semantics belong to its controller.
struct ThemePalette {
    COLORREF window = RGB(243, 243, 243);
    COLORREF chrome = RGB(235, 239, 244);
    COLORREF surface = RGB(255, 255, 255);
    COLORREF surfaceHover = RGB(230, 235, 241);
    COLORREF surfacePressed = RGB(216, 225, 235);
    COLORREF text = RGB(28, 30, 34);
    COLORREF secondaryText = RGB(91, 97, 105);
    COLORREF border = RGB(214, 218, 224);
    COLORREF accent = RGB(0, 103, 192);
    COLORREF accentHover = RGB(0, 90, 158);
    COLORREF accentText = RGB(255, 255, 255);
    COLORREF accentTint = RGB(221, 235, 249);
    COLORREF danger = RGB(196, 43, 28);

};

class ThemeManager {
public:
    ThemeManager();
    ~ThemeManager();
    ThemeManager(const ThemeManager&) = delete;
    ThemeManager& operator=(const ThemeManager&) = delete;

    bool SetMode(ThemeMode mode);
    bool RefreshSystemTheme();
    bool IsDark() const noexcept { return dark_; }
    const ThemePalette& Palette() const noexcept { return palette_; }

    void ApplyWindowTheme(HWND window) const;
    void DrawOwnerButton(const DRAWITEMSTRUCT& item, const std::wstring& text,
                         bool accent = false, bool danger = false,
                         COLORREF background = CLR_INVALID,
                         bool subtle = false, bool active = false,
                         const wchar_t* glyph = nullptr, bool leadingGlyph = false) const;
    void DrawCard(HDC dc, const RECT& rect, COLORREF background, UINT dpi) const;
    void DrawSettingsSwitch(HDC dc, const RECT& rect, const std::wstring& text,
                            bool checked, bool enabled, bool focused, UINT dpi) const;
    void DrawTab(const DRAWITEMSTRUCT& item, const std::wstring& title, bool selected) const;
    void FillBackground(HDC dc, const RECT& rect, COLORREF color) const;
    HBRUSH WindowBrush() const noexcept { return windowBrush_; }
    HBRUSH SurfaceBrush() const noexcept { return surfaceBrush_; }
    HBRUSH ChromeBrush() const noexcept { return chromeBrush_; }

private:
    static bool SystemPrefersDark();
    void RebuildPalette();
    void RebuildBrushes();
    D2D1_COLOR_F ToD2D(COLORREF color) const;
    void DrawRoundedControl(HDC dc, const RECT& rect, COLORREF fill, COLORREF stroke,
                            const std::wstring& text, COLORREF textColor, float radius,
                            COLORREF background) const;

    ThemeMode mode_ = ThemeMode::System;
    bool dark_ = false;
    ThemePalette palette_;
    HBRUSH windowBrush_ = nullptr;
    HBRUSH surfaceBrush_ = nullptr;
    HBRUSH chromeBrush_ = nullptr;
    Microsoft::WRL::ComPtr<ID2D1Factory> d2dFactory_;
    mutable Microsoft::WRL::ComPtr<ID2D1DCRenderTarget> dcRenderTarget_;
    Microsoft::WRL::ComPtr<IDWriteFactory> writeFactory_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> textFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> smallTextFormat_;
};

} // namespace xiaochuang
