#include "InputGuard.h"

#include "CoreLogic.h"

#include <UIAutomation.h>
#include <dwmapi.h>
#include <wrl/client.h>

#include <array>
#include <algorithm>
#include <cwctype>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <string>
#include <vector>

#pragma comment(lib, "uiautomationcore.lib")

namespace xiaochuang {

namespace {

bool ReadOnlyEdit(HWND window, const wchar_t* type) {
    return (!_wcsicmp(type, L"Edit") || !_wcsnicmp(type, L"RichEdit", 8)) &&
           (GetWindowLongPtrW(window, GWL_STYLE) & ES_READONLY);
}

std::optional<DWORD> ProcessIntegrityLevel(DWORD processId) {
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
    if (!process) return std::nullopt;

    HANDLE token = nullptr;
    if (!OpenProcessToken(process, TOKEN_QUERY, &token)) {
        CloseHandle(process);
        return std::nullopt;
    }

    DWORD byteCount = 0;
    const BOOL sizeQuery = GetTokenInformation(token, TokenIntegrityLevel, nullptr, 0, &byteCount);
    if (sizeQuery != FALSE || GetLastError() != ERROR_INSUFFICIENT_BUFFER) {
        CloseHandle(token);
        CloseHandle(process);
        return std::nullopt;
    }
    std::vector<BYTE> buffer(byteCount);
    DWORD integrityLevel = 0;
    if (byteCount != 0 &&
        GetTokenInformation(token, TokenIntegrityLevel, buffer.data(), byteCount, &byteCount)) {
        const auto* label = reinterpret_cast<const TOKEN_MANDATORY_LABEL*>(buffer.data());
        if (label->Label.Sid && IsValidSid(label->Label.Sid)) {
            const PUCHAR count = GetSidSubAuthorityCount(label->Label.Sid);
            if (count && *count != 0) {
                const PDWORD level = GetSidSubAuthority(label->Label.Sid, *count - 1);
                if (level) integrityLevel = *level;
            }
        }
    }
    CloseHandle(token);
    CloseHandle(process);
    if (integrityLevel == 0) return std::nullopt;
    return integrityLevel;
}

bool CanInspectWithUiAutomation(DWORD foregroundProcessId) {
    const auto current = ProcessIntegrityLevel(GetCurrentProcessId());
    const auto foreground = ProcessIntegrityLevel(foregroundProcessId);
    return current.has_value() && foreground.has_value() && *foreground <= *current;
}

} // namespace

struct InputGuard::AsyncResult {
    HWND foreground = nullptr;
    HWND focusedWindow = nullptr;
    DWORD threadId = 0;
    ULONGLONG sequence = 0;
    DWORD elapsedMilliseconds = 0;
    DWORD automationProcessId = 0;
    HWND automationWindow = nullptr;
    bool typing = false;
    bool automationAvailable = false;
};

struct InputGuard::WorkerState {
    struct Request {
        HWND foreground = nullptr;
        HWND focusedWindow = nullptr;
        DWORD threadId = 0;
        ULONGLONG sequence = 0;
    };

    ~WorkerState() {
        if (requestEvent) CloseHandle(requestEvent);
        if (stopEvent) CloseHandle(stopEvent);
    }

