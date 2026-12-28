#pragma once

#include "AppModel.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace xiaochuang {

// KillTimer cannot retract a WM_TIMER already posted to the UI thread.
struct OneShotDeadline {
    ULONGLONG due = 0;
    void Arm(ULONGLONG now, UINT delay) { due = now + delay; }
    void Cancel() { due = 0; }
    bool Consume(ULONGLONG now) {
        if (!due || now < due) return false;
        Cancel();
        return true;
    }
};

// The top document uses zero. Each embedded document gets an independent
// identity; a delayed blur or frame removal must not clear a newer editor.
struct WebTypingState {
    std::optional<UINT64> owner;

    bool Update(UINT64 frame, bool typing) {
        if (typing) owner = frame;
        else if (owner == frame) owner.reset();
        return owner.has_value();
    }
    void Reset() { owner.reset(); }
};

struct NavigationTracker {
    UINT64 current = 0;
    UINT64 revision = 0;
    bool awaitingStart = false;
    bool provisional = false;

    void Requested(std::wstring key = {});
    bool Started(UINT64 id, bool redirect = false, const std::wstring& key = {});
    bool SameDocument(const std::wstring& key);
    void ClearPending();
    bool Accepts(UINT64 id) const { return !awaitingStart && id == current; }
    bool Committed(UINT64 id) {
        if (!Accepts(id)) return false;
        provisional = false;
        return true;
    }
    bool ReadyForPageEvents() const { return !awaitingStart && !provisional; }

private:
    std::wstring pending_;
    std::vector<std::wstring> superseded_;
};

// Only the latest close operation is kept, in memory. No history is written
// to config.ini or the log. The saved indexes remain useful for bulk undo.
struct LastClosedTabs {
    struct Entry { int position; TabData tab; };
    std::vector<Entry> entries;
    int preferred = -1;
    std::wstring replacement;

    void Capture(const std::vector<TabData>& tabs, int active, int closeOne, int keep,
                 const std::wstring& home);
    int Restore(std::vector<TabData>& tabs, int current);
};

enum class BrowserCommand { None, Address, NewTab, CloseTab, Reopen, Next, Previous };
BrowserCommand LocalBrowserCommand(UINT key, UINT modifiers,
    const std::array<HotkeyBinding, kHotkeyCount>& bindings);

struct DeferredPageAction {
    UINT64 generation;
    UINT64 document;
    UINT_PTR tabs;
    int index;
    std::wstring url;
    bool Current(UINT64 host, const NavigationTracker& nav, UINT_PTR list) const {
        return generation == host && document == nav.revision && tabs == list && nav.ReadyForPageEvents();
    }
};

constexpr bool IsCurrentFullscreenFit(UINT64 expected, UINT64 current,
                                      bool fullscreen, bool enabled) {
    return expected == current && fullscreen && enabled;
}

struct PendingVideoFit {
    UINT64 serial;
    double aspect;
    enum class Action { Ignore, Wait, Apply };

    Action Next(UINT64 latest, bool fullscreen, bool enabled, WindowMode mode,
                bool minimized, bool dragging) const {
        if (!IsCurrentFullscreenFit(serial, latest, fullscreen, enabled) ||
            dragging || !(aspect > 0.1 && aspect < 10.0)) return Action::Ignore;
        if (minimized || mode != WindowMode::Normal) return Action::Wait;
        return Action::Apply;
    }
};

struct WindowPresentation {
    bool chrome;
    bool clickThrough;
    BYTE alpha;
};

constexpr WindowPresentation PresentWindow(WindowMode mode, int opacity, bool hovered,
                                           int hoverOpacity = 0) {
    const bool fade = mode == WindowMode::ImmersionAutoHide;
    const bool immersive = fade || mode == WindowMode::ImmersionHole;
    if (hovered && hoverOpacity < opacity) opacity = hoverOpacity;
    const int percent = opacity < 0 ? 0 : (opacity > 100 ? 100 : opacity);
    return {!immersive, immersive,
            static_cast<BYTE>(fade ? (percent * 255 + 50) / 100 : 255)};
}

enum class WindowEvent {
    ToggleMaximize,
    ToggleImmersion,
    Hide,
    Show,
};

struct WindowStateSnapshot {
    WindowMode visibleMode = WindowMode::Normal;
    bool hidden = false;
    WindowMode returnFromImmersion = WindowMode::Normal;

    constexpr bool Immersive() const noexcept {
        return visibleMode == WindowMode::ImmersionHole || visibleMode == WindowMode::ImmersionAutoHide;
    }
    constexpr bool RestoreMaximized() const noexcept {
        return (Immersive() ? returnFromImmersion : visibleMode) == WindowMode::Maximized;
    }
};

// A video may temporarily change the physical size without changing the
// session/preset rectangle. Only an actual manual change commits that size.
struct WindowGeometry {
    RECT normal{100, 100, 1100, 700};
    std::optional<RECT> video;
    const RECT& DisplayRect() const noexcept { return video ? *video : normal; }
    void Observe(const RECT& current, bool userChanged = false) noexcept {
        if (userChanged) video.reset();
        if (!video) normal = current;
    }
    void Fit(const RECT& current, const RECT& target) noexcept {
        Observe(current);
        video = target;
    }
};

