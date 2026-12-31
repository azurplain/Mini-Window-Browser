#pragma once

#include "AppModel.h"

#include <cstdlib>
#include <optional>
#include <type_traits>

namespace xiaochuang {
inline constexpr int kResizeBorderDip = 7;

struct BrowserLayout {
    RECT address{}, addressFrame{}, go{}, star{}, bookmarks{}, presets{}, settings{}, more{};
    RECT tabs{}, list{}, add{}, minimize{}, maximize{}, close{};
    int itemWidth = 0;
    int itemHeight = 0;
    int slots = 0;
    bool compact = false;
    bool overflow = false;
};

// Device pixels throughout. Keep the same rectangles for painting, hit testing
// and sizing controls, including when the monitor uses fractional scaling.
inline BrowserLayout CalculateBrowserLayout(int width, UINT dpi, int count) {
    dpi = dpi ? dpi : 96;
    const auto px = [dpi](int value) { return MulDiv(value, static_cast<int>(dpi), 96); };
    const int top = px(32);
    const int height = px(36);
    const int gap = px(5);
    const int margin = px(kResizeBorderDip);
    BrowserLayout out;
    out.compact = width < px(480);
    const int caption = width < px(280) ? px(28) : px(36);
    int x = width;
    auto captionButton = [&]() -> RECT {
        x -= caption;
        return {x, px(1), x + caption, top - px(1)};
    };
    out.close = captionButton();
    out.maximize = captionButton();
    out.minimize = captionButton();
    out.add = captionButton();

    const int drag = std::min(px(72), std::max(px(36), x / 4));
    const int left = px(5);
    const int pad = px(8);
    const int minimumTab = px(104);
    int available = std::max(0, x - drag - left - pad);
    out.overflow = count > available / minimumTab;
    if (out.overflow && !out.compact) {
        out.list = captionButton();
        available = std::max(0, x - drag - left - pad);
    }
    out.slots = std::min(std::max(0, count), available / minimumTab);
    if (!out.slots && available >= px(50) && count > 0) out.slots = 1;
    out.overflow = count > out.slots;
    out.itemWidth = out.slots ? std::min(px(156), available / out.slots) : 0;
    out.itemHeight = top - px(5);
    const int strip = out.slots ? out.slots * out.itemWidth + pad : 0;
    out.tabs = {left, px(1), left + strip, top};

    x = width - margin;
    auto navButton = [&](int dip) -> RECT {
        const int right = x;
        x -= px(dip) + gap;
        return {x + gap, top + px(4), right, top + height - px(4)};
    };
    if (out.compact) {
        out.more = navButton(32);
        out.go = navButton(38);
    } else {
        out.settings = navButton(52);
        out.presets = navButton(52);
        out.bookmarks = navButton(52);
        out.star = navButton(34);
        out.go = navButton(52);
    }
    const int inset = width < px(280) ? px(5) : px(9);
    out.addressFrame = {margin, top + px(3), std::max(margin + 2 * inset + 1, x),
                        top + height - px(3)};
    out.address = {margin + inset, top + px(7), out.addressFrame.right - inset,
                   top + height - px(7)};
    return out;
}

// A width change leaves the flat rails and the left end of the address
// field unchanged. The OS invalidates uncovered child and new client pixels.
// Only the moving end of the rounded field needs extra damage from us.
inline RECT BrowserFrameDamage(const BrowserLayout& old, const BrowserLayout& next,
                               UINT previousDpi, UINT dpi, int width) {
    if (width <= 0) return {};
    const auto px = [dpi](int v) { return MulDiv(v, dpi, 96); };
    const auto& a = old.addressFrame;
    const auto& b = next.addressFrame;
    if (!previousDpi || previousDpi != dpi || old.compact != next.compact ||
        a.left != b.left || a.top != b.top || a.bottom != b.bottom)
        return {0, 0, width, px(32) + px(36)};
    if (a.right == b.right) return {};
    // Include the antialias fringe, focus stroke and transition to a very
    // narrow field where the right cap can reach the left cap.
    return {std::max(a.left, std::min(a.right, b.right) - px(13)),
            b.top, std::min<LONG>(width, std::max(a.right, b.right)), b.bottom};
}

// Use the target mode even during a synchronous WM_SIZE inside SetWindowPos,
// when the previous toolbar may still be shown/hidden. Leave the resize grip
// with the frame: the WebView handles every hit within its own bounds.
inline RECT BrowserContentBounds(RECT client, bool immersive, int border, int chromeHeight) {
    if (immersive) return client;
    client.top = std::min(client.bottom, client.top + chromeHeight);
    const LONG edge = std::min<LONG>(border, (client.right - client.left) / 2);
    client.left += edge;
    client.right -= edge;
    client.bottom = std::max(client.top, client.bottom - border);
    return client;
}

// Controller calls can dispatch another size, hide or restore message. The
// nested request must supersede even a write which is still in progress.
template<class T>
class BrowserProperty {
public:
    void Reset() {
        applied_.reset();
        pending_.reset();
        invalidated_ = true;
    }