    std::mutex mutex;
    HANDLE stopEvent = nullptr;
    HANDLE requestEvent = nullptr;
    HWND applicationWindow = nullptr;
    Request request;
    std::unique_ptr<AsyncResult> latestResult;
    bool stopping = false;
};

InputGuard* InputGuard::instance_ = nullptr;

InputGuard::~InputGuard() {
    Stop();
}

bool InputGuard::Start(HWND applicationWindow, StateCallback callback) {
    Stop();
    applicationWindow_ = applicationWindow;
    callback_ = std::move(callback);
    enabled_ = true;
    instance_ = this;

    auto state = std::make_shared<WorkerState>();
    state->applicationWindow = applicationWindow;
    state->stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    state->requestEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (state->stopEvent && state->requestEvent) {
        auto* threadContext = new (std::nothrow) std::shared_ptr<WorkerState>(state);
        if (threadContext) {
            workerThread_ = CreateThread(nullptr, 0, WorkerThreadProc, threadContext, 0, nullptr);
            if (!workerThread_) delete threadContext;
        }
    }
    if (workerThread_) workerState_ = std::move(state);

    foregroundHook_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND,
                                      nullptr, WinEventProc, 0, 0,
                                      WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    focusHook_ = SetWinEventHook(EVENT_OBJECT_FOCUS, EVENT_OBJECT_FOCUS,
                                 nullptr, WinEventProc, 0, 0,
                                 WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    Refresh();
    return foregroundHook_ != nullptr && focusHook_ != nullptr && workerThread_ != nullptr;
}

void InputGuard::Stop() {
    if (foregroundHook_) {
        UnhookWinEvent(foregroundHook_);
        foregroundHook_ = nullptr;
    }
    if (focusHook_) {
        UnhookWinEvent(focusHook_);
        focusHook_ = nullptr;
    }
    if (workerState_) {
        {
            const std::lock_guard lock(workerState_->mutex);
            workerState_->stopping = true;
            workerState_->applicationWindow = nullptr;
        }
        SetEvent(workerState_->stopEvent);
        SetEvent(workerState_->requestEvent);
    }
    if (workerThread_) {
        // A broken provider may never return from a UIA call. The worker owns all
        // of its state, so application shutdown never waits indefinitely.
        WaitForSingleObject(workerThread_, 200);
        CloseHandle(workerThread_);
        workerThread_ = nullptr;
    }
    workerState_.reset();
    callback_ = {};
    applicationWindow_ = nullptr;
    nativeEdit_ = nullptr;
    webTyping_ = false;
    typing_ = false;
    externalObservationArmed_ = false;
    focusMessagePending_.store(false);
    foregroundChangePending_.store(false);
    lastQueuedForeground_ = nullptr;
    lastQueuedFocus_ = nullptr;
    automationForeground_ = nullptr;
    automationFocus_ = nullptr;
    latestRequestSequence_ = 0;
    focusChanged_ = false;
    imeForeground_ = nullptr;
    imeTrailingUntil_ = 0;
    statusText_ = L"UI Automation 尚未运行";
    if (instance_ == this) instance_ = nullptr;
}

void InputGuard::SetEnabled(bool enabled) {
    if (enabled_ == enabled) return;
    enabled_ = enabled;
    if (!enabled_) {
        ++latestRequestSequence_;
        automationForeground_ = nullptr;
        lastQueuedForeground_ = nullptr;
        imeTrailingUntil_ = 0;
        ApplyTyping(false);
    } else {
        Refresh();
    }
}

void InputGuard::SetWebTyping(bool typing) {
    if (webTyping_ == typing) return;
    webTyping_ = typing;
    Refresh();
}

bool InputGuard::Refresh() {
    if (!enabled_) {
        ApplyTyping(false);
        return false;
    }
    const HWND foreground = GetForegroundWindow();
    const bool applicationForeground = foreground == applicationWindow_;
    if (imeForeground_ && imeForeground_ != foreground) {
        imeForeground_ = nullptr;
        imeTrailingUntil_ = 0;
    }
    bool systemTyping = DetectSystemTextInput();
    if (!systemTyping && GetTickCount64() < imeTrailingUntil_) systemTyping = true;
    const bool next = ShouldApplyWebTypingGuard(webTyping_, applicationForeground) || systemTyping;
    ApplyTyping(next);
    return typing_;
}

void InputGuard::HandleAsyncResult() {
    if (!workerState_) return;
    std::unique_ptr<AsyncResult> result;
    {
        const std::lock_guard lock(workerState_->mutex);
        result = std::move(workerState_->latestResult);
    }
    if (!result || !enabled_ || result->sequence < latestRequestSequence_) return;

    DWORD currentProcessId = 0;
    const HWND foreground = GetForegroundWindow();
    const DWORD threadId = foreground
        ? GetWindowThreadProcessId(foreground, &currentProcessId) : 0;
    if (foreground != result->foreground || threadId != result->threadId) return;

    GUITHREADINFO info{sizeof(info)};
    const HWND focusedWindow = GetGUIThreadInfo(threadId, &info) ? info.hwndFocus : nullptr;
    if (result->focusedWindow && focusedWindow && result->focusedWindow != focusedWindow) return;

    // Some providers briefly return an element that belongs to the previously
    // focused application. Never let that unrelated result suppress the
    // current foreground application's hotkeys.
    if (result->typing) {
        const HWND foregroundRoot = foreground ? GetAncestor(foreground, GA_ROOT) : nullptr;
        const HWND automationRoot = result->automationWindow
            ? GetAncestor(result->automationWindow, GA_ROOT) : nullptr;
        const bool matchingWindow = foregroundRoot && automationRoot == foregroundRoot;
        const bool matchingProcess = result->automationProcessId != 0 &&
            result->automationProcessId == currentProcessId;
        if (!matchingWindow && !matchingProcess) return;
    }

    automationForeground_ = result->foreground;
    automationThreadId_ = result->threadId;
    automationFocus_ = result->focusedWindow;
    automationTyping_ = result->typing;
    automationCompletedAt_ = GetTickCount64();
    statusText_ = result->automationAvailable ?
        (L"UI Automation " + std::to_wstring(result->elapsedMilliseconds) + L" ms，结果=" +
         (result->typing ? L"输入中" : L"非输入")) :
        L"UI Automation 不可用";
    Refresh();
}

bool InputGuard::EligibleForeground(HWND window, DWORD expectedPid) {
    if (!window || !IsWindow(window) || window == GetDesktopWindow() ||
        window == GetShellWindow() || GetAncestor(window, GA_ROOT) != window ||
        !IsWindowVisible(window) || !IsWindowEnabled(window) || IsIconic(window)) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (!pid || pid == GetCurrentProcessId() || (expectedPid && pid != expectedPid)) return false;
    if (GetWindowLongPtrW(window, GWL_EXSTYLE) & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) return false;
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) &&
        cloaked) return false;
    wchar_t name[128]{};
    return GetClassNameW(window, name, 128) && _wcsicmp(name, L"Progman") &&
        _wcsicmp(name, L"WorkerW") && _wcsicmp(name, L"Shell_TrayWnd") &&
        _wcsicmp(name, L"Shell_SecondaryTrayWnd");
}

