// Isolated, synthetic round trips. No profile, window or WebView is opened.
#include "../src/ConfigStore.h"
#include "../src/CoreLogic.h"
#include <fstream>
#include <iterator>
#include <algorithm>
#include <chrono>
#include <iostream>
using namespace xiaochuang;
using namespace std::chrono;
// Measure just the star lookup, including normalization of the current URL.
// Compare every position, including misses, before reporting timings.
static bool BenchmarkBookmarkLookup() {
    for (int n : {10, 250, 1000}) {
        std::vector<Bookmark> rows;
        std::vector<std::wstring> queries;
        for (int i = 0; i < n; ++i)
            rows.push_back({L"", L"https://docs.test/Guide/" + std::to_wstring(i) + L"?p=1#intro"});
        for (int i = 0; i < 256; ++i) {
            const int pos = i % 4 == 0 ? n : i % 4 == 1 ? n - 1 : (37 * i) % n;
            queries.push_back(L"HTTPS://DOCS.TEST/Guide/" + std::to_wstring(pos) + L"?p=1#intro");
        }
        std::vector<int> before(queries.size()), after(queries.size());
        BookmarkIndex index;
        const auto a = steady_clock::now();
        for (size_t i = 0; i < queries.size(); ++i) {
            const auto key = NormalizeComparableUrl(queries[i]);
            const auto it = std::find_if(rows.begin(), rows.end(), [&](const Bookmark& row) {
                return NormalizeComparableUrl(row.url) == key;
            });
            before[i] = it == rows.end() ? -1 : static_cast<int>(it - rows.begin());
        }
        const auto b = steady_clock::now();
        index.Rebuild(rows);
        const auto c = steady_clock::now();
        for (size_t i = 0; i < queries.size(); ++i) after[i] = index.Find(queries[i]);
        const auto d = steady_clock::now();
        if (before != after) return false;
        std::cout << "bookmark_count=" << n << " queries=" << queries.size()
                  << " scan_us=" << duration_cast<microseconds>(b-a).count()
                  << " build_us=" << duration_cast<microseconds>(c-b).count()
                  << " lookup_us=" << duration_cast<microseconds>(d-c).count()
                  << " equal=1\n";
    }
    return true;
}