    // False asks the outer caller to resample the live state later. In
    // particular, alternating callbacks must not monopolize the UI thread.
    template<class Send>
    bool Update(const T& value, const Send& send) {
        if constexpr (std::is_same_v<T, RECT>) {
            if (IsRectEmpty(&value)) return true;
        }
        if (busy_) {
            pending_ = value;
            return true;
        }
        T current = value;
        constexpr int maxWrites = 8;
        for (int i = 0; i < maxWrites; ++i) {
            if (applied_ && Equal(current, *applied_)) return true;
            busy_ = true;
            invalidated_ = false;
            const bool accepted = send(current);
            busy_ = false;
            if (!invalidated_) {
                if (accepted) applied_ = current;
                else applied_.reset();
                // An echo of a failed write must never spin synchronously.
                if (pending_ && Equal(current, *pending_)) pending_.reset();
            }
            if (!pending_) return true;
            current = *pending_;
            pending_.reset();
        }
        // A new controller or size can arrive before the rescheduled call.
        // Discard the intermediate value and make the retry re-sync once.
        applied_.reset();
        return false;
    }

private:
    static bool Equal(const T& a, const T& b) {
        if constexpr (std::is_same_v<T, RECT>) return EqualRect(&a, &b) != FALSE;
        else return a == b;
    }
    std::optional<T> applied_, pending_;
    bool busy_ = false;
    bool invalidated_ = false;
};

using BrowserBounds = BrowserProperty<RECT>;
using BrowserVisibility = BrowserProperty<bool>;

inline int FirstVisibleTab(int count, int selected, int slots, int previous) {
    if (slots <= 0 || count <= slots) return 0;
    selected = std::clamp(selected, 0, count - 1);
    return std::clamp(previous, std::max(0, selected - slots + 1), std::min(selected, count - slots));
}

// Native tab controls may scroll items into view on selection. Only
// invalidate two cells if both occupied the same pixels before and after.
struct TabSelectionRects {
    RECT previous{}, next{};
    bool Stable(const TabSelectionRects& after) const {
        return !IsRectEmpty(&previous) && !IsRectEmpty(&next) &&
               EqualRect(&previous, &after.previous) && EqualRect(&next, &after.next);
    }
};

struct TabParts {
    RECT body{}, title{}, close{};
};

inline TabParts CalculateTabParts(RECT item, UINT dpi, bool selected) {
    dpi = dpi ? dpi : 96;
    const auto px = [dpi](int value) { return MulDiv(value, static_cast<int>(dpi), 96); };
    TabParts parts;
    parts.body = item;
    InflateRect(&parts.body, -px(2), -px(2));
    const LONG width = parts.body.right - parts.body.left;
    parts.title = parts.body;
    parts.title.left += std::min<LONG>(px(10), std::max<LONG>(0, width / 8));
    if (width >= px(42) && (selected || width >= px(80))) {
        parts.close = parts.body;
        parts.close.left = parts.close.right - std::min<LONG>(px(24), width / 2);
        parts.title.right = parts.close.left;
    } else {
        parts.title.right -= px(5);
    }
    return parts;
}
struct LibraryLayout {
    RECT search{}, list{}, titleLabel{}, title{}, urlLabel{}, url{}, note{};
    std::array<RECT, 6> actions{};
};

inline LibraryLayout CalculateLibraryLayout(int width, int height, UINT dpi, bool preset) {
    const auto px = [dpi](int dip) { return MulDiv(dip, dpi, 96); };
    const int m = px(16), gap = px(8);
    const int right = width - m, bottom = height - m;
    const int split = std::clamp(width * 2 / 5, px(152), std::max(px(152), width - px(310)));
    const int field = split + m;
    LibraryLayout result;
    result.search = {m, m, split, m + px(30)};
    result.list = {m, result.search.bottom + gap, split, bottom};
    result.titleLabel = {field, m, right, m + px(23)};
    result.title = {field, m + px(26), right, m + px(56)};
    int y = m + px(72);
    if (!preset) {
        result.urlLabel = {field, y, right, y + px(23)};
        y += px(26);
        const int h = std::clamp(bottom - y - px(180), px(52), px(148));
        result.url = {field, y, right, y + h};
        y += h + px(14);
    }
    const int second = field + (right - field + gap) / 2;
    for (int row = 0; row < 3; ++row) {
        result.actions[2*row] = {field, y, second - gap, y + px(32)};
        result.actions[2*row + 1] = {second, y, right, y + px(32)};
        y += px(32) + gap;
    }
    if (!preset) {
        result.actions[4].right = right;
        result.actions[5] = {};
    }
    result.note = {field, y + gap, right, std::max(y + gap + 1, bottom)};
    return result;
}

// Coordinates are always relative to the original full settings page.
// Folding away the fade controls never changes the stored rectangles.
struct SettingsGap {
    int top = 0;
    int bottom = 0;
    bool folded = false;

