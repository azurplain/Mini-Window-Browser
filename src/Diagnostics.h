#pragma once

#include "AppModel.h"

#include <string>
#include <string_view>

namespace xiaochuang {

#if defined(XC_VISUAL)
inline constexpr wchar_t kHostLabel[] = L"03 原生视觉实验";
inline constexpr char kHostRequest[] = "directcomposition";
#elif defined(XC_WINDOW_TO_VISUAL)
inline constexpr wchar_t kHostLabel[] = L"02 混合视觉";
inline constexpr char kHostRequest[] = "window_to_visual";
#else
inline constexpr wchar_t kHostLabel[] = L"01 原生窗口";
inline constexpr char kHostRequest[] = "windowed_default";
#endif

// The web page controls ExecuteScript output. Only this strict parser can
// convert it to a fixed status code and numeric fields for the log.
struct VideoReport {
    enum class Status { Invalid, NoVideo, Sample };
    Status status = Status::Invalid;
    std::wstring text = L"无法读取视频统计";
    std::string fields = "result=invalid";
};
VideoReport ParseVideoReport(std::wstring_view result);
std::wstring RuntimeVersionNumber(std::wstring_view raw);
std::string HostLogFields(bool configured, bool ready, std::wstring_view runtime,
                          RenderMode active, RenderMode requested);
std::wstring BuildSystemDiagnostics(const AppState& state,
                                    const std::wstring& webViewVersion,
                                    WindowMode windowMode);
std::wstring DecodeExecuteScriptString(const std::wstring& value);
bool CopyTextToClipboard(HWND owner, const std::wstring& text);

} // namespace xiaochuang
