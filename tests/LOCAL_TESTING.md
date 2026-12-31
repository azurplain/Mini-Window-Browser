# 小窗浏览器 1.5.2-test.2 本地测试

当前测试分支从[正式版 1.5.1](../RELEASE_NOTES-1.5.1.md) 分出。使用 02 请求 Window to Visual，保留同代码的 01 作为回退。03 仅保留实验代码。本版本用于本地验证，没有发布。

## test.2 的窗口恢复

- 在窗口拖动或缩放结束、无缝最大化切换、透明度滑块数值改变时，记下普通窗口矩形、最大化状态和平时不透明度。临时视频尺寸不作为普通窗口位置。
- `config.ini.window` 为 96 字节的本地辅助文件。两个记录槽轮流写入，数据就绪后再切换序号。恢复时校验坐标、尺寸、不透明度和校验值，并核对磁盘上或后台正在提交的配置。原有 `config.ini.selection` 仍为 32 字节。
- 旧后台任务完成时仅清除自己负责的序号。辅助文件不可用时继续使用原有配置保存路径。窗口恢复不提供断电持久性保证。
- 在三组异常终止时序中同时检查负坐标、尺寸、最大化标志与透明度。另用临时文件验证连续输入、旧任务完成、手动修改、损坏的记录、同名未知文件和反复启动。

## 既有保存与恢复检查

- 拖动或缩放窗口结束，以及透明度滑块停顿后，使用后台快照写入。已有任务忙时只留一次后续请求，收到完成消息再读取最新模型。结构变化和退出仍按顺序完成保存。
- 设置写入失败后等待 250、1000、3000 毫秒，最多自动补试三次。若加载阶段检测到配置损坏，沿用原有写入保护。若完成通知丢失，程序通过 1500 毫秒的计时器检查结果。
- 结构变化未写入时，暂时禁用选中位置标记。重试成功后，旧标记不能用于新列表。覆盖从 A、B、C 中移除 A，B 的序号由 1 变成 0 的场景。
- 核心测试使用 HWND_MESSAGE 接收真实的后台完成消息，不显示窗口。用例还检查迟到的消息、后台任务切换和关闭前的最终保存。强制终止检查只针对测试程序自己的临时子进程。

## 既有功能回归

- 设置滚动时，在一格滚轮动画尚未结束时送入高精度滚动。位移从画面当前位置计算，切换方向和触及边界时不带入上次动画的剩余距离。
- 控制器在修改尺寸或可见性时可能派发新消息。回归检查包含嵌套恢复、替换控制器、相反状态连续交替以及延时重试。最多连续提交 8 次，仍有变动时稍后重新读取窗口状态。自动重试间隔依次为 50、200、800 毫秒。
- 导航或隐藏窗口时撤销旧页面的超时重建，保留手动重建和浏览器进程退出后的恢复。自动重建实际开始后有 60 秒冷却，期间仍会探测响应。同一次自动重建后的页面持续无响应时，不连续重建。
- 组合检查移入前后 0 到 100 的不透明度。实际值相同时停止读取光标。圆孔半径调为零时清除已有区域，不依赖光标查询结果。
- 仅切换已有标签时，停顿 180 毫秒后保存。连续切换按 800 毫秒的时间窗口合并，窗口拖动期间由结束拖动时的完整保存结清。增删标签和正常退出仍直接保存。选中位置会先写入 32 字节的映射文件，计时器到期后再提交完整快照。记录不可用时退回同步保存。
- 核心测试在新建的临时目录中启动无窗口测试子进程，分别在完整写入前、提交后台任务后、解锁并重试成功且完成消息还未处理时自行终止。父进程核对恢复位置、文件占用、异常记录、提交顺序和正常退出。使用测试程序的 `--selection-only` 参数可单独复测。
- 配置基准在临时目录中回放 24 次切换，对比每次保存和合并保存的次数、累计耗时、文件内容和恢复出的当前标签。事件时间为模拟值，文件读写实际执行。
- 用内存画布检查赞赏面板局部刷新、资源缺失后的恢复、反复释放后的 GDI 对象数量和工具栏缓存尺寸。覆盖 96 至 384 DPI 的 9 个档位。该检查不启动程序窗口。

## 无界面复核

