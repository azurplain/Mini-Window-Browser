#define NOMINMAX
#define WIN32_LEAN_AND_MEAN

#include "Application.h"

#include "CoreLogic.h"
#include "Diagnostics.h"
#include "MediaBridge.h"
#include "../Resource.h"

#include <WebView2EnvironmentOptions.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <uxtheme.h>
#include <windowsx.h>
#include <wrl.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <memory>
#include <sstream>
#include <vector>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "uxtheme.lib")

using Microsoft::WRL::Callback;
using Microsoft::WRL::Make;

namespace xiaochuang {
namespace {

#ifdef XIAOCHUANG_SMOKE_TEST
constexpr wchar_t kMainWindowClass[] = L"XiaoChuangMainWindowV14Smoke";
constexpr wchar_t kSettingsWindowClass[] = L"XiaoChuangSettingsV14Smoke";
constexpr wchar_t kBookmarkWindowClass[] = L"XiaoChuangBookmarksV14Smoke";
constexpr wchar_t kPresetWindowClass[] = L"XiaoChuangPresetsV14Smoke";
constexpr wchar_t kSingleInstanceName[] = L"MiniWindowBrowser-v1.4-SmokeTest-SingleInstance";
#else
#if defined(XC_VISUAL)
constexpr wchar_t kMainWindowClass[] = L"XiaoChuangMainWindowV152Test4LocalC";
constexpr wchar_t kSingleInstanceName[] = L"MiniWindowBrowser-v1.5.2-test.4-LocalC-SingleInstance";
#elif defined(XC_WINDOW_TO_VISUAL) && !defined(XC_LOCAL_HOST_TEST)
constexpr wchar_t kMainWindowClass[] = L"XiaoChuangMainWindowV152Test4";
constexpr wchar_t kSingleInstanceName[] = L"MiniWindowBrowser-v1.5.2-test.4-SingleInstance";
#elif defined(XC_WINDOW_TO_VISUAL)
constexpr wchar_t kMainWindowClass[] = L"XiaoChuangMainWindowV152Test4LocalB";
constexpr wchar_t kSingleInstanceName[] = L"MiniWindowBrowser-v1.5.2-test.4-LocalB-SingleInstance";
#else
constexpr wchar_t kMainWindowClass[] = L"XiaoChuangMainWindowV152Test4Local";
constexpr wchar_t kSingleInstanceName[] = L"MiniWindowBrowser-v1.5.2-test.4-Local-SingleInstance";
#endif
constexpr wchar_t kSettingsWindowClass[] = L"XiaoChuangSettingsV14";
constexpr wchar_t kBookmarkWindowClass[] = L"XiaoChuangBookmarksV14";
constexpr wchar_t kPresetWindowClass[] = L"XiaoChuangPresetsV14";
#endif
constexpr wchar_t kSupportWindowClass[] = L"XiaoChuangSupportV15";
constexpr wchar_t kSettingsSurfaceClass[] = L"XiaoChuangSettingsSurfaceV15";
constexpr UINT kCloseCurrentTabCommand = 51001;
constexpr UINT kCloseOtherTabsCommand = 51002;
constexpr UINT kCloseAllTabsCommand = 51003;
constexpr UINT kRepairWebViewCommand = 51004;
constexpr UINT kSwitchTabBase = 53000;
constexpr UINT kBrowserCommandMessage = WM_APP + 81;
constexpr UINT kReopenTabsCommand = 51005;

constexpr wchar_t kLogMenuLabel[] = L"日志与诊断 ▾";
constexpr UINT_PTR kButtonHoverId = 3;

LRESULT CALLBACK ButtonHoverProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
                                  UINT_PTR id, DWORD_PTR hot) {
    if (message == WM_ERASEBKGND) return 1; // Owner drawing fills the entire client.
    if (message == WM_MOUSEMOVE && !hot) {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window, 0};
        if (TrackMouseEvent(&track)) {
            SetWindowSubclass(window, ButtonHoverProc, id, 1);
            InvalidateRect(window, nullptr, FALSE);
        }
    } else if (hot && (message == WM_MOUSELEAVE || message == WM_CANCELMODE ||
                       (message == WM_SHOWWINDOW && !wParam) || (message == WM_ENABLE && !wParam))) {
        SetWindowSubclass(window, ButtonHoverProc, id, 0);
        InvalidateRect(window, nullptr, FALSE);
    } else if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(window, ButtonHoverProc, id);
    }
    return DefSubclassProc(window, message, wParam, lParam);
}

void SetChildVisible(HWND child, bool visible) {
    if (child && ((GetWindowLongPtrW(child, GWL_STYLE) & WS_VISIBLE) != 0) != visible)
        ShowWindow(child, visible ? SW_SHOWNA : SW_HIDE);
}

std::wstring MenuTitle(const std::wstring& text) {
    std::wstring result;
    for (wchar_t ch : text) {
        if (result.size() >= 64 && !IS_LOW_SURROGATE(ch)) {
            result += L"…";
            break;
        }
        if (ch == L'&') result += L'&';
        result += ch < L' ' ? L' ' : ch;
    }
    return result;
}

// Geometry metadata only: physical coordinates and sizes, never page content.
std::string RectLog(const RECT& rect) {
    return "(" + std::to_string(rect.left) + "," + std::to_string(rect.top) +
        "," + std::to_string(rect.right - rect.left) +
        "," + std::to_string(rect.bottom - rect.top) + ")";
}

bool SameRect(const RECT& a, const RECT& b) {
    return a.left == b.left && a.top == b.top &&
        a.right == b.right && a.bottom == b.bottom;
}

const char* ModeLog(WindowMode mode) {
    switch (mode) {
    case WindowMode::Normal: return "normal";
    case WindowMode::Maximized: return "maximized";
    case WindowMode::ImmersionHole: return "immersion_hole";
    case WindowMode::ImmersionAutoHide: return "immersion_autohide";
    case WindowMode::Hidden: return "hidden";
    }
    return "unknown";
}

std::wstring WindowText(HWND window) {
    const int length = GetWindowTextLengthW(window);
    std::vector<wchar_t> buffer(static_cast<size_t>(std::max(length, 0)) + 1U, L'\0');
    GetWindowTextW(window, buffer.data(), static_cast<int>(buffer.size()));
    return buffer.data();
}

void SetCheck(HWND control, bool checked) {
    SendMessageW(control, BM_SETCHECK, checked ? BST_CHECKED : BST_UNCHECKED, 0);
}

bool IsChecked(HWND control) {
    return SendMessageW(control, BM_GETCHECK, 0, 0) == BST_CHECKED;
}

void SelectComboValue(HWND combo, int index) {
    SendMessageW(combo, CB_SETCURSEL, static_cast<WPARAM>(index), 0);
}

int ComboValue(HWND combo, int fallback = 0) {
    const LRESULT result = SendMessageW(combo, CB_GETCURSEL, 0, 0);
    return result == CB_ERR ? fallback : static_cast<int>(result);
}

int ParseInteger(HWND edit, int fallback) {
    return ParseSettingNumber(WindowText(edit), fallback);
}

void SetTextIfChanged(HWND control, const std::wstring& value) {
    if (control && WindowText(control) != value) SetWindowTextW(control, value.c_str());
}

int SelectedLibraryIndex(HWND list, size_t size) {
    const LRESULT row = SendMessageW(list, LB_GETCURSEL, 0, 0);
    if (row == LB_ERR) return -1;
    const LRESULT index = SendMessageW(list, LB_GETITEMDATA, row, 0);
    return index >= 0 && static_cast<size_t>(index) < size ? static_cast<int>(index) : -1;
}

// Filtered row numbers are never used as indexes in the original collection.
template<class T, class Include, class Label>
int FillLibrary(HWND list, const std::vector<T>& source, int selected, Include include, Label label) {
    const auto priorTop = SendMessageW(list, LB_GETTOPINDEX, 0, 0);
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    SendMessageW(list, LB_RESETCONTENT, 0, 0);
    int match = -1;
    for (size_t i = 0; i < source.size(); ++i) {
        if (!include(source[i])) continue;
        const auto& text = label(source[i]);
        const LRESULT row = SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text.c_str()));
        if (row < 0) break;
        SendMessageW(list, LB_SETITEMDATA, row, static_cast<LPARAM>(i));
        if (selected == static_cast<int>(i)) match = static_cast<int>(row);
    }
    if (match >= 0) {
        SendMessageW(list, LB_SETTOPINDEX, priorTop, 0);
        SendMessageW(list, LB_SETCURSEL, match, 0);
    }
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, nullptr, TRUE);
    return match < 0 ? -1 : selected;
}

HWND CreateLibraryEdit(HWND parent, int id, const wchar_t* cue, bool multiline = false) {
    const DWORD style = multiline ? ES_MULTILINE | ES_AUTOVSCROLL | WS_VSCROLL : ES_AUTOHSCROLL;
    HWND edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | style,
        0, 0, 0, 0, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        GetModuleHandleW(nullptr), nullptr);
    const int margin = MulDiv(5, GetDpiForWindow(parent), 96);
    SendMessageW(edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(margin, margin));
    if (cue && !multiline) SendMessageW(edit, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(cue));
    return edit;
}

bool IsMouseVirtualKey(UINT virtualKey) {
    return virtualKey == VK_MBUTTON || virtualKey == VK_XBUTTON1 || virtualKey == VK_XBUTTON2;
}

std::wstring FormatTabTitle(const std::wstring& title) {
    return title.empty() ? L"正在加载…" : title;
}

bool IsPlaceholderTabTitle(const std::wstring& title) {
    return title.empty() || title == L"主页" || title == L"新标签页" || title == L"正在加载…";
}

BOOL CALLBACK ApplyControlTheme(HWND control, LPARAM useDarkValue) {
    // Restrict theme messages to our own controls, leaving the browser
    // subtree to WebView2. SetWindowTheme already sends WM_THEMECHANGED.
    if (GetWindowThreadProcessId(control, nullptr) != GetCurrentThreadId()) return TRUE;
    wchar_t type[48]{};
    if (!GetClassNameW(control, type, static_cast<int>(std::size(type)))) return TRUE;
    if (!_wcsicmp(type, kSettingsSurfaceClass)) {
        // WS_CLIPCHILDREN excludes the sheet and viewport from the owner's
        // invalid area. Their backgrounds must also follow a palette switch.
        InvalidateRect(control, nullptr, FALSE);
        return TRUE;
    }
    const auto supported = {L"Button", L"Edit", L"Static", L"ListBox", L"ComboBox", WC_TABCONTROLW, TRACKBAR_CLASSW};
    if (std::none_of(supported.begin(), supported.end(),
                     [&](const wchar_t* name) { return !_wcsicmp(type, name); })) return TRUE;
    const bool useDark = useDarkValue != 0;
    SetWindowTheme(control, useDark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
    InvalidateRect(control, nullptr, FALSE);
    return TRUE;
}

void ApplyThemeToWindowTree(HWND window, bool useDark) {
    if (!window || !IsWindow(window)) return;
    SetWindowTheme(window, useDark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
    EnumChildWindows(window, ApplyControlTheme, useDark ? 1 : 0);
    RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME);
}

} // namespace

int Application::Run(HINSTANCE instance, int showCommand) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const HRESULT comResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(comResult) && comResult != RPC_E_CHANGED_MODE) {
        ShowError(L"启动失败", L"无法初始化 COM。", comResult);
        return 1;
    }
    if (!Initialize(instance, showCommand)) {
        if (SUCCEEDED(comResult)) CoUninitialize();
        return 1;
    }

    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        if (settingsWheel_.active && (message.message == WM_LBUTTONDOWN ||
            message.message == WM_KEYDOWN || message.message == WM_SYSKEYDOWN))
            StopSettingsScroll();
        // A closed combo or the opacity slider must not silently change
        // its value while scrolling through settings. Keep open lists native.
        if (message.message == WM_MOUSEWHEEL && settingsWindow_ && !settingsDropDown_ &&
            !GetCapture() && IsChild(settingsWindow_, message.hwnd) && IsWindowVisible(settingsWindow_)) {
            ScrollSettingsWheel(GET_WHEEL_DELTA_WPARAM(message.wParam));
            continue;
        }
        if (captureAction_ && settingsWindow_ &&
            (message.message == WM_KEYDOWN || message.message == WM_SYSKEYDOWN) &&
            (message.hwnd == settingsWindow_ || IsChild(settingsWindow_, message.hwnd))) {
            if (HandleHotkeyCaptureKey(static_cast<UINT>(message.wParam))) continue;
        }
        if (message.message == WM_KEYDOWN && (message.hwnd == mainWindow_ || IsChild(mainWindow_, message.hwnd))) {
            const auto command = BrowserShortcut(static_cast<UINT>(message.wParam));
            if (command != BrowserCommand::None) {
                if (!(message.lParam & (1LL << 30))) RunBrowserCommand(command);
                continue;
            }
        }
        const auto dispatchDialog = [&message](HWND dialog) {
            return dialog && IsWindowVisible(dialog) &&
                (message.hwnd == dialog || IsChild(dialog, message.hwnd)) &&
                IsDialogMessageW(dialog, &message);
        };
        if (dispatchDialog(settingsWindow_)) {
            if (message.message == WM_KEYDOWN && message.wParam == VK_TAB) RevealSetting(GetFocus());
            continue;
        }
        if (dispatchDialog(bookmarkWindow_) || dispatchDialog(presetWindow_)) continue;
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    Shutdown();
    if (SUCCEEDED(comResult)) CoUninitialize();
    return static_cast<int>(message.wParam);
}

bool Application::Initialize(HINSTANCE instance, int showCommand) {
    instance_ = instance;
    inputGuard_.ObserveForeground(GetForegroundWindow());
    singleInstanceMutex_ = CreateMutexW(nullptr, TRUE, kSingleInstanceName);
    if (!singleInstanceMutex_) return false;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND existing = FindWindowW(kMainWindowClass, nullptr)) {
            PostMessageW(existing, kShowExistingInstance, 0, 0);
        }
        return false;
    }

    taskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");
    configError_ = !config_.Load(state_);
    if (!configError_ && !sessionWriter_.Open(state_)) logs_.Write("config.selection.sync_fallback");
    if (configError_) logs_.Write("config.load.failed", "writes_disabled=1");
    else if (!sessionWriter_.HasWindowRecord()) logs_.Write("config.window.recovery_unavailable");
    logs_.SetRetention(state_.settings.autoCleanLogs, state_.settings.logRetentionDays);
#if defined(XC_VISUAL)
    constexpr LPCWSTR hosting = nullptr;
#elif defined(XC_WINDOW_TO_VISUAL)
    constexpr auto hosting = L"COREWEBVIEW2_HOSTING_MODE_WINDOW_TO_VISUAL";
#else
    constexpr LPCWSTR hosting = nullptr;
#endif
    hostConfigured_ = SetEnvironmentVariableW(L"COREWEBVIEW2_FORCED_HOSTING_MODE", hosting)
        || (!hosting && GetLastError() == ERROR_ENVVAR_NOT_FOUND);
    logs_.Write("webview.host", std::string("request=") + kHostRequest +
        " configured=" + (hostConfigured_ ? "1" : "0") + " actual=unknown");
    logs_.Write("application.start",
        "tabs=" + std::to_string(state_.tabs.size()) +
        " auto_cleanup=" + std::to_string(state_.settings.autoCleanLogs ? 1 : 0) +
        " retention_days=" + std::to_string(state_.settings.logRetentionDays) +
        " check_seconds=" + std::to_string(state_.settings.blankPageCheckSeconds));
    bookmarkIndex_.Rebuild(state_.bookmarks);
    for (const TabData& tab : state_.tabs) {
        if (!tab.url.empty() && !IsPlaceholderTabTitle(tab.title)) {
            knownPageTitles_[NormalizeComparableUrl(tab.url)] = tab.title;
        }
    }
    theme_.SetMode(state_.settings.themeMode);
    dpi_ = GetDpiForSystem();
    UpdateDpi(dpi_);

    INITCOMMONCONTROLSEX controls{sizeof(controls),
        ICC_TAB_CLASSES | ICC_BAR_CLASSES | ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&controls);
    RegisterWindowClasses();

    largeIcon_ = static_cast<HICON>(LoadImageW(instance_, MAKEINTRESOURCEW(IDI_MY), IMAGE_ICON,
                                                48, 48, LR_DEFAULTCOLOR));
    smallIcon_ = static_cast<HICON>(LoadImageW(instance_, MAKEINTRESOURCEW(IDI_SMALL), IMAGE_ICON,
                                                24, 24, LR_DEFAULTCOLOR));
    const RECT initial = state_.session.normalRect;
    logs_.Write("window.restore.requested",
        "saved=" + RectLog(initial) +
        " maximized=" + std::to_string(state_.session.maximized ? 1 : 0));
    mainWindow_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_APPWINDOW, kMainWindowClass,
        L"小窗浏览器", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        initial.left, initial.top, initial.right - initial.left, initial.bottom - initial.top,
        nullptr, nullptr, instance_, this);
    if (!mainWindow_) {
        ShowError(L"启动失败", L"无法创建主窗口。", HRESULT_FROM_WIN32(GetLastError()));
        return false;
    }
    if (largeIcon_) SendMessageW(mainWindow_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(largeIcon_));
    if (smallIcon_) SendMessageW(mainWindow_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(smallIcon_));

    RefreshWindowCaption();
    windowModes_.Initialize(mainWindow_, &state_.settings, state_.session.normalRect,
        state_.session.maximized, chromeHeight_, Scale(kResizeBorderDip),
        [this](bool visible) { ShowChrome(visible); },
        [this]() { LayoutMainControls(); });
    SetTextIfChanged(maximizeButton_, windowModes_.IsSeamlessMaximized() ? L"❐" : L"□");
    LogWindowState("window.restore.applied", "requested=" + RectLog(initial));
    hotkeysStarted_ = hotkeys_.Start(mainWindow_, &state_.hotkeys,
        [this](HotkeyAction action, HotkeyGesture gesture) { ExecuteMediaAction(action, gesture); });
    // Register defaults before the window is shown. InputGuard used to sample the
    // launcher/editor focus here and immediately unregister every hotkey.
    RefreshHotkeys();
    RefreshTrayMode();
    ApplyThemeToAllWindows();
    InitializeWebView();

    ShowWindow(mainWindow_, showCommand == SW_HIDE ? SW_SHOWNORMAL : showCommand);
    UpdateWindow(mainWindow_);
    inputGuardStarted_ = inputGuard_.Start(mainWindow_, [this](bool) { RefreshHotkeys(); });
    inputGuard_.SetNativeEdit(addressEdit_);
    inputGuard_.SetEnabled(state_.settings.disableHotkeysOnTyping);
    SetTimer(mainWindow_, kInputFallbackTimerId, 1000, nullptr);
    lastHeartbeatTick_ = GetTickCount64();
    inputGuard_.Refresh();
    RefreshHotkeys();
    windowModes_.ReassertTopmost();
    return true;
}

void Application::Shutdown() {
    if (shuttingDown_) return;
    logs_.Write("application.shutdown", "tabs=" + std::to_string(state_.tabs.size()));
    shuttingDown_ = true;
    sessionWriter_.Drain();
    hotkeys_.Stop();
    inputGuard_.Stop();
    windowModes_.Shutdown();
    RemoveTrayIcon();
    CloseWebView();
    for (const auto& [dpi, fonts] : fonts_)
        for (HFONT font : fonts) if (font) DeleteObject(font);
    fonts_.clear();
    uiFont_ = titleFont_ = nullptr;
    if (largeIcon_) { DestroyIcon(largeIcon_); largeIcon_ = nullptr; }
    if (smallIcon_) { DestroyIcon(smallIcon_); smallIcon_ = nullptr; }
    if (singleInstanceMutex_) { CloseHandle(singleInstanceMutex_); singleInstanceMutex_ = nullptr; }
}

void Application::RegisterWindowClasses() {
    WNDCLASSEXW mainClass{sizeof(mainClass)};
    // Preserve valid client pixels during live resizing. Width-dependent
    // decorations invalidate their own changed areas in LayoutMainControls.
    mainClass.style = CS_DBLCLKS;
    mainClass.lpfnWndProc = MainWindowProc;
    mainClass.hInstance = instance_;
    mainClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    mainClass.hIcon = LoadIconW(instance_, MAKEINTRESOURCEW(IDI_MY));
    mainClass.hIconSm = LoadIconW(instance_, MAKEINTRESOURCEW(IDI_SMALL));
    mainClass.lpszClassName = kMainWindowClass;
    RegisterClassExW(&mainClass);

    WNDCLASSEXW popupClass{sizeof(popupClass)};
    popupClass.style = 0;
    popupClass.hInstance = instance_;
    popupClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    popupClass.hIcon = mainClass.hIcon;
    popupClass.hIconSm = mainClass.hIconSm;
    popupClass.lpszClassName = kSettingsWindowClass;
    popupClass.lpfnWndProc = SettingsWindowProc;
    RegisterClassExW(&popupClass);
    popupClass.lpszClassName = kSupportWindowClass;
    popupClass.lpfnWndProc = SupportWindowProc;
    RegisterClassExW(&popupClass);
    popupClass.lpszClassName = kSettingsSurfaceClass;
    popupClass.lpfnWndProc = SettingsSurfaceProc;
    RegisterClassExW(&popupClass);
    popupClass.lpszClassName = kBookmarkWindowClass;
    popupClass.lpfnWndProc = BookmarkWindowProc;
    RegisterClassExW(&popupClass);
    popupClass.lpszClassName = kPresetWindowClass;
    popupClass.lpfnWndProc = PresetWindowProc;
    RegisterClassExW(&popupClass);
}

void Application::CreateMainControls() {
    addressEdit_ = CreateWindowExW(0, L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
        0, 0, 0, 0, mainWindow_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(Address)), instance_, nullptr);
    oldAddressProc_ = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(
        addressEdit_, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(AddressProc)));
    SetWindowLongPtrW(addressEdit_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));

    tabControl_ = CreateWindowExW(0, WC_TABCONTROLW, L"",
        WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | TCS_FIXEDWIDTH | TCS_OWNERDRAWFIXED | TCS_FOCUSNEVER,
        0, 0, 0, 0, mainWindow_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(Tabs)), instance_, nullptr);
    SetWindowSubclass(tabControl_, TabSubclassProc, 1, reinterpret_cast<DWORD_PTR>(this));
    SendMessageW(tabControl_, TCM_SETMINTABWIDTH, 0, 1);
    moreButton_ = CreateThemedButton(mainWindow_, L"⋯", More);
    tabListButton_ = CreateThemedButton(mainWindow_, L"⌄", TabList);
    SendMessageW(addressEdit_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"搜索或输入网址"));
    goButton_ = CreateThemedButton(mainWindow_, L"前往", Go);
    addTabButton_ = CreateThemedButton(mainWindow_, L"＋", AddTab);
    minimizeButton_ = CreateThemedButton(mainWindow_, L"—", Minimize);
    maximizeButton_ = CreateThemedButton(mainWindow_, L"□", Maximize);
    closeButton_ = CreateThemedButton(mainWindow_, L"×", Close);
    starButton_ = CreateThemedButton(mainWindow_, L"☆", Star);
    bookmarkButton_ = CreateThemedButton(mainWindow_, L"书签", Bookmarks);
    presetButton_ = CreateThemedButton(mainWindow_, L"预设", Presets);
    settingsButton_ = CreateThemedButton(mainWindow_, L"设置", Settings);

    const HWND controls[] = {addressEdit_, tabControl_, goButton_, addTabButton_, minimizeButton_,
        maximizeButton_, closeButton_, starButton_, bookmarkButton_, presetButton_, settingsButton_, moreButton_, tabListButton_};
    for (HWND control : controls) SetControlFont(control);
    // These controls sit against the top-right frame edge; let the resize band win
    // over them so the corner and the top of the right border stay draggable.
    const HWND frameAdjacent[] = {tabListButton_, addTabButton_, minimizeButton_, maximizeButton_, closeButton_};
    for (HWND control : frameAdjacent) {
        SetWindowSubclass(control, BorderBandSubclassProc, 2, reinterpret_cast<DWORD_PTR>(this));
    }
    RefreshToolbarHints();
    RebuildTabControl();
    SyncAddress(true);
    UpdateBookmarkStar();
    RefreshWindowCaption();
}

void Application::RefreshToolbarHints() {
    if (!hints_) {
        hints_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE, TOOLTIPS_CLASSW, nullptr,
            WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, CW_USEDEFAULT, CW_USEDEFAULT,
            CW_USEDEFAULT, CW_USEDEFAULT, mainWindow_, nullptr, instance_, nullptr);
    }
    if (!hints_) return;
    const auto hint = [&](HWND control, const wchar_t* text) {
        if (!control) return;
        TOOLINFOW tool{sizeof(tool)};
        tool.hwnd = mainWindow_;
        tool.uId = reinterpret_cast<UINT_PTR>(control);
        tool.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
        tool.lpszText = const_cast<wchar_t*>(text);
        SendMessageW(hints_, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
    };
    SendMessageW(hints_, TTM_SETMAXTIPWIDTH, 0, Scale(370));
    hint(tabControl_, LPSTR_TEXTCALLBACKW);
    hint(moreButton_, L"标签页、书签、预设和设置");
    hint(tabListButton_, L"查看全部标签页");
    hint(addTabButton_, L"新建标签页（Ctrl+T）");
    hint(minimizeButton_, L"最小化");
    hint(maximizeButton_, L"最大化 / 还原");
    hint(closeButton_, L"关闭小窗");
    hint(starButton_, L"添加或移除当前书签");
    hint(goButton_, L"打开网址或搜索（Enter）");
}

void Application::LayoutMainControls() {
    if (!mainWindow_ || !tabControl_) return;
    RECT client{};
    if (!GetClientRect(mainWindow_, &client) || IsRectEmpty(&client)) return;
    const int count = static_cast<int>(state_.tabs.size());
    if (!windowModes_.IsImmersive() &&
        (client.right != toolbarWidth_ || dpi_ != toolbarDpi_ || (tabItemsDirty_ && layout_.slots) || count != toolbarCount_)) {
        const BrowserLayout next = CalculateBrowserLayout(client.right, dpi_, count);
        const BrowserLayout old = layout_;
        const auto oldDpi = toolbarDpi_;
        layout_ = next;

        const Placement controls[] = {
            {tabControl_, old.tabs, next.tabs},
            {tabListButton_, old.list, next.list, true},
            {addTabButton_, old.add, next.add}, {minimizeButton_, old.minimize, next.minimize},
            {maximizeButton_, old.maximize, next.maximize}, {closeButton_, old.close, next.close},
            {addressEdit_, old.address, next.address}, {goButton_, old.go, next.go},
            {moreButton_, old.more, next.more, true},
            {starButton_, old.star, next.star, true},
            {bookmarkButton_, old.bookmarks, next.bookmarks, true},
            {presetButton_, old.presets, next.presets, true},
            {settingsButton_, old.settings, next.settings, true}
        };
        if (PositionChildren(controls, !oldDpi)) {
            toolbarWidth_ = client.right;
            toolbarDpi_ = dpi_;
            toolbarCount_ = count;
        } else {
            toolbarDpi_ = 0; // Retry all placements on the next layout.
        }
        const bool resizeTabs = old.itemWidth != next.itemWidth || old.itemHeight != next.itemHeight;
        if (next.slots && (resizeTabs || oldDpi != dpi_)) {
            SendMessageW(tabControl_, TCM_SETITEMSIZE, 0, MAKELPARAM(next.itemWidth, next.itemHeight));
            // Resizing the HWND exposes only its edge. A different fixed item
            // width can shift *all* titles and close marks within the strip.
            if (!tabItemsDirty_ && old.slots == next.slots) InvalidateRect(tabControl_, nullptr, FALSE);
        }
        if (tabItemsDirty_ || next.slots != old.slots) SyncTabStrip();
        const RECT damage = BrowserFrameDamage(old, next, oldDpi, dpi_, client.right);
        if (!IsRectEmpty(&damage)) InvalidateRect(mainWindow_, &damage, FALSE);
    }
    ResizeWebView(&client);
}

void Application::ShowChrome(bool visible) {
    for (HWND child : {addressEdit_, tabControl_, goButton_, addTabButton_, minimizeButton_,
                       maximizeButton_, closeButton_}) SetChildVisible(child, visible);
    // On reveal LayoutMainControls chooses the correct compact or full actions.
    if (!visible) {
        toolbarDpi_ = 0;
        for (HWND button : {starButton_, bookmarkButton_, presetButton_, settingsButton_, moreButton_, tabListButton_})
            SetChildVisible(button, false);
        if (hints_) SendMessageW(hints_, TTM_POP, 0, 0);
    }
}

