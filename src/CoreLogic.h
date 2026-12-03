#pragma once

#include "AppModel.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace xiaochuang {

enum class WindowEvent {
    ToggleMaximize,
    ToggleImmersion,
    Hide,
    Show,
};

struct WindowStateSnapshot {
    WindowMode visibleMode = WindowMode::Normal;
    bool hidden = false;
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
bool IsHoleMaskColumnTransparent(int coordinate, int transparencyPercent);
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