需要 MSVC x64 C++ 工具、Windows SDK、PowerShell 7、Node.js 以及已按 `packages.config` 还原的项目依赖。在工作树根目录运行

```powershell
pwsh -NoProfile -File tools/Verify-LocalTest.ps1 -IncludeSmokeBuild
```

输出位于脚本创建的 `lab/verify-*` 独立目录。该脚本不会启动 GUI，也不会运行 `WindowSmoke.ps1`。它执行以下工作。

- 构建并运行核心测试与隔离配置读写基准。
- 通过 Node.js 和模拟文档验证从核心程序导出的媒体脚本，以及离线对照页的播放选择和计数逻辑。
- 在内存设备上下文中绘制工具栏，检查字体尺寸、区域、颜色对比度与 GDI 对象数量。以数据文件方式映射 B 版 EXE，检查浅色和深色下赞赏码的显示与四周留白。
- 构建 `B` 和 `A` 下的 x64 Release 程序。可选的 `smokeB` 仅检查条件编译路径，不能替代交付程序。
- 核对 PE 架构、版本、asInvoker 清单、互斥量、宿主请求标志和加载器指纹。

02 与 01 分别使用 `WindowToVisual=true` 和 `false`，均使用 `LocalHostTest=true`、`VisualHost=false`、`SmokeTestAsInvoker=false`。不要混用用户目录。启动日志中的 `configured` 表示请求配置结果，`actual=unknown` 表示实际模式缺少可靠的回读证据。参阅[微软宿主说明](https://learn.microsoft.com/en-us/microsoft-edge/webview2/concepts/windowed-vs-visual-hosting)。

## 正式版 1.5.1 的构建参考

以下命令仅用于复现历史标签 `1.5.1` 的正式构建。本地测试使用上面的验证脚本。

在已还原依赖的开发者终端中编译 x64 Release。使用新的独立输出目录，保留默认的混合视觉宿主请求，关闭本地实例和冒烟测试开关。

```powershell
$out = Join-Path $PWD ('lab\release-' + [guid]::NewGuid().ToString('N'))
msbuild .\小窗.vcxproj /m /p:Configuration=Release /p:Platform=x64 /p:LocalHostTest=false /p:SmokeTestAsInvoker=false /p:WindowToVisual=true /p:VisualHost=false /p:TreatWarningAsError=true "/p:OutDir=$out\app\" "/p:IntDir=$out\objapp\"
if ($LASTEXITCODE) { throw 'Application build failed' }
msbuild .\tests\RenderTests.vcxproj /m /p:Configuration=Release /p:Platform=x64 "/p:OutDir=$out\render\" "/p:IntDir=$out\objrender\"
if ($LASTEXITCODE) { throw 'Render test build failed' }
& "$out\render\RenderTests.exe" "$out\render" "$out\app\XiaoChuang.exe"
if ($LASTEXITCODE) { throw 'Offscreen checks failed' }
```

赞赏码的取景区域固定在 `src/SupportCodes.cpp`。变更仓库原图时需核对原图尺寸、取景区域和扫码内容。内存绘制只能验证画面，微信赞赏码仍需通过微信实扫确认。

## 手动体验材料

`tests/HostCheck.html` 可单独使用，也可以放在两段名为 `30.mp4` 和 `60.mp4` 的测试片旁。视频不纳入 Git。若需重建相同规格的本地静音片源，可在空的测试材料目录中用已有的 FFmpeg 执行

```powershell
foreach ($fps in 30,60) {
    ffmpeg -n -f lavfi -i "testsrc2=size=1280x720:rate=$fps" -t 24 -an -c:v libx264 -pix_fmt yuv420p -movflags +faststart "$fps.mp4"
}
```

不同编码器版本生成的文件可能不同。对比时两版应共用同一份片源。先关闭另一版，粘贴本地 HTML 的绝对盘符路径到地址栏，打开后手动点击片源。若 Runtime 限制相对路径媒体加载，可在页面选择同一份本机视频。无需放宽本地文件权限。

同机比较时保持窗口、DPI、视频、运行时、设置一致。区分播放器累计帧数、丢帧增量、窗口区域生效耗时以及屏幕呈现结果。实际焦点、输入法、穿透、透明、跨屏、白屏和长时间播放仍需单独验证。