WindowStateSnapshot ReduceWindowState(WindowStateSnapshot state, WindowEvent event,
                                      ImmersionStyle immersionStyle);

enum class HoldGestureResult {
    None,
    Tap,
    HoldStart,
    HoldStop,
};

class HoldGestureState {
public:
    void Press(std::uint64_t nowMilliseconds);
    HoldGestureResult Tick(std::uint64_t nowMilliseconds);
    HoldGestureResult Release();
    void Cancel() noexcept;

private:
    bool pressed_ = false;
    bool holding_ = false;
    std::uint64_t pressedAt_ = 0;
};

enum class MediaSite {
    Bilibili,
    Douyin,
    YouTube,
    GenericHtml5,
};

MediaSite SelectMediaSite(std::wstring host);

struct VideoCandidate {
    bool playing = false;
    bool visible = true;
    double visibleArea = 0;
    std::uint64_t lastInteraction = 0;
};

struct MouseButtonTransition {
    UINT virtualKey = 0;
    bool down = false;
};

std::optional<size_t> SelectActiveVideo(const std::vector<VideoCandidate>& candidates);
std::vector<MouseButtonTransition> DecodeRawMouseButtons(std::uint16_t buttonFlags);
bool IsEditableClassName(std::wstring className);
bool IsImeClassName(std::wstring className);
constexpr bool DueForInputCheck(bool sameTarget, bool focusChanged, ULONGLONG elapsed) {
    return !sameTarget || focusChanged || elapsed >= 2000;
}
bool IsLikelyAutomationTextInput(bool semanticTextControl, bool keyboardFocusable,
                                 bool writableValuePattern, bool textPatternAvailable = false);
bool ShouldInspectTextInputProcess(bool foregroundIsApplication, bool externalObservationArmed);
bool ShouldApplyWebTypingGuard(bool webTyping, bool applicationForeground);
bool ShouldRecoverStaleKeyDown(bool knownDown, bool matchingGesturePending,
                               bool asynchronousKeyDown);
bool ShouldForceReleaseMessageGesture(std::uint64_t elapsedMilliseconds,
                                      bool asynchronousKeyDown);
bool IsUsableTextCaret(const RECT& caretRect, const RECT& clientRect,
                       bool caretOwnsKeyboardFocus);
enum class HoleCoverage { Outside, Partial, Full };
HoleCoverage ClassifyHole(const RECT& bounds, POINT center, int radius);
constexpr bool HoleNeedsUpdate(HoleCoverage applied, HoleCoverage next) {
    return next == HoleCoverage::Partial || next != applied;
}

constexpr bool ShouldRenderWebView(bool hidden, bool minimized, bool backgroundMedia) {
    return backgroundMedia || (!hidden && !minimized);
}
bool MatchesLibraryFilter(const std::wstring& value, const std::wstring& query);
int SelectionAfterRemoval(int selected, int removed);
int ParseSettingNumber(const std::wstring& text, int fallback);
bool IsSupportedWebNavigationUrl(std::wstring url);
std::wstring TrimWhitespace(std::wstring value);
bool HasPresetNameConflict(const std::vector<std::wstring>& names,
                           const std::wstring& candidate, size_t ignoredIndex = SIZE_MAX);

RECT CalculateRestoredDragRect(const RECT& maximizedRect, const RECT& normalRect,
                               POINT cursor, const RECT& workArea, int chromeHeight);
// contentBorder is the frame band kept outside the WebView on the left, right
// and bottom edges, so the page viewport is smaller than the window. Every
// window<->viewport conversion must pass it or the two drift apart.
SIZE CalculateAspectFitWindowSize(int preferredWidth, int chromeHeight, int contentBorder,
                                  double aspectRatio, int maximumWidth, int maximumHeight);
bool ShouldApplyVideoFullscreenFit(WindowMode visibleMode, bool webFullscreen,
                                   bool autoFitEnabled, double aspectRatio);
RECT PositionAspectFitRect(const RECT& currentRect, SIZE targetSize,
                           const RECT& monitorRect, const RECT& workArea,
                           int edgeThreshold);
RECT ConstrainAspectSizingRect(RECT proposedRect, UINT sizingEdge, int chromeHeight,
                               int contentBorder, double aspectRatio);
// Immersion hides the chrome and the frame, so the returned window rect is the
// normal-mode content rectangle: the viewport is not resized on the switch.
RECT CalculateImmersionRect(const RECT& normalRect, const RECT& monitorRect,
                            int chromeHeight, int contentBorder, int snapThreshold);
// Keep saved geometry within the physical monitor (not the taskbar work area).
// Also used by the native window controller for restoring startup coordinates.
RECT ClampWindowRectToArea(RECT rect, const RECT& area);

} // namespace xiaochuang
