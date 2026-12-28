#include "CoreLogic.h"

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <cerrno>
#include <cwchar>

namespace xiaochuang {

void LastClosedTabs::Capture(const std::vector<TabData>& tabs, int active, int closeOne, int keep,
                             const std::wstring& home) {
    entries.clear();
    preferred = closeOne >= 0 ? closeOne : active;
    for (int i = 0; i < static_cast<int>(tabs.size()); ++i) {
        if (i == keep || (closeOne >= 0 && i != closeOne)) continue;
        entries.push_back({i, tabs[i]});
    }
    replacement = entries.size() == tabs.size() ? home : L"";
}

int LastClosedTabs::Restore(std::vector<TabData>& tabs, int current) {
    if (entries.empty()) return current;
    if (!replacement.empty() && tabs.size() == 1 && tabs[0].url == replacement) tabs.clear();
    int active = current;
    for (auto& item : entries) {
        const int pos = std::min(item.position, static_cast<int>(tabs.size()));
        if (pos <= active) ++active;
        if (item.position == preferred) active = pos;
        tabs.insert(tabs.begin() + pos, std::move(item.tab));
    }
    entries.clear();
    replacement.clear();
    return std::clamp(active, 0, static_cast<int>(tabs.size()) - 1);
}

BrowserCommand LocalBrowserCommand(UINT key, UINT modifiers,
                                    const std::array<HotkeyBinding, kHotkeyCount>& bindings) {
    if (modifiers != MOD_CONTROL && modifiers != (MOD_CONTROL | MOD_SHIFT)) return BrowserCommand::None;
    for (const auto& binding : bindings) {
        if (binding.enabled && binding.virtualKey == key && (binding.modifiers & ~MOD_NOREPEAT) == modifiers)
            return BrowserCommand::None;
    }
    const bool shift = (modifiers & MOD_SHIFT) != 0;
    if (key == VK_TAB) return shift ? BrowserCommand::Previous : BrowserCommand::Next;
    if (key == 'T') return shift ? BrowserCommand::Reopen : BrowserCommand::NewTab;
    if (key == 'W' && !shift) return BrowserCommand::CloseTab;
    if (key == 'L' && !shift) return BrowserCommand::Address;
    return BrowserCommand::None;
}

void NavigationTracker::Requested(std::wstring key) {
    // Multiple calls to Navigate can precede the first NavigationStarting.
    // Do not let that earlier start usurp the tab the user now sees.
    if (awaitingStart && !pending_.empty() && pending_ != key) {
        if (superseded_.size() == 16) superseded_.erase(superseded_.begin());
        superseded_.push_back(std::move(pending_));
    }
    ++revision;
    pending_ = std::move(key);
    awaitingStart = true;
    provisional = true;
}

bool NavigationTracker::Started(UINT64 id, bool redirect, const std::wstring& key) {
    if (redirect) return Accepts(id);
    if (awaitingStart && id && id == current) return false;
    if (awaitingStart && key != pending_ &&
        std::find(superseded_.begin(), superseded_.end(), key) != superseded_.end()) return false;
    if (!awaitingStart && id != current) ++revision;
    current = id;
    awaitingStart = false;
    provisional = true;
    pending_.clear();
    superseded_.clear();
    return true;
}

bool NavigationTracker::SameDocument(const std::wstring& key) {
    // Fragment-only navigation can raise SourceChanged without ever raising
    // NavigationStarting or assigning another navigation ID.
    if (!awaitingStart) return !provisional;
    if (key.empty() || pending_.empty()) return false;
    if (key != pending_) {
        const auto hash = pending_.find(L'#');
        if (hash == std::wstring::npos || key.substr(0, key.find(L'#')) != pending_.substr(0, hash) ||
            std::find(superseded_.begin(), superseded_.end(), key) != superseded_.end()) return false;
    }
    ClearPending();
    return true;
}

void NavigationTracker::ClearPending() {
    awaitingStart = false;
    provisional = false;
    pending_.clear();
    superseded_.clear();
}

WindowStateSnapshot ReduceWindowState(WindowStateSnapshot state, WindowEvent event,
                                      ImmersionStyle immersionStyle) {
    switch (event) {
    case WindowEvent::Hide:
        state.hidden = true;
        break;
    case WindowEvent::Show:
        state.hidden = false;
        break;
    case WindowEvent::ToggleMaximize:
        if (state.visibleMode == WindowMode::Normal) state.visibleMode = WindowMode::Maximized;
        else if (state.visibleMode == WindowMode::Maximized) state.visibleMode = WindowMode::Normal;
        break;
    case WindowEvent::ToggleImmersion:
        if (state.Immersive()) {
            state.visibleMode = state.returnFromImmersion;
        } else {
            state.returnFromImmersion = state.visibleMode;
            state.visibleMode = immersionStyle == ImmersionStyle::Hole
                ? WindowMode::ImmersionHole : WindowMode::ImmersionAutoHide;
        }
        break;
    }
    return state;
}

void HoldGestureState::Press(std::uint64_t nowMilliseconds) {
    pressed_ = true;
    holding_ = false;
    pressedAt_ = nowMilliseconds;
}

HoldGestureResult HoldGestureState::Tick(std::uint64_t nowMilliseconds) {
    if (!pressed_ || holding_ || nowMilliseconds - pressedAt_ < 400) return HoldGestureResult::None;
    holding_ = true;
    return HoldGestureResult::HoldStart;
}

HoldGestureResult HoldGestureState::Release() {
    if (!pressed_) return HoldGestureResult::None;
    const HoldGestureResult result = holding_ ? HoldGestureResult::HoldStop : HoldGestureResult::Tap;
    Cancel();
    return result;
}

void HoldGestureState::Cancel() noexcept {
    pressed_ = false;
    holding_ = false;
    pressedAt_ = 0;
}

MediaSite SelectMediaSite(std::wstring host) {
    std::transform(host.begin(), host.end(), host.begin(),
        [](wchar_t value) { return static_cast<wchar_t>(std::towlower(value)); });
    const auto matches = [&](const wchar_t* domain) {
        const std::wstring value(domain);
        return host == value || (host.size() > value.size() &&
            host.ends_with(L"." + value));
    };
    if (matches(L"bilibili.com")) return MediaSite::Bilibili;
    if (matches(L"douyin.com")) return MediaSite::Douyin;
    if (matches(L"youtube.com") || matches(L"youtu.be")) return MediaSite::YouTube;
    return MediaSite::GenericHtml5;
}

std::optional<size_t> SelectActiveVideo(const std::vector<VideoCandidate>& candidates) {
    std::optional<size_t> selected;
    long double selectedScore = -1;
    for (size_t index = 0; index < candidates.size(); ++index) {
        const VideoCandidate& candidate = candidates[index];
        if (!candidate.visible || candidate.visibleArea <= 0) continue;
        const long double score = static_cast<long double>(candidate.visibleArea) +
            (candidate.playing ? 1.0e12L : 0.0L) +
            static_cast<long double>(candidate.lastInteraction) * 0.001L;
        if (!selected || score > selectedScore) {
            selected = index;
            selectedScore = score;
        }
    }
    return selected;
}

std::vector<MouseButtonTransition> DecodeRawMouseButtons(std::uint16_t buttonFlags) {
    std::vector<MouseButtonTransition> transitions;
    if ((buttonFlags & RI_MOUSE_BUTTON_3_DOWN) != 0) transitions.push_back({VK_MBUTTON, true});
    if ((buttonFlags & RI_MOUSE_BUTTON_3_UP) != 0) transitions.push_back({VK_MBUTTON, false});
    if ((buttonFlags & RI_MOUSE_BUTTON_4_DOWN) != 0) transitions.push_back({VK_XBUTTON1, true});
    if ((buttonFlags & RI_MOUSE_BUTTON_4_UP) != 0) transitions.push_back({VK_XBUTTON1, false});
    if ((buttonFlags & RI_MOUSE_BUTTON_5_DOWN) != 0) transitions.push_back({VK_XBUTTON2, true});
    if ((buttonFlags & RI_MOUSE_BUTTON_5_UP) != 0) transitions.push_back({VK_XBUTTON2, false});
    return transitions;
}

bool IsImeClassName(std::wstring className) {
    std::transform(className.begin(), className.end(), className.begin(),
        [](wchar_t value) { return static_cast<wchar_t>(std::towlower(value)); });
    if (className.find(L"candidate") != std::wstring::npos ||
        className.find(L"cicero") != std::wstring::npos) return true;
    // "Runtime" and "Time" in unrelated windows are not IME indicators.
    for (auto pos = className.find(L"ime"); pos != std::wstring::npos; pos = className.find(L"ime", pos + 3))
        if (!pos || className[pos - 1] != L't') return true;
    return false;
}

bool IsEditableClassName(std::wstring className) {
    std::transform(className.begin(), className.end(), className.begin(),
        [](wchar_t value) { return static_cast<wchar_t>(std::towlower(value)); });
    return className.find(L"edit") != std::wstring::npos ||
        className.find(L"richedit") != std::wstring::npos ||
        className.find(L"scintilla") != std::wstring::npos ||
        className.find(L"textbox") != std::wstring::npos;
}

bool IsLikelyAutomationTextInput(bool semanticTextControl, bool keyboardFocusable,
                                 bool writableValuePattern, bool textPatternAvailable) {
    // Cross-process UI Automation providers used by Electron/Chromium launchers
    // sometimes expose their entire render surface as either an Edit control or
    // a writable Value provider.  Neither signal alone means the user is typing.
    // Electron/CEF edit controls frequently expose TextPattern instead of a
    // writable ValuePattern. Keep the semantic and focusability requirements so
    // an entire Chromium render surface is not mistaken for an input control.
    return semanticTextControl && keyboardFocusable &&
        (writableValuePattern || textPatternAvailable);
}

bool ShouldInspectTextInputProcess(bool foregroundIsApplication, bool externalObservationArmed) {
    return foregroundIsApplication || externalObservationArmed;
}

bool ShouldApplyWebTypingGuard(bool webTyping, bool applicationForeground) {
    return webTyping && applicationForeground;
}

bool ShouldRecoverStaleKeyDown(bool knownDown, bool matchingGesturePending,
                               bool asynchronousKeyDown) {
    return knownDown && !matchingGesturePending && !asynchronousKeyDown;
}

bool ShouldForceReleaseMessageGesture(std::uint64_t elapsedMilliseconds,
                                      bool asynchronousKeyDown) {
    return elapsedMilliseconds >= 5000 && !asynchronousKeyDown;
}

bool IsUsableTextCaret(const RECT& caretRect, const RECT& clientRect,
                       bool caretOwnsKeyboardFocus) {
    if (!caretOwnsKeyboardFocus || caretRect.bottom <= caretRect.top) return false;
    if (clientRect.right <= clientRect.left || clientRect.bottom <= clientRect.top) return false;
    return caretRect.left >= clientRect.left && caretRect.left <= clientRect.right &&
        caretRect.right >= clientRect.left && caretRect.right <= clientRect.right &&
        caretRect.top >= clientRect.top && caretRect.bottom <= clientRect.bottom;
}

HoleCoverage ClassifyHole(const RECT& bounds, POINT center, int radius) {
    if (radius <= 0) return HoleCoverage::Outside;
    const double x = center.x, y = center.y, r = radius;
    if (x + r <= bounds.left || x - r >= bounds.right ||
        y + r <= bounds.top || y - r >= bounds.bottom) return HoleCoverage::Outside;
    // Give GDI the boundary pixels. Only skip the region operation when a
    // two-pixel margin makes the result independent of ellipse rasterization.
    const double dx = std::max({0.0, bounds.left - x, x - bounds.right});
    const double dy = std::max({0.0, bounds.top - y, y - bounds.bottom});
    if (dx * dx + dy * dy >= (r + 2) * (r + 2)) return HoleCoverage::Outside;
    const double farX = std::max(x - bounds.left, bounds.right - x);
    const double farY = std::max(y - bounds.top, bounds.bottom - y);
    if (r > 2 && farX * farX + farY * farY <= (r - 2) * (r - 2)) return HoleCoverage::Full;
    return HoleCoverage::Partial;
}

std::wstring TrimWhitespace(std::wstring value) {
    const auto first = std::find_if_not(value.begin(), value.end(),
        [](wchar_t character) { return std::iswspace(character) != 0 || character == L'\u3000' || character == L'\u00a0'; });
    const auto last = std::find_if_not(value.rbegin(), value.rend(),
        [](wchar_t character) { return std::iswspace(character) != 0 || character == L'\u3000' || character == L'\u00a0'; }).base();
    if (first >= last) return {};
    return std::wstring(first, last);
}

bool HasPresetNameConflict(const std::vector<std::wstring>& names,
                           const std::wstring& candidate, size_t ignoredIndex) {
    std::wstring normalized = TrimWhitespace(candidate);
    std::transform(normalized.begin(), normalized.end(), normalized.begin(),
        [](wchar_t character) { return static_cast<wchar_t>(std::towlower(character)); });
    if (normalized.empty()) return true;
    for (size_t index = 0; index < names.size(); ++index) {
        if (index == ignoredIndex) continue;
        std::wstring existing = TrimWhitespace(names[index]);
        std::transform(existing.begin(), existing.end(), existing.begin(),
            [](wchar_t character) { return static_cast<wchar_t>(std::towlower(character)); });
        if (existing == normalized) return true;
    }
    return false;
}

RECT CalculateRestoredDragRect(const RECT& maximizedRect, const RECT& normalRect,
                               POINT cursor, const RECT& workArea, int chromeHeight) {
    const int workWidth = std::max(1, static_cast<int>(workArea.right - workArea.left));
    const int workHeight = std::max(1, static_cast<int>(workArea.bottom - workArea.top));
    const int width = std::clamp(static_cast<int>(normalRect.right - normalRect.left), 1, workWidth);
    const int height = std::clamp(static_cast<int>(normalRect.bottom - normalRect.top), 1, workHeight);
    const int maximizedWidth = std::max(1, static_cast<int>(maximizedRect.right - maximizedRect.left));
    const double horizontalRatio = std::clamp(
        static_cast<double>(cursor.x - maximizedRect.left) / maximizedWidth, 0.0, 1.0);
    int left = cursor.x - static_cast<int>(std::lround(width * horizontalRatio));
    const int captionOffset = std::clamp(static_cast<int>(cursor.y - maximizedRect.top), 0,
        std::max(0, std::min(chromeHeight - 1, height - 1)));
    int top = cursor.y - captionOffset;
    left = std::clamp(left, static_cast<int>(workArea.left),
                      static_cast<int>(workArea.right) - width);
    top = std::clamp(top, static_cast<int>(workArea.top),
                     static_cast<int>(workArea.bottom) - height);
    return RECT{left, top, left + width, top + height};
}

SIZE CalculateAspectFitWindowSize(int preferredWidth, int chromeHeight, int contentBorder,
                                  double aspectRatio, int maximumWidth, int maximumHeight) {
    maximumWidth = std::max(1, maximumWidth);
    maximumHeight = std::max(1, maximumHeight);
    if (!std::isfinite(aspectRatio) || aspectRatio <= 0.05 || aspectRatio >= 20.0) {
        return SIZE{std::clamp(preferredWidth, 1, maximumWidth), maximumHeight};
    }
    chromeHeight = std::max(0, chromeHeight);
    contentBorder = std::max(0, contentBorder);
    // The video only gets the content rectangle, which is narrower than the
    // window by the border on both sides and shorter by one border at the
    // bottom. Sizing the window as width/aspect therefore letterboxes, so the
    // border is subtracted before the ratio is applied and added back after.
    const int vertical = chromeHeight + contentBorder;
    const int horizontal = contentBorder * 2;
    int width = std::clamp(preferredWidth, 1, maximumWidth);
    int height = vertical + static_cast<int>(std::lround(
        std::max(1, width - horizontal) / aspectRatio));
    if (height > maximumHeight) {
        height = maximumHeight;
        width = std::min(maximumWidth, std::max(1, horizontal +
            static_cast<int>(std::lround(std::max(1, height - vertical) * aspectRatio))));
    }
    return SIZE{width, std::clamp(height, 1, maximumHeight)};
}

bool ShouldApplyVideoFullscreenFit(WindowMode visibleMode, bool webFullscreen,
                                   bool autoFitEnabled, double aspectRatio) {
    return visibleMode == WindowMode::Normal && webFullscreen && autoFitEnabled &&
        std::isfinite(aspectRatio) && aspectRatio > 0.1 && aspectRatio < 10.0;
}

RECT PositionAspectFitRect(const RECT& currentRect, SIZE targetSize,
                           const RECT& monitorRect, const RECT& workArea,
                           int edgeThreshold) {
    const int monitorWidth = std::max(1, static_cast<int>(monitorRect.right - monitorRect.left));
    const int monitorHeight = std::max(1, static_cast<int>(monitorRect.bottom - monitorRect.top));
    const int width = std::clamp(static_cast<int>(targetSize.cx), 1, monitorWidth);
    const int height = std::clamp(static_cast<int>(targetSize.cy), 1, monitorHeight);
    edgeThreshold = std::max(0, edgeThreshold);

    const auto edgeDistance = [](int value, int monitorEdge, int workEdge) {
        return std::min(std::abs(value - monitorEdge), std::abs(value - workEdge));
    };
    const int leftDistance = edgeDistance(currentRect.left, monitorRect.left, workArea.left);
    const int rightDistance = edgeDistance(currentRect.right, monitorRect.right, workArea.right);
    const int topDistance = edgeDistance(currentRect.top, monitorRect.top, workArea.top);
    const int bottomDistance = edgeDistance(currentRect.bottom, monitorRect.bottom, workArea.bottom);

    int left = currentRect.left +
        ((currentRect.right - currentRect.left) - width) / 2;
    if (std::min(leftDistance, rightDistance) <= edgeThreshold) {
        left = leftDistance <= rightDistance ? monitorRect.left : monitorRect.right - width;
    }
    int top = currentRect.top +
        ((currentRect.bottom - currentRect.top) - height) / 2;
    if (std::min(topDistance, bottomDistance) <= edgeThreshold) {
        top = topDistance <= bottomDistance ? monitorRect.top : monitorRect.bottom - height;
    }

    left = std::clamp(left, static_cast<int>(monitorRect.left),
                      static_cast<int>(monitorRect.right) - width);
    top = std::clamp(top, static_cast<int>(monitorRect.top),
                     static_cast<int>(monitorRect.bottom) - height);
    return RECT{left, top, left + width, top + height};
}

RECT ConstrainAspectSizingRect(RECT proposedRect, UINT sizingEdge, int chromeHeight,
                               int contentBorder, double aspectRatio) {
    if (!std::isfinite(aspectRatio) || aspectRatio <= 0.05 || aspectRatio >= 20.0) {
        return proposedRect;
    }

    chromeHeight = std::max(0, chromeHeight);
    contentBorder = std::max(0, contentBorder);
    const int vertical = chromeHeight + contentBorder;
    const int horizontal = contentBorder * 2;
    int width = std::max(1, static_cast<int>(proposedRect.right - proposedRect.left));
    int height = std::max(vertical + 1,
                          static_cast<int>(proposedRect.bottom - proposedRect.top));
    const bool heightDriven = sizingEdge == WMSZ_TOP || sizingEdge == WMSZ_BOTTOM;
    if (heightDriven) {
        width = std::max(1, horizontal + static_cast<int>(
            std::lround(std::max(1, height - vertical) * aspectRatio)));
        proposedRect.right = proposedRect.left + width;
    } else {
        height = vertical + std::max(1, static_cast<int>(
            std::lround(std::max(1, width - horizontal) / aspectRatio)));
        const bool topEdge = sizingEdge == WMSZ_TOP || sizingEdge == WMSZ_TOPLEFT ||
            sizingEdge == WMSZ_TOPRIGHT;
        if (topEdge) proposedRect.top = proposedRect.bottom - height;
        else proposedRect.bottom = proposedRect.top + height;
    }
    return proposedRect;
}

bool MatchesLibraryFilter(const std::wstring& value, const std::wstring& query) {
    if (query.empty()) return true;
    if (query.size() > value.size()) return false;
    return FindStringOrdinal(FIND_FROMSTART, value.data(), static_cast<int>(value.size()),
                             query.data(), static_cast<int>(query.size()), TRUE) >= 0;
}

int SelectionAfterRemoval(int selected, int removed) {
    if (removed < 0 || selected < removed) return selected;
    return selected == removed ? -1 : selected - 1;
}

int ParseSettingNumber(const std::wstring& text, int fallback) {
    const auto value = TrimWhitespace(text);
    if (value.empty()) return fallback;
    wchar_t* end = nullptr;
    errno = 0;
    const long number = std::wcstol(value.c_str(), &end, 10);
    if (errno == ERANGE || end != value.c_str() + value.size()) return fallback;
    return static_cast<int>(number);
}

bool IsSupportedWebNavigationUrl(std::wstring url) {
    if (url.find_first_of(L"\r\n\t") != std::wstring::npos || url.find(L'\0') != std::wstring::npos) return false;
    if (_wcsicmp(url.c_str(), L"about:blank") == 0) return true;
    if (_wcsnicmp(url.c_str(), L"file://", 7) == 0) return url.size() > 7;
    const size_t start = _wcsnicmp(url.c_str(), L"https://", 8) == 0 ? 8 :
                         _wcsnicmp(url.c_str(), L"http://", 7) == 0 ? 7 : 0;
    if (!start || url.size() <= start) return false;
    // Reject obvious paste errors. Let WebView2 handle the full URL grammar.
    const auto end = url.find_first_of(L"/?#", start);
    const auto authority = std::wstring_view(url).substr(start, end - start);
    return !authority.empty() && authority.find_first_of(L" \u3000") == std::wstring_view::npos;
}

RECT CalculateImmersionRect(const RECT& normalRect, const RECT& monitorRect,
                            int chromeHeight, int contentBorder, int snapThreshold) {
    chromeHeight = std::max(0, chromeHeight);
    contentBorder = std::max(0, contentBorder);
    // Immersion shows the page with no chrome and no draggable frame, so the
    // window becomes exactly the normal-mode content rectangle. Trimming the
    // border here (instead of only dropping it) keeps the page viewport the
    // same size across the switch; otherwise the page reflows on every toggle.
    const int width = std::max(1, static_cast<int>(normalRect.right - normalRect.left) -
        contentBorder * 2);
    const int height = std::max(1, static_cast<int>(normalRect.bottom - normalRect.top) -
        chromeHeight - contentBorder);
    int left = normalRect.left + contentBorder;
    int top = normalRect.top + chromeHeight;
    // Keep the page viewport the same size, but preserve the edge to which the
    // normal window was snapped. Otherwise converting a frame into the content
    // rectangle visibly exposes the desktop along the physical monitor edge.
    // Use rcMonitor rather than rcWork: users may intentionally overlay taskbar.
    const int tolerance = std::max(0, snapThreshold);
    const int leftGap = std::abs(normalRect.left - monitorRect.left);
    const int rightGap = std::abs(normalRect.right - monitorRect.right);
    if (std::min(leftGap, rightGap) <= tolerance) {
        left = leftGap <= rightGap ? monitorRect.left : monitorRect.right - width;
    }
    const int topGap = std::abs(normalRect.top - monitorRect.top);
    const int bottomGap = std::abs(normalRect.bottom - monitorRect.bottom);
    if (std::min(topGap, bottomGap) <= tolerance) {
        top = topGap <= bottomGap ? monitorRect.top : monitorRect.bottom - height;
    }
    return RECT{left, top, left + width, top + height};
}

RECT ClampWindowRectToArea(RECT rect, const RECT& area) {
    // A saved rectangle fully inside the monitor remains unchanged even when it
    // overlaps an auto-hidden or visible taskbar; only truly out-of-screen
    // geometry is brought back. Handle unusually small display areas safely.
    const int areaWidth = std::max(1, static_cast<int>(area.right - area.left));
    const int areaHeight = std::max(1, static_cast<int>(area.bottom - area.top));
    const int width = std::clamp(static_cast<int>(rect.right - rect.left),
                                 std::min(160, areaWidth), areaWidth);
    const int height = std::clamp(static_cast<int>(rect.bottom - rect.top),
                                  std::min(120, areaHeight), areaHeight);
    const int left = std::clamp(static_cast<int>(rect.left), static_cast<int>(area.left),
                                 static_cast<int>(area.right) - width);
    const int top = std::clamp(static_cast<int>(rect.top), static_cast<int>(area.top),
                                static_cast<int>(area.bottom) - height);
    return RECT{left, top, left + width, top + height};
}

} // namespace xiaochuang
