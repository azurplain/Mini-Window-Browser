#include "ThemeManager.h"

#include <dwmapi.h>

#include <algorithm>

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "dwmapi.lib")

namespace xiaochuang {

ThemeManager::ThemeManager() {
    D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2dFactory_.GetAddressOf());
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                        reinterpret_cast<IUnknown**>(writeFactory_.GetAddressOf()));
    if (writeFactory_) {
        writeFactory_->CreateTextFormat(L"Segoe UI Variable Text", nullptr,
            DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            14.0f, L"zh-CN", textFormat_.GetAddressOf());
        writeFactory_->CreateTextFormat(L"Segoe UI Variable Text", nullptr,
            DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            12.0f, L"zh-CN", smallTextFormat_.GetAddressOf());
        if (textFormat_) {
            textFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            textFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }
        if (smallTextFormat_) {
            smallTextFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
            smallTextFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            smallTextFormat_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        }
    }
    dark_ = SystemPrefersDark();
    RebuildPalette();
    RebuildBrushes();
}

ThemeManager::~ThemeManager() {
    if (windowBrush_) DeleteObject(windowBrush_);
    if (surfaceBrush_) DeleteObject(surfaceBrush_);
    if (chromeBrush_) DeleteObject(chromeBrush_);
}

bool ThemeManager::SetMode(ThemeMode mode) {
    const bool previousDark = dark_;
    const ThemeMode previousMode = mode_;
    mode_ = mode;
    dark_ = mode == ThemeMode::Dark || (mode == ThemeMode::System && SystemPrefersDark());
    if (previousDark == dark_ && previousMode == mode_) return false;
    RebuildPalette();
    RebuildBrushes();
    return true;
}

bool ThemeManager::RefreshSystemTheme() {
    if (mode_ != ThemeMode::System) return false;
    const bool nextDark = SystemPrefersDark();
    if (nextDark == dark_) return false;
    dark_ = nextDark;
    RebuildPalette();
    RebuildBrushes();
    return true;
}

void ThemeManager::ApplyWindowTheme(HWND window) const {
    if (!window) return;
    const BOOL useDark = dark_ ? TRUE : FALSE;
    DwmSetWindowAttribute(window, DWMWA_USE_IMMERSIVE_DARK_MODE, &useDark, sizeof(useDark));
    const DWM_WINDOW_CORNER_PREFERENCE corners = DWMWCP_ROUND;
    DwmSetWindowAttribute(window, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));
#ifdef DWMWA_BORDER_COLOR
    const COLORREF border = DWMWA_COLOR_NONE;
    DwmSetWindowAttribute(window, DWMWA_BORDER_COLOR, &border, sizeof(border));
#endif
}

