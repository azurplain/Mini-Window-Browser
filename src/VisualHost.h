#pragma once
#ifdef XC_VISUAL
#include <dcomp.h>
#include <windowsx.h>
#include <wrl.h>
#pragma comment(lib, "dcomp.lib")

namespace xiaochuang {
class VisualHost {
    wil::com_ptr<IDCompositionDevice> device_;
    wil::com_ptr<IDCompositionTarget> target_;
    wil::com_ptr<IDCompositionVisual> root_, content_;
    wil::com_ptr<ICoreWebView2CompositionController> visual_;
    HWND hwnd_{};
    RECT bounds_{};
    bool tracking_ = false;
    bool captured_ = false;
    EventRegistrationToken cursorToken_{};

    bool SetPageCursor() {
        POINT p{};
        HCURSOR cursor{};
        if (!visual_ || !GetCursorPos(&p) || WindowFromPoint(p) != hwnd_ ||
            !ScreenToClient(hwnd_, &p) || !PtInRect(&bounds_, p) ||
            FAILED(visual_->get_Cursor(&cursor))) return false;
        SetCursor(cursor);
        return true;
    }
    void Leave() {
        if (!tracking_) return;
        tracking_ = false;
        if (visual_) visual_->SendMouseInput(COREWEBVIEW2_MOUSE_EVENT_KIND_LEAVE,
            COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS_NONE, 0, POINT{});
    }
public:
    HRESULT Attach(HWND window, ICoreWebView2CompositionController* controller) {
        hwnd_ = window;
        visual_ = controller;
        RETURN_IF_FAILED(DCompositionCreateDevice(nullptr, IID_PPV_ARGS(device_.put())));
        RETURN_IF_FAILED(device_->CreateTargetForHwnd(window, FALSE, target_.put()));
        RETURN_IF_FAILED(device_->CreateVisual(root_.put()));
        RETURN_IF_FAILED(device_->CreateVisual(content_.put()));
        RETURN_IF_FAILED(root_->AddVisual(content_.get(), TRUE, nullptr));
        RETURN_IF_FAILED(target_->SetRoot(root_.get()));
        RETURN_IF_FAILED(visual_->put_RootVisualTarget(content_.get()));
        RETURN_IF_FAILED(visual_->add_CursorChanged(
            Microsoft::WRL::Callback<ICoreWebView2CursorChangedEventHandler>(
                [this](ICoreWebView2CompositionController*, IUnknown*) -> HRESULT {
                    if (tracking_) SetPageCursor();
                    return S_OK;
                }).Get(), &cursorToken_));
        return device_->Commit();
    }

    HRESULT Resize(const RECT& r) {
        if (!root_ || EqualRect(&bounds_, &r)) return S_OK;
        RETURN_IF_FAILED(root_->SetOffsetX(static_cast<float>(r.left)));
        RETURN_IF_FAILED(root_->SetOffsetY(static_cast<float>(r.top)));
        const D2D_RECT_F clip{0, 0, static_cast<float>(r.right - r.left),
                                    static_cast<float>(r.bottom - r.top)};
        RETURN_IF_FAILED(root_->SetClip(clip));
        RETURN_IF_FAILED(device_->Commit());
        bounds_ = r;
        return S_OK;
    }

    void CancelInput() {
        if (captured_ && GetCapture() == hwnd_) ReleaseCapture();
        captured_ = false;
        Leave();
    }
    void Reset() {
        CancelInput();
        if (visual_) {
            visual_->remove_CursorChanged(cursorToken_);
            visual_->put_RootVisualTarget(nullptr);
        }
        if (target_) target_->SetRoot(nullptr);
        if (device_) device_->Commit();
        visual_.reset();
        content_.reset();
        root_.reset();
        target_.reset();
        device_.reset();
        bounds_ = {};
        hwnd_ = nullptr;
        cursorToken_ = {};
    }

    bool Input(ICoreWebView2Controller* controller, UINT msg, WPARAM wp, LPARAM lp) {
        if (!visual_ || !controller) return false;
        if ((msg == WM_CAPTURECHANGED && captured_) || msg == WM_CANCELMODE) {
            CancelInput();
            return false;
        }
        if (msg == WM_SETCURSOR) return LOWORD(lp) == HTCLIENT && SetPageCursor();
        if (msg == WM_MOUSELEAVE) { Leave(); return true; }
        if (msg < WM_MOUSEMOVE || msg > WM_MOUSEHWHEEL) return false;
        POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        const bool wheel = msg == WM_MOUSEWHEEL || msg == WM_MOUSEHWHEEL;
        if (wheel) ScreenToClient(hwnd_, &p);
        if (!PtInRect(&bounds_, p) && !captured_) {
            if (msg == WM_MOUSEMOVE) Leave();
            return false;
        }
        if (!tracking_ && msg == WM_MOUSEMOVE) {
            TRACKMOUSEEVENT request{sizeof(request), TME_LEAVE, hwnd_, 0};
            tracking_ = TrackMouseEvent(&request) != FALSE;
        }
        switch (msg) {
        case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK:
        case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK:
        case WM_MBUTTONDOWN: case WM_MBUTTONDBLCLK:
        case WM_XBUTTONDOWN: case WM_XBUTTONDBLCLK:
            SetCapture(hwnd_);
            captured_ = GetCapture() == hwnd_;
            controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
            break;
        }
        const bool side = msg >= WM_XBUTTONDOWN && msg <= WM_XBUTTONDBLCLK;
        const UINT data = wheel ? static_cast<UINT>(GET_WHEEL_DELTA_WPARAM(wp)) :
                          side ? GET_XBUTTON_WPARAM(wp) : 0;
        p.x -= bounds_.left;
        p.y -= bounds_.top;
        if (visual_) visual_->SendMouseInput(static_cast<COREWEBVIEW2_MOUSE_EVENT_KIND>(msg),
            static_cast<COREWEBVIEW2_MOUSE_EVENT_VIRTUAL_KEYS>(LOWORD(wp)), data, p);
        if (captured_ && (msg == WM_LBUTTONUP || msg == WM_RBUTTONUP ||
            msg == WM_MBUTTONUP || msg == WM_XBUTTONUP) &&
            !(LOWORD(wp) & (MK_LBUTTON|MK_RBUTTON|MK_MBUTTON|MK_XBUTTON1|MK_XBUTTON2))) {
            captured_ = false;
            if (GetCapture() == hwnd_) ReleaseCapture();
        }
        return true;
    }
};
}
#endif
