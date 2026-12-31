#include "Application.h"

#include <commctrl.h>
#include <algorithm>
#include <chrono>

namespace xiaochuang {

bool Application::PositionChildren(std::span<const Placement> placements, bool force) {
    int count = 0;
    for (const auto& p : placements)
        if (p.window && (force || !EqualRect(&p.before, &p.after))) ++count;
    if (!count) return true;
    const auto apply = [&](bool batch) {
        HDWP moves = batch ? BeginDeferWindowPos(count) : nullptr;
        bool success = true;
        for (const auto& p : placements) {
            const auto& r = p.after;
            if (!p.window || (!force && EqualRect(&p.before, &r))) continue;
            const UINT flags = PlacementFlags(p.before, r, p.optional, force);
            const int w = r.right - r.left, h = r.bottom - r.top;
            if (batch) {
                if (!moves) return false;
                moves = DeferWindowPos(moves, p.window, nullptr, r.left, r.top, w, h, flags);
            } else if (!SetWindowPos(p.window, nullptr, r.left, r.top, w, h, flags)) {
                success = false;
            }
        }
        return batch ? moves && EndDeferWindowPos(moves) : success;
    };
    return (count > 1 && apply(true)) || apply(false);
}

LRESULT CALLBACK Application::SettingsSurfaceProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* app = reinterpret_cast<Application*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        app = static_cast<Application*>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    }
    if (app && app->settingsWindow_) {
        switch (message) {
        case WM_PAINT:
        case WM_ERASEBKGND:
        case WM_PRINTCLIENT:
            return app->PaintPopupSurface(window, message, wParam);
        case WM_COMMAND:
        case WM_NOTIFY:
        case WM_DRAWITEM:
        case WM_HSCROLL:
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX:
            return SendMessageW(app->settingsWindow_, message, wParam, lParam);
        }
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

LRESULT Application::PaintPopupSurface(HWND window, UINT message, WPARAM wParam) {
    // Paint only uncovered pixels, together with the native children in the
    // system's buffered paint cycle. Do not hold a window DC between frames.
    if (message == WM_ERASEBKGND) return 1;
    if (message == WM_PRINTCLIENT) {
        const HDC dc = reinterpret_cast<HDC>(wParam);
        RECT clip{};
        if (dc && GetClipBox(dc, &clip) > NULLREGION) theme_.FillBackground(dc, clip, theme_.Palette().window);
        return 0;
    }
    PAINTSTRUCT paint{};
    const HDC dc = BeginPaint(window, &paint);
    if (dc) theme_.FillBackground(dc, paint.rcPaint, theme_.Palette().window);
    EndPaint(window, &paint);
    return 0;
}

namespace {
ULONGLONG ScrollTimeMs() {
    using namespace std::chrono;
    return static_cast<ULONGLONG>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}
}

void Application::ReadWheelOptions() {
    BOOL enabled = FALSE;
    animateWheel_ = SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0) && enabled;
    if (!SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &wheelLines_, 0)) wheelLines_ = 3;
    StopSettingsScroll();
}

void Application::StopSettingsScroll() {
    if (settingsWheel_.active && settingsWindow_) KillTimer(settingsWindow_, kSettingsScrollTimerId);
    settingsWheel_.Cancel();
    settingsView_.wheelRemainder = 0;
}

void Application::ScrollSettingsWheel(int delta) {
    if (!settingsWindow_ || settingsDropDown_ || !delta || !wheelLines_ || !IsWindowVisible(settingsWindow_)) return;
    const bool byPage = wheelLines_ == WHEEL_PAGESCROLL;
    const int distance = byPage ? settingsView_.Page() :
        MulDiv(24, settingsLayoutDpi_, 96) * static_cast<int>(std::min(20u, wheelLines_));
    const bool running = settingsWheel_.active;
    int next = settingsWheel_.Request(settingsView_, delta, distance, animateWheel_ && !byPage,
                                      ScrollTimeMs());
    if (running && !settingsWheel_.active) KillTimer(settingsWindow_, kSettingsScrollTimerId);
    if (!running && settingsWheel_.active && !SetTimer(settingsWindow_, kSettingsScrollTimerId, 12, nullptr)) {
        next = settingsWheel_.target;
        settingsWheel_.Cancel();
    }
    if (next != settingsView_.scroll) LayoutSettings(next);
}

void Application::HandleSettingsScrollTick() {
    if (!settingsWheel_.active) return;
    if (!IsWindowVisible(settingsWindow_)) {
        StopSettingsScroll();
        return;
    }
    const int next = settingsWheel_.Tick(settingsView_.scroll, ScrollTimeMs());
    if (!settingsWheel_.active) KillTimer(settingsWindow_, kSettingsScrollTimerId);
    if (next != settingsView_.scroll) LayoutSettings(next);
}