    int Position(int y) const {
        if (!folded || y <= top) return y;
        return std::max(top, y - (bottom - top));
    }
};

struct SettingsViewport {
    int height = 0;
    int header = 0;
    int content = 0;
    int scroll = 0;
    int wheelRemainder = 0;

    int Page() const { return std::max(1, height - header); }
    int Clamp(int pos) const { return std::clamp(pos, 0, std::max(0, content - Page())); }
    int Reveal(int top, int bottom, int margin) const {
        if (top < scroll + margin) return Clamp(top - margin);
        if (bottom > scroll + Page() - margin) return Clamp(bottom - Page() + margin);
        return Clamp(scroll);
    }
    int WheelFrom(int pos, int delta, int pixels) {
        const auto amount = static_cast<long long>(delta) * pixels + wheelRemainder;
        wheelRemainder = static_cast<int>(amount % WHEEL_DELTA);
        const auto target = pos - amount / WHEEL_DELTA;
        const int end = Clamp(content);
        if ((target <= 0 && amount > 0) || (target >= end && amount < 0)) wheelRemainder = 0;
        return static_cast<int>(std::clamp<long long>(target, 0, end));
    }
    int Wheel(int delta, int pixels) { return WheelFrom(scroll, delta, pixels); }
};

// Scale from the last deliberate scroll, never from a rounded result of
// the preceding WM_SIZE. A temporary clamp must not move the anchor.
struct SettingsScrollAnchor {
    int offset = 0;
    UINT dpi = 0;
    bool atEnd = false;
    int section = -1;

    int Resolve(const SettingsViewport& view, UINT scale, int requested, bool resizing, int jump = -1) {
        if (resizing && dpi) {
            return atEnd ? view.Clamp(view.content) : view.Clamp(MulDiv(offset, scale, dpi));
        }
        // Two headings can share the last viewport. Keep the requested
        // heading through a resize, even when the sheet didn't move.
        section = jump;
        offset = jump >= 0 ? requested : view.Clamp(requested);
        dpi = scale;
        atEnd = jump < 0 && offset > 0 && offset == view.Clamp(view.content);
        return view.Clamp(offset);
    }
};

// The client-area viewport clips a single sheet containing the native inputs.
// Positions on the sheet never depend on the scroll offset or the window height.
struct SettingsLayout {
    UINT dpi = 0;
    bool folded = false;
    RECT header{}, viewport{}, sheet{};
    std::array<RECT, 5> links{};

    bool MatchesViewport(int width, int height, UINT scale, bool fold) const {
        return dpi && dpi == scale && folded == fold && header.right == width &&
               viewport.bottom == height;
    }

    SettingsLayout Scrolled(const SettingsViewport& view) const {
        auto next = *this;
        next.sheet.top = -view.scroll;
        next.sheet.bottom = view.content - view.scroll;
        return next;
    }

