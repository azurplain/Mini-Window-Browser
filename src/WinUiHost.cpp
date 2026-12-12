#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include "WinUiHost.h"
#include <windows.h>
#include <appmodel.h>
#include <commctrl.h>
#include <Unknwn.h>
#include <Microsoft.UI.Dispatching.Interop.h>
#undef GetCurrentTime
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.h>
#include <winrt/Windows.UI.Xaml.Interop.h>
#include <winrt/Microsoft.UI.h>
#include <winrt/Microsoft.UI.Interop.h>
#include <winrt/Microsoft.UI.Dispatching.h>
#include <winrt/Microsoft.UI.Content.h>
#include <winrt/Microsoft.UI.Xaml.h>
#include <winrt/Microsoft.UI.Xaml.Automation.h>
#include <winrt/Microsoft.UI.Xaml.Controls.h>
#include <winrt/Microsoft.UI.Xaml.Controls.Primitives.h>
#include <winrt/Microsoft.UI.Xaml.Hosting.h>
#include <winrt/Microsoft.UI.Xaml.Input.h>
#include <winrt/Microsoft.UI.Xaml.Markup.h>
#include <winrt/Microsoft.UI.Xaml.Media.h>
#include <winrt/Microsoft.UI.Xaml.XamlTypeInfo.h>
#include <algorithm>
#include <unordered_map>
#include <utility>

