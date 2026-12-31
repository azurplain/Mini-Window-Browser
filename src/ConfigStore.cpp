#include "ConfigStore.h"
#include "IniFile.h"
#include "CoreLogic.h"

#include <shlwapi.h>

#include <chrono>
#include <climits>
#include <cwchar>
#include <cwctype>
#include <sstream>

#pragma comment(lib, "shlwapi.lib")

namespace xiaochuang {
namespace {

constexpr wchar_t kSettings[] = L"Settings";
constexpr wchar_t kSession[] = L"Session";
constexpr wchar_t kHotkeys[] = L"Hotkeys";
constexpr wchar_t kBookmarks[] = L"Bookmarks";
constexpr wchar_t kPresets[] = L"Presets";

std::wstring ReadString(const IniFile& file, const wchar_t* section,
                        const std::wstring& key, const std::wstring& fallback = L"") {
    return file.Get(section, key, fallback);
}

int ReadInt(const IniFile& file, const wchar_t* section, const std::wstring& key, int fallback) {
    return ParseSettingNumber(file.Get(section, key), fallback);
}

void WriteString(IniFile& file, const wchar_t* section, const std::wstring& key, const std::wstring& value) {
    file.Put(section, key, value);
}

void WriteInt(IniFile& file, const wchar_t* section, const std::wstring& key, int value) {
    file.Put(section, key, std::to_wstring(value));
}

void ReadHotkey(const IniFile& file, const wchar_t* section,
                const std::wstring& key, HotkeyBinding& binding) {
    const std::wstring encoded = ReadString(file, section, key);
    if (encoded.empty()) {
        return;
    }
    unsigned int modifiers = 0;
    unsigned int virtualKey = 0;
    unsigned int enabled = 1;
    const int fields = swscanf_s(encoded.c_str(), L"%u,%u,%u", &modifiers, &virtualKey, &enabled);
    if (fields >= 2) {
        constexpr UINT kAllowedModifiers = MOD_ALT | MOD_CONTROL | MOD_SHIFT | MOD_WIN;
        const bool validModifiers = (modifiers & ~kAllowedModifiers) == 0;
        const bool validVirtualKey = virtualKey > 0 && virtualKey < 256 &&
            virtualKey != VK_CONTROL && virtualKey != VK_SHIFT && virtualKey != VK_MENU &&
            virtualKey != VK_LWIN && virtualKey != VK_RWIN;
        if (validModifiers && validVirtualKey) {
            binding.modifiers = modifiers;
            binding.virtualKey = virtualKey;
            binding.enabled = fields < 3 || enabled != 0;
        }
    }
}

void WriteHotkey(IniFile& file, const wchar_t* section,
                 const std::wstring& key, const HotkeyBinding& binding) {
    WriteString(file, section, key,
                std::to_wstring(binding.modifiers) + L"," +
                std::to_wstring(binding.virtualKey) + L"," +
                std::to_wstring(binding.enabled ? 1 : 0));
}

const std::array<const wchar_t*, kHotkeyCount> kHotkeyKeys = {
    L"Immersion", L"PlayPause", L"Back", L"Forward", L"PrevEp", L"NextEp", L"HideWin"
};

enum class UrlPart { Search, FilePath, Navigation };

bool EscapeForNavigation(wchar_t ch) {
    return ch <= 0x20 || ch >= 0x7f || ch == L'"' || ch == L'<' || ch == L'>' || ch == L'`';
}

std::wstring EncodeAddress(std::wstring_view value, UrlPart part) {
    // Convert the complete UTF-16 sequence so supplementary characters are
    // encoded once rather than replaced by two invalid surrogate halves.
    const int length = WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()),
                                           nullptr, 0, nullptr, nullptr);
    std::string utf8(static_cast<size_t>(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()),
                        utf8.data(), length, nullptr, nullptr);
    constexpr wchar_t hex[] = L"0123456789ABCDEF";
    std::wstring encoded;
    if (part == UrlPart::FilePath) encoded = L"file:///";
    if (part == UrlPart::Search) encoded = L"https://www.bing.com/search?q=";
    encoded.reserve(encoded.size() + utf8.size() * 3);
    for (const unsigned char byte : utf8) {
        if ((part == UrlPart::Navigation && !EscapeForNavigation(byte)) ||
            (part == UrlPart::FilePath && (byte == '/' || byte == ':')) ||
            (byte >= 'A' && byte <= 'Z') || (byte >= 'a' && byte <= 'z') ||
            (byte >= '0' && byte <= '9') || byte == '-' || byte == '_' || byte == '.' || byte == '~') {
            encoded += static_cast<wchar_t>(byte);
        } else {
            encoded += L'%';
            encoded += hex[byte >> 4];
            encoded += hex[byte & 15];
        }
    }
    return encoded;
}

RECT MakeRect(int x, int y, int width, int height) {
    x = std::clamp(x, -1000000, 1000000);
    y = std::clamp(y, -1000000, 1000000);
    width = std::clamp(width, 160, 1000000);
    height = std::clamp(height, 120, 1000000);
    return RECT{x, y, x + width, y + height};
}

} // namespace

// The marker contains no URLs or titles. Bind a selection to the ordered
// tab set on disk. During an atomic file replacement either set may be live.
struct SessionWriter::Marker {
    LONG64 magic;
    LONG64 disk;
    LONG64 writing;
    LONG64 selection;

