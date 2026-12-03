# 小窗浏览器 v1.4.7-test.3（预发行版）

这是一版面向问题排查的测试版。在 **v1.4.7-test.2** 沉浸贴边、关闭重启位置恢复修复的基础上，增加了**更详细、低开销、保护隐私的窗口日志**。

**正式版仍为 v1.4.6；test.1、test.2 和正式版都不会被此测试版替换。**

## 用人话说更新了什么？

- **更容易查清窗口为什么移动**：启动时记录保存的窗口坐标、实际恢复坐标和当前屏幕物理边界、任务栏工作区。
- **更容易查清沉浸空洞**：普通/沉浸/最大化切换时记录前后位置、窗口尺寸、DPI、窗口缩放边框宽度、WebView2 实际内容区域。
- **更容易查清吸附异常**：拖动开始和结束各记录一次，另记录最后一次自动吸附位置，以及这一轮拖动是否按过 Ctrl。不会一边移动鼠标一边不断写日志。
- **其他关键场景**：DPI 切换、视频全屏进入/退出及比例适配、隐藏/恢复、应用场景预设、保存位置和关闭窗口前状态。
- **日志容量**：单日日志文件的安全上限从 **8 MiB** 放宽到 **16 MiB**。原有的 3/7/30 天自动清理和非日志文件保护保持不变；日志不记录网页 URL、标题、Cookie、输入文本、鼠标逐帧位置等隐私信息。

示例事件名称：`window.restore.applied`、`window.mode.changed`、`window.drag.end`、`window.snap`、`window.geometry.saved`、`window.dpi.changed`、`window.webview.bounds`。

## 如何测试

1. 完整解压 `Mini-Window-Browser-v1.4.7-test.3-x64.zip` 到独立目录。不要覆盖之前的正式版或测试版文件；如复用配置，先备份 `config.ini` 和 WebView2 用户数据。
2. 将窗口拖至屏幕左、右、底部、四角，测试 Ctrl 跳过吸附；进入/退出沉浸模式；贴近任务栏关闭再启动。
3. 在“设置 → 运行日志”打开日志文件夹，找到当日 `XiaoChuang-YYYY-MM-DD.log`，可以直接把此日志与截图附在反馈中。
4. 发生问题时，重点提供 `window.*` 行与发生问题的时间，避免分享整个配置文件或浏览数据。
5. 如需回退，可使用 [v1.4.7-test.2](https://github.com/azurplain/Mini-Window-Browser/releases/tag/v1.4.7-test.2) 或 [v1.4.6 正式版](https://github.com/azurplain/Mini-Window-Browser/releases/tag/1.4.6)。

## 验证边界

GitHub Actions 负责 Windows x64/v143 编译、核心单元测试、PowerShell 冒烟脚本语法检查和发行包校验。日志存在性的冒烟断言编写在 `tests/WindowSmoke.ps1` 中，但不应把脚本语法检查等同于 GUI 实机冒烟通过。商业网站、跨多显示器、不同桌面缩放和管理员权限等运行情景仍需反馈。

原项目：https://github.com/azurplain/Mini-Window-Browser