void Application::ApplyThemeToAllWindows() {
    const HWND windows[] = {mainWindow_, settingsWindow_, supportWindow_, bookmarkWindow_, presetWindow_};
    for (HWND window : windows) {
        if (!window || !IsWindow(window)) continue;
        theme_.ApplyWindowTheme(window);
        ApplyThemeToWindowTree(window, theme_.IsDark());
    }
    windowModes_.RefreshFrameAppearance();
}

int Application::Scale(int value) const {
    return MulDiv(value, static_cast<int>(dpi_), 96);
}

void Application::UpdateDpi(UINT dpi) {
    dpi_ = dpi ? dpi : 96;
    tabRowHeight_ = Scale(32);
    navigationRowHeight_ = Scale(36);
    chromeHeight_ = tabRowHeight_ + navigationRowHeight_;
    // Other owned windows may still be using the old monitor's fonts.
    uiFont_ = FontForDpi(dpi_);
    titleFont_ = FontForDpi(dpi_, true);
}

HFONT Application::FontForDpi(UINT dpi, bool heading) const {
    if (!dpi) dpi = 96;
    const int height = MulDiv(15, dpi, 96);
    auto& font = fonts_[height][heading ? 1 : 0];
    if (!font) font = CreateFontW(-height, 0, 0, 0, heading ? FW_SEMIBOLD : FW_NORMAL,
        FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, heading ? L"Segoe UI Variable Display" : L"Segoe UI Variable Text");
    return font;
}

LRESULT CALLBACK Application::MainWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    Application* application = reinterpret_cast<Application*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        application = static_cast<Application*>(create->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(application));
        if (application) application->mainWindow_ = window;
    }
    return application ? application->HandleMainMessage(window, message, wParam, lParam)
                       : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT Application::HandleMainMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (taskbarCreated_ && message == taskbarCreated_ && state_.settings.useSystemTray) {
        trayIconAdded_ = false;
        trayRetries_ = 0;
        RefreshTrayMode();
        return 0;
    }
#ifdef XC_VISUAL
    if (!windowModes_.IsImmersive() && !windowModes_.IsHidden() &&
        visualHost_.Input(webViewController_.get(), message, wParam, lParam))
        return message == WM_SETCURSOR || (message >= WM_XBUTTONDOWN && message <= WM_XBUTTONDBLCLK)
            ? TRUE : 0;
#endif
    switch (message) {
    case WM_NCCALCSIZE:
        if (wParam) return 0;
        break;
    case WM_CREATE:
        UpdateDpi(GetDpiForWindow(window));
        CreateMainControls();
        return 0;
    case WM_NCHITTEST:
        return HitTest(lParam);
    case WM_LBUTTONDOWN:
        if (IsWindowVisible(addressEdit_) &&
            PtInRect(&layout_.addressFrame, POINT{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)})) {
            FocusAddress();
            return 0;
        }
        break;
    case WM_NCPAINT:
        if (windowModes_.IsSeamlessMaximized()) return 0;
        break;
    case WM_NCACTIVATE:
        if (windowModes_.IsSeamlessMaximized()) return TRUE;
        break;
    case WM_NCLBUTTONDOWN:
        if (wParam == HTCAPTION && windowModes_.IsSeamlessMaximized() &&
            state_.settings.maximizedTopDragEnabled) {
            const POINT cursor{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            if (windowModes_.RestoreMaximizedForDrag(cursor)) {
                SetWindowTextW(maximizeButton_, L"□");
                LogWindowState("window.mode.changed", "reason=restore_maximized_for_drag");
                return DefWindowProcW(window, message, wParam, lParam);
            }
        }
        break;
    case WM_NCLBUTTONDBLCLK:
        if (wParam == HTCAPTION &&
            (!windowModes_.IsSeamlessMaximized() || state_.settings.maximizedTopDragEnabled)) {
            ToggleMaximizedLogged("caption_double_click");
            return 0;
        }
        break;
    case WM_GETMINMAXINFO: {
        auto* info = reinterpret_cast<MINMAXINFO*>(lParam);
        info->ptMinTrackSize = windowModes_.IsImmersive()
            ? POINT{Scale(64), Scale(64)} : POINT{Scale(160), Scale(120)};
        return 0;
    }
    case WM_DPICHANGED: {
        const UINT previousDpi = dpi_;
        LogWindowState("window.dpi.before", "incoming=" + std::to_string(HIWORD(wParam)));
        webViewBounds_.Reset();
        UpdateDpi(HIWORD(wParam));
        windowModes_.SetChromeHeight(chromeHeight_);
        windowModes_.SetContentBorder(Scale(kResizeBorderDip));
        // SetWindowPos can synchronously size the tabs. Install the new font first.
        if (hints_) SendMessageW(hints_, TTM_SETMAXTIPWIDTH, 0, Scale(370));
        const HWND controls[] = {addressEdit_, tabControl_, goButton_, addTabButton_, minimizeButton_,
            maximizeButton_, closeButton_, starButton_, bookmarkButton_, presetButton_, settingsButton_, moreButton_, tabListButton_};
        for (HWND control : controls) SetControlFont(control, uiFont_);
        RECT target = *reinterpret_cast<const RECT*>(lParam);
        if (windowModes_.IsSeamlessMaximized()) {
            MONITORINFO info{sizeof(info)};
            if (GetMonitorInfoW(MonitorFromRect(&target, MONITOR_DEFAULTTONEAREST), &info))
                target = info.rcWork;
        }
        RECT current{};
        if (!GetWindowRect(window, &current) || !EqualRect(&current, &target))
            SetWindowPos(window, nullptr, target.left, target.top,
                         target.right - target.left, target.bottom - target.top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        LayoutMainControls();
        LogHostScale();
        LogWindowState("window.dpi.changed",
            "from=" + std::to_string(previousDpi) + " to=" + std::to_string(dpi_));
        return 0;
    }
    case WM_PAINT:
        PaintMainWindow();
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_DRAWITEM:
        DrawOwnerItem(*reinterpret_cast<const DRAWITEMSTRUCT*>(lParam));
        return TRUE;
    case WM_CTLCOLOREDIT: {
        HDC dc = reinterpret_cast<HDC>(wParam);
        SetTextColor(dc, theme_.Palette().text);
        SetBkColor(dc, theme_.Palette().surface);
        return reinterpret_cast<LRESULT>(theme_.SurfaceBrush());
    }
    case WM_CTLCOLORSTATIC: {
        HDC dc = reinterpret_cast<HDC>(wParam);
        SetTextColor(dc, theme_.Palette().text);
        SetBkMode(dc, TRANSPARENT);
        return reinterpret_cast<LRESULT>(theme_.WindowBrush());
    }
    case WM_COMMAND: {
        const int id = LOWORD(wParam);
        if (id == Go) NavigateAddressBar();
        else if (id == AddTab) CreateNewTab(state_.settings.homeUrl, L"新标签页", true);
        else if (id == Minimize) MinimizeWindow();
        else if (id == Maximize) ToggleMaximizedLogged("button");
        else if (id == Close) SendMessageW(window, WM_CLOSE, 0, 0);
        else if (id == Star) ToggleCurrentBookmark();
        else if (id == Bookmarks) ShowBookmarkMenu();
        else if (id == Presets) ShowPresetWindow();
        else if (id == Settings) ShowSettingsWindow();
        else if (id == More || id == TabList) ShowTabList(id == More ? moreButton_ : tabListButton_, id == More);
        else if (id == Address && HIWORD(wParam) == EN_CHANGE && !syncingAddress_)
            editingAddress_ = true;
        return 0;
    }
    case WM_NOTIFY: {
        const auto* header = reinterpret_cast<const NMHDR*>(lParam);
        if (header && header->hwndFrom == hints_ && header->code == TTN_GETDISPINFOW &&
            header->idFrom == reinterpret_cast<UINT_PTR>(tabControl_)) {
            const int index = firstTab_ + hotTabSlot_;
            if (hotTabSlot_ >= 0 && index >= 0 && index < static_cast<int>(state_.tabs.size())) {
                auto* info = reinterpret_cast<NMTTDISPINFOW*>(lParam);
                tabHint_ = hotTabClose_ ? L"关闭标签页" : FormatTabTitle(state_.tabs[index].title);
                if (tabHint_.size() > 250) {
                    tabHint_.resize(250);
                    if (IS_HIGH_SURROGATE(tabHint_.back())) tabHint_.pop_back();
                    tabHint_ += L"…";
                }
                info->lpszText = tabHint_.data();
            }
            return 0;
        }
        if (header && header->idFrom == Tabs && header->code == TCN_SELCHANGE) {
            const int selected = TabCtrl_GetCurSel(tabControl_);
            if (!syncingTabs_ && selected >= 0 && firstTab_ + selected != state_.currentTabIndex)
                SwitchTab(firstTab_ + selected);
        }
        return 0;
    }
    case WM_ENTERSIZEMOVE:
        ++fullscreenSerial_;
        pendingVideoFit_.reset();
        windowDragActive_ = true;
        windowDragCtrlUsed_ = false;
        windowDragSnapped_ = false;
        GetWindowRect(window, &windowDragStartRect_);
        LogWindowState("window.drag.begin");
        return 0;
    case WM_MOVING: {
        auto* proposed = reinterpret_cast<RECT*>(lParam);
        const RECT requested = *proposed;
        const bool ctrlHeld = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
        if (windowDragActive_ && ctrlHeld) windowDragCtrlUsed_ = true;
        windowModes_.SnapMovingRect(proposed, ctrlHeld);
        if (windowDragActive_ && !SameRect(requested, *proposed)) {
            windowDragSnapped_ = true;
            lastSnapRequested_ = requested;
            lastSnapResult_ = *proposed;
        }
        return TRUE;
    }
    case WM_SIZING:
        if (windowModes_.ConstrainWebFullscreenSizing(
                static_cast<UINT>(wParam), reinterpret_cast<RECT*>(lParam))) {
            return TRUE;
        }
        break;
    case WM_EXITSIZEMOVE:
        windowModes_.UpdateNormalRectFromWindow(windowDragActive_ ? &windowDragStartRect_ : nullptr);
        RememberWindowState();
        SaveConfiguration(true);
        if (windowDragActive_) {
            LogWindowState("window.drag.end",
                "start=" + RectLog(windowDragStartRect_) +
                " ctrl_used=" + std::to_string(windowDragCtrlUsed_ ? 1 : 0) +
                " snapped=" + std::to_string(windowDragSnapped_ ? 1 : 0));
            if (windowDragSnapped_) {
                LogWindowState("window.snap",
                    "requested=" + RectLog(lastSnapRequested_) +
                    " applied=" + RectLog(lastSnapResult_) +
                    " ctrl_used=" + std::to_string(windowDragCtrlUsed_ ? 1 : 0));
            }
        }
        windowDragActive_ = false;
        return 0;
    case WM_SIZE:
        if (wParam == SIZE_MINIMIZED) {
            minimized_ = true;
            if (boundsRetry_.Reset()) KillTimer(window, kBoundsRetryTimerId);
            webViewBounds_.Reset();
            CancelHealthCheck();
            if (state_.settings.useSystemTray && trayIconAdded_) SetHidden(true);
            else {
                SyncWebViewVisibility();
                windowModes_.RefreshImmersionTimer();
            }
            return 0;
        }
        if (!windowModes_.IsHidden()) {
            if (minimized_) {
                webViewBounds_.Reset();
                minimized_ = false;
                windowModes_.ResumeGeometry();
                if (pendingVideoFit_) PostMessageW(window, kApplyFullscreenFitMessage, 0, 0);
                windowModes_.InvalidateHoleGeometry();
                windowModes_.OnImmersionTimer();
                windowModes_.RefreshImmersionTimer();
                recovery_.Resume();
                ScheduleHealthCheck();
            }
        }
        LayoutMainControls();
        SyncWebViewVisibility();
        return 0;
    case WM_WINDOWPOSCHANGED:
        if (const auto* position = reinterpret_cast<const WINDOWPOS*>(lParam)) {
            const bool moved = (position->flags & SWP_NOMOVE) == 0;
            const bool sized = (position->flags & SWP_NOSIZE) == 0;
            // DefWindowProc dispatches WM_SIZE for a client resize. Doing layout
            // here as well moves every child twice during a live drag.
            if (windowModes_.Mode() == WindowMode::ImmersionHole && (moved || sized))
                windowModes_.InvalidateHoleGeometry();
            if (moved) NotifyWebViewPosition();
        }
        break;
    case WM_ACTIVATE:
        if (inputGuardStarted_) PostMessageW(window, kMessageInputFocusChanged, 0, 0);
        if (LOWORD(wParam) == WA_INACTIVE) {
            browserCommands_.Cancel();
            focusDeadline_ = 0;
            KillTimer(window, kReturnFocusTimer);
        } else {
            if (lParam) inputGuard_.ObserveForeground(reinterpret_cast<HWND>(lParam));
            if (!browserErrors_.empty()) PostMessageW(window, kBrowserErrorMessage, 0, 0);
            windowModes_.ReassertTopmost();
        }
        break;
    case WM_SYSCOMMAND:
        if ((wParam & 0xFFF0U) == SC_RESTORE && IsIconic(window)) {
            break;
        }
        if ((wParam & 0xFFF0U) == SC_MAXIMIZE ||
            ((wParam & 0xFFF0U) == SC_RESTORE && windowModes_.IsSeamlessMaximized())) {
            if (!windowModes_.IsImmersive()) {
                const bool wantsMaximized = (wParam & 0xFFF0U) == SC_MAXIMIZE;
                if (wantsMaximized != windowModes_.IsSeamlessMaximized()) {
                    ToggleMaximizedLogged("system_command");
                }
            }
            return 0;
        }
        if ((wParam & 0xFFF0U) == SC_MINIMIZE && state_.settings.useSystemTray && trayIconAdded_) {
            SetHidden(true);
            return 0;
        }
        break;
    case WM_HOTKEY:
        hotkeys_.HandleHotkeyMessage(static_cast<int>(wParam), lParam);
        return 0;
    case kMessageMouseHotkey:
        hotkeys_.HandleMouseMessage(wParam, lParam);
        return 0;
    case kMessageKeyboardHotkey:
        hotkeys_.HandleKeyboardMessage(wParam, lParam);
        return 0;
    case kMessageInputFocusChanged:
        if (!SetTimer(window, kInputDebounceTimerId, 75, nullptr)) {
            inputGuard_.ConsumePendingEvents();
            inputGuard_.Refresh();
        }
        return 0;
    case kMessageInputGuardResult:
        inputGuard_.HandleAsyncResult();
        return 0;
    case kCloseTabMessage:
        if (static_cast<UINT_PTR>(lParam) == tabRevision_) CloseTab(static_cast<int>(wParam));
        return 0;
    case kDeferredNewTabMessage: {
        if (pendingPageActions_.empty()) return 0;
        auto action = std::move(pendingPageActions_.front());
        pendingPageActions_.pop_front();
        if (shuttingDown_ || !action.Current(webViewGeneration_, navigation_, tabRevision_)) return 0;
        if (action.index >= 0) CloseTab(action.index);
        else if (!action.url.empty()) CreateNewTab(action.url, SuggestedTitleForUrl(action.url), true);
        return 0;
    }
    case kFullscreenChangedMessage:
        if (wParam == static_cast<WPARAM>(webViewGeneration_) && fullscreenMessagePending_) {
            fullscreenMessagePending_ = false;
            HandleWebFullscreenChanged();
        }
        return 0;
    case kApplyFullscreenFitMessage:
        ApplyPendingFullscreenFit();
        return 0;
    case kBrowserErrorMessage:
        ShowNextBrowserError();
        return 0;
    case kConfigSaved:
        if (const auto saved = sessionWriter_.Complete(wParam)) ReportConfigSave(*saved);
        return 0;
    case kRecreateWebViewMessage:
        if (!shuttingDown_ && wParam == static_cast<WPARAM>(webViewGeneration_) &&
            recovery_.Dispatch(static_cast<UINT_PTR>(lParam), !windowModes_.IsHidden() && !IsIconic(window),
                               GetTickCount64())) RecreateWebView();
        return 0;
    case kShowRegistrationErrors:
        ShowHotkeyErrors();
        return 0;
    case WM_TIMER:
        if (wParam == kConfigTimerId) {
            // Covers a lost completion notification, or a bounded retry after
            // a failed write. A stale WM_TIMER must not start another snapshot.
            if (!configDeadline_.Ready(GetTickCount64()) || sessionWriter_.Busy()) return 0;
            KillTimer(window, kConfigTimerId);
            configDeadline_.Cancel();
            if (const auto saved = sessionWriter_.Poll()) ReportConfigSave(*saved);
            else SaveConfiguration(true);
            return 0;
        }
        if (wParam == kTabSelectionSaveTimerId) {
            // WM_EXITSIZEMOVE already saves geometry and selection together.
            if (windowDragActive_) KillTimer(window, kTabSelectionSaveTimerId);
            else if (tabSelectionSave_.Ready(GetTickCount64())) SaveConfiguration(true);
            return 0;
        }
        if (wParam == kBoundsRetryTimerId || wParam == kVisibilityRetryTimerId) {
            auto& retry = wParam == kBoundsRetryTimerId ? boundsRetry_ : visibilityRetry_;
            if (!retry.Consume(GetTickCount64())) return 0;
            KillTimer(window, wParam);
            if (!shuttingDown_ && !recovery_.Pending()) {
                if (wParam == kVisibilityRetryTimerId) SyncWebViewVisibility();
                else if (!windowModes_.IsHidden() && !minimized_) ResizeWebView();
            }
            return 0;
        }
        if (wParam == kTrayRetryTimerId) {
            KillTimer(window, kTrayRetryTimerId);
            RefreshTrayMode();
            return 0;
        }
        if (wParam == kReturnFocusTimer) {
            KillTimer(window, kReturnFocusTimer);
            if (focusDeadline_ && GetTickCount64() < focusDeadline_)
                TransferFocusAwayFromApplication();
            else focusDeadline_ = 0;
        }
        else if (wParam == kHotkeyHoldTimerId) hotkeys_.Tick();
        else if (wParam == kImmersionTimerId) windowModes_.OnImmersionTimer();
        else if (wParam == kInputFallbackTimerId) {
            const ULONGLONG now = GetTickCount64();
            if (lastHeartbeatTick_ != 0) {
                const ULONGLONG gap = now - lastHeartbeatTick_;
                maximumHeartbeatDelay_ = std::max(maximumHeartbeatDelay_, gap);
                if (gap > 3000) {
                    logs_.Write("ui.heartbeat_gap",
                        "elapsed_ms=" + std::to_string(gap));
                }
            }
            lastHeartbeatTick_ = now;
            inputGuard_.Refresh();
        }
        else if (wParam == kInputDebounceTimerId) {
            KillTimer(window, kInputDebounceTimerId);
            const bool foregroundChanged = inputGuard_.ConsumePendingEvents();
            inputGuard_.Refresh();
            if (foregroundChanged) windowModes_.ReassertTopmost();
        }
        else if (wParam == kContentWaitTimerId) {
            const auto now = GetTickCount64();
            if (!tabLoad_.TimedOut(now)) return 0;
            // This deadline only dismisses the indicator. A separate probe
            // checks responsiveness even after ContentLoading arrives.
            logs_.Write("navigation.wait_timeout",
                "generation=" + std::to_string(webViewGeneration_) +
                " elapsed_ms=" + std::to_string(tabLoad_.Elapsed(now)) +
                " check_seconds=" + std::to_string(state_.settings.blankPageCheckSeconds));
            const NavigationStamp timedOut{webViewGeneration_, navigation_.revision};
            EndContentWait();
            if (timedOut.Current(webViewGeneration_, navigation_) && state_.currentTabIndex >= 0 &&
                state_.currentTabIndex < static_cast<int>(state_.tabs.size())) {
                TabData& tab = state_.tabs[static_cast<size_t>(state_.currentTabIndex)];
                if (IsPlaceholderTabTitle(tab.title)) UpdateCurrentTabTitle(SuggestedTitleForUrl(tab.url));
            }
        }
        else if (wParam == kContentHealthTimerId) {
            if (!healthDeadline_.Consume(GetTickCount64())) return 0;
            KillTimer(window, kContentHealthTimerId);
            logs_.Write("navigation.health_check_due",
                "generation=" + std::to_string(webViewGeneration_));
            ProbeWebViewResponsiveness();
        }
        else if (wParam == kContentProbeTimerId) {
            if (!probeDeadline_.Consume(GetTickCount64())) return 0;
            KillTimer(window, kContentProbeTimerId);
            if (windowModes_.IsHidden() || IsIconic(window)) {
                CancelHealthCheck();
                return 0;
            }
            if (contentProbePending_ && !shuttingDown_ && !recovery_.Pending()) {
                contentProbePending_ = false;
                const auto serial = contentProbeSerial_++;
                const auto now = GetTickCount64();
                logs_.Write("webview.probe.timeout",
                    "generation=" + std::to_string(webViewGeneration_) +
                    " serial=" + std::to_string(serial));
                switch (recovery_.OnTimeout(now)) {
                case WebViewRecovery::Decision::Rebuild:
                    RequestWebViewRecovery(WebViewRecovery::Cause::Timeout);
                    break;
                case WebViewRecovery::Decision::Recheck: {
                    const UINT remaining = recovery_.Remaining(now);
                    logs_.Write("webview.probe.deferred", "delay_ms=" + std::to_string(remaining));
                    ScheduleHealthCheck(remaining);
                    break;
                }
                case WebViewRecovery::Decision::Stop:
                    logs_.Write("webview.probe.replacement_unresponsive");
                    break;
                }
            }
        }
        else if (wParam == kHotkeyRegistrationRetryTimerId) {
            KillTimer(window, kHotkeyRegistrationRetryTimerId);
            RefreshHotkeys();
        }
        return 0;
    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE && windowModes_.IsWebFullscreen()) {
            ExecuteScript(L"if(document.fullscreenElement) document.exitFullscreen();");
            ++fullscreenSerial_;
            windowModes_.LeaveWebFullscreen();
            hotkeys_.SetImmersiveWebFullscreen(false);
            return 0;
        }
        break;
    case WM_DISPLAYCHANGE:
        windowModes_.RefreshDisplayGeometry();
        return 0;
    case WM_SETTINGCHANGE:
        if (wParam == SPI_SETWORKAREA && windowModes_.IsSeamlessMaximized())
            windowModes_.RefreshDisplayGeometry();
        if (theme_.RefreshSystemTheme()) ApplyThemeToAllWindows();
        return 0;
    case kTrayMessage:
    {
        const UINT trayEvent = trayData_.uVersion == NOTIFYICON_VERSION_4
            ? LOWORD(static_cast<DWORD_PTR>(lParam)) : static_cast<UINT>(lParam);
        if (trayEvent == WM_LBUTTONUP || trayEvent == WM_LBUTTONDBLCLK ||
            trayEvent == NIN_SELECT || trayEvent == NIN_KEYSELECT) {
            RestoreFromUserAction();
        } else if (trayEvent == WM_RBUTTONUP || trayEvent == WM_CONTEXTMENU) {
            ShowTrayMenu();
        }
        return 0;
    }
    case kBrowserCommandMessage: {
        const auto entry = browserCommands_.Take(wParam, tabRevision_);
        if (entry && !shuttingDown_ && GetForegroundWindow() == window &&
            !windowModes_.IsImmersive() && !windowModes_.IsHidden()) {
            if (entry->target >= 0) SwitchTab(entry->target);
            else RunBrowserCommand(entry->command);
        }
        return 0;
    }
    case kShowExistingInstance:
        RestoreFromUserAction();
        return 0;
#ifdef XIAOCHUANG_SMOKE_TEST
    case kSetWebTypingSmokeMessage:
        webTyping_.Reset();
        inputGuard_.SetWebTyping(webTyping_.Update(0, wParam != 0));
        return 0;
    case kSetWebFullscreenSmokeMessage:
        if (wParam != 0) {
            windowModes_.EnterWebFullscreen();
            windowModes_.FitWebFullscreenAspect(16.0 / 9.0);
        } else {
            windowModes_.LeaveWebFullscreen();
        }
        return 0;
    case kGetHotkeyCountSmokeMessage:
        return wParam < kHotkeyCount ? smokeHotkeyCounts_[wParam] : 0;
    case kGetInputTypingSmokeMessage:
        return (inputGuard_.IsTyping() ? 1 : 0) |
            (hotkeys_.IsInputSuppressed() ? 2 : 0);
    case WM_APP + 70: {
        if (!webViewReady_ || !webViewController_) return -1;
        double factor = 0;
        if (FAILED(webViewController_->get_ZoomFactor(&factor))) return -1;
        return static_cast<LRESULT>(std::lround(factor * 100));
    }
    case WM_APP + 71: {
        if (!webView_) return -1;
        wil::com_ptr<ICoreWebView2Settings> settings;
        BOOL enabled = TRUE;
        if (FAILED(webView_->get_Settings(&settings)) ||
            FAILED(settings->get_IsZoomControlEnabled(&enabled))) return -1;
        return enabled;
    }
    case WM_APP + 72:
        if (wParam) NavigateTo(L"file:///" +
            (config_.Path().parent_path() / L"zoom-smoke.html").generic_wstring(), NavigationOrigin::TabSwitch);
        return webViewReady_ && smokeNavigationComplete_ && !tabLoad_.Active();
    case WM_APP + 73:
        RecreateWebView();
        return 0;
    case WM_APP + 74:
        SetFocus(settingsControls_.zoomPercent);
        SetFocus(settingsControls_.fixedZoom);
        return state_.settings.fixedWebZoomPercent;
    case WM_APP + 75:
        if (settingsWindow_) ShowWindow(settingsWindow_, SW_HIDE);
        RestoreFromUserAction();
        return webViewController_ ? webViewController_->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC) : E_FAIL;
#endif
    case WM_CLOSE:
        if (settingsWindow_ && IsWindowVisible(settingsWindow_)) SendMessageW(settingsWindow_, WM_CLOSE, 0, 0);
        DestroyWindow(window);
        return 0;
    case WM_ENDSESSION:
        if (wParam) SaveConfiguration();
        return 0;
    case WM_DESTROY:
        KillTimer(window, kInputFallbackTimerId);
        SaveConfiguration();
        LogWindowState("window.shutdown.geometry");
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

void Application::PaintMainWindow() {
    PAINTSTRUCT paint{};
    HDC dc = BeginPaint(mainWindow_, &paint);
    RECT background = paint.rcPaint;
    if (background.top < chromeHeight_ && !windowModes_.IsImmersive()) {
        RECT client{};
        GetClientRect(mainWindow_, &client);
        theme_.DrawBrowserFrame(dc, client.right, layout_, dpi_, GetFocus() == addressEdit_, tabLoad_.Active());
        background.top = chromeHeight_;
    }
    if (!IsRectEmpty(&background)) theme_.FillBackground(dc, background, theme_.Palette().window);
    EndPaint(mainWindow_, &paint);
}

void Application::DrawTabSlot(DRAWITEMSTRUCT item) {
    const int slot = static_cast<int>(item.itemID);
    const int index = firstTab_ + slot;
    if (index < 0 || index >= static_cast<int>(state_.tabs.size())) return;
    const bool hot = hotTabSlot_ == slot;
    if (hot) item.itemState |= ODS_HOTLIGHT;
    theme_.DrawTab(item, FormatTabTitle(state_.tabs[static_cast<size_t>(index)].title),
                   index == state_.currentTabIndex, dpi_, hot && hotTabClose_);
}

void Application::PaintTabStrip(HWND window, HDC dc) {
    RECT client{};
    if (!dc || !GetClientRect(window, &client) || IsRectEmpty(&client)) return;
    // Keep the native tab item rects, hit testing and selection. Present the
    // background, titles, close marks and hover state together in one blit.
    theme_.PaintBuffered(dc, client.right, client.bottom, [&](HDC surface) {
        theme_.FillBackground(surface, client, theme_.Palette().chrome);
        const auto font = uiFont_ ? SelectObject(surface, uiFont_) : nullptr;
        DRAWITEMSTRUCT item{};
        item.hDC = surface;
        const int count = std::min(layout_.slots, TabCtrl_GetItemCount(window));
        for (int slot = 0; slot < count; ++slot) {
            item.itemID = slot;
            // The destination retains the holes between disjoint dirty cells.
            // The memory surface only has their bounding rectangle.
            if (TabCtrl_GetItemRect(window, slot, &item.rcItem) && RectVisible(dc, &item.rcItem))
                DrawTabSlot(item);
        }
        if (font) SelectObject(surface, font);
    });
}