    static LONG64 Identity(const AppState& state) {
        UINT64 value = 14695981039346656037ULL;
        for (const auto& tab : state.tabs) {
            for (const wchar_t ch : tab.url) value = (value ^ ch) * 1099511628211ULL;
            value *= 1099511628211ULL; // NUL separator
        }
        return static_cast<LONG64>(value | 1);
    }

    static LONG64 Encode(int index) {
        const auto n = static_cast<UINT32>(index);
        return static_cast<LONG64>(((static_cast<UINT64>(n) ^ 0xffffffffULL) << 32) | n);
    }
};

// Two slots keep the previous complete record usable until the UI thread
// atomically publishes the next one. No file flush or worker per slider tick.
struct SessionWriter::WindowRecord {
    struct Slot {
        RECT rect;
        LONG maximized;
        LONG opacity;
        LONG64 checksum;

        LONG64 Sum(LONG64 seed) const {
            UINT64 value = static_cast<UINT64>(seed);
            for (LONG n : {rect.left, rect.top, rect.right, rect.bottom, maximized, opacity})
                value = (value ^ static_cast<UINT32>(n)) * 1099511628211ULL;
            return static_cast<LONG64>(value | 1);
        }
        bool Valid() const {
            const auto width = static_cast<LONG64>(rect.right) - rect.left;
            const auto height = static_cast<LONG64>(rect.bottom) - rect.top;
            return rect.left >= -1000000 && rect.left <= 1000000 &&
                   rect.top >= -1000000 && rect.top <= 1000000 &&
                   width >= 160 && width <= 1000000 && height >= 120 && height <= 1000000 &&
                   (maximized == 0 || maximized == 1) && opacity >= 0 && opacity <= 100;
        }
    };
    LONG64 magic, disk, writing, sequence;
    Slot slots[2];

    static LONG64 Identity(const AppState& state, LONG64 tabs) {
        return Slot{state.session.normalRect, state.session.maximized,
                    state.settings.autoHideOpacityPercent, 0}.Sum(tabs);
    }

    void Restore(AppState& state, LONG64 tabs) {
        const auto id = Identity(state, tabs);
        const auto& slot = slots[sequence & 1];
        if (sequence > 0 && (id == disk || id == writing) &&
            slot.Valid() && slot.checksum == slot.Sum(sequence)) {
            state.session.normalRect = slot.rect;
            state.session.maximized = slot.maximized != 0;
            state.settings.autoHideOpacityPercent = slot.opacity;
        } else {
            InterlockedExchange64(&sequence, 0);
        }
        InterlockedExchange64(&disk, id);
        InterlockedExchange64(&writing, 0);
    }

    bool Publish(RECT normal, bool maximized, int opacity) {
        Slot next{normal, maximized, opacity, 0};
        if (!next.Valid()) return false;
        const LONG64 serial = sequence == LLONG_MAX ? 2 : sequence + 1;
        next.checksum = next.Sum(serial);
        slots[serial & 1] = next;
        InterlockedExchange64(&sequence, serial);
        return true;
    }
};

namespace {
template<typename T>
T* OpenRecord(const std::filesystem::path& path, LONG64 magic) {
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                                    OPEN_ALWAYS, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE) return nullptr;
    const bool fresh = GetLastError() != ERROR_ALREADY_EXISTS;
    BY_HANDLE_FILE_INFORMATION info{};
    const bool safe = GetFileInformationByHandle(file, &info) &&
        !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && info.nNumberOfLinks == 1 &&
        !info.nFileSizeHigh && (fresh || info.nFileSizeLow == sizeof(T));
    HANDLE mapping = safe ? CreateFileMappingW(file, nullptr, PAGE_READWRITE, 0, sizeof(T), nullptr) : nullptr;
    CloseHandle(file);
    if (!mapping) return nullptr;
    auto view = static_cast<T*>(MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0, sizeof(T)));
    CloseHandle(mapping);
    if (!view) return nullptr;
    if (!fresh && view->magic != magic) {
        UnmapViewOfFile(view);
        return nullptr;
    }
    if (fresh) view->magic = magic;
    return view;
}
} // namespace

SessionWriter::~SessionWriter() {
    Drain();
    if (marker_) UnmapViewOfFile(marker_);
    if (window_) UnmapViewOfFile(window_);
}

bool SessionWriter::Open(AppState& state) {
    if (marker_ || window_ || store_.WritesDisabled()) return false;
    static_assert(sizeof(WindowRecord) == 96 && sizeof(Marker) == 32);
    auto path = store_.Path();
    path += L".selection";
    auto view = OpenRecord<Marker>(path, 0x584353454C303031LL);
    if (!view) return false;
    marker_ = view;
    const auto id = Marker::Identity(state);
    const auto index = static_cast<UINT32>(view->selection);
    if ((id == view->disk || id == view->writing) &&
        index < state.tabs.size() && Marker::Encode(static_cast<int>(index)) == view->selection) {
        state.currentTabIndex = state.session.activeTab = static_cast<int>(index);
    } else {
        InterlockedExchange64(&view->selection, 0);
    }
    InterlockedExchange64(&view->disk, id);
    InterlockedExchange64(&view->writing, 0);
    path = store_.Path();
    path += L".window";
    window_ = OpenRecord<WindowRecord>(path, 0x584357494E303031LL);
    if (window_) window_->Restore(state, id);
    return true;
}

