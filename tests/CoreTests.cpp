#include "../src/AppModel.h"
#include "../src/BrowserLayout.h"
#include "../src/ConfigStore.h"
#include "../src/CoreLogic.h"
#include "../src/HoleShape.h"
#include "../src/HotkeyManager.h"
#pragma comment(lib, "gdi32.lib")
#include "../src/Diagnostics.h"
#include "../src/LogStore.h"
#include "../src/MediaBridge.h"

#include <windows.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

namespace {

int failures = 0;
int checks = 0;

void Check(bool condition, const wchar_t* name) {
    ++checks;
    if (condition) {
        std::cout << "[PASS " << checks << "]\n";
    } else {
        const int length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, name, -1, nullptr, 0, nullptr, nullptr);
        std::string description(length > 0 ? length : 1, '\0');
        if (length) WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, name, -1,
                                        description.data(), length, nullptr, nullptr);
        std::cout << "[FAIL " << checks << "] " << description.c_str() << '\n';
        OutputDebugStringW(name);
        ++failures;
    }
}

void TestNavigationInput() {
    using namespace xiaochuang;
    Check(NormalizeInputUrl(L"\t\u3000HTTPS://Example.org/Page \n") == L"HTTPS://Example.org/Page",
          L"去掉复制链接首尾的全角和半角空白");
    Check(NormalizeInputUrl(L"中文 \U0001F642") ==
          L"https://www.bing.com/search?q=%E4%B8%AD%E6%96%87%20%F0%9F%99%82", L"搜索支持完整 UTF-16 代理对");
    Check(NormalizeInputUrl(L"a & b+?%") == L"https://www.bing.com/search?q=a%20%26%20b%2B%3F%25",
          L"搜索中的特殊参数单独编码");
    Check(NormalizeInputUrl(LR"("D:\Test Files\对照页 #1%.html")") ==
          L"file:///D:/Test%20Files/%E5%AF%B9%E7%85%A7%E9%A1%B5%20%231%25.html",
          L"资源管理器复制的带引号路径按本地文件打开，保留中文井号和百分号");
    Check(NormalizeInputUrl(L"C:/clips/60 fps.mp4") == L"file:///C:/clips/60%20fps.mp4" &&
          NormalizeInputUrl(L"file:///D:/Test%20Files/a.html") == L"file:///D:/Test%20Files/a.html",
          L"本地盘符兼容正斜杠，已有文件网址不重复转义");
    Check(!IsSupportedWebNavigationUrl(NormalizeInputUrl(LR"(\\server\share\a.html)")) &&
          !IsSupportedWebNavigationUrl(NormalizeInputUrl(LR"(\\?\C:\private\a.html)")) &&
          !IsSupportedWebNavigationUrl(NormalizeInputUrl(LR"("C:\one.html" "C:\two.html")")),
          L"共享路径、设备路径和多文件粘贴不会被送去搜索或自动打开");
    Check(NormalizeInputUrl(L"about:blank ") == L"about:blank" &&
          NormalizeInputUrl(L"example.org:8080/p") == L"https://example.org:8080/p", L"空白页与常见网页");
    Check(NormalizeInputUrl(L"localhost:8080/Hi") == L"http://localhost:8080/Hi" &&
          NormalizeInputUrl(L"[::1]:1234") == L"http://[::1]:1234" &&
          NormalizeInputUrl(L"127.0.0.1/test") == L"http://127.0.0.1/test", L"本机回环地址不交给搜索");
    Check(NormalizeInputUrl(L"https://localhost:8800") == L"https://localhost:8800" &&
          NormalizeInputUrl(L"localhost.example.org") == L"https://localhost.example.org", L"不改写显式协议和远程域名");
    Check(NormalizeInputUrl(L"example.org/go?next=https://other.org/X") ==
          L"https://example.org/go?next=https://other.org/X", L"查询参数里的网址不被当作外层协议");
    Check(NormalizeInputUrl(L"localhost:8080/play?source=https://example.org/a") ==
          L"http://localhost:8080/play?source=https://example.org/a", L"本机页面带嵌套网址时仍按本机访问");
    Check(NormalizeInputUrl(L"127.0.0.1:9000/video/My Clip.mp4") ==
          L"http://127.0.0.1:9000/video/My%20Clip.mp4", L"本机路径带空格不送到搜索引擎");
    Check(NormalizeInputUrl(L"example.org 关于视频").starts_with(L"https://www.bing.com/search?q=") &&
          NormalizeInputUrl(L"example.org/My File?q=a b") == L"https://example.org/My%20File?q=a%20b",
          L"区分搜索短语和带空格的网页路径");
    Check(!IsSupportedWebNavigationUrl(L"https://") && !IsSupportedWebNavigationUrl(L"http://?x=1") &&
          !IsSupportedWebNavigationUrl(L"https://bad host/a") && !IsSupportedWebNavigationUrl(L"https://a\nb/") &&
          IsSupportedWebNavigationUrl(L"file:///C:/My Folder/测试.html") &&
          IsSupportedWebNavigationUrl(L"HTTPS://[::1]:123/a b"), L"无主机或换行地址不替换当前页，保留文件与本机链接");
    Check(NormalizeComparableUrl(L"HTTPS://ExAmple.Org/") == NormalizeComparableUrl(L"https://example.org") &&
          NormalizeComparableUrl(L"http://A/?a=B") == L"http://a?a=B", L"书签忽略域名大小写及根路径斜杠");
    Check(NormalizeComparableUrl(L"https://A/Ab?Code=Ab#X/") == L"https://a/Ab?Code=Ab#X/" &&
          NormalizeComparableUrl(L"https://A/a/") != NormalizeComparableUrl(L"https://a/a"),
          L"书签保留路径参数片段和末尾斜杠差异");
    Check(NormalizeComparableUrl(L"HTTPS://User:AB@HOST/Path") == L"https://User:AB@host/Path",
          L"比较网址时不变更用户信息大小写");
}

void TestBookmarkIndex() {
    using namespace xiaochuang;
    BookmarkIndex index;
    Check(index.Find(L"https://docs.test") == -1, L"空书签列表不显示星标");
    std::vector<Bookmark> rows{
        {L"先", L"HTTPS://Docs.Test/"},
        {L"中", L"https://docs.test/Ab?x=Y#Z"},
        {L"后", L"https://docs.test"}};
    index.Rebuild(rows);
    Check(index.Find(L"https://docs.test") == 0 && index.Find(L"https://DOCS.TEST/") == 0,
          L"重复书签保留原列表第一次匹配的语义");
    Check(index.Find(L"https://docs.test/Ab?x=Y#Z") == 1 &&
          index.Find(L"https://docs.test/ab?x=Y#Z") == -1 &&
          index.Find(L"https://docs.test/Ab?x=y#Z") == -1 &&
          index.Find(L"https://docs.test/Ab?x=Y#z") == -1, L"星标仍区分路径、参数和锚点的大小写");
    rows.erase(rows.begin());
    index.Rebuild(rows);
    Check(index.Find(L"https://docs.test") == 1 && index.Find(rows[0].url) == 0,
          L"移除第一条重复书签后星标仍在，后续索引同步前移");
    rows[1].url = L"https://docs.test/文档";
    rows.push_back({L"本地", L"file:///D:/Notes/One.html"});
    index.Rebuild(rows);
    Check(index.Find(L"https://docs.test/") == -1 && index.Find(rows[1].url) == 1 &&
          index.Find(rows[2].url) == 2, L"编辑、添加书签后移除旧地址并识别中文和本地文件");
    index.Rebuild({});
    Check(index.Find(rows[1].url) == -1, L"删除全部书签后无旧星标");
}

void TestBrowserLayout() {
    using namespace xiaochuang;
    bool toolbar = true, drag = true, tabs = true, close = true, layoutStable = true;
    for (UINT dpi : {96u, 108u, 120u, 144u, 168u, 192u, 216u, 240u, 288u, 384u}) {
        const auto px = [dpi](int dip) { return MulDiv(dip, dpi, 96); };
        for (int width = px(160); width <= px(1280); ++width) {
            for (int count : {1, 2, 3, 5, 8, 20, 100}) {
                auto b = CalculateBrowserLayout(width, dpi, count);
                toolbar &= b.address.left > 0 && b.address.left < b.address.right &&
                           b.address.right < b.addressFrame.right && b.addressFrame.right < b.go.left &&
                           b.go.right < (b.compact ? b.more.left : b.star.left) &&
                           (b.compact ? b.more.right : b.settings.right) <= width - px(kResizeBorderDip);
                toolbar &= b.compact ? (IsRectEmpty(&b.settings) && !IsRectEmpty(&b.more)) :
                    (IsRectEmpty(&b.more) && b.star.right < b.bookmarks.left &&
                     b.bookmarks.right < b.presets.left && b.presets.right < b.settings.left);
                const int stop = IsRectEmpty(&b.list) ? b.add.left : b.list.left;
                drag &= stop - b.tabs.right >= px(34) && b.add.right == b.minimize.left &&
                        b.minimize.right == b.maximize.left && b.maximize.right == b.close.left && b.close.right == width;
                tabs &= b.slots <= count && (b.slots == count || b.compact || !IsRectEmpty(&b.list)) &&
                        (b.slots == 0 || (b.itemWidth >= px(50) && b.slots * b.itemWidth < b.tabs.right - b.tabs.left));
                if (b.slots == 0) continue;
                const int index = count / 2;
                const int first = FirstVisibleTab(count, index, b.slots, count);
                layoutStable &= first >= 0 && first + b.slots <= count && first <= index &&
                                index < first + b.slots && FirstVisibleTab(count, index, b.slots, first) == first;
                auto parts = CalculateTabParts({0, 0, b.itemWidth, b.itemHeight}, dpi, true);
                const POINT center{(parts.close.left + parts.close.right) / 2, b.itemHeight / 2};
                close &= parts.title.left < parts.title.right && parts.title.right <= parts.close.left &&
                         parts.close.right <= b.itemWidth && PtInRect(&parts.close, center);
            }
        }
    }
    Check(toolbar, L"多种缩放和窗口宽度下地址栏、按钮互不覆盖");
    Check(drag, L"窄窗口保留标题栏可拖动区和窗口按钮");
    Check(tabs, L"标签溢出时仍保留列表或更多菜单");
    Check(close, L"标签的关闭热区与标题区互不重叠");
    Check(layoutStable, L"切换与缩放后当前标签可见且不会重复滚动");
    Check(CalculateBrowserLayout(599, 120, 5).compact && !CalculateBrowserLayout(600, 120, 5).compact,
          L"125% 缩放下正确选择紧凑工具栏");
    Check(FirstVisibleTab(100, 99, 4, 0) == 96 && FirstVisibleTab(5, 0, 4, 1) == 0 &&
          FirstVisibleTab(5, 4, 0, 1) == 0, L"标签首尾和极窄窗口");
}

void TestTabSelectionRects() {
    using namespace xiaochuang;
    const TabSelectionRects fixed{{0, 2, 120, 29}, {360, 2, 480, 29}};
    auto shifted = fixed;
    OffsetRect(&shifted.previous, -120, 0);
    auto scaled = fixed;
    scaled.next.bottom++;
    Check(fixed.Stable(fixed) && !fixed.Stable(shifted) && !fixed.Stable(scaled),
          L"原生标签选中时发生位移或高度改变，回退为整栏刷新");
    const TabSelectionRects missing{fixed.previous, {}};
    Check(!missing.Stable(missing) && !fixed.Stable({}) && !TabSelectionRects{}.Stable({}),
          L"标签矩形缺失或无效时不跳过整栏刷新");
}

void TestClientResize() {
    using namespace xiaochuang;
    bool empty = true, narrow = true, full = true, content = true, solid = true;
    int steps = 0;
    for (const UINT dpi : {96u, 108u, 120u, 144u, 168u, 192u, 216u, 240u, 288u, 384u}) {
        const auto px = [dpi](int v) { return MulDiv(v, dpi, 96); };
        const int height = px(32) + px(36);
        for (int width = px(160); width <= px(1280); ++width) {
            ++steps;
            const auto before = CalculateBrowserLayout(width - 1, dpi, 9);
            const auto next = CalculateBrowserLayout(width, dpi, 9);
            const auto same = BrowserFrameDamage(next, next, dpi, dpi, width);
            const auto damage = BrowserFrameDamage(before, next, dpi, dpi, width);
            const auto init = BrowserFrameDamage({}, next, 0, dpi, width);
            const auto scale = BrowserFrameDamage(before, next, dpi + 1, dpi, width);
            const RECT entire{0, 0, width, height};
            empty &= IsRectEmpty(&same) != FALSE;
            full &= EqualRect(&init, &entire) && EqualRect(&scale, &entire);
            if (before.compact != next.compact) full &= EqualRect(&damage, &entire) != FALSE;
            else if (next.addressFrame.right != before.addressFrame.right) {
                narrow &= damage.left <= before.addressFrame.right - px(8) &&
                          damage.right == next.addressFrame.right &&
                          damage.right - damage.left <= px(13) + 1 &&
                          damage.top == next.addressFrame.top && damage.bottom == next.addressFrame.bottom;
            }

            const int border = px(kResizeBorderDip);
            const RECT client{0, 0, width, px(720)};
            const auto page = BrowserContentBounds(client, false, border, height);
            const auto maximized = BrowserContentBounds(client, false, 0, height);
            const auto immersive = BrowserContentBounds(client, true, border, height);
            content &= page.left == border && page.top == height && page.right == width - border &&
                       page.bottom == client.bottom - border && maximized.left == 0 &&
                       maximized.right == width && maximized.top == height &&
                       maximized.bottom == client.bottom && EqualRect(&immersive, &client);
        }
        for (int n = 0; n <= height; ++n) {
            const auto page = BrowserContentBounds({0, 0, n, n}, false, px(7), height);
            solid &= page.left >= 0 && page.left <= page.right && page.right <= n &&
                     page.top <= page.bottom && page.bottom <= n && IsRectEmpty(&page);
        }
    }
    Check(empty, L"仅高度变化不请求重画工具栏");
    Check(narrow, L"逐像素缩放只补画地址栏移动端的圆角及抗锯齿边");
    Check(full, L"首帧、跨缩放比例和紧凑布局切换完整更新工具栏");
    Check(content, L"网页立即匹配目标窗口模式，保留普通窗口拖动边缘");
    Check(solid, L"瞬时极小尺寸不会产生反向或超出客户区的网页区域");
    const auto compact = CalculateBrowserLayout(479, 96, 12);
    const auto wide = CalculateBrowserLayout(480, 96, 12);
    constexpr UINT base = SWP_NOACTIVATE | SWP_NOZORDER;
    constexpr UINT hide = base | SWP_HIDEWINDOW | SWP_NOSIZE | SWP_NOMOVE;
    Check(PlacementFlags(wide.settings, compact.settings, true) == hide &&
          PlacementFlags(compact.more, wide.more, true) == hide &&
          PlacementFlags(wide.list, compact.list, true) == hide,
          L"收起的工具栏按钮原地隐藏，不移至左上角遮挡标签");
    Check(PlacementFlags(compact.settings, wide.settings, true) == (base | SWP_SHOWWINDOW) &&
          PlacementFlags(wide.more, compact.more, true) == (base | SWP_SHOWWINDOW) &&
          PlacementFlags(wide.list, wide.list, true, true) == (base | SWP_SHOWWINDOW),
          L"展开工具栏或退出沉浸时在定位的同一批操作中显示按钮");
    const RECT slider{180, 400, 505, 430};
    Check(PlacementFlags(slider, {}, true) == hide &&
          PlacementFlags({}, slider, true) == (base | SWP_SHOWWINDOW) &&
          PlacementFlags({}, {}, true, true) == hide &&
          (PlacementFlags(slider, {}) & (SWP_SHOWWINDOW | SWP_HIDEWINDOW)) == 0,
          L"仅显式指定的可折叠控件随空区域隐藏，恢复后可以重新定位");
    std::cout << "toolbar_resize steps=" << steps << std::endl;
}

void TestBrowserBounds() {
    using namespace xiaochuang;
    const RECT a{7, 68, 607, 390}, b{7, 68, 630, 410}, c{7, 68, 735, 420};
    BrowserBounds bounds;
    std::vector<LONG> sent;
    const auto save = [&](const RECT& r) { sent.push_back(r.right); return true; };
    bounds.Update({}, save);
    bounds.Update(a, save);
    bounds.Update(a, save);
    Check(sent == std::vector<LONG>{607}, L"网页空区域和相同尺寸不会重复提交");

    sent.clear();
    bounds.Update(b, [&](const RECT& r) {
        save(r);
        if (EqualRect(&r, &b)) {
            bounds.Update({7, 68, 660, 410}, save);
            bounds.Update(c, save);
        }
        return true;
    });
    bounds.Update(c, save);
    Check(sent == std::vector<LONG>{630, 735}, L"更新尺寸时的嵌套缩放按最后一次请求收尾");

    sent.clear();
    bounds.Update(a, [&](const RECT& r) {
        save(r);
        if (sent.size() == 1) bounds.Update(c, save);
        return true;
    });
    Check(sent == std::vector<LONG>{607, 735}, L"快速拉回原宽度也会提交，不能与上一次缓存混淆");

    sent.clear();
    bounds.Update(a, [&](const RECT& r) {
        save(r);
        if (sent.size() == 1) {
            bounds.Update(b, save);
            bounds.Reset();
            bounds.Update(a, save);
        }
        return true;
    });
    bounds.Update(a, save);
    Check(sent == std::vector<LONG>{607, 607}, L"更换网页控制器时清空旧队列，新控制器即使相同尺寸也需更新");

    sent.clear();
    bounds.Update(b, [&](const RECT& r) {
        save(r);
        if (sent.size() < 4) bounds.Update(b, save);
        return false;
    });
    bounds.Update(b, save);
    bounds.Update(b, save);
    Check(sent == std::vector<LONG>{630, 630}, L"尺寸请求失败不原地循环，下次布局仍能重试");
}

void TestControllerUpdates() {
    using namespace xiaochuang;
    BrowserVisibility visibility;
    std::vector<bool> writes;
    const auto record = [&](bool state) { writes.push_back(state); return true; };
    visibility.Update(true, record);
    visibility.Update(true, record);
    visibility.Update(false, [&](bool desired) {
        if (!desired) visibility.Update(true, record);
        return record(desired);
    });
    visibility.Update(true, record);
    Check(writes == std::vector<bool>{true, false, true}, L"隐藏提交中发生恢复，最终可见性与最新窗口状态一致");
    writes.clear();
    visibility.Update(false, [&](bool desired) {
        visibility.Update(true, record);
        visibility.Update(false, record);
        return record(desired);
    });
    Check(writes == std::vector<bool>{false}, L"多次同步嵌套消息只保留最后一次意图");
    writes.clear();
    visibility.Update(true, [&](bool desired) {
        if (writes.empty()) {
            visibility.Reset();
            visibility.Update(true, record);
        }
        return record(desired);
    });
    Check(writes == std::vector<bool>{true, true}, L"控制器更换后旧的可见状态不污染新视图");
    writes.clear();
    visibility.Update(false, [&](bool value) { record(value); return false; });
    visibility.Update(true, record);
    Check(writes == std::vector<bool>{false, true}, L"隐藏提交失败后不复用旧的显示缓存");

    // Simulate dispatching one new state during every controller call.
    // No COM feedback cycle may hold the UI thread until the input stops.
    BrowserVisibility alternating;
    int burst = 0;
    const bool settled = alternating.Update(false, [&](bool value) {
        if (++burst < 512) alternating.Update(!value, record);
        return true;
    });
    std::wcout << L"visibility_reentrant_writes=" << burst << L'\n';
    Check(!settled && burst > 1 && burst <= 8, L"持续嵌套显隐写入时及时把控制权交还给窗口消息循环");

    writes.clear();
    ControllerRetry retry;
    const bool rescheduled = retry.Failed(0) == 50 && retry.Consume(50);
    Check(rescheduled && alternating.Update(true, record) && alternating.Update(true, record) &&
          writes == std::vector<bool>{true}, L"让出消息循环后读取当前状态，不再提交被覆盖的旧请求");
    retry.Reset();
    Check(retry.Failed(1000) == 50 && retry.Failed(1010) == 0 && !retry.Consume(1049) &&
          retry.Consume(1050) && !retry.Consume(1050), L"连续尺寸失败合并，不延长已安排的重试");
    Check(retry.Failed(1050) == 200 && retry.Consume(1250) &&
          retry.Failed(1250) == 800 && retry.Consume(2050) &&
          retry.Failed(2050) == 0 && !retry.Consume(9000), L"连续失败最多自动重试三次，不轮询");
    retry.Reset();
    Check(retry.Failed(10000) == 50 && retry.Reset() && !retry.Consume(10050) &&
          retry.Failed(10060) == 50 && !retry.Consume(10070) && retry.Consume(10110),
          L"成功、最小化或关闭后不消费陈旧定时器");
    BrowserBounds bounds;
    const RECT original{7, 68, 640, 360}, latest{7, 68, 940, 480};
    std::vector<LONG> sent;
    retry.Reset();
    const auto send = [&](const RECT& r) {
        sent.push_back(r.right);
        if (sent.size() == 1) { retry.Failed(10); return false; }
        retry.Reset();
        return true;
    };
    bounds.Update(original, send);
    if (retry.Consume(60)) bounds.Update(latest, send);
    for (int i = 0; i < 1000; ++i) bounds.Update(latest, send);
    Check(sent == std::vector<LONG>{640, 940}, L"重试重读当前尺寸，成功后同尺寸不重复提交");
}

void TestSettingsViewport() {
    using namespace xiaochuang;
    SettingsGap fade{540, 608, true};
    Check(fade.Position(530) == 530 && fade.Position(550) == 540 &&
          fade.Position(608) == 540 && fade.Position(1000) == 932,
          L"圆孔模式下折叠透明度控件空行，后面的分区同步上移");
    fade.folded = false;
    Check(fade.Position(540) == 540 && fade.Position(608) == 608 && fade.Position(1000) == 1000,
          L"切回整体透明后恢复原始坐标，无累积偏移");
    SettingsViewport viewport{500, 50, 1500, 0};
    Check(viewport.Page() == 450 && viewport.Clamp(-1) == 0 && viewport.Clamp(2000) == 1050,
          L"设置页扣除固定导航区后可以滚动到底部");
    Check(viewport.Reveal(430, 475, 10) == 35, L"键盘焦点自动露出视口外的输入框");
    viewport.scroll = 400;
    Check(viewport.Reveal(415, 450, 10) == 400 && viewport.Reveal(380, 402, 10) == 370,
          L"已显示的设置项保持不动，上方控件滚动到可见位置");
    for (int i = 0; i < 8; ++i) viewport.scroll = viewport.Wheel(-15, 75);
    Check(viewport.scroll == 475 && viewport.wheelRemainder == 0, L"高精度触控板增量不丢失且不放大");
    viewport.height = 2000;
    Check(viewport.Clamp(viewport.scroll) == 0 && viewport.Wheel(-120, 75) == 0,
          L"窗口扩大后不再残留无效滚动位置");
    Check(ParseSettingNumber(L"  012  ", 42) == 12 && ParseSettingNumber(L"-8", 0) == -8,
          L"数字框兼容前后空格和旧版十进制输入");
    Check(ParseSettingNumber(L"100ms", 42) == 42 && ParseSettingNumber(L"", 42) == 42 &&
          ParseSettingNumber(L"99999999999999", 42) == 42, L"数字框拒绝混杂输入、空值和溢出");
}

void TestSettingsScrolling() {
    using namespace xiaochuang;
    SettingsViewport view{500, 50, 1800, 400};
    SettingsWheel wheel;
    view.scroll = wheel.Request(view, -120, 72, true, 100);
    Check(wheel.active && view.scroll > 400 && view.scroll < 472 && wheel.target == 472,
          L"普通滚轮立即移动并按系统行数确定终点");
    bool monotonic = true;
    for (auto now : {106, 119, 134, 162, 191, 196}) {
        const int pos = wheel.Tick(view.scroll, now);
        monotonic &= pos >= view.scroll && pos <= 472;
        view.scroll = pos;
    }
    Check(monotonic && !wheel.active && view.scroll == 472, L"滚动没有回跳、越界或到终点后的多余帧");
    for (int n = 0; n < 4; ++n) view.scroll = wheel.Request(view, -120, 72, true, 200 + n * 8);
    Check(wheel.active && wheel.target == 760, L"连续滚轮合并到同一终点，不丢步");
    const int beforeReverse = view.scroll;
    view.scroll = wheel.Request(view, 120, 72, true, 243);
    Check(view.scroll < beforeReverse && wheel.target == beforeReverse - 72,
          L"反向滚动从屏幕当前位置起步，不再追赶旧目标");
    const int expected = wheel.target;
    view.scroll = wheel.Tick(view.scroll, 1200);
    Check(!wheel.active && view.scroll == expected, L"计时消息延迟只跳到目标，不补画过期帧");
    view.scroll = wheel.Request(view, 120, 72, false, 1201);
    Check(view.scroll == expected - 72 && !wheel.active, L"系统关闭动画时不启动滚动计时");
    view.scroll = 100;
    for (int i = 0; i < 24; ++i) view.scroll = wheel.Request(view, -5, 77, true, 1300 + i);
    Check(!wheel.active && view.scroll == 177 && view.wheelRemainder == 0, L"高精度设备直接滚动，保留不足一像素的增量");
    view.scroll = wheel.Request(view, -120, 72, true, 1450);
    Check(wheel.active, L"精细输入结束后重新开始普通滚轮动画");
    wheel.Cancel();
    view.scroll = 510;
    Check(wheel.Tick(view.scroll, 1550) == 510, L"跳转分组、拖动滑块或关闭后丢弃旧计时消息");
    view.scroll = wheel.Request(view, -120, view.Page(), false, 1600);
    Check(!wheel.active && view.scroll == 960 && wheel.Request(view, -120, 0, true, 1610) == 960,
          L"整页滚动和系统禁用滚动选项保留");
    view.scroll = 1348;
    view.scroll = wheel.Request(view, -120, 72, true, 1700);
    Check(wheel.Tick(view.scroll, 1810) == view.Clamp(view.content) && !wheel.active,
          L"底部截断时动画及时结束");

    view.scroll = 0;
    view.Wheel(+1, 80);
    Check(view.wheelRemainder == 0 && view.Wheel(-2, 80) == 1,
          L"顶部的小幅反向滚动不会抵消下一次向下的触控板增量");
    view.scroll = view.Clamp(view.content);
    view.Wheel(-1, 80);
    Check(view.wheelRemainder == 0 && view.Wheel(2, 80) == view.scroll - 1,
          L"底部不累积向下的滚动余量");

    // A high-resolution stream can arrive while the last detent is still
    // animating. Its first delta must be measured from the visible row.
    view = SettingsViewport{500, 50, 1800, 400};
    view.scroll = wheel.Request(view, -120, 72, true, 2000);
    const int shown = view.scroll;
    view.scroll = wheel.Request(view, -5, 72, true, 2001);
    std::cout << "wheel_takeover shown=" << shown << " step=" << view.scroll - shown << " expected=3\n";
    Check(!wheel.active && view.scroll == shown + 3 && wheel.Tick(view.scroll, 2200) == view.scroll,
          L"高精度滚动从画面当前位置接管，不跳至上一滚轮刻度的终点");
    for (int i = 1; i < 24; ++i) view.scroll = wheel.Request(view, -5, 72, true, 2210 + i);
    Check(view.scroll == shown + 72 && view.wheelRemainder == 0, L"高精度接管后的整段位移不夹带上次动画余量");

    bool exact = true;
    int sequences = 0;
    for (int pixels : {17, 24, 72, 77, 130, 216}) {
        for (int start : {0, 10, 400, 1300, 1350}) {
            for (int first : {-120, 120}) {
                for (int precision : {-60, -15, -5, -1, 1, 5, 15, 60}) {
                    SettingsViewport sample{500, 50, 1800, start};
                    SettingsWheel motion;
                    sample.scroll = motion.Request(sample, first, pixels, true, 100);
                    auto reference = sample;
                    for (int n = 0; n < 120; ++n) {
                        reference.scroll = reference.Wheel(precision, pixels);
                        sample.scroll = motion.Request(sample, precision, pixels, true, 102 + n);
                        exact &= !motion.active && sample.scroll == reference.scroll &&
                                 sample.wheelRemainder == reference.wheelRemainder;
                    }
                    ++sequences;
                }
            }
        }
    }
    std::cout << "wheel_takeover_sequences=" << sequences << '\n';
    Check(exact, L"不同缩放和方向下的精细滚动接管与直接输入逐步一致");
    view.scroll = 400;
    view.scroll = wheel.Request(view, -120, 72, true, 2400);
    const int beforePage = view.scroll;
    view.scroll = wheel.Request(view, -120, view.Page(), false, 2401);
    Check(!wheel.active && view.scroll == beforePage + view.Page(), L"按页滚动不会叠加上一帧未完成的距离");
}

void TestSettingsWheelBursts() {
    using namespace xiaochuang;
    // A precision gesture may include a delta of exactly one detent.
    // Easing just that packet loses most of it at the next fractional step.
    {
        SettingsViewport pad{500, 50, 1800, 400};
        SettingsWheel gesture;
        for (int delta : {-5, -120, -5})
            pad.scroll = gesture.Request(pad, delta, 72, true, 2300);
        std::cout << "wheel_mixed_delta_px=" << pad.scroll - 400 << " expected=78" << std::endl;
        Check(!gesture.active && pad.scroll == 478, L"精细滚动中夹带的整格增量不被下一条消息截断");
        bool direct = true;
        for (int pixels : {24, 77, 144, 216}) {
            for (int sign : {-1, 1}) {
                SettingsViewport trace{450, 50, 2000, 750};
                auto reference = trace;
                SettingsWheel tracker;
                ULONGLONG when = 0;
                for (int d : {1, 15, 120, 240, 90, -120, -5, -240, -120, -32}) {
                    when += 8;
                    trace.scroll = tracker.Request(trace, sign * d, pixels, true, when);
                    reference.scroll = reference.Wheel(sign * d, pixels);
                    direct &= !tracker.active && trace.scroll == reference.scroll &&
                              trace.wheelRemainder == reference.wheelRemainder;
                }
            }
        }
        Check(direct, L"精细滚动跨方向和缩放切换时，整格与小增量均按设备位移处理");
        const int start = pad.scroll;
        pad.scroll = gesture.Request(pad, -120, 72, true, 2450);
        Check(gesture.active && pad.scroll > start && pad.scroll < start + 72,
              L"精细滚动停下后普通滚轮仍有动画");
        pad.scroll = gesture.Request(pad, 5, 72, true, 2451);
        gesture.Cancel();
        pad.scroll = gesture.Request(pad, -120, 72, true, 2452);
        Check(gesture.active, L"主动取消滚动时清除上次精细输入状态");
    }

    // Synthetic wheel timestamps. Count changes of the sheet position, not
    // display frames. Six detents span more than two short viewports.
    {
        SettingsViewport shortView{230, 50, 1800, 400};
        SettingsWheel burst;
        int changes = 0, largest = 0;
        for (int i = 0; i < 6; ++i) {
            const auto old = shortView.scroll;
            shortView.scroll = burst.Request(shortView, -120, 72, true, 3000 + i);
            if (shortView.scroll != old) ++changes;
            largest = std::max(largest, shortView.scroll - old);
        }
        std::cout << "wheel_burst_changes=" << changes << " max_input_step_px=" << largest
                  << " shown=" << shortView.scroll << " target=" << burst.target << std::endl;
        Check(changes == 1 && shortView.scroll > 400 && shortView.scroll < 472,
              L"快速连滚合并同一帧内的移动，第一格有即时反馈");
        Check(burst.active && burst.target == 832 && largest < shortView.Page(),
              L"累计滚动距离超过一页时仍保留动画，终点不丢步");
        bool smoothBurst = true;
        for (int i = 16; i <= 112; i += 16) {
            const int step = burst.Tick(shortView.scroll, 3000 + i) - shortView.scroll;
            smoothBurst &= step >= 0 && step < shortView.Page();
            shortView.scroll += step;
        }
        Check(smoothBurst && !burst.active && shortView.scroll == 832,
              L"短窗口连滚逐步到达目标，停止后不补画");
        shortView.scroll = burst.Request(shortView, 480, 72, true, 3200);
        Check(burst.active && burst.target == 544 && shortView.scroll > 544 && shortView.scroll < 832,
              L"一条消息包含多格时也不直接跳屏");
        const int visible = shortView.scroll;
        shortView.scroll = burst.Request(shortView, -120, 72, true, 3201);
        Check(shortView.scroll > visible && burst.target == visible + 72,
              L"反向输入立即生效，不受同方向合并限制");
    }

    // Input can outrun WM_TIMER. Deliver the same total distance using
    // different message packing, directions, viewport heights and timings.
    bool accurate = true, paced = true;
    int bursts = 0;
    for (int height : {230, 500, 1100}) {
        for (int distance : {24, 72, 144, 216, 480}) {
            for (int delta : {-480, -240, -120, 120, 240, 480}) {
                for (int period : {0, 1, 4, 8, 13, 20, 64, 125}) {
                    SettingsViewport v{height, 50, 4200, 1600};
                    SettingsWheel motion;
                    int destination = v.scroll;
                    int lastMove = -100;
                    const auto advance = [&](int pos, int now) {
                        accurate &= pos == std::clamp(pos, std::min(v.scroll, destination),
                                                       std::max(v.scroll, destination));
                        if (pos != v.scroll) {
                            paced &= now - lastMove >= 8;
                            lastMove = now;
                        }
                        v.scroll = pos;
                    };
                    int time = 0;
                    for (int n = 0; n < 12; ++n) {
                        time = n * period;
                        destination = v.Clamp(destination - delta / WHEEL_DELTA * distance);
                        advance(motion.Request(v, delta, distance, true, time), time);
                        if (n == 0) accurate &= v.scroll != 1600;
                        for (int tick = 12; tick < period && tick < 96; tick += 12)
                            advance(motion.Tick(v.scroll, time + tick), time + tick);
                    }
                    advance(motion.Tick(v.scroll, time + 96), time + 96);
                    accurate &= !motion.active && v.scroll == destination;
                    ++bursts;
                }
            }
        }
    }
    std::cout << "wheel_burst_sequences=" << bursts << std::endl;
    Check(accurate, L"密集、稀疏和合并的滚轮消息均按系统行数到达目标，不回跳或越界");
    Check(paced, L"同向滚轮和计时器共用移动间隔，到达边界后不重复移动");
}

void TestSettingsResizing() {
    using namespace xiaochuang;
    SettingsViewport view{500, 50, 1800};
    SettingsScrollAnchor anchor;
    const int end = view.Clamp(view.content);
    anchor.Resolve(view, 96, end, false);
    view.height -= 100;
    Check(anchor.Resolve(view, 96, end, true) == end + 100, L"位于最后一行时缩短窗口仍能看到底部");
    anchor.Resolve(view, 96, 420, false);
    view.height = view.content + 100;
    const int fit = anchor.Resolve(view, 96, 420, true);
    view.height = 500;
    Check(fit == 0 && anchor.Resolve(view, 96, fit, true) == 420,
          L"临时放大至无需滚动后还原，保留此前的阅读位置");
    anchor.Resolve(view, 120, 200, false);
    Check(anchor.Resolve(view, 240, 200, true) == 400, L"手动滚动或跳转分组后使用新位置换算 DPI");

    // The Performance and Log links can both be clamped to the last
    // viewport. Making the window shorter should reveal the chosen heading.
    {
        SettingsViewport page{670, 50, 1800};
        SettingsScrollAnchor jump;
        const int clamped = jump.Resolve(page, 96, 1400, false, 3);
        page.height = 270;
        const int restored = jump.Resolve(page, 96, clamped, true);
        std::cout << "settings_jump_clamped=" << clamped << " restored=" << restored
                  << " expected=1400" << std::endl;
        Check(clamped == 1180 && restored == 1400 && jump.section == 3,
              L"跳转分组后缩短设置窗口，恢复被底部截断的分组位置");
        page.height = 670;
        const int log = jump.Resolve(page, 96, 1590, false, 4);
        const int perf = jump.Resolve(page, 96, 1400, false, 3);
        page = {405, 75, 2700};
        Check(log == perf && jump.section == 3 && jump.Resolve(page, 144, perf, true) == 2100,
              L"两组跳转落在同一屏时，跨 DPI 后仍跟随最后点击的组");
        const int bottom = jump.Resolve(page, 144, page.content, false);
        page.height -= 90;
        Check(jump.section == -1 && jump.Resolve(page, 144, bottom, true) == bottom + 90,
              L"手动滚到底部后取消分组定位，恢复底部跟随");
        page.height = 3000;
        const int fitAll = jump.Resolve(page, 144, 1050, false, 2);
        page.height = 800;
        Check(!fitAll && jump.Resolve(page, 144, fitAll, true) == 1050 && jump.section == 2,
              L"一屏显示所有设置时点击分组，缩小窗口后仍能找到该组");
        const auto layout = CalculateSettingsLayout(1100, page, 144, false);
        Check(layout.MatchesViewport(1100, 800, 144, false) &&
              !layout.MatchesViewport(1099, 800, 144, false) &&
              !layout.MatchesViewport(1100, 799, 144, false) &&
              !layout.MatchesViewport(1100, 800, 120, false) &&
              !layout.MatchesViewport(1100, 800, 144, true) &&
              !SettingsLayout{}.MatchesViewport(0, 0, 0, false),
              L"只跳过尺寸、缩放和折叠状态均未变化的重复布局");
    }

    int trips = 0, oldError = 0, newError = 0;
    for (const UINT monitor : {96u, 120u, 144u, 168u, 192u, 240u}) {
        const auto low = SettingsDpi(MulDiv(505, monitor, 96), monitor);
        for (int position = 0; position < static_cast<int>(monitor) * 10; ++position) {
            SettingsViewport v{MulDiv(510, monitor, 96), 0, MulDiv(1800, monitor, 96)};
            int before = position;
            int after = anchor.Resolve(v, monitor, position, false);
            UINT last = monitor;
            const auto step = [&](UINT dpi) {
                v.header = MulDiv(50, dpi, 96);
                v.content = MulDiv(1800, dpi, 96);
                before = v.Clamp(MulDiv(before, dpi, last));
                after = anchor.Resolve(v, dpi, after, true);
                last = dpi;
            };
            for (UINT dpi = monitor; dpi > low; --dpi) step(dpi - 1);
            for (UINT dpi = low; dpi < monitor; ++dpi) step(dpi + 1);
            oldError = std::max(oldError, std::abs(before - position));
            newError = std::max(newError, std::abs(after - position));
            ++trips;
        }
    }
    std::cout << "settings_scale_roundtrips=" << trips << " max_drift_px_before=" << oldError
              << " after=" << newError << std::endl;
    Check(oldError > 0 && newError == 0, L"反复缩窄再拉宽设置窗口不累积位置取整误差");

    bool geometry = true, smooth = true, resize = true, folded = true;
    int steps = 0, sheetMoves = 0, controlLayouts = 0;
    for (const UINT monitor : {96u, 120u, 144u, 168u, 192u, 240u}) {
        const auto px = [monitor](int dip) { return MulDiv(dip, monitor, 96); };
        for (const int width : {px(505), px(690), px(940)}) {
            const auto dpi = SettingsDpi(width, monitor);
            const auto s = [dpi](int dip) { return MulDiv(dip, dpi, 96); };
            SettingsViewport v{px(512), s(50), s(1550)};
            auto old = CalculateSettingsLayout(width, v, dpi, false);
            const int bottom = v.Clamp(v.content);
            for (int i = 1; i <= 320; ++i) {
                v.scroll = MulDiv(i, bottom, 320);
                const auto next = old.Scrolled(v);
                const auto fresh = CalculateSettingsLayout(width, v, dpi, false);
                geometry &= EqualRect(&next.sheet, &fresh.sheet) != FALSE;
                ++steps;
                if (old.NeedsControlLayout(next)) ++controlLayouts;
                if (!EqualRect(&old.sheet, &next.sheet)) ++sheetMoves;
                geometry &= next.sheet.top == -v.scroll && next.sheet.bottom >= v.Page() &&
                            next.viewport.top == next.header.bottom && next.viewport.bottom == v.height &&
                            next.sheet.left >= 0 && next.links.back().right <= width;
                smooth &= EqualRect(&next.header, &old.header) && EqualRect(&next.viewport, &old.viewport) &&
                    (PlacementFlags(old.sheet, next.sheet) & SWP_NOSIZE) != 0;
                for (size_t j = 0; j < old.links.size(); ++j)
                    smooth &= EqualRect(&old.links[j], &next.links[j]) != FALSE;
                old = next;
            }
            geometry &= old.sheet.bottom == v.Page();
            ++v.height;
            v.scroll = v.Clamp(v.scroll);
            const auto taller = CalculateSettingsLayout(width, v, dpi, false);
            resize &= !old.NeedsControlLayout(taller) && taller.sheet.bottom == v.Page() &&
                      (PlacementFlags(old.viewport, taller.viewport) & SWP_NOMOVE) != 0;
            const SettingsGap gap{512, 584, true};
            const RECT base{120, 720, 420, 750};
            const auto r = SettingsControlBounds(base, gap, 96, dpi, false);
            const auto combo = SettingsControlBounds(base, gap, 96, dpi, true);
            folded &= taller.NeedsControlLayout(CalculateSettingsLayout(width, v, dpi, true)) &&
                      r.top == s(648) && r.bottom - r.top == s(30) && combo.bottom - combo.top == s(220);
        }
    }
    Check(geometry && smooth && sheetMoves == steps && !controlLayouts, L"每步只移动设置内容，导航、裁剪区与各行坐标不变");
    Check(resize && folded, L"只改高度不重排控件，折叠和缩放仍按原始行定位");
    std::cout << "settings_scrolling steps=" << steps << " sheet_moves=" << sheetMoves
              << " row_layouts=" << controlLayouts << std::endl;
}

std::filesystem::path SelectionTestDir(DWORD pid) {
    return std::filesystem::temp_directory_path() / (L"XcSelection-" + std::to_wstring(pid));
}

enum class KillPoint { BeforeSave, Writing, BeforeRetryNotification };

int SelectionCrashChild(KillPoint point) {
    using namespace xiaochuang;
    const auto dir = SelectionTestDir(GetCurrentProcessId());
    if (!std::filesystem::create_directory(dir)) return 1;
    AppState model;
    model.tabs = {{L"A", L"https://example.org/a"}, {L"B", L"https://example.org/b"},
                  {L"C", L"https://example.org/c"}};
    ConfigStore store(dir / L"config.ini");
    SessionWriter writer(store);
    if (!writer.Open(model) || !writer.SaveNow(model)) return 2;
    if (point == KillPoint::BeforeRetryNotification) {
        // A previous selection belongs to the three-tab list. Kill the
        // process after the two-tab replacement, before consuming its result.
        if (!writer.Remember(1)) return 6; // B is active.
        model.tabs.erase(model.tabs.begin());
        model.currentTabIndex = 0; // Closing A shifts B to position zero.
        HANDLE lock = CreateFileW(store.Path().c_str(), GENERIC_READ, 0, nullptr,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (lock == INVALID_HANDLE_VALUE) return 7;
        const bool blocked = !writer.SaveNow(model);
        CloseHandle(lock);
        if (!blocked || !writer.Submit(model, nullptr, 0)) return 8;
        const auto end = GetTickCount64() + 5000;
        while (writer.Busy() && GetTickCount64() < end) Sleep(1);
        if (writer.Busy()) return 9;
    } else if (point == KillPoint::Writing) {
        model.currentTabIndex = 1;
        model.tabs[0].url += L"/changed";
        if (!writer.Remember(1) || !writer.Submit(model, nullptr, 0)) return 3;
    }
    if (point != KillPoint::BeforeRetryNotification && !writer.Remember(2)) return 4;
    model.session.normalRect = {-1640, -40, -640, 660};
    model.session.maximized = point == KillPoint::BeforeRetryNotification;
    model.settings.autoHideOpacityPercent = 42;
    if (!writer.RememberWindow(model.session.normalRect, model.session.maximized,
                               model.settings.autoHideOpacityPercent)) return 10;
    // No destructors, timer, flush or WM_DESTROY.
    TerminateProcess(GetCurrentProcess(), 73);
    return 5;
}

void TestWindowRecovery() {
    using namespace xiaochuang;
    namespace fs = std::filesystem;
    const auto root = fs::temp_directory_path() / (L"XcWindowRecovery-" +
        std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    if (!fs::create_directory(root)) { Check(false, L"创建窗口恢复测试目录"); return; }
    const auto file = root / L"config.ini";
    const auto record = root / L"config.ini.window";
    ConfigStore store(file);
    AppState state;
    state.tabs = {{L"A", L"https://example.org/window"}};
    const RECT first{40, 60, 740, 580}, second{-1400, -200, -640, 380};
    const auto bytes = [](const fs::path& path) {
        std::ifstream f(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(f), {});
    };
    {
        SessionWriter writer(store);
        Check(writer.Open(state) && writer.HasWindowRecord() && writer.SaveNow(state),
              L"新目录初始化窗口恢复记录");
        const auto initial = bytes(file);
        bool valid = true;
        for (int i = 0; i < 10000; ++i) valid &= writer.RememberWindow(first, false, i % 101);
        Check(valid && bytes(file) == initial && fs::file_size(record) == 96 &&
              fs::file_size(root / L"config.ini.selection") == 32,
              L"一万次滑块输入不会直接重写整份配置，原选中记录格式不变");
        Check(!writer.RememberWindow({0, 0, 0, 0}, true, 10) &&
              !writer.RememberWindow({LONG_MIN, 0, LONG_MAX, 500}, false, 50) &&
              !writer.RememberWindow(second, true, 101), L"拒绝越界坐标、空区域与异常透明度");
    }
    {
        SessionWriter writer(store);
        Check(store.Load(state) && writer.Open(state) && EqualRect(&first, &state.session.normalRect) &&
              state.settings.autoHideOpacityPercent == 0, L"最后一笔有效透明度为零时仍能恢复");
        Check(writer.Submit(state, nullptr, 0) && writer.RememberWindow(second, true, 37) &&
              writer.Complete(1).value_or(false), L"旧快照写盘期间提交新状态");
    }
    for (int pass = 0; pass < 2; ++pass) {
        SessionWriter writer(store);
        Check(store.Load(state) && EqualRect(&first, &state.session.normalRect) &&
              writer.Open(state) && EqualRect(&second, &state.session.normalRect) &&
              state.session.maximized && state.settings.autoHideOpacityPercent == 37,
              L"旧快照完成后保留新位置，重复异常退出仍能恢复");
        if (pass) Check(writer.SaveNow(state), L"正常保存回写已恢复的窗口状态");
    }
    {
        SessionWriter writer(store);
        Check(store.Load(state) && EqualRect(&second, &state.session.normalRect) &&
              state.session.maximized && state.settings.autoHideOpacityPercent == 37 &&
              writer.Open(state) && writer.RememberWindow(first, false, 40),
              L"完整配置能独立恢复负坐标和最大化状态");
    }
    state.settings.autoHideOpacityPercent = 61;
    Check(store.Save(state, second, true), L"模拟在应用外手动调整透明度");
    {
        SessionWriter writer(store);
        Check(store.Load(state) && writer.Open(state) && EqualRect(&second, &state.session.normalRect) &&
              state.settings.autoHideOpacityPercent == 61, L"外部改动优先于陈旧的恢复记录");
        writer.RememberWindow(first, false, 30);
    }
    {
        auto data = bytes(record);
        if (data.size() == 96) {
            data[63] ^= 0x40;
            data[95] ^= 0x40;
            std::ofstream(record, std::ios::binary | std::ios::trunc).write(data.data(), 96);
        }
        SessionWriter writer(store);
        Check(store.Load(state) && writer.Open(state) && state.settings.autoHideOpacityPercent == 61 &&
              EqualRect(&second, &state.session.normalRect), L"损坏的窗口记录不会覆盖有效配置");
    }
    {
        std::ofstream(record, std::ios::binary | std::ios::trunc) << "unrelated";
        SessionWriter writer(store);
        Check(store.Load(state) && writer.Open(state) && !writer.HasWindowRecord() &&
              writer.Remember(0) && writer.SaveNow(state) && bytes(record) == "unrelated",
              L"同名陌生文件不被覆盖，保留标签恢复与配置保存");
    }
    fs::remove_all(root);
}

void TestSaveNotification() {
    using namespace xiaochuang;
    namespace fs = std::filesystem;
    // HWND_MESSAGE has no visual surface, desktop position, focus or input.
    constexpr UINT message = WM_APP + 85;
    const HWND sink = CreateWindowExW(0, L"static", L"", 0, 0, 0, 0, 0, HWND_MESSAGE,
                                      nullptr, GetModuleHandleW(nullptr), nullptr);
    Check(sink && !IsWindowVisible(sink), L"使用独立的仅消息窗口验证保存回调");
    if (!sink) return;
    const auto dir = fs::temp_directory_path() / (L"XcNotify-" + std::to_wstring(GetCurrentProcessId()) +
                                                 L"-" + std::to_wstring(GetTickCount64()));
    if (!fs::create_directory(dir)) { DestroyWindow(sink); Check(false, L"创建测试目录"); return; }
    const auto receive = [&]() -> UINT_PTR {
        MSG event{};
        const auto end = GetTickCount64() + 5000;
        do {
            if (PeekMessageW(&event, sink, message, message, PM_REMOVE)) return event.wParam;
            Sleep(1);
        } while (GetTickCount64() < end);
        return 0;
    };
    {
        AppState state;
        state.tabs = {{L"A", L"https://example.org/a"}, {L"B", L"https://example.org/b"}};
        ConfigStore store(dir / L"config.ini");
        SessionWriter writer(store);
        ConfigSaveSchedule schedule;
        Check(writer.Open(state) && writer.SaveNow(state), L"初始化离屏保存测试");
        state.session.normalRect = {100, 200, 980, 750};
        const auto first = state.session.normalRect;
        state.settings.autoHideOpacityPercent = 33;
        Check(writer.Submit(state, sink, message), L"后台提交窗口和滑块快照");
        state.settings.autoHideOpacityPercent = 72;
        state.session.normalRect = {40, 70, 800, 580};
        state.currentTabIndex = 1;
        writer.Remember(1);
        schedule.Defer(true, true);
        auto ticket = receive();
        auto result = writer.Complete(ticket);
        AppState stored;
        Check(ticket && result.value_or(false) && store.Load(stored) &&
              EqualRect(&first, &stored.session.normalRect) && stored.settings.autoHideOpacityPercent == 33 &&
              stored.currentTabIndex == 0, L"真实完成消息对应提交时的独立快照");
        Check(schedule.Finish(result.value_or(false)) == ConfigSaveSchedule::Next::Resubmit &&
              writer.Submit(state, sink, message) && !writer.Complete(ticket).has_value(),
              L"只补交最后的窗口位置、滑块和标签，拒绝旧消息");
        const auto latest = receive();
        Check(latest && latest != ticket && writer.Complete(latest).value_or(false) &&
              store.Load(stored) && EqualRect(&state.session.normalRect, &stored.session.normalRect) &&
              stored.settings.autoHideOpacityPercent == 72 && stored.currentTabIndex == 1,
              L"完成消息返回后磁盘已保存最新状态");
        Check(writer.Submit(state, sink, message), L"提交即将被同步写入替代的快照");
        state.settings.autoHideOpacityPercent = 41;
        Check(writer.SaveNow(state) && !writer.Complete(receive()).has_value() && store.Load(stored) &&
              stored.settings.autoHideOpacityPercent == 41, L"退出前的同步保存不会被队列中的旧消息回滚");
    }
    DestroyWindow(sink);
    fs::remove_all(dir);
}

void TestSelectionPersistence() {
    using namespace xiaochuang;
    namespace fs = std::filesystem;
    for (auto point : {KillPoint::BeforeSave, KillPoint::Writing, KillPoint::BeforeRetryNotification}) {
        wchar_t exe[32768]{};
        GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(std::size(exe)));
        const bool overlap = point == KillPoint::Writing;
        std::wstring cmd = point == KillPoint::BeforeRetryNotification ? L"tests --kill-retry" :
                           overlap ? L"tests --kill-inflight" : L"tests --kill-selection";
        STARTUPINFOW startup{sizeof(startup)};
        PROCESS_INFORMATION child{};
        const bool started = CreateProcessW(exe, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                                           nullptr, nullptr, &startup, &child) != 0;
        Check(started, L"创建独立的无窗口强制退出测试进程");
        if (!started) continue;
        CloseHandle(child.hThread);
        DWORD code = 0;
        if (WaitForSingleObject(child.hProcess, 15000) == WAIT_OBJECT_0) GetExitCodeProcess(child.hProcess, &code);
        CloseHandle(child.hProcess);
        Check(code == 73, L"子进程已在正常保存前终止");
        if (code != 73) continue;
        const auto dir = SelectionTestDir(child.dwProcessId);
        const auto path = dir / L"config.ini";
        ConfigStore store(path);
        AppState restored;
        if (point == KillPoint::BeforeRetryNotification) {
            {
                SessionWriter writer(store);
                Check(store.Load(restored) && restored.currentTabIndex == 0 && restored.tabs.size() == 2 &&
                      writer.Open(restored) && restored.currentTabIndex == 0 &&
                      restored.tabs[0].url == L"https://example.org/b",
                      L"重试写完后通知前终止，不能把旧索引用到新列表上");
                Check(restored.session.maximized && restored.session.normalRect.left == -1640 &&
                      restored.settings.autoHideOpacityPercent == 42, L"重试通知前终止仍恢复最大化和透明度");
            }
            fs::remove_all(dir);
            continue;
        }
        {
            SessionWriter writer(store);
            Check(store.Load(restored) && restored.currentTabIndex != 2 && writer.Open(restored) &&
                  restored.currentTabIndex == 2 && restored.tabs.size() == 3,
                  overlap ? L"后台写入时强制终止后恢复最新位置" : L"计时器触发前强制终止后恢复最新位置");
            const RECT moved{-1640, -40, -640, 660};
            Check(EqualRect(&restored.session.normalRect, &moved) &&
                  restored.settings.autoHideOpacityPercent == 42, L"后台保存完成前终止仍恢复负坐标窗口和最新透明度");
            if (restored.tabs.size() != 3) return;
            restored.currentTabIndex = 1;
            Check(writer.Remember(1) && writer.Submit(restored, nullptr, 0) &&
                  !writer.Complete(0).has_value(), L"后台保存不会错误消费旧完成通知");
            restored.currentTabIndex = 0;
            writer.Remember(0);
            Check(writer.Complete(1).value_or(false), L"后台提交成功");
        }
        {
            SessionWriter writer(store);
            Check(store.Load(restored) && restored.currentTabIndex == 1 && writer.Open(restored) &&
                  restored.currentTabIndex == 0, L"旧写入完成不清除下一次选择");
            Check(writer.Submit(restored, nullptr, 0), L"提交退出前的后台快照");
            const auto until = GetTickCount64() + 5000;
            while (writer.Busy() && GetTickCount64() < until) Sleep(1);
            Check(!writer.Busy() && writer.Submit(restored, nullptr, 0) &&
                  !writer.Complete(1).has_value(), L"上一笔已经写完但通知尚未派发时仍可接收新快照");
            restored.tabs.pop_back();
            restored.currentTabIndex = 1;
            Check(writer.SaveNow(restored) && !writer.Complete(2).has_value(),
                  L"退出与结构变更等待旧快照完成，延迟通知失效");
        }
        {
            SessionWriter writer(store);
            Check(store.Load(restored) && writer.Open(restored) && restored.currentTabIndex == 1 &&
                  restored.tabs.size() == 2, L"最终完整保存不被旧快照覆盖");
            writer.Remember(0);
            restored.tabs[0].url += L"/edited";
            Check(store.Save(restored, restored.session.normalRect, false), L"外部修改标签列表");
        }
        {
            SessionWriter writer(store);
            Check(store.Load(restored) && writer.Open(restored) && restored.currentTabIndex == 1,
                  L"标签顺序或内容不匹配时忽略恢复记录");
        }
        {
            SessionWriter writer(store);
            Check(store.Load(restored) && writer.Open(restored), L"重新打开临时记录");
            HANDLE lock = CreateFileW(path.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                                      FILE_ATTRIBUTE_NORMAL, nullptr);
            restored.currentTabIndex = 0;
            Check(lock != INVALID_HANDLE_VALUE && writer.Remember(0) &&
                  writer.Submit(restored, nullptr, 0) && !writer.Complete(1).value_or(true),
                  L"配置被占用时异步失败会明确报告");
            if (lock != INVALID_HANDLE_VALUE) CloseHandle(lock);
        }
        {
            SessionWriter writer(store);
            Check(store.Load(restored) && restored.currentTabIndex == 1 &&
                  writer.Open(restored) && restored.currentTabIndex == 0 && writer.SaveNow(restored),
                  L"后台失败保留原配置与最新选择，解除占用后可重新保存");
        }
        {
            SessionWriter writer(store);
            Check(store.Load(restored) && writer.Open(restored), L"准备标签结构写入失败场景");
            restored.currentTabIndex = 1;
            Check(writer.SaveNow(restored), L"记录原标签列表以及活动位置");
            restored.tabs.erase(restored.tabs.begin());
            restored.currentTabIndex = 0;
            HANDLE lock = CreateFileW(path.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                                      FILE_ATTRIBUTE_NORMAL, nullptr);
            Check(lock != INVALID_HANDLE_VALUE && !writer.SaveNow(restored), L"关闭第一个标签时配置被占用");
            if (lock != INVALID_HANDLE_VALUE) CloseHandle(lock);
            Check(!writer.Remember(0), L"旧列表不能套用删除标签后的新索引");
        }
        {
            SessionWriter writer(store);
            Check(store.Load(restored) && writer.Open(restored) && restored.currentTabIndex == 1 &&
                  restored.tabs.size() == 2, L"异常退出后不误选已被关闭的标签");
            restored.currentTabIndex = 0;
            Check(writer.Remember(0) && writer.Submit(restored, nullptr, 0), L"模拟无通知的异步写入");
            const auto end = GetTickCount64() + 5000;
            while (writer.Busy() && GetTickCount64() < end) Sleep(1);
            Check(writer.Poll().value_or(false) && !writer.Poll().has_value() &&
                  !writer.Complete(1).has_value(), L"漏掉的完成通知可补收且只处理一次");
            restored.tabs.erase(restored.tabs.begin());
            HANDLE lock = CreateFileW(path.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                                      FILE_ATTRIBUTE_NORMAL, nullptr);
            Check(lock != INVALID_HANDLE_VALUE && !writer.SaveNow(restored) &&
                  !writer.Remember(0), L"磁盘上的标签列表过期时禁用索引更新");
            if (lock != INVALID_HANDLE_VALUE) CloseHandle(lock);
            Check(writer.Submit(restored, nullptr, 0) && writer.Complete(2).value_or(false) &&
                  writer.Remember(0), L"锁解除后后台重试成功，恢复即时选中位置记录");
            Check(store.Load(restored) && restored.tabs.size() == 1 &&
                  restored.currentTabIndex == 0, L"后台重试按最新列表保存");

        }
        const auto marker = dir / L"config.ini.selection";
        std::ofstream(marker, std::ios::binary | std::ios::trunc) << "foreign data";
        {
            SessionWriter writer(store);
            Check(!writer.Open(restored) && !writer.Remember(1) && writer.SaveNow(restored) &&
                  fs::file_size(marker) == 12, L"异常记录不会被覆盖，回退同步保存");
        }
        fs::remove_all(dir);
    }
}

void TestConfigSaveSchedule() {
    using namespace xiaochuang;
    using Next = ConfigSaveSchedule::Next;
    ConfigSaveSchedule schedule;
    Check(!schedule.Defer(true, false), L"空闲时立即提交窗口和滑块的后台保存");
    bool deferred = true;
    for (int i = 0; i < 10000; ++i) deferred &= schedule.Defer(true, true);
    Check(deferred && schedule.Finish(true) == Next::Resubmit &&
          schedule.Finish(true) == Next::Idle, L"忙时一万次更新仅留下一个最新请求");
    Check(schedule.Defer(true, true) && !schedule.Defer(false, true) &&
          schedule.Finish(true) == Next::Idle, L"同步退出或修改标签时结清后台请求");
    Check(schedule.Defer(true, true) && schedule.Finish(false) == Next::Resubmit,
          L"旧保存失败优先提交最新模型");
    for (UINT delay : {250u, 1000u, 3000u}) {
        Check(schedule.Finish(false) == Next::Retry && schedule.Delay() == delay,
              L"临时写入失败按间隔重试");
    }
    Check(schedule.Finish(false) == Next::Idle && schedule.Finish(false) == Next::Idle,
          L"持久失败停止重试，保留未保存提示");
    Check(schedule.Finish(true) == Next::Idle && schedule.Delay() == 0 &&
          schedule.Finish(false) == Next::Retry && schedule.Delay() == 250,
          L"写入恢复后重新允许有限重试");
}

void TestTabSelectionSave() {
    using namespace xiaochuang;
    OneShotDeadline slider;
    slider.Arm(1000, 250);
    slider.Arm(1240, 250);
    Check(!slider.Ready(1250) && slider.Ready(1490) && slider.Ready(1500),
          L"透明度滑块连续拖动时忽略已排队的旧计时消息");
    slider.Cancel();
    Check(!slider.Ready(2000), L"其他完整保存已包含滑块值，过期通知不会重复写配置");
    TabSelectionSave save;
    Check(!save.Pending() && save.Schedule(0) == 180 && save.Pending() &&
          !save.Ready(179) && save.Ready(180),
          L"一次选择等待短暂停顿再写盘");
    Check(save.Cancel() && !save.Pending() && !save.Ready(999) && !save.Cancel(),
          L"其他设置保存、增删标签或正常退出时立即结清，旧消息失效");
    Check(save.Schedule(1000) == 180 && save.Schedule(1170) == 180 &&
          !save.Ready(1180) && !save.Ready(1349) && save.Ready(1350),
          L"连续切换只留下最后一次，旧计时消息不会提前保存");
    save.Cancel();
    constexpr ULONGLONG start = 0x100000000ULL;
    bool bounded = true;
    for (UINT elapsed = 0; elapsed < TabSelectionSave::maxMs; ++elapsed) {
        const auto interval = save.Schedule(start + elapsed);
        bounded &= interval == std::min(TabSelectionSave::quietMs, TabSelectionSave::maxMs - elapsed);
    }
    Check(bounded && !save.Ready(start + 799) && save.Ready(start + 800) &&
          save.Schedule(start + 805) == 0, L"切换密集且计时器被推迟时也有保存上限");
    save.Cancel();
    Check(save.Schedule(start + 810) == 180 && !save.Ready(start + 820),
          L"保存后立即开始的新一轮切换不受旧计时器干扰");
}

void TestNavigationStamp() {
    using namespace xiaochuang;
    NavigationTracker nav;
    nav.Requested(L"https://docs.test");
    const NavigationStamp first{1, nav.revision};
    Check(first.Current(1, nav) && nav.Started(41) && nav.Started(41, true) && first.Current(1, nav),
          L"当前请求正常开始和重定向时保持有效");
    nav.Requested(L"https://docs.test");
    const NavigationStamp next{1, nav.revision};
    Check(!first.Current(1, nav) && next.Current(1, nav) && !nav.Committed(41),
          L"相同网址的后一次导航也能使前次返回值失效");
    Check(nav.Started(42) && nav.Committed(42) && next.Current(1, nav) &&
          nav.Started(43) && !next.Current(1, nav), L"网页主动跳转后，旧回调不再写入地址栏");
    nav = {};
    nav.Requested(L"https://docs.test");
    Check(!first.Current(2, nav) && first.revision == nav.revision, L"重建后复用导航序号也不接受旧视图结果");
}

void TestTabLoadIndicator() {
    xiaochuang::TabLoadIndicator load;
    Check(!load.Active() && !load.End() && !load.TimedOut(9999), L"页面尚未等待时不刷新加载条");
    int changes = 0;
    for (int i = 0; i < 30; ++i)
        changes += load.Begin(1000 + 40 * i, 5000);
    Check(changes == 1 && load.Active() && !load.TimedOut(6000) && load.Elapsed(6000) == 3840,
          L"连续切换只显示一次加载条，旧计时消息不提前清除");
    Check(!load.TimedOut(7159) && load.TimedOut(7160), L"等待时间从最后一次切换重新计算");
    changes += load.End();
    changes += load.End();
    std::cout << "tab_load_requests=30 indicator_changes=" << changes << std::endl;
    Check(changes == 2 && !load.Active() && !load.TimedOut(9900) && !load.Elapsed(9900),
          L"超时与内容到达只结束一次，加载条前后合计两次状态变化");
    Check(load.Begin(10000, 2000) && load.End() && load.Begin(10100, 2500) &&
          !load.TimedOut(12000) && load.TimedOut(12600), L"提前加载完成后下一轮等待与旧计时器隔离");
}

void TestQueuedTabCommands() {
    using namespace xiaochuang;
    using C = BrowserCommand;
    constexpr UINT message = WM_APP + 81;
    const HWND sink = CreateWindowExW(0, L"static", L"", 0, 0, 0, 0, 0, HWND_MESSAGE,
                                      nullptr, GetModuleHandleW(nullptr), nullptr);
    Check(sink && !IsWindowVisible(sink), L"标签快捷键使用独立的仅消息窗口，不触发桌面输入");
    if (!sink) return;
    BrowserCommandQueue commands;
    int posts = 0;
    const auto post = [&](UINT_PTR ticket) {
        ++posts;
        return PostMessageW(sink, message, ticket, 0) != FALSE;
    };
    const auto take = [&](UINT_PTR revision) -> std::optional<BrowserCommandQueue::Entry> {
        MSG event{};
        if (!PeekMessageW(&event, sink, message, message, PM_REMOVE)) return std::nullopt;
        return commands.Take(event.wParam, revision);
    };
    commands.Request(C::Next, 0, 5, 1, post);
    commands.Request(C::Next, 0, 5, 1, post);
    const auto twice = take(1);
    Check(twice && twice->target == 2 && posts == 1 && !take(1),
          L"网页连续两次 Ctrl+Tab 在分发前合并为一次切换，保留两步");
    commands.Request(C::Previous, 0, 5, 2, post);
    commands.Request(C::Next, 0, 5, 2, post);
    const auto back = take(2);
    Check(back && back->target == 0 && posts == 2, L"连续反向切换相互抵消，当前页面无须重新导航");

    commands.Request(C::Previous, 0, 5, 3, post);
    commands.Request(C::CloseTab, 0, 5, 3, post);
    commands.Request(C::Next, 0, 5, 3, post);
    const auto prior = take(3);
    const auto staleClose = take(4);
    const auto staleStep = take(4);
    Check(posts == 5 && prior && prior->target == 4 && !staleClose && !staleStep,
          L"切换不跨越关闭命令合并，标签版本改变后不能误关新页");
    commands.Request(C::NewTab, 2, 5, 4, post);
    commands.Cancel();
    commands.Request(C::Address, 2, 5, 4, post);
    const auto stale = take(4);
    const auto fresh = take(4);
    Check(!stale && fresh && fresh->command == C::Address && fresh->target < 0,
          L"失焦或重建后旧消息不能消费重新排队的地址栏操作");
    const bool failed = !commands.Request(C::Next, 1, 5, 4, [](UINT_PTR) { return false; });
    commands.Request(C::Next, 1, 5, 4, post);
    const auto retry = take(4);
    Check(failed && retry && retry->target == 2, L"投递失败不残留快捷键步数");
    bool exact = true;
    int runs = 0;
    for (int count : {2, 3, 5, 12, 30}) {
        for (int current = 0; current < count; ++current) {
            for (int mask = 0; mask < 256; ++mask) {
                int expected = current;
                const int before = posts;
                for (int bit = 0; bit < 8; ++bit) {
                    const bool forward = (mask & (1 << bit)) != 0;
                    expected = (expected + (forward ? 1 : count - 1)) % count;
                    exact &= commands.Request(forward ? C::Next : C::Previous, current, count, 5, post);
                }
                const auto received = take(5);
                exact &= received && received->target == expected && posts == before + 1;
                ++runs;
            }
        }
    }
    std::cout << "tab_cycle_sequences=" << runs << " steps=" << 8 * runs << " messages=" << posts - 8 << '\n';
    Check(exact && posts == runs + 8 && !take(5), L"跨首尾正反向八步组合均只投递一次，结果与逐步切换一致");
    DestroyWindow(sink);
}

void TestTabCommands() {
    using namespace xiaochuang;
    auto keys = DefaultHotkeys();
    Check(LocalBrowserCommand(VK_TAB, MOD_CONTROL, keys) == BrowserCommand::Next &&
          LocalBrowserCommand(VK_TAB, MOD_CONTROL | MOD_SHIFT, keys) == BrowserCommand::Previous &&
          LocalBrowserCommand('T', MOD_CONTROL, keys) == BrowserCommand::NewTab &&
          LocalBrowserCommand('T', MOD_CONTROL | MOD_SHIFT, keys) == BrowserCommand::Reopen &&
          LocalBrowserCommand('W', MOD_CONTROL, keys) == BrowserCommand::CloseTab &&
          LocalBrowserCommand('L', MOD_CONTROL, keys) == BrowserCommand::Address, L"本地标签快捷键映射");
    keys[0].modifiers = MOD_CONTROL;
    keys[0].virtualKey = 'W';
    Check(LocalBrowserCommand('W', MOD_CONTROL, keys) == BrowserCommand::None &&
          LocalBrowserCommand('W', MOD_CONTROL | MOD_ALT, keys) == BrowserCommand::None &&
          LocalBrowserCommand('T', MOD_SHIFT, keys) == BrowserCommand::None, L"不占用自定义快捷键或 AltGr");
    keys[0].enabled = false;
    Check(LocalBrowserCommand('W', MOD_CONTROL, keys) == BrowserCommand::CloseTab, L"禁用的全局热键不遮挡本地命令");
    const std::vector<TabData> original = {{L"A", L"a"}, {L"B", L"b"}, {L"C", L"c"}};
    LastClosedTabs undo;
    auto tabs = original;
    undo.Capture(tabs, 1, 1, -1, L"home");
    tabs.erase(tabs.begin() + 1);
    Check(undo.Restore(tabs, 1) == 1 && tabs.size() == 3 && tabs[1].url == L"b" &&
          undo.entries.empty(), L"误关闭标签后按原顺序恢复");
    Check(undo.Restore(tabs, 2) == 2 && tabs.size() == 3, L"不重复撤销同一关闭操作");
    undo.Capture(tabs, 1, -1, 1, L"home");
    tabs = {{L"B2", L"new"}};
    Check(undo.Restore(tabs, 0) == 1 && tabs.size() == 3 && tabs[1].url == L"new" &&
          tabs[0].url == L"a" && tabs[2].url == L"c", L"恢复其他标签时不更改保留下来的页面");
    undo.Capture(tabs, 2, -1, -1, L"home");
    tabs = {{L"主页", L"home"}};
    Check(undo.Restore(tabs, 0) == 2 && tabs.size() == 3 && tabs[2].title == L"C", L"批量恢复保留活动标签并去除占位主页");
    undo.Capture(tabs, 0, -1, -1, L"home");
    tabs = {{L"后来打开", L"other"}};
    Check(undo.Restore(tabs, 0) == 0 && tabs.size() == 4 && tabs[3].url == L"other", L"撤销不会丢失后来打开的页面");
}

void TestLibrary() {
    using namespace xiaochuang;
    Check(MatchesLibraryFilter(L"收藏 ABCD", L"aBc") && MatchesLibraryFilter(L"收藏 ABCD", L"收藏") &&
          !MatchesLibraryFilter(L"ABC", L"X") && MatchesLibraryFilter(L"ABC", L""), L"书签和场景支持中文和忽略大小写搜索");
    Check(SelectionAfterRemoval(4, 0) == 3 && SelectionAfterRemoval(4, 4) == -1 &&
          SelectionAfterRemoval(4, 8) == 4 && SelectionAfterRemoval(-1, 0) == -1, L"星标移除书签后编辑目标同步更新");
    bool valid = true;
    for (const UINT dpi : {96u, 120u, 144u, 192u, 240u, 288u}) {
        auto px = [dpi](int n) { return MulDiv(n, dpi, 96); };
        for (int w = 500; w <= 1440; w += 10) {
            for (const bool preset : {false, true}) {
                for (int h : {380, 420, 640, 860}) {
                    const auto view = CalculateLibraryLayout(px(w), px(h), dpi, preset);
                    valid &= view.search.bottom < view.list.top && view.list.right < view.title.left &&
                             view.titleLabel.bottom < view.title.top && view.note.bottom <= px(h) &&
                             view.note.top < view.note.bottom && view.actions[4].bottom < view.note.top;
                    if (!preset) valid &= view.title.bottom < view.urlLabel.top && view.urlLabel.bottom < view.url.top;
                    for (int i = 0; i < (preset ? 6 : 5); ++i) {
                        const RECT& r = view.actions[i];
                        valid &= r.left > view.list.right && r.right <= px(w) && r.right - r.left >= px(112);
                        valid &= r.top > (preset ? view.title.bottom : view.url.bottom);
                        if (i > 1) valid &= r.top > view.actions[i - 2].bottom;
                        if (i % 2) valid &= r.left > view.actions[i - 1].right;
                    }
                }
            }
        }
    }
    Check(valid, L"书签、场景布局在不同缩放与尺寸下不遮挡编辑框和操作按钮");
}

void TestIniTransaction() {
    using namespace xiaochuang;
    namespace fs = std::filesystem;
    const auto root = fs::temp_directory_path() / (L"Xc-Ini-" + std::to_wstring(GetCurrentProcessId()) +
        L"-" + std::to_wstring(GetTickCount64()));
    if (!fs::create_directory(root)) { Check(false, L"建立独立配置测试目录"); return; }
    const auto path = root / L"config.ini";
    const auto read = [&] {
        std::ifstream in(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    };
    const auto write = [&](const std::string& data) {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out.write(data.data(), static_cast<std::streamsize>(data.size()));
    };
    ConfigStore store(path);
    AppState state;
    const RECT normal{-1700, 40, -640, 700};
    state.tabs = {{L"中文与 \U0001F642", L"https://example.org/" + std::wstring(8192, L'x')},
                  {L"\"双引号\"", L"https://example.org/?a=b&b=+"}};
    state.bookmarks = {{L"标题\r\n[Settings]\r\nHoleRadius=2", L"https://example.org/b"},
                       {L"首尾带空格 ", L"https://example.org/c"}};
    state.settings.holeRadius = 777;
    state.currentTabIndex = 1;
    Check(store.Save(state, normal, true) && read().starts_with("\xff\xfe"), L"新配置使用兼容 Win32 的 UTF-16LE BOM");
    AppState out;
    Check(store.Load(out) && out.tabs.size() == 2 && out.tabs[0].url == state.tabs[0].url &&
          out.tabs[0].title == state.tabs[0].title && out.tabs[1].title == state.tabs[1].title,
          L"长网址、补充字符和引号完整往返");
    Check(out.settings.holeRadius == 777 && out.bookmarks.size() == 2 &&
          out.bookmarks[0].title.find_first_of(L"\r\n") == std::wstring::npos &&
          out.bookmarks[1].title == state.bookmarks[1].title, L"标题中的换行不会生成额外配置项");
    Check(EqualRect(&normal, &out.session.normalRect) && out.session.maximized && out.currentTabIndex == 1,
          L"负坐标及活动标签往返");
    wchar_t compatible[128]{};
    GetPrivateProfileStringW(L"Session", L"TabTitle0", L"", compatible,
                             static_cast<DWORD>(std::size(compatible)), path.c_str());
    Check(compatible == state.tabs[0].title, L"旧版 Windows INI 读取接口能识别新配置");
    const auto stamp = fs::last_write_time(path);
    Check(store.Save(state, normal, true) && fs::last_write_time(path) == stamp, L"配置未变化时避免重复写盘");
    const auto old = read();
    HANDLE lock = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    state.settings.holeRadius = 100;
    const bool blocked = lock != INVALID_HANDLE_VALUE && !store.Save(state, normal, true);
    if (lock != INVALID_HANDLE_VALUE) CloseHandle(lock);
    Check(blocked && read() == old && std::distance(fs::directory_iterator(root), fs::directory_iterator{}) == 1,
          L"替换失败保留完整旧配置并清理本次事务文件");
    const std::string utf8 = "; 本地注释\n[settings]\nholeRadius=328\nUnknown=留存\n[Extra]\nvalue=1\n";
    for (const auto& bom : {std::string("\xef\xbb\xbf"), std::string()}) {
        write(bom + utf8);
        Check(store.Load(out) && out.settings.holeRadius == 328 &&
              store.Save(out, normal, false), L"UTF-8 旧配置支持大小写不同的节和键");
        const auto bytes = read();
        Check(bytes.starts_with(bom + "; 本地注释\n") && bytes.find('\r') == std::string::npos &&
              bytes.find("Unknown=留存") != std::string::npos && bytes.find("[Extra]\nvalue=1") != std::string::npos,
              L"原有 BOM、LF 换行、注释和自定义键保留");
    }
    write("[Session]\r\nTabCount=3\r\nTabUrl2=removed\r\n[Bookmarks]\r\nCount=2\r\nUrl1=removed\r\n"
          "[Presets]\r\nCount=0\r\nP8_Tab0Url=removed\r\n[Settings]\r\nHomeUrl=about:blank\r\n");
    AppState empty;
    empty.tabs = {{L"Blank", L"about:blank"}};
    Check(store.Save(empty, normal, false) && read().find("removed") == std::string::npos,
          L"删除旧标签、书签与预设后原地址不留在配置中");
    Check(store.Save(state, normal, false) && store.Load(out) && out.tabs.size() == 2 &&
          out.tabs[0].title == state.tabs[0].title, L"旧配置遇到本机 ANSI 无法表示的文字不损坏");
    write("[Presets]\r\nCount=1\r\nP0_Name=OK\r\nP0_FutureSetting=123\r\n"
          "P0_Tab3_Url=removed\r\nP0_Tab3_Title=removed\r\nP1_Name=removed\r\n");
    Check(store.Load(out) && store.Save(out, normal, false) &&
          read().find("P0_FutureSetting=123") != std::string::npos && read().find("removed") == std::string::npos,
          L"保留当前预设的未知设置并清除已删除标签的数据");
    if (GetACP() == 936) {
        const std::string text("\xd6\xd0\xce\xc4", 4);
        write("[Session]\r\nTabCount=1\r\nTabTitle0=" + text + "\r\nTabUrl0=about:blank\r\n");
        Check(store.Load(out) && out.tabs.front().title == L"中文" && store.Save(out, normal, false) &&
              read().find(text) != std::string::npos, L"保留旧版简体中文代码页配置");
        out.tabs[0].title += L"\U0001F642";
        Check(store.Save(out, normal, false) && read().starts_with("\xff\xfe") && store.Load(out) &&
              out.tabs.front().title == L"中文\U0001F642", L"旧版代码页无法表示新字符时无损转为 UTF-16");
    }
    AppState large;
    for (int i = 0; i < 1005; ++i) {
        const auto url = L"https://example.org/" + std::to_wstring(i);
        large.bookmarks.push_back({L"书签", url});
        if (i < 103) large.tabs.push_back({L"标签", url});
        if (i < 202) {
            auto& preset = large.presets.emplace_back();
            preset.name = L"场景" + std::to_wstring(i);
        }
    }
    large.currentTabIndex = 102;
    large.presets.back().tabs = large.tabs;
    large.presets.back().activeTab = 101;
    Check(store.Save(large, normal, false) && store.Load(out) &&
          out.tabs.size() == 103 && out.tabs.back().url == large.tabs.back().url && out.currentTabIndex == 102,
          L"恢复超过 100 页的会话及活动标签");
    Check(out.bookmarks.size() == 1005 && out.bookmarks.back().url == large.bookmarks.back().url,
          L"超过 1000 条书签不会在重启后被截断");
    Check(out.presets.size() == 202 && out.presets.back().tabs.size() == 103 &&
          out.presets.back().activeTab == 101 && out.presets.back().tabs.back().url == large.tabs.back().url,
          L"超过 200 个预设及其超过 100 条的标签完整保留");
    const std::string huge = "[Session]\nTabCount=2147483647\nTabUrl0=about:blank\n";
    write(huge);
    Check(!store.Load(out) && out.tabs.size() == 1 && !store.Save(state, normal, false) && read() == huge,
          L"异常集合计数不会成批生成默认项或覆盖原件");
    const auto protectedLoad = [&](const std::string& broken) {
        write(broken);
        const bool loaded = store.Load(out);
        const bool saved = store.Save(out, normal, false);
        return !loaded && !saved && read() == broken;
    };
    Check(protectedLoad("[Session]\nTabCount=2147483648\nTabUrl0=https://example.org/0\n"),
          L"标签数量超过整数范围时不清空原会话");
    Check(protectedLoad("[Bookmarks]\nCount=2?\nUrl0=https://example.org/b\n") &&
          protectedLoad("[Bookmarks]\nUrl0=https://example.org/b\n"),
          L"书签计数损坏或缺失时保护原始书签");
    Check(protectedLoad("[Presets]\nCount=-1\nP0_Name=test\n"),
          L"预设计数为负数时不移除原预设");
    Check(protectedLoad("[Presets]\nCount=1\nP0_Name=test\nP0_TabCount=\nP0_Tab0_Url=about:blank\n"),
          L"预设内的标签计数损坏时不擦除已保存的网址");
    write("[Session]\nTabCount=1\nTabUrl0=about:blank\n");
    Check(store.Load(out) && store.Save(out, normal, false), L"修复配置并重新读取后允许正常保存");
    const std::string invalid("\xff\xfe\x01", 3);
    write(invalid);
    Check(!store.Load(out) && !store.Save(state, normal, false) && read() == invalid,
          L"损坏的 UTF-16 输入不会被新设置覆盖");
    fs::remove(path);
    fs::remove(root);
}

void TestWebViewRecovery() {
    using Recovery = xiaochuang::WebViewRecovery;
    using Cause = Recovery::Cause;
    using Decision = Recovery::Decision;
    Recovery recovery;
    int posts = 0;
    UINT_PTR ticket = 0;
    const auto post = [&](UINT_PTR next) {
        ++posts;
        ticket = next;
        return true;
    };
    Check(recovery.OnTimeout(1000) == Decision::Rebuild &&
          !recovery.Request(Cause::Timeout, [](UINT_PTR) { return false; }) &&
          !recovery.Pending() && !recovery.Remaining(1000), L"投递失败不进入冷却，不遗留待重建状态");
    recovery.Request(Cause::Timeout, post);
    const auto stale = ticket;
    recovery.CancelTimeout();
    Check(!recovery.Pending() && !recovery.Dispatch(stale, true, 1001),
          L"切页后已排队的旧超时不重建新页面");
    recovery.Request(Cause::Timeout, post);
    Check(!recovery.Dispatch(stale, true, 1002) && recovery.Pending() && !recovery.Remaining(1002),
          L"旧消息不能提前消费同一宿主的新请求");
    Check(!recovery.Dispatch(ticket, false, 1003) && !recovery.Pending() && !recovery.Remaining(1003),
          L"排队后隐藏或最小化不自动重建，不消耗冷却");
    recovery.Request(Cause::Timeout, post);
    recovery.Request(Cause::Timeout, post);
    Check(posts == 3 && recovery.Dispatch(ticket, true, 2000) &&
          !recovery.Dispatch(ticket, true, 2001) && recovery.Remaining(2001) == 59999,
          L"重复超时只提交一次，冷却从真正执行时算起");
    Check(recovery.CheckingReplacement() && recovery.OnTimeout(9000) == Decision::Stop &&
          recovery.OnTimeout(63000) == Decision::Stop,
          L"自动重建的同一页面持续无响应不会循环重建");
    recovery.Resume();
    const ULONGLONG now = 12000;
    Check(!recovery.CheckingReplacement() && recovery.OnTimeout(now) == Decision::Recheck &&
          recovery.Remaining(now) == 50000, L"用户切页后冷却期间超时，安排一次复查");
    xiaochuang::OneShotDeadline recheck;
    recheck.Arm(now, recovery.Remaining(now));
    Check(!recheck.Consume(61999) && recheck.Consume(62000) && !recheck.Consume(62001) &&
          recovery.OnTimeout(64000) == Decision::Rebuild, L"冷却到期先复查，确认仍无响应方可重建");

    recovery.Request(Cause::Timeout, post);
    const auto timed = ticket;
    recovery.Request(Cause::Required, post);
    recovery.CancelTimeout();
    Check(posts == 4 && timed == ticket && recovery.Dispatch(timed, false, 65000) &&
          !recovery.CheckingReplacement() && !recovery.Remaining(65000),
          L"手动或进程故障请求可以接管已排队的超时，不受换页隐藏影响");
    recovery.Request(Cause::Required, post);
    recovery.Request(Cause::Timeout, post);
    recovery.CancelTimeout();
    Check(recovery.Pending() && recovery.Dispatch(ticket, true, 66000),
          L"迟到的超时不能降级必要重建");
    recovery.Request(Cause::Required, post);
    recovery.ClearQueue();
    Check(!recovery.Dispatch(ticket, true, 67000), L"关闭控制器后不再接收上一代的重建消息");

    bool bounded = true;
    int scenarios = 0;
    for (UINT wait = 3; wait <= 30; ++wait) {
        for (UINT elapsed = 0; elapsed <= 60000; elapsed += 125) {
            Recovery session;
            const ULONGLONG start = 0x100000000ULL + wait;
            session.Request(Cause::Timeout, post);
            bounded &= session.Dispatch(ticket, true, start);
            session.Resume();
            const auto deadline = start + elapsed + wait * 1000 + 2000;
            if (deadline < start + Recovery::cooldown) {
                bounded &= session.OnTimeout(deadline) == Decision::Recheck &&
                           deadline + session.Remaining(deadline) == start + Recovery::cooldown;
            } else {
                bounded &= session.OnTimeout(deadline) == Decision::Rebuild && !session.Remaining(deadline);
            }
            ++scenarios;
        }
    }
    std::cout << "probe_cooldown_scenarios=" << scenarios << '\n';
    Check(bounded, L"3–30 秒等待范围及超过 32 位的系统时钟下，复查不越过冷却边界");
}

void TestAsyncGuards() {
    using namespace xiaochuang;
    WebTypingState input;
    Check(input.Update(0, true) && input.Update(1, true) && input.Update(0, false),
          L"主页面失焦不清除刚获得焦点的嵌入输入框");
    Check(input.Update(2, true) && input.Update(1, false) && !input.Update(2, false),
          L"输入框切换后仅当前框架能结束保护");
    Check(input.Update(3, true) && input.Update(0, true) && input.Update(3, false),
          L"销毁旧框架不影响新主页面输入框");
    input.Reset();
    Check(!input.Update(3, false) && !input.owner, L"导航重置输入归属");
    OneShotDeadline timer;
    timer.Arm(100, 2000);
    timer.Arm(500, 2000);
    Check(!timer.Consume(2100), L"旧定时消息不触发新探测超时");
    Check(timer.Consume(2500) && !timer.Consume(2501), L"定时器只生效一次");
    timer.Arm(3000, 2000);
    timer.Cancel();
    Check(!timer.Consume(9000), L"隐藏后取消的探测不产生重建");
    NavigationTracker nav;
    nav.Started(21);
    nav.Requested();
    Check(!nav.Accepts(21), L"等待新导航时忽略旧页面完成事件");
    nav.Started(22);
    Check(nav.Accepts(22) && !nav.Accepts(21), L"内容加载后仍识别过期的完成事件");
    nav.Started(22);
    Check(nav.Accepts(22), L"重定向保留相同导航标识");
    nav.Requested(L"https://a");
    nav.Requested(L"https://b");
    Check(!nav.Started(23, false, L"https://a") && !nav.Accepts(23) && !nav.ReadyForPageEvents(),
          L"快速切换后迟到的旧导航开始事件不能冒用新标签");
    Check(nav.Started(24, false, L"https://b") && !nav.Started(23, true) &&
          nav.Started(24, true) && nav.Accepts(24), L"仅接受当前导航的重定向");
    Check(!nav.Committed(23) && !nav.ReadyForPageEvents() && nav.Committed(24) && nav.ReadyForPageEvents(),
          L"旧内容事件不能提前解除页面保护");
    const DeferredPageAction delayed{42, nav.revision, 7, 2, {}};
    Check(delayed.Current(42, nav, 7) && !delayed.Current(41, nav, 7) && !delayed.Current(42, nav, 8),
          L"重建视图或删除标签后旧消息失效");
    nav.Requested(L"https://b#section");
    Check(!nav.SameDocument(L"https://a#section") && nav.SameDocument(L"https://b#section") &&
          nav.ReadyForPageEvents() && nav.current == 24, L"同页锚点无需等待下一次导航开始");
    Check(!delayed.Current(42, nav, 7), L"切页后丢弃旧页面的关闭和新窗口请求");
    nav.Requested(L"https://c");
    Check(!nav.Started(24, true) && !nav.Accepts(24), L"等待新地址时拒绝上页的重定向");
    nav.ClearPending();
    Check(nav.ReadyForPageEvents(), L"导航提交失败时恢复页面事件处理");
    {
        NavigationTracker anchors;
        anchors.Started(37);
        anchors.Committed(37);
        anchors.Requested(L"https://docs.test/guide#next");
        const auto request = anchors.revision;
        const bool acceptedOld = anchors.SameDocument(L"https://docs.test/guide#old");
        std::cout << "navigation_old_fragment_accepted=" << acceptedOld << std::endl;
        Check(!acceptedOld && !anchors.ReadyForPageEvents() && !anchors.Accepts(37) &&
              anchors.revision == request, L"同页旧锚点不能提前结束最新标签的加载保护");
        Check(!anchors.SameDocument(L"https://docs.test/guide") &&
              !anchors.SameDocument(L"https://docs.test/guide#Next") &&
              anchors.SameDocument(L"https://docs.test/guide#next") && anchors.ReadyForPageEvents(),
              L"区分锚点内容和大小写，正确的目标仍能结束等待");
        anchors.Requested(NavigationUrlKey(L"https://docs.test/guide#第一 节"));
        Check(!anchors.SameDocument(L"https://docs.test/guide#%E7%AC%AC%E4%BA%8C%20%E8%8A%82") &&
              anchors.SameDocument(L"https://docs.test/guide#%E7%AC%AC%E4%B8%80%20%E8%8A%82"),
              L"中文和空格可匹配浏览器编码后的锚点，其他章节不匹配");
        anchors.Requested(NavigationUrlKey(L"https://docs.test/guide#"));
        Check(!anchors.SameDocument(L"https://docs.test/guide#another") &&
              anchors.SameDocument(L"https://docs.test/guide"), L"空锚点允许浏览器省略末尾井号");
    }
    Check(NavigationUrlKey(L"https://DOCS.TEST/中文#\U0001F642") ==
          L"https://docs.test/%E4%B8%AD%E6%96%87#%F0%9F%99%82" &&
          NavigationUrlKey(L"https://DOCS.TEST/#a#") == L"https://docs.test#a#" &&
          NavigationUrlKey(L"https://A/#/docs") != NavigationUrlKey(L"https://a#%2Fdocs"),
          L"导航比较兼容非基本平面字符，保留路由分隔符和锚点中的井号");
    Check(!IsCurrentFullscreenFit(5, 6, true, true), L"重新全屏后忽略旧比例");
    Check(!IsCurrentFullscreenFit(6, 6, false, true), L"退出全屏后忽略比例");
    Check(!IsCurrentFullscreenFit(6, 6, true, false), L"关闭适配后忽略迟到结果");
    Check(IsCurrentFullscreenFit(6, 6, true, true), L"当前全屏适配请求有效");
    const PendingVideoFit fit{16, 9.0 / 16.0};
    using Action = PendingVideoFit::Action;
    for (auto mode : {WindowMode::Hidden, WindowMode::ImmersionHole, WindowMode::ImmersionAutoHide, WindowMode::Maximized})
        Check(fit.Next(16, true, true, mode, false, false) == Action::Wait, L"临时模式不提前修改视频尺寸");
    Check(fit.Next(16, true, true, WindowMode::Normal, true, false) == Action::Wait &&
          fit.Next(16, true, true, WindowMode::Normal, false, false) == Action::Apply,
          L"最小化时等待，恢复普通窗口后才可调整尺寸");
    Check(fit.Next(16, true, true, WindowMode::Normal, false, true) == Action::Ignore &&
          fit.Next(17, true, true, WindowMode::Normal, false, false) == Action::Ignore &&
          fit.Next(16, false, true, WindowMode::Hidden, false, false) == Action::Ignore &&
          fit.Next(16, true, false, WindowMode::Maximized, false, false) == Action::Ignore,
          L"忽略拖动、切页、退出视频及关闭适配后的过期结果");
}

void TestHoleShape() {
    xiaochuang::HoleShape shape;
    const RECT bounds{0, 0, 938, 507};
    Check(!shape.Cut(bounds, POINT{}, 0), L"零半径不生成圆孔");
    bool equal = true;
    for (int i = 0; i < 2048; ++i) {
        const POINT p{(i * 71) % 1200 - 130, (i * 37) % 750 - 115};
        const int radius = i < 1024 ? 120 : i < 2000 ? 400 : i % 7 + 1;
        HRGN actual = shape.Cut(bounds, p, radius);
        HRGN expected = CreateRectRgnIndirect(&bounds);
        HRGN mask = CreateEllipticRgn(p.x-radius, p.y-radius, p.x+radius, p.y+radius);
        equal = equal && actual && expected && mask &&
            CombineRgn(expected, expected, mask, RGN_DIFF) != ERROR && EqualRgn(actual, expected);
        if (actual) DeleteObject(actual);
        if (expected) DeleteObject(expected);
        if (mask) DeleteObject(mask);
        if (i % 257 == 0) shape.Reset();
    }
    Check(equal, L"复用椭圆在移动、边缘、重置和半径变化下与逐帧创建一致");

    using namespace xiaochuang;
    const RECT small{0, 0, 320, 180};
    size_t full = 0, outside = 0, partial = 0, changes = 0, positions = 0;
    bool matches = true;
    for (int r : {1, 10, 60, 120, 190, 240, 400, 700}) {
        auto applied = HoleCoverage::Outside;
        for (int x = -200; x <= 520; x += 4) {
            for (const int y : {-120, -2, 0, 90, 180, 182, 300}) {
                const POINT point{x, y};
                const auto next = ClassifyHole(small, point, r);
                ++positions;
                if (HoleNeedsUpdate(applied, next)) ++changes;
                applied = next;
                HRGN reference = shape.Cut(small, point, r);
                RECT box{};
                const int kind = reference ? GetRgnBox(reference, &box) : ERROR;
                if (kind == ERROR) matches = false;
                if (next == HoleCoverage::Full) { ++full; matches &= kind == NULLREGION; }
                else if (next == HoleCoverage::Outside) {
                    ++outside;
                    matches &= kind == SIMPLEREGION && EqualRect(&box, &small);
                } else ++partial;
                if (reference) DeleteObject(reference);
            }
        }
    }
    Check(matches && full && outside && partial, L"快速判断全部与真实 GDI 裁剪结果匹配");
    Check(changes < positions && !HoleNeedsUpdate(HoleCoverage::Full, HoleCoverage::Full) &&
          HoleNeedsUpdate(HoleCoverage::Full, HoleCoverage::Partial), L"重复的空区域不再提交，进入边缘后恢复逐点跟随");
    std::cout << "hole_positions=" << positions << " full=" << full << " outside=" << outside
              << " partial=" << partial << " requested_changes=" << changes << std::endl;
}

void TestConfigMigration() {
    wchar_t tempDirectory[MAX_PATH]{};
    GetTempPathW(static_cast<DWORD>(std::size(tempDirectory)), tempDirectory);
    const std::filesystem::path path = std::filesystem::path(tempDirectory) /
        (L"XiaoChuang-CoreTests-" + std::to_wstring(GetCurrentProcessId()) + L".ini");
    DeleteFileW(path.c_str());
    xiaochuang::AppState fresh;
    xiaochuang::ConfigStore(path).Load(fresh);
    Check(fresh.settings.holeRefreshMs == 15, L"首次启动挖孔刷新默认15ms");
    WritePrivateProfileStringW(L"Settings", L"HoleRadius", L"-20", path.c_str());
    WritePrivateProfileStringW(L"Settings", L"SnapThreshold", L"999", path.c_str());
    WritePrivateProfileStringW(L"Settings", L"HoldPlaybackRate", L"8", path.c_str());
    WritePrivateProfileStringW(L"Settings", L"HomeUrl", L"https://www.bilibili.com", path.c_str());
    WritePrivateProfileStringW(L"Session", L"TabCount", L"0", path.c_str());
    WritePrivateProfileStringW(L"Hotkeys", L"Immersion", L"0,48", path.c_str());

    xiaochuang::AppState state;
    const xiaochuang::ConfigStore store(path);
    Check(store.Load(state), L"旧配置可加载");
    Check(state.settings.holeRadius == 0, L"挖孔半径范围校验");
    Check(state.settings.holeRefreshMs == 16, L"旧配置挖孔刷新默认16ms");
    Check(state.settings.autoCleanLogs && state.settings.logRetentionDays == 7,
          L"旧配置日志清理默认开启且保留7天");
    Check(state.settings.blankPageCheckSeconds == 5, L"旧配置白屏检测等待默认5秒");
    Check(state.settings.snapThreshold == 200, L"吸附距离范围校验");
    Check(state.settings.holdPlaybackRate == 5, L"长按倍速范围校验");
    Check(state.settings.holeOpacityPercent == 100 &&
          state.settings.autoHideOpacityPercent == 100, L"新增透明度键默认迁移");
    Check(!state.settings.backgroundMediaHotkeys, L"后台媒体热键默认关闭");
    Check(!state.settings.autoFitVideoFullscreen, L"网页全屏比例适配默认关闭");
    Check(!state.settings.lockVideoFullscreenAspect, L"网页全屏比例锁定默认关闭");
    Check(!state.settings.maximizedTopDragEnabled, L"最大化顶部拖动恢复默认关闭");
    Check(state.hotkeys[xiaochuang::HotkeyIndex(xiaochuang::HotkeyAction::Immersion)].enabled,
          L"旧版双字段快捷键默认启用");
    Check(state.tabs.size() == 1, L"空旧会话自动生成主页标签");
    Check(!state.settings.fixedWebZoomEnabled && state.settings.fixedWebZoomPercent == 100,
          L"旧配置网页缩放默认100且不锁定");
    Check(xiaochuang::NormalizeInputUrl(L"ABOUT:BLANK") == L"about:blank",
          L"空白页地址不会误转为搜索");

    RECT rect{20, 30, 920, 630};
    Check(store.Save(state, rect, false), L"新配置可保存");
    Check(!std::filesystem::exists(path.wstring() + L".tmp"), L"配置原子保存后不遗留临时文件");
    xiaochuang::AppState reloaded;
    Check(store.Load(reloaded), L"新配置可重新加载");
    Check(reloaded.settings.holeOpacityPercent == 100, L"新增配置往返一致");
    Check(!reloaded.settings.autoFitVideoFullscreen, L"网页全屏比例适配配置往返一致");
    reloaded.settings.autoFitVideoFullscreen = true;
    reloaded.settings.lockVideoFullscreenAspect = true;
    reloaded.settings.maximizedTopDragEnabled = true;
    reloaded.settings.fixedWebZoomEnabled = true;
    reloaded.settings.fixedWebZoomPercent = 135;
    Check(reloaded.settings.hoverOpacityPercent == 0, L"旧配置移入时仍完全隐藏");
    reloaded.settings.hoverOpacityPercent = 25;
    reloaded.settings.holeRefreshMs = 33;
    reloaded.settings.autoCleanLogs = false;
    reloaded.settings.logRetentionDays = 30;
    reloaded.settings.blankPageCheckSeconds = 12;
    Check(store.Save(reloaded, rect, false), L"最大化顶部拖动配置可保存");
    xiaochuang::AppState dragSettingReloaded;
    Check(store.Load(dragSettingReloaded) && dragSettingReloaded.settings.maximizedTopDragEnabled,
          L"最大化顶部拖动配置往返一致");
    Check(dragSettingReloaded.settings.autoFitVideoFullscreen &&
          dragSettingReloaded.settings.lockVideoFullscreenAspect,
          L"网页全屏自动适配与比例锁定配置往返一致");
    Check(dragSettingReloaded.settings.fixedWebZoomEnabled &&
          dragSettingReloaded.settings.fixedWebZoomPercent == 135, L"固定网页缩放配置往返一致");
    Check(dragSettingReloaded.settings.hoverOpacityPercent == 25, L"移入淡化设置往返");
    Check(dragSettingReloaded.settings.holeRefreshMs == 33, L"挖孔刷新间隔配置往返一致");
    Check(!dragSettingReloaded.settings.autoCleanLogs &&
          dragSettingReloaded.settings.logRetentionDays == 30,
          L"日志自动清理和30天保留配置往返一致");
    Check(dragSettingReloaded.settings.blankPageCheckSeconds == 12,
          L"白屏检测等待秒数配置往返一致");
    WritePrivateProfileStringW(L"Settings", L"HoleRefreshMs", L"1", path.c_str());
    xiaochuang::AppState holeRange;
    store.Load(holeRange);
    Check(holeRange.settings.holeRefreshMs == 10, L"挖孔刷新间隔下限校验");
    WritePrivateProfileStringW(L"Settings", L"HoleRefreshMs", L"200", path.c_str());
    store.Load(holeRange);
    Check(holeRange.settings.holeRefreshMs == 100, L"挖孔刷新间隔上限校验");
    WritePrivateProfileStringW(L"Settings", L"LogRetentionDays", L"999", path.c_str());
    xiaochuang::AppState logRange;
    store.Load(logRange);
    Check(logRange.settings.logRetentionDays == 7, L"非法日志保留时间恢复7天");
    WritePrivateProfileStringW(L"Settings", L"LogRetentionDays", L"30", path.c_str());
    store.Load(logRange);
    Check(!logRange.settings.autoCleanLogs && logRange.settings.logRetentionDays == 30,
          L"关闭自动清理后保留用户选择");
    WritePrivateProfileStringW(L"Settings", L"BlankPageCheckSeconds", L"0", path.c_str());
    xiaochuang::AppState checkRange;
    store.Load(checkRange);
    Check(checkRange.settings.blankPageCheckSeconds == 3, L"白屏检测等待下限");
    WritePrivateProfileStringW(L"Settings", L"BlankPageCheckSeconds", L"100", path.c_str());
    store.Load(checkRange);
    Check(checkRange.settings.blankPageCheckSeconds == 30, L"白屏检测等待上限");
    WritePrivateProfileStringW(L"Settings", L"FixedWebZoomPercent", L"0", path.c_str());
    xiaochuang::AppState zoomRange;
    store.Load(zoomRange);
    Check(zoomRange.settings.fixedWebZoomPercent == 25, L"网页缩放下限校验");
    WritePrivateProfileStringW(L"Settings", L"FixedWebZoomPercent", L"999", path.c_str());
    store.Load(zoomRange);
    Check(zoomRange.settings.fixedWebZoomPercent == 500, L"网页缩放上限校验");

    const std::array<UINT, xiaochuang::kHotkeyCount> auditKeys = {
        L'1', VK_OEM_3, L'3', L'4', VK_XBUTTON1, VK_XBUTTON2, L'9'};
    for (size_t index = 0; index < xiaochuang::kHotkeyCount; ++index) {
        reloaded.hotkeys[index].virtualKey = auditKeys[index];
        reloaded.hotkeys[index].modifiers = index % 2 == 0 ? MOD_CONTROL : 0;
        reloaded.hotkeys[index].enabled = index != xiaochuang::HotkeyIndex(
            xiaochuang::HotkeyAction::Previous);
    }
    Check(store.Save(reloaded, rect, false), L"全部快捷键绑定可保存");
    xiaochuang::AppState hotkeyReloaded;
    Check(store.Load(hotkeyReloaded), L"全部快捷键绑定可重新加载");
    bool allHotkeysRoundTrip = true;
    for (size_t index = 0; index < xiaochuang::kHotkeyCount; ++index) {
        allHotkeysRoundTrip = allHotkeysRoundTrip &&
            hotkeyReloaded.hotkeys[index].virtualKey == auditKeys[index] &&
            hotkeyReloaded.hotkeys[index].modifiers ==
                (index % 2 == 0 ? static_cast<UINT>(MOD_CONTROL) : 0U) &&
            hotkeyReloaded.hotkeys[index].enabled ==
                (index != xiaochuang::HotkeyIndex(xiaochuang::HotkeyAction::Previous));
    }
    Check(allHotkeysRoundTrip, L"键盘与鼠标侧键绑定完整往返且动作顺序不串位");

    WritePrivateProfileStringW(L"Hotkeys", L"Forward", L"4294967295,0", path.c_str());
    xiaochuang::AppState invalidHotkeyState;
    Check(store.Load(invalidHotkeyState) &&
          invalidHotkeyState.hotkeys[xiaochuang::HotkeyIndex(
              xiaochuang::HotkeyAction::SeekForward)].virtualKey == L'6',
          L"无效快捷键配置回退默认值");

    xiaochuang::Preset preset;
    preset.name = L"三标签";
    preset.tabs = {{L"哔哩哔哩", L"https://www.bilibili.com"},
                   {L"Douyin", L"https://www.douyin.com"},
                   {L"YouTube", L"https://www.youtube.com"}};
    preset.activeTab = 1;
    preset.currentUrl = preset.tabs[1].url;
    preset.autoFitVideoFullscreen = true;
    preset.lockVideoFullscreenAspect = true;
    preset.maximizedTopDragEnabled = true;
    preset.fixedWebZoomEnabled = true;
    preset.fixedWebZoomPercent = 80;
    preset.hoverOpacityPercent = 35;
    preset.holeRefreshMs = 48;
    preset.blankPageCheckSeconds = 15;
    preset.hotkeys[xiaochuang::HotkeyIndex(xiaochuang::HotkeyAction::Next)].enabled = false;
    reloaded.presets = {preset};
    Check(store.Save(reloaded, rect, false), L"多标签预设可保存");
    xiaochuang::AppState presetReloaded;
    Check(store.Load(presetReloaded), L"多标签预设可加载");
    Check(presetReloaded.presets.size() == 1 && presetReloaded.presets[0].tabs.size() == 3,
          L"预设完整保存全部标签页");
    Check(presetReloaded.presets[0].activeTab == 1 &&
          presetReloaded.presets[0].tabs[1].title == L"Douyin",
          L"预设保存当前标签索引和标题");
    Check(presetReloaded.presets[0].autoFitVideoFullscreen &&
          presetReloaded.presets[0].lockVideoFullscreenAspect &&
          presetReloaded.presets[0].maximizedTopDragEnabled,
          L"预设保存网页全屏比例与顶部拖动设置");
    Check(!presetReloaded.presets[0].hotkeys[xiaochuang::HotkeyIndex(
              xiaochuang::HotkeyAction::Next)].enabled,
          L"预设保存逐项快捷键启用状态");
    Check(presetReloaded.presets[0].fixedWebZoomEnabled &&
          presetReloaded.presets[0].fixedWebZoomPercent == 80, L"预设独立保存网页缩放");
    Check(presetReloaded.presets[0].hoverOpacityPercent == 35, L"预设独立保存移入淡化");
    Check(presetReloaded.presets[0].holeRefreshMs == 48, L"预设独立保存挖孔刷新间隔");
    Check(presetReloaded.presets[0].blankPageCheckSeconds == 15,
          L"预设独立保存白屏检测等待秒数");
    Check(!presetReloaded.settings.autoCleanLogs &&
          presetReloaded.settings.logRetentionDays == 30,
          L"场景预设不会覆盖全局日志保留策略");
    Check(presetReloaded.settings.blankPageCheckSeconds == 12,
          L"读取预设不能覆盖当前全局白屏检测等待设置");

    WritePrivateProfileSectionW(L"Presets", nullptr, path.c_str());
    WritePrivateProfileStringW(L"Presets", L"Count", L"1", path.c_str());
    WritePrivateProfileStringW(L"Presets", L"P0_Name", L"旧版预设", path.c_str());
    WritePrivateProfileStringW(L"Presets", L"P0_CurUrl", L"https://example.com/legacy", path.c_str());
    WritePrivateProfileStringW(L"Hotkeys", L"HideWin", L"0,57,0", path.c_str());
    WritePrivateProfileStringW(L"Presets", L"P0_HkHide", L"0,57", path.c_str());
    xiaochuang::AppState legacyPresetState;
    Check(store.Load(legacyPresetState), L"旧版单网址预设可迁移");
    Check(legacyPresetState.presets.size() == 1 &&
          legacyPresetState.presets[0].tabs.size() == 1 &&
          legacyPresetState.presets[0].tabs[0].url == L"https://example.com/legacy",
          L"旧版预设迁移为单标签数组");
    Check(!legacyPresetState.hotkeys[xiaochuang::HotkeyIndex(xiaochuang::HotkeyAction::ToggleHidden)].enabled &&
          legacyPresetState.presets[0].hotkeys[xiaochuang::HotkeyIndex(xiaochuang::HotkeyAction::ToggleHidden)].enabled,
          L"旧版预设热键不继承当前全局停用状态");
    Check(!legacyPresetState.presets[0].fixedWebZoomEnabled &&
          legacyPresetState.presets[0].fixedWebZoomPercent == 100, L"旧版预设缩放默认兼容");
    Check(legacyPresetState.presets[0].hoverOpacityPercent == 0, L"旧预设移入仍隐藏");
    Check(legacyPresetState.presets[0].holeRefreshMs == 16, L"旧版预设挖孔刷新默认兼容");
    Check(legacyPresetState.presets[0].blankPageCheckSeconds == 5,
          L"旧版预设白屏检测等待默认5秒");
    DeleteFileW(path.c_str());
}

void TestImmersionRefresh() {
    using namespace xiaochuang;
    AppSettings settings{};
    const auto plan = [&](WindowMode mode, int alpha, bool region = false) {
        return PlanImmersionRefresh(mode, settings, alpha, region);
    };
    for (auto mode : {WindowMode::Normal, WindowMode::Maximized, WindowMode::Hidden}) {
        const auto result = plan(mode, -1, true);
        Check(!result.intervalMs && !result.trackCursor, L"非沉浸状态不跟踪光标或启动维护计时器");
    }
    constexpr auto fade = WindowMode::ImmersionAutoHide, hole = WindowMode::ImmersionHole;
    const auto initial = plan(fade, 255);
    Check(initial.trackCursor && initial.intervalMs == 50, L"默认移入隐藏保持原来的轮询间隔");
    size_t fixed = 0, responsive = 0;
    bool correct = true;
    for (int idle = 0; idle <= 100; ++idle) {
        settings.autoHideOpacityPercent = idle;
        for (int hover = 0; hover <= 100; ++hover) {
            settings.hoverOpacityPercent = hover;
            const int alpha = PresentWindow(fade, idle, false).alpha;
            const auto settled = plan(fade, alpha);
            if (idle <= hover) {
                ++fixed;
                correct &= !settled.intervalMs && !settled.trackCursor;
                const auto retryAlpha = plan(fade, -1);
                const auto retryRegion = plan(fade, alpha, true);
                correct &= retryAlpha.intervalMs == 50 && !retryAlpha.trackCursor &&
                           retryRegion.intervalMs == 50 && !retryRegion.trackCursor;
            } else {
                ++responsive;
                correct &= settled.intervalMs == 50 && settled.trackCursor &&
                           plan(fade, PresentWindow(fade, idle, true, hover).alpha).trackCursor;
            }
        }
    }
    Check(correct && fixed == 5151 && responsive == 5050,
          L"10201 种透明度组合按有效差异跟踪，固定透明度只在设置失败时重试");
    settings.holeRadius = 0;
    Check(!plan(hole, 255).intervalMs && !plan(hole, 255).trackCursor &&
          plan(hole, 255, true).intervalMs == 50 && !plan(hole, 255, true).trackCursor &&
          plan(hole, -1).intervalMs == 50, L"半径归零不依赖鼠标清理旧区域，成功后停止刷新");
    settings.holeRadius = 400;
    for (int ms = 0; ms <= 120; ++ms) {
        settings.holeRefreshMs = ms;
        const auto result = plan(hole, 255, true);
        correct &= result.trackCursor && result.intervalMs == static_cast<UINT>(std::clamp(ms, 10, 100));
    }
    Check(correct, L"恢复圆孔后按用户设置跟随，刷新间隔保留边界限制");
}

void TestWindowTransitions() {
    using namespace xiaochuang;
    Check(PresentWindow(WindowMode::ImmersionAutoHide, 65, true, 20).alpha == 51, L"移入淡化至20%");
    Check(PresentWindow(WindowMode::ImmersionAutoHide, 30, true, 85).alpha == 77, L"移入不会增亮");
    Check(PresentWindow(WindowMode::ImmersionAutoHide, 65, false, 20).alpha == 166, L"移出恢复原不透明度");
    Check(PresentWindow(WindowMode::ImmersionHole, 65, true, 20).alpha == 255, L"圆孔不受淡化设置影响");
    constexpr auto normal = PresentWindow(WindowMode::Normal, 0, true);
    Check(normal.chrome && !normal.clickThrough && normal.alpha == 255, L"普通窗口不分层");
    constexpr auto hole = PresentWindow(WindowMode::ImmersionHole, 50, true);
    Check(!hole.chrome && hole.clickThrough && hole.alpha == 255, L"圆孔不叠加透明度");
    Check(PresentWindow(WindowMode::ImmersionAutoHide, 50, false).alpha == 128 &&
          PresentWindow(WindowMode::ImmersionAutoHide, 65, true).alpha == 0 &&
          PresentWindow(WindowMode::ImmersionAutoHide, 110, false).alpha == 255 &&
          PresentWindow(WindowMode::ImmersionAutoHide, -5, false).alpha == 0, L"移入隐藏与透明度边界");
    WindowGeometry geometry;
    const RECT start{10, 10, 550, 660}, fit{10, 20, 550, 400}, moved{5, 20, 545, 400};
    geometry.Fit(start, fit);
    geometry.Observe(fit);
    Check(EqualRect(&geometry.normal, &start) && EqualRect(&geometry.DisplayRect(), &fit),
          L"后台保存不会把视频适配尺寸替换为普通位置");
    geometry.Fit(fit, moved);
    geometry.video.reset();
    Check(EqualRect(&geometry.DisplayRect(), &start), L"连续调整视频比例后仍恢复原始尺寸");
    geometry.Fit(start, fit);
    geometry.Observe(moved, true);
    Check(!geometry.video && EqualRect(&geometry.normal, &moved), L"视频时主动拖动优先保留用户位置");
    WindowStateSnapshot state;
    state = ReduceWindowState(state, WindowEvent::ToggleMaximize, ImmersionStyle::Hole);
    Check(state.visibleMode == WindowMode::Maximized, L"普通窗口进入无缝最大化");
    for (auto style : {ImmersionStyle::AutoHide, ImmersionStyle::Hole}) {
        state = ReduceWindowState(state, WindowEvent::ToggleImmersion, style);
        state = ReduceWindowState(state, WindowEvent::Hide, style);
        Check(state.hidden && state.Immersive() && state.RestoreMaximized(),
              L"沉浸并隐藏时保存正确的无缝最大化状态");
        state = ReduceWindowState(state, WindowEvent::Show, style);
        state = ReduceWindowState(state, WindowEvent::ToggleImmersion, style);
        Check(!state.hidden && state.visibleMode == WindowMode::Maximized, L"退出沉浸后恢复无缝最大化");
    }
    state = ReduceWindowState(state, WindowEvent::ToggleMaximize, ImmersionStyle::Hole);
    Check(state.visibleMode == WindowMode::Normal, L"无缝最大化恢复");
    state = ReduceWindowState(state, WindowEvent::ToggleImmersion, ImmersionStyle::AutoHide);
    Check(state.visibleMode == WindowMode::ImmersionAutoHide, L"进入整体透明沉浸模式");
    state = ReduceWindowState(state, WindowEvent::Hide, ImmersionStyle::AutoHide);
    Check(state.hidden, L"沉浸状态可原子隐藏");
    state = ReduceWindowState(state, WindowEvent::Show, ImmersionStyle::AutoHide);
    Check(!state.hidden && state.visibleMode == WindowMode::ImmersionAutoHide, L"显示后恢复可见模式");
}

void TestHotkeyChanges() {
    using namespace xiaochuang;
    auto bindings = DefaultHotkeys();
    ActiveHotkeys active{};
    std::vector<int> calls;
    int conflict = 0;
    const auto apply = [&](bool hidden = false, bool background = false, bool typing = false) {
        calls.clear();
        UpdateHotkeyRegistrations(active, RequestedHotkeys(bindings, hidden, background, typing),
            [&](int id) { calls.push_back(-id); },
            [&](size_t, const ActiveHotkey& key) {
                calls.push_back(key.id);
                return key.id != conflict;
            });
    };
    apply();
    Check(calls.size() == kHotkeyCount, L"默认注册全部键盘快捷键");
    apply();
    Check(calls.empty(), L"相同状态不重复注销和注册热键");
    apply(true, true);
    Check(calls == std::vector<int>{-101} && active.back().id, L"后台媒体保留播放和恢复快捷键");
    apply(true);
    Check(calls.size() == kHotkeyCount - 2 && active.back().id == 107, L"默认隐藏只保留恢复");
    apply(true, true, true);
    Check(calls == std::vector<int>{-107} && active == ActiveHotkeys{}, L"输入保护暂停全部快捷键");
    conflict = 104;
    apply();
    Check(!active[3].id && active[2].id, L"注册失败的键不由键盘钩子拦截");
    apply();
    Check(calls == std::vector<int>{104}, L"只重试失败的键");
    conflict = 0;
    apply();
    Check(calls == std::vector<int>{104} && active[3].id, L"冲突解除后重新注册");
    std::swap(bindings[2].virtualKey, bindings[3].virtualKey);
    apply();
    Check(calls == std::vector<int>{-103, -104, 103, 104}, L"互换键位先释放两个旧键");
    Check(!active[2].MatchesMessage(103, MAKELPARAM(0, '5')) &&
          active[2].MatchesMessage(103, MAKELPARAM(0, '6')), L"忽略改键前排队的旧消息");
    bindings[2].virtualKey = VK_XBUTTON1;
    apply();
    Check(calls == std::vector<int>{-103} && active[2].Mouse() &&
          !active[2].MatchesMessage(103, 0), L"侧键不注册为键盘热键");
    bindings[2].enabled = false;
    bindings[3].modifiers = MOD_WIN;
    apply();
    Check(calls == std::vector<int>{-104, 104} && !active[2].id &&
          !active[3].MatchesMessage(104, MAKELPARAM(0, '5')) &&
          active[3].MatchesMessage(104, MAKELPARAM(MOD_WIN, '5')) &&
          HotkeyDisplayText(bindings[3]).starts_with(L"Win + "), L"Win 组合键和数字键独立匹配");
}

void TestHoldGestures() {
    using namespace xiaochuang;
    HoldGestureState gesture;
    gesture.Press(1000);
    Check(gesture.Tick(1399) == HoldGestureResult::None, L"400ms 前不触发长按");
    Check(gesture.Release() == HoldGestureResult::Tap, L"短按在松开时触发跳转");
    gesture.Press(2000);
    Check(gesture.Tick(2400) == HoldGestureResult::HoldStart, L"400ms 触发长按开始");
    Check(gesture.Tick(2600) == HoldGestureResult::None, L"长按开始只触发一次");
    Check(gesture.Release() == HoldGestureResult::HoldStop, L"松开完整恢复长按状态");
}

void TestInputAndMediaSelection() {
    using namespace xiaochuang;
    Check(IsImeClassName(L"MSCTFIME UI") && IsImeClassName(L"IME") &&
          IsImeClassName(L"CiceroUIWndFrame") && IsImeClassName(L"CandidateWindow"),
          L"识别常见输入法及候选窗口");
    Check(!IsImeClassName(L"RuntimeHost") && !IsImeClassName(L"GameTimeWindow") &&
          !IsImeClassName(L"SysDateTimePick32"), L"时间或运行时窗口不错误触发输入法保护");
    Check(!DueForInputCheck(true, false, 1999) && DueForInputCheck(true, false, 2000),
          L"同一输入目标按原间隔复查");
    Check(DueForInputCheck(true, true, 80) && DueForInputCheck(false, false, 1),
          L"同窗口控件切换或更换前台后无需等待轮询周期");
    Check(IsEditableClassName(L"RichEditD2DPT"), L"识别原生富文本输入控件");
    Check(IsEditableClassName(L"Scintilla"), L"识别代码/聊天输入控件");
    Check(!IsEditableClassName(L"Chrome_WidgetWin_1"), L"非输入窗口不误判");
    Check(IsLikelyAutomationTextInput(true, true, true), L"明确可写的 UI Automation 编辑控件触发输入保护");
    Check(IsLikelyAutomationTextInput(true, true, false, true), L"Electron TextPattern 编辑控件触发输入保护");
    Check(!IsLikelyAutomationTextInput(true, true, false), L"仅有编辑语义的自绘画布不误判");
    Check(!IsLikelyAutomationTextInput(false, true, true), L"仅有可写 Value 的渲染表面不误判");
    Check(!IsLikelyAutomationTextInput(false, true, false, true), L"普通可聚焦网页文档不误判为输入框");
    Check(!ShouldInspectTextInputProcess(false, false), L"启动时忽略旧外部窗口的遗留输入焦点");
    Check(ShouldInspectTextInputProcess(false, true), L"新外部焦点事件后启用跨程序输入保护");
    Check(ShouldInspectTextInputProcess(true, false), L"应用自身输入控件无需等待外部焦点事件");
    Check(ShouldApplyWebTypingGuard(true, true), L"小窗前台网页输入框触发输入保护");
    Check(!ShouldApplyWebTypingGuard(true, false), L"小窗失焦后不保留网页输入状态阻断媒体热键");
    Check(ShouldRecoverStaleKeyDown(true, false, false), L"丢失抬起消息后下一次按键可自愈");
    Check(!ShouldRecoverStaleKeyDown(true, true, false), L"有效长按手势不会被重复按下打断");
    Check(ShouldForceReleaseMessageGesture(5000, false), L"消息型长按丢失抬起后超时恢复");
    Check(!ShouldForceReleaseMessageGesture(4999, false), L"有效长按在超时前保持状态");
    Check(!IsUsableTextCaret(RECT{0, 0, 0, 0}, RECT{0, 0, 800, 600}, true),
          L"外部窗口零尺寸残留光标不误判为输入");
    Check(!IsUsableTextCaret(RECT{10, 10, 11, 28}, RECT{0, 0, 800, 600}, false),
          L"不拥有键盘焦点的光标不触发输入保护");
    Check(IsUsableTextCaret(RECT{10, 10, 11, 28}, RECT{0, 0, 800, 600}, true),
          L"焦点窗口内有效文本光标触发输入保护");
    for (const int opacity : {0, 1, 25, 50, 75, 99, 100}) {
        const auto fade = PresentWindow(WindowMode::ImmersionAutoHide, opacity, false);
        Check(fade.alpha == (opacity * 255 + 50) / 100 && fade.clickThrough &&
              PresentWindow(WindowMode::ImmersionHole, opacity, false).alpha == 255,
              L"整体透明使用统一 Alpha，独立于圆孔裁剪");
    }
    Check(ShouldRenderWebView(false, false, false) && !ShouldRenderWebView(true, false, false) &&
          !ShouldRenderWebView(false, true, false), L"最小化与隐藏时停止普通页面绘制");
    Check(ShouldRenderWebView(false, true, true) && ShouldRenderWebView(true, true, true) &&
          ShouldRenderWebView(true, false, true), L"显式后台媒体选项保留后台绘制");
    Check(IsSupportedWebNavigationUrl(L"https://www.bilibili.com/video"), L"允许 HTTPS 网页地址");
    Check(IsSupportedWebNavigationUrl(L"ABOUT:BLANK"), L"允许空白页地址");
    Check(!IsSupportedWebNavigationUrl(L"javascript:alert(1)"), L"拒绝脚本伪协议导航");
    Check(SelectMediaSite(L"www.bilibili.com") == MediaSite::Bilibili, L"优先选择 Bilibili 适配器");
    Check(SelectMediaSite(L"www.douyin.com") == MediaSite::Douyin, L"选择抖音适配器");
    Check(SelectMediaSite(L"youtu.be") == MediaSite::YouTube, L"选择 YouTube 适配器");
    Check(SelectMediaSite(L"example.com") == MediaSite::GenericHtml5, L"未知网站回退 HTML5");

    const std::vector<VideoCandidate> videos = {
        {false, true, 800000, 10},
        {true, true, 300000, 20},
        {true, false, 2000000, 30},
    };
    const auto selected = SelectActiveVideo(videos);
    Check(selected && *selected == 1, L"活动视频兼顾播放、可见性与面积");
}

void TestRawMouseButtons() {
    using namespace xiaochuang;
    const auto sideOne = DecodeRawMouseButtons(RI_MOUSE_BUTTON_4_DOWN | RI_MOUSE_BUTTON_4_UP);
    Check(sideOne.size() == 2 && sideOne[0].virtualKey == VK_XBUTTON1 && sideOne[0].down &&
          sideOne[1].virtualKey == VK_XBUTTON1 && !sideOne[1].down,
          L"Raw Input 识别鼠标侧键1按下和松开");
    const auto sideTwo = DecodeRawMouseButtons(RI_MOUSE_BUTTON_5_DOWN | RI_MOUSE_BUTTON_5_UP);
    Check(sideTwo.size() == 2 && sideTwo[0].virtualKey == VK_XBUTTON2 && sideTwo[0].down &&
          sideTwo[1].virtualKey == VK_XBUTTON2 && !sideTwo[1].down,
          L"Raw Input 识别鼠标侧键2按下和松开");
    const auto middle = DecodeRawMouseButtons(RI_MOUSE_BUTTON_3_DOWN | RI_MOUSE_BUTTON_3_UP);
    Check(middle.size() == 2 && middle[0].virtualKey == VK_MBUTTON && middle[0].down &&
          middle[1].virtualKey == VK_MBUTTON && !middle[1].down,
          L"Raw Input 识别鼠标中键按下和松开");
    Check(DecodeRawMouseButtons(0).empty(), L"Raw Input 忽略无关鼠标移动");
}

void TestMediaBridgeCommands() {
    using namespace xiaochuang;
    const std::wstring bootstrap = MediaBridge::BootstrapScript();
    Check(bootstrap.find(L"window.player || window.bilibiliPlayer") != std::wstring::npos,
          L"Bilibili 普通视频上一集下一集使用播放器接口");
    const size_t bangumiFallback = bootstrap.find(
        L"if (isBangumi && clickFirst(selectors)) return true;");
    const size_t bilibiliPlayerCall = bootstrap.find(
        L"if (callPlayerMethod(player, direction < 0 ? 'prev' : 'next')) return true;");
    Check(bangumiFallback != std::wstring::npos && bilibiliPlayerCall != std::wstring::npos &&
          bangumiFallback < bilibiliPlayerCall,
          L"Bilibili 番剧先点击有效的前后集按钮再尝试空操作播放器接口");
    Check(bootstrap.find(L"element.shadowRoot") != std::wstring::npos,
          L"媒体按钮适配支持开放 Shadow DOM");
    Check(bootstrap.find(L"[data-action=\"previous\"]") != std::wstring::npos &&
          bootstrap.find(L"[data-action=\"next\"]") != std::wstring::npos,
          L"未知站点使用保守的上一集下一集回退");
    Check(bootstrap.find(L"MWB_MEDIA_COMMAND_V1") != std::wstring::npos &&
          bootstrap.find(L"event.source !== window.parent") != std::wstring::npos,
          L"子框架媒体命令仅接受直接父框架广播");

    Check(MediaBridge::CommandScript(MediaCommand::TogglePlay).find(L"'togglePlay'") != std::wstring::npos,
          L"播放暂停命令映射正确");
    Check(MediaBridge::CommandScript(MediaCommand::SeekBackward).find(L"'seekBackward'") != std::wstring::npos,
          L"快退命令映射正确");
    Check(MediaBridge::CommandScript(MediaCommand::SeekForward).find(L"'seekForward'") != std::wstring::npos,
          L"快进命令映射正确");
    Check(MediaBridge::CommandScript(MediaCommand::Previous).find(L"'previous'") != std::wstring::npos,
          L"上一集命令映射正确");
    Check(MediaBridge::CommandScript(MediaCommand::Next).find(L"'next'") != std::wstring::npos,
          L"下一集命令映射正确");
    Check(MediaBridge::CommandScript(MediaCommand::Next).find(L".relay(name,value)") != std::wstring::npos &&
          bootstrap.find(L"window.frames.length") != std::wstring::npos &&
          bootstrap.find(L"frame.postMessage") != std::wstring::npos,
          L"顶层页面找不到媒体时向子框架转发命令");
    Check(MediaBridge::CommandScript(MediaCommand::HoldBackward, 99).find(L"const value=5;") != std::wstring::npos,
          L"长按倍速在媒体命令层限制为 2 到 5 倍");
}

void TestPresetNames() {
    using namespace xiaochuang;
    const std::vector<std::wstring> names = {L"原神", L"BILIBILI"};
    Check(TrimWhitespace(L"  场景名称 \r\n") == L"场景名称", L"预设名称去除首尾空白");
    Check(HasPresetNameConflict(names, L" 原神 "), L"预设名称拒绝空白变体重名");
    Check(HasPresetNameConflict(names, L"bilibili"), L"预设名称不区分拉丁字母大小写");
    Check(!HasPresetNameConflict(names, L"原神", 0), L"重命名时允许保留原名称");
    Check(HasPresetNameConflict(names, L"   "), L"预设名称拒绝纯空白");
}

void TestWindowGeometryHelpers() {
    using namespace xiaochuang;
    const RECT maximized{0, 0, 1920, 1040};
    const RECT normal{100, 100, 1100, 700};
    const RECT work{0, 0, 1920, 1040};
    const RECT restored = CalculateRestoredDragRect(maximized, normal, POINT{960, 20}, work, 68);
    Check(restored.left == 460 && restored.top == 0 && restored.right == 1460 && restored.bottom == 600,
          L"最大化拖动按光标比例恢复普通窗口");
    const SIZE wide = CalculateAspectFitWindowSize(1000, 68, 0, 16.0 / 9.0, 1920, 1040);
    Check(wide.cx == 1000 && wide.cy == 631, L"16:9 视频自动计算小窗高度");
    const SIZE borderedWide = CalculateAspectFitWindowSize(1000, 68, 7, 16.0 / 9.0, 1920, 1040);
    Check(borderedWide.cx == 1000 && borderedWide.cy == 630,
          L"计入缩放边框后 16:9 窗口高度按内容区收缩");
    const SIZE constrained = CalculateAspectFitWindowSize(1900, 68, 0, 1.0, 1920, 1040);
    Check(constrained.cx == 972 && constrained.cy == 1040, L"视频比例适配不超出工作区");
    const SIZE borderedConstrained =
        CalculateAspectFitWindowSize(1900, 68, 7, 1.0, 1920, 1040);
    Check(borderedConstrained.cx == 979 && borderedConstrained.cy == 1040,
          L"触及工作区高度上限时按内容区反算宽度并加回边框");
    Check(!ShouldApplyVideoFullscreenFit(WindowMode::Maximized, true, true, 16.0 / 9.0),
          L"小窗全屏期间记录比例但暂不调整窗口");
    Check(ShouldApplyVideoFullscreenFit(WindowMode::Normal, true, true, 16.0 / 9.0),
          L"退出小窗全屏后仍在网页全屏时立即应用比例");
    const RECT monitor{0, 0, 1920, 1080};
    const RECT taskbarWork{0, 0, 1920, 1040};
    const RECT bottomRight = PositionAspectFitRect(
        RECT{1420, 560, 1920, 1040}, SIZE{800, 518}, monitor, taskbarWork, 20);
    Check(bottomRight.left == 1120 && bottomRight.top == 562 &&
          bottomRight.right == 1920 && bottomRight.bottom == 1080,
          L"视频比例适配保持显示器右下角锚定而不抬到任务栏上方");
    const RECT widthDriven = ConstrainAspectSizingRect(
        RECT{100, 100, 900, 900}, WMSZ_RIGHT, 68, 0, 16.0 / 9.0);
    Check(widthDriven.left == 100 && widthDriven.right == 900 &&
          widthDriven.top == 100 && widthDriven.bottom == 618,
          L"全屏拖动左右边缘时保持视频比例");
    const RECT borderedWidthDriven = ConstrainAspectSizingRect(
        RECT{100, 100, 900, 900}, WMSZ_RIGHT, 68, 7, 16.0 / 9.0);
    Check(borderedWidthDriven.bottom == 617,
          L"全屏拖动左右边缘时缩放边框不计入视频内容区");
    const RECT heightDriven = ConstrainAspectSizingRect(
        RECT{100, 100, 700, 600}, WMSZ_BOTTOM, 68, 0, 16.0 / 9.0);
    Check(heightDriven.left == 100 && heightDriven.right == 868 &&
          heightDriven.top == 100 && heightDriven.bottom == 600,
          L"全屏拖动上下边缘时保持视频比例");
    const RECT borderedHeightDriven = ConstrainAspectSizingRect(
        RECT{100, 100, 700, 600}, WMSZ_BOTTOM, 68, 7, 16.0 / 9.0);
    Check(borderedHeightDriven.right == 870,
          L"全屏拖动上下边缘时按内容区反算宽度并加回边框");
    const RECT topSnappedImmersion = CalculateImmersionRect(
        RECT{0, 0, 1000, 668}, monitor, 68, 0, 20);
    Check(topSnappedImmersion.left == 0 && topSnappedImmersion.top == 0 &&
          topSnappedImmersion.right == 1000 && topSnappedImmersion.bottom == 600,
          L"顶部吸附窗口进入沉浸后内容贴紧显示器顶部");
    const RECT floatingImmersion = CalculateImmersionRect(
        RECT{100, 100, 1100, 768}, monitor, 68, 0, 20);
    Check(floatingImmersion.top == 168 && floatingImmersion.bottom == 768,
          L"普通位置进入沉浸仍保持网页内容的屏幕位置");
    const RECT borderedImmersion = CalculateImmersionRect(
        RECT{100, 100, 1100, 768}, monitor, 68, 7, 20);
    Check(borderedImmersion.left == 107 && borderedImmersion.top == 168 &&
          borderedImmersion.right == 1093 && borderedImmersion.bottom == 761,
          L"沉浸窗口取普通模式内容矩形，切换时不改变网页视口");
    const RECT borderedTopSnapped = CalculateImmersionRect(
        RECT{0, 0, 1000, 668}, monitor, 68, 7, 20);
    Check(borderedTopSnapped.left == 0 && borderedTopSnapped.top == 0 &&
          borderedTopSnapped.right == 986 && borderedTopSnapped.bottom == 593,
          L"顶部和左侧同时吸附时沉浸内容贴紧两个物理屏幕边缘");
    const RECT leftSnappedImmersion = CalculateImmersionRect(
        RECT{0, 200, 1000, 868}, monitor, 68, 7, 20);
    Check(leftSnappedImmersion.left == 0 && leftSnappedImmersion.right == 986 &&
          leftSnappedImmersion.top == 268 && leftSnappedImmersion.bottom == 861,
          L"左边吸附进入沉浸不暴露桌面，网页视口大小不变");
    const RECT rightSnappedImmersion = CalculateImmersionRect(
        RECT{920, 200, 1920, 868}, monitor, 68, 7, 20);
    Check(rightSnappedImmersion.left == 934 && rightSnappedImmersion.right == 1920 &&
          rightSnappedImmersion.top == 268 && rightSnappedImmersion.bottom == 861,
          L"右边吸附进入沉浸不暴露桌面，网页视口大小不变");
    const RECT bottomSnappedImmersion = CalculateImmersionRect(
        RECT{100, 412, 1100, 1080}, monitor, 68, 7, 20);
    Check(bottomSnappedImmersion.left == 107 && bottomSnappedImmersion.right == 1093 &&
          bottomSnappedImmersion.top == 487 && bottomSnappedImmersion.bottom == 1080,
          L"底边吸附进入沉浸保持物理屏幕底部贴边");
    const RECT bottomLeftImmersion = CalculateImmersionRect(
        RECT{0, 412, 1000, 1080}, monitor, 68, 7, 20);
    Check(bottomLeftImmersion.left == 0 && bottomLeftImmersion.right == 986 &&
          bottomLeftImmersion.top == 487 && bottomLeftImmersion.bottom == 1080,
          L"左下角同时吸附进入沉浸保持两个边缘贴合");
    const RECT negativeMonitor{-1920, 0, 0, 1080};
    const RECT negativeMonitorImmersion = CalculateImmersionRect(
        RECT{-1000, 412, 0, 1080}, negativeMonitor, 68, 7, 20);
    Check(negativeMonitorImmersion.left == -986 && negativeMonitorImmersion.right == 0 &&
          negativeMonitorImmersion.top == 487 && negativeMonitorImmersion.bottom == 1080,
          L"负 X 坐标副屏右下角吸附不错误移动到主屏");

    // Restore saved normal-mode geometry against rcMonitor, never rcWork.
    // Regresses closing while immersed over the taskbar and restarting.
    const RECT savedAtTaskbar{120, 480, 920, 1080};
    const RECT physicalRestored = ClampWindowRectToArea(savedAtTaskbar, monitor);
    Check(physicalRestored.left == 120 && physicalRestored.top == 480 &&
          physicalRestored.right == 920 && physicalRestored.bottom == 1080,
          L"启动恢复时保留用户原本贴到物理屏幕底部的位置");
    const RECT workRestored = ClampWindowRectToArea(savedAtTaskbar, taskbarWork);
    Check(workRestored.top == 440 && workRestored.bottom == 1040,
          L"工作区钳制确实会把底边窗口上抬四十像素：防止再次用于启动恢复");
    const RECT rescued = ClampWindowRectToArea(
        RECT{2100, 950, 2900, 1550}, monitor);
    Check(rescued.left == 1120 && rescued.top == 480 &&
          rescued.right == 1920 && rescued.bottom == 1080,
          L"分辨率或显示器变化时仍能将屏幕外窗口拉回物理屏幕内");
    const RECT negativeRestored = ClampWindowRectToArea(
        RECT{-1900, 480, -1100, 1080}, negativeMonitor);
    Check(negativeRestored.left == -1900 && negativeRestored.top == 480 &&
          negativeRestored.right == -1100 && negativeRestored.bottom == 1080,
          L"保留负 X 副屏上合法的窗口位置");
}

void TestLogStore() {
    namespace fs = std::filesystem;
    wchar_t tempDirectory[MAX_PATH]{};
    GetTempPathW(static_cast<DWORD>(std::size(tempDirectory)), tempDirectory);
    const fs::path root = fs::path(tempDirectory) /
        (L"XiaoChuang-LogTests-" + std::to_wstring(GetCurrentProcessId()));
    std::error_code error;
    fs::remove_all(root, error);
    fs::create_directories(root, error);
    xiaochuang::LogStore logger(root / L"config.ini");
    Check(logger.EnsureDirectory() && fs::exists(root / L"logs"),
          L"日志目录与config.ini同级创建");

    auto seed = [&](const wchar_t* name, int ageDays) {
        const auto path = logger.Directory() / name;
        { std::ofstream output(path, std::ios::binary); output << "old event"; }
        std::error_code ec;
        fs::last_write_time(path,
            fs::file_time_type::clock::now() - std::chrono::hours(24 * ageDays), ec);
        return !ec;
    };
    Check(seed(L"XiaoChuang-1999-01-01.log", 5) &&
          seed(L"XiaoChuang-1999-01-02.log", 15) &&
          seed(L"XiaoChuang-1999-01-03.log", 40) &&
          seed(L"XiaoChuang-2025-02-29.log", 90) &&
          seed(L"XiaoChuang-not-a-date.log", 90) &&
          seed(L"keep-user-file.txt", 90), L"创建日志清理样本");
    logger.SetRetention(false, 3);
    Check(fs::exists(logger.Directory() / L"XiaoChuang-1999-01-03.log"),
          L"关闭自动清理时不删除旧日志");
    logger.SetRetention(true, 30);
    Check(!fs::exists(logger.Directory() / L"XiaoChuang-1999-01-03.log") &&
          fs::exists(logger.Directory() / L"XiaoChuang-1999-01-02.log"),
          L"30天自动清理只删除超过保留期的日志");
    logger.SetRetention(true, 7);
    Check(!fs::exists(logger.Directory() / L"XiaoChuang-1999-01-02.log") &&
          fs::exists(logger.Directory() / L"XiaoChuang-1999-01-01.log"),
          L"7天自动清理生效");
    logger.SetRetention(true, 3);
    Check(!fs::exists(logger.Directory() / L"XiaoChuang-1999-01-01.log"),
          L"3天自动清理生效");
    Check(fs::exists(logger.Directory() / L"XiaoChuang-2025-02-29.log") &&
          fs::exists(logger.Directory() / L"XiaoChuang-not-a-date.log"),
          L"保留同长度但不符合实际日期的其他文件");
    Check(fs::exists(logger.Directory() / L"keep-user-file.txt"),
          L"日志清理不会删除用户其他文件");
    Check(logger.Write("webview.probe.timeout", "generation=3 serial=2"), L"成功写入才返回成功");
    Check(!logger.Write("diagnostics.video", "result=ok\nnot_an_event") &&
          !logger.Write("bad\revent"), L"拒绝向单条日志中插入换行");
    const auto invalidDir = root / L"not-a-directory";
    std::ofstream(invalidDir, std::ios::binary).close();
    xiaochuang::LogStore blocked(invalidDir / L"config.ini");
    Check(!blocked.Write("diagnostics.video", "result=no_video"), L"目录不可用时报告写入失败");
    fs::path daily;
    bool hasLog = false;
    for (const auto& entry : fs::directory_iterator(logger.Directory())) {
        if (entry.path().extension() != L".log") continue;
        std::ifstream input(entry.path(), std::ios::binary);
        const std::string data((std::istreambuf_iterator<char>(input)),
                               std::istreambuf_iterator<char>());
        if (data.find("webview.probe.timeout") != std::string::npos &&
            data.find("generation=3 serial=2") != std::string::npos) {
            hasLog = true;
            daily = entry.path();
        }
    }
    Check(hasLog, L"按天生成含时间和数值事件的日志");
    if (hasLog) {
        constexpr auto almostFull = 16u * 1024 * 1024 - 1;
        fs::resize_file(daily, almostFull, error);
        Check(!error && !logger.Write("diagnostics.video", "result=no_video") &&
              fs::file_size(daily) == almostFull, L"日志剩余容量不足一条时不截断写入");
    }
    fs::remove_all(root, error);
    Check(!fs::exists(root), L"日志测试文件夹可清理");
}

void TestScriptResultDecoding() {
    using namespace xiaochuang;
    const auto sample = ParseVideoReport(L"[1920,1080,0,120,4]");
    Check(sample.status == VideoReport::Status::Sample &&
          sample.text == L"1920 × 1080　播放中　累计 120 帧　丢帧 4" &&
          sample.fields == "result=ok width=1920 height=1080 paused=0 total=120 dropped=4",
          L"主文档快照只显示尺寸、状态与实际累计计数");
    const auto missing = ParseVideoReport(L"[640,360,1,-1,-1]");
    Check(ParseVideoReport(L"[640,360,1,0,0]").text.find(L"已暂停　累计 0 帧　丢帧 0") != std::wstring::npos &&
          missing.text.find(L"未提供") != std::wstring::npos &&
          missing.fields == "result=ok width=640 height=360 paused=1",
          L"计数器不可用区别于零丢帧");
    Check(ParseVideoReport(L"null").status == VideoReport::Status::NoVideo &&
          ParseVideoReport(L"null").fields == "result=no_video",
          L"无播放器时不推测帧数");
    for (const auto input : {L"", L"[1,1,2,0,0]", L"[1280,720,0,50,55]", L"[0,1,0,0,0,0]",
             L"[1,2,0,9999999999999999999999,0]", L"[1,1,1,1,1]https://example.org/secret",
             L"\"title\"", L"[0,0,0,-13,0]", L"[0,0,0,0,", L"[0,0,0,1,\r\n0]", L"[65536,0,0,0,0]"}) {
        const auto invalid = ParseVideoReport(input);
        Check(invalid.status == VideoReport::Status::Invalid &&
              invalid.text == L"无法读取视频统计" && invalid.fields == "result=invalid",
              L"不展示、复制或写入非预期网页数据");
    }
    Check(RuntimeVersionNumber(L"159.0.4402.78 beta") == L"159.0.4402.78" &&
          RuntimeVersionNumber(L"159.0.4402.78\ntext").empty() &&
          RuntimeVersionNumber(L"1..2.3.4").empty() && RuntimeVersionNumber(L"1.2.3").empty(),
          L"运行时版本只保留四段纯数字");
    const auto runtime = HostLogFields(true, true, L"159.0.4402.78 beta",
        RenderMode::AutomaticGpu, RenderMode::SoftwareCompatibility);
    Check(runtime == std::string("version=1.5.2-test.4 request=") + kHostRequest +
          " configured=1 actual=unknown ready=1 runtime=159.0.4402.78 render=auto_gpu selected_render=software" &&
          HostLogFields(false, false, L"secret", RenderMode::AutomaticGpu, RenderMode::AutomaticGpu)
              .find("configured=0 actual=unknown ready=0 runtime=unknown") != std::string::npos,
          L"区分请求、实际未知、视图就绪和重启后生效的配置");
    Check(DecodeExecuteScriptString(L"\"hello\\nworld\"") == L"hello\nworld",
          L"ExecuteScript 结果解码常用转义");
    Check(DecodeExecuteScriptString(L"\"\\u4F60\\u597D\"") == L"你好",
          L"ExecuteScript 结果解码 Unicode");
    Check(DecodeExecuteScriptString(L"\"bad\\u12x4 tail\"") == L"bad\\u12x4 tail",
          L"ExecuteScript 结果保留损坏 Unicode 转义");
}

} // namespace

int RunConfigBenchmark();

int wmain(int argc, wchar_t** argv) {
    if (argc == 2 && std::wstring(argv[1]) == L"--selection-only") {
        TestSelectionPersistence();
        TestSaveNotification();
        return failures ? 1 : 0;
    }
    if (argc == 2 && std::wstring(argv[1]) == L"--kill-selection") return SelectionCrashChild(KillPoint::BeforeSave);
    if (argc == 2 && std::wstring(argv[1]) == L"--kill-inflight") return SelectionCrashChild(KillPoint::Writing);
    if (argc == 2 && std::wstring(argv[1]) == L"--kill-retry") return SelectionCrashChild(KillPoint::BeforeRetryNotification);
    if (argc == 2 && std::wstring(argv[1]) == L"--benchmark-config") return RunConfigBenchmark();
    if (argc == 2 && std::wstring(argv[1]) == L"--media-scripts") {
        // Export exactly the generated JavaScript, including the C++ command
        // wrapper. The Node tests never load a WebView or navigate to a site.
        using namespace xiaochuang;
        const auto emit = [](const std::wstring& text) {
            const int length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.c_str(), -1, nullptr, 0, nullptr, nullptr);
            if (!length) return false;
            std::string bytes(length, '\0');
            if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.c_str(), -1,
                                     bytes.data(), length, nullptr, nullptr)) return false;
            std::cout.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            return std::cout.good();
        };
        if (!emit(MediaBridge::BootstrapScript())) return 2;
        for (auto action : {MediaCommand::TogglePlay, MediaCommand::SeekBackward, MediaCommand::SeekForward,
                            MediaCommand::HoldBackward, MediaCommand::HoldForward, MediaCommand::StopHold,
                            MediaCommand::Previous, MediaCommand::Next, MediaCommand::Pause}) {
            if (!emit(MediaBridge::CommandScript(action, 3))) return 2;
        }
        return emit(MediaBridge::DiagnosticScript()) && emit(MediaBridge::FullscreenAspectScript()) ? 0 : 2;
    }
    TestBookmarkIndex();
    TestBrowserLayout();
    TestTabSelectionRects();
    TestClientResize();
    TestBrowserBounds();
    TestControllerUpdates();
    TestSettingsViewport();
    TestSettingsScrolling();
    TestSettingsWheelBursts();
    TestSettingsResizing();
    TestLibrary();
    TestNavigationStamp();
    TestTabLoadIndicator();
    TestQueuedTabCommands();
    TestTabCommands();
    TestSelectionPersistence();
    TestSaveNotification();
    TestWindowRecovery();
    TestConfigSaveSchedule();
    TestTabSelectionSave();
    TestIniTransaction();
    TestNavigationInput();
    TestAsyncGuards();
    TestWebViewRecovery();
    TestHoleShape();
    TestConfigMigration();
    TestLogStore();
    TestImmersionRefresh();
    TestWindowTransitions();
    TestHotkeyChanges();
    TestHoldGestures();
    TestInputAndMediaSelection();
    TestRawMouseButtons();
    TestMediaBridgeCommands();
    TestPresetNames();
    TestWindowGeometryHelpers();
    TestScriptResultDecoding();
    if (failures == 0) {
        std::cout << "All XiaoChuang core tests passed.\n";
        return 0;
    }
    std::cout << failures << " test(s) failed.\n";
    return 1;
}
