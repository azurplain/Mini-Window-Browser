#pragma once

#include "AppModel.h"
#include "CoreLogic.h"
#include "BrowserLayout.h"
#include "ConfigStore.h"
#include "HotkeyManager.h"
#include "InputGuard.h"
#include "LogStore.h"
#include "ThemeManager.h"
#include "SupportCodes.h"
#include "WindowModeController.h"
#include "WebViewZoom.h"

#include <WebView2.h>
#include <shellapi.h>
#include <wil/com.h>
#include <wil/result.h>
#include "VisualHost.h"

#include <array>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <span>
#include <unordered_map>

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
        More = 1012,
        TabList = 1013,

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
        SettingsHoverOpacity = 2026,
        SettingsReadStats = 2027,
        SettingsCopyStats = 2028,
        SettingsSupport = 2029,
        SettingsJumpBase = 2050,
        SettingsJumpPanel = 2060,
        SettingsClip = 2061,
        SettingsSheet = 2062,
        SettingsHotkeyBase = 2100,
        SettingsHotkeyEnabledBase = 2200,

        BookmarkList = 3001,
        BookmarkTitle = 3002,
        BookmarkUrl = 3003,
        BookmarkSave = 3004,
        BookmarkOpen = 3005,
        BookmarkDelete = 3006,
        BookmarkNew = 3007,
        BookmarkSearch = 3008,
        BookmarkCurrent = 3009,

        PresetList = 4001,
        PresetName = 4002,
        PresetApply = 4003,
        PresetAdd = 4004,
        PresetSaveName = 4005,
        PresetDelete = 4006,
        PresetReset = 4007,
        PresetSearch = 4008,
        PresetUpdate = 4009,
    };

    static constexpr UINT kConfigSaved = WM_APP + 85;
    static constexpr UINT kTrayMessage = WM_APP + 60;
    static constexpr UINT kShowRegistrationErrors = WM_APP + 61;
    static constexpr UINT kCloseTabMessage = WM_APP + 62;
    static constexpr UINT kShowExistingInstance = WM_APP + 63;
    static constexpr UINT kDeferredNewTabMessage = WM_APP + 67;
    static constexpr UINT kRecreateWebViewMessage = WM_APP + 68;
    // +70 through +75 are reserved for the existing window smoke build.
    static constexpr UINT kBrowserErrorMessage = WM_APP + 82;
    static constexpr UINT kFullscreenChangedMessage = WM_APP + 83;
    static constexpr UINT kApplyFullscreenFitMessage = WM_APP + 84;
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
    static constexpr UINT_PTR kTrayRetryTimerId = 4410;
    static constexpr UINT_PTR kStatsTimerId = 4411;
    static constexpr UINT_PTR kSettingsScrollTimerId = 4412;
    static constexpr UINT_PTR kLogFeedbackTimerId = 4413;
    static constexpr UINT_PTR kBoundsRetryTimerId = 4414;
    static constexpr UINT_PTR kVisibilityRetryTimerId = 4415;
    static constexpr UINT_PTR kTabSelectionSaveTimerId = 4416;
    static constexpr UINT_PTR kConfigTimerId = 4417;
    static constexpr UINT_PTR kReturnFocusTimer = 14801;
    static_assert([] {
        constexpr UINT_PTR timers[] = {kHotkeyHoldTimerId, kImmersionTimerId, kInputFallbackTimerId,
            kSettingsSaveTimerId, kInputDebounceTimerId, kContentWaitTimerId, kHotkeyRegistrationRetryTimerId,
            kContentProbeTimerId, kContentHealthTimerId, kTrayRetryTimerId, kStatsTimerId, kSettingsScrollTimerId,
            kLogFeedbackTimerId, kBoundsRetryTimerId, kVisibilityRetryTimerId,
            kTabSelectionSaveTimerId, kConfigTimerId, kReturnFocusTimer};
        for (size_t i = 0; i < std::size(timers); ++i)
            for (size_t j = i + 1; j < std::size(timers); ++j)
                if (timers[i] == timers[j]) return false;
        return true;
    }(), "Timer IDs must be distinct");

    static LRESULT CALLBACK MainWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK SettingsWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK SupportWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK SettingsSurfaceProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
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
    void PaintTabStrip(HWND window, HDC dc);
    void DrawTabSlot(DRAWITEMSTRUCT item);
    void DrawOwnerItem(const DRAWITEMSTRUCT& item);
    LRESULT HitTest(LPARAM lParam) const;
    LRESULT ResizeHitTest(POINT clientPoint) const;

    void InitializeWebView();
    void ConfigureWebViewEvents();
    void FinishInitialNavigation();
    void ResizeWebView(const RECT* knownClient = nullptr);
    void SyncWebViewVisibility();
    void NotifyWebViewPosition();
    void LogHostScale();
    void TrackControllerWrite(UINT_PTR timer, std::optional<HRESULT> result, bool completed);
    ControllerRetry boundsRetry_, visibilityRetry_;
    BrowserVisibility webViewVisible_;
    BrowserBounds webViewBounds_;
    ULONGLONG environmentStarted_ = 0;
    void ExecuteScript(const std::wstring& script);
    void ExecuteMediaAction(HotkeyAction action, HotkeyGesture gesture);
    void RequestMediaDiagnostics();
    void LogRuntimeState();
    void LogFeedback(const wchar_t* message);
    void ShowLogMenu();
    void SetVideoSnapshot(std::wstring value = {}, std::string_view fields = {},
                          const wchar_t* feedback = nullptr);
    void CopyStatusSummary();
    bool hostConfigured_ = false;
    RenderMode runtimeRenderMode_ = RenderMode::AutomaticGpu;
    UINT64 statsSerial_ = 0;
    OneShotDeadline statsDeadline_, logFeedbackDeadline_;
    std::wstring videoSnapshot_;
    void HandleWebMessage(ICoreWebView2WebMessageReceivedEventArgs* args, UINT64 frame);
    void ObserveWebFrame(ICoreWebView2FrameCreatedEventArgs* args, UINT64 generation);
    void QueueFullscreenUpdate();
    void HandleWebFullscreenChanged();
    void ApplyPendingFullscreenFit();
    bool fullscreenMessagePending_ = false;
    std::optional<PendingVideoFit> pendingVideoFit_;
    void HandleProcessFailure(COREWEBVIEW2_PROCESS_FAILED_KIND kind);
    void RecreateWebView();
    void RequestWebViewRecovery(WebViewRecovery::Cause cause = WebViewRecovery::Cause::Required);
    void ProbeWebViewResponsiveness();
    void OpenLogFolder();
    void CloseWebView();

    void CreateNewTab(const std::wstring& url, const std::wstring& title, bool activate);
    void CloseTab(int index);
    void CloseOtherTabs(int index);
    void CloseAllTabs();
    void SwitchTab(int index);
    void ActivateTab(int index);
    TabSelectionSave tabSelectionSave_;
    void UpdateCurrentTabTitle(const std::wstring& title);
    void UpdateCurrentTabUrl(const std::wstring& url);
    void RebuildTabControl();
    void SyncTabStrip();
    void ShowTabList(HWND anchor, bool compact);
    void SyncAddress(bool force);
    void FocusAddress();
    BrowserCommand BrowserShortcut(UINT key) const;
    void RunBrowserCommand(BrowserCommand command);
    void ReopenTabs();
    LastClosedTabs lastClosed_;
    void ReturnToPage();
    void RefreshToolbarHints();
    void HandleTabMouseDown(LPARAM lParam);
    void ShowTabContextMenu(POINT screenPoint);
    std::wstring SuggestedTitleForUrl(const std::wstring& url) const;
    std::wstring CurrentUrl() const;
    std::wstring CurrentTitle() const;

    void NavigateAddressBar();
    void UpdateBookmarkStar();
    void ToggleCurrentBookmark();
    void ShowBookmarkMenu();
    enum class NavigationOrigin { User, TabSwitch, Bootstrap };
    bool NavigateTo(const std::wstring& url, NavigationOrigin origin = NavigationOrigin::User);
    void BeginContentWait();
    void EndContentWait();
    void InvalidateLoadingIndicator();
    void ToggleHidden();
    void SetHidden(bool hidden);
    void ToggleImmersion();
    ULONGLONG focusDeadline_ = 0;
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
    void ShowSupportWindow();
    bool CreateSettingsControls(HWND owner);
    void StopSettingsScroll();
    void ReadWheelOptions();
    void ScrollSettingsWheel(int delta);
    void HandleSettingsScrollTick();
    LRESULT PaintPopupSurface(HWND window, UINT message, WPARAM wParam);
    void ReadSettingsControls();
    void LayoutSettings(int scroll, bool resize = false, int jump = -1);
    void RevealSetting(HWND control);
    void UpdateSettingsFields();
    void SelectSettingsSection(int section);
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
    void LayoutLibrary(HWND window, bool preset);
    void NewBookmark(bool current);
    void RefreshBookmarkActions();
    void LoadSelectedBookmark();
    LRESULT HandleBookmarkMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam);

    void ShowPresetWindow();
    void CreatePresetControls(HWND window);
    void RebuildPresetList();
    void RefreshPresetActions();
    void LoadSelectedPreset();
    void AddCurrentPreset();
    void ApplySelectedPreset();
    bool NormalizeAndValidatePresetName(std::wstring& name, int ignoredIndex) const;
    void ResetToDefaults();
    LRESULT HandlePresetMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam);

    // Event-based, privacy-preserving geometry diagnostics. No URLs or text.
    void LogWindowState(std::string_view event, const std::string& details = {});
    void ToggleMaximizedLogged(const char* reason);
    void RememberWindowState();
    void SaveConfiguration(bool background = false);
    void ReportConfigSave(bool success);
    void ArmConfigTimer(UINT delay);
    ConfigSaveSchedule configSaves_;
    OneShotDeadline configDeadline_;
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
    HWND moreButton_ = nullptr;
    HWND tabListButton_ = nullptr;
    HWND hints_ = nullptr;
    std::wstring tabHint_;
    BrowserLayout layout_{};
    int toolbarWidth_ = 0;
    UINT toolbarDpi_ = 0;
    int toolbarCount_ = 0;
    int firstTab_ = 0;
    int hotTabSlot_ = -1;
    bool hotTabClose_ = false;
    bool tabItemsDirty_ = true;
    bool syncingTabs_ = false;
    bool syncingAddress_ = false;
    bool editingAddress_ = false;
    bool composingAddress_ = false;
    HWND addTabButton_ = nullptr;
    HWND minimizeButton_ = nullptr;
    HWND maximizeButton_ = nullptr;
    HWND closeButton_ = nullptr;
    HWND starButton_ = nullptr;
    HWND bookmarkButton_ = nullptr;
    HWND presetButton_ = nullptr;
    HWND settingsButton_ = nullptr;
    HWND settingsWindow_ = nullptr;
    HWND supportWindow_ = nullptr;
    SupportCodes supportCodes_;
    HWND bookmarkWindow_ = nullptr;
    HWND presetWindow_ = nullptr;
    HFONT FontForDpi(UINT dpi, bool heading = false) const;
    mutable std::unordered_map<UINT, std::array<HFONT, 2>> fonts_;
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
    WebTypingState webTyping_;
    UINT64 nextFrameId_ = 0;
    bool hotkeysStarted_ = false;
    bool inputGuardStarted_ = false;
    WebViewRecovery recovery_;