bool SessionWriter::Remember(int index) {
    if (!marker_ || !matchesDisk_ || index < 0) return false;
    InterlockedExchange64(&marker_->selection, Marker::Encode(index));
    return true;
}

bool SessionWriter::RememberWindow(RECT normal, bool maximized, int opacity) {
    return window_ && window_->Publish(normal, maximized, opacity);
}

bool SessionWriter::Busy() const {
    return pending_.valid() && pending_.wait_for(std::chrono::seconds(0)) != std::future_status::ready;
}

bool SessionWriter::Submit(const AppState& state, HWND target, UINT message) {
    if (Busy()) return false;
    Drain(); // A completed notification may still be queued.

    submitted_ = state.currentTabIndex;
    if (marker_) {
        submittedIdentity_ = Marker::Identity(state);
        if (window_) {
            submittedWindow_ = window_->sequence;
            InterlockedExchange64(&window_->writing, WindowRecord::Identity(state, submittedIdentity_));
        }
        // A retry after a structural failure has two different index spaces.
        // Only the old file may use the old marker. The replacement already
        // contains its own selection even if the UI never sees the result.
        InterlockedExchange64(&marker_->writing, matchesDisk_ ? submittedIdentity_ : 0);
    }
    try {
        pending_ = std::async(std::launch::async,
            [store = store_, snapshot = state, target, message, ticket = ++ticket_] {
                bool saved = false;
                try {
                    saved = store.Save(snapshot, snapshot.session.normalRect, snapshot.session.maximized);
                } catch (...) { saved = false; }
                if (target) PostMessageW(target, message, ticket, 0);
                return saved;
            });
        return true;
    } catch (...) {
        Committed(false);
        return false;
    }
}

void SessionWriter::Committed(bool success) {
    if (window_) {
        if (success) {
            InterlockedCompareExchange64(&window_->sequence, 0, submittedWindow_);
            InterlockedExchange64(&window_->disk, window_->writing);
        }
        InterlockedExchange64(&window_->writing, 0);
    }
    if (!marker_) return;
    if (success) {
        // Invalidate the old selection before publishing the replacement's
        // identity. A newer compatible selection must survive the worker.
        if (matchesDisk_) InterlockedCompareExchange64(&marker_->selection, 0, Marker::Encode(submitted_));
        else InterlockedExchange64(&marker_->selection, 0);
        InterlockedExchange64(&marker_->disk, submittedIdentity_);
        matchesDisk_ = true;
    }
    InterlockedExchange64(&marker_->writing, 0);
}

std::optional<bool> SessionWriter::Complete(UINT_PTR ticket) {
    if (ticket != ticket_ || !pending_.valid()) return std::nullopt;
    const bool saved = pending_.get();
    Committed(saved);
    return saved;
}

std::optional<bool> SessionWriter::Poll() {
    if (Busy()) return std::nullopt;
    return Complete(ticket_);
}

void SessionWriter::Drain() {
    if (pending_.valid()) Complete(ticket_);
}

bool SessionWriter::SaveNow(const AppState& state) {
    // Structural edits and shutdown serialize behind any in-flight snapshot.
    Drain();
    const bool saved = store_.Save(state, state.session.normalRect, state.session.maximized);
    if (marker_) {
        const auto id = Marker::Identity(state);
        // A failed close/reorder leaves the old list on disk. An index from
        // the edited list must not be interpreted against that old list.
        matchesDisk_ = saved || marker_->disk == id;
        if (saved) {
            InterlockedExchange64(&marker_->selection, 0);
            InterlockedExchange64(&marker_->disk, id);
            if (window_) {
                InterlockedExchange64(&window_->sequence, 0);
                InterlockedExchange64(&window_->disk, WindowRecord::Identity(state, id));
            }
        }
    }
    return saved;
}

ConfigStore::ConfigStore(std::filesystem::path overridePath) {
    if (!overridePath.empty()) {
        path_ = std::move(overridePath);
        return;
    }
    std::vector<wchar_t> modulePath(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, modulePath.data(),
                                            static_cast<DWORD>(modulePath.size()));
    std::filesystem::path executable(length > 0 && length < modulePath.size() ? modulePath.data() : L".");
    path_ = executable.parent_path() / L"config.ini";
}

