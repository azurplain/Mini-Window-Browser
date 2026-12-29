#include "ThemeManager.h"
#include "BrowserLayout.h"

#include <dwmapi.h>

#include <algorithm>
#include <cmath>

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwmapi.lib")

namespace xiaochuang {
namespace {
// Caption characters are kept as the native control text and GDI fallback.
// Draw the normal path geometrically so that fallback fonts cannot replace
// a restore or list glyph with an empty square.
bool DrawCaptionGlyph(ID2D1RenderTarget* target, ID2D1SolidColorBrush* ink, ID2D1SolidColorBrush* fill,
                      wchar_t glyph, float width, float height, float unit) {
    const float x = width * .5f;
    const float y = height * .5f;
    const auto point = [&](float dx, float dy) { return D2D1::Point2F(x + dx * unit, y + dy * unit); };
    const auto line = [&](float x1, float y1, float x2, float y2) {
        target->DrawLine(point(x1, y1), point(x2, y2), ink, 1.35f * unit);
    };
    const auto rectangle = [&](float l, float t, float r, float b) {
        D2D1_RECT_F rect{x + l*unit, y + t*unit, x + r*unit, y + b*unit};
        target->FillRectangle(rect, fill);
        target->DrawRectangle(rect, ink, 1.2f * unit);
    };
    switch (glyph) {
    case L'⋯':
        for (int i = -1; i <= 1; ++i)
            target->FillEllipse(D2D1::Ellipse(point(i * 5.f, 0.f), unit * 1.3f, unit * 1.3f), ink);
        break;
    case L'⌄': line(-5, -2.5f, .4f, 2.9f); line(-.4f, 2.9f, 5, -2.5f); break;
    case L'＋': line(-5.5f, 0, 5.5f, 0); line(0, -5.5f, 0, 5.5f); break;
    case L'—': line(-5, .5f, 5, .5f); break;
    case L'□': rectangle(-4.5f, -4.5f, 4.5f, 4.5f); break;
    case L'❐': rectangle(-2.5f, -5.5f, 5.5f, 2.5f); rectangle(-5.5f, -2.5f, 2.5f, 5.5f); break;
    case L'×': line(-4.5f, -4.5f, 4.5f, 4.5f); line(-4.5f, 4.5f, 4.5f, -4.5f); break;
    default: return false;
    }
    return true;
}
}

PaintSurface::~PaintSurface() {
    if (previous_) SelectObject(dc_, previous_);
    if (bitmap_) DeleteObject(bitmap_);
    if (dc_) DeleteDC(dc_);
}

HDC PaintSurface::Reserve(int width, int height) {
    if (width <= 0 || height <= 0 || width > 32768 || height > 2048) return nullptr;
    if (bitmap_ && width <= width_ && height <= height_) return dc_;
    if (!dc_) dc_ = CreateCompatibleDC(nullptr);
    if (!dc_) return nullptr;
    BITMAPINFO info{};
    auto& header = info.bmiHeader;
    header.biSize = sizeof(header);
    header.biWidth = std::max(width_, width);
    header.biHeight = -std::max(height_, height);
    // Permit tall high-DPI panels without increasing the previous pixel cap.
    if (header.biWidth > (32768 * 1024) / -header.biHeight) return nullptr;
    header.biPlanes = 1;
    header.biBitCount = 32;
    header.biCompression = BI_RGB;
    void* pixels = nullptr;
    HBITMAP bitmap = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    if (!bitmap) return nullptr;
    const auto old = SelectObject(dc_, bitmap);
    if (!old || old == HGDI_ERROR) {
        DeleteObject(bitmap);
        return nullptr;
    }
    if (bitmap_) DeleteObject(bitmap_);
    else previous_ = old;
    bitmap_ = bitmap;
    width_ = header.biWidth;
    height_ = -header.biHeight;
    return dc_;
}

ThemeManager::ThemeManager() {
    D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2dFactory_.GetAddressOf());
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

void ThemeManager::DrawBrowserFrame(HDC dc, int width, const BrowserLayout& layout, UINT dpi,
                                    bool focused, bool loading) const {
    const int top = MulDiv(32, dpi, 96);
    const int height = top + MulDiv(36, dpi, 96);
    PaintBuffered(dc, width, height, [&](HDC surface) {
        FillBackground(surface, {0, 0, width, top}, palette_.chrome);
        FillBackground(surface, {0, top, width, height}, palette_.window);
        const auto& frame = layout.addressFrame;
        if (!IsRectEmpty(&frame) && RectVisible(surface, &frame)) {
            const float unit = dpi / 96.f;
            DrawRoundedControl(surface, frame, palette_.surface, focused ? palette_.accent : palette_.border,
                               L"", palette_.text, unit * 7.f, palette_.window, focused ? unit * 1.6f : 1.f);
        }
        const RECT divider{0, height - (loading ? MulDiv(2, dpi, 96) : 1), width, height};
        FillBackground(surface, divider, loading ? palette_.accent : palette_.border);
    });
}

void ThemeManager::DrawOwnerButton(const DRAWITEMSTRUCT& item, const std::wstring& text,
                                   ButtonStyle style, UINT dpi) const {
    const bool disabled = (item.itemState & ODS_DISABLED) != 0;
    const bool pressed = !disabled && (item.itemState & ODS_SELECTED) != 0;
    const bool hover = !disabled && (item.itemState & ODS_HOTLIGHT) != 0;
    const bool caption = style == ButtonStyle::Caption || style == ButtonStyle::Close;
    const COLORREF background = caption ? palette_.chrome : palette_.window;
    COLORREF fill = pressed ? palette_.surfacePressed :
                    hover ? palette_.surfaceHover : caption ? background : palette_.surface;
    COLORREF stroke = caption ? fill : palette_.border;
    COLORREF label = disabled ? palette_.secondaryText : palette_.text;
    if (!disabled) {
        if (style == ButtonStyle::Primary) {
            fill = stroke = (pressed || hover) ? palette_.accentHover : palette_.accent;
            label = palette_.onAccent;
        } else if (style == ButtonStyle::Close || style == ButtonStyle::Delete) {
            if (hover || pressed) {
                fill = stroke = pressed ? RGB(157, 29, 46) : palette_.danger;
                label = RGB(255, 255, 255);
            } else if (!caption) label = dark_ ? RGB(255, 146, 155) : palette_.danger;
        } else if (style == ButtonStyle::Favorite || (hover && !caption)) {
            label = palette_.accent;
        }
    }
    DrawRoundedControl(item.hDC, item.rcItem, fill, stroke, text, label,
                       MulDiv(7, dpi, 96) * 1.0f, background, 1.f,
                       (caption || text == L"⋯") ? dpi / 96.f : 0.f);
    if ((item.itemState & (ODS_FOCUS | ODS_NOFOCUSRECT)) == ODS_FOCUS) {
        RECT focus = item.rcItem;
        const int inset = MulDiv(3, dpi, 96);
        InflateRect(&focus, -inset, -inset);
        DrawFocusRect(item.hDC, &focus);
    }
}

void ThemeManager::DrawTab(const DRAWITEMSTRUCT& item, const std::wstring& title, bool selected,
                           UINT dpi, bool hotClose) const {
    auto parts = CalculateTabParts(item.rcItem, dpi, selected);
    const bool hover = (item.itemState & ODS_HOTLIGHT) != 0;
    const COLORREF fill = selected ? palette_.surface : hover ? palette_.surfaceHover : palette_.chrome;
    FillBackground(item.hDC, item.rcItem, palette_.chrome);
    DrawRoundedControl(item.hDC, parts.body, fill, selected ? palette_.accent : palette_.border,
                       L"", palette_.text, MulDiv(7, dpi, 96) * 1.0f, palette_.chrome);
    SetBkMode(item.hDC, TRANSPARENT);
    SetTextColor(item.hDC, selected || hover ? palette_.text : palette_.secondaryText);
    DrawTextW(item.hDC, title.c_str(), static_cast<int>(title.size()), &parts.title,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    if (!IsRectEmpty(&parts.close)) {
        if (hotClose) {
            RECT target = parts.close;
            InflateRect(&target, -MulDiv(3, dpi, 96), -MulDiv(3, dpi, 96));
            DrawRoundedControl(item.hDC, target, palette_.danger, palette_.danger,
                               L"", palette_.text, MulDiv(5, dpi, 96) * 1.0f, fill);
        }
        SetTextColor(item.hDC, hotClose ? RGB(255, 255, 255) : palette_.secondaryText);
        DrawTextW(item.hDC, L"×", 1, &parts.close, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
}

void ThemeManager::FillBackground(HDC dc, const RECT& rect, COLORREF color) const {
    const COLORREF previous = SetDCBrushColor(dc, color);
    FillRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    SetDCBrushColor(dc, previous);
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
        palette_.window = RGB(19, 21, 29);
        palette_.chrome = RGB(26, 29, 40);
        palette_.surface = RGB(37, 41, 55);
        palette_.surfaceHover = RGB(48, 53, 70);
        palette_.surfacePressed = RGB(58, 63, 82);
        palette_.text = RGB(241, 243, 250);
        palette_.secondaryText = RGB(170, 176, 199);
        palette_.border = RGB(67, 72, 94);
        palette_.accent = RGB(164, 176, 255);
        palette_.accentHover = RGB(187, 195, 255);
        palette_.onAccent = RGB(20, 25, 52);
        palette_.danger = RGB(207, 54, 70);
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
                                      COLORREF background, float thickness, float iconScale) const {
    if (IsRectEmpty(&rect)) return;
    const wchar_t glyph = iconScale > 0 && text.size() == 1 ? text.front() : L'\0';
    const Shape shape{rect.right - rect.left, rect.bottom - rect.top, fill, stroke, background,
                      glyph ? textColor : 0, radius, thickness, iconScale, glyph};
    const bool icon = PaintShape(dc, rect, shape);
    if (!text.empty() && !icon) {
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, textColor);
        RECT copy = rect;
        DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &copy,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    }
}

bool ThemeManager::PaintShape(HDC dc, const RECT& rect, Shape shape) const {
    const auto width = shape.width;
    const auto height = shape.height;
    // The rounded ends are fixed by radius and stroke. The middle is a
    // uniform one-pixel column. Never stretch icons or the antialiased arcs.
    const int side = static_cast<int>(std::ceil(shape.radius + shape.thickness)) + 2;
    if (!shape.glyph && width > 2 * side + 1) shape.width = 2 * side + 1;
    if (shape.width > 256 || height > 256) return Rasterize(dc, rect, shape);
    // One row of reusable tiles shares a DC and bitmap. Growing the cell
    // dimensions replaces the bitmap, so no old key may survive a resize.
    const int cellWidth = std::max(tileWidth_, (shape.width + 15) / 16 * 16);
    const int cellHeight = std::max(tileHeight_, (height + 15) / 16 * 16);
    HDC source = atlas_.Reserve(cellWidth * static_cast<int>(tiles_.size()), cellHeight);
    if (!source) return Rasterize(dc, rect, shape);
    if (cellWidth != tileWidth_ || cellHeight != tileHeight_) {
        tileWidth_ = cellWidth;
        tileHeight_ = cellHeight;
        tiles_ = {};
        nextTile_ = 0;
    }
    auto tile = std::find_if(tiles_.begin(), tiles_.end(), [&](const Tile& t) { return t.key == shape; });
    if (tile == tiles_.end()) {
        tile = tiles_.begin() + nextTile_;
        nextTile_ = (nextTile_ + 1) % tiles_.size();
        const int left = static_cast<int>(tile - tiles_.begin()) * tileWidth_;
        tile->icon = Rasterize(source, {left, 0, left + shape.width, height}, shape);
        tile->key = shape;
    }
    const int origin = static_cast<int>(tile - tiles_.begin()) * tileWidth_;
    const auto copy = [&](int x, int sx, int w) {
        return BitBlt(dc, x, rect.top, w, height, source, origin + sx, 0, SRCCOPY) != FALSE;
    };
    const bool ok = shape.width == width ? copy(rect.left, 0, width) :
        copy(rect.left, 0, side) && copy(rect.right - side, side + 1, side) &&
        StretchBlt(dc, rect.left + side, rect.top, width - 2 * side, height,
                   source, origin + side, 0, 1, height, SRCCOPY);
    return ok ? tile->icon : Rasterize(dc, rect, shape);
}

bool ThemeManager::Rasterize(HDC dc, const RECT& rect, const Shape& shape) const {
    const auto fill = shape.fill, stroke = shape.stroke, background = shape.background, textColor = shape.ink;
    const auto radius = shape.radius, thickness = shape.thickness, iconScale = shape.iconScale;
    const auto glyph = shape.glyph;
    bool rendered = false;
    bool icon = false;
    if (d2dFactory_) {
        if (!dcRenderTarget_) {
            const D2D1_RENDER_TARGET_PROPERTIES properties = D2D1::RenderTargetProperties(
                D2D1_RENDER_TARGET_TYPE_DEFAULT,
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96.0f, 96.0f);
            d2dFactory_->CreateDCRenderTarget(&properties, dcRenderTarget_.GetAddressOf());
        }
        if (dcRenderTarget_ && SUCCEEDED(dcRenderTarget_->BindDC(dc, &rect))) {
            if (!fillBrush_) dcRenderTarget_->CreateSolidColorBrush(ToD2D(fill), fillBrush_.GetAddressOf());
            if (!strokeBrush_) dcRenderTarget_->CreateSolidColorBrush(ToD2D(stroke), strokeBrush_.GetAddressOf());
            if (fillBrush_ && strokeBrush_) {
                fillBrush_->SetColor(ToD2D(fill));
                strokeBrush_->SetColor(ToD2D(stroke));
                const float width = static_cast<float>(rect.right - rect.left);
                const float height = static_cast<float>(rect.bottom - rect.top);
                const float inset = thickness * .5f;
                const D2D1_RECT_F local = D2D1::RectF(inset, inset, width - inset, height - inset);
                const D2D1_ROUNDED_RECT rounded{local, radius, radius};
                dcRenderTarget_->BeginDraw();
                dcRenderTarget_->Clear(ToD2D(background));
                dcRenderTarget_->FillRoundedRectangle(rounded, fillBrush_.Get());
                dcRenderTarget_->DrawRoundedRectangle(rounded, strokeBrush_.Get(), thickness);
                if (glyph) {
                    strokeBrush_->SetColor(ToD2D(textColor));
                    icon = DrawCaptionGlyph(dcRenderTarget_.Get(), strokeBrush_.Get(), fillBrush_.Get(),
                                            glyph, width, height, iconScale);
                }
                const HRESULT drawResult = dcRenderTarget_->EndDraw();
                rendered = SUCCEEDED(drawResult);
                if (drawResult == D2DERR_RECREATE_TARGET) {
                    strokeBrush_.Reset();
                    fillBrush_.Reset();
                    dcRenderTarget_.Reset();
                }
            }
        }
    }
    if (!rendered) {
        FillBackground(dc, rect, background);
        HBRUSH fillBrush = CreateSolidBrush(fill);
        HPEN strokePen = CreatePen(PS_SOLID, std::max(1, static_cast<int>(thickness + .5f)), stroke);
        HGDIOBJ oldBrush = SelectObject(dc, fillBrush);
        HGDIOBJ oldPen = SelectObject(dc, strokePen);
        const int diameter = std::max(2, static_cast<int>(radius * 2.0f));
        RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom, diameter, diameter);
        SelectObject(dc, oldPen);
        SelectObject(dc, oldBrush);
        DeleteObject(strokePen);
        DeleteObject(fillBrush);
    }
    return rendered && icon;
}

} // namespace xiaochuang