#ifdef XC_VISUAL
    VisualHost visualHost_;
#endif
    UINT64 webViewGeneration_ = 0;
    bool trayIconAdded_ = false;
    UINT taskbarCreated_ = 0;
    int trayRetries_ = 0;
    bool configError_ = false;
    void RefreshWindowCaption();
    std::wstring webViewVersion_;
    std::wstring lastShownHotkeyErrorSignature_;
    std::wstring currentHotkeyErrorSignature_;
    ULONGLONG hotkeyErrorFirstSeenAt_ = 0;
    ULONGLONG lastHeartbeatTick_ = 0;
    ULONGLONG maximumHeartbeatDelay_ = 0;
    std::unordered_map<std::wstring, std::wstring> knownPageTitles_;
    NOTIFYICONDATAW trayData_{};

    AppState state_;
    BookmarkIndex bookmarkIndex_;
    ConfigStore config_;
    SessionWriter sessionWriter_{config_};
    LogStore logs_{config_.Path()};
    ThemeManager theme_;
    HotkeyManager hotkeys_;
    InputGuard inputGuard_;
    WindowModeController windowModes_;

    wil::com_ptr<ICoreWebView2Environment> webViewEnvironment_;
    wil::com_ptr<ICoreWebView2Controller> webViewController_;
    wil::com_ptr<ICoreWebView2> webView_;
    WebViewZoom webZoom_;
    EventRegistrationToken acceleratorToken_{};
    EventRegistrationToken navigationStartingToken_{};
    EventRegistrationToken navigationCompletedToken_{};
    EventRegistrationToken contentLoadingToken_{};
    EventRegistrationToken sourceChangedToken_{};
    EventRegistrationToken titleChangedToken_{};
    EventRegistrationToken webMessageToken_{};
    EventRegistrationToken frameCreatedToken_{};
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
        HWND fadeNote = nullptr;
        HWND hoverLabel = nullptr;
        HWND hoverEdit = nullptr;
        HWND hoverPercent = nullptr;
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
        std::array<HWND, kHotkeyCount> hotkeys{};
        std::array<HWND, kHotkeyCount> hotkeyEnabled{};
    } settingsControls_;
    std::optional<HotkeyAction> captureAction_;