bool ConfigStore::Load(AppState& state) const {
    IniFile file;
    loadFailed_ = !file.Read(path_);
    state.hotkeys = DefaultHotkeys();
    state.settings.holeRadius = ReadInt(file, kSettings, L"HoleRadius", 400);
    // Missing keys in legacy files retain the original interval.
    std::error_code error;
    const bool existing = std::filesystem::exists(path_, error);
    state.settings.holeRefreshMs = ReadInt(file, kSettings, L"HoleRefreshMs",
        existing || error ? 16 : kDefaultHoleRefreshMs);
    state.settings.blankPageCheckSeconds = ReadInt(file, kSettings, L"BlankPageCheckSeconds", 5);
    state.settings.autoCleanLogs = ReadInt(file, kSettings, L"AutoCleanLogs", 1) != 0;
    state.settings.logRetentionDays = ReadInt(file, kSettings, L"LogRetentionDays", 7);
    state.settings.snapThreshold = ReadInt(file, kSettings, L"SnapThreshold", 20);
    state.settings.holeOpacityPercent = ReadInt(file, kSettings, L"HoleOpacityPercent", 100);
    state.settings.autoHideOpacityPercent = ReadInt(file, kSettings, L"AutoHideOpacityPercent", 100);
    state.settings.hoverOpacityPercent = ReadInt(file, kSettings, L"HoverOpacityPercent", 0);
    state.settings.holdPlaybackRate = ReadInt(file, kSettings, L"HoldPlaybackRate", 3);
    state.settings.fixedWebZoomEnabled = ReadInt(file, kSettings, L"FixedWebZoomEnabled", 0) != 0;
    state.settings.fixedWebZoomPercent = ReadInt(file, kSettings, L"FixedWebZoomPercent", 100);
    state.settings.autoPauseOnHide = ReadInt(file, kSettings, L"AutoPause", 1) != 0;
    state.settings.disableHotkeysOnTyping = ReadInt(file, kSettings, L"DisableHkOnTyping", 1) != 0;
    state.settings.useSystemTray = ReadInt(file, kSettings, L"SystemTray", 0) != 0;
    state.settings.backgroundMediaHotkeys = ReadInt(file, kSettings, L"BackgroundMediaHotkeys", 0) != 0;
    state.settings.autoFitVideoFullscreen = ReadInt(file, kSettings, L"AutoFitVideoFullscreen", 0) != 0;
    state.settings.lockVideoFullscreenAspect = ReadInt(file, kSettings, L"LockVideoFullscreenAspect", 0) != 0;
    state.settings.maximizedTopDragEnabled = ReadInt(file, kSettings, L"MaximizedTopDragEnabled", 0) != 0;
    state.settings.immersionStyle = static_cast<ImmersionStyle>(
        std::clamp(ReadInt(file, kSettings, L"ImmersionStyle", 0), 0, 1));
    const std::wstring renderMode = ReadString(file, kSettings, L"RenderMode", L"Auto");
    state.settings.renderMode = _wcsicmp(renderMode.c_str(), L"Software") == 0
        ? RenderMode::SoftwareCompatibility : RenderMode::AutomaticGpu;
    const std::wstring theme = ReadString(file, kSettings, L"Theme", L"System");
    if (_wcsicmp(theme.c_str(), L"Light") == 0) state.settings.themeMode = ThemeMode::Light;
    else if (_wcsicmp(theme.c_str(), L"Dark") == 0) state.settings.themeMode = ThemeMode::Dark;
    else state.settings.themeMode = ThemeMode::System;
    state.settings.homeUrl = ReadString(file, kSettings, L"HomeUrl", L"https://www.bilibili.com");
    state.settings.Clamp();

    state.session.normalRect = MakeRect(
        ReadInt(file, kSession, L"WinX", 100), ReadInt(file, kSession, L"WinY", 100),
        ReadInt(file, kSession, L"WinW", 1000), ReadInt(file, kSession, L"WinH", 600));
    state.session.maximized = ReadInt(file, kSession, L"Fullscreen", 0) != 0;
    state.session.activeTab = ReadInt(file, kSession, L"ActiveTab", 0);

    // Previous builds could save more rows than their reader would restore.
    // For larger lists, require one actual key per row before expanding it.
    // A corrupt, enormous count must not allocate unbounded fallback entries
    // or allow a later save to discard the unread rows.
    // Missing lists are valid in a fresh or legacy file. A malformed count
    // is different: treating it as zero would delete real rows on the next save.
    const auto readCount = [&](const wchar_t* section, const std::wstring& name,
                               const std::wstring& firstRow) {
        if (!file.Contains(section, name)) {
            if (file.Contains(section, firstRow)) loadFailed_ = true;
            return 0;
        }
        const int count = ReadInt(file, section, name, -1);
        if (count < 0) loadFailed_ = true;
        return std::max(count, 0);
    };
    const int tabCount = readCount(kSession, L"TabCount", L"TabUrl0");
    state.tabs.clear();
    for (int index = 0; index < tabCount; ++index) {
        const auto key = L"TabUrl" + std::to_wstring(index);
        if (tabCount > 100 && !file.Contains(kSession, key)) { loadFailed_ = true; break; }
        TabData tab;
        tab.url = ReadString(file, kSession, key, state.settings.homeUrl);
        tab.title = ReadString(file, kSession, L"TabTitle" + std::to_wstring(index), L"正在加载…");
        if (tab.url.empty() || tab.url == L"0") tab.url = state.settings.homeUrl;
        state.tabs.push_back(std::move(tab));
    }
    if (state.tabs.empty()) {
        state.tabs.push_back({L"正在加载…", state.settings.homeUrl});
    }
    state.currentTabIndex = std::clamp(state.session.activeTab, 0, static_cast<int>(state.tabs.size()) - 1);

    for (size_t index = 0; index < kHotkeyCount; ++index) {
        ReadHotkey(file, kHotkeys, kHotkeyKeys[index], state.hotkeys[index]);
    }

    state.bookmarks.clear();
    const int bookmarkCount = readCount(kBookmarks, L"Count", L"Url0");
    for (int index = 0; index < bookmarkCount; ++index) {
        const auto key = L"Url" + std::to_wstring(index);
        if (bookmarkCount > 1000 && !file.Contains(kBookmarks, key)) { loadFailed_ = true; break; }
        Bookmark bookmark;
        bookmark.title = ReadString(file, kBookmarks, L"Title" + std::to_wstring(index), L"书签");
        bookmark.url = ReadString(file, kBookmarks, key);
        if (!bookmark.url.empty()) state.bookmarks.push_back(std::move(bookmark));
    }

    state.presets.clear();
    const int presetCount = readCount(kPresets, L"Count", L"P0_Name");
    for (int index = 0; index < presetCount; ++index) {
        Preset preset;
        const std::wstring prefix = L"P" + std::to_wstring(index) + L"_";
        if (presetCount > 200 && !file.Contains(kPresets, prefix + L"Name")) { loadFailed_ = true; break; }
        preset.name = ReadString(file, kPresets, prefix + L"Name", L"预设");
        preset.normalRect = MakeRect(
            ReadInt(file, kPresets, prefix + L"X", 100), ReadInt(file, kPresets, prefix + L"Y", 100),
            ReadInt(file, kPresets, prefix + L"W", 1000), ReadInt(file, kPresets, prefix + L"H", 600));
        preset.maximized = ReadInt(file, kPresets, prefix + L"Fullscreen", 0) != 0;
        preset.holeRadius = ReadInt(file, kPresets, prefix + L"Rad", 400);
        preset.holeRefreshMs = ReadInt(file, kPresets, prefix + L"HoleRefreshMs", 16);
        preset.blankPageCheckSeconds = ReadInt(file, kPresets, prefix + L"BlankPageCheckSeconds", 5);
        preset.snapThreshold = ReadInt(file, kPresets, prefix + L"Snap", 20);
        preset.holeOpacityPercent = ReadInt(file, kPresets, prefix + L"HoleOpacity", 100);
        preset.autoHideOpacityPercent = ReadInt(file, kPresets, prefix + L"AutoHideOpacity", 100);
        preset.hoverOpacityPercent = ReadInt(file, kPresets, prefix + L"HoverOpacity", 0);
        preset.holdPlaybackRate = ReadInt(file, kPresets, prefix + L"HoldRate", 3);
        preset.fixedWebZoomEnabled = ReadInt(file, kPresets, prefix + L"FixedWebZoomEnabled", 0) != 0;
        preset.fixedWebZoomPercent = std::clamp(
            ReadInt(file, kPresets, prefix + L"FixedWebZoomPercent", 100), 25, 500);
        preset.autoPauseOnHide = ReadInt(file, kPresets, prefix + L"Pause", 1) != 0;
        preset.disableHotkeysOnTyping = ReadInt(file, kPresets, prefix + L"HkTyping", 1) != 0;
        preset.useSystemTray = ReadInt(file, kPresets, prefix + L"SysTray", 0) != 0;
        preset.backgroundMediaHotkeys = ReadInt(file, kPresets, prefix + L"BackgroundMedia", 0) != 0;
        preset.autoFitVideoFullscreen = ReadInt(file, kPresets, prefix + L"AutoFitVideo", 0) != 0;
        preset.lockVideoFullscreenAspect = ReadInt(file, kPresets, prefix + L"LockVideoAspect", 0) != 0;
        preset.maximizedTopDragEnabled = ReadInt(file, kPresets, prefix + L"MaxTopDrag", 0) != 0;
        preset.immersionStyle = static_cast<ImmersionStyle>(
            std::clamp(ReadInt(file, kPresets, prefix + L"ImmStyle", 0), 0, 1));
        preset.homeUrl = ReadString(file, kPresets, prefix + L"HomeUrl", state.settings.homeUrl);
        preset.currentUrl = ReadString(file, kPresets, prefix + L"CurUrl", preset.homeUrl);
        const int presetTabCount = readCount(kPresets, prefix + L"TabCount", prefix + L"Tab0_Url");
        for (int tabIndex = 0; tabIndex < presetTabCount; ++tabIndex) {
            const std::wstring tabPrefix = prefix + L"Tab" + std::to_wstring(tabIndex) + L"_";
            if (presetTabCount > 100 && !file.Contains(kPresets, tabPrefix + L"Url")) { loadFailed_ = true; break; }
            TabData tab;
            tab.url = ReadString(file, kPresets, tabPrefix + L"Url");
            tab.title = ReadString(file, kPresets, tabPrefix + L"Title", L"正在加载…");
            if (!tab.url.empty()) preset.tabs.push_back(std::move(tab));
        }
        if (preset.tabs.empty()) {
            preset.tabs.push_back({ReadString(file, kPresets, prefix + L"CurTitle", L"正在加载…"),
                                   preset.currentUrl});
        }
        preset.activeTab = std::clamp(ReadInt(file, kPresets, prefix + L"ActiveTab", 0), 0,
            static_cast<int>(preset.tabs.size()) - 1);
        preset.holeRadius = std::clamp(preset.holeRadius, 0, 4000);
        preset.holeRefreshMs = std::clamp(preset.holeRefreshMs, 10, 100);
        preset.blankPageCheckSeconds = std::clamp(preset.blankPageCheckSeconds, 3, 30);
        preset.snapThreshold = std::clamp(preset.snapThreshold, 0, 200);
        preset.holeOpacityPercent = std::clamp(preset.holeOpacityPercent, 0, 100);
        preset.autoHideOpacityPercent = std::clamp(preset.autoHideOpacityPercent, 0, 100);
        preset.hoverOpacityPercent = std::clamp(preset.hoverOpacityPercent, 0, 100);
        preset.holdPlaybackRate = std::clamp(preset.holdPlaybackRate, 2, 5);
        for (size_t hotkeyIndex = 0; hotkeyIndex < kHotkeyCount; ++hotkeyIndex) {
            preset.hotkeys[hotkeyIndex] = state.hotkeys[hotkeyIndex];
            const std::wstring legacySuffixes[kHotkeyCount] = {
                L"HkImm", L"HkPlay", L"HkBack", L"HkFwd", L"HkPrev", L"HkNext", L"HkHide"
            };
            ReadHotkey(file, kPresets, prefix + legacySuffixes[hotkeyIndex], preset.hotkeys[hotkeyIndex]);
        }
        state.presets.push_back(std::move(preset));
    }
    return !loadFailed_;
}

