#pragma once

#include "AppModel.h"

#include <atomic>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace xiaochuang {

constexpr UINT kMessageMouseHotkey = WM_APP + 40;
constexpr UINT kMessageKeyboardHotkey = WM_APP + 42;
constexpr UINT_PTR kHotkeyHoldTimerId = 4401;

enum class HotkeyGesture {
    Trigger,
    Tap,
    HoldStart,
    HoldStop,
};

struct ActiveHotkey {
    int id = 0;
    UINT modifiers = 0;
    UINT key = 0;

    bool operator==(const ActiveHotkey&) const = default;
    bool Mouse() const { return key == VK_MBUTTON || key == VK_XBUTTON1 || key == VK_XBUTTON2; }
    bool MatchesMessage(int identifier, LPARAM chord) const {
        // Some local test senders provide only an id. A real WM_HOTKEY
        // includes the original chord, which may predate a settings change.
        return id && id == identifier && !Mouse() &&
            (!chord || (HIWORD(chord) == key && (LOWORD(chord) & ~static_cast<UINT>(MOD_NOREPEAT)) == modifiers));
    }
};

using ActiveHotkeys = std::array<ActiveHotkey, kHotkeyCount>;

inline ActiveHotkeys RequestedHotkeys(const std::array<HotkeyBinding, kHotkeyCount>& bindings,
                                     bool hidden, bool backgroundMedia, bool suppressed) {
    ActiveHotkeys requested{};
    if (suppressed) return requested;
    for (size_t index = 0; index < bindings.size(); ++index) {
        const auto action = static_cast<HotkeyAction>(index);
        const auto& binding = bindings[index];
        if (!binding.enabled || !binding.virtualKey || !binding.id) continue;
        if (hidden && action != HotkeyAction::ToggleHidden &&
            !(backgroundMedia && IsMediaAction(action))) continue;
        requested[index] = {binding.id, binding.modifiers, binding.virtualKey};
    }
    return requested;
}

// Remove all changed registrations before installing new ones, so two keys
// can be swapped. Failed registrations remain empty and are retried alone.
template <typename Remove, typename Install>
void UpdateHotkeyRegistrations(ActiveHotkeys& active, const ActiveHotkeys& requested,
                               Remove remove, Install install) {
    for (size_t index = 0; index < active.size(); ++index) {
        auto& item = active[index];
        if (item.id && item != requested[index]) {
            if (!item.Mouse()) remove(item.id);
            item = {};
        }
    }
    for (size_t index = 0; index < active.size(); ++index) {
        const auto& item = requested[index];
        if (!active[index].id && item.id && (item.Mouse() || install(index, item)))
            active[index] = item;
    }
}

class HotkeyManager {
public:
    using ActionCallback = std::function<void(HotkeyAction, HotkeyGesture)>;
    using CaptureCallback = std::function<void(UINT, UINT)>;

    HotkeyManager() = default;
    ~HotkeyManager();
    HotkeyManager(const HotkeyManager&) = delete;
    HotkeyManager& operator=(const HotkeyManager&) = delete;

    bool Start(HWND window, std::array<HotkeyBinding, kHotkeyCount>* bindings,
               ActionCallback callback);
    void Stop();
    void Refresh(bool hidden, bool backgroundMediaHotkeys, bool inputSuppressed);
    bool HandleHotkeyMessage(int identifier, LPARAM chord);
    bool HandleMouseMessage(WPARAM virtualKey, LPARAM packedState);
    bool HandleKeyboardMessage(WPARAM virtualKey, LPARAM packedState);
    void Tick();
    void CancelActiveGesture();
    void SetImmersiveWebFullscreen(bool active) noexcept {
        suppressEscapeForFocusedWebView_ = active;
    }

    void BeginMouseCapture(CaptureCallback callback);
    void CancelMouseCapture();
    bool IsCapturing() const noexcept { return static_cast<bool>(captureCallback_); }
    bool IsInputSuppressed() const noexcept { return inputSuppressed_; }

    const std::vector<std::wstring>& RegistrationErrors() const noexcept { return registrationErrors_; }

private:
    struct PendingGesture {
        HotkeyAction action = HotkeyAction::SeekBackward;
        UINT virtualKey = 0;
        bool mouse = false;
        bool releaseByMessage = false;
        bool holding = false;
        ULONGLONG startedAt = 0;
    };

    static LRESULT CALLBACK KeyboardHookProc(int code, WPARAM message, LPARAM data);
    static DWORD WINAPI RawInputThreadProc(void* context);
    static LRESULT CALLBACK RawInputWindowProc(HWND window, UINT message,
                                               WPARAM wParam, LPARAM lParam);
    DWORD RunRawInputThread();
    void UpdateRawMouseRegistration();
    void SetRawMouseRegistration(bool enabled);
    bool NeedsRawMouseInput() const;
    void HandleRawInput(LPARAM rawInputHandle) const;
    std::optional<HotkeyAction> FindAction(UINT virtualKey, UINT modifiers, bool mouse) const;
    void TriggerAction(HotkeyAction action);
    void BeginGesture(HotkeyAction action, UINT virtualKey, bool mouse,
                      bool releaseByMessage = false);
    void ReleaseGesture();
    static UINT CurrentModifiers();
    static std::optional<size_t> MouseStateIndex(UINT virtualKey);

    static HotkeyManager* instance_;
    HWND window_ = nullptr;
    HHOOK keyboardHook_ = nullptr;
    HANDLE rawInputThread_ = nullptr;
    HANDLE rawInputReadyEvent_ = nullptr;
    DWORD rawInputThreadId_ = 0;
    std::atomic<HWND> rawInputWindow_{nullptr};
    std::atomic_bool rawMouseRegistered_{false};
    std::array<HotkeyBinding, kHotkeyCount>* bindings_ = nullptr;
    ActionCallback callback_;
    CaptureCallback captureCallback_;
    std::optional<PendingGesture> pending_;
    std::vector<std::wstring> registrationErrors_;
    ActiveHotkeys active_{};
    bool inputSuppressed_ = false;
    std::array<bool, 3> mouseDown_{};
    std::array<bool, 256> keyboardDown_{};
    std::array<ULONGLONG, 2> lastWindowActionAt_{};
    std::atomic_bool suppressEscapeForFocusedWebView_{false};
};

} // namespace xiaochuang
