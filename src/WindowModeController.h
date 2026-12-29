#pragma once

#include "CoreLogic.h"
#include "HoleShape.h"

#include <functional>

namespace xiaochuang {

constexpr UINT_PTR kImmersionTimerId = 4402;

class WindowModeController {
public:
    using VisibilityCallback = std::function<void(bool)>;
    using LayoutCallback = std::function<void()>;

    void Initialize(HWND window, AppSettings* settings, RECT normalRect, bool maximized,
                    int chromeHeight, int contentBorder, VisibilityCallback chromeVisibility,
                    LayoutCallback layoutCallback);
    void Shutdown();

    WindowMode Mode() const noexcept;
    bool IsSeamlessMaximized() const noexcept { return state_.visibleMode == WindowMode::Maximized; }
    bool RestoreMaximized() const noexcept { return state_.RestoreMaximized(); }
    bool IsImmersive() const noexcept { return state_.Immersive(); }
    bool IsHidden() const noexcept { return state_.hidden; }
    bool IsWebFullscreen() const noexcept { return webFullscreen_; }
    const RECT& NormalRect() const noexcept { return geometry_.normal; }
    // Frame band kept outside the WebView on the left, right and bottom edges.
    // Zero while maximized, because that mode has no draggable border.
    int ContentBorder() const noexcept { return IsSeamlessMaximized() ? 0 : contentBorder_; }

    void ToggleMaximized();
    void ToggleImmersion();
    void SetImmersion(bool enabled);
    void SetHidden(bool hidden);
    void SetSystemTray(bool enabled);
    void SetChromeHeight(int chromeHeight) noexcept { chromeHeight_ = chromeHeight; }
    void SetContentBorder(int contentBorder) noexcept {
        contentBorder_ = contentBorder < 0 ? 0 : contentBorder;
    }
    void EnterWebFullscreen();
    void LeaveWebFullscreen();
    void CancelVideoFit();
    void FitWebFullscreenAspect(double aspectRatio);
    bool ConstrainWebFullscreenSizing(UINT sizingEdge, RECT* sizingRect) const;
    bool RestoreMaximizedForDrag(POINT cursor);
    void ApplyPresetGeometry(const RECT& normalRect, bool maximized);
    void UpdateNormalRectFromWindow(const RECT* dragStart = nullptr);
    void RefreshDisplayGeometry();
    void ResumeGeometry();
    void OnImmersionTimer();
    void RefreshImmersionTimer();
    void InvalidateHoleGeometry() noexcept { lastCursor_ = {LONG_MIN, LONG_MIN}; }
    void ReassertTopmost() const;
    void SnapMovingRect(RECT* movingRect, bool controlHeld) const;
    void RefreshVisualState();
    void RefreshFrameAppearance() const;

private:
    void ApplyVisibleMode(WindowMode mode, bool restoreGeometry);
    bool ApplyStyle(DWORD style, DWORD exStyle) const;
    RECT CurrentMonitorRect(bool workArea) const;
    void UpdateAlpha();
    int appliedAlpha_ = -1;
    HoleShape holeShape_;
    HoleCoverage coverage_ = HoleCoverage::Outside;
    UINT immersionInterval_ = 0;
    void ClearRegion();
    RECT EnsureVisible(RECT rect, bool useWorkArea = true) const;

    HWND window_ = nullptr;
    AppSettings* settings_ = nullptr;
    VisibilityCallback chromeVisibility_;
    LayoutCallback layoutCallback_;
    WindowStateSnapshot state_;
    WindowGeometry geometry_;
    RECT preImmersionRect_{};
    int chromeHeight_ = 82;
    int contentBorder_ = 0;
    bool restoreOnShow_ = false;
    bool systemTray_ = false;
    bool webFullscreen_ = false;
    double webFullscreenAspect_ = 0.0;
    POINT lastCursor_{LONG_MIN, LONG_MIN};
    int lastHoleRadius_ = -1;
    bool hoverCandidate_ = false;
    bool hoverApplied_ = false;
    ULONGLONG hoverCandidateSince_ = 0;
};

} // namespace xiaochuang