void ThemeManager::DrawOwnerButton(const DRAWITEMSTRUCT& item, const std::wstring& text,
                                   bool accent, bool danger, COLORREF background,
                                   bool subtle, bool active, const wchar_t* glyph,
                                   bool leadingGlyph) const {
    const bool disabled = (item.itemState & ODS_DISABLED) != 0;
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    const bool hover = (item.itemState & ODS_HOTLIGHT) != 0;
    const UINT dpi = item.hwndItem ? GetDpiForWindow(item.hwndItem) : 96;
    const auto scale = [dpi](int v) { return MulDiv(v, static_cast<int>(dpi ? dpi : 96), 96); };
    if (background == CLR_INVALID) background = palette_.window;
    COLORREF fill = subtle ? background : palette_.surface;
    COLORREF stroke = subtle ? background : palette_.border;
    COLORREF textColor = palette_.text;
    if (!disabled && danger && (hover || pressed)) {
        fill = stroke = palette_.danger;
        textColor = RGB(255, 255, 255);
    } else if (!disabled && accent) {
        fill = stroke = pressed || hover ? palette_.accentHover : palette_.accent;
        textColor = palette_.accentText;
    } else if (active && !disabled) {
        fill = stroke = palette_.accentTint;
        textColor = palette_.accent;
    } else if (!disabled && (pressed || hover)) {
        fill = stroke = pressed ? palette_.surfacePressed : palette_.surfaceHover;
    } else if (disabled) {
        textColor = palette_.secondaryText;
    }
    RECT rect = item.rcItem;
    FillBackground(item.hDC, rect, background);
    InflateRect(&rect, -scale(2), -scale(2));
    if (rect.right <= rect.left || rect.bottom <= rect.top) return;
    DrawRoundedControl(item.hDC, rect, fill, stroke, L"", textColor,
                       static_cast<float>(scale(6)), background);
    SetBkMode(item.hDC, TRANSPARENT);
    SetTextColor(item.hDC, textColor);
    // Segoe Fluent Icons is available on Windows 11; fall back to MDL2
    // on Windows 10, then to the native caption text if neither is installed.
    if (glyph) {
        HFONT iconFont = CreateFontW(-scale(16), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
            DEFAULT_PITCH, L"Segoe Fluent Icons");
        HGDIOBJ oldFont = iconFont ? SelectObject(item.hDC, iconFont) : nullptr;
        wchar_t face[LF_FACESIZE]{};
        if (!iconFont || !GetTextFaceW(item.hDC, LF_FACESIZE, face) ||
            _wcsicmp(face, L"Segoe Fluent Icons") != 0) {
            if (oldFont) SelectObject(item.hDC, oldFont);
            if (iconFont) DeleteObject(iconFont);
            iconFont = CreateFontW(-scale(16), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                DEFAULT_PITCH, L"Segoe MDL2 Assets");
            oldFont = iconFont ? SelectObject(item.hDC, iconFont) : nullptr;
            if (!iconFont || !GetTextFaceW(item.hDC, LF_FACESIZE, face) ||
                _wcsicmp(face, L"Segoe MDL2 Assets") != 0) glyph = nullptr;
        }
        if (glyph) {
            RECT iconRect = rect;
            if (leadingGlyph) {
                iconRect.left += scale(7);
                iconRect.right = iconRect.left + scale(24);
            }
            DrawTextW(item.hDC, glyph, -1, &iconRect,
                DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
        if (oldFont) SelectObject(item.hDC, oldFont);
        if (iconFont) DeleteObject(iconFont);
    }
    if (!glyph || leadingGlyph) {
        RECT caption = rect;
        if (leadingGlyph) caption.left += scale(glyph ? 38 : 12);
        DrawTextW(item.hDC, text.c_str(), static_cast<int>(text.size()), &caption,
            (leadingGlyph ? DT_LEFT : DT_CENTER) | DT_VCENTER | DT_SINGLELINE |
            DT_END_ELLIPSIS | DT_NOPREFIX);
    }
    if ((item.itemState & ODS_FOCUS) != 0) {
        RECT focus = rect;
        InflateRect(&focus, -scale(2), -scale(2));
        DrawFocusRect(item.hDC, &focus);
    }
}

void ThemeManager::DrawTab(const DRAWITEMSTRUCT& item, const std::wstring& title, bool selected) const {
    const UINT dpi = item.hwndItem ? GetDpiForWindow(item.hwndItem) : 96;
    const auto scale = [dpi](int v) { return MulDiv(v, static_cast<int>(dpi ? dpi : 96), 96); };
    const COLORREF fill = selected ? palette_.surface : palette_.chrome;
    RECT rect = item.rcItem;
    FillBackground(item.hDC, rect, palette_.chrome);
    InflateRect(&rect, -scale(2), -scale(2));
    if (rect.right <= rect.left || rect.bottom <= rect.top) return;
    DrawRoundedControl(item.hDC, rect, fill, selected ? palette_.border : fill,
        L"", palette_.text, static_cast<float>(scale(6)), palette_.chrome);
    if (selected && rect.right - rect.left > scale(12)) {
        RECT indicator{rect.left + scale(6), rect.top + scale(2),
                       rect.right - scale(6), rect.top + scale(4)};
        FillBackground(item.hDC, indicator, palette_.accent);
    }
    SetBkMode(item.hDC, TRANSPARENT);
    SetTextColor(item.hDC, selected ? palette_.text : palette_.secondaryText);
    // The clickable close area must match HandleTabMouseDown's original item
    // geometry, including on high-DPI displays.
    const int width = item.rcItem.right - item.rcItem.left;
    const int height = item.rcItem.bottom - item.rcItem.top;
    const int closeWidth = std::min(width,
        std::max(scale(16), std::min(std::max(scale(24), height), width / 2)));
    const bool showClose = selected || width >= scale(64);
    RECT titleRect = rect;
    titleRect.left += std::min(scale(10), std::max(scale(2), width / 8));
    if (showClose) titleRect.right = item.rcItem.right - closeWidth;
    DrawTextW(item.hDC, title.c_str(), static_cast<int>(title.size()), &titleRect,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    if (showClose) {
        RECT closeRect = item.rcItem;
        closeRect.left = closeRect.right - closeWidth;
        SetTextColor(item.hDC, palette_.secondaryText);
        DrawTextW(item.hDC, L"×", 1, &closeRect,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
}

void ThemeManager::DrawCard(HDC dc, const RECT& rect, COLORREF background, UINT dpi) const {
    if (rect.right <= rect.left || rect.bottom <= rect.top) return;
    DrawRoundedControl(dc, rect, palette_.surface, palette_.border, L"", palette_.text,
        static_cast<float>(MulDiv(8, static_cast<int>(dpi ? dpi : 96), 96)), background);
}

void ThemeManager::FillBackground(HDC dc, const RECT& rect, COLORREF color) const {
    HBRUSH brush = CreateSolidBrush(color);
    FillRect(dc, &rect, brush);
    DeleteObject(brush);
}

bool ThemeManager::SystemPrefersDark() {
    DWORD value = 1;
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS) {
        return value == 0;
    }
    return false;
}

void ThemeManager::RebuildPalette() {
    if (dark_) {
        palette_.window = RGB(28, 31, 36);
        palette_.chrome = RGB(22, 25, 31);
        palette_.surface = RGB(37, 42, 50);
        palette_.surfaceHover = RGB(48, 55, 65);
        palette_.surfacePressed = RGB(57, 67, 79);
        palette_.text = RGB(242, 244, 247);
        palette_.secondaryText = RGB(179, 187, 199);
        palette_.border = RGB(58, 66, 77);
        palette_.accent = RGB(96, 181, 255);
        palette_.accentHover = RGB(130, 196, 255);
        palette_.accentText = RGB(14, 35, 53);
        palette_.accentTint = RGB(35, 63, 89);
        palette_.danger = RGB(196, 43, 28);
    } else {
        palette_ = ThemePalette{};
    }
}

void ThemeManager::RebuildBrushes() {
    if (windowBrush_) DeleteObject(windowBrush_);
    if (surfaceBrush_) DeleteObject(surfaceBrush_);
    if (chromeBrush_) DeleteObject(chromeBrush_);
    windowBrush_ = CreateSolidBrush(palette_.window);
    surfaceBrush_ = CreateSolidBrush(palette_.surface);
    chromeBrush_ = CreateSolidBrush(palette_.chrome);
}

D2D1_COLOR_F ThemeManager::ToD2D(COLORREF color) const {
    return D2D1::ColorF(GetRValue(color) / 255.0f, GetGValue(color) / 255.0f,
                        GetBValue(color) / 255.0f, 1.0f);
}

void ThemeManager::DrawRoundedControl(HDC dc, const RECT& rect, COLORREF fill, COLORREF stroke,
                                      const std::wstring& text, COLORREF textColor, float radius,
                                      COLORREF background) const {
    bool rendered = false;
    if (d2dFactory_) {
        if (!dcRenderTarget_) {
            const D2D1_RENDER_TARGET_PROPERTIES properties = D2D1::RenderTargetProperties(
                D2D1_RENDER_TARGET_TYPE_DEFAULT,
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
            d2dFactory_->CreateDCRenderTarget(&properties, dcRenderTarget_.GetAddressOf());
        }
        if (dcRenderTarget_ && SUCCEEDED(dcRenderTarget_->BindDC(dc, &rect))) {
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> fillBrush;
            Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> strokeBrush;
            if (SUCCEEDED(dcRenderTarget_->CreateSolidColorBrush(ToD2D(fill), fillBrush.GetAddressOf())) &&
                SUCCEEDED(dcRenderTarget_->CreateSolidColorBrush(ToD2D(stroke), strokeBrush.GetAddressOf()))) {
                const D2D1_RECT_F local = D2D1::RectF(0.5f, 0.5f,
                    static_cast<float>(rect.right - rect.left) - 0.5f,
                    static_cast<float>(rect.bottom - rect.top) - 0.5f);
                const D2D1_ROUNDED_RECT rounded{local, radius, radius};
                dcRenderTarget_->BeginDraw();
                dcRenderTarget_->Clear(ToD2D(background));
                dcRenderTarget_->FillRoundedRectangle(rounded, fillBrush.Get());
                dcRenderTarget_->DrawRoundedRectangle(rounded, strokeBrush.Get(), 1.0f);
                const HRESULT drawResult = dcRenderTarget_->EndDraw();
                rendered = SUCCEEDED(drawResult);
                if (drawResult == D2DERR_RECREATE_TARGET) dcRenderTarget_.Reset();
            }
        }
    }
    if (!rendered) {
        FillBackground(dc, rect, background);
        HBRUSH fillBrush = CreateSolidBrush(fill);
        HPEN strokePen = CreatePen(PS_SOLID, 1, stroke);
        HGDIOBJ oldBrush = SelectObject(dc, fillBrush);
        HGDIOBJ oldPen = SelectObject(dc, strokePen);
        const int diameter = std::max(2, static_cast<int>(radius * 2.0f));
        RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom, diameter, diameter);
        SelectObject(dc, oldPen);
        SelectObject(dc, oldBrush);
        DeleteObject(strokePen);
        DeleteObject(fillBrush);
    }
    if (!text.empty()) {
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, textColor);
        RECT copy = rect;
        DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &copy,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    }
}

} // namespace xiaochuang