namespace xiaochuang {
namespace {
namespace x = winrt::Microsoft::UI::Xaml;
namespace c = winrt::Microsoft::UI::Xaml::Controls;
namespace h = winrt::Microsoft::UI::Xaml::Hosting;
namespace m = winrt::Microsoft::UI::Xaml::Markup;
namespace d = winrt::Microsoft::UI::Dispatching;
using winrt::hstring;
using winrt::box_value;
using winrt::Windows::Foundation::IInspectable;

struct IslandApplication : x::ApplicationT<IslandApplication, m::IXamlMetadataProvider> {
    h::WindowsXamlManager manager{h::WindowsXamlManager::InitializeForCurrentThread()};
    winrt::Microsoft::UI::Xaml::XamlTypeInfo::XamlControlsXamlMetaDataProvider provider;
    IslandApplication() {
        Resources().MergedDictionaries().Append(c::XamlControlsResources());
    }
    void OnLaunched(x::LaunchActivatedEventArgs const&) {}
    m::IXamlType GetXamlType(winrt::Windows::UI::Xaml::Interop::TypeName const& type) {
        return provider.GetXamlType(type);
    }
    m::IXamlType GetXamlType(hstring const& type) { return provider.GetXamlType(type); }
    winrt::com_array<m::XmlnsDefinition> GetXmlnsDefinitions() {
        return provider.GetXmlnsDefinitions();
    }
};

struct Island {
    h::DesktopWindowXamlSource source{nullptr};
    x::FrameworkElement root{nullptr};
    HWND window = nullptr;
    void Open(HWND parent, x::FrameworkElement const& element) {
        source = h::DesktopWindowXamlSource();
        source.Initialize(winrt::Microsoft::UI::GetWindowIdFromWindow(parent));
        root = element;
        source.Content(root);
        window = winrt::Microsoft::UI::GetWindowFromWindowId(source.SiteBridge().WindowId());
    }
    bool HasTextFocus(HWND focusedWindow) const {
        // XAML can remember logical focus while focus is actually in WebView2
        // or another window. Require native focus inside this island as well.
        if (!window || !focusedWindow ||
            (focusedWindow != window && !IsChild(window, focusedWindow)) || !root) return false;
        const auto xamlRoot = root.XamlRoot();
        return xamlRoot && bool(x::Input::FocusManager::GetFocusedElement(xamlRoot).try_as<c::TextBox>());
    }
    void Bounds(const RECT& r) {
        if (source) source.SiteBridge().MoveAndResize({
            static_cast<int32_t>(r.left), static_cast<int32_t>(r.top),
            static_cast<int32_t>(std::max(1L, r.right - r.left)),
            static_cast<int32_t>(std::max(1L, r.bottom - r.top))});
    }
    void Show(bool show) {
        if (!source) return;
        if (show) source.SiteBridge().Show(); else source.SiteBridge().Hide();
    }
    void Close() noexcept {
        try { if (source) source.Close(); } catch (...) {}
        source = nullptr;
        root = nullptr;
        window = nullptr;
    }
};

x::ElementTheme ToTheme(ThemeMode mode) {
    if (mode == ThemeMode::Dark) return x::ElementTheme::Dark;
    if (mode == ThemeMode::Light) return x::ElementTheme::Light;
    return x::ElementTheme::Default;
}
void Theme(Island& island, ThemeMode mode) {
    if (island.root) island.root.RequestedTheme(ToTheme(mode));
}

std::wstring TextOf(HWND hwnd) {
    if (!hwnd) return {};
    std::wstring value(static_cast<size_t>(GetWindowTextLengthW(hwnd)) + 1, L'\0');
    int len = GetWindowTextW(hwnd, value.data(), static_cast<int>(value.size()));
    value.resize(static_cast<size_t>(std::max(0, len)));
    return value;
}
void Command(HWND parent, int id, int notification, HWND field) {
    SendMessageW(parent, WM_COMMAND, MAKEWPARAM(id, notification), reinterpret_cast<LPARAM>(field));
}
c::TextBlock Label(const std::wstring& title, double size = 14) {
    c::TextBlock text;
    text.Text(title);
    text.FontSize(size);
    text.TextWrapping(x::TextWrapping::Wrap);
    return text;
}
c::Button Button(const wchar_t* title, std::function<void()> action) {
    c::Button result;
    result.Content(box_value(hstring(title)));
    result.HorizontalAlignment(x::HorizontalAlignment::Stretch);
    result.Click([action = std::move(action)](auto const&, auto const&) { action(); });
    return result;
}
void GridColumn(c::Grid const& grid, double width, x::GridUnitType unit) {
    c::ColumnDefinition column;
    column.Width({width, unit});
    grid.ColumnDefinitions().Append(column);
}
c::Border Surface(bool card) {
    // ThemeResource keeps high contrast and light/dark changes in the framework,
    // rather than painting a bitmap or moving Win32 controls during scrolling.
    try {
        if (card) return m::XamlReader::Load(LR"(<Border xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation" Background="{ThemeResource CardBackgroundFillColorDefaultBrush}" BorderBrush="{ThemeResource CardStrokeColorDefaultBrush}" BorderThickness="1" CornerRadius="8" Padding="16"/>)").as<c::Border>();
        return m::XamlReader::Load(LR"(<Border xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation" Background="{ThemeResource ApplicationPageBackgroundThemeBrush}"/>)").as<c::Border>();
    } catch (...) {
        c::Border border;
        if (card) { border.CornerRadius({8,8,8,8}); border.Padding({16,16,16,16}); }
        return border;
    }
}

std::vector<std::wstring> ListStrings(HWND hwnd, bool combo) {
    const UINT countMsg = combo ? CB_GETCOUNT : LB_GETCOUNT;
    const UINT lenMsg = combo ? CB_GETLBTEXTLEN : LB_GETTEXTLEN;
    const UINT textMsg = combo ? CB_GETLBTEXT : LB_GETTEXT;
    const LRESULT count = SendMessageW(hwnd, countMsg, 0, 0);
    std::vector<std::wstring> out;
    for (LRESULT i=0; i<count; ++i) {
        LRESULT n = SendMessageW(hwnd, lenMsg, static_cast<WPARAM>(i), 0);
        if (n < 0) { out.emplace_back(); continue; }
        std::wstring text(static_cast<size_t>(n) + 1, L'\0');
        LRESULT actual = SendMessageW(hwnd, textMsg, static_cast<WPARAM>(i),
                                     reinterpret_cast<LPARAM>(text.data()));
        text.resize(static_cast<size_t>(std::max<LRESULT>(0, actual)));
        out.push_back(std::move(text));
    }
    return out;
}

struct Binding {
    UiField spec;
    HWND proxy = nullptr;
    x::FrameworkElement element{nullptr};
    x::FrameworkElement row{nullptr};
    std::vector<std::wstring> items;
};
struct Dialog {
    HWND parent = nullptr;
    Island island;
    c::ScrollViewer scroll{nullptr};
    bool sidebar = false;
    std::vector<Binding> fields;
    bool syncing = false;
    bool showOpacity = true;
};
} // namespace

struct WinUiHost::Impl {
    HMODULE bootstrap = nullptr;
    bool bootstrapped = false;
    using ShutdownFn = void (WINAPI*)();
    ShutdownFn bootstrapShutdown = nullptr;
    d::DispatcherQueueController queue{nullptr};
    x::Application app{nullptr};
    ThemeMode mode = ThemeMode::System;
    Island tabsIsland, navigationIsland;
    c::TabView tabView{nullptr};
    c::TextBox address{nullptr};
    c::Button star{nullptr};
    HWND addressProxy = nullptr;
    bool syncingTabs = false;
    bool syncingAddress = false;
    std::function<void()> textFocusChanged;
    std::unordered_map<HWND,std::unique_ptr<Dialog>> dialogs;

