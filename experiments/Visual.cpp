#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <dcomp.h>
#include <wrl.h>
#include <WebView2.h>
#include <filesystem>
#include <algorithm>
#include <fstream>
#include <string>
using namespace Microsoft::WRL;

namespace {
HWND host;
ComPtr<IDCompositionDevice> device;
ComPtr<IDCompositionTarget> target;
ComPtr<IDCompositionVisual> root;
ComPtr<IDCompositionEffectGroup> fade;
ComPtr<ICoreWebView2CompositionController> visual;
ComPtr<ICoreWebView2Controller> controller;
ComPtr<ICoreWebView2> page;
std::wstring url = L"https://www.bilibili.com";
std::ofstream logFile;
bool translucent = false;
int percent = 65;
bool closing = false;
HRESULT Check(HRESULT hr) {
    if (FAILED(hr)) {
        logFile << "failure 0x" << std::hex << hr << std::endl;
        PostMessageW(host, WM_CLOSE, 0, 0);
    }
    return hr;
}
void Resize() {
    if (!controller) return;
    RECT bounds{};
    GetClientRect(host, &bounds);
    controller->put_Bounds(bounds);
    controller->NotifyParentWindowPositionChanged();
    Check(device->Commit());
}
void UpdateOpacity() {
    if (!fade) return;
    Check(fade->SetOpacity(translucent ? percent / 100.f : 1.f));
    Check(device->Commit());
}
HRESULT Ready(HRESULT hr, ICoreWebView2CompositionController* composition) {
    if (closing) return S_OK;
    if (FAILED(Check(hr)) || !composition) return E_FAIL;
    visual = composition;
    if (FAILED(Check(visual.As(&controller))) ||
        FAILED(Check(controller->get_CoreWebView2(&page))) ||
        FAILED(Check(visual->put_RootVisualTarget(root.Get())))) return E_FAIL;
    Resize();
    Check(controller->put_IsVisible(TRUE));
    logFile << "composition controller attached" << std::endl;
    return Check(page->Navigate(url.c_str()));
}
HRESULT Environment(HRESULT hr, ICoreWebView2Environment* environment) {
    if (closing) return S_OK;
    if (FAILED(Check(hr)) || !environment) return E_FAIL;
    ComPtr<ICoreWebView2Environment3> env;
    if (FAILED(Check(environment->QueryInterface(IID_PPV_ARGS(&env))))) return E_FAIL;
    LPWSTR version = nullptr;
    if (SUCCEEDED(environment->get_BrowserVersionString(&version)) && version) {
        for (auto p = version; *p; ++p) logFile << static_cast<char>(*p);
        logFile << std::endl;
        CoTaskMemFree(version);
    }
    return Check(env->CreateCoreWebView2CompositionController(host,
        Callback<ICoreWebView2CreateCoreWebView2CompositionControllerCompletedHandler>(Ready).Get()));
}
LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_HOTKEY:
        if (w == 101) translucent = !translucent;
        else if (w == 102 || w == 103) {
            percent = std::clamp(percent + (w == 102 ? 5 : -5), 5, 100);
            translucent = true;
        }
        UpdateOpacity();
        return 0;
    case WM_DPICHANGED: {
        auto r = reinterpret_cast<RECT*>(l);
        SetWindowPos(h, nullptr, r->left, r->top, r->right-r->left, r->bottom-r->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_SIZE:
        if (controller) controller->put_IsVisible(w != SIZE_MINIMIZED);
        if (w != SIZE_MINIMIZED) Resize();
        return 0;
    case WM_MOVE:
        if (controller) controller->NotifyParentWindowPositionChanged();
        return 0;
    case WM_MOUSEMOVE: case WM_MOUSELEAVE:
    case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK:
    case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_RBUTTONDBLCLK:
    case WM_MBUTTONDOWN: case WM_MBUTTONUP: case WM_MBUTTONDBLCLK:
    case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL: {
        if (!visual) break;
        POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        const bool wheel = m == WM_MOUSEWHEEL || m == WM_MOUSEHWHEEL;
        if (wheel) ScreenToClient(h, &p);
        if (m == WM_MOUSEMOVE) {
            TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE, h, 0};
            TrackMouseEvent(&t);
        }
        if (m == WM_LBUTTONDOWN || m == WM_RBUTTONDOWN || m == WM_MBUTTONDOWN ||
            m == WM_LBUTTONDBLCLK || m == WM_RBUTTONDBLCLK || m == WM_MBUTTONDBLCLK) {
            SetCapture(h);
            controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
        }
        if ((m == WM_LBUTTONUP || m == WM_RBUTTONUP || m == WM_MBUTTONUP) &&
            GetCapture() == h) ReleaseCapture();
        visual->SendMouseInput(static_cast<COREWEBVIEW2_MOUSE_EVENT_KIND>(m),
            static_cast<COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS>(LOWORD(w)),
            wheel ? static_cast<UINT>(GET_WHEEL_DELTA_WPARAM(w)) : 0, p);
        return 0;
    }
    case WM_DESTROY:
        closing = true;
        if (visual) visual->put_RootVisualTarget(nullptr);
        if (controller) controller->Close();
        page.Reset(); controller.Reset(); visual.Reset();
        fade.Reset(); root.Reset(); target.Reset(); device.Reset();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h,m,w,l);
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED))) return 1;
    wchar_t path[32768]{};
    GetModuleFileNameW(nullptr,path,32768);
    auto dir = std::filesystem::path(path).parent_path();
    logFile.open(dir / L"visual.log", std::ios::app);
    int count = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &count);
    if (args && count == 2 && std::wstring(args[1]).starts_with(L"http://127.0.0.1:"))
        url = args[1];
    LocalFree(args);
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.style = CS_DBLCLKS;
    wc.lpszClassName = L"XCVisual148";
    wc.lpfnWndProc = Proc;
    wc.hCursor = LoadCursor(nullptr,IDC_ARROW);
    RegisterClassW(&wc);
    host = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOPMOST, wc.lpszClassName,
        L"小窗 1.4.8 C 实验 | Ctrl+Alt+F8 切换透明 | F9/F10 配合同样修饰键调节",
        WS_OVERLAPPEDWINDOW | WS_VISIBLE,140,120,960,620,nullptr,nullptr,instance,nullptr);
    if (!host) return 2;
    for (int i=0; i<3; ++i)
        if (!RegisterHotKey(host,101+i,MOD_CONTROL|MOD_ALT|MOD_NOREPEAT,VK_F8+i))
            logFile << "hotkey unavailable " << i << std::endl;
    if (SUCCEEDED(Check(DCompositionCreateDevice(nullptr,IID_PPV_ARGS(&device)))) &&
        SUCCEEDED(Check(device->CreateTargetForHwnd(host,TRUE,&target))) &&
        SUCCEEDED(Check(device->CreateVisual(&root))) &&
        SUCCEEDED(Check(device->CreateEffectGroup(&fade))) &&
        SUCCEEDED(Check(root->SetEffect(fade.Get()))) &&
        SUCCEEDED(Check(target->SetRoot(root.Get())))) {
        Check(device->Commit());
        Check(CreateCoreWebView2EnvironmentWithOptions(nullptr,(dir/L"VisualData").c_str(),nullptr,
            Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(Environment).Get()));
    }
    MSG msg{};
    while(GetMessageW(&msg,nullptr,0,0)>0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    CoUninitialize();
    return 0;
}