void Application::DrawOwnerItem(const DRAWITEMSTRUCT& item) {
    HGDIOBJ oldFont = nullptr;
    const HWND parent = GetParent(item.hwndItem);
    const UINT drawDpi = parent == settingsWindow_ || parent == settingsSheet_
        ? settingsLayoutDpi_ : GetDpiForWindow(item.hwndItem);
    const HFONT font = FontForDpi(drawDpi);
    if (font) oldFont = SelectObject(item.hDC, font);
    if (item.CtlID == SettingsJumpPanel) {
        theme_.FillBackground(item.hDC, item.rcItem, theme_.Palette().window);
        RECT rule = item.rcItem;
        rule.top = rule.bottom - 1;
        theme_.FillBackground(item.hDC, rule, theme_.Palette().border);
        if (oldFont) SelectObject(item.hDC, oldFont);
        return;
    }
    if (item.CtlID == Tabs) {
        DRAWITEMSTRUCT draw = item;
        RECT actual{};
        if (TabCtrl_GetItemRect(tabControl_, item.itemID, &actual)) draw.rcItem = actual;
        DrawTabSlot(draw);
        if (oldFont) SelectObject(item.hDC, oldFont);
        return;
    }
    wchar_t text[128]{};
    GetWindowTextW(item.hwndItem, text, static_cast<int>(std::size(text)));
    const bool topChromeButton = parent == mainWindow_ &&
        (item.CtlID == TabList || item.CtlID == AddTab || item.CtlID == Minimize || item.CtlID == Maximize || item.CtlID == Close);
    ButtonStyle style = ButtonStyle::Standard;
    if (topChromeButton) style = item.CtlID == Close ? ButtonStyle::Close : ButtonStyle::Caption;
    else if (item.CtlID == Go || item.CtlID == BookmarkSave || item.CtlID == PresetApply) style = ButtonStyle::Primary;
    else if (item.CtlID == static_cast<UINT>(SettingsJumpBase + selectedSection_)) style = ButtonStyle::Primary;
    else if (item.CtlID == Star && text[0] == L'★') style = ButtonStyle::Favorite;
    else if (item.CtlID == BookmarkDelete || item.CtlID == PresetDelete) style = ButtonStyle::Delete;
    DWORD_PTR hot = 0;
    DRAWITEMSTRUCT draw = item;
    if (GetWindowSubclass(item.hwndItem, ButtonHoverProc, kButtonHoverId, &hot) && hot)
        draw.itemState |= ODS_HOTLIGHT;
    if (parent == mainWindow_ && !item.rcItem.left && !item.rcItem.top) {
        theme_.PaintBuffered(item.hDC, item.rcItem.right, item.rcItem.bottom, [&](HDC surface) {
            draw.hDC = surface;
            theme_.DrawOwnerButton(draw, text, style, drawDpi);
        });
    } else {
        theme_.DrawOwnerButton(draw, text, style, drawDpi);
    }
    if (oldFont) SelectObject(item.hDC, oldFont);
}

LRESULT Application::ResizeHitTest(POINT clientPoint) const {
    if (!mainWindow_ || windowModes_.IsImmersive() || windowModes_.IsSeamlessMaximized()) {
        return HTCLIENT;
    }
    RECT client{};
    GetClientRect(mainWindow_, &client);
    if (client.right <= 0 || client.bottom <= 0) return HTCLIENT;
    const int edge = windowModes_.ContentBorder();
    if (edge <= 0) return HTCLIENT;
    const bool left = clientPoint.x < edge;
    const bool right = clientPoint.x >= client.right - edge;
    const bool top = clientPoint.y < edge;
    const bool bottom = clientPoint.y >= client.bottom - edge;
    if (top && left) return HTTOPLEFT;
    if (top && right) return HTTOPRIGHT;
    if (bottom && left) return HTBOTTOMLEFT;
    if (bottom && right) return HTBOTTOMRIGHT;
    if (left) return HTLEFT;
    if (right) return HTRIGHT;
    if (top) return HTTOP;
    if (bottom) return HTBOTTOM;
    return HTCLIENT;
}

LRESULT Application::HitTest(LPARAM lParam) const {
    if (windowModes_.IsImmersive()) return HTTRANSPARENT;
    POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    ScreenToClient(mainWindow_, &point);
    const LRESULT resize = ResizeHitTest(point);
    if (resize != HTCLIENT) return resize;
    if (point.y < tabRowHeight_) {
        RECT tabs{};
        RECT addButton{};
        GetWindowRect(tabControl_, &tabs);
        GetWindowRect(IsWindowVisible(tabListButton_) ? tabListButton_ : addTabButton_, &addButton);
        MapWindowPoints(nullptr, mainWindow_, reinterpret_cast<POINT*>(&tabs), 2);
        MapWindowPoints(nullptr, mainWindow_, reinterpret_cast<POINT*>(&addButton), 2);
        if ((point.x >= Scale(1) && point.x < tabs.left - Scale(2)) ||
            (point.x >= tabs.right + Scale(3) && point.x < addButton.left - Scale(3))) {
            return (!windowModes_.IsSeamlessMaximized() || state_.settings.maximizedTopDragEnabled)
                ? HTCAPTION : HTCLIENT;
        }
    }
    return HTCLIENT;
}

LRESULT CALLBACK Application::AddressProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* application = reinterpret_cast<Application*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!application || !application->oldAddressProc_) return DefWindowProcW(window, message, wParam, lParam);
    if (message == WM_IME_STARTCOMPOSITION) application->composingAddress_ = true;
    if (message == WM_IME_ENDCOMPOSITION) application->composingAddress_ = false;
    if (message == WM_SETFOCUS || message == WM_KILLFOCUS) {
        InvalidateRect(application->mainWindow_, &application->layout_.addressFrame, FALSE);
        if (message == WM_KILLFOCUS) application->composingAddress_ = false;
    }
    if (!application->composingAddress_ && (wParam == VK_RETURN || wParam == VK_ESCAPE)) {
        if (message == WM_KEYDOWN) {
            if (wParam == VK_RETURN) application->NavigateAddressBar();
            else {
                application->SyncAddress(true);
                application->ReturnToPage();
            }
            return 0;
        }
        if (message == WM_CHAR) return 0;
    }
    if ((message == WM_KEYDOWN && (wParam == 'A' || wParam == 'a') && (GetKeyState(VK_CONTROL) & 0x8000) != 0) ||
        (message == WM_CHAR && wParam == 1)) {
        SendMessageW(window, EM_SETSEL, 0, -1);
        SendMessageW(window, EM_SCROLLCARET, 0, 0);
        return 0;
    }
    if (message == WM_LBUTTONDBLCLK) {
        SetFocus(window);
        SendMessageW(window, EM_SETSEL, 0, -1);
        SendMessageW(window, EM_SCROLLCARET, 0, 0);
        return 0;
    }
    if (message == WM_SETFOCUS) {
        SendMessageW(window, EM_SETSEL, 0, -1);
        // Native controls are cheap to inspect. Refresh immediately so there is
        // no window in which a global hotkey can slip through while the user is
        // already typing; keep the posted refresh for cross-process focus/UIA.
        application->inputGuard_.Refresh();
        PostMessageW(application->mainWindow_, kMessageInputFocusChanged, 0, 0);
    } else if (message == WM_KILLFOCUS) {
        application->inputGuard_.Refresh();
        PostMessageW(application->mainWindow_, kMessageInputFocusChanged, 0, 0);
    }
    return CallWindowProcW(application->oldAddressProc_, window, message, wParam, lParam);
}

LRESULT CALLBACK Application::TabSubclassProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam,
                                               UINT_PTR subclassId, DWORD_PTR referenceData) {
    auto* application = reinterpret_cast<Application*>(referenceData);
    if (!application) return DefSubclassProc(window, message, wParam, lParam);
    if (message == WM_ERASEBKGND) return 1;
    if (message == WM_PAINT) {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(window, &paint);
        application->PaintTabStrip(window, dc);
        EndPaint(window, &paint);
        return 0;
    }
    if (message == WM_PRINTCLIENT) {
        application->PaintTabStrip(window, reinterpret_cast<HDC>(wParam));
        return 0;
    }
    if (message == WM_NCHITTEST) {
        // The tab strip sits one pixel below the frame edge, so without this the
        // top border would only be draggable in the narrow gaps beside the tabs.
        POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        MapWindowPoints(nullptr, application->mainWindow_, &point, 1);
        if (application->ResizeHitTest(point) != HTCLIENT) return HTTRANSPARENT;
    }
    if (message == WM_MOUSEMOVE || message == WM_MOUSELEAVE) {
        TCHITTESTINFO hit{};
        hit.pt = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        const int slot = message == WM_MOUSEMOVE ? TabCtrl_HitTest(window, &hit) : -1;
        RECT rect{};
        bool close = false;
        if (slot >= 0 && TabCtrl_GetItemRect(window, slot, &rect)) {
            const auto parts = CalculateTabParts(rect, application->dpi_,
                application->firstTab_ + slot == application->state_.currentTabIndex);
            close = PtInRect(&parts.close, hit.pt) != FALSE;
        }
        const int old = application->hotTabSlot_;
        if (old != slot || close != application->hotTabClose_) {
            if (slot >= 0 && old < 0) {
                TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window, 0};
                TrackMouseEvent(&track);
            }
            application->hotTabSlot_ = slot;
            application->hotTabClose_ = close;
            if (application->hints_ && old >= 0) SendMessageW(application->hints_, TTM_UPDATE, 0, 0);
            if (slot >= 0) InvalidateRect(window, &rect, FALSE);
            if (old >= 0 && old != slot && TabCtrl_GetItemRect(window, old, &rect))
                InvalidateRect(window, &rect, FALSE);
        }
    }
    if (message == WM_MBUTTONUP) {
        TCHITTESTINFO hit{};
        hit.pt = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        const int slot = TabCtrl_HitTest(window, &hit);
        if (slot >= 0) PostMessageW(application->mainWindow_, kCloseTabMessage,
            static_cast<WPARAM>(application->firstTab_ + slot), static_cast<LPARAM>(application->tabRevision_));
        return 0;
    }
    if (message == WM_LBUTTONDOWN) {
        POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        MapWindowPoints(window, application->mainWindow_, &point, 1);
        application->HandleTabMouseDown(MAKELPARAM(point.x, point.y));
        return 0;
    }
    if (message == WM_LBUTTONUP) return 0;
    if (message == WM_CONTEXTMENU) {
        POINT point{};
        if (lParam == static_cast<LPARAM>(-1)) {
            const int selected = TabCtrl_GetCurSel(window);
            RECT item{};
            if (selected >= 0 && TabCtrl_GetItemRect(window, selected, &item)) {
                point = {item.left + (item.right - item.left) / 2, item.bottom};
                ClientToScreen(window, &point);
            } else {
                GetCursorPos(&point);
            }
        } else {
            point = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        }
        application->ShowTabContextMenu(point);
        return 0;
    }
    if (message == WM_NCDESTROY) RemoveWindowSubclass(window, TabSubclassProc, subclassId);
    return DefSubclassProc(window, message, wParam, lParam);
}

LRESULT CALLBACK Application::BorderBandSubclassProc(HWND window, UINT message, WPARAM wParam,
                                                     LPARAM lParam, UINT_PTR subclassId,
                                                     DWORD_PTR referenceData) {
    auto* application = reinterpret_cast<Application*>(referenceData);
    if (!application) return DefSubclassProc(window, message, wParam, lParam);
    if (message == WM_NCHITTEST) {
        // The caption buttons reach the frame edge, so they would otherwise own
        // the top-right corner and the top of the right border. Only the resize
        // band is handed back; everything below it still belongs to the button.
        POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        MapWindowPoints(nullptr, application->mainWindow_, &point, 1);
        if (application->ResizeHitTest(point) != HTCLIENT) return HTTRANSPARENT;
    }
    if (message == WM_NCDESTROY) RemoveWindowSubclass(window, BorderBandSubclassProc, subclassId);
    return DefSubclassProc(window, message, wParam, lParam);
}

void Application::InitializeWebView() {
    if (shuttingDown_) return;
    environmentStarted_ = GetTickCount64();
    runtimeRenderMode_ = state_.settings.renderMode;
    webViewVersion_.clear();
    const UINT64 generation = ++webViewGeneration_;
    logs_.Write("webview.environment.create_begin",
        "generation=" + std::to_string(generation) +
        " software=" + std::to_string(state_.settings.renderMode == RenderMode::SoftwareCompatibility ? 1 : 0));
    auto options = Make<CoreWebView2EnvironmentOptions>();
    if (!options) {
        logs_.Write("webview.environment.options_failed");
        QueueBrowserError(L"WebView2 初始化失败", L"无法创建 WebView2 环境选项。");
        return;
    }
    if (runtimeRenderMode_ == RenderMode::SoftwareCompatibility) {
        options->put_AdditionalBrowserArguments(L"--disable-gpu");
    }
    const HRESULT result = CreateCoreWebView2EnvironmentWithOptions(
        nullptr, (config_.Path().parent_path() / L"XiaoChuang.exe.WebView2").c_str(), options.Get(),
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [this, generation](HRESULT environmentResult, ICoreWebView2Environment* environment) -> HRESULT {
                if (shuttingDown_ || generation != webViewGeneration_) return S_OK;
                if (FAILED(environmentResult) || !environment) {
                    logs_.Write("webview.environment.failed",
                        "hr=" + std::to_string(static_cast<unsigned long>(environmentResult)));
                    QueueBrowserError(L"WebView2 初始化失败",
                              L"请安装或修复 Microsoft Edge WebView2 Runtime。", environmentResult);
                    return S_OK;
                }
                webViewEnvironment_ = environment;
                logs_.Write("webview.environment.ready",
                    "generation=" + std::to_string(generation));
                wil::unique_cotaskmem_string version;
                if (SUCCEEDED(environment->get_BrowserVersionString(&version)) && version) {
                    webViewVersion_ = RuntimeVersionNumber(version.get());
                }
                LogRuntimeState();
                auto ready = Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                        [this, generation](HRESULT controllerResult, ICoreWebView2Controller* controller) -> HRESULT {
                            if (shuttingDown_ || generation != webViewGeneration_) {
                                if (controller) controller->Close();
                                return S_OK;
                            }
                            if (FAILED(controllerResult) || !controller) {
                                logs_.Write("webview.controller.failed",
                                    "hr=" + std::to_string(static_cast<unsigned long>(controllerResult)));
                                QueueBrowserError(L"WebView2 初始化失败", L"无法创建网页视图。", controllerResult);
                                return S_OK;
                            }
                            webViewController_ = controller;
                            logs_.Write("webview.controller.ready",
                                "generation=" + std::to_string(generation));
                            if (FAILED(controller->get_CoreWebView2(&webView_)) || !webView_) {
                                logs_.Write("webview.interface.failed");
                                QueueBrowserError(L"WebView2 初始化失败", L"无法取得网页视图接口。");
                                return S_OK;
                            }

                            UINT32 browserPid = 0;
                            webView_->get_BrowserProcessId(&browserPid);
                            logs_.Write("webview.host.ready", "browser_pid=" + std::to_string(browserPid) +
                                " elapsed_ms=" + std::to_string(GetTickCount64() - environmentStarted_));
                            LogHostScale();
                            wil::com_ptr<ICoreWebView2Settings> settings;
                            if (SUCCEEDED(webView_->get_Settings(&settings)) && settings) {
                                settings->put_IsScriptEnabled(TRUE);
                                settings->put_AreDefaultScriptDialogsEnabled(TRUE);
                                settings->put_IsWebMessageEnabled(TRUE);
                                settings->put_AreDevToolsEnabled(TRUE);
                                settings->put_IsStatusBarEnabled(FALSE);
                            }
                            ConfigureWebViewEvents();
                            const HRESULT zoomResult = webZoom_.Attach(controller, webView_.get());
                            if (FAILED(zoomResult)) {
                                QueueBrowserError(L"网页缩放初始化失败", L"无法监听网页缩放变化。", zoomResult);
                            }
                            webZoom_.Configure(state_.settings);
                            ResizeWebView();
                            LogWindowState("window.webview.bounds", "phase=controller_ready");
                            SyncWebViewVisibility();
                            const HRESULT scriptResult = webView_->AddScriptToExecuteOnDocumentCreated(
                                MediaBridge::BootstrapScript(),
                                Callback<ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler>(
                                    [this, generation](HRESULT result, PCWSTR) -> HRESULT {
                                        if (shuttingDown_ || generation != webViewGeneration_) return S_OK;
                                        if (FAILED(result)) {
                                            QueueBrowserError(L"媒体控制初始化失败", L"网页仍可浏览，请重启小窗后重试。", result);
                                        }
                                        logs_.Write("webview.bootstrap.done",
                                            "generation=" + std::to_string(generation) +
                                            " hr=" + std::to_string(static_cast<unsigned long>(result)));
                                        webViewReady_ = true;
                                        FinishInitialNavigation();
                                        return S_OK;
                                    }).Get());
                            if (FAILED(scriptResult)) {
                                logs_.Write("webview.bootstrap.submit_failed",
                                    "hr=" + std::to_string(static_cast<unsigned long>(scriptResult)));
                                QueueBrowserError(L"媒体控制初始化失败", L"网页仍可浏览，请重启小窗后重试。", scriptResult);
                                webViewReady_ = true;
                                FinishInitialNavigation();
                            }
                            return S_OK;
                        });
#ifdef XC_VISUAL
                wil::com_ptr<ICoreWebView2Environment3> env3;
                HRESULT creationResult = environment->QueryInterface(IID_PPV_ARGS(env3.put()));
                if (SUCCEEDED(creationResult)) {
                    creationResult = env3->CreateCoreWebView2CompositionController(mainWindow_,
                        Callback<ICoreWebView2CreateCoreWebView2CompositionControllerCompletedHandler>(
                            [this, generation, ready](HRESULT hr,
                                ICoreWebView2CompositionController* composition) -> HRESULT {
                                wil::com_ptr<ICoreWebView2Controller> controller;
                                if (SUCCEEDED(hr)) hr = composition
                                    ? composition->QueryInterface(IID_PPV_ARGS(controller.put())) : E_POINTER;
                                if (shuttingDown_ || generation != webViewGeneration_) {
                                    if (controller) controller->Close();
                                    return S_OK;
                                }
                                if (SUCCEEDED(hr)) hr = visualHost_.Attach(mainWindow_, composition);
                                if (FAILED(hr)) {
                                    visualHost_.Reset();
                                    if (controller) controller->Close();
                                    return ready->Invoke(hr, nullptr);
                                }
                                logs_.Write("webview.host.attached", "actual=directcomposition");
                                return ready->Invoke(S_OK, controller.get());
                            }).Get());
                }
#else
                const HRESULT creationResult = environment->CreateCoreWebView2Controller(
                    mainWindow_, ready.Get());
#endif
                if (FAILED(creationResult)) {
                    logs_.Write("webview.controller.submit_failed",
                        "hr=" + std::to_string(static_cast<unsigned long>(creationResult)));
                    QueueBrowserError(L"WebView2 初始化失败", L"无法创建网页视图。", creationResult);
                }
                return S_OK;
            }).Get());
    if (FAILED(result)) {
        logs_.Write("webview.environment.submit_failed",
            "hr=" + std::to_string(static_cast<unsigned long>(result)));
        QueueBrowserError(L"WebView2 初始化失败", L"无法启动 WebView2 环境。", result);
    }
}

void Application::QueueBrowserError(const wchar_t* title, const wchar_t* message, HRESULT result) {
    if (shuttingDown_ || !mainWindow_) return;
    // WebView2 callbacks must return before a modal message loop starts.
    // Store the error here so a failed PostMessage or window close leaks nothing.
    browserErrors_.push_back({webViewGeneration_, title, message, result});
    if (!showingBrowserError_ && browserErrors_.size() == 1)
        PostMessageW(mainWindow_, kBrowserErrorMessage, 0, 0);
}

void Application::ShowNextBrowserError() {
    if (shuttingDown_ || showingBrowserError_ || windowModes_.IsHidden() ||
        windowModes_.IsImmersive() || IsIconic(mainWindow_) || GetForegroundWindow() != mainWindow_) return;
    while (!browserErrors_.empty()) {
        auto error = std::move(browserErrors_.front());
        browserErrors_.pop_front();
        if (error.generation != webViewGeneration_) continue;
        showingBrowserError_ = true;
        ShowError(error.title.c_str(), error.message.c_str(), error.result);
        showingBrowserError_ = false;
        if (!browserErrors_.empty()) PostMessageW(mainWindow_, kBrowserErrorMessage, 0, 0);
        return;
    }
}

void Application::QueuePageAction(int closeIndex, std::wstring url) {
    if (!navigation_.ReadyForPageEvents() || shuttingDown_ || recovery_.Pending()) return;
    pendingPageActions_.push_back({webViewGeneration_, navigation_.revision, tabRevision_, closeIndex, std::move(url)});
    if (!PostMessageW(mainWindow_, kDeferredNewTabMessage, 0, 0)) pendingPageActions_.pop_back();
}

void Application::ConfigureWebViewEvents() {
    if (!webView_) return;
    const auto generation = webViewGeneration_;
    if (webViewController_) {
        // Keep this synchronous WebView2 callback short. Move focus only
        // after the browser has returned from accelerator processing.
        webViewController_->add_AcceleratorKeyPressed(
            Callback<ICoreWebView2AcceleratorKeyPressedEventHandler>(
                [this, generation](ICoreWebView2Controller*, ICoreWebView2AcceleratorKeyPressedEventArgs* args) -> HRESULT {
                    if (!args || shuttingDown_ || generation != webViewGeneration_) return S_OK;
                    UINT key = 0;
                    COREWEBVIEW2_KEY_EVENT_KIND kind{};
                    if (SUCCEEDED(args->get_KeyEventKind(&kind)) && kind == COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN &&
                        SUCCEEDED(args->get_VirtualKey(&key))) {
                        const auto command = BrowserShortcut(key);
                        COREWEBVIEW2_PHYSICAL_KEY_STATUS status{};
                        if (command != BrowserCommand::None &&
                            ((SUCCEEDED(args->get_PhysicalKeyStatus(&status)) && status.WasKeyDown) ||
                             browserCommands_.Request(command, state_.currentTabIndex,
                                 static_cast<int>(state_.tabs.size()), tabRevision_, [this](UINT_PTR ticket) {
                                     return PostMessageW(mainWindow_, kBrowserCommandMessage, ticket, 0) != FALSE;
                                 })))
                            args->put_Handled(TRUE);
                    }
                    return S_OK;
                }).Get(), &acceleratorToken_);
    }
    webView_->add_NavigationStarting(
        Callback<ICoreWebView2NavigationStartingEventHandler>(
            [this, generation](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) -> HRESULT {
                if (shuttingDown_ || generation != webViewGeneration_) return S_OK;
#ifdef XIAOCHUANG_SMOKE_TEST
                smokeNavigationComplete_ = false;
#endif
                UINT64 navigationId = 0;
                BOOL redirected = FALSE, initiated = FALSE;
                wil::unique_cotaskmem_string uri;
                if (args) {
                    args->get_NavigationId(&navigationId);
                    args->get_IsRedirected(&redirected);
                    if (navigation_.awaitingStart) args->get_Uri(&uri);
                    else if (!redirected && recovery_.CheckingReplacement()) args->get_IsUserInitiated(&initiated);
                }
                const bool alreadyScheduled = (navigation_.awaitingStart || redirected) && healthDeadline_.due;
                if (!navigation_.Started(navigationId, redirected != FALSE,
                                          uri ? NavigationUrlKey(uri.get()) : std::wstring{})) {
                    logs_.Write("navigation.start.superseded", "id=" + std::to_string(navigationId));
                    return S_OK;
                }
                if (initiated) recovery_.Resume();
                hotkeys_.CancelActiveGesture();
                if (statsDeadline_.due || !videoSnapshot_.empty()) SetVideoSnapshot();
                webTyping_.Reset();
                inputGuard_.SetWebTyping(false);
                ++fullscreenSerial_;
                if (!alreadyScheduled) ScheduleHealthCheck();
                logs_.Write("navigation.start",
                    "generation=" + std::to_string(webViewGeneration_) +
                    " id=" + std::to_string(navigationId) +
                    " tab=" + std::to_string(state_.currentTabIndex));
                return S_OK;
            }).Get(), &navigationStartingToken_);
    webView_->add_ContentLoading(
        Callback<ICoreWebView2ContentLoadingEventHandler>(
            [this, generation](ICoreWebView2*, ICoreWebView2ContentLoadingEventArgs* args) -> HRESULT {
                if (shuttingDown_ || generation != webViewGeneration_) return S_OK;
                UINT64 navigationId = 0;
                if (args) args->get_NavigationId(&navigationId);
                logs_.Write("navigation.content_loading",
                    "generation=" + std::to_string(webViewGeneration_) +
                    " id=" + std::to_string(navigationId));
                if (!navigation_.Committed(navigationId)) return S_OK;
                EndContentWait();
                return S_OK;
            }).Get(), &contentLoadingToken_);
    webView_->add_NavigationCompleted(
        Callback<ICoreWebView2NavigationCompletedEventHandler>(
            [this, generation](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* args) -> HRESULT {
                if (shuttingDown_ || generation != webViewGeneration_) return S_OK;
                UINT64 navigationId = 0;
                BOOL succeeded = FALSE;
                COREWEBVIEW2_WEB_ERROR_STATUS errorStatus = COREWEBVIEW2_WEB_ERROR_STATUS_UNKNOWN;
                if (args) {
                    args->get_NavigationId(&navigationId);
                    args->get_IsSuccess(&succeeded);
                    if (!succeeded) args->get_WebErrorStatus(&errorStatus);
                }
                logs_.Write("navigation.completed",
                    "generation=" + std::to_string(webViewGeneration_) +
                    " id=" + std::to_string(navigationId) +
                    " success=" + std::to_string(succeeded ? 1 : 0) +
                    " web_error=" + std::to_string(static_cast<int>(errorStatus)));
                if (!navigation_.Committed(navigationId)) return S_OK;
                if (!succeeded && errorStatus == COREWEBVIEW2_WEB_ERROR_STATUS_OPERATION_CANCELED) {
                    EndContentWait();
                    return S_OK;
                }
#ifdef XIAOCHUANG_SMOKE_TEST
                smokeNavigationComplete_ = true;
#endif
                const NavigationStamp page{generation, navigation_.revision};
                EndContentWait();
                if (!page.Current(webViewGeneration_, navigation_)) return S_OK;
                wil::unique_cotaskmem_string source;
                if (webView_ && SUCCEEDED(webView_->get_Source(&source)) && source &&
                    page.Current(webViewGeneration_, navigation_))
                    UpdateCurrentTabUrl(source.get());
                wil::unique_cotaskmem_string title;
                if (webView_ && SUCCEEDED(webView_->get_DocumentTitle(&title)) && title &&
                    page.Current(webViewGeneration_, navigation_))
                    UpdateCurrentTabTitle(title.get());
                return S_OK;
            }).Get(), &navigationCompletedToken_);
    webView_->add_SourceChanged(
        Callback<ICoreWebView2SourceChangedEventHandler>(
            [this, generation](ICoreWebView2*, ICoreWebView2SourceChangedEventArgs* args) -> HRESULT {
                if (shuttingDown_ || generation != webViewGeneration_) return S_OK;
                BOOL newDocument = TRUE;
                if (args) args->get_IsNewDocument(&newDocument);
                if (newDocument && !navigation_.ReadyForPageEvents()) return S_OK;
                const NavigationStamp page{generation, navigation_.revision};
                wil::unique_cotaskmem_string source;
                if (!webView_ || FAILED(webView_->get_Source(&source)) || !source ||
                    !page.Current(webViewGeneration_, navigation_)) return S_OK;
                if (!navigation_.ReadyForPageEvents() &&
                    (newDocument || !navigation_.SameDocument(NavigationUrlKey(source.get())))) return S_OK;
                EndContentWait();
                if (page.Current(webViewGeneration_, navigation_))
                    UpdateCurrentTabUrl(source.get());
                return S_OK;
            }).Get(), &sourceChangedToken_);
    webView_->add_DocumentTitleChanged(
        Callback<ICoreWebView2DocumentTitleChangedEventHandler>(
            [this, generation](ICoreWebView2*, IUnknown*) -> HRESULT {
                if (shuttingDown_ || generation != webViewGeneration_) return S_OK;
                if (!navigation_.ReadyForPageEvents()) return S_OK;
                const NavigationStamp page{generation, navigation_.revision};
                wil::unique_cotaskmem_string title;
                if (webView_ && SUCCEEDED(webView_->get_DocumentTitle(&title)) && title &&
                    page.Current(webViewGeneration_, navigation_)) {
                    UpdateCurrentTabTitle(title.get());
                }
                return S_OK;
            }).Get(), &titleChangedToken_);
    webView_->add_WebMessageReceived(
        Callback<ICoreWebView2WebMessageReceivedEventHandler>(
            [this, generation](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* args) -> HRESULT {
                if (shuttingDown_ || generation != webViewGeneration_) return S_OK;
                HandleWebMessage(args, 0);
                return S_OK;
            }).Get(), &webMessageToken_);
    wil::com_ptr<ICoreWebView2_4> frames;
    if (SUCCEEDED(webView_->QueryInterface(IID_PPV_ARGS(frames.put())))) {
        const auto hr = frames->add_FrameCreated(
            Callback<ICoreWebView2FrameCreatedEventHandler>(
                [this, generation](ICoreWebView2*, ICoreWebView2FrameCreatedEventArgs* args) -> HRESULT {
                    ObserveWebFrame(args, generation);
                    return S_OK;
                }).Get(), &frameCreatedToken_);
        if (FAILED(hr)) logs_.Write("webview.frames.unavailable", "hr=" + std::to_string(hr));
    }
    const HRESULT fullscreenRegistration = webView_->add_ContainsFullScreenElementChanged(
        Callback<ICoreWebView2ContainsFullScreenElementChangedEventHandler>(
            [this, generation](ICoreWebView2*, IUnknown*) -> HRESULT {
                if (shuttingDown_ || generation != webViewGeneration_) return S_OK;
                QueueFullscreenUpdate();
                return S_OK;
            }).Get(), &fullscreenToken_);
    if (FAILED(fullscreenRegistration)) {
        QueueBrowserError(L"WebView2 全屏事件初始化失败",
                  L"网页仍可在小窗内容区全屏，但 Esc 恢复和自动比例调整可能不可用。",
                  fullscreenRegistration);
    }
    webView_->add_NewWindowRequested(
        Callback<ICoreWebView2NewWindowRequestedEventHandler>(
            [this, generation](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) -> HRESULT {
                if (shuttingDown_ || generation != webViewGeneration_) return S_OK;
                wil::unique_cotaskmem_string uri;
                if (args && SUCCEEDED(args->get_Uri(&uri)) && uri) {
                    args->put_Handled(TRUE);
                    if (IsSupportedWebNavigationUrl(uri.get())) {
                        QueuePageAction(-1, uri.get());
                    }
                }
                return S_OK;
            }).Get(), &newWindowToken_);
    webView_->add_WindowCloseRequested(
        Callback<ICoreWebView2WindowCloseRequestedEventHandler>(
            [this, generation](ICoreWebView2*, IUnknown*) -> HRESULT {
                if (shuttingDown_ || generation != webViewGeneration_) return S_OK;
                QueuePageAction(state_.currentTabIndex);
                return S_OK;
            }).Get(), &windowCloseToken_);
    wil::com_ptr<ICoreWebView2_4> webView4;
    if (webView_.try_query_to(&webView4) && webView4) {
        webView4->add_DownloadStarting(
            Callback<ICoreWebView2DownloadStartingEventHandler>(
                [this, generation](ICoreWebView2*, ICoreWebView2DownloadStartingEventArgs*) -> HRESULT {
                    if (shuttingDown_ || generation != webViewGeneration_) return S_OK;
                    EndContentWait();
                    return S_OK;
                }).Get(), &downloadToken_);
    }
    webView_->add_ProcessFailed(
        Callback<ICoreWebView2ProcessFailedEventHandler>(
            [this, generation](ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs* args) -> HRESULT {
                if (shuttingDown_ || generation != webViewGeneration_) return S_OK;
                COREWEBVIEW2_PROCESS_FAILED_KIND kind = COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED;
                if (args) args->get_ProcessFailedKind(&kind);
                HandleProcessFailure(kind);
                return S_OK;
            }).Get(), &processFailedToken_);
}