void Application::LayoutSettings(int scroll, bool resize, int jump) {
    if (settingsLayoutBusy_ || !settingsWindow_ || !settingsSheet_ || settingsItems_.empty()) return;
    settingsLayoutBusy_ = true;
    const auto finish = wil::scope_exit([this] { settingsLayoutBusy_ = false; });
    auto& view = settingsView_;
    const int oldContent = view.content, oldPage = view.Page(), oldScroll = view.scroll;
    const auto& old = settingsLayout_;
    const auto px = [this](int dip) { return MulDiv(dip, settingsLayoutDpi_, 96); };
    const auto scale = [this](int value) { return MulDiv(value, settingsLayoutDpi_, settingsBaseDpi_); };
    const bool preserveAnchor = resize && old.dpi && old.folded == fadeGap_.folded;
    int width = old.header.right;
    if (resize || !old.dpi) {
        RECT client{};
        if (!GetClientRect(settingsWindow_, &client) || IsRectEmpty(&client)) return;
        width = client.right;
        const auto nextDpi = SettingsDpi(width, GetDpiForWindow(settingsWindow_));
        // WM_DPICHANGED can deliver a synchronous WM_SIZE. Do not lay out
        // twice or interrupt an active wheel animation on an unchanged size.
        if (old.MatchesViewport(width, client.bottom, nextDpi, fadeGap_.folded)) return;
        StopSettingsScroll();
        if (nextDpi != settingsLayoutDpi_) {
            if (!preserveAnchor) scroll = MulDiv(scroll, nextDpi, settingsLayoutDpi_);
            settingsLayoutDpi_ = nextDpi;
        }
        view.height = client.bottom;
        view.header = px(50);
        view.content = scale(fadeGap_.Position(settingsBaseHeight_));
    }
    if (!resize && jump < 0 && old.dpi && view.scroll == view.Clamp(scroll)) return;
    const int target = settingsAnchor_.Resolve(view, settingsLayoutDpi_, scroll, preserveAnchor, jump);
    view.scroll = target;
    const auto next = resize || !old.dpi
        ? CalculateSettingsLayout(width, view, settingsLayoutDpi_, fadeGap_.folded)
        : old.Scrolled(view);
    const bool rangeChanged = !old.dpi || view.content != oldContent || view.Page() != oldPage;
    if (rangeChanged || target != oldScroll) {
        SCROLLINFO info{sizeof(info), SIF_POS};
        if (rangeChanged) {
            info.fMask |= SIF_RANGE | SIF_PAGE | SIF_DISABLENOSCROLL;
            info.nMax = view.content - 1;
            info.nPage = static_cast<UINT>(view.Page());
        }
        info.nPos = target;
        SetScrollInfo(settingsWindow_, SB_VERT, &info, TRUE);
    }

    const int previous = selectedSection_;
    selectedSection_ = settingsAnchor_.section;
    if (selectedSection_ < 0) {
        selectedSection_ = 0;
        for (int i = 0; i < static_cast<int>(settingsSections_.size()); ++i) {
            if (target >= scale(fadeGap_.Position(settingsSections_[i])) - px(8)) selectedSection_ = i;
        }
        if (target > 0 && target == view.Clamp(view.content))
            selectedSection_ = static_cast<int>(settingsSections_.size()) - 1;
    }

    // Keep each parent in a separate batch. The normal wheel path reaches
    // only the sheet move. It does no font, combo, item or navigation layout.
    bool placed = true;
    const bool fontChanged = MulDiv(15, old.dpi, 96) != px(15);
    if (resize || !old.dpi) {
        std::array<Placement, 7> header{};
        for (size_t i = 0; i < settingsLinks_.size(); ++i) {
            if (fontChanged) SetControlFont(settingsLinks_[i], FontForDpi(next.dpi));
            header[i] = {settingsLinks_[i], old.links[i], next.links[i]};
        }
        header[5] = {settingsPanel_, old.header, next.header};
        header[6] = {settingsClip_, old.viewport, next.viewport};
        placed = PositionChildren(header, !old.dpi);
    }
    if (old.NeedsControlLayout(next)) {
        std::vector<Placement> rows;
        rows.reserve(settingsItems_.size());
        for (const auto& item : settingsItems_) {
            if (fontChanged) SetControlFont(item.control, FontForDpi(next.dpi, item.heading));
            if (item.combo && MulDiv(22, old.dpi, 96) != px(22))
                SendMessageW(item.control, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1), px(22));
            const auto r = item.fadeOnly && next.folded ? RECT{} :
                SettingsControlBounds(item.bounds, fadeGap_, settingsBaseDpi_, next.dpi, item.combo);
            rows.push_back({item.control, item.placed, r, item.fadeOnly});
        }
        if (PositionChildren(rows, !old.dpi)) {
            for (size_t i = 0; i < rows.size(); ++i) settingsItems_[i].placed = rows[i].after;
        } else placed = false;
    }
    const Placement sheet[] = {{settingsSheet_, old.sheet, next.sheet}};
    placed = PositionChildren(sheet, !old.dpi) && placed;
    settingsLayout_ = next;
    if (!placed) settingsLayout_.dpi = 0;
    if (previous != selectedSection_) {
        InvalidateRect(settingsLinks_[previous], nullptr, FALSE);
        InvalidateRect(settingsLinks_[selectedSection_], nullptr, FALSE);
    }
}

