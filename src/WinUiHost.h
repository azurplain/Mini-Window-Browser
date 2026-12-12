#pragma once
#include "AppModel.h"
#include <windows.h>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace xiaochuang {

// The original HWND controls are hidden state adapters during the migration.
// All visible controls and scrolling are owned by WinUI 3.
enum class UiFieldKind { Text, Number, Toggle, Choice, Slider, List, Action, Note };
struct UiField {
    int id;
    UiFieldKind kind;
    std::wstring label;
    std::wstring description{};
    bool opacityOnly = false;
};
struct UiGroup {
    std::wstring title;
    std::vector<UiField> fields;
};

class WinUiHost {
public:
    WinUiHost();
    ~WinUiHost();
    WinUiHost(const WinUiHost&) = delete;
    WinUiHost& operator=(const WinUiHost&) = delete;
    HRESULT Initialize() noexcept;
    void Shutdown() noexcept;
    bool PreTranslate(MSG& message) const;
    void SetTheme(ThemeMode mode);
    bool AttachToolbar(HWND parent, HWND addressProxy,
        std::function<void(int,int)> tabAction, std::function<void(int)> command,
        std::function<void()> focusChanged);
    bool HasToolbar() const noexcept;
    bool HasTextFocus(HWND focusedWindow) const;
    void CloseToolbar() noexcept;
    void LayoutToolbar(const RECT& tabs, const RECT& navigation);
    void ShowToolbar(bool visible);
    void SyncTabs(const std::vector<TabData>& tabs, int selected);
    void SyncAddress(const std::wstring& address);
    void SyncStar(bool starred);
    bool AttachDialog(HWND parent, const std::vector<UiGroup>& groups, bool sidebar);
    void ResizeDialog(HWND parent);
    bool ScrollDialogWheel(HWND parent, int delta, POINT screenPoint);
    void SyncDialog(HWND parent, bool showOpacity = true);
    void CloseDialog(HWND parent) noexcept;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace xiaochuang