void Application::FinishInitialNavigation() {
    if (!webView_) return;
    LogRuntimeState();
    if (state_.tabs.empty()) {
        state_.tabs.push_back({SuggestedTitleForUrl(state_.settings.homeUrl), state_.settings.homeUrl});
    }
    state_.currentTabIndex = std::clamp(state_.currentTabIndex, 0,
        static_cast<int>(state_.tabs.size()) - 1);
    RebuildTabControl();
    NavigateTo(state_.tabs[static_cast<size_t>(state_.currentTabIndex)].url, NavigationOrigin::Bootstrap);
}

void Application::LogHostScale() {
    if (!webViewController_) return;
    wil::com_ptr<ICoreWebView2Controller3> controller;
    double scale = 0;
    const bool available = SUCCEEDED(webViewController_->QueryInterface(IID_PPV_ARGS(controller.put()))) &&
        SUCCEEDED(controller->get_RasterizationScale(&scale));
    logs_.Write("webview.host.scale", "dpi=" + std::to_string(GetDpiForWindow(mainWindow_)) +
        " raster=" + (available ? std::to_string(scale) : "unknown"));
}

void Application::NotifyWebViewPosition() {
    // A preceding bounds/visibility call can dispatch controller teardown.
    if (shuttingDown_) return;
    if (const auto current = webViewController_) current->NotifyParentWindowPositionChanged();
}

void Application::TrackControllerWrite(UINT_PTR timer, std::optional<HRESULT> result, bool completed) {
    if (completed && !result) return; // No write, or its controller was replaced.
    auto& retry = timer == kBoundsRetryTimerId ? boundsRetry_ : visibilityRetry_;
    if (completed && SUCCEEDED(*result)) {
        if (retry.Reset()) KillTimer(mainWindow_, timer);
        return;
    }
    if (shuttingDown_ || !mainWindow_ || recovery_.Pending()) return;
    if (timer == kBoundsRetryTimerId && (windowModes_.IsHidden() || minimized_)) return;
    const UINT delay = retry.Failed(GetTickCount64());
    if (!delay) return; // Coalesce repeated failures and cap per-drag logging.
    if (!completed) {
        logs_.Write("webview.update.deferred", "timer=" + std::to_string(timer) +
                    " retry_ms=" + std::to_string(delay));
    } else {
        logs_.Write(timer == kBoundsRetryTimerId ? "webview.bounds.failed" : "webview.visibility.failed",
                    "hr=" + std::to_string(*result) + " retry_ms=" + std::to_string(delay));
    }
    if (!SetTimer(mainWindow_, timer, delay, nullptr)) {
        retry.Reset();
        logs_.Write("webview.update.timer_failed", "timer=" + std::to_string(timer));
    }
}

void Application::SyncWebViewVisibility() {
    if (!webViewController_ || shuttingDown_) return;
    const bool visible = ShouldRenderWebView(windowModes_.IsHidden(), minimized_ || IsIconic(mainWindow_),
                                              state_.settings.backgroundMediaHotkeys);
    std::optional<HRESULT> lastResult;
    const bool completed = webViewVisible_.Update(visible, [this, &lastResult](bool target) {
        lastResult.reset();
        const auto controller = webViewController_;
        if (!controller || shuttingDown_) return false;
        const auto generation = webViewGeneration_;
        const HRESULT result = controller->put_IsVisible(target ? TRUE : FALSE);
        if (generation != webViewGeneration_) return false;
        lastResult = result;
        return SUCCEEDED(result);
    });
    TrackControllerWrite(kVisibilityRetryTimerId, lastResult, completed);
}

void Application::ResizeWebView(const RECT* knownClient) {
    if (!webViewController_ || !mainWindow_ || IsIconic(mainWindow_)) return;
    RECT client{};
    if (knownClient) client = *knownClient;
    else if (!GetClientRect(mainWindow_, &client)) return;
    if (IsRectEmpty(&client)) return;
    const RECT bounds = BrowserContentBounds(client, windowModes_.IsImmersive(),
                                             windowModes_.ContentBorder(), chromeHeight_);
    std::optional<HRESULT> lastResult;
    const bool completed = webViewBounds_.Update(bounds, [this, &lastResult](const RECT& target) {
        lastResult.reset();
        const auto controller = webViewController_;
        if (!controller || shuttingDown_ || minimized_) return false;
        const auto generation = webViewGeneration_;
        HRESULT result = controller->put_Bounds(target);
        if (generation != webViewGeneration_) return false;
#ifdef XC_VISUAL
        if (SUCCEEDED(result)) result = visualHost_.Resize(target);
        if (generation != webViewGeneration_) return false;
#endif
        lastResult = result;
        return SUCCEEDED(result);
    });
    TrackControllerWrite(kBoundsRetryTimerId, lastResult, completed);
}

void Application::ExecuteScript(const std::wstring& script) {
    if (webView_) webView_->ExecuteScript(script.c_str(), nullptr);
}

void Application::ExecuteMediaAction(HotkeyAction action, HotkeyGesture gesture) {
    // A hold-stop is cleanup rather than a new user action, so it must still
    // restore playback state if input protection becomes active mid-gesture.
    if (inputGuard_.IsTyping() && state_.settings.disableHotkeysOnTyping &&
        gesture != HotkeyGesture::HoldStop) return;
#ifdef XIAOCHUANG_SMOKE_TEST
    ++smokeHotkeyCounts_[HotkeyIndex(action)];
#endif
    if (action == HotkeyAction::ToggleHidden && gesture == HotkeyGesture::Trigger) {
        ToggleHidden();
        return;
    }
    if (action == HotkeyAction::Immersion && gesture == HotkeyGesture::Trigger) {
        if (!windowModes_.IsHidden()) ToggleImmersion();
        return;
    }
    if (!webView_) return;

    MediaCommand command = MediaCommand::TogglePlay;
    if (action == HotkeyAction::SeekBackward) {
        command = gesture == HotkeyGesture::HoldStart ? MediaCommand::HoldBackward
            : gesture == HotkeyGesture::HoldStop ? MediaCommand::StopHold : MediaCommand::SeekBackward;
    } else if (action == HotkeyAction::SeekForward) {
        command = gesture == HotkeyGesture::HoldStart ? MediaCommand::HoldForward
            : gesture == HotkeyGesture::HoldStop ? MediaCommand::StopHold : MediaCommand::SeekForward;
    } else if (action == HotkeyAction::Previous) command = MediaCommand::Previous;
    else if (action == HotkeyAction::Next) command = MediaCommand::Next;
    else if (action != HotkeyAction::PlayPause) return;
    ExecuteScript(MediaBridge::CommandScript(command, state_.settings.holdPlaybackRate));
}

void Application::LogRuntimeState() {
    logs_.Write("diagnostics.runtime",
        HostLogFields(hostConfigured_, webViewReady_, webViewVersion_, runtimeRenderMode_, state_.settings.renderMode) +
        " dpi=" + std::to_string(dpi_) + " mode=" + ModeLog(windowModes_.Mode()) +
        " hotkey_errors=" + std::to_string(hotkeys_.RegistrationErrors().size()) +
        " input_ready=" + std::to_string(inputGuardStarted_ ? 1 : 0) +
        " max_delay_ms=" + std::to_string(maximumHeartbeatDelay_));
}

void Application::LogFeedback(const wchar_t* message) {
    if (!settingsWindow_ || shuttingDown_ || !settingsControls_.diagnostics) return;
    KillTimer(settingsWindow_, kLogFeedbackTimerId);
    logFeedbackDeadline_.Cancel();
    if (message && IsWindowVisible(settingsWindow_) &&
        SetTimer(settingsWindow_, kLogFeedbackTimerId, 2400, nullptr)) {
        logFeedbackDeadline_.Arm(GetTickCount64(), 2400);
        SetTextIfChanged(settingsControls_.diagnostics, message);
    } else {
        SetTextIfChanged(settingsControls_.diagnostics, kLogMenuLabel);
    }
}

void Application::ShowLogMenu() {
    RECT button{};
    if (!settingsWindow_ || !GetWindowRect(settingsControls_.diagnostics, &button)) return;
    StopSettingsScroll();
    const HMENU menu = CreatePopupMenu();
    if (!menu) { OpenLogFolder(); return; }
    const bool pending = statsDeadline_.due != 0;
    const bool ready = webViewReady_ && webView_ && navigation_.ReadyForPageEvents();
    AppendMenuW(menu, MF_STRING, SettingsDiagnostics, L"打开日志文件夹");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (pending || !ready ? MF_GRAYED : 0), SettingsReadStats,
                pending ? L"正在读取视频统计…" : L"记录视频统计到日志");
    AppendMenuW(menu, MF_STRING | (pending ? MF_GRAYED : 0), SettingsCopyStats, L"复制诊断摘要");
    TPMPARAMS popup{sizeof(popup), button};
    const int command = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
                                         button.left, button.bottom, settingsWindow_, &popup);
    DestroyMenu(menu);
    if (!settingsWindow_ || !IsWindowVisible(settingsWindow_) || shuttingDown_) return;
    if (command == SettingsDiagnostics) OpenLogFolder();
    else if (command == SettingsReadStats) RequestMediaDiagnostics();
    else if (command == SettingsCopyStats) CopyStatusSummary();
}

void Application::SetVideoSnapshot(std::wstring value, std::string_view fields, const wchar_t* feedback) {
    ++statsSerial_;
    const bool pending = statsDeadline_.due != 0;
    if (pending && settingsWindow_) KillTimer(settingsWindow_, kStatsTimerId);
    statsDeadline_.Cancel();
    videoSnapshot_ = std::move(value);
    if (!fields.empty()) {
        const bool saved = logs_.Write("diagnostics.video", fields);
        LogFeedback(saved ? feedback : L"日志写入失败");
    } else if (pending) {
        logs_.Write("diagnostics.video", "result=canceled");
        LogFeedback(L"已取消记录");
    }
}

void Application::RequestMediaDiagnostics() {
    if (!settingsWindow_ || statsDeadline_.due) return;
    SetVideoSnapshot();
    if (!webViewReady_ || !webView_ || !navigation_.ReadyForPageEvents()) {
        LogFeedback(L"请稍后重试");
        return;
    }
    LogRuntimeState();
    const auto serial = statsSerial_;
    const auto generation = webViewGeneration_;
    const auto revision = navigation_.revision;
    if (!SetTimer(settingsWindow_, kStatsTimerId, 2500, nullptr)) {
        SetVideoSnapshot(L"未能读取视频统计", "result=timer_failed", L"读取失败");
        return;
    }
    statsDeadline_.Arm(GetTickCount64(), 2500);
    LogFeedback(nullptr);
    SetTextIfChanged(settingsControls_.diagnostics, L"正在记录…");
    const HRESULT hr = webView_->ExecuteScript(MediaBridge::DiagnosticScript().c_str(),
        Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
            [this, serial, generation, revision](HRESULT result, PCWSTR value) -> HRESULT {
                if (shuttingDown_ || serial != statsSerial_ || !settingsWindow_) return S_OK;
                if (generation != webViewGeneration_ || revision != navigation_.revision) {
                    SetVideoSnapshot();
                } else if (SUCCEEDED(result) && value && wcsnlen_s(value, 97) <= 96) {
                    auto report = ParseVideoReport(value);
                    const auto note = report.status == VideoReport::Status::Sample ? L"已写入日志" :
                        report.status == VideoReport::Status::NoVideo ? L"未检测到视频" : L"无法读取统计";
                    SetVideoSnapshot(std::move(report.text), report.fields, note);
                } else {
                    SetVideoSnapshot(L"无法读取视频统计", "result=read_failed", L"无法读取统计");
                }
                return S_OK;
            }).Get());
    if (FAILED(hr) && serial == statsSerial_)
        SetVideoSnapshot(L"无法提交统计请求", "result=submit_failed", L"请稍后重试");
}

void Application::CopyStatusSummary() {
    if (!settingsWindow_) return;
    LogRuntimeState();
    std::wstring report = BuildSystemDiagnostics(state_, webViewVersion_, windowModes_.Mode());
    report += L"宿主请求　";
    report += kHostLabel;
    report += hostConfigured_ ? L"　实际模式未确认" : L"　请求配置失败";
    report += webViewReady_ ? L"\r\n网页视图已就绪" : L"\r\n网页视图尚未就绪";
    report += runtimeRenderMode_ == RenderMode::SoftwareCompatibility ? L"　软件兼容配置\r\n" : L"　自动 GPU 配置\r\n";
    if (!videoSnapshot_.empty()) report += L"最近一次主页面视频统计　" + videoSnapshot_ + L"\r\n";
    report += L"主窗口 DPI　" + std::to_wstring(dpi_);
    report += hotkeysStarted_ ? L"\r\n热键管理已启动" : L"\r\n热键管理启动不完整";
    report += L"　冲突数 " + std::to_wstring(hotkeys_.RegistrationErrors().size());
    report += inputGuardStarted_ ? L"\r\n输入保护已启动　" : L"\r\n输入保护启动不完整　";
    report += inputGuard_.StatusText();
    report += L"\r\n最长心跳间隔 " + std::to_wstring(maximumHeartbeatDelay_) + L" ms\r\n";
    LogFeedback(CopyTextToClipboard(settingsWindow_, report) ? L"已复制摘要" : L"剪贴板忙");
}

void Application::HandleWebMessage(ICoreWebView2WebMessageReceivedEventArgs* args, UINT64 frame) {
    if (!args || !navigation_.ReadyForPageEvents()) return;
    wil::unique_cotaskmem_string value;
    if (FAILED(args->TryGetWebMessageAsString(&value)) || !value) return;
    const std::wstring_view message(value.get(), wcsnlen_s(value.get(), 13));
    if (message == L"MWB_TYPING:1" || message == L"MWB_TYPING:0")
        inputGuard_.SetWebTyping(webTyping_.Update(frame, message.back() == L'1'));
}

void Application::ObserveWebFrame(ICoreWebView2FrameCreatedEventArgs* args, UINT64 generation) {
    if (shuttingDown_ || generation != webViewGeneration_ || !args) return;
    wil::com_ptr<ICoreWebView2Frame> frame;
    wil::com_ptr<ICoreWebView2Frame2> messages;
    if (FAILED(args->get_Frame(frame.put())) || !frame ||
        FAILED(frame->QueryInterface(IID_PPV_ARGS(messages.put())))) return;
    const auto id = ++nextFrameId_;
    // The frame owns these handlers until destruction. Retaining a COM frame
    // in a handler or keeping a list of every frame would prolong its life.
    EventRegistrationToken token{};
    if (FAILED(frame->add_Destroyed(Callback<ICoreWebView2FrameDestroyedEventHandler>(
        [this, generation, id](ICoreWebView2Frame*, IUnknown*) -> HRESULT {
            if (!shuttingDown_ && generation == webViewGeneration_ && webTyping_.owner == id)
                inputGuard_.SetWebTyping(webTyping_.Update(id, false));
            return S_OK;
        }).Get(), &token))) return;
    messages->add_WebMessageReceived(Callback<ICoreWebView2FrameWebMessageReceivedEventHandler>(
        [this, generation, id](ICoreWebView2Frame*, ICoreWebView2WebMessageReceivedEventArgs* message) -> HRESULT {
            if (!shuttingDown_ && generation == webViewGeneration_) HandleWebMessage(message, id);
            return S_OK;
        }).Get(), &token);
    wil::com_ptr<ICoreWebView2Frame7> children;
    if (SUCCEEDED(frame->QueryInterface(IID_PPV_ARGS(children.put())))) {
        children->add_FrameCreated(Callback<ICoreWebView2FrameChildFrameCreatedEventHandler>(
            [this, generation](ICoreWebView2Frame*, ICoreWebView2FrameCreatedEventArgs* child) -> HRESULT {
                ObserveWebFrame(child, generation);
                return S_OK;
            }).Get(), &token);
    }
}

void Application::QueueFullscreenUpdate() {
    // Coalesce event bursts. Query the current state after the callback returns
    // and never resize the HWND from an ExecuteScript completion handler.
    if (!webView_ || shuttingDown_) return;
    ++fullscreenSerial_;
    pendingVideoFit_.reset();
    if (!fullscreenMessagePending_)
        fullscreenMessagePending_ = PostMessageW(mainWindow_, kFullscreenChangedMessage,
                                                  static_cast<WPARAM>(webViewGeneration_), 0) != FALSE;
}

void Application::HandleWebFullscreenChanged() {
    if (!webView_ || shuttingDown_) return;
    const auto serial = fullscreenSerial_;
    BOOL fullscreen = FALSE;
    if (FAILED(webView_->get_ContainsFullScreenElement(&fullscreen)) ||
        serial != fullscreenSerial_ || !webView_) return;
    if (!fullscreen) {
        if (windowModes_.IsWebFullscreen()) {
            windowModes_.LeaveWebFullscreen();
            LogWindowState("window.fullscreen.exit");
        }
        hotkeys_.SetImmersiveWebFullscreen(false);
        return;
    }
    if (!windowModes_.IsWebFullscreen()) {
        windowModes_.EnterWebFullscreen();
        LogWindowState("window.fullscreen.enter");
    }
    hotkeys_.SetImmersiveWebFullscreen(windowModes_.IsImmersive());
    if (!state_.settings.autoFitVideoFullscreen || windowDragActive_) return;
    const auto hr = webView_->ExecuteScript(MediaBridge::FullscreenAspectScript(),
        Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
            [this, serial](HRESULT result, PCWSTR value) -> HRESULT {
                if (FAILED(result) || !value || shuttingDown_ ||
                    !IsCurrentFullscreenFit(serial, fullscreenSerial_, windowModes_.IsWebFullscreen(),
                                            state_.settings.autoFitVideoFullscreen)) return S_OK;
                wchar_t* end = nullptr;
                const double aspect = wcstod(value, &end);
                if (end == value || *end || !(aspect > 0.1 && aspect < 10.0)) {
                    logs_.Write("window.fullscreen.aspect_unavailable");
                    return S_OK;
                }
                pendingVideoFit_ = PendingVideoFit{serial, aspect};
                if (!PostMessageW(mainWindow_, kApplyFullscreenFitMessage, 0, 0)) pendingVideoFit_.reset();
                return S_OK;
            }).Get());
    if (FAILED(hr)) logs_.Write("window.fullscreen.aspect_failed", "hr=" + std::to_string(hr));
}

void Application::ApplyPendingFullscreenFit() {
    if (!pendingVideoFit_ || shuttingDown_) return;
    const auto fit = *pendingVideoFit_;
    const auto action = fit.Next(fullscreenSerial_, windowModes_.IsWebFullscreen(),
        state_.settings.autoFitVideoFullscreen, windowModes_.Mode(),
        minimized_ || IsIconic(mainWindow_), windowDragActive_);
    if (action == PendingVideoFit::Action::Wait) return;
    pendingVideoFit_.reset();
    if (action == PendingVideoFit::Action::Apply) {
        windowModes_.FitWebFullscreenAspect(fit.aspect);
        LogWindowState("window.fullscreen.fit", "aspect=" + std::to_string(fit.aspect));
    }
}

void Application::HandleProcessFailure(COREWEBVIEW2_PROCESS_FAILED_KIND kind) {
    logs_.Write("webview.process_failed",
        "kind=" + std::to_string(static_cast<int>(kind)) +
        " generation=" + std::to_string(webViewGeneration_));
    // GPU and utility processes restart in the runtime. An isolated iframe
    // crash or transient unresponsiveness should not tear down a healthy video.
    if (kind == COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_UNRESPONSIVE ||
        kind == COREWEBVIEW2_PROCESS_FAILED_KIND_FRAME_RENDER_PROCESS_EXITED) {
        if (!healthDeadline_.due && !contentProbePending_) ScheduleHealthCheck();
        return;
    }
    if (kind != COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED &&
        kind != COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_EXITED) return;
    hotkeys_.CancelActiveGesture();
    webTyping_.Reset();
    inputGuard_.SetWebTyping(false);
    EndContentWait();
    if (kind == COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_EXITED) {
        logs_.Write("webview.process_failed.reload_requested");
        if (webView_ && SUCCEEDED(webView_->Reload())) {
            ScheduleHealthCheck();
            return;
        }
        logs_.Write("webview.process_failed.reload_failed");
    }
    RequestWebViewRecovery();
}

void Application::RequestWebViewRecovery(WebViewRecovery::Cause cause) {
    if (shuttingDown_ || !mainWindow_) return;
    const bool posted = recovery_.Request(cause, [this](UINT_PTR ticket) {
        return PostMessageW(mainWindow_, kRecreateWebViewMessage, static_cast<WPARAM>(webViewGeneration_),
                            static_cast<LPARAM>(ticket)) != FALSE;
    });
    logs_.Write("webview.recovery.queued",
        "posted=" + std::to_string(posted ? 1 : 0) +
        " generation=" + std::to_string(webViewGeneration_));
}

void Application::CancelHealthCheck() {
    recovery_.CancelTimeout();
    if (!healthDeadline_.due && !probeDeadline_.due && !contentProbePending_) return;
    if (mainWindow_ && healthDeadline_.due) KillTimer(mainWindow_, kContentHealthTimerId);
    if (mainWindow_ && probeDeadline_.due) KillTimer(mainWindow_, kContentProbeTimerId);
    healthDeadline_.Cancel();
    probeDeadline_.Cancel();
    contentProbePending_ = false;
    ++contentProbeSerial_;
}

void Application::ScheduleHealthCheck(UINT retryDelay) {
    CancelHealthCheck();
    if (!webView_ || !mainWindow_ || shuttingDown_ || recovery_.Pending() ||
        windowModes_.IsHidden() || IsIconic(mainWindow_)) return;
    const UINT delay = retryDelay ? retryDelay : static_cast<UINT>(state_.settings.blankPageCheckSeconds * 1000);
    healthDeadline_.Arm(GetTickCount64(), delay);
    if (!SetTimer(mainWindow_, kContentHealthTimerId, delay, nullptr)) {
        healthDeadline_.Cancel();
        logs_.Write("webview.health.timer_failed");
    }
}

void Application::ProbeWebViewResponsiveness() {
    if (shuttingDown_ || !webView_ || windowModes_.IsHidden() || IsIconic(mainWindow_) ||
        contentProbePending_ || recovery_.Pending()) return;
    const ULONGLONG now = GetTickCount64();
    // The cooldown limits rebuilding, not checking the new page for a response.
    const UINT64 generation = webViewGeneration_;
    const UINT64 serial = ++contentProbeSerial_;
    contentProbePending_ = true;
    logs_.Write("webview.probe.start",
        "generation=" + std::to_string(generation) +
        " serial=" + std::to_string(serial));
    if (!SetTimer(mainWindow_, kContentProbeTimerId, 2000, nullptr)) {
        logs_.Write("webview.probe.timer_failed");
        contentProbePending_ = false;
        return;
    }
    probeDeadline_.Arm(now, 2000);
    const HRESULT hr = webView_->ExecuteScript(L"0",
        Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
            [this, generation, serial](HRESULT result, PCWSTR) -> HRESULT {
                if (!shuttingDown_ && generation == webViewGeneration_ &&
                    serial == contentProbeSerial_ && contentProbePending_ &&
                    SUCCEEDED(result)) {
                    recovery_.Resume();
                    logs_.Write("webview.probe.ok",
                        "generation=" + std::to_string(generation) +
                        " serial=" + std::to_string(serial));
                    contentProbePending_ = false;
                    ++contentProbeSerial_;
                    probeDeadline_.Cancel();
                    if (mainWindow_) KillTimer(mainWindow_, kContentProbeTimerId);
                }
                return S_OK;
            }).Get());
    // A synchronous COM failure still gives the timeout path a chance to
    // recreate the renderer; do not turn transient errors into a UI dialog.
    if (FAILED(hr)) {
        logs_.Write("webview.probe.submit_failed",
            "hr=" + std::to_string(static_cast<unsigned long>(hr)));
    }
}

void Application::RecreateWebView() {
    if (shuttingDown_) return;
    logs_.Write("webview.recovery.begin",
        "generation=" + std::to_string(webViewGeneration_));
    hotkeys_.CancelActiveGesture();
    inputGuard_.SetWebTyping(false);
    webTyping_.Reset();
    windowModes_.LeaveWebFullscreen();
    hotkeys_.SetImmersiveWebFullscreen(false);
    CloseWebView();
    InvalidateRect(mainWindow_, nullptr, TRUE);
    InitializeWebView();
}

void Application::CloseWebView() {
    recovery_.ClearQueue();
    logs_.Write("webview.close", "generation=" + std::to_string(webViewGeneration_));
#ifdef XIAOCHUANG_SMOKE_TEST
    smokeNavigationComplete_ = false;
#endif
    ++webViewGeneration_;
    ++fullscreenSerial_;
    fullscreenMessagePending_ = false;
    pendingVideoFit_.reset();
    navigation_ = {};
    SetVideoSnapshot();
    pendingPageActions_.clear();
    browserCommands_.Cancel();
    browserErrors_.clear();
    CancelHealthCheck();
    if (tabLoad_.End() && mainWindow_) KillTimer(mainWindow_, kContentWaitTimerId);
    webZoom_.Detach();
#ifdef XC_VISUAL
    visualHost_.Reset();
#endif
    if (webViewController_) {
        webViewController_->remove_AcceleratorKeyPressed(acceleratorToken_);
        acceleratorToken_ = {};
        webViewController_->Close();
    }
    webView_.reset();
    webViewController_.reset();
    if (boundsRetry_.Reset()) KillTimer(mainWindow_, kBoundsRetryTimerId);
    if (visibilityRetry_.Reset()) KillTimer(mainWindow_, kVisibilityRetryTimerId);
    webViewVisible_.Reset();
    webViewBounds_.Reset();
    webViewEnvironment_.reset();
    webViewReady_ = false;
}

