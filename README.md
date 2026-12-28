<div align="center">

<img src="assets/app-icon-small-preview.png" alt="小窗浏览器图标" width="112" height="112">

# 小窗浏览器 · Mini Window Browser

**把视频、攻略和参考资料放在手边，鼠标穿透后继续操作下方窗口。**

一款基于 **Win32 + Microsoft Edge WebView2** 的 Windows 桌面悬浮浏览器。  
支持窗口置顶、圆形挖孔、移入淡化、场景预设和媒体快捷键。

[![Release](https://img.shields.io/github/v/release/azurplain/Mini-Window-Browser?label=release&color=5865f2)](https://github.com/azurplain/Mini-Window-Browser/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/azurplain/Mini-Window-Browser/total?color=7c5cff)](https://github.com/azurplain/Mini-Window-Browser/releases)
[![Windows](https://img.shields.io/badge/Windows-10%20%2F%2011-0078d4?logo=windows)](https://www.microsoft.com/windows)
[![WebView2](https://img.shields.io/badge/Microsoft-Edge%20WebView2-0f6cbd?logo=microsoftedge)](https://developer.microsoft.com/microsoft-edge/webview2/)
[![License](https://img.shields.io/badge/license-GPL--3.0-blue)](LICENSE.txt)

**[下载 v1.5 正式版 · Windows x64](https://github.com/azurplain/Mini-Window-Browser/releases/download/1.5/Mini-Window-Browser-v1.5-x64.zip)** · [查看使用说明](https://github.com/azurplain/Mini-Window-Browser/blob/1.5/%E7%94%A8%E6%88%B7%E6%89%8B%E5%86%8C.md) · [更新日志](https://github.com/azurplain/Mini-Window-Browser/blob/1.5/CHANGELOG.md) · [反馈问题或建议](https://github.com/azurplain/Mini-Window-Browser/issues)

</div>

---

## 不只是一扇游戏小窗

小窗浏览器最初诞生于游戏时查看攻略、地图和视频的需求，如今也适合日常工作、学习、创作与娱乐。

它并不打算替代完整的桌面浏览器，而是提供一块**可以随时唤出、固定位置、快速让出鼠标操作的网页空间**。无需在多个大窗口之间反复切换，就能把需要随时参照的信息留在眼前。

### 可以怎么用？

| 场景 | 小窗能帮你做什么 |
| --- | --- |
| **办公与多任务** | 将网页资料、帮助文档、在线面板等悬浮在主工作窗口旁，边操作边查阅 |
| **学习与创作** | 边阅读教程、课程或网页资料，边在笔记、编辑器和创作软件中实践 |
| **视频与音乐** | 把视频、直播或播放器放在桌面一角，配合媒体快捷键控制播放 |
| **游戏辅助** | 查看攻略、地图与视频；需要操作游戏时用圆形挖孔穿透或移入自动隐藏 |

## 核心功能

<table>
<tr>
<td width="50%" valign="top">

### 🗔 桌面悬浮与灵活布局

窗口置顶、拖动缩放、边缘吸附、无缝最大化；支持系统托盘与一键隐藏／恢复，把网页放在顺手的位置。

</td>
<td width="50%" valign="top">

### ◉ 鼠标穿透与沉浸显示

**圆形挖孔**让鼠标附近的区域透明并穿透点击；**整体透明（移入淡化）**可以分别设置平时和鼠标移入后的不透明度。移入默认完全隐藏。

</td>
</tr>
<tr>
<td valign="top">

### ▣ 一键场景预设

保存窗口位置与大小、标签列表、沉浸样式、网页缩放、快捷键等常用设置。不同任务、显示布局之间快速切换。

</td>
<td valign="top">

### ⌨ 自定义快捷键

键盘组合、鼠标中键和侧键均可绑定；支持一键隐藏、切换沉浸模式、播放／暂停、快进／快退、上一集／下一集。输入文字时可暂停全局热键，减少误触。

</td>
</tr>
<tr>
<td valign="top">

### ▶ 网页与媒体辅助

基于 WebView2 打开常见网站，提供标签页、书签、固定网页缩放（25%–500%），并对部分视频网站提供媒体控制兼容支持。

</td>
<td valign="top">

### 🛠 故障恢复与运行日志

标签栏右键可手动重建网页视图；新增或切换标签后的响应检测等待时间可调。运行事件按天记录，旧日志可设置保留 3／7／30 天或关闭自动清理。

</td>
</tr>
</table>

### 两种沉浸方式有什么区别？

| | 圆形挖孔模式 | 整体透明（移入淡化） |
| --- | --- | --- |
| 显示 | 网页画面仍在，**鼠标周围形成透明圆孔** | 保留完整窗口画面，按设置控制透明度 |
| 操作 | 圆孔区域穿透点击后方程序 | 鼠标移入后按设置淡化，默认完全隐藏 |
| 调整 | 挖孔半径、跟随刷新间隔（10–100 毫秒，默认 15 毫秒） | 平时不透明度、移入不透明度 |
| 用途 | 需要边看边操作的文档、视频、游戏等 | 不希望小窗持续挡住操作的桌面多任务 |

默认按 **`0`** 切换沉浸模式，按 **`9`** 隐藏或显示窗口。快捷键可自行修改。

## [v1.5 正式版更新](https://github.com/azurplain/Mini-Window-Browser/releases/tag/1.5)

- 优化设置页滚动和主窗口缩放，减少重复布局和重绘。窄窗口可从菜单访问标签、书签和设置。
- 按 `0` 进入穿透时优先把焦点还给之前操作的窗口。保留圆形挖孔和原有快捷键，可自定义鼠标移入后的不透明度。
- 新增 `Ctrl+L` 定位地址栏、`Ctrl+T` 新建、`Ctrl+W` 关闭、`Ctrl+Shift+T` 撤销上次关闭，支持 `Ctrl+Tab` 和 `Ctrl+Shift+Tab` 切换标签。
- 从「设置 → 日志与诊断」打开日志、按需记录视频统计或复制诊断摘要。点击「赞赏」可查看支付宝和微信赞赏码。
- 默认请求 WebView2 混合视觉宿主。运行日志分别记录请求、网页视图就绪状态及运行时版本。当前无法可靠确认运行时实际采用的宿主模式。

感谢 [Floatingcloud01](https://github.com/Floatingcloud01) 在 [PR #27](https://github.com/azurplain/Mini-Window-Browser/pull/27) 中提供地址栏全选修复。

详细记录请查看 [CHANGELOG.md](https://github.com/azurplain/Mini-Window-Browser/blob/1.5/CHANGELOG.md)。

## 快速开始

**系统要求：** Windows 10／11（推荐 x64），以及 [Microsoft Edge WebView2 Runtime](https://developer.microsoft.com/microsoft-edge/webview2/)。

1. 在 **[最新正式版](https://github.com/azurplain/Mini-Window-Browser/releases/latest)** 下载 `Mini-Window-Browser-v1.5-x64.zip`。
2. 完整解压到可写目录，确保 `XiaoChuang.exe` 和 `WebView2Loader.dll` 位于同一文件夹。
3. 双击 `XiaoChuang.exe`，默认以当前用户权限运行。
4. 把小窗放到合适的位置，访问网页；按 `0` 体验鼠标穿透，或进入设置调整布局与快捷键。

如果目标程序以管理员权限运行，普通权限下的部分热键可能受限。请先检查按键冲突和输入保护设置。

### 默认快捷键

| 按键 | 操作 |
| :---: | --- |
| `0` | 进入／退出沉浸模式 |
| `9` | 隐藏／显示小窗 |
| 波浪号键（\` / ~） | 播放／暂停 |
| `5` | 快退；长按持续倒退 |
| `6` | 快进；长按临时加速 |
| `7` / `8` | 上一个／下一个视频（依网站支持情况） |

键盘按键、鼠标中键／侧键及每项快捷键的启用状态都可以在设置中调整。

## 使用前值得了解

- **共享网页视图：** 多个标签保存网址与标题，但当前版本共用一个 WebView2 控件；切换标签会重新导航，不能把它当作多个独立运行的后台网页。
- **窗口覆盖限制：** 真正的独占全屏程序可能绕过桌面合成；建议在游戏中使用无边框或窗口化全屏。
- **白屏仍可能发生：** 脚本响应检测无法识别所有图形合成异常。遇到网页持续空白时，可在标签栏右键选择“网页白屏 / 无法操作？重建网页视图”。
- **网站兼容性：** 播放器快捷键会受网站实现和页面变更影响，并非适配所有网页。

这些限制不会影响它作为日常网页悬浮辅助窗口的主要用途，也说明了它与完整桌面浏览器的区别。

## 设置、日志与隐私

- `config.ini`：保存窗口设置、书签、场景预设与标签信息。
- `XiaoChuang.exe.WebView2/`：WebView2 用户数据目录，通常包含缓存、Cookie 与网站登录状态。
- `logs/`：按 UTC 日期保存运行事件。点击“设置 → 日志与诊断 → 打开日志文件夹”查看；日志**默认不记录**网址、搜索词、网页标题、输入内容、密码或 Cookie，也不会被小窗自动上传。
- 更换版本前请备份个人配置与 WebView2 数据；正式 ZIP 不包含任何开发者个人数据或测试缓存。

## 从 v1.5 源码构建

请使用 [1.5 标签](https://github.com/azurplain/Mini-Window-Browser/tree/1.5) 对应的源码。默认分支与正式版的代码进度不同。

项目使用 **C++20 / Win32 / Microsoft Edge WebView2**，采用原生 Windows 桌面架构。

请安装带 MSVC v145 和 Windows SDK 的 Visual Studio C++ 桌面开发工具，并在开发者终端中还原 NuGet 依赖。

```powershell
git clone --branch 1.5 https://github.com/azurplain/Mini-Window-Browser.git
Set-Location Mini-Window-Browser
nuget restore .\packages.config -PackagesDirectory .\packages
msbuild .\小窗.slnx /m /t:Rebuild /p:Configuration=Release /p:Platform=x64
```

运行 `x64/Release/XiaoChuang.Tests.exe` 进行核心测试。宿主对照与离屏检查见[本地验证说明](https://github.com/azurplain/Mini-Window-Browser/blob/1.5/tests/LOCAL_TESTING.md)。

主要模块在 `src/` 中，包括 `Application`、`WindowModeController`、`HotkeyManager`、`InputGuard`、`MediaBridge`、`ConfigStore`、`LogStore` 与 `WebViewZoom`。

## 文档与参与

- [使用说明](https://github.com/azurplain/Mini-Window-Browser/blob/1.5/%E7%94%A8%E6%88%B7%E6%89%8B%E5%86%8C.md)：安装、窗口操作、场景预设、视频控制、日志与常见问题。
- [更新日志](https://github.com/azurplain/Mini-Window-Browser/blob/1.5/CHANGELOG.md)：历次功能更新、修复和兼容性说明。
- [问题反馈与功能建议](https://github.com/azurplain/Mini-Window-Browser/issues)：反馈时建议附上复现步骤；需要日志时请先检查隐私。
- [第三方组件许可](https://github.com/azurplain/Mini-Window-Browser/blob/1.5/THIRD_PARTY_NOTICES.txt)：WebView2 和 WIL 的相关声明。

欢迎为日常办公、学习、娱乐和游戏等真实场景提出建议。小窗浏览器会继续围绕**快捷、可控、不妨碍主任务的网页悬浮体验**改进。

## ❤️ 赞赏支持

也可以在小窗的「设置 → 赞赏」查看以下两个码。**软件始终免费开源，赞赏完全自愿。**

<table>
  <tr>
    <th align="center">支付宝</th>
    <th align="center">微信赞赏码</th>
  </tr>
  <tr>
    <td align="center" width="50%"><a href="assets/donations/alipay.jpg"><img src="assets/donations/alipay.jpg" width="260" alt="支付宝收款码"></a></td>
    <td align="center" width="50%"><a href="assets/donations/wechat-reward.png"><img src="assets/donations/wechat-reward.png" width="260" alt="微信赞赏码"></a></td>
  </tr>
</table>

点击图片可查看完整原图；手机上可保存原图后，使用对应应用的扫一扫从相册识别。请在支付前自行核对收款信息。

## 开源许可

本项目以 [GNU GPL v3.0](LICENSE.txt) 许可开源。
