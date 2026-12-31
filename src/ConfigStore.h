#pragma once

#include "AppModel.h"

#include <filesystem>
#include <future>
#include <optional>
#include <unordered_map>

namespace xiaochuang {

// UI-only, never part of an AppState snapshot. Preserve the first matching
// entry when an existing file contains more than one copy of the same URL.
class BookmarkIndex {
public:
    void Rebuild(const std::vector<Bookmark>& bookmarks);
    int Find(std::wstring url) const;
private:
    std::unordered_map<std::wstring, int> first_;
};

class ConfigStore {
public:
    explicit ConfigStore(std::filesystem::path overridePath = {});

    const std::filesystem::path& Path() const noexcept { return path_; }
    bool WritesDisabled() const { return loadFailed_; }
    bool Load(AppState& state) const;
    bool Save(const AppState& state, const RECT& normalRect, bool maximized) const;

private:
    std::filesystem::path path_;
    mutable bool loadFailed_ = false;
};

// UI-thread owner. Only an independent copy of the model reaches the I/O worker.
// A short, file-backed marker covers a process kill before the INI is replaced.
class SessionWriter {
public:
    explicit SessionWriter(const ConfigStore& store) : store_(store) {}
    ~SessionWriter();
    SessionWriter(const SessionWriter&) = delete;
    SessionWriter& operator=(const SessionWriter&) = delete;

    bool Open(AppState& state);
    bool Remember(int index);
    bool RememberWindow(RECT normal, bool maximized, int opacity);
    bool HasWindowRecord() const { return window_ != nullptr; }
    bool Busy() const;
    std::optional<bool> Poll();
    bool Submit(const AppState& state, HWND target, UINT message);
    std::optional<bool> Complete(UINT_PTR ticket);
    bool SaveNow(const AppState& state);
    void Drain();

private:
    struct Marker;
    struct WindowRecord;
    WindowRecord* window_ = nullptr;
    LONG64 submittedWindow_ = 0;
    const ConfigStore& store_;
    Marker* marker_ = nullptr;
    std::future<bool> pending_;
    UINT_PTR ticket_ = 0;
    int submitted_ = -1;
    LONG64 submittedIdentity_ = 0;
    bool matchesDisk_ = true;
    void Committed(bool success);
};

std::wstring NormalizeInputUrl(const std::wstring& input);
std::wstring NormalizeComparableUrl(std::wstring url);
std::wstring NavigationUrlKey(std::wstring url);
std::wstring HotkeyDisplayText(const HotkeyBinding& binding);

} // namespace xiaochuang
