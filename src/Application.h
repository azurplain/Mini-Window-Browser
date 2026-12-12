#pragma once

#include "AppModel.h"
#include "ConfigStore.h"
#include "HotkeyManager.h"
#include "InputGuard.h"
#include "LogStore.h"
#include "ThemeManager.h"
#include "WindowModeController.h"
#include "WebViewZoom.h"

#include <WebView2.h>
#include <shellapi.h>
#include <wil/com.h>

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace xiaochuang {

class Application {
public:
    int Run(HINSTANCE instance, int showCommand);

private:
    enum ControlId : int {
        Address = 1001,
        Go = 1002,
        AddTab = 1003,
        Minimize = 1004,
        Maximize = 1005,
        Close = 1006,
        Star = 1007,
        Bookmarks = 1008,
        Presets = 1009,
        Settings = 1010,
        Tabs = 1011,

        SettingsRadius = 2001,
        SettingsSnap = 2002,
        SettingsStyle = 2003,
        SettingsOpacitySlider = 2004,
        SettingsOpacityEdit = 2005,
        SettingsAutoPause = 2006,
        SettingsTyping = 2007,
        SettingsTray = 2008,
        SettingsBackgroundMedia = 2009,
        SettingsHome = 2010,
        SettingsHoldRate = 2011,
        SettingsRenderMode = 2012,
        SettingsTheme = 2013,
        SettingsDiagnostics = 2014,
        SettingsAbout = 2015,
        SettingsRepository = 2016,
        SettingsAutoFitFullscreen = 2017,
        SettingsMaximizedTopDrag = 2018,
        SettingsLockFullscreenAspect = 2019,
        SettingsFixedZoom = 2020,
        SettingsZoomPercent = 2021,
        SettingsHoleRefresh = 2022,
        SettingsBlankPageCheck = 2023,
        SettingsLogAutoClean = 2024,
        SettingsLogRetention = 2025,
        SettingsHotkeyBase = 2100,
        SettingsHotkeyEnabledBase = 2200,
        SettingsNavigationBase = 2300,

        BookmarkList = 3001,
        BookmarkTitle = 3002,
        BookmarkUrl = 3003,
        BookmarkSave = 3004,
        BookmarkOpen = 3005,
        BookmarkDelete = 3006,

        PresetList = 4001,
        PresetName = 4002,
        PresetApply = 4003,
        PresetAdd = 4004,
        PresetSaveName = 4005,
        PresetDelete = 4006,
        PresetReset = 4007,
    };

    static constexpr UINT kTrayMessage = WM_APP + 60;
    static constexpr UINT kShowRegistrationErrors = WM_APP + 61;
    static constexpr UINT kCloseTabMessage = WM_APP + 62;
    static constexpr UINT kShowExistingInstance = WM_APP + 63;
    static constexpr UINT kDeferredNewTabMessage = WM_APP + 67;
    static constexpr UINT kRecreateWebViewMessage = WM_APP + 68;
#ifdef XIAOCHUANG_SMOKE_TEST
    static constexpr UINT kSetWebTypingSmokeMessage = WM_APP + 64;
    static constexpr UINT kSetWebFullscreenSmokeMessage = WM_APP + 65;
    static constexpr UINT kGetHotkeyCountSmokeMessage = WM_APP + 66;
    static constexpr UINT kGetInputTypingSmokeMessage = WM_APP + 69;
#endif
    static constexpr UINT_PTR kInputFallbackTimerId = 4403;
    static constexpr UINT_PTR kSettingsSaveTimerId = 4404;
    static constexpr UINT_PTR kInputDebounceTimerId = 4405;
    static constexpr UINT_PTR kContentWaitTimerId = 4406;
    static constexpr UINT_PTR kContentProbeTimerId = 4408;
    static constexpr UINT_PTR kContentHealthTimerId = 4409;
    static constexpr UINT_PTR kHotkeyRegistrationRetryTimerId = 4407;
    static constexpr int kTrayIconId = 1;

    static LRESULT CALLBACK MainWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK SettingsWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK BookmarkWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK PresetWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK AddressProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK TabSubclassProc(HWND window, UINT message, WPARAM wParam,
                                            LPARAM lParam, UINT_PTR subclassId,
                                            DWORD_PTR referenceData);
    static LRESULT CALLBACK BorderBandSubclassProc(HWND window, UINT message, WPARAM wParam,
                                                   LPARAM lParam, UINT_PTR subclassId,
                                                   DWORD_PTR referenceData);

    bool Initialize(HINSTANCE instance, int showCommand);
    void Shutdown();
    void RegisterWindowClasses();
    void CreateMainControls();
    void LayoutMainControls();
    void ShowChrome(bool visible);
    void ApplyThemeToAllWindows();
    int Scale(int value) const;
    void UpdateDpi(UINT dpi);
    LRESULT HandleMainMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    void PaintMainWindow();
    void DrawOwnerItem(const DRAWITEMSTRUCT& item);
    LRESULT HitTest(LPARAM lParam) const;
    LRESULT ResizeHitTest(POINT clientPoint) const;

    void InitializeWebView();
    void ConfigureWebViewEvents();
    void FinishInitialNavigation();
    void ResizeWebView();
    void ExecuteScript(const std::wstring& script);
    void ExecuteMediaAction(HotkeyAction action, HotkeyGesture gesture);
    void RequestMediaDiagnostics();
    void HandleWebMessage(const std::wstring& message);
    void HandleWebFullscreenChanged();
    void HandleProcessFailure(COREWEBVIEW2_PROCESS_FAILED_KIND kind);
    void RecreateWebView();
    void RequestWebViewRecovery();
    void ProbeWebViewResponsiveness();
    void OpenLogFolder();
    void CloseWebView();

    void CreateNewTab(const std::wstring& url, const std::wstring& title, bool activate);
    void CloseTab(int index);
    void CloseOtherTabs(int index);
    void CloseAllTabs();
    void SwitchTab(int index);
    void UpdateCurrentTabTitle(const std::wstring& title);
    void UpdateCurrentTabUrl(const std::wstring& url);
    void RebuildTabControl();
    void HandleTabMouseDown(LPARAM lParam);
    void ShowTabContextMenu(POINT screenPoint);
    std::wstring SuggestedTitleForUrl(const std::wstring& url) const;
    std::wstring CurrentUrl() const;
    std::wstring CurrentTitle() const;

    void NavigateAddressBar();
    void UpdateBookmarkStar();
    void ToggleCurrentBookmark();
    void ShowBookmarkMenu();
    void NavigateTo(const std::wstring& url, bool concealUntilContent = false);
    void BeginContentWait();
    void EndContentWait();
    void ToggleHidden();
    void SetHidden(bool hidden);
    void ToggleImmersion();
    void TransferFocusAwayFromApplication();
    void MinimizeWindow();
    void RefreshHotkeys();
    void ShowHotkeyErrors();

    void AddTrayIcon();
    void RemoveTrayIcon();
    void RefreshTrayMode();
    void ShowTrayMenu();
    void RestoreFromUserAction();

    void ShowSettingsWindow();
    void CreateSettingsControls(HWND window);
    void LayoutSettingsContent(HWND window, int requestedScroll);
    void PaintSettingsWindow(HWND window);
    void ReadSettingsControls();
    void RefreshSettingsControls();
    void RefreshOpacityControls();
    void BeginHotkeyCapture(HotkeyAction action);
    bool HandleHotkeyCaptureKey(UINT virtualKey);
    void ApplyCapturedHotkey(UINT virtualKey, UINT modifiers);
    void CancelHotkeyCapture();
    LRESULT HandleSettingsMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam);

    void ShowBookmarkWindow();
    void CreateBookmarkControls(HWND window);
    void RebuildBookmarkList();
    void LoadSelectedBookmark();
    LRESULT HandleBookmarkMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam);

    void ShowPresetWindow();
    void CreatePresetControls(HWND window);
    void RebuildPresetList();
    void LoadSelectedPreset();
    void AddCurrentPreset();
    void ApplySelectedPreset();
    bool NormalizeAndValidatePresetName(std::wstring& name, int ignoredIndex) const;
    void ResetToDefaults();
    LRESULT HandlePresetMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam);

    // Event-based, privacy-preserving geometry diagnostics. No URLs or text.
    void LogWindowState(std::string_view event, const std::string& details = {});
    void ToggleMaximizedLogged(const char* reason);
    void SaveConfiguration();
    void ApplyPreset(const Preset& preset);
    Preset CapturePreset(const std::wstring& name) const;
    void SetControlFont(HWND control, HFONT font = nullptr) const;
    HWND CreateThemedButton(HWND parent, const wchar_t* text, int id) const;
    HWND CreateLabel(HWND parent, const wchar_t* text) const;
    void CenterOwnedWindow(HWND window, int width, int height) const;
    void ShowError(const wchar_t* title, const wchar_t* message, HRESULT result = S_OK) const;

    std::optional<RECT> lastSavedWindowRect_;
    bool lastSavedMaximized_ = false;
    bool windowDragActive_ = false;
    bool windowDragCtrlUsed_ = false;
    bool windowDragSnapped_ = false;
    RECT windowDragStartRect_{};
    RECT lastSnapRequested_{};
    RECT lastSnapResult_{};
    HINSTANCE instance_ = nullptr;
    HWND mainWindow_ = nullptr;
    HWND addressEdit_ = nullptr;
    WNDPROC oldAddressProc_ = nullptr;
    HWND tabControl_ = nullptr;
    HWND goButton_ = nullptr;
    HWND addTabButton_ = nullptr;
    HWND minimizeButton_ = nullptr;
    HWND maximizeButton_ = nullptr;
    HWND closeButton_ = nullptr;
    HWND starButton_ = nullptr;
    HWND bookmarkButton_ = nullptr;
    HWND presetButton_ = nullptr;
    HWND settingsButton_ = nullptr;
    HWND settingsWindow_ = nullptr;
    HWND bookmarkWindow_ = nullptr;
    HWND presetWindow_ = nullptr;
    HFONT uiFont_ = nullptr;
    HFONT titleFont_ = nullptr;
    HICON largeIcon_ = nullptr;
    HICON smallIcon_ = nullptr;
    UINT dpi_ = 96;
    int tabRowHeight_ = 40;
    int navigationRowHeight_ = 44;
    int chromeHeight_ = 84;
    bool shuttingDown_ = false;
    bool webViewReady_ = false;
    bool webTyping_ = false;
    bool hotkeysStarted_ = false;
    bool inputGuardStarted_ = false;
    bool webViewRecoveryPending_ = false;
    UINT64 webViewGeneration_ = 0;
    bool trayIconAdded_ = false;
    std::wstring webViewVersion_;
    std::wstring lastShownHotkeyErrorSignature_;
    std::wstring currentHotkeyErrorSignature_;
    ULONGLONG hotkeyErrorFirstSeenAt_ = 0;
    ULONGLONG lastHeartbeatTick_ = 0;
    ULONGLONG maximumHeartbeatDelay_ = 0;
    std::unordered_map<std::wstring, std::wstring> knownPageTitles_;
    NOTIFYICONDATAW trayData_{};

    AppState state_;
    ConfigStore config_;
    LogStore logs_{config_.Path()};
    ThemeManager theme_;
    HotkeyManager hotkeys_;
    InputGuard inputGuard_;
    WindowModeController windowModes_;

    wil::com_ptr<ICoreWebView2Environment> webViewEnvironment_;
    wil::com_ptr<ICoreWebView2Controller> webViewController_;
    wil::com_ptr<ICoreWebView2> webView_;
    WebViewZoom webZoom_;
    EventRegistrationToken navigationStartingToken_{};
    EventRegistrationToken navigationCompletedToken_{};
    EventRegistrationToken contentLoadingToken_{};
    EventRegistrationToken sourceChangedToken_{};
    EventRegistrationToken titleChangedToken_{};
    EventRegistrationToken webMessageToken_{};
    EventRegistrationToken fullscreenToken_{};
    EventRegistrationToken newWindowToken_{};
    EventRegistrationToken windowCloseToken_{};
    EventRegistrationToken downloadToken_{};
    EventRegistrationToken processFailedToken_{};

    struct SettingsControls {
        HWND radius = nullptr;
        HWND holeRefresh = nullptr;
        HWND blankPageCheck = nullptr;
        HWND snap = nullptr;
        HWND style = nullptr;
        HWND opacitySlider = nullptr;
        HWND opacityEdit = nullptr;
        HWND opacityLabel = nullptr;
        HWND opacityPercent = nullptr;
        HWND autoPause = nullptr;
        HWND autoFitFullscreen = nullptr;
        HWND lockFullscreenAspect = nullptr;
        HWND fixedZoom = nullptr;
        HWND zoomPercent = nullptr;
        HWND maximizedTopDrag = nullptr;
        HWND typing = nullptr;
        HWND tray = nullptr;
        HWND backgroundMedia = nullptr;
        HWND home = nullptr;
        HWND holdRate = nullptr;
        HWND renderMode = nullptr;
        HWND theme = nullptr;
        HWND diagnostics = nullptr;
        HWND logAutoClean = nullptr;
        HWND logRetention = nullptr;
        HWND about = nullptr;
        HWND repository = nullptr;
        std::array<HWND, kHotkeyCount> hotkeys{};
        std::array<HWND, kHotkeyCount> hotkeyEnabled{};
    } settingsControls_;
    std::optional<HotkeyAction> captureAction_;
