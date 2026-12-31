#include "Diagnostics.h"

#include <windows.h>

#include <cstring>
#include <sstream>
#include <vector>

namespace xiaochuang {
namespace {

std::wstring HagsState() {
    DWORD value = 0;
    DWORD size = sizeof(value);
    const LONG result = RegGetValueW(HKEY_LOCAL_MACHINE,
        L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers", L"HwSchMode",
        RRF_RT_REG_DWORD, nullptr, &value, &size);
    if (result != ERROR_SUCCESS) return L"系统默认/未显式设置";
    if (value == 2) return L"已开启";
    if (value == 1) return L"已关闭";
    return L"系统默认（值=" + std::to_wstring(value) + L"）";
}

const wchar_t* WindowModeText(WindowMode mode) {
    switch (mode) {
    case WindowMode::Normal: return L"Normal";
    case WindowMode::Maximized: return L"Maximized";
    case WindowMode::ImmersionHole: return L"ImmersionHole";
    case WindowMode::ImmersionAutoHide: return L"ImmersionAutoHide";
    case WindowMode::Hidden: return L"Hidden";
    }
    return L"Unknown";
}

} // namespace

std::wstring RuntimeVersionNumber(std::wstring_view raw) {
    const auto number = raw.substr(0, raw.find(L' '));
    if (number.empty() || number.size() > 48) return {};
    bool digit = false;
    int dots = 0;
    for (const auto c : number) {
        if (c >= L'0' && c <= L'9') digit = true;
        else if (c == L'.' && digit) { ++dots; digit = false; }
        else return {};
    }
    if (!digit || dots != 3) return {};
    return std::wstring(number);
}

std::string HostLogFields(bool configured, bool ready, std::wstring_view runtime,
                          RenderMode active, RenderMode requested) {
    const auto version = RuntimeVersionNumber(runtime);
    const auto mode = [](RenderMode m) {
        return m == RenderMode::SoftwareCompatibility ? "software" : "auto_gpu";
    };
    std::string fields = std::string("version=1.5.2-test.2 request=") + kHostRequest;
    fields += configured ? " configured=1" : " configured=0";
    fields += " actual=unknown";
    fields += ready ? " ready=1" : " ready=0";
    fields += " runtime=";
    if (version.empty()) fields += "unknown";
    else for (const auto ch : version) fields.push_back(static_cast<char>(ch));
    fields += std::string(" render=") + mode(active) + " selected_render=" + mode(requested);
    return fields;
}

VideoReport ParseVideoReport(std::wstring_view result) {
    if (result == L"null")
        return {VideoReport::Status::NoVideo, L"主页面未检测到视频，嵌入式播放器可能无法统计", "result=no_video"};
    if (result.empty() || result.size() > 96 || result.front() != L'[') return {};
    result.remove_prefix(1);
    std::array<long long, 5> values{};
    for (size_t i = 0; i < values.size(); ++i) {
        if (i >= 3 && result.starts_with(L"-1")) {
            values[i] = -1;
            result.remove_prefix(2);
        } else {
            const auto digits = result.find_first_not_of(L"0123456789");
            if (!digits || digits > 16) return {};
            for (const wchar_t c : result.substr(0, digits)) values[i] = values[i] * 10 + c - L'0';
            result.remove_prefix(digits);
        }
        if (result.empty() || result.front() != (i + 1 == values.size() ? L']' : L',')) return {};
        result.remove_prefix(1);
    }
    const auto [width, height, paused, total, dropped] = values;
    if (!result.empty() || width > 65535 || height > 65535 || paused > 1 ||
        (total >= 0 && dropped > total)) return {};
    std::wstring text = width && height ? std::to_wstring(width) + L" × " + std::to_wstring(height) : L"尺寸未知";
    text += paused ? L"　已暂停" : L"　播放中";
    if (total >= 0) text += L"　累计 " + std::to_wstring(total) + L" 帧";
    if (dropped >= 0) text += L"　丢帧 " + std::to_wstring(dropped);
    if (total < 0 && dropped < 0) text += L"　播放器未提供帧数";
    std::string fields = "result=ok width=" + std::to_string(width) + " height=" + std::to_string(height) +
        " paused=" + std::to_string(paused);
    if (total >= 0) fields += " total=" + std::to_string(total);
    if (dropped >= 0) fields += " dropped=" + std::to_string(dropped);
    return {VideoReport::Status::Sample, std::move(text), std::move(fields)};
}

std::wstring BuildSystemDiagnostics(const AppState& state,
                                    const std::wstring& webViewVersion,
                                    WindowMode windowMode) {
    OSVERSIONINFOEXW version{sizeof(version)};
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
    if (HMODULE ntdll = GetModuleHandleW(L"ntdll.dll")) {
        if (const auto rtlGetVersion = reinterpret_cast<RtlGetVersionFn>(
                GetProcAddress(ntdll, "RtlGetVersion"))) {
            rtlGetVersion(reinterpret_cast<OSVERSIONINFOW*>(&version));
        }
    }
    const auto runtime = RuntimeVersionNumber(webViewVersion);
    std::wostringstream output;
    output << L"Mini Window Browser 1.5.2-test.2\r\n"
           << L"Windows: " << version.dwMajorVersion << L'.' << version.dwMinorVersion
           << L" build " << version.dwBuildNumber << L"\r\n"
           << L"HAGS: " << HagsState() << L"\r\n"
           << L"WebView2 Runtime: " << (runtime.empty() ? L"尚未初始化" : runtime) << L"\r\n"
           << L"Configured RenderMode: " << (state.settings.renderMode == RenderMode::SoftwareCompatibility
                ? L"Software compatibility (--disable-gpu)" : L"Automatic GPU") << L"\r\n"
           << L"WindowMode: " << WindowModeText(windowMode) << L"\r\n"
           << L"Hole mode: fully transparent cursor hole (fixed)\r\n"
           << L"Hole refresh interval: " << state.settings.holeRefreshMs << L"ms\r\n"
           << L"Blank page check delay: " << state.settings.blankPageCheckSeconds << L"s\r\n"
           << L"Hover opacity limit: " << state.settings.hoverOpacityPercent << L"%\r\n"
           << L"Auto-hide opacity: " << state.settings.autoHideOpacityPercent << L"%\r\n"
           << L"Hold rate: " << state.settings.holdPlaybackRate << L"x\r\n"
           << L"Fixed web zoom: " << (state.settings.fixedWebZoomEnabled ? L"enabled, " : L"disabled, ")
           << state.settings.fixedWebZoomPercent << L"%\r\n"
           << L"Background media hotkeys: "
           << (state.settings.backgroundMediaHotkeys ? L"enabled" : L"disabled") << L"\r\n"
           << L"Mouse hotkeys: on-demand dedicated Raw Input thread (no WH_MOUSE_LL)\r\n";
    return output.str();
}

std::wstring DecodeExecuteScriptString(const std::wstring& value) {
    if (value.size() < 2 || value.front() != L'"' || value.back() != L'"') return value;
    std::wstring decoded;
    decoded.reserve(value.size());
    for (size_t index = 1; index + 1 < value.size(); ++index) {
        wchar_t current = value[index];
        if (current != L'\\' || index + 1 >= value.size() - 1) {
            decoded.push_back(current);
            continue;
        }
        const wchar_t escaped = value[++index];
        switch (escaped) {
        case L'n': decoded.push_back(L'\n'); break;
        case L'r': decoded.push_back(L'\r'); break;
        case L't': decoded.push_back(L'\t'); break;
        case L'\\': decoded.push_back(L'\\'); break;
        case L'"': decoded.push_back(L'"'); break;
        case L'u': {
            // The final quote is not part of the four hexadecimal digits. Keep
            // malformed escapes readable instead of silently turning a partial
            // value into an unrelated character.
            const bool hasFourDigits = index + 4 < value.size() - 1;
            bool valid = hasFourDigits;
            unsigned int codeUnit = 0;
            for (size_t offset = 1; valid && offset <= 4; ++offset) {
                const wchar_t digit = value[index + offset];
                unsigned int nibble = 0;
                if (digit >= L'0' && digit <= L'9') nibble = digit - L'0';
                else if (digit >= L'a' && digit <= L'f') nibble = digit - L'a' + 10U;
                else if (digit >= L'A' && digit <= L'F') nibble = digit - L'A' + 10U;
                else valid = false;
                codeUnit = (codeUnit << 4U) | nibble;
            }
            if (valid) {
                // wchar_t is UTF-16 on Windows. Adjacent high/low surrogate
                // escapes therefore remain a valid pair when appended in order.
                decoded.push_back(static_cast<wchar_t>(codeUnit));
                index += 4;
            } else {
                decoded.push_back(L'\\');
                decoded.push_back(L'u');
            }
            break;
        }
        default: decoded.push_back(escaped); break;
        }
    }
    return decoded;
}

bool CopyTextToClipboard(HWND owner, const std::wstring& text) {
    const SIZE_T bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!memory) return false;
    void* destination = GlobalLock(memory);
    if (!destination) {
        GlobalFree(memory);
        return false;
    }
    memcpy(destination, text.c_str(), bytes);
    GlobalUnlock(memory);
    if (!OpenClipboard(owner)) {
        GlobalFree(memory);
        return false;
    }
    if (!EmptyClipboard() || !SetClipboardData(CF_UNICODETEXT, memory)) {
        GlobalFree(memory);
        CloseClipboard();
        return false;
    }
    CloseClipboard();
    return true;
}

} // namespace xiaochuang