bool ConfigStore::Save(const AppState& state, const RECT& normalRect, bool maximized) const {
    IniFile file;
    if (loadFailed_ || !file.Read(path_)) return false;
    const AppSettings& settings = state.settings;
    WriteInt(file, kSettings, L"HoleRadius", settings.holeRadius);
    WriteInt(file, kSettings, L"HoleRefreshMs", settings.holeRefreshMs);
    WriteInt(file, kSettings, L"BlankPageCheckSeconds", settings.blankPageCheckSeconds);
    WriteInt(file, kSettings, L"AutoCleanLogs", settings.autoCleanLogs ? 1 : 0);
    WriteInt(file, kSettings, L"LogRetentionDays", settings.logRetentionDays);
    WriteInt(file, kSettings, L"SnapThreshold", settings.snapThreshold);
    WriteInt(file, kSettings, L"HoleOpacityPercent", settings.holeOpacityPercent);
    WriteInt(file, kSettings, L"AutoHideOpacityPercent", settings.autoHideOpacityPercent);
    WriteInt(file, kSettings, L"HoverOpacityPercent", settings.hoverOpacityPercent);
    WriteInt(file, kSettings, L"HoldPlaybackRate", settings.holdPlaybackRate);
    WriteInt(file, kSettings, L"FixedWebZoomEnabled", settings.fixedWebZoomEnabled ? 1 : 0);
    WriteInt(file, kSettings, L"FixedWebZoomPercent", settings.fixedWebZoomPercent);
    WriteInt(file, kSettings, L"AutoPause", settings.autoPauseOnHide ? 1 : 0);
    WriteInt(file, kSettings, L"DisableHkOnTyping", settings.disableHotkeysOnTyping ? 1 : 0);
    WriteInt(file, kSettings, L"SystemTray", settings.useSystemTray ? 1 : 0);
    WriteInt(file, kSettings, L"BackgroundMediaHotkeys", settings.backgroundMediaHotkeys ? 1 : 0);
    WriteInt(file, kSettings, L"AutoFitVideoFullscreen", settings.autoFitVideoFullscreen ? 1 : 0);
    WriteInt(file, kSettings, L"LockVideoFullscreenAspect", settings.lockVideoFullscreenAspect ? 1 : 0);
    WriteInt(file, kSettings, L"MaximizedTopDragEnabled", settings.maximizedTopDragEnabled ? 1 : 0);
    WriteInt(file, kSettings, L"ImmersionStyle", static_cast<int>(settings.immersionStyle));
    WriteString(file, kSettings, L"RenderMode",
                settings.renderMode == RenderMode::SoftwareCompatibility ? L"Software" : L"Auto");
    const wchar_t* theme = L"System";
    if (settings.themeMode == ThemeMode::Light) theme = L"Light";
    else if (settings.themeMode == ThemeMode::Dark) theme = L"Dark";
    WriteString(file, kSettings, L"Theme", theme);
    WriteString(file, kSettings, L"HomeUrl", settings.homeUrl);

    WriteInt(file, kSession, L"WinX", normalRect.left);
    WriteInt(file, kSession, L"WinY", normalRect.top);
    WriteInt(file, kSession, L"WinW", normalRect.right - normalRect.left);
    WriteInt(file, kSession, L"WinH", normalRect.bottom - normalRect.top);
    WriteInt(file, kSession, L"Fullscreen", maximized ? 1 : 0);
    WriteInt(file, kSession, L"ActiveTab", state.currentTabIndex);
    WriteInt(file, kSession, L"TabCount", static_cast<int>(state.tabs.size()));
    for (size_t index = 0; index < state.tabs.size(); ++index) {
        WriteString(file, kSession, L"TabUrl" + std::to_wstring(index), state.tabs[index].url);
        WriteString(file, kSession, L"TabTitle" + std::to_wstring(index), state.tabs[index].title);
    }

    for (size_t index = 0; index < kHotkeyCount; ++index) {
        WriteHotkey(file, kHotkeys, kHotkeyKeys[index], state.hotkeys[index]);
    }

    WriteInt(file, kBookmarks, L"Count", static_cast<int>(state.bookmarks.size()));
    for (size_t index = 0; index < state.bookmarks.size(); ++index) {
        WriteString(file, kBookmarks, L"Title" + std::to_wstring(index), state.bookmarks[index].title);
        WriteString(file, kBookmarks, L"Url" + std::to_wstring(index), state.bookmarks[index].url);
    }

    WriteInt(file, kPresets, L"Count", static_cast<int>(state.presets.size()));
    const std::array<const wchar_t*, kHotkeyCount> suffixes = {
        L"HkImm", L"HkPlay", L"HkBack", L"HkFwd", L"HkPrev", L"HkNext", L"HkHide"
    };
    for (size_t index = 0; index < state.presets.size(); ++index) {
        const Preset& preset = state.presets[index];
        const std::wstring prefix = L"P" + std::to_wstring(index) + L"_";
        WriteString(file, kPresets, prefix + L"Name", preset.name);
        WriteString(file, kPresets, prefix + L"HomeUrl", preset.homeUrl);
        WriteString(file, kPresets, prefix + L"CurUrl", preset.currentUrl);
        const std::wstring currentTitle = !preset.tabs.empty()
            ? preset.tabs[static_cast<size_t>(std::clamp(
                preset.activeTab, 0, static_cast<int>(preset.tabs.size()) - 1))].title
            : L"正在加载…";
        WriteString(file, kPresets, prefix + L"CurTitle", currentTitle);
        WriteInt(file, kPresets, prefix + L"TabCount", static_cast<int>(preset.tabs.size()));
        WriteInt(file, kPresets, prefix + L"ActiveTab", preset.activeTab);
        for (size_t tabIndex = 0; tabIndex < preset.tabs.size(); ++tabIndex) {
            const std::wstring tabPrefix = prefix + L"Tab" + std::to_wstring(tabIndex) + L"_";
            WriteString(file, kPresets, tabPrefix + L"Url", preset.tabs[tabIndex].url);
            WriteString(file, kPresets, tabPrefix + L"Title", preset.tabs[tabIndex].title);
        }
        WriteInt(file, kPresets, prefix + L"X", preset.normalRect.left);
        WriteInt(file, kPresets, prefix + L"Y", preset.normalRect.top);
        WriteInt(file, kPresets, prefix + L"W", preset.normalRect.right - preset.normalRect.left);
        WriteInt(file, kPresets, prefix + L"H", preset.normalRect.bottom - preset.normalRect.top);
        WriteInt(file, kPresets, prefix + L"Fullscreen", preset.maximized ? 1 : 0);
        WriteInt(file, kPresets, prefix + L"Rad", preset.holeRadius);
        WriteInt(file, kPresets, prefix + L"HoleRefreshMs", preset.holeRefreshMs);
        WriteInt(file, kPresets, prefix + L"BlankPageCheckSeconds", preset.blankPageCheckSeconds);
        WriteInt(file, kPresets, prefix + L"Snap", preset.snapThreshold);
        WriteInt(file, kPresets, prefix + L"HoleOpacity", preset.holeOpacityPercent);
        WriteInt(file, kPresets, prefix + L"AutoHideOpacity", preset.autoHideOpacityPercent);
        WriteInt(file, kPresets, prefix + L"HoverOpacity", preset.hoverOpacityPercent);
        WriteInt(file, kPresets, prefix + L"HoldRate", preset.holdPlaybackRate);
        WriteInt(file, kPresets, prefix + L"FixedWebZoomEnabled", preset.fixedWebZoomEnabled ? 1 : 0);
        WriteInt(file, kPresets, prefix + L"FixedWebZoomPercent", preset.fixedWebZoomPercent);
        WriteInt(file, kPresets, prefix + L"Pause", preset.autoPauseOnHide ? 1 : 0);
        WriteInt(file, kPresets, prefix + L"HkTyping", preset.disableHotkeysOnTyping ? 1 : 0);
        WriteInt(file, kPresets, prefix + L"SysTray", preset.useSystemTray ? 1 : 0);
        WriteInt(file, kPresets, prefix + L"BackgroundMedia", preset.backgroundMediaHotkeys ? 1 : 0);
        WriteInt(file, kPresets, prefix + L"AutoFitVideo", preset.autoFitVideoFullscreen ? 1 : 0);
        WriteInt(file, kPresets, prefix + L"LockVideoAspect", preset.lockVideoFullscreenAspect ? 1 : 0);
        WriteInt(file, kPresets, prefix + L"MaxTopDrag", preset.maximizedTopDragEnabled ? 1 : 0);
        WriteInt(file, kPresets, prefix + L"ImmStyle", static_cast<int>(preset.immersionStyle));
        for (size_t hotkeyIndex = 0; hotkeyIndex < kHotkeyCount; ++hotkeyIndex) {
            WriteHotkey(file, kPresets, prefix + suffixes[hotkeyIndex], preset.hotkeys[hotkeyIndex]);
        }
    }
    return file.Commit(path_);
}