    bool NeedsControlLayout(const SettingsLayout& next) const {
        return dpi != next.dpi || folded != next.folded;
    }
};

inline UINT SettingsDpi(int width, UINT monitorDpi) {
    return std::min(monitorDpi ? monitorDpi : 96u,
                    static_cast<UINT>(std::max(60, MulDiv(width, 96, 690))));
}

inline SettingsLayout CalculateSettingsLayout(int width, const SettingsViewport& view, UINT dpi, bool folded) {
    const auto px = [dpi](int dip) { return MulDiv(dip, dpi, 96); };
    SettingsLayout layout;
    layout.dpi = dpi;
    layout.folded = folded;
    const int origin = std::max(0, (width - px(690)) / 2);
    layout.header = {0, 0, width, view.header};
    layout.viewport = {0, view.header, width, std::max(view.header, view.height)};
    layout.sheet = {origin, -view.scroll, origin + px(690), view.content - view.scroll};
    const int gap = px(6);
    const int linkWidth = (px(642) - 4 * gap) / 5;
    for (int i = 0; i < static_cast<int>(layout.links.size()); ++i) {
        const int left = origin + px(24) + i * (linkWidth + gap);
        layout.links[i] = {left, px(9), left + linkWidth, px(9) + px(32)};
    }
    return layout;
}

inline RECT SettingsControlBounds(const RECT& base, const SettingsGap& gap, UINT initialDpi,
                                  UINT dpi, bool combo) {
    const auto scale = [=](int v) { return MulDiv(v, dpi, initialDpi); };
    const int left = scale(base.left);
    const int top = scale(gap.Position(base.top));
    const int height = combo ? MulDiv(220, dpi, 96) : scale(base.bottom - base.top);
    return {left, top, left + scale(base.right - base.left), top + height};
}

// A short ease-out for discrete notches only. Keep high-resolution deltas
// proportional to the device, and never queue animation behind the thumb.
struct SettingsWheel {
    static constexpr ULONGLONG duration = 96;
    static constexpr ULONGLONG lead = 8;
    int from = 0;
    int target = 0;
    ULONGLONG started = 0;
    ULONGLONG lastStep = 0;
    ULONGLONG precisionUntil = 0;
    bool active = false;

    void Cancel() {
        active = false;
        precisionUntil = 0;
    }

    int Tick(int current, ULONGLONG now, bool immediate = false) {
        if (!active) return current;
        const auto elapsed = now >= started ? now - started : 0;
        if (elapsed >= duration) {
            active = false;
            return target;
        }
        // The initial step already advances the curve by lead ms. An input
        // burst must not replay that step for every detent before the next tick.
        if (!immediate && (now < lastStep || now - lastStep < lead)) return current;
        lastStep = now;
        const int remaining = static_cast<int>(duration - elapsed);
        constexpr int total = static_cast<int>(duration + lead);
        const int next = target + MulDiv(from - target, remaining * remaining, total * total);
        if (next == target) active = false;
        return next;
    }

    int Request(SettingsViewport& view, int delta, int pixels, bool animate, ULONGLONG now) {
        if (!delta || pixels <= 0) return view.scroll;
        // Precision streams can also contain whole detents. During one
        // animation interval after a fractional delta keep those packets
        // direct, otherwise the next fractional delta cuts them short.
        if (!animate) Cancel();
        else if (delta % WHEEL_DELTA) precisionUntil = now + duration;
        if (!animate || now < precisionUntil) {
            active = false;
            return view.Wheel(delta, pixels);
        }
        // Several line events may add up to a page in a short window.
        // Only an explicit page request should bypass easing for that reason.
        const bool continuing = active && ((target > view.scroll) == (delta < 0));
        const int next = view.WheelFrom(continuing ? target : view.scroll, delta, pixels);
        if (next == view.scroll) {
            Cancel();
            return next;
        }
        if (!continuing || next != target) {
            from = view.scroll;
            target = next;
            started = now;
            active = true;
        }
        return Tick(view.scroll, now, !continuing);
    }
};

// Geometry changes are batched per parent. Preserve native pixels for a
// translation and avoid e.g. resizing a combo's drop list on every wheel tick.
inline UINT PlacementFlags(const RECT& before, const RECT& after,
                           bool optional = false, bool force = false) {
    UINT flags = SWP_NOACTIVATE | SWP_NOZORDER;
    // Empty optional bounds hide a control without moving it through its
    // neighbours. Show and reposition in the same batch on the way back.
    if (optional && IsRectEmpty(&after)) return flags | SWP_HIDEWINDOW | SWP_NOMOVE | SWP_NOSIZE;
    if (optional && (force || IsRectEmpty(&before))) return flags | SWP_SHOWWINDOW;
    if (force) return flags;
    if (before.left == after.left && before.top == after.top) flags |= SWP_NOMOVE;
    if (before.right - before.left == after.right - after.left &&
        before.bottom - before.top == after.bottom - after.top) flags |= SWP_NOSIZE;
    return flags;
}

} // namespace xiaochuang