void Application::CreateNewTab(const std::wstring& url, const std::wstring& title, bool activate) {
    const std::wstring targetUrl = url.empty() ? state_.settings.homeUrl : url;
    lastClosed_.replacement.clear();
    const std::wstring targetTitle = IsPlaceholderTabTitle(title)
        ? SuggestedTitleForUrl(targetUrl) : title;
    state_.tabs.push_back({targetTitle, targetUrl});
    logs_.Write("tabs.created", "count=" + std::to_string(state_.tabs.size()) +
        " activate=" + std::to_string(activate ? 1 : 0));
    RebuildTabControl();
    if (activate) ActivateTab(static_cast<int>(state_.tabs.size()) - 1);
    SaveConfiguration();
}

void Application::CloseTab(int index) {
    if (index < 0 || index >= static_cast<int>(state_.tabs.size())) return;
    logs_.Write("tabs.close_requested", "index=" + std::to_string(index) +
        " count=" + std::to_string(state_.tabs.size()));
    lastClosed_.Capture(state_.tabs, state_.currentTabIndex, index, -1, state_.settings.homeUrl);
    const bool closingCurrent = index == state_.currentTabIndex;
    if (state_.tabs.size() == 1) {
        state_.tabs[0] = {SuggestedTitleForUrl(state_.settings.homeUrl), state_.settings.homeUrl};
        state_.currentTabIndex = 0;
    } else {
        state_.tabs.erase(state_.tabs.begin() + index);
        if (state_.currentTabIndex >= static_cast<int>(state_.tabs.size())) {
            state_.currentTabIndex = static_cast<int>(state_.tabs.size()) - 1;
        } else if (index < state_.currentTabIndex) {
            --state_.currentTabIndex;
        }
    }
    RebuildTabControl();
    if (closingCurrent) ActivateTab(state_.currentTabIndex);
    SaveConfiguration();
}

void Application::CloseOtherTabs(int index) {
    if (index < 0 || index >= static_cast<int>(state_.tabs.size())) return;
    if (state_.tabs.size() <= 1) return;
    lastClosed_.Capture(state_.tabs, state_.currentTabIndex, -1, index, state_.settings.homeUrl);
    const bool wasCurrent = index == state_.currentTabIndex;
    TabData kept = state_.tabs[static_cast<size_t>(index)];
    state_.tabs.assign(1, std::move(kept));
    state_.currentTabIndex = 0;
    RebuildTabControl();
    if (!wasCurrent) ActivateTab(0);
    SaveConfiguration();
}

void Application::CloseAllTabs() {
    lastClosed_.Capture(state_.tabs, state_.currentTabIndex, -1, -1, state_.settings.homeUrl);
    state_.tabs.assign(1, TabData{SuggestedTitleForUrl(state_.settings.homeUrl),
                                  state_.settings.homeUrl});
    state_.currentTabIndex = 0;
    RebuildTabControl();
    ActivateTab(0);
    SaveConfiguration();
}

void Application::ReopenTabs() {
    if (lastClosed_.entries.empty()) return;
    const bool reopenActive = std::any_of(lastClosed_.entries.begin(), lastClosed_.entries.end(),
        [this](const auto& entry) { return entry.position == lastClosed_.preferred; });
    const int active = lastClosed_.Restore(state_.tabs, state_.currentTabIndex);
    state_.currentTabIndex = active;
    RebuildTabControl();
    if (reopenActive) ActivateTab(active);
    SaveConfiguration();
}

void Application::SwitchTab(int index) {
    if (index == state_.currentTabIndex || index < 0 || index >= static_cast<int>(state_.tabs.size())) return;
    const bool recorded = sessionWriter_.Remember(index);
    ActivateTab(index);
    // Don't block every Ctrl+Tab on an atomic file replacement. Timers
    // never capture a tab index or a stale snapshot of the configuration.
    if (shuttingDown_) return;
    if (!recorded) { SaveConfiguration(); return; }
    const UINT delay = tabSelectionSave_.Schedule(GetTickCount64());
    if (windowDragActive_) return;
    if (!delay || !SetTimer(mainWindow_, kTabSelectionSaveTimerId, delay, nullptr)) SaveConfiguration(true);
}

void Application::ActivateTab(int index) {
    if (index < 0 || index >= static_cast<int>(state_.tabs.size())) return;
    logs_.Write("tabs.switch", "index=" + std::to_string(index) +
        " count=" + std::to_string(state_.tabs.size()));
    if (index != state_.currentTabIndex) ++tabRevision_;
    state_.currentTabIndex = index;
    const auto selection = tabRevision_;
    SyncTabStrip();
    SyncAddress(true);
    RefreshWindowCaption();
    UpdateBookmarkStar();
    if (shuttingDown_ || selection != tabRevision_) return;
    if (webViewReady_) NavigateTo(CurrentUrl(), NavigationOrigin::TabSwitch);
    else recovery_.Resume(); // During bootstrap, the model already points at the user's new page.
}

void Application::UpdateCurrentTabTitle(const std::wstring& title) {
    if (state_.currentTabIndex < 0 || state_.currentTabIndex >= static_cast<int>(state_.tabs.size())) return;
    TabData& tab = state_.tabs[static_cast<size_t>(state_.currentTabIndex)];
    const std::wstring resolvedTitle = title.empty() ? SuggestedTitleForUrl(tab.url) : title;
    if (!tab.url.empty() && !IsPlaceholderTabTitle(resolvedTitle)) {
        knownPageTitles_[NormalizeComparableUrl(tab.url)] = resolvedTitle;
    }
    if (tab.title == resolvedTitle) return;
    tab.title = resolvedTitle;
    TCITEMW item{};
    item.mask = TCIF_TEXT;
    std::wstring display = FormatTabTitle(resolvedTitle);
    item.pszText = display.data();
    const int slot = state_.currentTabIndex - firstTab_;
    if (slot >= 0 && slot < layout_.slots) TabCtrl_SetItem(tabControl_, slot, &item);
    else tabItemsDirty_ = true;
    RefreshWindowCaption();
}

void Application::RefreshWindowCaption() {
    const auto title = CurrentTitle();
    const auto prefix = configError_ ? L"【配置未保存】" : L"";
    SetTextIfChanged(mainWindow_, prefix + (title.empty() ? std::wstring(L"小窗浏览器") : title + L" - 小窗浏览器"));
    SetTextIfChanged(settingsWindow_, configError_ ? L"设置 · 配置未保存，请检查 config.ini 和目录写入权限" :
                                                    L"设置 · 小窗浏览器");
}

void Application::UpdateCurrentTabUrl(const std::wstring& url) {
    if (url.empty() || state_.currentTabIndex < 0 ||
        state_.currentTabIndex >= static_cast<int>(state_.tabs.size())) return;
    if (!lastClosed_.replacement.empty()) {
        if (NormalizeComparableUrl(lastClosed_.replacement) != NormalizeComparableUrl(url))
            lastClosed_.replacement.clear();
        else lastClosed_.replacement = url;
    }
    auto& current = state_.tabs[static_cast<size_t>(state_.currentTabIndex)].url;
    const bool changed = current != url;
    if (changed) {
        current = url;
        if (statsDeadline_.due || !videoSnapshot_.empty()) SetVideoSnapshot();
    }
    SyncAddress(false);
    if (changed) UpdateBookmarkStar();
}

void Application::RebuildTabControl() {
    ++tabRevision_;
    if (!state_.tabs.empty())
        state_.currentTabIndex = std::clamp(state_.currentTabIndex, 0, static_cast<int>(state_.tabs.size()) - 1);
    tabItemsDirty_ = true;
    LayoutMainControls();
}

void Application::SyncTabStrip() {
    if (!tabControl_ || !layout_.slots || state_.tabs.empty() || syncingTabs_) return;
    const int count = static_cast<int>(state_.tabs.size());
    const int slots = std::min(layout_.slots, count);
    const int start = FirstVisibleTab(count, state_.currentTabIndex, slots, firstTab_);
    const int selected = state_.currentTabIndex - start;
    const int existing = TabCtrl_GetItemCount(tabControl_);
    const bool refresh = tabItemsDirty_ || firstTab_ != start;
    const bool selectionOnly = !refresh && existing == slots;
    const int previous = selectionOnly ? TabCtrl_GetCurSel(tabControl_) : -1;
    if (selectionOnly && previous == selected) return;
    const auto measure = [&]() -> TabSelectionRects {
        TabSelectionRects r;
        if (previous < 0 || !TabCtrl_GetItemRect(tabControl_, previous, &r.previous) ||
            !TabCtrl_GetItemRect(tabControl_, selected, &r.next)) return {};
        return r;
    };
    const auto before = measure();
    syncingTabs_ = true;
    firstTab_ = start;
    if (!selectionOnly) {
        if (hints_ && hotTabSlot_ >= 0) SendMessageW(hints_, TTM_POP, 0, 0);
        hotTabSlot_ = -1;
        hotTabClose_ = false;
        // Crossing a width threshold normally only changes the tail. Keep
        // the common items, including selection, in the native tab control.
        bool ok = true;
        for (int i = existing - 1; i >= slots; --i)
            if (!TabCtrl_DeleteItem(tabControl_, i)) ok = false;
        for (int slot = refresh ? 0 : existing; slot < slots; ++slot) {
            TCITEMW item{};
            item.mask = TCIF_TEXT;
            std::wstring text = FormatTabTitle(state_.tabs[static_cast<size_t>(start + slot)].title);
            item.pszText = text.data();
            if (slot < existing) {
                if (!TabCtrl_SetItem(tabControl_, slot, &item)) ok = false;
            } else if (TabCtrl_InsertItem(tabControl_, slot, &item) < 0) {
                ok = false;
                break;
            }
        }
        tabItemsDirty_ = !ok;
    }
    if (selectionOnly || TabCtrl_GetCurSel(tabControl_) != selected) TabCtrl_SetCurSel(tabControl_, selected);
    syncingTabs_ = false;
    if (selectionOnly && before.Stable(measure())) {
        InvalidateRect(tabControl_, &before.previous, FALSE);
        InvalidateRect(tabControl_, &before.next, FALSE);
    } else {
        InvalidateRect(tabControl_, nullptr, FALSE);
    }
}

void Application::ShowTabList(HWND anchor, bool compact) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    if (compact) {
        AppendMenuW(menu, MF_STRING, Settings, L"设置…");
        AppendMenuW(menu, MF_STRING, Presets, L"场景预设…");
        AppendMenuW(menu, MF_STRING, Bookmarks, L"书签…");
        AppendMenuW(menu, MF_STRING, Star, WindowText(starButton_) == L"★" ? L"移除当前书签" : L"收藏当前网页");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, kCloseCurrentTabCommand, L"关闭当前标签页\tCtrl+W");
        AppendMenuW(menu, MF_STRING | (state_.tabs.size() <= 1 ? MF_GRAYED : 0),
                    kCloseOtherTabsCommand, L"关闭其他标签页");
        AppendMenuW(menu, MF_STRING, kCloseAllTabsCommand, L"关闭全部标签页");
        AppendMenuW(menu, MF_STRING | (lastClosed_.entries.empty() ? MF_GRAYED : 0),
                    kReopenTabsCommand, L"撤销上次关闭\tCtrl+Shift+T");
        AppendMenuW(menu, MF_STRING, kRepairWebViewCommand, L"重建网页视图");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    }
    for (size_t i = 0; i < state_.tabs.size(); ++i) {
        const auto& tab = state_.tabs[i];
        const auto title = std::to_wstring(i + 1) + L"   " + MenuTitle(FormatTabTitle(tab.title));
        const UINT flags = static_cast<int>(i) == state_.currentTabIndex ? MF_CHECKED : MF_UNCHECKED;
        AppendMenuW(menu, MF_STRING | flags, kSwitchTabBase + static_cast<UINT>(i), title.c_str());
    }
    RECT button{};
    GetWindowRect(anchor, &button);
    const auto revision = tabRevision_;
    const UINT command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTALIGN | TPM_RIGHTBUTTON,
                                        button.right, button.bottom + Scale(2), 0, mainWindow_, nullptr);
    DestroyMenu(menu);
    if (!command || shuttingDown_ || revision != tabRevision_) return;
    if (command >= kSwitchTabBase) {
        const int index = static_cast<int>(command - kSwitchTabBase);
        if (index != state_.currentTabIndex) SwitchTab(index);
    } else if (command == kCloseCurrentTabCommand) CloseTab(state_.currentTabIndex);
    else if (command == kCloseOtherTabsCommand) CloseOtherTabs(state_.currentTabIndex);
    else if (command == kCloseAllTabsCommand) CloseAllTabs();
    else if (command == kReopenTabsCommand) ReopenTabs();
    else if (command == kRepairWebViewCommand) {
        logs_.Write("webview.recovery.manual_requested");
        RequestWebViewRecovery();
    }
    else PostMessageW(mainWindow_, WM_COMMAND, command, 0);
}

std::wstring Application::SuggestedTitleForUrl(const std::wstring& url) const {
    const std::wstring key = NormalizeComparableUrl(url);
    const auto known = knownPageTitles_.find(key);
    if (known != knownPageTitles_.end() && !IsPlaceholderTabTitle(known->second)) {
        return known->second;
    }
    for (const TabData& tab : state_.tabs) {
        if (NormalizeComparableUrl(tab.url) == key && !IsPlaceholderTabTitle(tab.title)) {
            return tab.title;
        }
    }
    if (_wcsicmp(url.c_str(), L"about:blank") == 0) return L"空白页";
    const size_t scheme = url.find(L"://");
    if (scheme != std::wstring::npos) {
        const size_t hostStart = scheme + 3;
        const size_t hostEnd = url.find_first_of(L"/?#", hostStart);
        const std::wstring host = url.substr(hostStart, hostEnd - hostStart);
        if (!host.empty()) return host;
    }
    return L"正在加载…";
}

void Application::HandleTabMouseDown(LPARAM lParam) {
    POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    MapWindowPoints(mainWindow_, tabControl_, &point, 1);
    TCHITTESTINFO hit{};
    hit.pt = point;
    const int slot = TabCtrl_HitTest(tabControl_, &hit);
    if (slot < 0) return;
    const int index = firstTab_ + slot;
    RECT item{};
    if (!TabCtrl_GetItemRect(tabControl_, slot, &item)) return;
    const auto parts = CalculateTabParts(item, dpi_, index == state_.currentTabIndex);
    if (PtInRect(&parts.close, point)) {
        PostMessageW(mainWindow_, kCloseTabMessage, static_cast<WPARAM>(index), static_cast<LPARAM>(tabRevision_));
    } else if (index != state_.currentTabIndex) {
        SwitchTab(index);
    }
}

void Application::ShowTabContextMenu(POINT screenPoint) {
    POINT clientPoint = screenPoint;
    ScreenToClient(tabControl_, &clientPoint);
    TCHITTESTINFO hit{};
    hit.pt = clientPoint;
    const int slot = TabCtrl_HitTest(tabControl_, &hit);
    const int index = slot < 0 ? state_.currentTabIndex : firstTab_ + slot;

    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING, kCloseCurrentTabCommand,
                index == state_.currentTabIndex ? L"关闭此标签页\tCtrl+W" : L"关闭此标签页");
    AppendMenuW(menu, MF_STRING | (state_.tabs.size() <= 1 ? MF_GRAYED : 0),
                kCloseOtherTabsCommand, L"关闭其他标签页");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kCloseAllTabsCommand, L"关闭全部标签页");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (lastClosed_.entries.empty() ? MF_GRAYED : 0),
                kReopenTabsCommand, L"撤销上次关闭\tCtrl+Shift+T");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kRepairWebViewCommand, L"网页白屏 / 无法操作？重建网页视图");
    const auto revision = tabRevision_;
    SetForegroundWindow(mainWindow_);
    const UINT command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON,
                                        screenPoint.x, screenPoint.y, 0, mainWindow_, nullptr);
    DestroyMenu(menu);
    if (shuttingDown_ || tabRevision_ != revision) return;
    if (command == kCloseCurrentTabCommand) CloseTab(index);
    else if (command == kReopenTabsCommand) ReopenTabs();
    else if (command == kCloseOtherTabsCommand) CloseOtherTabs(index);
    else if (command == kCloseAllTabsCommand) CloseAllTabs();
    else if (command == kRepairWebViewCommand) {
        logs_.Write("webview.recovery.manual_requested");
        RequestWebViewRecovery();
    }
    PostMessageW(mainWindow_, WM_NULL, 0, 0);
}

std::wstring Application::CurrentUrl() const {
    if (state_.currentTabIndex < 0 || state_.currentTabIndex >= static_cast<int>(state_.tabs.size())) return {};
    return state_.tabs[static_cast<size_t>(state_.currentTabIndex)].url;
}

std::wstring Application::CurrentTitle() const {
    if (state_.currentTabIndex < 0 || state_.currentTabIndex >= static_cast<int>(state_.tabs.size())) return {};
    return state_.tabs[static_cast<size_t>(state_.currentTabIndex)].title;
}

BrowserCommand Application::BrowserShortcut(UINT key) const {
    if (!(GetKeyState(VK_CONTROL) & 0x8000) || (GetKeyState(VK_MENU) & 0x8000) ||
        (GetKeyState(VK_LWIN) & 0x8000) || (GetKeyState(VK_RWIN) & 0x8000) ||
        composingAddress_ || !IsWindowVisible(addressEdit_) || GetForegroundWindow() != mainWindow_)
        return BrowserCommand::None;
    const UINT mods = MOD_CONTROL | ((GetKeyState(VK_SHIFT) & 0x8000) ? MOD_SHIFT : 0);
    return LocalBrowserCommand(key, mods, state_.hotkeys);
}

void Application::RunBrowserCommand(BrowserCommand command) {
    const int count = static_cast<int>(state_.tabs.size());
    switch (command) {
    case BrowserCommand::Address: FocusAddress(); break;
    case BrowserCommand::NewTab:
        CreateNewTab(state_.settings.homeUrl, L"新标签页", true);
        FocusAddress();
        break;
    case BrowserCommand::CloseTab: CloseTab(state_.currentTabIndex); break;
    case BrowserCommand::Reopen: ReopenTabs(); break;
    case BrowserCommand::Next:
    case BrowserCommand::Previous:
        if (count > 1) SwitchTab(BrowserCommandQueue::Step(command, state_.currentTabIndex, count));
        break;
    default: break;
    }
}

void Application::FocusAddress() {
    if (!IsWindowVisible(addressEdit_) || windowModes_.IsImmersive() || composingAddress_) return;
    SetFocus(addressEdit_);
    SendMessageW(addressEdit_, EM_SETSEL, 0, -1);
}

void Application::SyncAddress(bool force) {
    if (!addressEdit_ || (!force && (editingAddress_ || composingAddress_))) return;
    editingAddress_ = false;
    const std::wstring url = CurrentUrl();
    if (WindowText(addressEdit_) == url) return;
    syncingAddress_ = true;
    SetWindowTextW(addressEdit_, url.c_str());
    syncingAddress_ = false;
}

void Application::ReturnToPage() {
    if (GetForegroundWindow() != mainWindow_ || windowModes_.IsHidden() || windowModes_.IsImmersive()) return;
    if (!webViewController_ ||
        FAILED(webViewController_->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC)))
        SetFocus(mainWindow_);
}

void Application::NavigateAddressBar() {
    if (composingAddress_) return;
    const auto input = TrimWhitespace(WindowText(addressEdit_));
    if (input.empty()) SyncAddress(true);
    else if (!NavigateTo(input)) {
        FocusAddress();
        return;
    }
    ReturnToPage();
}

void Application::UpdateBookmarkStar() {
    const bool exists = bookmarkIndex_.Find(CurrentUrl()) >= 0;
    const wchar_t* text = exists ? L"★" : L"☆";
    if (WindowText(starButton_) != text) SetWindowTextW(starButton_, text);
}

void Application::ToggleCurrentBookmark() {
    const std::wstring url = CurrentUrl();
    if (url.empty()) return;
    const int removed = bookmarkIndex_.Find(url);
    if (removed < 0) {
        state_.bookmarks.push_back({CurrentTitle().empty() ? url : CurrentTitle(), url});
    } else {
        state_.bookmarks.erase(state_.bookmarks.begin() + removed);
    }
    bookmarkIndex_.Rebuild(state_.bookmarks);
    if (removed >= 0) {
        const bool clear = selectedBookmark_ == removed;
        selectedBookmark_ = SelectionAfterRemoval(selectedBookmark_, removed);
        if (clear && bookmarkWindow_) {
            SetTextIfChanged(bookmarkControls_.title, L"");
            SetTextIfChanged(bookmarkControls_.url, L"");
        }
    }
    UpdateBookmarkStar();
    RebuildBookmarkList();
    SaveConfiguration();
}

void Application::ShowBookmarkMenu() {
    constexpr UINT kBookmarkCommandBase = 50000;
    constexpr UINT kManageBookmarksCommand = kBookmarkCommandBase - 1;
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING, kManageBookmarksCommand, L"管理书签…");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    if (state_.bookmarks.empty()) {
        AppendMenuW(menu, MF_STRING | MF_DISABLED, 0, L"暂无书签");
    } else {
        const std::wstring current = NormalizeComparableUrl(CurrentUrl());
        for (size_t index = 0; index < state_.bookmarks.size(); ++index) {
            std::wstring title = state_.bookmarks[index].title.empty()
                ? state_.bookmarks[index].url : state_.bookmarks[index].title;
            title = MenuTitle(title);
            UINT flags = MF_STRING;
            if (NormalizeComparableUrl(state_.bookmarks[index].url) == current) flags |= MF_CHECKED;
            AppendMenuW(menu, flags, kBookmarkCommandBase + static_cast<UINT>(index), title.c_str());
        }
    }
    RECT button{};
    GetWindowRect(layout_.compact ? moreButton_ : bookmarkButton_, &button);
    SetForegroundWindow(mainWindow_);
    const UINT command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN |
        TPM_RIGHTBUTTON, button.left, button.bottom + Scale(2), 0, mainWindow_, nullptr);
    DestroyMenu(menu);
    if (command >= kBookmarkCommandBase && command < kBookmarkCommandBase + state_.bookmarks.size()) {
        NavigateTo(state_.bookmarks[static_cast<size_t>(command - kBookmarkCommandBase)].url);
    } else if (command == kManageBookmarksCommand) {
        ShowBookmarkWindow();
    }
}

bool Application::NavigateTo(const std::wstring& url, NavigationOrigin origin) {
    const std::wstring normalized = NormalizeInputUrl(url);
    if (!IsSupportedWebNavigationUrl(normalized)) {
        logs_.Write("navigation.invalid_address");
        QueueBrowserError(L"无法打开地址", L"请检查网址是否完整。支持 http、https、file 和 about:blank。");
        return false;
    }
    ++fullscreenSerial_;
    if (origin != NavigationOrigin::Bootstrap) recovery_.Resume();
    CancelHealthCheck();
    const auto view = webView_;
    const bool ready = view && webViewReady_;
    if (ready) navigation_.Requested(NavigationUrlKey(normalized));
    const NavigationStamp request{webViewGeneration_, navigation_.revision};
    const auto superseded = [&] { return shuttingDown_ || !request.Current(webViewGeneration_, navigation_); };
    if (origin != NavigationOrigin::TabSwitch || !ready) EndContentWait();
    if (superseded()) return true;
    if (statsDeadline_.due || !videoSnapshot_.empty()) SetVideoSnapshot();
    logs_.Write("navigation.requested",
        "generation=" + std::to_string(webViewGeneration_) +
        " tab=" + std::to_string(state_.currentTabIndex) +
        " check_seconds=" + std::to_string(state_.settings.blankPageCheckSeconds) +
        " ready=" + std::to_string(webViewReady_ ? 1 : 0));
    // During bootstrap the model is authoritative. FinishInitialNavigation
    // will open the latest tab after the bridge has been registered.
    if (ready) {
        if (origin == NavigationOrigin::TabSwitch) {
            if (windowModes_.IsWebFullscreen()) {
                ExecuteScript(L"if(document.fullscreenElement) document.exitFullscreen();");
                if (superseded()) return true;
                windowModes_.LeaveWebFullscreen();
                if (superseded()) return true;
                hotkeys_.SetImmersiveWebFullscreen(false);
            }
            // Navigate replaces the pending navigation itself. Calling Stop first can
            // race its completion events against the new tab's navigation.
            BeginContentWait();
        }
        if (superseded()) return true;
        ScheduleHealthCheck();
        const HRESULT result = view->Navigate(normalized.c_str());
        // A nested request owns the address, loading stripe and health check
        // even if this earlier call returned a synchronous failure.
        if (superseded()) return true;
        if (FAILED(result)) {
            navigation_.ClearPending();
            CancelHealthCheck();
            logs_.Write("navigation.submit_failed",
                "hr=" + std::to_string(static_cast<unsigned long>(result)));
            EndContentWait();
            if (superseded()) return true;
            QueueBrowserError(L"导航失败", L"无法打开该地址。", result);
            return false;
        }
    }
    // Retain the previous tab URL and the editable draft if Navigate rejects
    // the request synchronously. Esc can then restore the actual page.
    if (origin != NavigationOrigin::Bootstrap) editingAddress_ = false;
    UpdateCurrentTabUrl(normalized);
    return true;
}

void Application::BeginContentWait() {
    // Resetting the existing timer keeps a pending tab switch visible. Never
    // hide the shared WebView or clear the stripe between two requests.
    const UINT delay = static_cast<UINT>(state_.settings.blankPageCheckSeconds * 1000);
    const auto now = GetTickCount64();
    if (!SetTimer(mainWindow_, kContentWaitTimerId, delay, nullptr)) {
        EndContentWait();
        return;
    }
    if (tabLoad_.Begin(now, delay)) InvalidateLoadingIndicator();
}

void Application::EndContentWait() {
    if (!tabLoad_.End()) return;
    if (mainWindow_) KillTimer(mainWindow_, kContentWaitTimerId);
    logs_.Write("navigation.wait_ended",
        "generation=" + std::to_string(webViewGeneration_));
    InvalidateLoadingIndicator();
    SyncWebViewVisibility();
}

void Application::InvalidateLoadingIndicator() {
    if (!mainWindow_ || windowModes_.IsImmersive()) return;
    RECT indicator{};
    if (!GetClientRect(mainWindow_, &indicator)) return;
    indicator.top = chromeHeight_ - Scale(2);
    indicator.bottom = chromeHeight_;
    InvalidateRect(mainWindow_, &indicator, FALSE);
}

void Application::ToggleHidden() {
    SetHidden(!windowModes_.IsHidden());
}

void Application::SetHidden(bool hidden) {
    if (hidden == windowModes_.IsHidden()) return;
    hotkeys_.CancelActiveGesture();
#ifdef XC_VISUAL
    if (hidden) visualHost_.CancelInput();
#endif
    LogWindowState("window.visibility.before", "target_hidden=" + std::to_string(hidden ? 1 : 0));
    if (hidden && state_.settings.autoPauseOnHide) {
        ExecuteScript(MediaBridge::CommandScript(MediaCommand::Pause));
    }
    if (hidden) {
        CancelHealthCheck();
        if (boundsRetry_.Reset()) KillTimer(mainWindow_, kBoundsRetryTimerId);
    } else webViewBounds_.Reset();
    windowModes_.SetHidden(hidden);
    if (hidden) SyncWebViewVisibility();
    else {
        minimized_ = IsIconic(mainWindow_) != FALSE;
        ApplyPendingFullscreenFit();
        recovery_.Resume();
        ScheduleHealthCheck();
    }
    state_.windowHidden = hidden;
    LogWindowState("window.visibility.changed", "hidden=" + std::to_string(hidden ? 1 : 0));
    if (!hidden) {
        ResizeWebView();
        SyncWebViewVisibility();
        NotifyWebViewPosition();
        RedrawWindow(mainWindow_, nullptr, nullptr, RDW_INVALIDATE | RDW_FRAME);
    }
    RefreshHotkeys();
}