std::wstring NormalizeInputUrl(const std::wstring& input) {
    const auto value = TrimWhitespace(input);
    if (value.empty()) return L"https://www.bilibili.com";
    if (_wcsicmp(value.c_str(), L"about:blank") == 0) return L"about:blank";
    // Explorer's Copy as path adds quotes. An absolute drive path should
    // stay local, even when it contains spaces, '#' or non-ASCII characters.
    auto path = std::wstring_view(value);
    if (path.size() >= 2 && path.front() == L'"' && path.back() == L'"') {
        path.remove_prefix(1);
        path.remove_suffix(1);
    }
    if (path.starts_with(L"\\\\")) return value; // Do not infer network or device access.
    if (path.size() >= 3 && path[1] == L':' && (path[2] == L'\\' || path[2] == L'/') &&
        ((path.front() >= L'A' && path.front() <= L'Z') || (path.front() >= L'a' && path.front() <= L'z'))) {
        if (path.find_first_of(L"\"<>:|?*\r\n\t", 2) != path.npos) return value;
        std::wstring local(path);
        std::replace(local.begin(), local.end(), L'\\', L'/');
        return EncodeAddress(local, UrlPart::FilePath);
    }
    const auto space = value.find_first_of(L" \t\r\n\u3000");
    const auto scheme = value.find(L"://");
    // A nested URL in a query or path does not supply the outer scheme.
    const auto delimiter = value.find_first_of(L"/?#");
    if (scheme != std::wstring::npos && scheme < space && scheme < delimiter) return value;
    // A pasted local address must not turn into a Bing query. Only infer
    // HTTP for loopback addresses with no scheme, leaving explicit HTTPS alone.
    if ((space == std::wstring::npos || delimiter < space) &&
        value.find_first_of(L"\r\n\t") == std::wstring::npos) {
        const auto authority = value.substr(0, delimiter);
        const auto port = authority.starts_with(L"[") ? authority.find(L':', authority.find(L']'))
                                                       : authority.find(L':');
        const auto host = authority.substr(0, port);
        const bool validPort = port == std::wstring::npos ||
            (port + 1 < authority.size() && authority.find_first_not_of(L"0123456789", port + 1) == std::wstring::npos);
        const bool local = _wcsicmp(host.c_str(), L"localhost") == 0 ||
                           host == L"127.0.0.1" || host == L"[::1]";
        if (validPort && (local || host.find(L'.') != std::wstring::npos)) {
            std::wstring address = local ? L"http://" : L"https://";
            for (const wchar_t c : value) {
                if (c == L' ') address += L"%20";
                else address += c;
            }
            return address;
        }
    }
    return EncodeAddress(value, UrlPart::Search);
}