#ifdef XIAOCHUANG_SMOKE_TEST
    std::array<UINT, kHotkeyCount> smokeHotkeyCounts_{};
    bool smokeNavigationComplete_ = false;
#endif
    bool updatingSettingsControls_ = false;
    TabLoadIndicator tabLoad_;
    bool contentProbePending_ = false;
    UINT64 contentProbeSerial_ = 0;
    bool minimized_ = false;
    NavigationTracker navigation_;
    UINT_PTR tabRevision_ = 1;
    BrowserCommandQueue browserCommands_;
    std::deque<DeferredPageAction> pendingPageActions_;
    struct BrowserError {
        UINT64 generation;
        std::wstring title;
        std::wstring message;
        HRESULT result;
    };
    std::deque<BrowserError> browserErrors_;
    bool showingBrowserError_ = false;
    void QueueBrowserError(const wchar_t* title, const wchar_t* message, HRESULT result = S_OK);
    void ShowNextBrowserError();
    void QueuePageAction(int closeIndex, std::wstring url = {});
    OneShotDeadline healthDeadline_, probeDeadline_;
    UINT64 fullscreenSerial_ = 0;
    void CancelHealthCheck();
    void ScheduleHealthCheck(UINT retryDelay = 0);
    struct Placement {
        HWND window = nullptr;
        RECT before{}, after{};
        bool optional = false;
    };
    static bool PositionChildren(std::span<const Placement> placements, bool force = false);
    struct SettingsItem {
        HWND control;
        RECT bounds;
        bool heading;
        bool combo;
        bool fadeOnly;
        RECT placed;
    };
    SettingsGap fadeGap_;
    SettingsViewport settingsView_;
    SettingsScrollAnchor settingsAnchor_;
    SettingsLayout settingsLayout_;
    SettingsWheel settingsWheel_;
    HWND settingsDropDown_ = nullptr;
    UINT wheelLines_ = 3;
    bool animateWheel_ = false;
    HWND settingsClip_ = nullptr;
    HWND settingsSheet_ = nullptr;
    std::vector<SettingsItem> settingsItems_;
    std::array<HWND, 5> settingsLinks_{};
    std::array<int, 5> settingsSections_{};
    HWND settingsPanel_ = nullptr;
    int selectedSection_ = 0;
    UINT settingsBaseDpi_ = 96;
    UINT settingsLayoutDpi_ = 96;
    int settingsBaseHeight_ = 0;
    bool settingsLayoutBusy_ = false;
    OneShotDeadline settingsSaveDeadline_;

    struct LibraryPositions {
        UINT dpi = 0;
        LibraryLayout layout{};
    };

    struct BookmarkControls {
        LibraryPositions positions;
        HWND search = nullptr;
        HWND titleLabel = nullptr;
        HWND urlLabel = nullptr;
        HWND note = nullptr;
        HWND list = nullptr;
        HWND title = nullptr;
        HWND url = nullptr;
    } bookmarkControls_;
    int selectedBookmark_ = -1;

    struct PresetControls {
        LibraryPositions positions;
        HWND search = nullptr;
        HWND nameLabel = nullptr;
        HWND note = nullptr;
        HWND list = nullptr;
        HWND name = nullptr;
    } presetControls_;
    int selectedPreset_ = -1;

    HANDLE singleInstanceMutex_ = nullptr;
};

} // namespace xiaochuang
