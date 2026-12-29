#include "WindowModeController.h"

#include "CoreLogic.h"

#include <dwmapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>

#pragma comment(lib, "dwmapi.lib")

namespace xiaochuang {

namespace {
constexpr DWORD kNormalStyle = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
constexpr DWORD kPopupStyle = WS_POPUP | WS_CLIPCHILDREN;
constexpr auto kDwmBorderColorAttribute = static_cast<DWMWINDOWATTRIBUTE>(34);
constexpr COLORREF kDwmColorNone = 0xFFFFFFFEU;
}

void WindowModeController::Initialize(HWND window, AppSettings* settings, RECT normalRect,
                                      bool maximized, int chromeHeight, int contentBorder,
                                      VisibilityCallback chromeVisibility,
                                      LayoutCallback layoutCallback) {
    window_ = window;
    settings_ = settings;
    // Startup restores the saved physical-monitor position, including any
    // deliberate overlap with the taskbar. Work-area clamping caused a jump
    // upward after closing a window snapped to the screen bottom.
    geometry_.normal = EnsureVisible(normalRect, false);
    chromeHeight_ = chromeHeight;
    contentBorder_ = contentBorder < 0 ? 0 : contentBorder;
    chromeVisibility_ = std::move(chromeVisibility);
    layoutCallback_ = std::move(layoutCallback);
    systemTray_ = settings ? settings->useSystemTray : false;
    state_.visibleMode = maximized ? WindowMode::Maximized : WindowMode::Normal;
    ApplyVisibleMode(state_.visibleMode, true);
}

void WindowModeController::Shutdown() {
    if (window_) KillTimer(window_, kImmersionTimerId);
    holeShape_.Reset();
    window_ = nullptr;
    settings_ = nullptr;
    chromeVisibility_ = {};
    layoutCallback_ = {};
}

WindowMode WindowModeController::Mode() const noexcept {
    return state_.hidden ? WindowMode::Hidden : state_.visibleMode;
}

void WindowModeController::ToggleMaximized() {
    if (!window_ || IsImmersive()) return;
    if (!IsSeamlessMaximized()) UpdateNormalRectFromWindow();
    state_ = ReduceWindowState(state_, WindowEvent::ToggleMaximize, settings_->immersionStyle);
    ApplyVisibleMode(state_.visibleMode, true);
    if (ShouldApplyVideoFullscreenFit(state_.visibleMode, webFullscreen_,
            settings_ && settings_->autoFitVideoFullscreen, webFullscreenAspect_)) {
        FitWebFullscreenAspect(webFullscreenAspect_);
    }
}

void WindowModeController::ToggleImmersion() {
    SetImmersion(!IsImmersive());
}

void WindowModeController::SetImmersion(bool enabled) {
    if (!window_) return;
    // Web fullscreen is scoped to the WebView content area. Immersion only changes
    // the host window chrome/style, so keep the DOM fullscreen element alive.
    if (enabled == IsImmersive()) {
        if (enabled) RefreshVisualState();
        return;
    }
    if (enabled) {
        // A minimized window's reported location is not a restore position.
        if (IsIconic(window_) || !GetWindowRect(window_, &preImmersionRect_)) return;
        if (state_.visibleMode == WindowMode::Normal) geometry_.Observe(preImmersionRect_);
    }
    state_ = ReduceWindowState(state_, WindowEvent::ToggleImmersion, settings_->immersionStyle);
    ApplyVisibleMode(state_.visibleMode, true);
}

void WindowModeController::SetHidden(bool hidden) {
    if (!window_ || state_.hidden == hidden) return;
    if (hidden) UpdateNormalRectFromWindow();
    state_ = ReduceWindowState(state_, hidden ? WindowEvent::Hide : WindowEvent::Show, settings_->immersionStyle);
    if (state_.hidden) {
        RefreshImmersionTimer();
        ShowWindow(window_, SW_HIDE);
    } else {
        const bool restore = restoreOnShow_ || IsSeamlessMaximized();
        restoreOnShow_ = false;
        ShowWindow(window_, IsIconic(window_) ? SW_RESTORE : SW_SHOWNOACTIVATE);
        ApplyVisibleMode(state_.visibleMode, restore);
    }
}

void WindowModeController::SetSystemTray(bool enabled) {
    if (systemTray_ == enabled) return;
    systemTray_ = enabled;
    if (!window_ || IsImmersive()) return;
    ApplyVisibleMode(state_.visibleMode, false);
}

void WindowModeController::EnterWebFullscreen() {
    if (!window_ || webFullscreen_) return;
    webFullscreen_ = true;
    webFullscreenAspect_ = 0.0;
}

void WindowModeController::LeaveWebFullscreen() {
    if (!window_ || !webFullscreen_) return;
    webFullscreen_ = false;
    CancelVideoFit();
}

void WindowModeController::CancelVideoFit() {
    webFullscreenAspect_ = 0.0;
    if (!window_ || !geometry_.video) return;
    geometry_.video.reset();
    geometry_.normal = EnsureVisible(geometry_.normal, false);
    if (state_.visibleMode == WindowMode::Normal) {
        if (state_.hidden || IsIconic(window_)) restoreOnShow_ = true;
        else ApplyVisibleMode(state_.visibleMode, true);
    }
}

void WindowModeController::FitWebFullscreenAspect(double aspectRatio) {
    if (!window_ || !webFullscreen_ || !std::isfinite(aspectRatio) ||
        aspectRatio <= 0.1 || aspectRatio >= 10.0) return;
    webFullscreenAspect_ = aspectRatio;
    if (state_.hidden || IsIconic(window_) || !ShouldApplyVideoFullscreenFit(state_.visibleMode, webFullscreen_,
            settings_ && settings_->autoFitVideoFullscreen, aspectRatio)) return;

    RECT current{};
    if (!GetWindowRect(window_, &current)) return;
    const RECT monitor = CurrentMonitorRect(false);
    const RECT work = CurrentMonitorRect(true);
    const SIZE target = CalculateAspectFitWindowSize(
        current.right - current.left, chromeHeight_, ContentBorder(), aspectRatio,
        monitor.right - monitor.left, monitor.bottom - monitor.top);
    const RECT desired = PositionAspectFitRect(
        current, target, monitor, work, settings_ ? settings_->snapThreshold : 0);
    if (EqualRect(&desired, &current)) return;
    if (SetWindowPos(window_, nullptr, desired.left, desired.top, desired.right - desired.left,
                     desired.bottom - desired.top, SWP_NOACTIVATE | SWP_NOZORDER))
        geometry_.Fit(current, desired);
}

bool WindowModeController::ConstrainWebFullscreenSizing(UINT sizingEdge, RECT* sizingRect) const {
    if (!sizingRect || !settings_ || !webFullscreen_ ||
        !settings_->autoFitVideoFullscreen || !settings_->lockVideoFullscreenAspect ||
        !std::isfinite(webFullscreenAspect_) || webFullscreenAspect_ <= 0.1) {
        return false;
    }
    const int visibleChromeHeight = IsImmersive() ? 0 : chromeHeight_;
    // Immersion and seamless maximization show the page full-bleed, so the
    // content rectangle has no frame band to compensate for there.
    const int visibleContentBorder = IsImmersive() ? 0 : ContentBorder();
    *sizingRect = ConstrainAspectSizingRect(*sizingRect, sizingEdge, visibleChromeHeight,
                                            visibleContentBorder, webFullscreenAspect_);
    return true;
}

bool WindowModeController::RestoreMaximizedForDrag(POINT cursor) {
    if (!window_ || state_.hidden || state_.visibleMode != WindowMode::Maximized) return false;

    RECT maximizedRect{};
    if (!GetWindowRect(window_, &maximizedRect)) return false;
    HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO monitorInfo{sizeof(monitorInfo)};
    if (!GetMonitorInfoW(monitor, &monitorInfo)) return false;

    geometry_.video.reset();
    geometry_.normal = CalculateRestoredDragRect(maximizedRect, geometry_.normal, cursor,
                                            monitorInfo.rcWork, chromeHeight_);
    state_.visibleMode = WindowMode::Normal;
    ApplyVisibleMode(state_.visibleMode, true);
    return true;
}

void WindowModeController::ApplyPresetGeometry(const RECT& normalRect, bool maximized) {
    if (!window_) return;
    webFullscreen_ = false;
    webFullscreenAspect_ = 0;
    geometry_.video.reset();
    restoreOnShow_ = false;
    // Presets should retain valid screen-edge placement for the same reason.
    geometry_.normal = EnsureVisible(normalRect, false);
    state_.visibleMode = maximized ? WindowMode::Maximized : WindowMode::Normal;
    ApplyVisibleMode(state_.visibleMode, true);
}

void WindowModeController::UpdateNormalRectFromWindow(const RECT* dragStart) {
    if (!window_ || state_.visibleMode != WindowMode::Normal || state_.hidden ||
        restoreOnShow_ || IsIconic(window_)) return;
    RECT current{};
    if (GetWindowRect(window_, &current) && !IsRectEmpty(&current))
        geometry_.Observe(current, dragStart && !EqualRect(&current, dragStart));
}

void WindowModeController::ResumeGeometry() {
    if (restoreOnShow_ && !state_.hidden && window_ && !IsIconic(window_)) {
        restoreOnShow_ = false;
        ApplyVisibleMode(state_.visibleMode, true);
    }
}

void WindowModeController::RefreshDisplayGeometry() {
    if (!window_) return;
    geometry_.normal = EnsureVisible(geometry_.normal, false);
    if (geometry_.video) geometry_.video = EnsureVisible(*geometry_.video, false);
    if (IsImmersive()) preImmersionRect_ = IsRectEmpty(&preImmersionRect_)
        ? geometry_.DisplayRect() : EnsureVisible(preImmersionRect_, false);
    if (state_.hidden || IsIconic(window_)) {
        restoreOnShow_ = true;
    } else {
        restoreOnShow_ = false;
        ApplyVisibleMode(state_.visibleMode, true);
    }
}

void WindowModeController::RefreshImmersionTimer() {
    if (!window_ || !settings_) return;
    const UINT interval = IsImmersive() && !state_.hidden && !IsIconic(window_)
        ? PlanImmersionRefresh(state_.visibleMode, *settings_, appliedAlpha_,
                               coverage_ != HoleCoverage::Outside).intervalMs : 0;
    if (interval == immersionInterval_) return;
    if (interval) {
        if (SetTimer(window_, kImmersionTimerId, interval, nullptr)) immersionInterval_ = interval;
    } else {
        KillTimer(window_, kImmersionTimerId);
        immersionInterval_ = 0;
    }
}

void WindowModeController::OnImmersionTimer() {
    if (!window_ || !settings_ || !IsImmersive() || state_.hidden || IsIconic(window_)) return;
    const auto plan = PlanImmersionRefresh(state_.visibleMode, *settings_, appliedAlpha_,
                                            coverage_ != HoleCoverage::Outside);
    if (!plan.trackCursor) {
        // Clearing a disabled hole must also work while cursor access is unavailable.
        ClearRegion();
        InvalidateHoleGeometry();
        hoverApplied_ = hoverCandidate_ = false;
        UpdateAlpha();
        if (immersionInterval_) RefreshImmersionTimer();
        return;
    }
    if (state_.visibleMode == WindowMode::ImmersionHole) {
        if (appliedAlpha_ != 255) UpdateAlpha();
        POINT cursor{};
        if (!GetCursorPos(&cursor)) return;
        const int radius = settings_->holeRadius;
        // Keep full cursor precision: rounding in v1.4.3 made the hole jump
        // in 4px steps and magnified the timer's visible lag.
        if (cursor.x == lastCursor_.x && cursor.y == lastCursor_.y && radius == lastHoleRadius_) return;
        lastCursor_ = cursor;
        lastHoleRadius_ = radius;
        POINT client = cursor;
        RECT bounds{};
        if (!ScreenToClient(window_, &client) || !GetClientRect(window_, &bounds)) {
            InvalidateHoleGeometry();
            return;
        }
        const auto next = ClassifyHole(bounds, client, radius);
        if (!HoleNeedsUpdate(coverage_, next)) return;
        if (next == HoleCoverage::Outside) {
            ClearRegion();
            if (coverage_ != HoleCoverage::Outside) InvalidateHoleGeometry();
            return;
        }
        HRGN result = next == HoleCoverage::Full ? CreateRectRgn(0, 0, 0, 0)
                                                 : holeShape_.Cut(bounds, client, radius);
        if (!result) {
            InvalidateHoleGeometry();
            return;
        }
        // TRUE redraws the changed window region. Do not queue an additional
        // full-frame/all-children redraw for every mouse movement.
        if (!SetWindowRgn(window_, result, TRUE)) {
            DeleteObject(result);
            lastCursor_ = {LONG_MIN, LONG_MIN};
        } else coverage_ = next;
        return;
    }

    if (coverage_ != HoleCoverage::Outside) ClearRegion();
    CURSORINFO cursorInfo{sizeof(cursorInfo)};
    if (!GetCursorInfo(&cursorInfo)) return;
    const bool cursorVisible = (cursorInfo.flags & CURSOR_SHOWING) != 0;
    RECT windowRect{};
    if (cursorVisible && !GetWindowRect(window_, &windowRect)) return;
    const bool candidate = cursorVisible && PtInRect(&windowRect, cursorInfo.ptScreenPos) != FALSE;
    const ULONGLONG now = GetTickCount64();
    if (candidate != hoverCandidate_) {
        hoverCandidate_ = candidate;
        hoverCandidateSince_ = now;
    }
    if (hoverApplied_ != hoverCandidate_ && now - hoverCandidateSince_ >= 80)
        hoverApplied_ = hoverCandidate_;
    UpdateAlpha(); // Cached, retries only failed writes or changed alpha.
}

void WindowModeController::ReassertTopmost() const {
    if (!window_ || state_.hidden || IsIconic(window_)) return;
    if ((GetWindowLongPtrW(window_, GWL_EXSTYLE) & WS_EX_TOPMOST) &&
        (GetForegroundWindow() == window_ || !GetWindow(window_, GW_HWNDPREV))) return;
    const HWND activePopup = GetLastActivePopup(window_);
    if (activePopup && activePopup != window_ && IsWindowVisible(activePopup)) return;
    const HWND foreground = GetForegroundWindow();
    if (foreground && foreground != window_ &&
        GetAncestor(foreground, GA_ROOTOWNER) == window_) return;
    SetWindowPos(window_, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
}

void WindowModeController::SnapMovingRect(RECT* movingRect, bool controlHeld) const {
    if (!window_ || !settings_ || !movingRect || controlHeld || settings_->snapThreshold <= 0 ||
        state_.visibleMode != WindowMode::Normal) return;
    HMONITOR monitor = MonitorFromRect(movingRect, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof(info)};
    if (!GetMonitorInfoW(monitor, &info)) return;
    const RECT screen = info.rcMonitor;
    const int width = movingRect->right - movingRect->left;
    const int height = movingRect->bottom - movingRect->top;
    const int threshold = settings_->snapThreshold;
    if (std::abs(movingRect->left - screen.left) <= threshold) {
        movingRect->left = screen.left; movingRect->right = screen.left + width;
    } else if (std::abs(movingRect->right - screen.right) <= threshold) {
        movingRect->right = screen.right; movingRect->left = screen.right - width;
    }
    if (std::abs(movingRect->top - screen.top) <= threshold) {
        movingRect->top = screen.top; movingRect->bottom = screen.top + height;
    } else if (std::abs(movingRect->bottom - screen.bottom) <= threshold) {
        movingRect->bottom = screen.bottom; movingRect->top = screen.bottom - height;
    }
}

void WindowModeController::RefreshVisualState() {
    if (!window_) return;
    if (!IsImmersive()) return;
    const WindowMode desired = settings_ && settings_->immersionStyle == ImmersionStyle::AutoHide
        ? WindowMode::ImmersionAutoHide : WindowMode::ImmersionHole;
    if (desired != state_.visibleMode) {
        state_.visibleMode = desired;
        ClearRegion();
        ApplyVisibleMode(state_.visibleMode, false);
        return;
    }
    UpdateAlpha();
    OnImmersionTimer();
    RefreshImmersionTimer();
}

void WindowModeController::RefreshFrameAppearance() const {
    if (!window_) return;
    const bool normalFrame = state_.visibleMode == WindowMode::Normal && !IsImmersive();
    const DWMNCRENDERINGPOLICY nonClientPolicy = normalFrame
        ? DWMNCRP_ENABLED : DWMNCRP_DISABLED;
    DwmSetWindowAttribute(window_, DWMWA_NCRENDERING_POLICY,
                          &nonClientPolicy, sizeof(nonClientPolicy));
    const DWM_WINDOW_CORNER_PREFERENCE corners = normalFrame
        ? DWMWCP_ROUND : DWMWCP_DONOTROUND;
    DwmSetWindowAttribute(window_, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));
    DwmSetWindowAttribute(window_, kDwmBorderColorAttribute,
                          &kDwmColorNone, sizeof(kDwmColorNone));
}

void WindowModeController::ApplyVisibleMode(WindowMode mode, bool restoreGeometry) {
    if (!window_ || !settings_) return;
    const auto presentation = PresentWindow(mode, settings_->autoHideOpacityPercent, false);
    const bool immersive = presentation.clickThrough;
    const DWORD baseExStyle = WS_EX_TOPMOST | (systemTray_ ? WS_EX_TOOLWINDOW : WS_EX_APPWINDOW);
    const DWORD style = mode == WindowMode::Normal ? kNormalStyle : kPopupStyle;
    const DWORD exStyle = immersive
        ? baseExStyle | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE
        : baseExStyle;
    const bool changed = ApplyStyle(style, exStyle);
    if (changed) RefreshFrameAppearance();

    RECT current{};
    GetWindowRect(window_, &current);
    RECT target = current;
    if (restoreGeometry) {
        if (immersive) {
            const int border = state_.returnFromImmersion == WindowMode::Normal ? contentBorder_ : 0;
            target = CalculateImmersionRect(preImmersionRect_, CurrentMonitorRect(false),
                                            chromeHeight_, border, settings_->snapThreshold);
        } else {
            target = mode == WindowMode::Maximized ? CurrentMonitorRect(true) : geometry_.DisplayRect();
        }
    }
    UINT flags = SWP_NOACTIVATE;
    if (changed) flags |= SWP_FRAMECHANGED;
    if (!state_.hidden && !IsWindowVisible(window_)) flags |= SWP_SHOWWINDOW;
    if (current.left == target.left && current.top == target.top) flags |= SWP_NOMOVE;
    const int width = target.right - target.left, height = target.bottom - target.top;
    if (width == current.right - current.left && height == current.bottom - current.top)
        flags |= SWP_NOSIZE;
    if (changed || !EqualRect(&target, &current) || (flags & SWP_SHOWWINDOW))
        SetWindowPos(window_, HWND_TOPMOST, target.left, target.top, width, height, flags);
    else if (!state_.hidden) ReassertTopmost();

    if (mode != WindowMode::ImmersionHole) {
        holeShape_.Reset();
        ClearRegion();
    }
    if (chromeVisibility_) chromeVisibility_(presentation.chrome);
    if (immersive) {
        lastCursor_ = {LONG_MIN, LONG_MIN};
        hoverApplied_ = hoverCandidate_ = false;
        hoverCandidateSince_ = GetTickCount64();
        UpdateAlpha();
    } else {
        appliedAlpha_ = -1;
    }
    if (layoutCallback_) layoutCallback_();
    if (immersive && !state_.hidden) OnImmersionTimer();
    RefreshImmersionTimer();
    if (changed) RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_FRAME);
}