// Out-of-context WinEvents run on the installing UI thread.
void InputGuard::ObserveForeground(HWND window) {
    DWORD pid = 0;
    if (GetWindowThreadProcessId(window, &pid) && EligibleForeground(window, pid)) {
        previousForeground_ = window;
        previousPid_ = pid;
    }
}

HWND InputGuard::PreviousForeground() const {
    return EligibleForeground(previousForeground_, previousPid_) ? previousForeground_ : nullptr;
}

bool InputGuard::ConsumePendingEvents() {
    // Chromium and office apps can move between different editable elements
    // without changing either HWND. Debounce the events, not the new target.
    if (focusMessagePending_.exchange(false)) focusChanged_ = true;
    return foregroundChangePending_.exchange(false);
}

void CALLBACK InputGuard::WinEventProc(HWINEVENTHOOK, DWORD event, HWND window, LONG, LONG, DWORD, DWORD) {
    if (instance_ && instance_->applicationWindow_) {
        instance_->externalObservationArmed_ = true;
        if (event == EVENT_SYSTEM_FOREGROUND) {
            instance_->ObserveForeground(window);
            instance_->foregroundChangePending_.store(true);
        }
        if (!instance_->focusMessagePending_.exchange(true) &&
            !PostMessageW(instance_->applicationWindow_, kMessageInputFocusChanged, 0, 0)) {
            instance_->focusMessagePending_.store(false);
        }
    }
}

