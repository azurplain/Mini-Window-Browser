#pragma once

#include "AppModel.h"

#include <d2d1.h>
#include <windows.h>
#include <wrl/client.h>

namespace xiaochuang {

struct BrowserLayout;

// Only memory DCs are cached. A window DC always stays with BeginPaint/EndPaint.
class PaintSurface {
public:
    PaintSurface() = default;
    ~PaintSurface();
    PaintSurface(const PaintSurface&) = delete;
    PaintSurface& operator=(const PaintSurface&) = delete;
    HDC Reserve(int width, int height);

private:
    int width_ = 0, height_ = 0;
    HDC dc_ = nullptr;
    HBITMAP bitmap_ = nullptr;
    HGDIOBJ previous_ = nullptr;
};

struct ThemePalette {
    COLORREF window = RGB(245, 246, 250);
    COLORREF chrome = RGB(237, 239, 246);
    COLORREF surface = RGB(255, 255, 255);
    COLORREF surfaceHover = RGB(228, 232, 245);
    COLORREF surfacePressed = RGB(210, 216, 237);
    COLORREF text = RGB(31, 35, 48);
    COLORREF secondaryText = RGB(92, 99, 122);
    COLORREF border = RGB(211, 215, 228);
    COLORREF accent = RGB(66, 76, 200);
    COLORREF accentHover = RGB(51, 62, 183);
    COLORREF onAccent = RGB(255, 255, 255);
    COLORREF danger = RGB(196, 43, 58);
};

enum class ButtonStyle { Standard, Primary, Caption, Close, Favorite, Delete };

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

    // Paint one complete tool strip or button before exposing its changed
    // pixels. Never allocate a page-sized surface or copy the browser HWND.
    template<class Draw>
    void PaintBuffered(HDC destination, int width, int height, Draw draw) const {
        RECT clip{}, bounds{0, 0, width, height}, dirty{};
        const int result = GetClipBox(destination, &clip);
        if (result == ERROR || buffering_) { draw(destination); return; }
        if (!IntersectRect(&dirty, &bounds, &clip)) return;
        HDC memory = buffer_.Reserve((width + 127) / 128 * 128, height);
        const int state = memory ? SaveDC(memory) : 0;
        if (!state) { draw(destination); return; }
        buffering_ = true;
        SelectObject(memory, GetCurrentObject(destination, OBJ_FONT));
        IntersectClipRect(memory, dirty.left, dirty.top, dirty.right, dirty.bottom);
        draw(memory);
        const bool copied = BitBlt(destination, dirty.left, dirty.top,
            dirty.right - dirty.left, dirty.bottom - dirty.top,
            memory, dirty.left, dirty.top, SRCCOPY) != FALSE;
        RestoreDC(memory, state);
        buffering_ = false;
        if (!copied) draw(destination);
    }
    void DrawBrowserFrame(HDC dc, int width, const BrowserLayout& layout, UINT dpi,
                          bool focused, bool loading) const;
    void DrawOwnerButton(const DRAWITEMSTRUCT& item, const std::wstring& text,
                         ButtonStyle style, UINT dpi) const;
    void DrawTab(const DRAWITEMSTRUCT& item, const std::wstring& title, bool selected, UINT dpi,
                 bool hotClose = false) const;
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
                            COLORREF background, float thickness = 1.0f, float iconScale = 0.0f) const;

    struct Shape {
        int width{}, height{};
        COLORREF fill{}, stroke{}, background{}, ink{};
        float radius{}, thickness{}, iconScale{};
        wchar_t glyph{};
        bool operator==(const Shape&) const = default;
    };
    struct Tile {
        Shape key{};
        bool icon = false;
    };
    bool Rasterize(HDC dc, const RECT& rect, const Shape& shape) const;
    bool PaintShape(HDC dc, const RECT& rect, Shape shape) const;
    // Bounded independently of the number of titles, URLs, widths and DPIs.
    // Only backgrounds and caption geometry are cached. Text is always live.
    mutable std::array<Tile, 20> tiles_{};
    mutable size_t nextTile_ = 0;
    mutable int tileWidth_ = 0, tileHeight_ = 0;
    mutable PaintSurface atlas_;
    mutable PaintSurface buffer_;
    mutable bool buffering_ = false;
    ThemeMode mode_ = ThemeMode::System;
    bool dark_ = false;
    ThemePalette palette_;
    HBRUSH windowBrush_ = nullptr;
    HBRUSH surfaceBrush_ = nullptr;
    HBRUSH chromeBrush_ = nullptr;
    Microsoft::WRL::ComPtr<ID2D1Factory> d2dFactory_;
    mutable Microsoft::WRL::ComPtr<ID2D1DCRenderTarget> dcRenderTarget_;
    mutable Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> fillBrush_;
    mutable Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> strokeBrush_;
};

} // namespace xiaochuang
