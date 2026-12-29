#include "SupportCodes.h"

#include "../Resource.h"

#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <vector>

#pragma comment(lib, "windowscodecs.lib")

namespace xiaochuang {
namespace {
using Microsoft::WRL::ComPtr;

struct CodeSource {
    int id;
    UINT width, height;
    WICRect viewport;
    const wchar_t* label;
};

// Coordinates in the original repository images, with a white border on
// every side. Keep the entire radial WeChat code, including its centre.
constexpr CodeSource sources[] = {
    {IDR_SUPPORT_ALIPAY, 1422, 1446, {232, 66, 957, 957}, L"支付宝"},
    {IDR_SUPPORT_WECHAT, 1522, 1522, {436, 230, 650, 650}, L"微信赞赏"}
};

bool Decode(HMODULE module, IWICImagingFactory* factory, const CodeSource& source,
            UINT side, std::vector<DWORD>& pixels) {
    const auto resource = FindResourceW(module, MAKEINTRESOURCEW(source.id), RT_RCDATA);
    if (!resource) return false;
    const auto size = SizeofResource(module, resource);
    const HGLOBAL image = LoadResource(module, resource);
    if (!image || !size) return false;
    const auto data = static_cast<BYTE*>(LockResource(image));
    if (!data) return false;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICBitmapClipper> clip;
    ComPtr<IWICBitmapScaler> scaler;
    ComPtr<IWICFormatConverter> format;
    UINT width = 0, height = 0;
    if (FAILED(factory->CreateStream(&stream)) || FAILED(stream->InitializeFromMemory(data, size)) ||
        FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame)) || FAILED(frame->GetSize(&width, &height)) ||
        width != source.width || height != source.height ||
        FAILED(factory->CreateBitmapClipper(&clip)) || FAILED(clip->Initialize(frame.Get(), &source.viewport)) ||
        FAILED(factory->CreateBitmapScaler(&scaler)) ||
        FAILED(scaler->Initialize(clip.Get(), side, side, WICBitmapInterpolationModeFant)) ||
        FAILED(factory->CreateFormatConverter(&format)) ||
        FAILED(format->Initialize(scaler.Get(), GUID_WICPixelFormat32bppBGR, WICBitmapDitherTypeNone,
                                  nullptr, 0, WICBitmapPaletteTypeCustom))) return false;
    pixels.resize(static_cast<size_t>(side) * side);
    return SUCCEEDED(format->CopyPixels(nullptr, side * 4, side * side * 4,
                                       reinterpret_cast<BYTE*>(pixels.data())));
}

bool Render(HMODULE module, const ThemeManager& theme, HDC dc, int width, int height, HFONT font) {
    const auto& palette = theme.Palette();
    theme.FillBackground(dc, {0, 0, width, height}, palette.window);
    const auto px = [width, height](int value) {
        return std::min(MulDiv(width, value, SupportCodes::Width), MulDiv(height, value, SupportCodes::Height));
    };
    const int saved = SaveDC(dc);
    if (!saved) return false;
    SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, palette.text);
    const int side = px(228);
    ComPtr<IWICImagingFactory> factory;
    bool ok = side > 0 && side <= 2048 &&
              SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                         IID_PPV_ARGS(factory.GetAddressOf())));
    if (ok) {
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = side;
        info.bmiHeader.biHeight = -side;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        const int tile = px(252), top = px(16);
        const int inset = (tile - side) / 2;
        SelectObject(dc, GetStockObject(DC_PEN));
        SelectObject(dc, GetStockObject(WHITE_BRUSH));
        SetDCPenColor(dc, palette.border);
        std::vector<DWORD> pixels;
        for (size_t i = 0; i < std::size(sources); ++i) {
            if (!Decode(module, factory.Get(), sources[i], side, pixels)) {
                ok = false;
                break;
            }
            const int left = i == 0 ? width / 2 - px(8) - tile : width / 2 + px(8);
            RoundRect(dc, left, top, left + tile, top + tile, px(20), px(20));
            ok &= SetDIBitsToDevice(dc, left + inset, top + inset, side, side, 0, 0, 0, side,
                                    pixels.data(), &info, DIB_RGB_COLORS) != 0;
            RECT label{left, top + tile + px(6), left + tile, height - px(8)};
            DrawTextW(dc, sources[i].label, -1, &label, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
    }
    if (!ok) {
        RECT bounds{0, 0, width, height};
        theme.FillBackground(dc, bounds, palette.window);
        DrawTextW(dc, L"赞赏码加载失败，请从 GitHub 主页查看。", -1, &bounds,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    RestoreDC(dc, saved);
    return ok;
}

} // namespace

bool SupportCodes::Draw(HMODULE module, const ThemeManager& theme, HDC dc, int width, int height, HFONT font) {
    if (!dc || width <= 0 || height <= 0) return false;
    // Keep the complete panel only while it is open. The shared toolbar
    // buffer otherwise retains the widest bar times the tallest dialog.
    const Key next{module, font, width, height, theme.IsDark()};
    if (!frame_ || width != key_.width || height != key_.height)
        frame_ = std::make_unique<PaintSurface>();
    HDC surface = frame_->Reserve(width, height);
    if (!surface) {
        frame_.reset();
        key_ = {};
        return Render(module, theme, dc, width, height, font);
    }
    bool ok = true;
    if (next != key_) {
        ok = Render(module, theme, surface, width, height, font);
        key_ = ok ? next : Key{};
    }
    if (!BitBlt(dc, 0, 0, width, height, surface, 0, 0, SRCCOPY))
        return Render(module, theme, dc, width, height, font);
    return ok;
}

} // namespace xiaochuang