bool InputGuard::DetectSystemTextInput() {
    if (!applicationWindow_) return false;

    const HWND foreground = GetForegroundWindow();
    if (!foreground) return false;
    DWORD foregroundProcessId = 0;
    const DWORD threadId = GetWindowThreadProcessId(foreground, &foregroundProcessId);
    const bool foregroundIsApplication = foregroundProcessId == GetCurrentProcessId();
    if (foregroundIsApplication) {
        const HWND focusedWindow = GetFocus();
        if (!focusedWindow) return false;
        wchar_t className[128]{};
        GetClassNameW(focusedWindow, className, static_cast<int>(std::size(className)));
        return !ReadOnlyEdit(focusedWindow, className) &&
               (focusedWindow == nativeEdit_ || IsEditableClassName(className));
    }
    if (!ShouldInspectTextInputProcess(false, externalObservationArmed_)) return false;

    GUITHREADINFO info{sizeof(info)};
    const bool hasThreadInfo = GetGUIThreadInfo(threadId, &info) != FALSE;
    const HWND focusedWindow = hasThreadInfo ? info.hwndFocus : nullptr;
    if (focusedWindow) {
        wchar_t className[128]{};
        GetClassNameW(focusedWindow, className, static_cast<int>(std::size(className)));
        if (ReadOnlyEdit(focusedWindow, className)) return false;
        if (IsImeClassName(className)) {
            imeForeground_ = foreground;
            imeTrailingUntil_ = GetTickCount64() + 1500;
            return true;
        }
        if (IsEditableClassName(className)) return true;
    }
    if (hasThreadInfo && info.hwndCaret && info.hwndFocus == info.hwndCaret &&
        IsWindowVisible(info.hwndCaret)) {
        RECT client{};
        if (GetClientRect(info.hwndCaret, &client) &&
            IsUsableTextCaret(info.rcCaret, client, true)) return true;
    }

    if (threadId && foregroundProcessId) QueueAutomationCheck(foreground, threadId, focusedWindow);
    const ULONGLONG now = GetTickCount64();
    return automationForeground_ == foreground && automationThreadId_ == threadId &&
        (!automationFocus_ || !focusedWindow || automationFocus_ == focusedWindow) &&
        now - automationCompletedAt_ <= 3000 && automationTyping_;
}

void InputGuard::QueueAutomationCheck(HWND foreground, DWORD threadId, HWND focusedWindow) {
    if (!workerState_) return;
    const ULONGLONG now = GetTickCount64();
    const bool same = lastQueuedForeground_ == foreground && lastQueuedFocus_ == focusedWindow;
    if (!DueForInputCheck(same, focusChanged_, now - lastQueuedAt_)) return;
    focusChanged_ = false;
    lastQueuedForeground_ = foreground;
    lastQueuedFocus_ = focusedWindow;
    lastQueuedAt_ = now;

    {
        const std::lock_guard lock(workerState_->mutex);
        if (workerState_->stopping) return;
        workerState_->request.foreground = foreground;
        workerState_->request.focusedWindow = focusedWindow;
        workerState_->request.threadId = threadId;
        workerState_->request.sequence = ++latestRequestSequence_;
    }
    SetEvent(workerState_->requestEvent);
}

void InputGuard::ApplyTyping(bool typing) {
    if (typing_ == typing) return;
    typing_ = typing;
    if (callback_) callback_(typing_);
}