void Application::RevealSetting(HWND control) {
    if (!control || !settingsWindow_) return;
    StopSettingsScroll();
    const auto scale = [this](int value) { return MulDiv(value, settingsLayoutDpi_, settingsBaseDpi_); };
    for (const auto& item : settingsItems_) {
        if (item.control != control && !IsChild(item.control, control)) continue;
        const int margin = MulDiv(14, settingsLayoutDpi_, 96);
        LayoutSettings(settingsView_.Reveal(scale(fadeGap_.Position(item.bounds.top)),
                                           scale(fadeGap_.Position(item.bounds.bottom)), margin));
        return;
    }
}

void Application::SelectSettingsSection(int section) {
    if (section < 0 || section >= static_cast<int>(settingsSections_.size())) return;
    StopSettingsScroll();
    if (captureAction_) CancelHotkeyCapture();
    const int pos = section == 0 ? 0 : MulDiv(fadeGap_.Position(settingsSections_[section]), settingsLayoutDpi_, settingsBaseDpi_);
    LayoutSettings(pos, false, section);
    const HWND anchors[] = {settingsControls_.home,
        IsWindowEnabled(settingsControls_.radius) ? settingsControls_.radius : settingsControls_.style,
        settingsControls_.hotkeys.front(), settingsControls_.holdRate, settingsControls_.logAutoClean};
    if (IsWindowEnabled(anchors[section])) {
        SetFocus(anchors[section]);
        RevealSetting(anchors[section]);
    }
}

void Application::LayoutLibrary(HWND window, bool preset) {
    RECT client{};
    if (!GetClientRect(window, &client) || IsRectEmpty(&client)) return;
    const auto dpi = GetDpiForWindow(window);
    auto& cache = preset ? presetControls_.positions : bookmarkControls_.positions;
    const auto& old = cache.layout;
    const auto next = CalculateLibraryLayout(client.right, client.bottom, dpi, preset);
    // Seven fields at most, plus the actions. All share one parent.
    std::array<Placement, 7 + std::size(LibraryLayout{}.actions)> controls{};
    size_t used = 0;
    const auto place = [&](HWND child, const RECT& before, const RECT& after, bool title = false) {
        if (cache.dpi != dpi) SetControlFont(child, FontForDpi(dpi, title));
        controls[used++] = {child, before, after};
    };
    if (preset) {
        auto& ui = presetControls_;
        place(ui.search, old.search, next.search);
        place(ui.list, old.list, next.list);
        place(ui.nameLabel, old.titleLabel, next.titleLabel, true);
        place(ui.name, old.title, next.title);
        place(ui.note, old.note, next.note);
        constexpr int ids[] = {PresetApply, PresetAdd, PresetSaveName, PresetUpdate, PresetDelete, PresetReset};
        for (size_t i = 0; i < std::size(ids); ++i)
            place(GetDlgItem(window, ids[i]), old.actions[i], next.actions[i]);
    } else {
        auto& ui = bookmarkControls_;
        place(ui.search, old.search, next.search);
        place(ui.list, old.list, next.list);
        place(ui.titleLabel, old.titleLabel, next.titleLabel, true);
        place(ui.title, old.title, next.title);
        place(ui.urlLabel, old.urlLabel, next.urlLabel, true);
        place(ui.url, old.url, next.url);
        place(ui.note, old.note, next.note);
        constexpr int ids[] = {BookmarkSave, BookmarkOpen, BookmarkNew, BookmarkDelete, BookmarkCurrent};
        for (size_t i = 0; i < std::size(ids); ++i)
            place(GetDlgItem(window, ids[i]), old.actions[i], next.actions[i]);
    }
    if (PositionChildren({controls.data(), used}, !cache.dpi)) cache = {dpi, next};
    else cache.dpi = 0;
}

} // namespace xiaochuang