std::wstring NormalizeComparableUrl(std::wstring url) {
    url = TrimWhitespace(std::move(url));
    const auto scheme = url.find(L"://");
    if (scheme == std::wstring::npos)
        return _wcsicmp(url.c_str(), L"about:blank") == 0 ? L"about:blank" : url;
    const auto start = scheme + 3;
    const auto end = url.find_first_of(L"/?#", start);
    const auto at = url.rfind(L'@', end);
    const auto host = at != std::wstring::npos && at >= start ? at + 1 : start;
    const auto lower = [](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); };
    std::transform(url.begin(), url.begin() + scheme, url.begin(), lower);
    std::transform(url.begin() + host, end == std::wstring::npos ? url.end() : url.begin() + end,
                   url.begin() + host, lower);
    // Only an empty HTTP path is equivalent to "/". A path, query, user
    // credentials and fragment can all be case-sensitive.
    if ((url.starts_with(L"https://") || url.starts_with(L"http://")) &&
        end != std::wstring::npos && url[end] == L'/' &&
        (end + 1 == url.size() || url[end+1] == L'?' || url[end+1] == L'#')) url.erase(end, 1);
    return url;
}

void BookmarkIndex::Rebuild(const std::vector<Bookmark>& bookmarks) {
    first_.clear();
    first_.reserve(bookmarks.size());
    for (size_t i = 0; i < bookmarks.size(); ++i)
        first_.try_emplace(NormalizeComparableUrl(bookmarks[i].url), static_cast<int>(i));
}