#ifdef XIAOCHUANG_SMOKE_TEST
    std::array<UINT, kHotkeyCount> smokeHotkeyCounts_{};
    bool smokeNavigationComplete_ = false;
#endif
    bool updatingSettingsControls_ = false;
    bool waitingForTabContent_ = false;
    bool contentProbePending_ = false;
    UINT64 contentProbeSerial_ = 0;
    ULONGLONG lastContentRecoveryTick_ = 0;
    UINT64 waitingNavigationId_ = 0;
    ULONGLONG contentWaitStartedAt_ = 0;
    // Native child controls retain their IDs, messages and check states. Only
    // their positions and the surrounding card/navigation surfaces change.
    struct SettingsPlacement {
        HWND control = nullptr;
        RECT logicalRect{};
    };
    struct SettingsSection {
        std::wstring title;
        int top = 0;
        int bottom = 0;
        HWND navigation = nullptr;
    };
    std::vector<SettingsPlacement> settingsPlacements_;
    std::vector<SettingsSection> settingsSections_;
    int settingsContentHeight_ = 0;
    int settingsSidebarWidth_ = 0;
    size_t settingsActiveSection_ = 0;
    int settingsScrollPosition_ = 0;

    struct BookmarkControls {
        HWND list = nullptr;
        HWND title = nullptr;
        HWND url = nullptr;
    } bookmarkControls_;
    int selectedBookmark_ = -1;

    struct PresetControls {
        HWND list = nullptr;
        HWND name = nullptr;
    } presetControls_;
    int selectedPreset_ = -1;

    HANDLE singleInstanceMutex_ = nullptr;
};

} // namespace xiaochuang
