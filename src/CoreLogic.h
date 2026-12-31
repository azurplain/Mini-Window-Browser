#pragma once

#include "AppModel.h"

#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <vector>

namespace xiaochuang {

// KillTimer cannot retract a WM_TIMER already posted to the UI thread.
struct OneShotDeadline {
    ULONGLONG due = 0;
    void Arm(ULONGLONG now, UINT delay) { due = now + delay; }
    void Cancel() { due = 0; }
    bool Ready(ULONGLONG now) const { return due && now >= due; }
    bool Consume(ULONGLONG now) {
        if (!Ready(now)) return false;
        Cancel();
        return true;
    }
};

// One visible loading stripe for a burst of tab switches. Begin/End
// return true only when the toolbar actually needs a new appearance.
class TabLoadIndicator {
public:
    bool Active() const { return deadline_.due != 0; }
    bool Begin(ULONGLONG now, UINT delay) {
        const bool show = !Active();
        started_ = now;
        deadline_.Arm(now, delay);
        return show;
    }
    bool TimedOut(ULONGLONG now) const { return deadline_.Ready(now); }
    ULONGLONG Elapsed(ULONGLONG now) const { return Active() && now >= started_ ? now - started_ : 0; }
    bool End() {
        if (!Active()) return false;
        deadline_.Cancel();
        return true;
    }
private:
    OneShotDeadline deadline_;
    ULONGLONG started_ = 0;
};

// Only selection changes are coalesced. A tab edit or any other full save
// writes the latest model immediately and supersedes this pending save.
class TabSelectionSave {
public:
    static constexpr UINT quietMs = 180;
    static constexpr UINT maxMs = 800;

    // Zero requests an immediate save even if WM_TIMER is starved by input.
    UINT Schedule(ULONGLONG now) {
        if (!due_) limit_ = now + maxMs;
        if (now >= limit_) return 0;
        due_ = (std::min)(limit_, now + quietMs);
        return static_cast<UINT>(due_ - now);
    }
    bool Pending() const { return due_ != 0; }
    bool Ready(ULONGLONG now) const { return Pending() && now >= due_; }
    bool Cancel() {
        const bool wasPending = due_ != 0;
        limit_ = due_ = 0;
        return wasPending;
    }
private:
    ULONGLONG limit_ = 0, due_ = 0;
};

// Keep one follow-up request without capturing stale window geometry or
// copying large models while a previous snapshot is still being written.
class ConfigSaveSchedule {
public:
    enum class Next { Idle, Resubmit, Retry };
    bool Defer(bool background, bool busy) {
        queued_ = background && busy;
        return queued_;
    }
    Next Finish(bool success) {
        if (success) failures_ = 0;
        if (queued_) {
            queued_ = false;
            return Next::Resubmit;
        }
        if (success || failures_ == std::size(delays_)) return Next::Idle;
        ++failures_;
        return Next::Retry;
    }
    UINT Delay() const { return failures_ ? delays_[failures_ - 1] : 0; }

private:
    static constexpr UINT delays_[] = {250, 1000, 3000};
    size_t failures_ = 0;
    bool queued_ = false;
};

// A transient controller error must not leave the last resize unapplied.
// Retry the latest desired state, never a saved rectangle or visibility value.
class ControllerRetry {
public:
    UINT Failed(ULONGLONG now) {
        constexpr UINT delays[] = {50, 200, 800};
        if (timer_.due || attempts_ == std::size(delays)) return 0;
        const UINT delay = delays[attempts_++];
        timer_.Arm(now, delay);
        return delay;
    }
    bool Consume(ULONGLONG now) { return timer_.Consume(now); }
    bool Reset() {
        const bool armed = timer_.due != 0;
        timer_.Cancel();
        attempts_ = 0;
        return armed;
    }
private:
    OneShotDeadline timer_;
    size_t attempts_ = 0;
};

// A failed probe belongs to the page that timed out. A manual repair or
// browser-process exit belongs to the controller and must survive a tab switch.
class WebViewRecovery {
public:
    enum class Cause { Timeout, Required };
    enum class Decision { Rebuild, Recheck, Stop };

    static constexpr UINT cooldown = 60000;
    bool Pending() const { return queued_.has_value(); }