bool WindowModeController::ApplyStyle(DWORD style, DWORD exStyle) const {
    const DWORD old = static_cast<DWORD>(GetWindowLongPtrW(window_, GWL_STYLE));
    const DWORD oldEx = static_cast<DWORD>(GetWindowLongPtrW(window_, GWL_EXSTYLE));
    style |= old & (WS_VISIBLE | WS_DISABLED | WS_MINIMIZE);
    if (old != style) SetWindowLongPtrW(window_, GWL_STYLE, static_cast<LONG_PTR>(style));
    if (oldEx != exStyle) SetWindowLongPtrW(window_, GWL_EXSTYLE, static_cast<LONG_PTR>(exStyle));
    return old != style || oldEx != exStyle;
}

RECT WindowModeController::CurrentMonitorRect(bool workArea) const {
    HMONITOR monitor = MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(monitor, &info);
    return workArea ? info.rcWork : info.rcMonitor;
}

void WindowModeController::UpdateAlpha() {
    const BYTE alpha = PresentWindow(state_.visibleMode, settings_->autoHideOpacityPercent,
                                     hoverApplied_, settings_->hoverOpacityPercent).alpha;
    if (appliedAlpha_ != alpha && SetLayeredWindowAttributes(window_, 0, alpha, LWA_ALPHA))
        appliedAlpha_ = alpha;
}

void WindowModeController::ClearRegion() {
    if (coverage_ != HoleCoverage::Outside && SetWindowRgn(window_, nullptr, TRUE))
        coverage_ = HoleCoverage::Outside;
}

RECT WindowModeController::EnsureVisible(RECT rect, bool useWorkArea) const {
    HMONITOR monitor = MonitorFromRect(&rect, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof(info)};
    if (!GetMonitorInfoW(monitor, &info)) return rect;
    return ClampWindowRectToArea(rect, useWorkArea ? info.rcWork : info.rcMonitor);
}

} // namespace xiaochuang