DWORD WINAPI InputGuard::WorkerThreadProc(void* context) {
    std::unique_ptr<std::shared_ptr<WorkerState>> holder(
        static_cast<std::shared_ptr<WorkerState>*>(context));
    if (!holder || !*holder) return 1;
    const std::shared_ptr<WorkerState> state = std::move(*holder);

    const HRESULT comResult = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    Microsoft::WRL::ComPtr<IUIAutomation> automation;
    if (SUCCEEDED(comResult)) {
        const HRESULT automationResult = CoCreateInstance(
            CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(automation.GetAddressOf()));
        if (FAILED(automationResult)) automation.Reset();
    }

    const HANDLE events[] = {state->stopEvent, state->requestEvent};
    for (;;) {
        const DWORD wait = WaitForMultipleObjects(static_cast<DWORD>(std::size(events)), events,
                                                  FALSE, INFINITE);
        if (wait == WAIT_OBJECT_0) break;
        if (wait != WAIT_OBJECT_0 + 1) break;

        WorkerState::Request request;
        {
            const std::lock_guard lock(state->mutex);
            if (state->stopping) break;
            request = state->request;
            ResetEvent(state->requestEvent);
        }
        const ULONGLONG started = GetTickCount64();
        DWORD automationProcessId = 0;
        HWND automationWindow = nullptr;
        // Run the token queries only for an actual request on the worker.
        // Check that the requested external window is still in front both
        // before inspecting its permissions and before asking the provider.
        DWORD processId = 0;
        if (GetForegroundWindow() != request.foreground ||
            GetWindowThreadProcessId(request.foreground, &processId) != request.threadId ||
            !processId || processId == GetCurrentProcessId()) continue;
        const bool allowed = automation && CanInspectWithUiAutomation(processId);
        if (GetForegroundWindow() != request.foreground) continue;
        const bool typing = allowed && DetectWithUiAutomation(
            automation.Get(), &automationProcessId, &automationWindow);
        auto result = std::make_unique<AsyncResult>();
        result->foreground = request.foreground;
        result->focusedWindow = request.focusedWindow;
        result->threadId = request.threadId;
        result->sequence = request.sequence;
        result->elapsedMilliseconds = static_cast<DWORD>(
            std::min<ULONGLONG>(GetTickCount64() - started, MAXDWORD));
        result->automationProcessId = automationProcessId;
        result->automationWindow = automationWindow;
        result->typing = typing;
        result->automationAvailable = allowed;

        // WM_DESTROY can discard queued messages. Keep ownership in the
        // worker state and use a plain notification with no foreign pointer.
        const std::lock_guard lock(state->mutex);
        if (!state->stopping && state->applicationWindow) {
            const bool queued = state->latestResult != nullptr;
            state->latestResult = std::move(result);
            if (!queued && !PostMessageW(state->applicationWindow, kMessageInputGuardResult, 0, 0))
                state->latestResult.reset();
        }
    }
    automation.Reset();
    if (SUCCEEDED(comResult)) CoUninitialize();
    return 0;
}

bool InputGuard::DetectWithUiAutomation(IUIAutomation* automation,
                                        DWORD* elementProcessId, HWND* elementWindow) {
    if (elementProcessId) *elementProcessId = 0;
    if (elementWindow) *elementWindow = nullptr;
    if (!automation) return false;
    Microsoft::WRL::ComPtr<IUIAutomationElement> element;
    if (FAILED(automation->GetFocusedElement(element.GetAddressOf())) || !element) return false;
    int processId = 0;
    UIA_HWND nativeWindow = nullptr;
    const HRESULT processResult = element->get_CurrentProcessId(&processId);
    const HRESULT windowResult = element->get_CurrentNativeWindowHandle(&nativeWindow);
    if (FAILED(processResult)) processId = 0;
    if (FAILED(windowResult)) nativeWindow = nullptr;
    if (elementProcessId && processId > 0) *elementProcessId = static_cast<DWORD>(processId);
    if (elementWindow) *elementWindow = reinterpret_cast<HWND>(nativeWindow);
    CONTROLTYPEID type = 0;
    if (FAILED(element->get_CurrentControlType(&type))) return false;
    const bool semanticTextControl = type == UIA_EditControlTypeId ||
        type == UIA_ComboBoxControlTypeId;
    if (!semanticTextControl) return false;
    BOOL keyboardFocusable = FALSE;
    if (FAILED(element->get_CurrentIsKeyboardFocusable(&keyboardFocusable)) || !keyboardFocusable) return false;

    bool writableValuePattern = false;
    Microsoft::WRL::ComPtr<IUnknown> pattern;
    if (SUCCEEDED(element->GetCurrentPattern(UIA_ValuePatternId, pattern.GetAddressOf())) && pattern) {
        Microsoft::WRL::ComPtr<IUIAutomationValuePattern> valuePattern;
        if (SUCCEEDED(pattern.As(&valuePattern)) && valuePattern) {
            BOOL readOnly = TRUE;
            if (SUCCEEDED(valuePattern->get_CurrentIsReadOnly(&readOnly))) {
                if (readOnly) return false;
                writableValuePattern = true;
            }
        }
    }
    pattern.Reset();
    const bool textPatternAvailable =
        !writableValuePattern && SUCCEEDED(element->GetCurrentPattern(UIA_TextPatternId, pattern.GetAddressOf())) && pattern;
    return IsLikelyAutomationTextInput(semanticTextControl, keyboardFocusable != FALSE,
                                       writableValuePattern, textPatternAvailable);
}

} // namespace xiaochuang
