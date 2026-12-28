# 小窗浏览器 1.5 本地测试

独立开发基线为 `1.4.7`。此分支的默认目标为请求 Window to Visual 的 02，01 用于同代码回退比较。03 仅保留实验代码。正式发布包只包含请求 02 的 x64 版本，说明见[正式版说明](../RELEASE_NOTES-1.5.md)。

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

## 正式构建与离屏验证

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