    void Sync(Dialog& dialog) {
        if (dialog.syncing) return;
        dialog.syncing = true;
        struct Reset { bool& flag; ~Reset(){ flag=false; } } reset{dialog.syncing};
        for (auto& field : dialog.fields) {
            HWND hwnd = field.proxy;
            if (!hwnd || !IsWindow(hwnd)) continue;
            if (auto control = field.element.try_as<c::Control>()) control.IsEnabled(IsWindowEnabled(hwnd) != FALSE);
            if (field.spec.opacityOnly)
                field.row.Visibility(dialog.showOpacity ? x::Visibility::Visible : x::Visibility::Collapsed);
            switch (field.spec.kind) {
            case UiFieldKind::Text:
            case UiFieldKind::Number: {
                auto edit = field.element.as<c::TextBox>();
                const auto text = TextOf(hwnd);
                if (edit.Text() != hstring(text)) edit.Text(text);
                break;
            }
            case UiFieldKind::Toggle:
                field.element.as<c::ToggleSwitch>().IsOn(
                    SendMessageW(hwnd, BM_GETCHECK, 0, 0) == BST_CHECKED);
                break;
            case UiFieldKind::Slider:
                field.element.as<c::Slider>().Value(static_cast<double>(SendMessageW(hwnd, TBM_GETPOS, 0, 0)));
                break;
            case UiFieldKind::Action:
                if (field.spec.label.empty())
                    field.element.as<c::Button>().Content(box_value(hstring(TextOf(hwnd))));
                break;
            case UiFieldKind::Choice: {
                auto choice = field.element.as<c::ComboBox>();
                auto entries = ListStrings(hwnd, true);
                if (entries != field.items) {
                    choice.Items().Clear();
                    for (auto& title : entries) choice.Items().Append(box_value(hstring(title)));
                    field.items = std::move(entries);
                }
                choice.SelectedIndex(static_cast<int>(SendMessageW(hwnd, CB_GETCURSEL, 0, 0)));
                break;
            }
            case UiFieldKind::List: {
                auto list = field.element.as<c::ListView>();
                auto entries = ListStrings(hwnd, false);
                if (entries != field.items) {
                    list.Items().Clear();
                    for (auto& title : entries) list.Items().Append(box_value(hstring(title)));
                    field.items = std::move(entries);
                }
                list.SelectedIndex(static_cast<int>(SendMessageW(hwnd, LB_GETCURSEL, 0, 0)));
                break;
            }
            default: break;
            }
        }
    }