int RunConfigBenchmark() {
    if (!BenchmarkBookmarkLookup()) return 20;
    std::cout << "ACP " << GetACP() << std::endl;
    const auto root = std::filesystem::temp_directory_path() /
        (L"Xc148-Synthetic-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    if (!std::filesystem::create_directory(root)) return 1;
    const auto file = root / L"config.ini";
    ConfigStore store(file);
    for (const int n : {0, 1, 2}) {
        AppState state{};
        int tabs = n == 0 ? 1 : n == 1 ? 8 : 30;
        int bookmarks = n == 0 ? 0 : n == 1 ? 10 : 250;
        int presets = n == 0 ? 0 : n == 1 ? 3 : 5;
        for (int i=0; i<tabs; i++) state.tabs.push_back({L"标签-"+std::to_wstring(i), L"https://example.org/T"+std::to_wstring(i)});
        for (int i=0; i<bookmarks; i++) state.bookmarks.push_back({L"书签-"+std::to_wstring(i), L"https://example.org/B"+std::to_wstring(i)});
        for (int i=0; i<presets; i++) {
            Preset p; p.tabs = state.tabs; p.name = L"预设-" + std::to_wstring(i);
            p.homeUrl = L"https://example.org"; p.currentUrl = p.tabs[0].url;
            state.presets.push_back(std::move(p));
        }
        if(!store.Save(state, state.session.normalRect, false)) return 2;
        std::vector<long long> saves, loads;
        for(int i=0; i<7; i++) {
            state.tabs[0].url = L"https://example.org/round/" + std::to_wstring(i);
            auto a=steady_clock::now();
            if(!store.Save(state, state.session.normalRect, false)) return 3;
            auto b=steady_clock::now();
            AppState out;
            if(!store.Load(out)) return 4;
            auto c=steady_clock::now();
            if(out.tabs.size()!=state.tabs.size() || out.tabs[0].url!=state.tabs[0].url ||
                out.bookmarks.size()!=state.bookmarks.size() || out.presets.size()!=state.presets.size()) return 5;
            saves.push_back(duration_cast<microseconds>(b-a).count());
            loads.push_back(duration_cast<microseconds>(c-b).count());
        }
        std::sort(saves.begin(),saves.end()); std::sort(loads.begin(),loads.end());
        std::cout<<"tabs="<<tabs<<" bookmarks="<<bookmarks<<" presets="<<presets
            <<" median_us(7) save="<<saves[3]<<" load="<<loads[3]<<" bytes="<<std::filesystem::file_size(file)<<std::endl;
        if (n == 2) {
            // Replay identical synthetic selection times. Measure only actual
            // ConfigStore calls; no sleeping, UI or WebView navigation.
            const auto readBytes = [&]() {
                std::ifstream input(file, std::ios::binary);
                return std::string(std::istreambuf_iterator<char>(input), {});
            };
            std::string reference;
            for (bool batch : {false, true}) {
                state.currentTabIndex = 0;
                if (!store.Save(state, state.session.normalRect, false)) return 8;
                TabSelectionSave pending;
                int calls = 0;
                long long cost = 0;
                const auto save = [&]() {
                    pending.Cancel();
                    const auto begin = steady_clock::now();
                    const bool saved = store.Save(state, state.session.normalRect, false);
                    cost += duration_cast<microseconds>(steady_clock::now() - begin).count();
                    ++calls;
                    return saved;
                };
                for (int i = 1; i <= 24; ++i) {
                    const ULONGLONG now = static_cast<ULONGLONG>(i) * 40;
                    if (pending.Ready(now) && !save()) return 9;
                    state.currentTabIndex = i;
                    if ((!batch || !pending.Schedule(now)) && !save()) return 10;
                }
                if (pending.Ready(2000) && !save()) return 11;
                AppState restored;
                if (!store.Load(restored) || restored.currentTabIndex != 24 ||
                    restored.tabs.size() != 30 || restored.bookmarks.size() != 250 ||
                    restored.presets.size() != 5) return 12;
                const auto snapshot = readBytes();
                if (snapshot.empty() || calls != (batch ? 2 : 24)) return 13;
                if (!batch) reference = snapshot;
                if (reference != snapshot) return 14;
                std::cout << "tab_switches=24 interval_ms=40 batch=" << batch << " saves=" << calls
                          << " save_total_us=" << cost << " bytes=" << snapshot.size()
                          << " restored_active=" << restored.currentTabIndex << '\n';
            }
            std::cout << "selection_snapshots_equal=1\n";
            {
                SessionWriter writer(store);
                if (!writer.Open(state)) return 15;
                std::vector<long long> submission, completion;
                for (UINT_PTR cycle = 1; cycle <= 15; ++cycle) {
                    state.currentTabIndex = static_cast<int>(cycle);
                    const auto start = steady_clock::now();
                    if (!writer.Remember(state.currentTabIndex) || !writer.Submit(state, nullptr, 0)) return 16;
                    const auto submitted = steady_clock::now();
                    if (!writer.Complete(cycle).value_or(false)) return 17;
                    const auto done = steady_clock::now();
                    submission.push_back(duration_cast<microseconds>(submitted - start).count());
                    completion.push_back(duration_cast<microseconds>(done - start).count());
                    AppState restored;
                    if (!store.Load(restored) || restored.currentTabIndex != state.currentTabIndex) return 18;
                }
                std::sort(submission.begin(), submission.end());
                std::sort(completion.begin(), completion.end());
                std::cout << "async_rounds=15 median_submit_us=" << submission[7]
                          << " median_complete_us=" << completion[7] << '\n';
            }
            std::filesystem::remove(root / L"config.ini.selection");
            std::filesystem::remove(root / L"config.ini.window");
        }
    }
    AppState state;
    state.tabs.push_back({L"长链接 \U0001F642", L"https://example.org/" + std::wstring(8192, L'a')});
    AppState out;
    if(!store.Save(state, state.session.normalRect, false) || !store.Load(out) || out.tabs.empty()) return 6;
    std::cout<<"length_in="<<state.tabs[0].url.size()<<" length_out="<<out.tabs[0].url.size()
        <<" unicode_title_equal="<<(state.tabs[0].title==out.tabs[0].title)<<std::endl;
    std::filesystem::remove(file);
    std::filesystem::remove(root);
    return out.tabs[0].url == state.tabs[0].url && out.tabs[0].title == state.tabs[0].title ? 0 : 7;
}