void Application::ToggleImmersion() {
    hotkeys_.CancelActiveGesture();
    const WindowMode priorMode = windowModes_.Mode();
    LogWindowState("window.mode.before", "action=immersion");
    const bool entering = !windowModes_.IsImmersive();
    KillTimer(mainWindow_, kReturnFocusTimer);
    focusDeadline_ = 0;
#ifdef XC_VISUAL
    visualHost_.CancelInput();
#endif
    windowModes_.ToggleImmersion();
    ApplyPendingFullscreenFit();
    LogWindowState("window.mode.changed",
        "action=immersion from=" + std::string(ModeLog(priorMode)));
    state_.immersionActive = windowModes_.IsImmersive();
    hotkeys_.SetImmersiveWebFullscreen(
        windowModes_.IsImmersive() && windowModes_.IsWebFullscreen());
    if (entering && windowModes_.IsImmersive()) {
        focusDeadline_ = GetTickCount64() + 800;
        TransferFocusAwayFromApplication();
        // Entering immersion removes activation from the host. Re-evaluate the
        // input guard now so a formerly focused address bar cannot leave the
        // immersion/show hotkeys unregistered until the fallback timer fires.
        inputGuard_.Refresh();
    }
}

void Application::TransferFocusAwayFromApplication() {
    if (!mainWindow_ || windowModes_.IsHidden() || !windowModes_.IsImmersive()) return;
    const auto ownsForeground = [this] {
        return GetForegroundWindow() == mainWindow_;
    };
    if (!ownsForeground()) return;
    for (int key : {VK_LBUTTON, VK_RBUTTON, VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2}) {
        if (GetAsyncKeyState(key) & 0x8000) {
            SetTimer(mainWindow_, kReturnFocusTimer, 25, nullptr);
            return;
        }
    }
    focusDeadline_ = 0;
    if (HWND target = inputGuard_.PreviousForeground()) {
        if (ownsForeground() && SetForegroundWindow(target)) {
            logs_.Write("focus.return", "source=previous");
            return;
        }
    }
    HWND candidate = GetWindow(mainWindow_, GW_HWNDNEXT);
    for (int count = 0; candidate && count < 512; ++count) {
        if (!ownsForeground()) return;
        if (!GetWindow(candidate, GW_OWNER) && InputGuard::EligibleForeground(candidate) &&
            ownsForeground() && SetForegroundWindow(candidate)) {
            logs_.Write("focus.return", "source=fallback");
            return;
        }
        candidate = GetWindow(candidate, GW_HWNDNEXT);
    }
    if (ownsForeground()) SetFocus(nullptr);
}

void Application::MinimizeWindow() {
    if (state_.settings.useSystemTray && trayIconAdded_) SetHidden(true);
    else ShowWindow(mainWindow_, SW_MINIMIZE);
}

void Application::RefreshHotkeys() {
    const bool suppressed = captureAction_.has_value() ||
        (state_.settings.disableHotkeysOnTyping && inputGuard_.IsTyping());
    hotkeys_.Refresh(windowModes_.IsHidden(), state_.settings.backgroundMediaHotkeys, suppressed);
    if (hotkeys_.RegistrationErrors().empty()) {
        KillTimer(mainWindow_, kHotkeyRegistrationRetryTimerId);
        currentHotkeyErrorSignature_.clear();
        hotkeyErrorFirstSeenAt_ = 0;
        lastShownHotkeyErrorSignature_.clear();
        return;
    }
    std::wstring signature;
    for (const std::wstring& error : hotkeys_.RegistrationErrors()) signature += error + L"\n";
    const ULONGLONG now = GetTickCount64();
    if (signature != currentHotkeyErrorSignature_) {
        currentHotkeyErrorSignature_ = signature;
        hotkeyErrorFirstSeenAt_ = now;
        SetTimer(mainWindow_, kHotkeyRegistrationRetryTimerId, 500, nullptr);
        return;
    }
    if (now - hotkeyErrorFirstSeenAt_ < 900) {
        SetTimer(mainWindow_, kHotkeyRegistrationRetryTimerId, 500, nullptr);
        return;
    }
    if (signature != lastShownHotkeyErrorSignature_) {
        lastShownHotkeyErrorSignature_ = std::move(signature);
        PostMessageW(mainWindow_, kShowRegistrationErrors, 0, 0);
    }
}

void Application::ShowHotkeyErrors() {
    if (hotkeys_.RegistrationErrors().empty()) return;
    std::wstring message = L"以下全局热键已被其他程序占用：\n\n";
    for (const std::wstring& error : hotkeys_.RegistrationErrors()) message += L"• " + error + L"\n";
    message += L"\n可在“设置 → 快捷键”中重新指定。";
    MessageBoxW(settingsWindow_ ? settingsWindow_ : mainWindow_, message.c_str(),
                L"热键冲突", MB_OK | MB_ICONWARNING);
}

void Application::AddTrayIcon() {
    if (trayIconAdded_ || !mainWindow_) return;
    trayData_ = {};
    trayData_.cbSize = sizeof(trayData_);
    trayData_.hWnd = mainWindow_;
    trayData_.uID = kTrayIconId;
    trayData_.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    trayData_.uCallbackMessage = kTrayMessage;
    trayData_.hIcon = smallIcon_ ? smallIcon_ : largeIcon_;
    wcscpy_s(trayData_.szTip, L"小窗浏览器 v1.5.2-test.4");
    trayIconAdded_ = Shell_NotifyIconW(NIM_ADD, &trayData_) != FALSE;
    if (trayIconAdded_) {
        trayData_.uVersion = NOTIFYICON_VERSION_4;
        if (!Shell_NotifyIconW(NIM_SETVERSION, &trayData_)) trayData_.uVersion = 0;
    }
}

void Application::RemoveTrayIcon() {
    if (!trayIconAdded_) return;
    Shell_NotifyIconW(NIM_DELETE, &trayData_);
    trayIconAdded_ = false;
}

void Application::RefreshTrayMode() {
    if (state_.settings.useSystemTray) AddTrayIcon(); else RemoveTrayIcon();
    // Keep the taskbar button until the notification area accepts the icon.
    windowModes_.SetSystemTray(state_.settings.useSystemTray && trayIconAdded_);
    if (state_.settings.useSystemTray && !trayIconAdded_ && trayRetries_ < 5) {
        ++trayRetries_;
        SetTimer(mainWindow_, kTrayRetryTimerId, 1000, nullptr);
        logs_.Write("tray.retry", "attempt=" + std::to_string(trayRetries_));
    } else {
        KillTimer(mainWindow_, kTrayRetryTimerId);
        if (trayIconAdded_ || !state_.settings.useSystemTray) trayRetries_ = 0;
    }
}

void Application::ShowTrayMenu() {
    POINT point{};
    GetCursorPos(&point);
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING, 1, L"打开小窗");
    if (windowModes_.IsImmersive()) AppendMenuW(menu, MF_STRING, 4, L"退出沉浸模式");
    AppendMenuW(menu, MF_STRING, 2, L"设置");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 3, L"退出程序");
    SetForegroundWindow(mainWindow_);
    const UINT command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON,
                                        point.x, point.y, 0, mainWindow_, nullptr);
    DestroyMenu(menu);
    if (command == 1) RestoreFromUserAction();
    else if (command == 2) { RestoreFromUserAction(); ShowSettingsWindow(); }
    else if (command == 3) SendMessageW(mainWindow_, WM_CLOSE, 0, 0);
    else if (command == 4) { ToggleImmersion(); RestoreFromUserAction(); }
    PostMessageW(mainWindow_, WM_NULL, 0, 0);
}

void Application::RestoreFromUserAction() {
    const bool wasHidden = windowModes_.IsHidden();
    if (wasHidden) SetHidden(false);
    if (windowModes_.IsImmersive()) {
        if (!wasHidden) windowModes_.ReassertTopmost();
        return;
    }
    if (IsIconic(mainWindow_)) ShowWindow(mainWindow_, SW_RESTORE);
    else if (!IsWindowVisible(mainWindow_)) ShowWindow(mainWindow_, SW_SHOW);
    if (!wasHidden) windowModes_.ReassertTopmost();
    SetForegroundWindow(mainWindow_);
    if (wasHidden) return; // SetHidden already synchronized and invalidated the view.
    ResizeWebView();
    SyncWebViewVisibility();
    NotifyWebViewPosition();
    RedrawWindow(mainWindow_, nullptr, nullptr, RDW_INVALIDATE | RDW_FRAME);
}

void Application::OpenLogFolder() {
    if (!logs_.EnsureDirectory()) {
        MessageBoxW(settingsWindow_ ? settingsWindow_ : mainWindow_,
                    L"无法创建日志文件夹。请检查小窗所在文件夹是否具有写入权限。",
                    L"日志不可用", MB_OK | MB_ICONWARNING);
        return;
    }
    logs_.Write("logs.folder.opened");
    const auto dir = logs_.Directory().wstring();
    const HINSTANCE opened = ShellExecuteW(
        settingsWindow_ ? settingsWindow_ : mainWindow_,
        L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(opened) <= 32) {
        MessageBoxW(settingsWindow_ ? settingsWindow_ : mainWindow_,
                    L"无法打开日志文件夹。请手动打开程序目录下的 logs 文件夹。",
                    L"打开失败", MB_OK | MB_ICONWARNING);
    }
}

namespace {
constexpr DWORD kSupportStyle = WS_POPUP | WS_CAPTION | WS_SYSMENU;

RECT SupportBounds(const RECT& anchor, UINT dpi) {
    RECT frame{0, 0, MulDiv(SupportCodes::Width, dpi, 96), MulDiv(SupportCodes::Height, dpi, 96)};
    AdjustWindowRectExForDpi(&frame, kSupportStyle, FALSE, WS_EX_TOOLWINDOW, dpi);
    LONG width = frame.right - frame.left, height = frame.bottom - frame.top;
    LONG x = anchor.left + (anchor.right - anchor.left - width) / 2;
    LONG y = anchor.top + (anchor.bottom - anchor.top - height) / 2;
    MONITORINFO monitor{sizeof(monitor)};
    if (GetMonitorInfoW(MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST), &monitor)) {
        const RECT& work = monitor.rcWork;
        width = std::min(width, work.right - work.left);
        height = std::min(height, work.bottom - work.top);
        x = std::clamp(x, work.left, work.right - width);
        y = std::clamp(y, work.top, work.bottom - height);
    }
    return {x, y, x + width, y + height};
}
} // namespace

void Application::ShowSupportWindow() {
    if (!settingsWindow_) return;
    StopSettingsScroll();
    if (!supportWindow_) {
        RECT owner{};
        GetWindowRect(settingsWindow_, &owner);
        const RECT r = SupportBounds(owner, GetDpiForWindow(settingsWindow_));
        supportWindow_ = CreateWindowExW(WS_EX_TOOLWINDOW, kSupportWindowClass, L"赞赏小窗浏览器",
            kSupportStyle, r.left, r.top, r.right - r.left, r.bottom - r.top,
            settingsWindow_, nullptr, instance_, this);
        if (!supportWindow_) {
            MessageBoxW(settingsWindow_, L"无法打开赞赏窗口，请从 GitHub 主页查看。", L"小窗浏览器",
                        MB_OK | MB_ICONINFORMATION);
            return;
        }
        theme_.ApplyWindowTheme(supportWindow_);
    }
    ShowWindow(supportWindow_, SW_SHOWNORMAL);
    SetForegroundWindow(supportWindow_);
}

LRESULT CALLBACK Application::SupportWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* app = reinterpret_cast<Application*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        app = static_cast<Application*>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    }
    if (!app) return DefWindowProcW(window, message, wParam, lParam);
    switch (message) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(window, &ps);
        RECT r{};
        GetClientRect(window, &r);
        const auto font = app->FontForDpi(GetDpiForWindow(window), true);
        app->supportCodes_.Draw(app->instance_, app->theme_, dc, r.right, r.bottom, font);
        EndPaint(window, &ps);
        return 0;
    }
    case WM_DPICHANGED: {
        const RECT r = SupportBounds(*reinterpret_cast<const RECT*>(lParam), HIWORD(wParam));
        SetWindowPos(window, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        InvalidateRect(window, nullptr, FALSE);
        return 0;
    }
    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE) { DestroyWindow(window); return 0; }
        break;
    case WM_NCDESTROY:
        app->supportWindow_ = nullptr;
        app->supportCodes_ = {};
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        break;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

void Application::ShowSettingsWindow() {
    if (windowModes_.IsHidden()) SetHidden(false);
    if (!settingsWindow_) {
        // Buffer the native settings tree only, never the WebView host.
        settingsWindow_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_COMPOSITED, kSettingsWindowClass,
            L"设置 · 小窗浏览器", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_VSCROLL |
            WS_THICKFRAME | WS_CLIPCHILDREN,
            CW_USEDEFAULT, CW_USEDEFAULT, Scale(720), Scale(700), mainWindow_, nullptr, instance_, this);
        if (!settingsWindow_) return;
        CenterOwnedWindow(settingsWindow_, Scale(720), Scale(700));
    }
    RefreshWindowCaption();
    if (!IsWindowVisible(settingsWindow_)) RefreshSettingsControls();
    LogFeedback(nullptr);
    ShowWindow(settingsWindow_, SW_SHOWNORMAL);
    BringWindowToTop(settingsWindow_);
    SetForegroundWindow(settingsWindow_);
}

bool Application::CreateSettingsControls(HWND owner) {
    settingsWindow_ = owner;
    settingsView_ = {};
    settingsAnchor_ = {};
    settingsLayout_ = {};
    settingsWheel_ = {};
    settingsItems_.clear();
    selectedSection_ = 0;
    ReadWheelOptions();
    settingsBaseDpi_ = settingsLayoutDpi_ = dpi_;
    const wchar_t* links[] = {L"常规", L"沉浸", L"快捷键", L"性能与外观", L"日志"};
    for (int i = 0; i < static_cast<int>(settingsLinks_.size()); ++i)
        settingsLinks_[i] = CreateThemedButton(owner, links[i], SettingsJumpBase + i);
    settingsPanel_ = CreateWindowExW(0, L"STATIC", L"",
        WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | SS_OWNERDRAW | SS_NOTIFY,
        0, 0, 0, 0, owner, reinterpret_cast<HMENU>(static_cast<INT_PTR>(SettingsJumpPanel)), instance_, nullptr);

    // Keep the navigation strip outside the clipped viewport. The two
    // WS_EX_CONTROLPARENT levels remain transparent to dialog tab traversal.
    auto surface = [&](HWND parent, int id) {
        return CreateWindowExW(WS_EX_CONTROLPARENT, kSettingsSurfaceClass, L"",
            WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
            0, 0, 0, 0, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance_, this);
    };
    settingsClip_ = surface(owner, SettingsClip);
    if (!settingsClip_) return false;
    settingsSheet_ = surface(settingsClip_, SettingsSheet);
    if (!settingsSheet_) return false;
    const HWND window = settingsSheet_;
    int section = 0;
    const int left = Scale(24);
    const int labelWidth = Scale(150);
    const int fieldX = left + labelWidth;
    const int fieldWidth = Scale(490);
    const int row = Scale(38);
    int y = Scale(18);
    auto heading = [&](const wchar_t* text) {
        settingsSections_[section++] = y - Scale(12);
        HWND label = CreateLabel(window, text);
        MoveWindow(label, left, y, Scale(640), Scale(28), FALSE);
        SetControlFont(label, titleFont_);
        y += Scale(34);
    };
    const auto label = [&](const wchar_t* text, int atY) {
        HWND control = CreateLabel(window, text);
        MoveWindow(control, left, atY + Scale(5), labelWidth - Scale(10), Scale(24), FALSE);
        return control;
    };
    const auto checkbox = [&](const wchar_t* text, int id, int atY) {
        HWND control = CreateWindowExW(0, L"BUTTON", text,
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
            fieldX, atY, fieldWidth, Scale(28), window,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance_, nullptr);
        SetControlFont(control);
        return control;
    };
    const auto edit = [&](int id, int atY, int width) {
        HWND control = CreateWindowExW(0, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
            fieldX, atY, width, Scale(28), window,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance_, nullptr);
        SetControlFont(control);
        if (id != SettingsHome) SendMessageW(control, EM_SETLIMITTEXT, 10, 0);
        SendMessageW(control, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(Scale(5), Scale(4)));
        return control;
    };
    const auto combo = [&](int id, int atY, int width) {
        HWND control = CreateWindowExW(0, WC_COMBOBOXW, L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
            fieldX, atY, width, Scale(220), window,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance_, nullptr);
        SetControlFont(control);
        return control;
    };

    heading(L"常规");
    label(L"主页地址", y);
    settingsControls_.home = edit(SettingsHome, y, fieldWidth);
    y += row;
    settingsControls_.tray = checkbox(L"最小化时隐藏到系统托盘", SettingsTray, y);
    y += Scale(30);
    settingsControls_.autoPause = checkbox(L"隐藏窗口时自动暂停视频", SettingsAutoPause, y);
    y += Scale(30);
    settingsControls_.fixedZoom = checkbox(L"固定网页缩放比例", SettingsFixedZoom, y);
    y += Scale(30);
    label(L"网页缩放（%）", y);
    settingsControls_.zoomPercent = edit(SettingsZoomPercent, y, Scale(90));
    HWND zoomNote = CreateLabel(window, L"25–500%，默认 100%");
    MoveWindow(zoomNote, fieldX + Scale(102), y + Scale(4), Scale(390), Scale(26), FALSE);
    y += row;
    HWND zoomRefreshNote = CreateLabel(window, L"取消固定后，手动刷新网页即可恢复自由缩放。播放不会中断。");
    MoveWindow(zoomRefreshNote, left, y, Scale(650), Scale(28), FALSE);
    y += Scale(32);
    // This adjusts when a *one-shot* white-screen health check starts.
    // The check never blindly refreshes a slowly loading page.
    label(L"白屏检测等待", y);
    settingsControls_.blankPageCheck = edit(SettingsBlankPageCheck, y, Scale(90));
    HWND blankCheckUnit = CreateLabel(window, L"秒");
    MoveWindow(blankCheckUnit, fieldX + Scale(102), y + Scale(4),
               Scale(42), Scale(24), FALSE);
    y += row;
    HWND blankCheckNote = CreateLabel(window,
        L"3–30 秒，默认 5 秒。只在网页响应异常时尝试恢复。");
    MoveWindow(blankCheckNote, left, y, Scale(650), Scale(28), FALSE);
    y += Scale(34);
    settingsControls_.autoFitFullscreen = checkbox(
        L"网页视频全屏时自动按画面比例调整小窗大小", SettingsAutoFitFullscreen, y);
    y += Scale(30);
    settingsControls_.lockFullscreenAspect = checkbox(
        L"全屏后锁定画面比例（拖动边缘时等比缩放）",
        SettingsLockFullscreenAspect, y);
    y += Scale(30);
    settingsControls_.maximizedTopDrag = checkbox(
        L"小窗全屏时拖动顶部空白可还原并移动（关闭后仅按钮可退出）",
        SettingsMaximizedTopDrag, y);
    y += Scale(42);

    heading(L"沉浸");
    label(L"挖孔半径（像素）", y);
    settingsControls_.radius = edit(SettingsRadius, y, Scale(130));
    HWND radiusNote = CreateLabel(window, L"0–4000 像素，设为 0 关闭圆孔");
    MoveWindow(radiusNote, fieldX + Scale(140), y + Scale(4), Scale(340), Scale(24), FALSE);
    y += row;
    // Keep the input aligned with other settings. The localized label must
    // fit the common label column; show its unit next to the value instead.
    label(L"挖孔刷新间隔", y);
    settingsControls_.holeRefresh = edit(SettingsHoleRefresh, y, Scale(130));
    HWND refreshUnit = CreateLabel(window, L"ms");
    MoveWindow(refreshUnit, fieldX + Scale(140), y + Scale(5),
               Scale(50), Scale(24), FALSE);
    y += row;
    // A full-width, dedicated row prevents localization/DPI wrapping from
    // overlapping the next setting (the old inline 380px label was too narrow).
    HWND refreshNote = CreateLabel(window,
        L"10–100 毫秒，默认 15 毫秒。间隔越短，挖孔跟随越快，开销越高。");
    MoveWindow(refreshNote, left, y, Scale(650), Scale(28), FALSE);
    y += Scale(34);
    label(L"吸附距离", y);
    settingsControls_.snap = edit(SettingsSnap, y, Scale(130));
    HWND snapNote = CreateLabel(window, L"0–200 像素，拖动时按 Ctrl 暂停吸附");
    MoveWindow(snapNote, fieldX + Scale(140), y + Scale(4), Scale(350), Scale(24), FALSE);
    y += row;
    label(L"沉浸模式", y);
    settingsControls_.style = combo(SettingsStyle, y, Scale(230));
    SendMessageW(settingsControls_.style, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"鼠标圆形挖孔"));
    SendMessageW(settingsControls_.style, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"整体透明（移入淡化）"));
    settingsControls_.hoverLabel = CreateLabel(window, L"移入不透明度");
    MoveWindow(settingsControls_.hoverLabel, fieldX + Scale(240), y + Scale(4), Scale(106), Scale(24), FALSE);
    settingsControls_.hoverEdit = edit(SettingsHoverOpacity, y, Scale(72));
    MoveWindow(settingsControls_.hoverEdit, fieldX + Scale(350), y, Scale(72), Scale(28), FALSE);
    settingsControls_.hoverPercent = CreateLabel(window, L"%");
    MoveWindow(settingsControls_.hoverPercent, fieldX + Scale(428), y + Scale(4), Scale(30), Scale(24), FALSE);
    y += row;
    fadeGap_ = {y, y, false};
    settingsControls_.opacityLabel = label(L"平时不透明度", y);
    settingsControls_.opacitySlider = CreateWindowExW(0, TRACKBAR_CLASSW, L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | TBS_HORZ | TBS_AUTOTICKS,
        fieldX, y, Scale(330), Scale(32), window,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(SettingsOpacitySlider)), instance_, nullptr);
    SendMessageW(settingsControls_.opacitySlider, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
    SendMessageW(settingsControls_.opacitySlider, TBM_SETTICFREQ, 10, 0);
    settingsControls_.opacityEdit = edit(SettingsOpacityEdit, y, Scale(72));
    MoveWindow(settingsControls_.opacityEdit, fieldX + Scale(350), y, Scale(72), Scale(28), FALSE);
    settingsControls_.opacityPercent = CreateLabel(window, L"%");
    MoveWindow(settingsControls_.opacityPercent, fieldX + Scale(428), y + Scale(4), Scale(30), Scale(24), FALSE);
    y += row;
    settingsControls_.fadeNote = CreateLabel(window, L"移入设为 0% 可完全隐藏。移入后不会比平时更亮。");
    MoveWindow(settingsControls_.fadeNote, left, y - Scale(2), Scale(650), Scale(26), FALSE);
    y += Scale(30);
    fadeGap_.bottom = y;
    settingsControls_.typing = checkbox(L"输入文字时暂停全部全局热键", SettingsTyping, y);
    y += Scale(30);
    settingsControls_.backgroundMedia = checkbox(L"窗口隐藏时仍允许全部媒体热键", SettingsBackgroundMedia, y);
    y += Scale(44);

    heading(L"快捷键　点击后按下新组合，Esc 取消");
    const auto defaults = DefaultHotkeys();
    for (size_t index = 0; index < kHotkeyCount; ++index) {
        label(defaults[index].displayName.c_str(), y);
        settingsControls_.hotkeys[index] = CreateThemedButton(
            window, L"", SettingsHotkeyBase + static_cast<int>(index));
        MoveWindow(settingsControls_.hotkeys[index], fieldX, y, Scale(270), Scale(29), FALSE);
        settingsControls_.hotkeyEnabled[index] = CreateWindowExW(0, L"BUTTON", L"启用",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
            fieldX + Scale(286), y, Scale(100), Scale(29), window,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(
                SettingsHotkeyEnabledBase + static_cast<int>(index))), instance_, nullptr);
        SetControlFont(settingsControls_.hotkeyEnabled[index]);
        y += Scale(33);
    }
    y += Scale(12);

    heading(L"性能与外观");
    label(L"长按快进倍速", y);
    settingsControls_.holdRate = combo(SettingsHoldRate, y, Scale(150));
    for (int rate = 2; rate <= 5; ++rate) {
        const std::wstring text = std::to_wstring(rate) + L"×";
        SendMessageW(settingsControls_.holdRate, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text.c_str()));
    }
    y += row;
    label(L"网页渲染模式", y);
    settingsControls_.renderMode = combo(SettingsRenderMode, y, Scale(260));
    SendMessageW(settingsControls_.renderMode, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"自动 GPU（推荐）"));
    SendMessageW(settingsControls_.renderMode, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"软件兼容模式"));
    auto restartNote = CreateLabel(window, L"重启小窗后生效");
    MoveWindow(restartNote, fieldX + Scale(272), y + Scale(5), Scale(212), Scale(24), FALSE);
    y += row;
    label(L"界面主题", y);
    settingsControls_.theme = combo(SettingsTheme, y, Scale(220));
    SendMessageW(settingsControls_.theme, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"跟随系统"));
    SendMessageW(settingsControls_.theme, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"浅色"));
    SendMessageW(settingsControls_.theme, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"深色"));
    y += Scale(40);
    heading(L"日志与支持");
    settingsControls_.logAutoClean = checkbox(
        L"自动清理旧日志", SettingsLogAutoClean, y);
    y += row;
    label(L"日志保留时间", y);
    settingsControls_.logRetention = combo(SettingsLogRetention, y, Scale(150));
    for (const int days : {3, 7, 30}) {
        const std::wstring text = std::to_wstring(days) + L" 天";
        SendMessageW(settingsControls_.logRetention, CB_ADDSTRING, 0,
                     reinterpret_cast<LPARAM>(text.c_str()));
    }
    y += row;
    const HWND logNote = CreateLabel(window, L"日志仅保存在本机，不记录网址、网页标题或输入内容。");
    MoveWindow(logNote, left, y, Scale(642), Scale(26), FALSE);
    y += Scale(34);
    const auto action = [&](const wchar_t* text, int id, int x, int width) {
        const HWND button = CreateThemedButton(window, text, id);
        MoveWindow(button, left + Scale(x), y, Scale(width), Scale(34), FALSE);
        return button;
    };
    settingsControls_.diagnostics = action(kLogMenuLabel, SettingsDiagnostics, 0, 172);
    action(L"关于 v1.5.2", SettingsAbout, 182, 140);
    action(L"GitHub 主页", SettingsRepository, 332, 172);
    action(L"赞赏", SettingsSupport, 514, 128);
    y += Scale(58);

    // Store the full sheet geometry once, before folding or scaling any row.
    settingsBaseHeight_ = y;
    const auto& c = settingsControls_;
    const std::array fadeOnly{c.hoverLabel, c.hoverEdit, c.hoverPercent, c.opacityLabel,
                              c.opacitySlider, c.opacityEdit, c.opacityPercent, c.fadeNote};
    for (HWND child = GetWindow(window, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
        RECT r{};
        GetWindowRect(child, &r);
        MapWindowPoints(nullptr, window, reinterpret_cast<POINT*>(&r), 2);
        wchar_t type[32]{};
        GetClassNameW(child, type, static_cast<int>(std::size(type)));
        const bool comboBox = _wcsicmp(type, WC_COMBOBOXW) == 0;
        const bool title = reinterpret_cast<HFONT>(SendMessageW(child, WM_GETFONT, 0, 0)) == titleFont_;
        const bool fade = std::find(fadeOnly.begin(), fadeOnly.end(), child) != fadeOnly.end();
        settingsItems_.push_back({child, r, title, comboBox, fade, r});
    }
    LayoutSettings(0, true);
    return true;
}

