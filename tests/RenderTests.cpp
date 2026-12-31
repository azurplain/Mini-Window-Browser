// Off-screen only. No HWND, screen capture, desktop DC, input, browser or profile.
#include "../src/BrowserLayout.h"
#include "../src/ThemeManager.h"
#include "../src/SupportCodes.h"

#include <wincodec.h>
#include <filesystem>
#include <iostream>
#include <cmath>
#include <cstring>
#include <vector>

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")

namespace {
using namespace xiaochuang;
using Microsoft::WRL::ComPtr;

class Canvas {
public:
    Canvas(int w, int h) : width(w), height(h) {
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = w;
        info.bmiHeader.biHeight = -h;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        dc = CreateCompatibleDC(nullptr);
        bitmap = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
        if (dc && bitmap) old = SelectObject(dc, bitmap);
    }
    ~Canvas() {
        if (old) SelectObject(dc, old);
        if (bitmap) DeleteObject(bitmap);
        if (dc) DeleteDC(dc);
    }
    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;
    bool Save(const std::filesystem::path& path) const {
        GdiFlush();
        auto* dib = static_cast<DWORD*>(pixels);
        for (int i = 0; i < width * height; ++i) dib[i] |= 0xff000000;
        ComPtr<IWICImagingFactory> wic;
        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapEncoder> encoder;
        ComPtr<IWICBitmapFrameEncode> frame;
        auto format = GUID_WICPixelFormat32bppBGRA;
        return SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                         IID_PPV_ARGS(wic.GetAddressOf()))) &&
               SUCCEEDED(wic->CreateStream(&stream)) && SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
               SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) &&
               SUCCEEDED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) &&
               SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) &&
               SUCCEEDED(frame->SetSize(width, height)) && SUCCEEDED(frame->SetPixelFormat(&format)) &&
               format == GUID_WICPixelFormat32bppBGRA &&
               SUCCEEDED(frame->WritePixels(height, width * 4, width * height * 4, static_cast<BYTE*>(pixels))) &&
               SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit());
    }
    int width, height;
    HDC dc = nullptr;
    HBITMAP bitmap = nullptr;
    HGDIOBJ old = nullptr;
    void* pixels = nullptr;
};

double Luminance(COLORREF color) {
    const auto linear = [](BYTE value) {
        const double x = value / 255.;
        return x <= .04045 ? x / 12.92 : std::pow((x + .055) / 1.055, 2.4);
    };
    return .2126 * linear(GetRValue(color)) + .7152 * linear(GetGValue(color)) + .0722 * linear(GetBValue(color));
}

double Contrast(COLORREF a, COLORREF b) {
    const auto x = Luminance(a), y = Luminance(b);
    return (std::max(x, y) + .05) / (std::min(x, y) + .05);
}