    x::FrameworkElement MakeField(Dialog& dialog, const UiField& spec) {
        if (spec.kind == UiFieldKind::Note) {
            auto note = Label(spec.label);
            note.Opacity(.75);
            return note;
        }
        HWND proxy = GetDlgItem(dialog.parent, spec.id);
        if (!proxy) return Label(L"设置暂不可用");
        auto* owner = &dialog;
        HWND parent = dialog.parent;
        auto changed = [this,owner, parent, proxy, id=spec.id](int notification) {
            if (owner->syncing || !IsWindow(parent)) return;
            Command(parent, id, notification, proxy);
            Sync(*owner);
        };

        auto card = Surface(true);
        c::StackPanel content;
        content.Spacing(8);
        if (!spec.label.empty() && spec.kind != UiFieldKind::Action) {
            content.Children().Append(Label(spec.label));
            if (!spec.description.empty()) {
                auto description = Label(spec.description, 12);
                description.Opacity(.72);
                content.Children().Append(description);
            }
        }
        x::FrameworkElement element{nullptr};
        switch(spec.kind) {
        case UiFieldKind::Text:
        case UiFieldKind::Number: {
            c::TextBox edit;
            edit.Text(TextOf(proxy));
            if (spec.kind == UiFieldKind::Number) {
                edit.MaxLength(6);
                edit.MaxWidth(160);
                edit.HorizontalAlignment(x::HorizontalAlignment::Left);
                edit.InputScope([] {
                    x::Input::InputScope scope;
                    x::Input::InputScopeName name;
                    name.NameValue(x::Input::InputScopeNameValue::Number);
                    scope.Names().Append(name);
                    return scope;
                }());
            }
            edit.TextChanged([owner,proxy](auto const& sender, auto const&) {
                if (!owner->syncing && IsWindow(proxy)) {
                    auto value = sender.template as<c::TextBox>().Text();
                    SetWindowTextW(proxy, value.c_str());
                }
            });
            edit.GotFocus([notify = textFocusChanged](auto const&, auto const&) { if (notify) notify(); });
            edit.LostFocus([changed, notify = textFocusChanged](auto const&, auto const&) {
                changed(EN_KILLFOCUS);
                if (notify) notify();
            });
            edit.KeyDown([changed](auto const&, x::Input::KeyRoutedEventArgs const& args) {
                if (args.Key() == winrt::Windows::System::VirtualKey::Enter) {
                    changed(EN_KILLFOCUS); args.Handled(true);
                }
            });
            element = edit;
            break;
        }
        case UiFieldKind::Toggle: {
            c::ToggleSwitch toggle;
            toggle.OnContent(box_value(L"开启"));
            toggle.OffContent(box_value(L"关闭"));
            toggle.IsOn(SendMessageW(proxy, BM_GETCHECK, 0, 0) == BST_CHECKED);
            toggle.Toggled([owner,proxy,changed](auto const& sender, auto const&) {
                if (owner->syncing) return;
                SendMessageW(proxy, BM_SETCHECK,
                    sender.template as<c::ToggleSwitch>().IsOn() ? BST_CHECKED : BST_UNCHECKED, 0);
                changed(BN_CLICKED);
            });
            element = toggle;
            break;
        }
        case UiFieldKind::Choice: {
            c::ComboBox choice;
            choice.HorizontalAlignment(x::HorizontalAlignment::Stretch);
            for (const auto& value : ListStrings(proxy,true)) choice.Items().Append(box_value(hstring(value)));
            choice.SelectedIndex(static_cast<int>(SendMessageW(proxy, CB_GETCURSEL, 0, 0)));
            choice.SelectionChanged([owner,proxy,changed](auto const& sender, auto const&) {
                if (owner->syncing) return;
                const int i = sender.template as<c::ComboBox>().SelectedIndex();
                if (i < 0) return;
                SendMessageW(proxy, CB_SETCURSEL, static_cast<WPARAM>(i), 0);
                changed(CBN_SELCHANGE);
            });
            element = choice;
            break;
        }
        case UiFieldKind::Slider: {
            c::Slider slider;
            slider.Minimum(0);
            slider.Maximum(100);
            slider.StepFrequency(1);
            slider.Value(static_cast<double>(SendMessageW(proxy,TBM_GETPOS,0,0)));
            slider.ValueChanged([owner,proxy,parent](auto const& sender, auto const&) {
                if (owner->syncing) return;
                const int value = static_cast<int>(sender.template as<c::Slider>().Value());
                SendMessageW(proxy,TBM_SETPOS,TRUE,value);
                SendMessageW(parent, WM_HSCROLL, MAKEWPARAM(TB_THUMBTRACK,value), reinterpret_cast<LPARAM>(proxy));
            });
            element = slider;
            break;
        }
        case UiFieldKind::List: {
            c::ListView list;
            list.MaxHeight(220);
            list.MinHeight(80);
            for (const auto& value : ListStrings(proxy,false)) list.Items().Append(box_value(hstring(value)));
            list.SelectedIndex(static_cast<int>(SendMessageW(proxy, LB_GETCURSEL,0,0)));
            list.SelectionChanged([owner,proxy,changed](auto const& sender, auto const&) {
                if (owner->syncing) return;
                SendMessageW(proxy, LB_SETCURSEL, static_cast<WPARAM>(sender.template as<c::ListView>().SelectedIndex()),0);
                changed(LBN_SELCHANGE);
            });
            element = list;
            break;
        }
        case UiFieldKind::Action: {
            const auto title = spec.label.empty() ? TextOf(proxy) : spec.label;
            auto button = Button(title.c_str(), [changed] { changed(BN_CLICKED); });
            element = button;
            break;
        }
        default: break;
        }
        if (!element) return Label(spec.label);
        if (auto control = element.try_as<c::Control>())
            control.IsEnabled(IsWindowEnabled(proxy) != FALSE);
        x::Automation::AutomationProperties::SetAutomationId(element,
            hstring(L"Settings." + std::to_wstring(spec.id)));
        if (!spec.label.empty())
            x::Automation::AutomationProperties::SetName(element, hstring(spec.label));
        content.Children().Append(element);
        card.Child(content);
        Binding binding{spec, proxy, element, card, {}};
        if (spec.kind == UiFieldKind::Choice || spec.kind == UiFieldKind::List)
            binding.items = ListStrings(proxy,spec.kind == UiFieldKind::Choice);
        dialog.fields.push_back(std::move(binding));
        return card;
    }
};

WinUiHost::WinUiHost() : impl_(std::make_unique<Impl>()) {}
WinUiHost::~WinUiHost() { Shutdown(); }
HRESULT WinUiHost::Initialize() noexcept {
    try {
        // This DLL is the official bootstrapper shipped next to the EXE,
        // not the runtime itself. No installer is invoked automatically.
        impl_->bootstrap = LoadLibraryExW(L"Microsoft.WindowsAppRuntime.Bootstrap.dll", nullptr,
            LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!impl_->bootstrap) return HRESULT_FROM_WIN32(GetLastError());
        using InitializeFn = HRESULT (WINAPI*)(UINT32, PCWSTR, PACKAGE_VERSION);
        auto initialize = reinterpret_cast<InitializeFn>(GetProcAddress(impl_->bootstrap, "MddBootstrapInitialize"));
        impl_->bootstrapShutdown = reinterpret_cast<Impl::ShutdownFn>(
            GetProcAddress(impl_->bootstrap, "MddBootstrapShutdown"));
        if (!initialize || !impl_->bootstrapShutdown) return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
        PACKAGE_VERSION minimum{};
        const HRESULT hr = initialize(0x00010007, nullptr, minimum);
        if (FAILED(hr)) return hr;
        impl_->bootstrapped = true;
        impl_->queue = d::DispatcherQueueController::CreateOnCurrentThread();
        impl_->app = winrt::make<IslandApplication>();
        return S_OK;
    } catch (winrt::hresult_error const& e) { return e.code(); }
      catch (...) { return E_FAIL; }
}
void WinUiHost::Shutdown() noexcept {
    if (!impl_) return;
    for (auto& pair : impl_->dialogs) pair.second->island.Close();
    impl_->dialogs.clear();
    CloseToolbar();
    impl_->app = nullptr;
    try { if (impl_->queue) impl_->queue.ShutdownQueue(); } catch (...) {}
    impl_->queue = nullptr;
    if (impl_->bootstrapped && impl_->bootstrapShutdown) impl_->bootstrapShutdown();
    impl_->bootstrapped = false;
    if (impl_->bootstrap) FreeLibrary(impl_->bootstrap);
    impl_->bootstrap = nullptr;
}
bool WinUiHost::PreTranslate(MSG& msg) const {
    return impl_->bootstrapped && ::ContentPreTranslateMessage(&msg);
}
void WinUiHost::SetTheme(ThemeMode mode) {
    impl_->mode = mode;
    Theme(impl_->tabsIsland,mode); Theme(impl_->navigationIsland,mode);
    for (auto& pair : impl_->dialogs) Theme(pair.second->island,mode);
}
bool WinUiHost::AttachToolbar(HWND parent, HWND addressProxy,
    std::function<void(int,int)> tabAction, std::function<void(int)> command,
    std::function<void()> focusChanged) {
    try {
        impl_->addressProxy = addressProxy;
        impl_->textFocusChanged = focusChanged;
        auto* model = impl_.get();
        c::TabView tabs;
        tabs.TabWidthMode(c::TabViewWidthMode::Equal);
        tabs.IsAddTabButtonVisible(true);
        tabs.CanDragTabs(false);
        tabs.CanReorderTabs(false);
        tabs.AddTabButtonClick([command](auto const&,auto const&) { command(1003); });
        tabs.SelectionChanged([model,tabAction](auto const&,auto const&) {
            if (!model->syncingTabs && model->tabView.SelectedIndex() >= 0)
                tabAction(0,model->tabView.SelectedIndex());
        });
        tabs.TabCloseRequested([model,tabAction](auto const&,c::TabViewTabCloseRequestedEventArgs const& e) {
            uint32_t index = 0;
            if (model->tabView.TabItems().IndexOf(e.Tab(), index)) tabAction(1,static_cast<int>(index));
        });
        // The context flyout preserves the recovery action without recreating
        // the browser or changing any WebView2 event handlers.
        c::MenuFlyout menu;
        for (const auto& pair : std::vector<std::pair<int,const wchar_t*>>{
            {1,L"关闭当前标签页"},{2,L"关闭其他标签页"},{3,L"关闭全部标签页"},{4,L"网页白屏 / 重建网页视图"}}) {
            c::MenuFlyoutItem item;
            item.Text(pair.second);
            item.Click([model,tabAction,action=pair.first](auto const&,auto const&) {
                tabAction(action,model->tabView.SelectedIndex());
            });
            menu.Items().Append(item);
        }
        tabs.ContextFlyout(menu);
        impl_->tabView = tabs;
        impl_->tabsIsland.Open(parent,tabs);

        auto background = Surface(false);
        c::Grid row;
        row.ColumnSpacing(4);
        row.Padding({4,2,4,2});
        GridColumn(row,1,x::GridUnitType::Star);
        GridColumn(row,1,x::GridUnitType::Auto);
        GridColumn(row,1,x::GridUnitType::Auto);
        GridColumn(row,1,x::GridUnitType::Auto);
        c::TextBox address;
        address.PlaceholderText(L"搜索或输入网址");
        x::Automation::AutomationProperties::SetAutomationId(address, L"Browser.Address");
        x::Automation::AutomationProperties::SetName(address, L"地址栏");
        address.Text(TextOf(addressProxy));
        address.MinWidth(32);
        address.TextChanged([model](auto const& sender,auto const&) {
            if (!model->syncingAddress && IsWindow(model->addressProxy))
                SetWindowTextW(model->addressProxy,sender.template as<c::TextBox>().Text().c_str());
        });
        const auto submitAddress = [model, command](c::TextBox const& visibleAddress) {
            // Enter or a Go click can arrive before the TextChanged bridge
            // has copied the final keystrokes to the hidden native adapter.
            if (!visibleAddress || !IsWindow(model->addressProxy)) return;
            SetWindowTextW(model->addressProxy, visibleAddress.Text().c_str());
            command(1002);
        };
        address.KeyDown([submitAddress](auto const& sender, x::Input::KeyRoutedEventArgs const& args) {
            if (args.Key() == winrt::Windows::System::VirtualKey::Enter) {
                submitAddress(sender.template as<c::TextBox>());
                args.Handled(true);
            }
        });
        address.GotFocus([focusChanged](auto const&,auto const&) { focusChanged(); });
        address.LostFocus([focusChanged](auto const&,auto const&) { focusChanged(); });
        row.Children().Append(address);
        auto go = Button(L"前往",[model, submitAddress]{ submitAddress(model->address); });
        x::Automation::AutomationProperties::SetAutomationId(go, L"Browser.Go");
        c::Grid::SetColumn(go,1);
        row.Children().Append(go);
        auto star = Button(L"☆",[command]{command(1007);});
        c::ToolTipService::SetToolTip(star,box_value(L"收藏当前网页"));
        c::Grid::SetColumn(star,2);
        row.Children().Append(star);
        c::Button more;
        more.Content(box_value(L"⋯"));
        c::ToolTipService::SetToolTip(more,box_value(L"书签、预设与设置"));
        c::MenuFlyout flyout;
        for (const auto& pair : std::vector<std::pair<int,const wchar_t*>>{
            {1008,L"书签"},{1009,L"场景预设"},{1010,L"设置"}}) {
            c::MenuFlyoutItem item;
            item.Text(pair.second);
            item.Click([command,id=pair.first](auto const&,auto const&) {command(id);});
            flyout.Items().Append(item);
        }
        more.Flyout(flyout);
        c::Grid::SetColumn(more,3);
        row.Children().Append(more);
        background.Child(row);
        impl_->address = address;
        impl_->star = star;
        impl_->navigationIsland.Open(parent,background);
        SetTheme(impl_->mode);
        return true;
    } catch (...) {
        CloseToolbar();
        return false;
    }
}
void WinUiHost::CloseToolbar() noexcept {
    impl_->syncingTabs = true;
    impl_->syncingAddress = true;
    impl_->tabsIsland.Close();
    impl_->navigationIsland.Close();
    impl_->tabView = nullptr;
    impl_->address = nullptr;
    impl_->star = nullptr;
    impl_->addressProxy = nullptr;
    impl_->textFocusChanged = {};
    impl_->syncingTabs = false;
    impl_->syncingAddress = false;
}
bool WinUiHost::HasTextFocus(HWND focusedWindow) const {
    if (impl_->navigationIsland.HasTextFocus(focusedWindow)) return true;
    for (const auto& pair : impl_->dialogs)
        if (pair.second->island.HasTextFocus(focusedWindow)) return true;
    return false;
}
bool WinUiHost::HasToolbar() const noexcept { return bool(impl_->tabView) && bool(impl_->address); }
void WinUiHost::LayoutToolbar(const RECT& tabs,const RECT& navigation) {
    impl_->tabsIsland.Bounds(tabs); impl_->navigationIsland.Bounds(navigation);
}
void WinUiHost::ShowToolbar(bool visible) {
    impl_->tabsIsland.Show(visible); impl_->navigationIsland.Show(visible);
}
void WinUiHost::SyncTabs(const std::vector<TabData>& tabs, int selected) {
    if (!impl_->tabView) return;
    impl_->syncingTabs=true;
    struct Reset { bool& flag; ~Reset(){flag=false;} } reset{impl_->syncingTabs};
    auto items=impl_->tabView.TabItems();
    if (items.Size()!=tabs.size()) {
        items.Clear();
        for (const auto& entry:tabs) {
            c::TabViewItem item;
            item.Header(box_value(hstring(entry.title.empty()?L"正在加载…":entry.title)));
            items.Append(item);
        }
    } else {
        for (uint32_t i=0;i<items.Size();++i) {
            auto item=items.GetAt(i).as<c::TabViewItem>();
            const hstring title(tabs[i].title.empty()?L"正在加载…":tabs[i].title);
            if (winrt::unbox_value_or<hstring>(item.Header(),L"")!=title)
                item.Header(box_value(title));
        }
    }
    if (selected>=0 && selected<static_cast<int>(tabs.size())) impl_->tabView.SelectedIndex(selected);
}
void WinUiHost::SyncAddress(const std::wstring& address) {
    if (!impl_->address || impl_->address.Text()==hstring(address)) return;
    impl_->syncingAddress=true;
    impl_->address.Text(address);
    impl_->syncingAddress=false;
}
void WinUiHost::SyncStar(bool starred) {
    if (impl_->star) impl_->star.Content(box_value(starred?L"★":L"☆"));
}
bool WinUiHost::AttachDialog(HWND parent,const std::vector<UiGroup>& groups,bool sidebar) {
    if (impl_->dialogs.contains(parent)) return true;
    auto dialog=std::make_unique<Dialog>();
    dialog->parent=parent;
    dialog->sidebar=sidebar;
    dialog->syncing=true;
    try {
        auto background=Surface(false);
        c::Grid layout;
        if (sidebar) GridColumn(layout,180,x::GridUnitType::Pixel);
        GridColumn(layout,1,x::GridUnitType::Star);
        c::ScrollViewer scroll;
#ifdef XIAOCHUANG_SMOKE_TEST
        x::Automation::AutomationProperties::SetAutomationId(scroll, L"Settings.ScrollSurface");
#endif
        scroll.VerticalScrollMode(c::ScrollMode::Enabled);
        scroll.VerticalScrollBarVisibility(c::ScrollBarVisibility::Auto);
        dialog->scroll = scroll;
        scroll.HorizontalScrollMode(c::ScrollMode::Disabled);
        scroll.HorizontalScrollBarVisibility(c::ScrollBarVisibility::Disabled);
        std::vector<x::FrameworkElement> pages;
        for (const auto& group:groups) {
            c::StackPanel page;
            page.Padding({24,24,24,32});
            page.Spacing(10);
            page.Children().Append(Label(group.title,28));
            for (const auto& spec:group.fields)
                page.Children().Append(impl_->MakeField(*dialog,spec));
            pages.push_back(page);
        }
        if (pages.empty()) return false;
        scroll.Content(pages.front());
        if (sidebar) {
            c::StackPanel left;
            left.Spacing(12);
            left.Padding({12,24,12,16});
            left.Children().Append(Label(L"小窗设置",20));
            auto subtitle=Label(L"修改即时保存",12);
            subtitle.Opacity(.7);
            left.Children().Append(subtitle);
            c::ListView navigation;
            for (const auto& group:groups) navigation.Items().Append(box_value(hstring(group.title)));
            navigation.SelectedIndex(0);
            navigation.SelectionChanged([pages,scroll](auto const& sender,auto const&) {
                const int index=sender.template as<c::ListView>().SelectedIndex();
                if(index>=0 && index<static_cast<int>(pages.size())) {
                    scroll.Content(pages[static_cast<size_t>(index)]);
                    scroll.ChangeView(nullptr,0.0,nullptr,true);
                }
            });
            left.Children().Append(navigation);
            layout.Children().Append(left);
            c::Grid::SetColumn(scroll,1);
        }
        layout.Children().Append(scroll);
        background.Child(layout);
        // Hide only the old direct-child adapters before creating the island.
        for(HWND child=GetWindow(parent,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT))
            ShowWindow(child,SW_HIDE);
        dialog->island.Open(parent,background);
        Theme(dialog->island,impl_->mode);
        dialog->syncing=false;
        impl_->dialogs.emplace(parent,std::move(dialog));
        ResizeDialog(parent);
        impl_->dialogs.at(parent)->island.Show(true);
        SyncDialog(parent);
        return true;
    } catch (...) {
        if (dialog) dialog->island.Close(); else CloseDialog(parent);
        return false;
    }
}
void WinUiHost::ResizeDialog(HWND parent) {
    auto found=impl_->dialogs.find(parent);
    if(found==impl_->dialogs.end()) return;
    RECT rect{}; GetClientRect(parent,&rect);
    found->second->island.Bounds(rect);
}
bool WinUiHost::ScrollDialogWheel(HWND parent, int delta, POINT screenPoint) {
    const auto found = impl_->dialogs.find(parent);
    if (found == impl_->dialogs.end() || !IsWindowVisible(parent) || delta == 0) return false;
    const auto& dialog = *found->second;
    if (!dialog.scroll || dialog.scroll.ScrollableHeight() <= 0) return false;
    RECT content{};
    GetClientRect(parent, &content);
    if (dialog.sidebar) content.left += MulDiv(180, GetDpiForWindow(parent), 96);
    if (!ScreenToClient(parent, &screenPoint) || !PtInRect(&content, screenPoint)) return false;
    for (const auto& binding : dialog.fields) {
        if (const auto choice = binding.element.try_as<c::ComboBox>(); choice && choice.IsDropDownOpen())
            return false; // Leave the open dropdown in control of its wheel input.
    }

    UINT lines = 3;
    SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
    if (lines == 0) return true;
    const double step = lines == WHEEL_PAGESCROLL ? dialog.scroll.ViewportHeight() : lines * 16.0;
    const double target = std::clamp(dialog.scroll.VerticalOffset() -
        static_cast<double>(delta) * step / WHEEL_DELTA, 0.0, dialog.scroll.ScrollableHeight());
    // Win32 delivers some wheel messages to the host HWND rather than the
    // island. Scroll the XAML viewport, never the invisible native adapters.
    dialog.scroll.ChangeView(nullptr, target, nullptr, true);
    return true;
}
void WinUiHost::SyncDialog(HWND parent,bool showOpacity) {
    auto found=impl_->dialogs.find(parent);
    if(found==impl_->dialogs.end()) return;
    found->second->showOpacity=showOpacity;
    impl_->Sync(*found->second);
}
void WinUiHost::CloseDialog(HWND parent) noexcept {
    auto found=impl_->dialogs.find(parent);
    if(found==impl_->dialogs.end()) return;
    found->second->syncing=true;
    found->second->island.Close();
    impl_->dialogs.erase(found);
}

} // namespace xiaochuang