void Application::ReadSettingsControls() {
    if (!settingsWindow_ || updatingSettingsControls_) return;
    updatingSettingsControls_ = true;
    const auto finishUpdate = wil::scope_exit([this] { updatingSettingsControls_ = false; });
    AppSettings old = state_.settings;
    state_.settings.holeRadius = ParseInteger(settingsControls_.radius, old.holeRadius);
    state_.settings.holeRefreshMs = ParseInteger(settingsControls_.holeRefresh, old.holeRefreshMs);
    state_.settings.blankPageCheckSeconds = ParseInteger(
        settingsControls_.blankPageCheck, old.blankPageCheckSeconds);
    state_.settings.snapThreshold = ParseInteger(settingsControls_.snap, old.snapThreshold);
    state_.settings.autoPauseOnHide = IsChecked(settingsControls_.autoPause);
    state_.settings.fixedWebZoomEnabled = IsChecked(settingsControls_.fixedZoom);
    state_.settings.fixedWebZoomPercent = ParseInteger(
        settingsControls_.zoomPercent, old.fixedWebZoomPercent);
    state_.settings.autoFitVideoFullscreen = IsChecked(settingsControls_.autoFitFullscreen);
    state_.settings.lockVideoFullscreenAspect = IsChecked(settingsControls_.lockFullscreenAspect);
    state_.settings.maximizedTopDragEnabled = IsChecked(settingsControls_.maximizedTopDrag);
    state_.settings.disableHotkeysOnTyping = IsChecked(settingsControls_.typing);
    state_.settings.useSystemTray = IsChecked(settingsControls_.tray);
    state_.settings.backgroundMediaHotkeys = IsChecked(settingsControls_.backgroundMedia);
    const auto home = NormalizeInputUrl(WindowText(settingsControls_.home));
    state_.settings.homeUrl = IsSupportedWebNavigationUrl(home) ? home : old.homeUrl;
    state_.settings.immersionStyle = static_cast<ImmersionStyle>(ComboValue(settingsControls_.style));
    const int opacity = std::clamp(ParseInteger(settingsControls_.opacityEdit,
        static_cast<int>(SendMessageW(settingsControls_.opacitySlider, TBM_GETPOS, 0, 0))), 0, 100);
    state_.settings.autoHideOpacityPercent = opacity;
    state_.settings.hoverOpacityPercent = std::clamp(ParseInteger(
        settingsControls_.hoverEdit, old.hoverOpacityPercent), 0, 100);
    state_.settings.holdPlaybackRate = ComboValue(settingsControls_.holdRate, old.holdPlaybackRate - 2) + 2;
    state_.settings.renderMode = static_cast<RenderMode>(ComboValue(settingsControls_.renderMode));
    state_.settings.themeMode = static_cast<ThemeMode>(ComboValue(settingsControls_.theme));
    state_.settings.autoCleanLogs = IsChecked(settingsControls_.logAutoClean);
    const int logIndex = ComboValue(settingsControls_.logRetention);
    state_.settings.logRetentionDays = logIndex == 0 ? 3 : logIndex == 2 ? 30 : 7;
    state_.settings.Clamp();
    UpdateSettingsFields();
    if (old == state_.settings) return;
    if (old.renderMode != state_.settings.renderMode) LogRuntimeState();
    if (old.themeMode != state_.settings.themeMode) {
        theme_.SetMode(state_.settings.themeMode);
        ApplyThemeToAllWindows();
    }
    if (old.useSystemTray != state_.settings.useSystemTray) RefreshTrayMode();
    if (old.immersionStyle != state_.settings.immersionStyle ||
        old.holeOpacityPercent != state_.settings.holeOpacityPercent ||
        old.hoverOpacityPercent != state_.settings.hoverOpacityPercent ||
        old.autoHideOpacityPercent != state_.settings.autoHideOpacityPercent ||
        old.holeRadius != state_.settings.holeRadius ||
        old.holeRefreshMs != state_.settings.holeRefreshMs) {
        windowModes_.RefreshVisualState();
    }
    if (old.disableHotkeysOnTyping != state_.settings.disableHotkeysOnTyping ||
        old.backgroundMediaHotkeys != state_.settings.backgroundMediaHotkeys) {
        SyncWebViewVisibility();
        inputGuard_.SetEnabled(state_.settings.disableHotkeysOnTyping);
        RefreshHotkeys();
    }
    if (old.autoFitVideoFullscreen != state_.settings.autoFitVideoFullscreen) {
        if (!state_.settings.autoFitVideoFullscreen) windowModes_.CancelVideoFit();
        QueueFullscreenUpdate();
    }
    if (old.autoCleanLogs != state_.settings.autoCleanLogs ||
        old.logRetentionDays != state_.settings.logRetentionDays) {
        logs_.Write("logs.retention.changed",
            "enabled=" + std::to_string(state_.settings.autoCleanLogs ? 1 : 0) +
            " days=" + std::to_string(state_.settings.logRetentionDays));
        logs_.SetRetention(state_.settings.autoCleanLogs, state_.settings.logRetentionDays);
    }
    SaveConfiguration();
    // WebView COM calls may pump new UI messages. Finish native controls and
    // persistence first so a subsequent edit cannot be overwritten by this one.
    updatingSettingsControls_ = false;
    if (old.fixedWebZoomEnabled != state_.settings.fixedWebZoomEnabled ||
        old.fixedWebZoomPercent != state_.settings.fixedWebZoomPercent) {
        webZoom_.Configure(state_.settings);
    }
}

void Application::RefreshSettingsControls() {
    if (!settingsWindow_) return;
    updatingSettingsControls_ = true;
    UpdateSettingsFields();
    SetCheck(settingsControls_.autoPause, state_.settings.autoPauseOnHide);
    SetCheck(settingsControls_.fixedZoom, state_.settings.fixedWebZoomEnabled);
    SetCheck(settingsControls_.autoFitFullscreen, state_.settings.autoFitVideoFullscreen);
    SetCheck(settingsControls_.lockFullscreenAspect, state_.settings.lockVideoFullscreenAspect);
    SetCheck(settingsControls_.maximizedTopDrag, state_.settings.maximizedTopDragEnabled);
    SetCheck(settingsControls_.typing, state_.settings.disableHotkeysOnTyping);
    SetCheck(settingsControls_.tray, state_.settings.useSystemTray);
    SetCheck(settingsControls_.backgroundMedia, state_.settings.backgroundMediaHotkeys);
    SelectComboValue(settingsControls_.style, static_cast<int>(state_.settings.immersionStyle));
    SelectComboValue(settingsControls_.holdRate, state_.settings.holdPlaybackRate - 2);
    SelectComboValue(settingsControls_.renderMode, static_cast<int>(state_.settings.renderMode));
    SelectComboValue(settingsControls_.theme, static_cast<int>(state_.settings.themeMode));
    SetCheck(settingsControls_.logAutoClean, state_.settings.autoCleanLogs);
    SelectComboValue(settingsControls_.logRetention,
        state_.settings.logRetentionDays == 3 ? 0 :
        state_.settings.logRetentionDays == 30 ? 2 : 1);
    for (size_t index = 0; index < kHotkeyCount; ++index) {
        SetWindowTextW(settingsControls_.hotkeys[index], HotkeyDisplayText(state_.hotkeys[index]).c_str());
        SetCheck(settingsControls_.hotkeyEnabled[index], state_.hotkeys[index].enabled);
    }
    updatingSettingsControls_ = false;
}

void Application::UpdateSettingsFields() {
    const auto& values = state_.settings;
    auto& controls = settingsControls_;
    SetTextIfChanged(controls.radius, std::to_wstring(values.holeRadius));
    SetTextIfChanged(controls.holeRefresh, std::to_wstring(values.holeRefreshMs));
    SetTextIfChanged(controls.blankPageCheck, std::to_wstring(values.blankPageCheckSeconds));
    SetTextIfChanged(controls.snap, std::to_wstring(values.snapThreshold));
    SetTextIfChanged(controls.home, values.homeUrl);
    SetTextIfChanged(controls.zoomPercent, std::to_wstring(values.fixedWebZoomPercent));
    EnableWindow(controls.zoomPercent, values.fixedWebZoomEnabled);
    EnableWindow(controls.lockFullscreenAspect, values.autoFitVideoFullscreen);
    EnableWindow(controls.logRetention, values.autoCleanLogs);
    RefreshOpacityControls();
}

void Application::RefreshOpacityControls() {
    if (!settingsWindow_ || !settingsControls_.opacitySlider) return;
    const bool prior = updatingSettingsControls_;
    updatingSettingsControls_ = true;
    const bool fade = state_.settings.immersionStyle == ImmersionStyle::AutoHide;
    const bool changed = fadeGap_.folded != !fade;
    fadeGap_.folded = !fade;
    auto& controls = settingsControls_;
    EnableWindow(controls.radius, !fade);
    EnableWindow(controls.holeRefresh, !fade);
    const int value = state_.settings.autoHideOpacityPercent;
    if (SendMessageW(controls.opacitySlider, TBM_GETPOS, 0, 0) != value)
        SendMessageW(controls.opacitySlider, TBM_SETPOS, TRUE, value);
    SetTextIfChanged(controls.opacityEdit, std::to_wstring(value));
    SetTextIfChanged(controls.hoverEdit, std::to_wstring(state_.settings.hoverOpacityPercent));
    if (changed) {
        StopSettingsScroll();
        int pos = settingsView_.scroll;
        const int start = MulDiv(fadeGap_.top, settingsLayoutDpi_, settingsBaseDpi_);
        const int height = MulDiv(fadeGap_.bottom - fadeGap_.top, settingsLayoutDpi_, settingsBaseDpi_);
        if (pos > start) pos = fade ? pos + height : std::max(start, pos - height);
        LayoutSettings(pos, true);
    }
    updatingSettingsControls_ = prior;
}

void Application::BeginHotkeyCapture(HotkeyAction action) {
    CancelHotkeyCapture();
    captureAction_ = action;
    HWND button = settingsControls_.hotkeys[HotkeyIndex(action)];
    SetWindowTextW(button, L"请按新按键…（Esc 取消）");
    SetFocus(button ? button : settingsWindow_);
    RefreshHotkeys();
    hotkeys_.BeginMouseCapture([this](UINT key, UINT modifiers) {
        ApplyCapturedHotkey(key, modifiers);
    });
}

bool Application::HandleHotkeyCaptureKey(UINT virtualKey) {
    if (!captureAction_) return false;
    if (virtualKey == VK_ESCAPE) {
        CancelHotkeyCapture();
        return true;
    }
    if (virtualKey == VK_CONTROL || virtualKey == VK_LCONTROL || virtualKey == VK_RCONTROL ||
        virtualKey == VK_SHIFT || virtualKey == VK_LSHIFT || virtualKey == VK_RSHIFT ||
        virtualKey == VK_MENU || virtualKey == VK_LMENU || virtualKey == VK_RMENU ||
        virtualKey == VK_LWIN || virtualKey == VK_RWIN) {
        return true;
    }
    UINT modifiers = 0;
    if ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0) modifiers |= MOD_CONTROL;
    if ((GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0) modifiers |= MOD_SHIFT;
    if ((GetAsyncKeyState(VK_MENU) & 0x8000) != 0) modifiers |= MOD_ALT;
    if ((GetAsyncKeyState(VK_LWIN) & 0x8000) || (GetAsyncKeyState(VK_RWIN) & 0x8000)) modifiers |= MOD_WIN;
    ApplyCapturedHotkey(virtualKey, modifiers);
    return true;
}

void Application::ApplyCapturedHotkey(UINT virtualKey, UINT modifiers) {
    if (!captureAction_) return;
    const size_t target = HotkeyIndex(*captureAction_);
    for (size_t index = 0; index < kHotkeyCount; ++index) {
        if (index != target && state_.hotkeys[index].virtualKey == virtualKey &&
            state_.hotkeys[index].modifiers == modifiers) {
            MessageBoxW(settingsWindow_, L"该组合已被另一项小窗功能使用。", L"快捷键重复",
                        MB_OK | MB_ICONWARNING);
            CancelHotkeyCapture();
            return;
        }
    }
    state_.hotkeys[target].virtualKey = virtualKey;
    state_.hotkeys[target].modifiers = modifiers;
    captureAction_.reset();
    hotkeys_.CancelMouseCapture();
    RefreshSettingsControls();
    inputGuard_.Refresh();
    RefreshHotkeys();
    SaveConfiguration();
}

void Application::CancelHotkeyCapture() {
    const bool wasCapturing = captureAction_.has_value();
    if (captureAction_) {
        const size_t index = HotkeyIndex(*captureAction_);
        SetWindowTextW(settingsControls_.hotkeys[index], HotkeyDisplayText(state_.hotkeys[index]).c_str());
    }
    captureAction_.reset();
    hotkeys_.CancelMouseCapture();
    if (wasCapturing) {
        inputGuard_.Refresh();
        RefreshHotkeys();
    }
}

LRESULT CALLBACK Application::SettingsWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    Application* application = reinterpret_cast<Application*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        application = static_cast<Application*>(create->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(application));
    }
    return application ? application->HandleSettingsMessage(window, message, wParam, lParam)
                       : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT Application::HandleSettingsMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_COMMAND && (HIWORD(wParam) == EN_SETFOCUS || HIWORD(wParam) == EN_KILLFOCUS)) {
        inputGuard_.Refresh();
        PostMessageW(mainWindow_, kMessageInputFocusChanged, 0, 0);
    }
    switch (message) {
    case WM_CREATE:
        if (!CreateSettingsControls(window)) return -1;
        theme_.ApplyWindowTheme(window);
        ApplyThemeToWindowTree(window, theme_.IsDark());
        return 0;
    case WM_COMMAND: {
        const int id = LOWORD(wParam);
        if (id == IDCANCEL) {
            if (captureAction_) CancelHotkeyCapture();
            else SendMessageW(window, WM_CLOSE, 0, 0);
            return 0;
        }
        if (id == IDOK) {
            ReadSettingsControls();
            return 0;
        }
        if (id >= SettingsJumpBase && id < SettingsJumpBase + static_cast<int>(settingsLinks_.size())) {
            if (HIWORD(wParam) == BN_CLICKED) SelectSettingsSection(id - SettingsJumpBase);
            return 0;
        }
        if (HIWORD(wParam) == CBN_DROPDOWN && (id == SettingsStyle || id == SettingsHoldRate ||
            id == SettingsRenderMode || id == SettingsTheme || id == SettingsLogRetention)) {
            StopSettingsScroll();
            settingsDropDown_ = reinterpret_cast<HWND>(lParam);
            return 0;
        }
        if (HIWORD(wParam) == CBN_CLOSEUP && settingsDropDown_ == reinterpret_cast<HWND>(lParam)) {
            settingsDropDown_ = nullptr;
            return 0;
        }
        if (id == SettingsJumpPanel || updatingSettingsControls_) return 0;
        if (id >= SettingsHotkeyBase && id < SettingsHotkeyBase + static_cast<int>(kHotkeyCount)) {
            BeginHotkeyCapture(static_cast<HotkeyAction>(id - SettingsHotkeyBase));
            return 0;
        }
        if (id >= SettingsHotkeyEnabledBase &&
            id < SettingsHotkeyEnabledBase + static_cast<int>(kHotkeyCount)) {
            if (HIWORD(wParam) == BN_CLICKED) {
                CancelHotkeyCapture();
                const size_t index = static_cast<size_t>(id - SettingsHotkeyEnabledBase);
                state_.hotkeys[index].enabled = IsChecked(settingsControls_.hotkeyEnabled[index]);
                RefreshHotkeys();
                SaveConfiguration();
            }
            return 0;
        }
        if (id == SettingsDiagnostics) {
            ShowLogMenu();
            return 0;
        }
        if (id == SettingsSupport) {
            ShowSupportWindow();
            return 0;
        }
        if (id == SettingsAbout) {
            MessageBoxW(window,
                L"小窗浏览器 v1.5.2-test.4\n\n"
                L"专为单屏玩家打造的 Windows 画中画浏览器\n"
                L"C++20 / Win32 / WebView2 1.0.4078.44\n\n"
                L"https://github.com/azurplain/Mini-Window-Browser",
                L"关于小窗浏览器", MB_OK | MB_ICONINFORMATION);
            return 0;
        }
        if (id == SettingsRepository) {
            const HINSTANCE opened = ShellExecuteW(
                window, L"open", L"https://github.com/azurplain/Mini-Window-Browser",
                nullptr, nullptr, SW_SHOWNORMAL);
            if (reinterpret_cast<INT_PTR>(opened) <= 32) {
                MessageBoxW(window, L"无法打开浏览器，请手动访问仓库地址。",
                            L"打开失败", MB_OK | MB_ICONWARNING);
            }
            return 0;
        }
        const int notification = HIWORD(wParam);
        if (notification == BN_CLICKED || notification == CBN_SELCHANGE || notification == EN_KILLFOCUS) {
            ReadSettingsControls();
        }
        return 0;
    }
    case WM_HSCROLL:
        if (reinterpret_cast<HWND>(lParam) == settingsControls_.opacitySlider) {
            const int value = static_cast<int>(SendMessageW(settingsControls_.opacitySlider, TBM_GETPOS, 0, 0));
            if (updatingSettingsControls_ || value == state_.settings.autoHideOpacityPercent) return 0;
            updatingSettingsControls_ = true;
            SetTextIfChanged(settingsControls_.opacityEdit, std::to_wstring(value));
            updatingSettingsControls_ = false;
            state_.settings.autoHideOpacityPercent = value;
            RememberWindowState();
            windowModes_.RefreshVisualState();
            constexpr UINT delay = 250;
            settingsSaveDeadline_.Arm(GetTickCount64(), delay);
            if (!SetTimer(window, kSettingsSaveTimerId, delay, nullptr)) SaveConfiguration();
        }
        return 0;
    case WM_TIMER:
        if (wParam == kSettingsScrollTimerId) {
            HandleSettingsScrollTick();
            return 0;
        }
        if (wParam == kLogFeedbackTimerId) {
            if (logFeedbackDeadline_.Consume(GetTickCount64())) LogFeedback(nullptr);
            return 0;
        }
        if (wParam == kStatsTimerId) {
            if (statsDeadline_.Ready(GetTickCount64()))
                SetVideoSnapshot(L"视频统计读取超时", "result=timeout", L"读取超时");
            return 0;
        }
        if (wParam == kSettingsSaveTimerId) {
            if (settingsSaveDeadline_.Ready(GetTickCount64())) SaveConfiguration(true);
            return 0;
        }
        break;
    case WM_SETTINGCHANGE:
        ReadWheelOptions();
        break;
    case WM_SHOWWINDOW:
        if (!wParam) {
            if (supportWindow_) DestroyWindow(supportWindow_);
            StopSettingsScroll();
            settingsDropDown_ = nullptr;
        }
        break;
    case WM_SIZE:
        if (wParam == SIZE_MINIMIZED) StopSettingsScroll();
        else LayoutSettings(settingsView_.scroll, true);
        return 0;
    case WM_GETMINMAXINFO: {
        const auto dpi = GetDpiForWindow(window);
        const auto info = reinterpret_cast<MINMAXINFO*>(lParam);
        info->ptMinTrackSize = {MulDiv(540, dpi, 96), MulDiv(250, dpi, 96)};
        return 0;
    }
    case WM_DPICHANGED: {
        const auto r = reinterpret_cast<RECT*>(lParam);
        SetWindowPos(window, nullptr, r->left, r->top, r->right-r->left, r->bottom-r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        LayoutSettings(settingsView_.scroll, true);
        return 0;
    }
    case WM_VSCROLL: {
        StopSettingsScroll();
        int next = settingsView_.scroll;
        const int line = MulDiv(30, settingsLayoutDpi_, 96);
        switch (LOWORD(wParam)) {
        case SB_LINEUP: next -= line; break;
        case SB_LINEDOWN: next += line; break;
        case SB_PAGEUP: next -= settingsView_.Page(); break;
        case SB_PAGEDOWN: next += settingsView_.Page(); break;
        case SB_TOP: next = 0; break;
        case SB_BOTTOM: next = settingsView_.content; break;
        case SB_THUMBPOSITION:
        case SB_THUMBTRACK: {
            SCROLLINFO info{sizeof(info), SIF_TRACKPOS};
            if (GetScrollInfo(window, SB_VERT, &info)) next = info.nTrackPos;
            break;
        }
        default: return 0;
        }
        LayoutSettings(next);
        return 0;
    }
    case WM_MOUSEWHEEL:
        ScrollSettingsWheel(GET_WHEEL_DELTA_WPARAM(wParam));
        return 0;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        if (HandleHotkeyCaptureKey(static_cast<UINT>(wParam))) return 0;
        break;
    case WM_DRAWITEM:
        DrawOwnerItem(*reinterpret_cast<const DRAWITEMSTRUCT*>(lParam));
        return TRUE;
    case WM_ACTIVATE:
        if (LOWORD(wParam) == WA_INACTIVE) {
            StopSettingsScroll();
            if (captureAction_) CancelHotkeyCapture();
        }
        break;
    case WM_CTLCOLOREDIT: {
        HDC dc = reinterpret_cast<HDC>(wParam);
        SetTextColor(dc, theme_.Palette().text);
        SetBkColor(dc, theme_.Palette().surface);
        return reinterpret_cast<LRESULT>(theme_.SurfaceBrush());
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
        HDC dc = reinterpret_cast<HDC>(wParam);
        SetTextColor(dc, theme_.Palette().text);
        SetBkMode(dc, TRANSPARENT);
        return reinterpret_cast<LRESULT>(theme_.WindowBrush());
    }
    case WM_ERASEBKGND:
    case WM_PAINT:
    case WM_PRINTCLIENT:
        return PaintPopupSurface(window, message, wParam);
    case WM_CLOSE:
        StopSettingsScroll();
        LogFeedback(nullptr);
        CancelHotkeyCapture();
        ReadSettingsControls();
        if (settingsSaveDeadline_.due) SaveConfiguration();
        ShowWindow(window, SW_HIDE);
        return 0;
    case WM_DESTROY:
        ++statsSerial_;
        statsDeadline_.Cancel();
        videoSnapshot_.clear();
        logFeedbackDeadline_.Cancel();
        KillTimer(window, kLogFeedbackTimerId);
        KillTimer(window, kStatsTimerId);
        StopSettingsScroll();
        settingsItems_.clear();
        settingsControls_ = {};
        settingsDropDown_ = settingsSheet_ = settingsClip_ = settingsPanel_ = nullptr;
        settingsLinks_.fill(nullptr);
        settingsWindow_ = nullptr;
        return 0;
    default:
        break;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

void Application::ShowBookmarkWindow() {
    if (!bookmarkWindow_) {
        bookmarkWindow_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_COMPOSITED, kBookmarkWindowClass,
            L"书签 · 小窗浏览器", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_CLIPCHILDREN,
            CW_USEDEFAULT, CW_USEDEFAULT, Scale(650), Scale(500), mainWindow_, nullptr, instance_, this);
        if (!bookmarkWindow_) return;
        CenterOwnedWindow(bookmarkWindow_, Scale(650), Scale(500));
    }
    RebuildBookmarkList();
    ShowWindow(bookmarkWindow_, SW_SHOWNORMAL);
    SetForegroundWindow(bookmarkWindow_);
}

void Application::CreateBookmarkControls(HWND window) {
    bookmarkWindow_ = window;
    auto& ui = bookmarkControls_;
    ui.search = CreateLibraryEdit(window, BookmarkSearch, L"搜索标题或网址");
    ui.list = CreateWindowExW(0, L"LISTBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP |
        WS_BORDER | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
        0, 0, 0, 0, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(BookmarkList)), instance_, nullptr);
    ui.titleLabel = CreateLabel(window, L"标题");
    ui.title = CreateLibraryEdit(window, BookmarkTitle, L"留空则使用网址");
    ui.urlLabel = CreateLabel(window, L"网址");
    ui.url = CreateLibraryEdit(window, BookmarkUrl, nullptr, true);
    CreateThemedButton(window, L"添加书签", BookmarkSave);
    CreateThemedButton(window, L"打开", BookmarkOpen);
    CreateThemedButton(window, L"新建", BookmarkNew);
    CreateThemedButton(window, L"删除", BookmarkDelete);
    CreateThemedButton(window, L"用当前网页新建", BookmarkCurrent);
    ui.note = CreateLabel(window, L"");
    LayoutLibrary(window, false);
}

void Application::RebuildBookmarkList() {
    if (!bookmarkWindow_ || !bookmarkControls_.list) return;
    const auto query = TrimWhitespace(WindowText(bookmarkControls_.search));
    const bool wasSelected = selectedBookmark_ >= 0;
    selectedBookmark_ = FillLibrary(bookmarkControls_.list, state_.bookmarks, selectedBookmark_,
        [&](const Bookmark& item) { return MatchesLibraryFilter(item.title, query) || MatchesLibraryFilter(item.url, query); },
        [](const Bookmark& item) -> const std::wstring& { return item.title.empty() ? item.url : item.title; });
    if (wasSelected && selectedBookmark_ < 0) {
        SetTextIfChanged(bookmarkControls_.title, L"");
        SetTextIfChanged(bookmarkControls_.url, L"");
    }
    RefreshBookmarkActions();
}

void Application::RefreshBookmarkActions() {
    const bool selected = selectedBookmark_ >= 0 && selectedBookmark_ < static_cast<int>(state_.bookmarks.size());
    EnableWindow(GetDlgItem(bookmarkWindow_, BookmarkOpen), selected);
    EnableWindow(GetDlgItem(bookmarkWindow_, BookmarkDelete), selected);
    SetTextIfChanged(GetDlgItem(bookmarkWindow_, BookmarkSave), selected ? L"保存修改" : L"添加书签");
    const int count = static_cast<int>(SendMessageW(bookmarkControls_.list, LB_GETCOUNT, 0, 0));
    const auto note = state_.bookmarks.empty() ? std::wstring(L"还没有书签。可以从当前网页开始。") :
        count == 0 ? std::wstring(L"没有匹配的书签，试试其他关键词。") :
        std::to_wstring(count) + L" 个书签，双击可打开。";
    SetTextIfChanged(bookmarkControls_.note, note);
}

void Application::NewBookmark(bool current) {
    selectedBookmark_ = -1;
    SendMessageW(bookmarkControls_.list, LB_SETCURSEL, static_cast<WPARAM>(-1), 0);
    SetTextIfChanged(bookmarkControls_.title, current ? CurrentTitle() : L"");
    SetTextIfChanged(bookmarkControls_.url, current ? CurrentUrl() : L"");
    RefreshBookmarkActions();
    HWND field = current ? bookmarkControls_.title : bookmarkControls_.url;
    SetFocus(field);
    SendMessageW(field, EM_SETSEL, 0, -1);
}

void Application::LoadSelectedBookmark() {
    selectedBookmark_ = SelectedLibraryIndex(bookmarkControls_.list, state_.bookmarks.size());
    if (selectedBookmark_ < 0) return;
    const Bookmark& bookmark = state_.bookmarks[static_cast<size_t>(selectedBookmark_)];
    SetTextIfChanged(bookmarkControls_.title, bookmark.title);
    SetTextIfChanged(bookmarkControls_.url, bookmark.url);
    RefreshBookmarkActions();
}