bool Toolbar(ThemeManager& theme, UINT dpi, int dip, int count, int visual, const std::filesystem::path& path) {
    const auto px = [dpi](int x) { return MulDiv(x, dpi, 96); };
    const int w = px(dip), h = px(32) + px(36);
    Canvas canvas(w, h);
    if (!canvas.pixels || !canvas.old) return false;
    const auto layout = CalculateBrowserLayout(w, dpi, count);
    HFONT font = CreateFontW(-px(15), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI Variable Text");
    if (!font) return false;
    HDC dc = canvas.dc;
    const auto old = SelectObject(dc, font);
    theme.DrawBrowserFrame(dc, w, layout, dpi, visual == 1, visual == 2);
    DRAWITEMSTRUCT item{};
    item.hDC = dc;
    for (int i = 0; i < layout.slots; ++i) {
        const int left = layout.tabs.left + px(3) + i * layout.itemWidth;
        item.rcItem = {left, px(3), left + layout.itemWidth, px(3) + layout.itemHeight};
        theme.DrawTab(item, i == 0 ? L"开发文档与技术支持" : i == 1 ? L"视频 · 预览" : L"示例标签页",
                      i == 0, dpi, visual == 1 && i == 0);
    }
    const auto button = [&](const RECT& rect, const wchar_t* text, ButtonStyle style, UINT state = 0) {
        if (IsRectEmpty(&rect)) return;
        item.itemState = state;
        item.rcItem = rect;
        theme.DrawOwnerButton(item, text, style, dpi);
    };
    button(layout.list, L"⌄", ButtonStyle::Caption);
    button(layout.add, L"＋", ButtonStyle::Caption);
    button(layout.minimize, L"—", ButtonStyle::Caption);
    button(layout.maximize, visual ? L"❐" : L"□", ButtonStyle::Caption);
    button(layout.close, L"×", ButtonStyle::Close, visual == 2 ? ODS_HOTLIGHT : 0);
    button(layout.more, L"⋯", ButtonStyle::Standard);
    button(layout.go, L"前往", ButtonStyle::Primary);
    button(layout.star, visual ? L"★" : L"☆", visual ? ButtonStyle::Favorite : ButtonStyle::Standard);
    button(layout.bookmarks, L"书签", ButtonStyle::Standard, visual == 1 ? ODS_HOTLIGHT : 0);
    button(layout.presets, L"预设", ButtonStyle::Standard);
    button(layout.settings, L"设置", ButtonStyle::Standard);
    const auto& p = theme.Palette();
    RECT address = layout.address;
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, p.text);
    DrawTextW(dc, L"https://example.org/docs/guide", -1, &address,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    const bool colors = GetPixel(dc, 0, 0) == p.chrome && GetPixel(dc, 0, h-1) == (visual == 2 ? p.accent : p.border)
        && GetPixel(dc, layout.go.left + px(6), layout.go.top + px(4)) == p.accent &&
        GetPixel(dc, layout.close.left + px(7), layout.close.top + px(6)) == (visual == 2 ? p.danger : p.chrome);
    SIZE extent{};
    const bool labels = GetTextExtentPoint32W(dc, L"前往", 2, &extent) &&
        extent.cx <= layout.go.right-layout.go.left && extent.cy <= layout.go.bottom-layout.go.top;
    SelectObject(dc, old);
    DeleteObject(font);
    const bool saved = path.empty() || canvas.Save(path);
    if (!(colors && labels && saved)) std::cout << "FAIL dip=" << dip << " dpi=" << dpi << " state=" << visual
        << " colors=" << colors << " labels=" << labels << " png=" << saved << '\n';
    return colors && labels && saved;
}

bool RenderSupport(const std::filesystem::path& out, const std::filesystem::path& exe) {
    // Map resources as data only. Loading the browser's entry point or DLLs
    // would interfere with a real session and is never needed here.
    HMODULE module = LoadLibraryExW(exe.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (!module) return false;
    ThemeManager theme;
    // Inspect the actual DIB selected by the browser toolbar after a wide
    // frame. A transient dialog must never inflate that long-lived surface.
    const auto toolbarBytes = [&]() {
        Canvas strip(3840, 136);
        BITMAP bitmap{};
        if (strip.old) theme.PaintBuffered(strip.dc, 3840, 136, [&](HDC dc) {
            GetObjectW(GetCurrentObject(dc, OBJ_BITMAP), sizeof(bitmap), &bitmap);
        });
        return bitmap.bmWidthBytes * bitmap.bmHeight;
    };
    const LONG before = toolbarBytes();
    SupportCodes codes;
    bool ok = true;
    int count = 0;
    for (const UINT dpi : {96u, 108u, 120u, 144u, 168u, 192u, 240u, 288u, 384u}) {
        const auto px = [dpi](int value) { return MulDiv(value, dpi, 96); };
        const HFONT font = CreateFontW(-px(15), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI Variable Display");
        if (!font) { ok = false; break; }
        Canvas frame(px(SupportCodes::Width), px(SupportCodes::Height));
        if (!frame.old) { DeleteObject(font); ok = false; break; }
        for (bool dark : {false, true}) {
            theme.SetMode(dark ? ThemeMode::Dark : ThemeMode::Light);
            ok &= codes.Draw(module, theme, frame.dc, frame.width, frame.height, font);
            GdiFlush();
            ok &= GetPixel(frame.dc, 0, 0) == theme.Palette().window;
            // Expose only a strip in one code. A cached repaint must restore
            // exactly these pixels without touching the rest of the dialog.
            const RECT patch{px(55), px(55), px(155), px(76)};
            const auto bytes = static_cast<size_t>(frame.width) * frame.height * sizeof(DWORD);
            std::vector<BYTE> expected(bytes);
            std::memcpy(expected.data(), frame.pixels, bytes);
            const int saved = SaveDC(frame.dc);
            IntersectClipRect(frame.dc, patch.left, patch.top, patch.right, patch.bottom);
            theme.FillBackground(frame.dc, patch, RGB(2, 173, 4));
            ok &= codes.Draw(module, theme, frame.dc, frame.width, frame.height, font);
            RestoreDC(frame.dc, saved);
            GdiFlush();
            ok &= std::memcmp(frame.pixels, expected.data(), bytes) == 0;
            for (int x : {px(142), px(410)}) {
                // Every code must contain detail and retain a white quiet zone
                // on all four sides, even in dark mode.
                int ink = 0;
                for (int i = -px(100); i <= px(100); i += 3) {
                    for (int j = -px(100); j <= px(100); j += 3) {
                        const auto color = GetPixel(frame.dc, x + i, px(142) + j);
                        if (GetRValue(color) < 192 || GetGValue(color) < 192 || GetBValue(color) < 192) ++ink;
                    }
                    for (int offset : {-px(118), px(118)}) {
                        ok &= GetPixel(frame.dc, x + i, px(142) + offset) == RGB(255, 255, 255);
                        ok &= GetPixel(frame.dc, x + offset, px(142) + i) == RGB(255, 255, 255);
                    }
                }
                ok &= ink > 100;
            }
            if (!out.empty()) {
                const auto name = std::wstring(dark ? L"support-dark-" : L"support-light-") +
                                  std::to_wstring(dpi) + L".png";
                ok &= frame.Save(out / name);
            }
            ++count;
        }
        DeleteObject(font);
    }
    codes = {}; // The same cleanup as WM_NCDESTROY.
    const LONG after = toolbarBytes();
    std::cout << "toolbar_buffer_bytes before=" << before << " after=" << after << '\n';
    ok &= before > 0 && before == after;
    // Exercise the real cache lifetime, including a failed resource lookup
    // between two successful draws of exactly the same size.
    Canvas panel(SupportCodes::Width, SupportCodes::Height);
    const auto labelFont = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    if (!panel.old || !labelFont) ok = false;
    else {
        const auto draw = [&](HMODULE source) {
            return codes.Draw(source, theme, panel.dc, panel.width, panel.height, labelFont);
        };
        ok &= draw(module);
        GdiFlush();
        const auto bytes = static_cast<size_t>(panel.width) * panel.height * sizeof(DWORD);
        std::vector<BYTE> reference(bytes);
        std::memcpy(reference.data(), panel.pixels, bytes);
        ok &= !draw(GetModuleHandleW(nullptr));
        GdiFlush();
        ok &= std::memcmp(panel.pixels, reference.data(), bytes) != 0;
        ok &= draw(module);
        GdiFlush();
        ok &= std::memcmp(panel.pixels, reference.data(), bytes) == 0;
        codes = {};
        GdiFlush();
        const DWORD warm = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
        for (int cycle = 0; cycle < 12; ++cycle) {
            ok &= draw(module);
            codes = {};
        }
        GdiFlush();
        const DWORD closed = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
        std::cout << "support_gdi_before_after_12_closes=" << warm << ',' << closed << '\n';
        ok &= warm > 0 && warm == closed;
    }
    FreeLibrary(module);
    std::cout << "support resource renders=" << count << " passed=" << ok << '\n';
    return ok;
}

bool MeasureLabels() {
    Canvas surface(64, 64);
    if (!surface.old) return false;
    int cases = 0, failed = 0;
    for (UINT dpi : {72u, 90u, 96u, 120u, 144u, 168u, 192u, 240u, 288u}) {
        const auto px = [dpi](int value) { return MulDiv(value, dpi, 96); };
        const HFONT font = CreateFontW(-px(15), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI Variable Text");
        if (!font) return false;
        const auto old = SelectObject(surface.dc, font);
        const auto measure = [&](const char* id, const wchar_t* text, RECT box, bool wrap = false) {
            const int width = box.right - box.left, height = box.bottom - box.top;
            RECT r{0, 0, width, height};
            const UINT flags = DT_CALCRECT | DT_NOPREFIX | (wrap ? DT_WORDBREAK : DT_SINGLELINE);
            ++cases;
            if (!DrawTextW(surface.dc, text, -1, &r, flags) || r.right > width || r.bottom > height) {
                ++failed;
                std::cout << "FAIL label=" << id << " dpi=" << dpi << " text=" << r.right << 'x' << r.bottom
                          << " control=" << width << 'x' << height << '\n';
            }
        };
        for (const auto text : {L"常规", L"沉浸", L"快捷键", L"性能与外观", L"日志"})
            measure("jump", text, {0, 0, px(116), px(32)});
        measure("hover", L"移入不透明度", {0, 0, px(106), px(24)});
        measure("zoom", L"25–500%，默认 100%", {0, 0, px(390), px(26)});
        measure("snap", L"0–200 像素，拖动时按 Ctrl 暂停吸附", {0, 0, px(350), px(24)});
        measure("restart", L"重启小窗后生效", {0, 0, px(212), px(24)});
        measure("privacy", L"日志仅保存在本机，不记录网址、网页标题或输入内容。", {0, 0, px(642), px(26)});
        for (const auto text : {L"日志与诊断 ▾", L"未检测到视频", L"日志写入失败", L"正在记录…"})
            measure("logs", text, {0, 0, px(152), px(30)});
        measure("about", L"关于 v1.5.2", {0, 0, px(120), px(30)});
        measure("homepage", L"GitHub 主页", {0, 0, px(152), px(30)});
        measure("support", L"赞赏", {0, 0, px(108), px(30)});
        measure("alipay", L"支付宝", {0, 0, px(252), px(34)});
        measure("wechat", L"微信赞赏", {0, 0, px(252), px(34)});
        measure("performance", L"10–100 毫秒，默认 15 毫秒。间隔越短，挖孔跟随越快，开销越高。",
                               {0, 0, px(650), px(28)}, true);
        const auto bookmarks = CalculateLibraryLayout(px(500), px(370), dpi, false);
        const auto presets = CalculateLibraryLayout(px(500), px(380), dpi, true);
        measure("bookmark", L"用当前网页新建", bookmarks.actions[4]);
        measure("bookmarkNote", L"没有匹配的书签，试试其他关键词。", bookmarks.note, true);
        measure("preset", L"另存为新预设", presets.actions[1]);
        measure("preset", L"恢复默认设置", presets.actions[5]);
        measure("presetNote", L"103 个标签页  ·  3840 × 2160\r\n整体透明  ·  缩放 500%\r\n\r\n"
                              L"应用会替换当前标签页、窗口和快捷键设置。书签、主题和渲染模式保持不变。",
                              presets.note, true);
        SelectObject(surface.dc, old);
        DeleteObject(font);
    }
    std::cout << "label cases=" << cases << " failures=" << failed << '\n';
    return failed == 0;
}

// Apply only newly exposed pixels and the dirty area from LayoutMainControls.
// The reference gets a full redraw on every step, even for unchanged widths.
bool ResizeFrames(ThemeManager& theme, UINT dpi, int state, int& comparisons) {
    const auto px = [dpi](int v) { return MulDiv(v, dpi, 96); };
    const int height = px(32) + px(36);
    const int stride = px(1110);
    Canvas actual(stride, height), expected(stride, height);
    if (!actual.old || !expected.old) return false;
    BrowserLayout previous{};
    int oldWidth = 0;
    const int widths[] = {
        px(160), px(160) + 1, px(245), px(280) - 1, px(280), px(280) + 1,
        px(480) - 1, px(480), px(480) + 1, px(481), px(900), px(900), px(900) - 1,
        px(1100), px(645), px(481), px(480), px(480) - 1, px(480), px(479), px(310),
        px(280) + 1, px(280), px(280) - 1, px(179), px(161), px(160), px(160)
    };
    for (const int w : widths) {
        auto next = CalculateBrowserLayout(w, dpi, 9);
        const auto damage = BrowserFrameDamage(previous, next, oldWidth ? dpi : 0, dpi, w);
        const auto draw = [&](HDC dc) { theme.DrawBrowserFrame(dc, w, next, dpi, state == 1, state == 2); };
        // Poison newly exposed pixels; the previous frame may have been wider.
        if (w > oldWidth) theme.FillBackground(actual.dc, {oldWidth, 0, w, height}, RGB(0, 255, 0));
        const auto patch = [&](const RECT& rect) {
            if (IsRectEmpty(&rect)) return;
            const int saved = SaveDC(actual.dc);
            IntersectClipRect(actual.dc, rect.left, rect.top, rect.right, rect.bottom);
            draw(actual.dc);
            RestoreDC(actual.dc, saved);
        };
        patch(damage);
        if (oldWidth && w > oldWidth) patch({oldWidth, 0, w, height});
        draw(expected.dc);
        GdiFlush();
        ++comparisons;
        for (int y = 0; y < height; ++y) {
            const int start = y * stride;
            if (std::memcmp(static_cast<DWORD*>(actual.pixels) + start,
                            static_cast<DWORD*>(expected.pixels) + start, w * sizeof(DWORD)) != 0) {
                std::cout << "FAIL partial dpi=" << dpi << " state=" << state << " width="
                          << oldWidth << "->" << w << " row=" << y << '\n';
                return false;
            }
        }
        previous = next;
        oldWidth = w;
    }
    return true;
}

// Simulate the native control's two disjoint update rectangles. The target
// and the full reference share the production brush, atlas and text path.
bool TabSelectionFrames(ThemeManager& theme, UINT dpi, int& frames, int& cells) {
    const auto px = [dpi](int dip) { return MulDiv(dip, dpi, 96); };
    constexpr int count = 7;
    for (int dip : {56, 104, 156}) {
        const int width = px(dip), height = px(32);
        const int strip = width * count + px(8);
        Canvas actual(strip, height), full(strip, height);
        if (!actual.old || !full.old) return false;
        const auto slot = [&](int i) -> RECT {
            const int left = px(3) + i * width;
            return {left, px(2), left + width, px(29)};
        };
        const auto draw = [&](HDC dc, int selected) {
            int painted = 0;
            theme.PaintBuffered(dc, strip, height, [&](HDC surface) {
                theme.FillBackground(surface, {0, 0, strip, height}, theme.Palette().chrome);
                DRAWITEMSTRUCT item{};
                item.hDC = surface;
                for (int i = 0; i < count; ++i) {
                    item.rcItem = slot(i);
                    if (!RectVisible(dc, &item.rcItem)) continue;
                    item.itemState = i == 3 ? ODS_HOTLIGHT : 0;
                    theme.DrawTab(item, i % 2 ? L"参考网页 · 标签" : L"video / 123", i == selected, dpi, i == 3);
                    ++painted;
                }
            });
            return painted;
        };
        int selected = 0;
        if (draw(actual.dc, selected) != count) return false;
        for (int next : {1, 6, 0, 3, 5, 2, 4, 0}) {
            const TabSelectionRects dirty{slot(selected), slot(next)};
            if (!dirty.Stable({slot(selected), slot(next)})) return false;
            const HRGN a = CreateRectRgnIndirect(&dirty.previous), b = CreateRectRgnIndirect(&dirty.next);
            const bool clipped = a && b && CombineRgn(a, a, b, RGN_OR) != ERROR &&
                                 SelectClipRgn(actual.dc, a) != ERROR;
            if (a) DeleteObject(a);
            if (b) DeleteObject(b);
            if (!clipped) return false;
            const int painted = draw(actual.dc, next);
            SelectClipRgn(actual.dc, nullptr);
            if (draw(full.dc, next) != count) return false;
            GdiFlush();
            if (painted != 2 || std::memcmp(actual.pixels, full.pixels, strip * height * sizeof(DWORD))) {
                std::cout << "FAIL tab selection dpi=" << dpi << " width=" << width
                          << " old=" << selected << " next=" << next << " cells=" << painted << '\n';
                return false;
            }
            selected = next;
            cells += painted;
            ++frames;
        }
    }
    return true;
}

bool BufferedControls(ThemeManager& theme) {
    Canvas canvas(240, 54), reference(240, 54);
    if (!canvas.old || !reference.old) return false;
    const RECT all{0, 0, canvas.width, canvas.height};
    const RECT excluded{21, 9, 179, 25};
    constexpr COLORREF sentinel = RGB(2, 173, 4);
    const auto font = GetStockObject(DEFAULT_GUI_FONT);
    SelectObject(canvas.dc, font);
    SelectObject(reference.dc, font);
    const auto draw = [&](HDC dc) {
        DRAWITEMSTRUCT item{};
        item.hDC = dc;
        item.rcItem = all;
        item.itemState = ODS_HOTLIGHT;
        theme.DrawOwnerButton(item, L"设置", ButtonStyle::Primary, 144);
    };
    theme.FillBackground(canvas.dc, all, sentinel);
    const int saved = SaveDC(canvas.dc);
    ExcludeClipRect(canvas.dc, excluded.left, excluded.top, excluded.right, excluded.bottom);
    theme.PaintBuffered(canvas.dc, canvas.width, canvas.height, draw);
    RestoreDC(canvas.dc, saved);
    draw(reference.dc);
    theme.FillBackground(reference.dc, excluded, sentinel);
    GdiFlush();
    const bool ok = GetCurrentObject(canvas.dc, OBJ_FONT) == font &&
        !std::memcmp(canvas.pixels, reference.pixels, canvas.width * canvas.height * sizeof(DWORD));
    if (!ok) std::cout << "FAIL buffered control clip or font\n";
    return ok;
}

bool ReleasedSurfaces() {
    const auto count = [] {
        GdiFlush();
        return GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    };
    // The first concurrent D2D factory warms process-wide objects on both
    // the old and new paths. Measure subsequent complete create/destroy cycles.
    const auto cycle = [] {
        ThemeManager theme;
        return Toolbar(theme, 96, 900, 8, 0, {}) && Toolbar(theme, 192, 900, 9, 1, {}) &&
               Toolbar(theme, 240, 480, 7, 2, {});
    };
    const auto cold = count();
    if (!cycle()) return false;
    const auto start = count();
    bool ok = true;
    for (int i = 0; i < 12; ++i) {
        if (!cycle()) return false;
        ok &= count() <= start;
    }
    const auto end = count();
    std::cout << "gdi_objects_cold_warm_after_12_disposals=" << cold << ',' << start << ',' << end << '\n';
    return ok && start && end;
}

bool Run(const std::filesystem::path& out) {
    ThemeManager theme;
    int runs = 0, comparisons = 0, tabFrames = 0, tabCells = 0;
    bool ok = true;
    for (bool dark : {false, true}) {
        theme.SetMode(dark ? ThemeMode::Dark : ThemeMode::Light);
        const auto& p = theme.Palette();
        const double minimum = std::min({Contrast(p.text, p.surface), Contrast(p.secondaryText, p.chrome),
            Contrast(p.onAccent, p.accent), Contrast(p.onAccent, p.accentHover), Contrast(p.accent, p.surfaceHover),
            Contrast(RGB(255, 255, 255), p.danger)});
        std::cout << (dark ? "dark" : "light") << " minimum_contrast=" << minimum << '\n';
        ok &= minimum >= 4.5;
        ok &= BufferedControls(theme);
        for (UINT dpi : {96u, 108u, 120u, 144u, 168u, 192u, 216u, 240u, 288u, 384u}) {
            ok &= TabSelectionFrames(theme, dpi, tabFrames, tabCells);
            for (int state : {0, 1, 2}) ok &= ResizeFrames(theme, dpi, state, comparisons);
        }
        for (auto dpi : {96u, 120u, 144u, 168u, 192u, 240u}) {
            for (int dip : {160, 245, 320, 479, 480, 650, 900}) {
                for (int state : {0, 1, 2}) {
                    const auto name = (dark ? L"dark-" : L"light-") + std::to_wstring(dip) + L"-" +
                        std::to_wstring(dpi) + L"-" + std::to_wstring(state) + L".png";
                    const bool sample = (dpi == 96 || dpi == 144 || dpi == 192) &&
                        (dip == 160 || dip == 320 || dip == 480 || dip == 900);
                    const auto path = !out.empty() && sample ? out / name : std::filesystem::path{};
                    ok &= Toolbar(theme, dpi, dip, state == 2 ? 2 : 9, state, path);
                    ++runs;
                }
            }
        }
    }
    std::cout << "memory surfaces=" << runs << " passed=" << ok << std::endl;
    std::cout << "partial_vs_full_frames=" << comparisons << " passed=" << ok << std::endl;
    std::cout << "tab_selection_frames=" << tabFrames << " cells=" << tabCells
              << " reference_cells=" << tabFrames * 7 << " passed=" << ok << std::endl;
    ok &= MeasureLabels();
    ok &= ReleasedSurfaces();
    // After both palettes and all fonts have been drawn, repeat the same
    // workload to catch unbounded GDI brush, pen, bitmap or DC growth.
    const auto drawBatch = [&] {
        for (int i = 0; i < 60; ++i) {
            theme.SetMode(i % 2 ? ThemeMode::Light : ThemeMode::Dark);
            ok &= Toolbar(theme, 144, 480, 7, i % 3, {});
        }
        GdiFlush();
        return GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    };
    const DWORD warm = drawBatch(), middle = drawBatch(), end = drawBatch();
    std::cout << "gdi_objects_per_60_redraws=" << warm << ',' << middle << ',' << end << '\n';
    return ok && warm && middle && end && end <= warm + 2 && middle <= warm + 2;
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    const HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(result)) return 2;
    const auto out = argc >= 2 ? std::filesystem::absolute(argv[1]) : std::filesystem::path{};
    bool ok = Run(out);
    if (argc >= 3) ok &= RenderSupport(out, std::filesystem::absolute(argv[2]));
    CoUninitialize();
    return ok ? 0 : 1;
}