int BookmarkIndex::Find(std::wstring url) const {
    if (first_.empty()) return -1;
    const auto it = first_.find(NormalizeComparableUrl(std::move(url)));
    return it == first_.end() ? -1 : it->second;
}

// Compare event addresses separately from bookmarks. Preserve escaped
// separators because hash routers may distinguish "/" from "%2F".
std::wstring NavigationUrlKey(std::wstring url) {
    url = NormalizeComparableUrl(std::move(url));
    if (!url.empty() && url.find(L'#') == url.size() - 1) url.pop_back();
    const auto scheme = url.find(L"://");
    const auto path = url.find_first_of(L"/?#", scheme == url.npos ? 0 : scheme + 3);
    if (path != url.npos && std::any_of(url.begin() + path, url.end(), EscapeForNavigation)) {
        url.replace(path, url.npos, EncodeAddress(std::wstring_view(url).substr(path), UrlPart::Navigation));
    }
    return url;
}

std::wstring HotkeyDisplayText(const HotkeyBinding& binding) {
    std::wstring text;
    if ((binding.modifiers & MOD_WIN) != 0) text += L"Win + ";
    if ((binding.modifiers & MOD_CONTROL) != 0) text += L"Ctrl + ";
    if ((binding.modifiers & MOD_ALT) != 0) text += L"Alt + ";
    if ((binding.modifiers & MOD_SHIFT) != 0) text += L"Shift + ";
    switch (binding.virtualKey) {
    case VK_LEFT: text += L"Left"; break;
    case VK_RIGHT: text += L"Right"; break;
    case VK_UP: text += L"Up"; break;
    case VK_DOWN: text += L"Down"; break;
    case VK_OEM_3: text += L"`"; break;
    case VK_MBUTTON: text += L"鼠标中键"; break;
    case VK_XBUTTON1: text += L"鼠标侧键1"; break;
    case VK_XBUTTON2: text += L"鼠标侧键2"; break;
    default: {
        wchar_t name[64]{};
        const UINT scanCode = MapVirtualKeyW(binding.virtualKey, MAPVK_VK_TO_VSC);
        if (GetKeyNameTextW(static_cast<LONG>(scanCode << 16U), name,
                            static_cast<int>(std::size(name))) > 0) {
            text += name;
        } else if (binding.virtualKey >= 32 && binding.virtualKey <= 126) {
            text.push_back(static_cast<wchar_t>(binding.virtualKey));
        } else {
            text += L"VK " + std::to_wstring(binding.virtualKey);
        }
        break;
    }
    }
    return text;
}

} // namespace xiaochuang