LRESULT CALLBACK Application::BookmarkWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    Application* application = reinterpret_cast<Application*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        application = static_cast<Application*>(create->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(application));
    }
    return application ? application->HandleBookmarkMessage(window, message, wParam, lParam)
                       : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT Application::HandleBookmarkMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_COMMAND && (HIWORD(wParam) == EN_SETFOCUS || HIWORD(wParam) == EN_KILLFOCUS)) {
        inputGuard_.Refresh();
        PostMessageW(mainWindow_, kMessageInputFocusChanged, 0, 0);
    }
    switch (message) {
    case WM_CREATE:
        CreateBookmarkControls(window);
        theme_.ApplyWindowTheme(window);
        ApplyThemeToWindowTree(window, theme_.IsDark());
        return 0;
    case WM_COMMAND: {
        const int id = LOWORD(wParam);
        if (id == IDCANCEL) ShowWindow(window, SW_HIDE);
        else if (id == BookmarkSearch && HIWORD(wParam) == EN_CHANGE) RebuildBookmarkList();
        else if (id == BookmarkList && HIWORD(wParam) == LBN_SELCHANGE) LoadSelectedBookmark();
        else if (id == BookmarkNew || id == BookmarkCurrent) NewBookmark(id == BookmarkCurrent);
        else if ((id == BookmarkList && HIWORD(wParam) == LBN_DBLCLK) || id == BookmarkOpen ||
                 (id == IDOK && GetFocus() == bookmarkControls_.list)) {
            const int index = SelectedLibraryIndex(bookmarkControls_.list, state_.bookmarks.size());
            if (index >= 0 && NavigateTo(state_.bookmarks[index].url)) ShowWindow(window, SW_HIDE);
        } else if (id == IDOK && GetFocus() == bookmarkControls_.search) {
            if (SendMessageW(bookmarkControls_.list, LB_GETCOUNT, 0, 0) > 0) {
                SendMessageW(bookmarkControls_.list, LB_SETCURSEL, 0, 0);
                LoadSelectedBookmark();
                SetFocus(bookmarkControls_.list);
            }
        } else if (id == BookmarkSave || id == IDOK) {
            const auto raw = TrimWhitespace(WindowText(bookmarkControls_.url));
            const auto url = NormalizeInputUrl(raw);
            if (raw.empty() || raw.find_first_of(L"\r\n") != std::wstring::npos || !IsSupportedWebNavigationUrl(url)) {
                SetTextIfChanged(bookmarkControls_.note, L"请输入一行有效网址。");
                SetFocus(bookmarkControls_.url);
                return 0;
            }
            Bookmark value{TrimWhitespace(WindowText(bookmarkControls_.title)), url};
            if (value.title.empty()) value.title = value.url;
            if (selectedBookmark_ >= 0 && selectedBookmark_ < static_cast<int>(state_.bookmarks.size())) {
                state_.bookmarks[selectedBookmark_] = std::move(value);
            } else {
                state_.bookmarks.push_back(std::move(value));
                selectedBookmark_ = static_cast<int>(state_.bookmarks.size()) - 1;
            }
            bookmarkIndex_.Rebuild(state_.bookmarks);
            if (GetWindowTextLengthW(bookmarkControls_.search)) SetWindowTextW(bookmarkControls_.search, L"");
            else RebuildBookmarkList();
            LoadSelectedBookmark();
            UpdateBookmarkStar();
            SaveConfiguration();
        } else if (id == BookmarkDelete && selectedBookmark_ >= 0 &&
                   selectedBookmark_ < static_cast<int>(state_.bookmarks.size())) {
            const int index = selectedBookmark_;
            if (MessageBoxW(window, L"删除选中的书签？", L"删除书签",
                    MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) == IDYES && index == selectedBookmark_) {
                state_.bookmarks.erase(state_.bookmarks.begin() + index);
                bookmarkIndex_.Rebuild(state_.bookmarks);
                NewBookmark(false);
                RebuildBookmarkList();
                UpdateBookmarkStar();
                SaveConfiguration();
            }
        }
        return 0;
    }
    case WM_SIZE: LayoutLibrary(window, false); return 0;
    case WM_GETMINMAXINFO: {
        const auto dpi = GetDpiForWindow(window);
        reinterpret_cast<MINMAXINFO*>(lParam)->ptMinTrackSize = {MulDiv(520, dpi, 96), MulDiv(420, dpi, 96)};
        return 0;
    }
    case WM_DPICHANGED: {
        const RECT& r = *reinterpret_cast<const RECT*>(lParam);
        SetWindowPos(window, nullptr, r.left, r.top, r.right-r.left, r.bottom-r.top, SWP_NOZORDER | SWP_NOACTIVATE);
        LayoutLibrary(window, false);
        return 0;
    }
    case WM_DRAWITEM: DrawOwnerItem(*reinterpret_cast<const DRAWITEMSTRUCT*>(lParam)); return TRUE;
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
        HDC dc = reinterpret_cast<HDC>(wParam); SetTextColor(dc, theme_.Palette().text);
        SetBkColor(dc, theme_.Palette().surface); return reinterpret_cast<LRESULT>(theme_.SurfaceBrush());
    }
    case WM_CTLCOLORSTATIC: {
        HDC dc = reinterpret_cast<HDC>(wParam); SetTextColor(dc, theme_.Palette().text);
        SetBkMode(dc, TRANSPARENT); return reinterpret_cast<LRESULT>(theme_.WindowBrush());
    }
    case WM_ERASEBKGND:
    case WM_PAINT:
    case WM_PRINTCLIENT:
        return PaintPopupSurface(window, message, wParam);
    case WM_CLOSE: ShowWindow(window, SW_HIDE); return 0;
    case WM_DESTROY: bookmarkWindow_ = nullptr; bookmarkControls_ = {}; return 0;
    default: break;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

void Application::ShowPresetWindow() {
    if (!presetWindow_) {
        presetWindow_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_COMPOSITED, kPresetWindowClass,
            L"场景预设 · 小窗浏览器", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_CLIPCHILDREN,
            CW_USEDEFAULT, CW_USEDEFAULT, Scale(620), Scale(490), mainWindow_, nullptr, instance_, this);
        if (!presetWindow_) return;
        CenterOwnedWindow(presetWindow_, Scale(620), Scale(490));
    }
    RebuildPresetList();
    ShowWindow(presetWindow_, SW_SHOWNORMAL);
    SetForegroundWindow(presetWindow_);
}

void Application::CreatePresetControls(HWND window) {
    presetWindow_ = window;
    auto& ui = presetControls_;
    ui.search = CreateLibraryEdit(window, PresetSearch, L"搜索预设");
    ui.list = CreateWindowExW(0, L"LISTBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP |
        WS_BORDER | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
        0, 0, 0, 0, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(PresetList)), instance_, nullptr);
    ui.nameLabel = CreateLabel(window, L"预设名称");
    ui.name = CreateLibraryEdit(window, PresetName, L"留空自动命名");
    CreateThemedButton(window, L"应用预设", PresetApply);
    CreateThemedButton(window, L"另存为新预设", PresetAdd);
    CreateThemedButton(window, L"重命名", PresetSaveName);
    CreateThemedButton(window, L"更新所选", PresetUpdate);
    CreateThemedButton(window, L"删除", PresetDelete);
    CreateThemedButton(window, L"恢复默认设置", PresetReset);
    ui.note = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFT | SS_EDITCONTROL | SS_NOPREFIX,
        0, 0, 0, 0, window, nullptr, instance_, nullptr);
    LayoutLibrary(window, true);
}

void Application::RebuildPresetList() {
    if (!presetWindow_ || !presetControls_.list) return;
    const auto query = TrimWhitespace(WindowText(presetControls_.search));
    const bool wasSelected = selectedPreset_ >= 0;
    selectedPreset_ = FillLibrary(presetControls_.list, state_.presets, selectedPreset_,
        [&](const Preset& item) { return MatchesLibraryFilter(item.name, query); },
        [](const Preset& item) -> const std::wstring& { return item.name; });
    if (wasSelected && selectedPreset_ < 0) SetTextIfChanged(presetControls_.name, L"");
    RefreshPresetActions();
}

void Application::RefreshPresetActions() {
    const bool selected = selectedPreset_ >= 0 && selectedPreset_ < static_cast<int>(state_.presets.size());
    for (int id : {PresetApply, PresetDelete, PresetSaveName, PresetUpdate})
        EnableWindow(GetDlgItem(presetWindow_, id), selected);
    std::wstring note;
    if (selected) {
        const auto& preset = state_.presets[selectedPreset_];
        const auto& rect = preset.normalRect;
        note = std::to_wstring(preset.tabs.size()) + L" 个标签页  ·  ";
        if (preset.maximized) note += L"无缝最大化";
        else note += std::to_wstring(rect.right - rect.left) + L" × " + std::to_wstring(rect.bottom - rect.top);
        note += preset.immersionStyle == ImmersionStyle::Hole ? L"\r\n圆形挖孔" : L"\r\n整体透明";
        if (preset.fixedWebZoomEnabled) note += L"  ·  缩放 " + std::to_wstring(preset.fixedWebZoomPercent) + L"%";
        note += L"\r\n\r\n应用会替换当前标签页、窗口和快捷键设置。书签、主题和渲染模式保持不变。";
    } else if (SendMessageW(presetControls_.list, LB_GETCOUNT, 0, 0) == 0 && !state_.presets.empty()) {
        note = L"没有匹配的预设，试试其他关键词。";
    } else {
        note = L"另存会记录当前标签页、窗口、沉浸参数和快捷键。\r\n\r\n选择预设可预览详情，双击即可应用。";
    }
    SetTextIfChanged(presetControls_.note, note);
}

void Application::LoadSelectedPreset() {
    selectedPreset_ = SelectedLibraryIndex(presetControls_.list, state_.presets.size());
    if (selectedPreset_ >= 0) SetTextIfChanged(presetControls_.name, state_.presets[selectedPreset_].name);
    RefreshPresetActions();
}

void Application::AddCurrentPreset() {
    std::wstring name = WindowText(presetControls_.name);
    if (TrimWhitespace(name).empty() || (selectedPreset_ >= 0 &&
        selectedPreset_ < static_cast<int>(state_.presets.size()) && name == state_.presets[selectedPreset_].name)) {
        size_t suffix = state_.presets.size() + 1;
        std::vector<std::wstring> names;
        names.reserve(state_.presets.size());
        for (const Preset& preset : state_.presets) names.push_back(preset.name);
        do {
            name = L"场景 " + std::to_wstring(suffix++);
        } while (HasPresetNameConflict(names, name));
    } else if (!NormalizeAndValidatePresetName(name, -1)) {
        return;
    }
    windowModes_.UpdateNormalRectFromWindow();
    state_.presets.push_back(CapturePreset(name));
    selectedPreset_ = static_cast<int>(state_.presets.size()) - 1;
    if (GetWindowTextLengthW(presetControls_.search)) SetWindowTextW(presetControls_.search, L"");
    else RebuildPresetList();
    LoadSelectedPreset();
    SaveConfiguration();
}

void Application::ApplySelectedPreset() {
    if (selectedPreset_ < 0 || selectedPreset_ >= static_cast<int>(state_.presets.size())) return;
    ApplyPreset(state_.presets[static_cast<size_t>(selectedPreset_)]);
}

bool Application::NormalizeAndValidatePresetName(std::wstring& name, int ignoredIndex) const {
    name = TrimWhitespace(std::move(name));
    std::vector<std::wstring> names;
    names.reserve(state_.presets.size());
    for (const Preset& preset : state_.presets) names.push_back(preset.name);
    const size_t ignored = ignoredIndex < 0 ? static_cast<size_t>(-1)
        : static_cast<size_t>(ignoredIndex);
    if (name.empty()) {
        MessageBoxW(presetWindow_, L"预设名称不能为空。", L"名称无效", MB_OK | MB_ICONWARNING);
        return false;
    }
    if (HasPresetNameConflict(names, name, ignored)) {
        MessageBoxW(presetWindow_, L"已存在同名预设，请换一个名称。", L"名称重复", MB_OK | MB_ICONWARNING);
        return false;
    }
    return true;
}

void Application::ResetToDefaults() {
    if (MessageBoxW(presetWindow_, L"恢复默认窗口与功能设置？书签和标签页不会删除。",
                    L"恢复默认", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return;
    const ThemeMode retainedTheme = state_.settings.themeMode;
    const RenderMode retainedRender = state_.settings.renderMode;
    state_.settings = AppSettings{};
    logs_.SetRetention(state_.settings.autoCleanLogs, state_.settings.logRetentionDays);
    logs_.Write("settings.reset");
    webZoom_.Configure(state_.settings);
    state_.settings.themeMode = retainedTheme;
    state_.settings.renderMode = retainedRender;
    state_.hotkeys = DefaultHotkeys();
    inputGuard_.SetEnabled(state_.settings.disableHotkeysOnTyping);
    RECT rect{100, 100, 1100, 700};
    ++fullscreenSerial_;
    pendingVideoFit_.reset();
    windowModes_.ApplyPresetGeometry(rect, false);
    SetTextIfChanged(maximizeButton_, L"□");
    state_.immersionActive = false;
    hotkeys_.SetImmersiveWebFullscreen(false);
    RefreshTrayMode(); RefreshHotkeys(); RefreshSettingsControls(); SaveConfiguration();
}

LRESULT CALLBACK Application::PresetWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    Application* application = reinterpret_cast<Application*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        application = static_cast<Application*>(create->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(application));
    }
    return application ? application->HandlePresetMessage(window, message, wParam, lParam)
                       : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT Application::HandlePresetMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_COMMAND && (HIWORD(wParam) == EN_SETFOCUS || HIWORD(wParam) == EN_KILLFOCUS)) {
        inputGuard_.Refresh();
        PostMessageW(mainWindow_, kMessageInputFocusChanged, 0, 0);
    }
    switch (message) {
    case WM_CREATE:
        CreatePresetControls(window);
        theme_.ApplyWindowTheme(window);
        ApplyThemeToWindowTree(window, theme_.IsDark());
        return 0;
    case WM_COMMAND: {
        const int id = LOWORD(wParam);
        if (id == IDCANCEL) ShowWindow(window, SW_HIDE);
        else if (id == PresetSearch && HIWORD(wParam) == EN_CHANGE) RebuildPresetList();
        else if (id == IDOK && GetFocus() == presetControls_.search) {
            if (SendMessageW(presetControls_.list, LB_GETCOUNT, 0, 0) > 0) {
                SendMessageW(presetControls_.list, LB_SETCURSEL, 0, 0);
                LoadSelectedPreset();
                SetFocus(presetControls_.list);
            }
        }
        else if (id == PresetList && HIWORD(wParam) == LBN_SELCHANGE) LoadSelectedPreset();
        else if (id == PresetList && HIWORD(wParam) == LBN_DBLCLK) { LoadSelectedPreset(); ApplySelectedPreset(); }
        else if (id == PresetApply || (id == IDOK && GetFocus() == presetControls_.list)) ApplySelectedPreset();
        else if (id == PresetAdd) AddCurrentPreset();
        else if (id == PresetSaveName && selectedPreset_ >= 0 &&
                 selectedPreset_ < static_cast<int>(state_.presets.size())) {
            std::wstring name = WindowText(presetControls_.name);
            if (NormalizeAndValidatePresetName(name, selectedPreset_)) {
                state_.presets[static_cast<size_t>(selectedPreset_)].name = std::move(name);
                if (GetWindowTextLengthW(presetControls_.search)) SetWindowTextW(presetControls_.search, L"");
                else RebuildPresetList();
                LoadSelectedPreset();
                SaveConfiguration();
            }
        } else if ((id == PresetDelete || id == PresetUpdate) && selectedPreset_ >= 0 &&
                   selectedPreset_ < static_cast<int>(state_.presets.size())) {
            const int index = selectedPreset_;
            const bool update = id == PresetUpdate;
            const auto name = state_.presets[index].name;
            const auto question = update ? L"用当前窗口、标签页和快捷键覆盖“" + name + L"”的设置？" :
                                           L"删除预设“" + name + L"”？";
            if (MessageBoxW(window, question.c_str(), update ? L"更新预设" : L"删除预设",
                            MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES || selectedPreset_ != index) return 0;
            if (update) {
                windowModes_.UpdateNormalRectFromWindow();
                state_.presets[index] = CapturePreset(name);
                SetTextIfChanged(presetControls_.name, name);
            } else {
                state_.presets.erase(state_.presets.begin() + index);
                selectedPreset_ = -1;
                SetTextIfChanged(presetControls_.name, L"");
            }
            RebuildPresetList();
            SaveConfiguration();
        } else if (id == PresetReset) ResetToDefaults();
        return 0;
    }
    case WM_SIZE: LayoutLibrary(window, true); return 0;
    case WM_GETMINMAXINFO: {
        const auto dpi = GetDpiForWindow(window);
        reinterpret_cast<MINMAXINFO*>(lParam)->ptMinTrackSize = {MulDiv(520, dpi, 96), MulDiv(430, dpi, 96)};
        return 0;
    }
    case WM_DPICHANGED: {
        const RECT& r = *reinterpret_cast<const RECT*>(lParam);
        SetWindowPos(window, nullptr, r.left, r.top, r.right-r.left, r.bottom-r.top, SWP_NOZORDER | SWP_NOACTIVATE);
        LayoutLibrary(window, true);
        return 0;
    }
    case WM_DRAWITEM: DrawOwnerItem(*reinterpret_cast<const DRAWITEMSTRUCT*>(lParam)); return TRUE;
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
        HDC dc = reinterpret_cast<HDC>(wParam); SetTextColor(dc, theme_.Palette().text);
        SetBkColor(dc, theme_.Palette().surface); return reinterpret_cast<LRESULT>(theme_.SurfaceBrush());
    }
    case WM_CTLCOLORSTATIC: {
        HDC dc = reinterpret_cast<HDC>(wParam); SetTextColor(dc, theme_.Palette().text);
        SetBkMode(dc, TRANSPARENT); return reinterpret_cast<LRESULT>(theme_.WindowBrush());
    }
    case WM_ERASEBKGND:
    case WM_PAINT:
    case WM_PRINTCLIENT:
        return PaintPopupSurface(window, message, wParam);
    case WM_CLOSE: ShowWindow(window, SW_HIDE); return 0;
    case WM_DESTROY: presetWindow_ = nullptr; presetControls_ = {}; return 0;
    default: break;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

void Application::LogWindowState(std::string_view event, const std::string& details) {
    if (!mainWindow_ || !IsWindow(mainWindow_)) return;
    RECT actual{};
    if (!GetWindowRect(mainWindow_, &actual)) return;
    std::string fields = "mode=" + std::string(ModeLog(windowModes_.Mode())) +
        " window=" + RectLog(actual) +
        " normal=" + RectLog(windowModes_.NormalRect()) +
        " dpi=" + std::to_string(dpi_) +
        " border=" + std::to_string(windowModes_.IsImmersive() ? 0 : windowModes_.ContentBorder());
    MONITORINFO info{sizeof(info)};
    const HMONITOR monitor = MonitorFromWindow(mainWindow_, MONITOR_DEFAULTTONEAREST);
    if (GetMonitorInfoW(monitor, &info)) {
        fields += " monitor=" + RectLog(info.rcMonitor) +
            " work=" + RectLog(info.rcWork);
    }
    if (webViewController_) {
        RECT bounds{};
        if (SUCCEEDED(webViewController_->get_Bounds(&bounds))) {
            fields += " webview_client=" + RectLog(bounds);
        }
    }
    if (!details.empty()) fields += " " + details;
    logs_.Write(event, fields);
}

void Application::ToggleMaximizedLogged(const char* reason) {
    const WindowMode before = windowModes_.Mode();
    const RECT prior = windowModes_.NormalRect();
    LogWindowState("window.mode.before", "action=maximize reason=" + std::string(reason));
    windowModes_.ToggleMaximized();
    if (windowModes_.Mode() != before) {
        RememberWindowState();
        SaveConfiguration(true);
    }
    ApplyPendingFullscreenFit();
    SetTextIfChanged(maximizeButton_, windowModes_.IsSeamlessMaximized() ? L"❐" : L"□");
    LogWindowState("window.mode.changed",
        "reason=" + std::string(reason) + " from=" + ModeLog(before) +
        " previous_normal=" + RectLog(prior));
}

void Application::RememberWindowState() {
    // Keep the normal restore rectangle, not a temporary fullscreen video,
    // minimized window or maximized work area.
    sessionWriter_.RememberWindow(windowModes_.NormalRect(), windowModes_.RestoreMaximized(),
                                  state_.settings.autoHideOpacityPercent);
}

void Application::SaveConfiguration(bool background) {
    if (!mainWindow_ || shuttingDown_) return;
    // A full snapshot includes both the current tab and the opacity slider.
    if (tabSelectionSave_.Cancel()) KillTimer(mainWindow_, kTabSelectionSaveTimerId);
    if (settingsSaveDeadline_.due) {
        settingsSaveDeadline_.Cancel();
        if (settingsWindow_) KillTimer(settingsWindow_, kSettingsSaveTimerId);
    }
    if (configSaves_.Defer(background, sessionWriter_.Busy())) return;
    if (configDeadline_.due) {
        KillTimer(mainWindow_, kConfigTimerId);
        configDeadline_.Cancel();
    }
    windowModes_.UpdateNormalRectFromWindow();
    state_.session.normalRect = windowModes_.NormalRect();
    state_.session.maximized = windowModes_.RestoreMaximized();
    state_.session.activeTab = state_.currentTabIndex;
    if (background && sessionWriter_.Submit(state_, mainWindow_, kConfigSaved)) {
        ArmConfigTimer(1500);
        return;
    }
    ReportConfigSave(sessionWriter_.SaveNow(state_));
}

void Application::ArmConfigTimer(UINT delay) {
    configDeadline_.Arm(GetTickCount64(), delay);
    if (!SetTimer(mainWindow_, kConfigTimerId, delay, nullptr)) {
        configDeadline_.Cancel();
        logs_.Write("config.timer.failed");
    }
}

void Application::ReportConfigSave(bool success) {
    if (configDeadline_.due) {
        KillTimer(mainWindow_, kConfigTimerId);
        configDeadline_.Cancel();
    }
    const bool failed = !success;
    if (configError_ != failed) {
        configError_ = failed;
        RefreshWindowCaption();
    }
    // Tab switches and settings edits save frequently; log only a changed
    // window rectangle/mode or a failure, never every config write.
    const bool changed = !lastSavedWindowRect_ ||
        !SameRect(*lastSavedWindowRect_, state_.session.normalRect) ||
        lastSavedMaximized_ != state_.session.maximized;
    if (changed || !success) {
        LogWindowState("window.geometry.saved",
            "saved=" + RectLog(state_.session.normalRect) +
            " maximized=" + std::to_string(state_.session.maximized ? 1 : 0) +
            " success=" + std::to_string(success ? 1 : 0));
        if (success) {
            lastSavedWindowRect_ = state_.session.normalRect;
            lastSavedMaximized_ = state_.session.maximized;
        }
    }
    if (shuttingDown_ || config_.WritesDisabled()) return;
    const auto next = configSaves_.Finish(success);
    if (next == ConfigSaveSchedule::Next::Resubmit) SaveConfiguration(true);
    else if (next == ConfigSaveSchedule::Next::Retry) ArmConfigTimer(configSaves_.Delay());
}

void Application::ApplyPreset(const Preset& preset) {
    LogWindowState("window.preset.before");
    logs_.Write("preset.apply",
        "tabs=" + std::to_string(preset.tabs.size()) +
        " check_seconds=" + std::to_string(preset.blankPageCheckSeconds));
    const ThemeMode retainedTheme = state_.settings.themeMode;
    const RenderMode retainedRender = state_.settings.renderMode;
    state_.settings.holeRadius = preset.holeRadius;
    state_.settings.holeRefreshMs = preset.holeRefreshMs;
    state_.settings.blankPageCheckSeconds = preset.blankPageCheckSeconds;
    state_.settings.snapThreshold = preset.snapThreshold;
    state_.settings.holeOpacityPercent = preset.holeOpacityPercent;
    state_.settings.autoHideOpacityPercent = preset.autoHideOpacityPercent;
    state_.settings.hoverOpacityPercent = preset.hoverOpacityPercent;
    state_.settings.holdPlaybackRate = preset.holdPlaybackRate;
    state_.settings.fixedWebZoomEnabled = preset.fixedWebZoomEnabled;
    state_.settings.fixedWebZoomPercent = preset.fixedWebZoomPercent;
    state_.settings.autoPauseOnHide = preset.autoPauseOnHide;
    state_.settings.disableHotkeysOnTyping = preset.disableHotkeysOnTyping;
    state_.settings.useSystemTray = preset.useSystemTray;
    state_.settings.backgroundMediaHotkeys = preset.backgroundMediaHotkeys;
    state_.settings.autoFitVideoFullscreen = preset.autoFitVideoFullscreen;
    state_.settings.lockVideoFullscreenAspect = preset.lockVideoFullscreenAspect;
    state_.settings.maximizedTopDragEnabled = preset.maximizedTopDragEnabled;
    state_.settings.immersionStyle = preset.immersionStyle;
    state_.settings.homeUrl = preset.homeUrl;
    state_.settings.themeMode = retainedTheme;
    state_.settings.renderMode = retainedRender;
    state_.settings.Clamp();
    state_.hotkeys = preset.hotkeys;
    webZoom_.Configure(state_.settings);
    ++fullscreenSerial_;
    pendingVideoFit_.reset();
    windowModes_.ApplyPresetGeometry(preset.normalRect, preset.maximized);
    SetTextIfChanged(maximizeButton_, preset.maximized ? L"❐" : L"□");
    state_.immersionActive = false;
    hotkeys_.SetImmersiveWebFullscreen(false);
    LogWindowState("window.preset.applied",
        "requested=" + RectLog(preset.normalRect) +
        " requested_maximized=" + std::to_string(preset.maximized ? 1 : 0));
    lastClosed_ = {};
    if (!preset.tabs.empty()) {
        state_.tabs = preset.tabs;
        for (TabData& tab : state_.tabs) {
            if (tab.url.empty()) tab.url = state_.settings.homeUrl;
            if (IsPlaceholderTabTitle(tab.title)) tab.title = SuggestedTitleForUrl(tab.url);
        }
        state_.currentTabIndex = std::clamp(preset.activeTab, 0,
            static_cast<int>(state_.tabs.size()) - 1);
        RebuildTabControl();
        ActivateTab(state_.currentTabIndex);
    } else if (!preset.currentUrl.empty()) {
        NavigateTo(preset.currentUrl);
    }
    inputGuard_.SetEnabled(state_.settings.disableHotkeysOnTyping);
    RefreshTrayMode(); RefreshHotkeys(); RefreshSettingsControls(); SaveConfiguration();
}

Preset Application::CapturePreset(const std::wstring& name) const {
    Preset preset;
    preset.name = name;
    preset.normalRect = windowModes_.NormalRect();
    preset.maximized = windowModes_.RestoreMaximized();
    preset.holeRadius = state_.settings.holeRadius;
    preset.holeRefreshMs = state_.settings.holeRefreshMs;
    preset.blankPageCheckSeconds = state_.settings.blankPageCheckSeconds;
    preset.snapThreshold = state_.settings.snapThreshold;
    preset.holeOpacityPercent = state_.settings.holeOpacityPercent;
    preset.autoHideOpacityPercent = state_.settings.autoHideOpacityPercent;
    preset.hoverOpacityPercent = state_.settings.hoverOpacityPercent;
    preset.holdPlaybackRate = state_.settings.holdPlaybackRate;
    preset.fixedWebZoomEnabled = state_.settings.fixedWebZoomEnabled;
    preset.fixedWebZoomPercent = state_.settings.fixedWebZoomPercent;
    preset.autoPauseOnHide = state_.settings.autoPauseOnHide;
    preset.disableHotkeysOnTyping = state_.settings.disableHotkeysOnTyping;
    preset.useSystemTray = state_.settings.useSystemTray;
    preset.backgroundMediaHotkeys = state_.settings.backgroundMediaHotkeys;
    preset.autoFitVideoFullscreen = state_.settings.autoFitVideoFullscreen;
    preset.lockVideoFullscreenAspect = state_.settings.lockVideoFullscreenAspect;
    preset.maximizedTopDragEnabled = state_.settings.maximizedTopDragEnabled;
    preset.immersionStyle = state_.settings.immersionStyle;
    preset.homeUrl = state_.settings.homeUrl;
    preset.currentUrl = CurrentUrl();
    preset.tabs = state_.tabs;
    preset.activeTab = state_.currentTabIndex;
    preset.hotkeys = state_.hotkeys;
    return preset;
}

void Application::SetControlFont(HWND control, HFONT font) const {
    if (!control) return;
    if (!font) font = FontForDpi(GetDpiForWindow(control));
    if (font && reinterpret_cast<HFONT>(SendMessageW(control, WM_GETFONT, 0, 0)) != font) {
        SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
        InvalidateRect(control, nullptr, FALSE);
    }
}

HWND Application::CreateThemedButton(HWND parent, const wchar_t* text, int id) const {
    HWND button = CreateWindowExW(0, L"BUTTON", text,
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
        0, 0, 0, 0, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance_, nullptr);
    SetWindowSubclass(button, ButtonHoverProc, kButtonHoverId, 0);
    SetControlFont(button);
    return button;
}

HWND Application::CreateLabel(HWND parent, const wchar_t* text) const {
    HWND label = CreateWindowExW(0, L"STATIC", text,
        WS_CHILD | WS_VISIBLE | SS_LEFT, 0, 0, 0, 0, parent, nullptr, instance_, nullptr);
    SetControlFont(label);
    return label;
}

void Application::CenterOwnedWindow(HWND window, int width, int height) const {
    RECT owner{};
    GetWindowRect(mainWindow_, &owner);
    HMONITOR monitor = MonitorFromWindow(mainWindow_, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    width = std::min(width, static_cast<int>(info.rcWork.right - info.rcWork.left) - Scale(24));
    height = std::min(height, static_cast<int>(info.rcWork.bottom - info.rcWork.top) - Scale(24));
    int x = owner.left + ((owner.right - owner.left) - width) / 2;
    int y = owner.top + ((owner.bottom - owner.top) - height) / 2;
    const int workLeft = static_cast<int>(info.rcWork.left);
    const int workTop = static_cast<int>(info.rcWork.top);
    const int workRight = static_cast<int>(info.rcWork.right);
    const int workBottom = static_cast<int>(info.rcWork.bottom);
    x = std::clamp(x, workLeft, std::max(workLeft, workRight - width));
    y = std::clamp(y, workTop, std::max(workTop, workBottom - height));
    SetWindowPos(window, HWND_TOP, x, y, width, height, SWP_NOACTIVATE);
}

void Application::ShowError(const wchar_t* title, const wchar_t* message, HRESULT result) const {
    std::wstring text = message ? message : L"发生未知错误。";
    if (FAILED(result)) {
        wchar_t system[512]{};
        const DWORD flags = FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS;
        if (FormatMessageW(flags, nullptr, static_cast<DWORD>(result),
                           MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT), system,
                           static_cast<DWORD>(std::size(system)), nullptr) > 0) {
            text += L"\n\n";
            text += system;
        }
        wchar_t code[24]{};
        swprintf_s(code, L"0x%08X", static_cast<unsigned int>(result));
        text += L"\n错误代码：";
        text += code;
    }
    MessageBoxW(mainWindow_, text.c_str(), title, MB_OK | MB_ICONERROR);
}

} // namespace xiaochuang