    template<class Post>
    bool Request(Cause cause, Post post) {
        if (queued_) {
            if (cause == Cause::Required) queued_ = cause;
            return true;
        }
        if (!post(++ticket_)) return false;
        queued_ = cause;
        return true;
    }
    void CancelTimeout() {
        if (queued_ == Cause::Timeout) queued_.reset();
    }
    void ClearQueue() { queued_.reset(); }

    bool Dispatch(UINT_PTR ticket, bool visible, ULONGLONG now) {
        if (!queued_ || ticket != ticket_) return false;
        const bool automatic = *queued_ == Cause::Timeout;
        queued_.reset();
        if (automatic && !visible) return false;
        // Start the cooldown only for a rebuild that actually runs.
        if (automatic) nextAllowed_ = now + cooldown;
        checkingReplacement_ = automatic;
        return true;
    }

    // Never loop on an unresponsive replacement. A successful probe, a
    // user navigation or returning to the window permits a fresh attempt.
    void Resume() { checkingReplacement_ = false; }
    bool CheckingReplacement() const { return checkingReplacement_; }
    UINT Remaining(ULONGLONG now) const {
        return nextAllowed_ > now ? static_cast<UINT>(nextAllowed_ - now) : 0;
    }
    Decision OnTimeout(ULONGLONG now) const {
        if (checkingReplacement_) return Decision::Stop;
        return Remaining(now) ? Decision::Recheck : Decision::Rebuild;
    }

private:
    std::optional<Cause> queued_;
    UINT_PTR ticket_ = 0;
    ULONGLONG nextAllowed_ = 0;
    bool checkingReplacement_ = false;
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

// A synchronous WebView call can pump messages. A new controller may reuse
// a document number, and a new request may reuse exactly the same URL.
struct NavigationStamp {
    UINT64 generation, revision;
    bool Current(UINT64 host, const NavigationTracker& nav) const {
        return generation == host && revision == nav.revision;
    }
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

// WebView accelerators must return before changing the focused page. Only
// adjacent relative steps can share a message. A close/new command is a barrier.
class BrowserCommandQueue {
public:
    struct Entry {
        UINT_PTR ticket, revision;
        BrowserCommand command;
        int target;
    };

    static int Step(BrowserCommand command, int index, int count) {
        if (count < 2 || index < 0 || index >= count) return -1;
        if (command == BrowserCommand::Next) return index + 1 == count ? 0 : index + 1;
        if (command == BrowserCommand::Previous) return index ? index - 1 : count - 1;
        return -1;
    }

    template<class Post>
    bool Request(BrowserCommand command, int index, int count, UINT_PTR revision, Post post) {
        if (command == BrowserCommand::None) return false;
        const int target = Step(command, index, count);
        if (target >= 0 && !pending_.empty()) {
            auto& last = pending_.back();
            if (last.revision == revision && last.target >= 0) {
                last.target = Step(command, last.target, count);
                return true;
            }
        }
        pending_.push_back({++serial_, revision, command, target});
        if (post(serial_)) return true;
        pending_.pop_back();
        return false;
    }

    std::optional<Entry> Take(UINT_PTR ticket, UINT_PTR revision) {
        if (pending_.empty() || pending_.front().ticket != ticket) return std::nullopt;
        std::optional<Entry> result;
        if (pending_.front().revision == revision) result.emplace(pending_.front());
        pending_.pop_front();
        return result;
    }
    void Cancel() { pending_.clear(); }

private:
    std::deque<Entry> pending_;
    UINT_PTR serial_ = 0;
};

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

struct ImmersionRefresh {
    UINT intervalMs = 0;
    bool trackCursor = false;
};

// No pointer polling for a fixed alpha or a zero-radius hole. Keep a
// maintenance tick only until a failed alpha/region write has succeeded.
constexpr ImmersionRefresh PlanImmersionRefresh(WindowMode mode, const AppSettings& settings,
                                               int appliedAlpha, bool hasRegion) {
    const auto idle = PresentWindow(mode, settings.autoHideOpacityPercent, false);
    if (!idle.clickThrough) return {};
    if (mode == WindowMode::ImmersionHole && settings.holeRadius > 0)
        return {static_cast<UINT>(std::clamp(settings.holeRefreshMs, 10, 100)), true};
    const auto hover = PresentWindow(mode, settings.autoHideOpacityPercent, true, settings.hoverOpacityPercent);
    if (hover.alpha != idle.alpha) return {50, true};
    return {hasRegion || appliedAlpha != idle.alpha ? 50U : 0U, false};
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
