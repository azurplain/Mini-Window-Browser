param(
    [Parameter(Mandatory)][string]$BuildDirectory,
    [switch]$DesktopInput
)

$ErrorActionPreference = 'Stop'
if (-not [Environment]::UserInteractive) { throw 'WinUI smoke requires an interactive Windows session.' }
$stage = Join-Path ([IO.Path]::GetTempPath()) ("XiaoChuang-winui-" + [guid]::NewGuid())
New-Item -ItemType Directory -Path $stage | Out-Null
$processes = @()
try {
    Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes
    if ($DesktopInput) {
        Add-Type -AssemblyName System.Windows.Forms, System.Drawing
        Add-Type -Path (Join-Path $PSScriptRoot 'WinUiDesktopInput.cs') -ReferencedAssemblies System.Windows.Forms, System.Drawing
        . (Join-Path $PSScriptRoot 'WinUiDesktopChecks.ps1')
    }
    Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class WinUiSmokeNative {
    [DllImport("user32.dll", SetLastError = true)]
    public static extern bool SetWindowPos(IntPtr window, IntPtr after, int x, int y,
        int width, int height, uint flags);
    [DllImport("user32.dll", SetLastError = true)]
    public static extern bool PostMessage(IntPtr window, uint message, UIntPtr wParam, IntPtr lParam);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern IntPtr FindWindow(string cls, string title);
    public static IntPtr FindWindowByClass(string cls) { return FindWindow(cls, null); }
    [DllImport("user32.dll")]
    public static extern bool SetForegroundWindow(IntPtr window);
    [DllImport("user32.dll", SetLastError = true)]
    private static extern IntPtr SendMessageTimeout(IntPtr window, uint message, UIntPtr wParam,
        IntPtr lParam, uint flags, uint timeout, out UIntPtr result);
    public static int ReadCursorFlags(IntPtr window) {
        UIntPtr result;
        return SendMessageTimeout(window, 0x804C, UIntPtr.Zero, IntPtr.Zero, 2, 1000, out result)
            == IntPtr.Zero ? -1 : unchecked((int)result.ToUInt64());
    }
    public static bool IsTypingGuardActive(IntPtr window) {
        UIntPtr result;
        return SendMessageTimeout(window, 0x8045, UIntPtr.Zero, IntPtr.Zero, 2, 1000, out result)
            != IntPtr.Zero && result.ToUInt64() == 3;
    }
    [StructLayout(LayoutKind.Sequential)]
    private struct GuiThreadInfo {
        public uint Size, Flags;
        public IntPtr Active, Focus, Capture, MenuOwner, MoveSize, Caret;
        public int Left, Top, Right, Bottom;
    }
    [DllImport("user32.dll")]
    private static extern bool GetGUIThreadInfo(uint threadId, ref GuiThreadInfo info);
    public static bool IsMenuOpen(IntPtr window) {
        uint pid;
        uint tid = GetWindowThreadProcessId(window, out pid);
        var info = new GuiThreadInfo { Size = (uint)Marshal.SizeOf(typeof(GuiThreadInfo)) };
        return tid != 0 && GetGUIThreadInfo(tid, ref info) &&
            (info.Flags & 4) != 0 && info.MenuOwner == window;
    }
    [DllImport("user32.dll")]
    public static extern bool IsWindowVisible(IntPtr window);
    [DllImport("user32.dll")]
    public static extern uint GetWindowThreadProcessId(IntPtr window, out uint processId);
}
'@

    foreach ($name in 'XiaoChuang.exe', 'WebView2Loader.dll', 'Microsoft.WindowsAppRuntime.Bootstrap.dll') {
        Copy-Item -LiteralPath (Join-Path $BuildDirectory $name) -Destination $stage
    }
    $exe = Join-Path $stage 'XiaoChuang.exe'
    $page = Join-Path $stage 'startup.html'
    '<!doctype html><meta charset="utf-8"><title>WinUI smoke</title><style>html{background:#1b684f}</style><script>let n=0;document.addEventListener("click",()=>document.title="WinUI clicked "+(++n))</script>' |
        Set-Content -LiteralPath $page -Encoding utf8
    $url = [Uri]::new($page).AbsoluteUri
    $otherPage = Join-Path $stage 'other.html'
    '<!doctype html><meta charset="utf-8"><title>WinUI second tab</title><p>Other fixture</p>' |
        Set-Content -LiteralPath $otherPage -Encoding utf8
    $homeUri = [Uri]::new($otherPage).AbsoluteUri
    $ini = Join-Path $stage 'config.ini'
    @"
[Settings]
HomeUrl=$homeUri
SystemTray=0
ImmersionStyle=0
HoleRadius=45
AutoHideOpacityPercent=65
SnapThreshold=20
AutoPause=1
DisableHkOnTyping=1
[Session]
TabCount=1
TabUrl0=$url
TabTitle0=Startup
"@ | Set-Content -LiteralPath $ini -Encoding ascii

    function Read-ProcessLog($process) {
        $prefix = ' pid=' + $process.Id + ' '
        $logDir = Join-Path $stage 'logs'
        if (-not (Test-Path -LiteralPath $logDir)) { return '' }
        @(Get-ChildItem -LiteralPath $logDir -Filter 'XiaoChuang-*.log' -File |
            Get-Content | Where-Object { $_.Contains($prefix) }) -join "`n"
    }
    function Wait-Ready($process) {
        $deadline = [DateTime]::UtcNow.AddSeconds(55)
        do {
            $process.Refresh()
            if ($process.HasExited) { throw "Startup exited: $($process.ExitCode)" }
            $log = Read-ProcessLog $process
            if ($process.MainWindowHandle -ne 0 -and
                $log -match 'ui\.winui\.toolbar\.ready' -and
                $log -match 'navigation\.completed .*success=1\b') { return }
            Start-Sleep -Milliseconds 250
        } while ([DateTime]::UtcNow -lt $deadline)
        throw 'Timed out waiting for the WinUI toolbar and successful navigation to the local page.'
    }
    function Wait-Check([string]$name, [scriptblock]$check) {
        $deadline = [DateTime]::UtcNow.AddSeconds(20)
        do {
            if (& $check) { return }
            Start-Sleep -Milliseconds 200
        } while ([DateTime]::UtcNow -lt $deadline)
        throw "Timed out: $name"
    }
    function Send-WindowMessage([IntPtr]$window, [uint32]$msg, [uint32]$arg, [int]$value = 0) {
        if (-not [WinUiSmokeNative]::PostMessage($window, $msg, [UIntPtr]::new($arg), [IntPtr]::new($value))) {
            throw ("PostMessage failed {0:X}: {1}" -f $msg, [Runtime.InteropServices.Marshal]::GetLastWin32Error())
        }
    }
    function Get-Control([IntPtr]$window, [string]$id) {
        $root = [Windows.Automation.AutomationElement]::FromHandle($window)
        $condition = [Windows.Automation.PropertyCondition]::new(
            [Windows.Automation.AutomationElement]::AutomationIdProperty, $id)
        $root.FindFirst([Windows.Automation.TreeScope]::Descendants, $condition)
    }
    function Is-Page($process, [string]$title) {
        $process.Refresh()
        return (-not $process.HasExited) -and $process.MainWindowTitle.StartsWith($title + ' - ')
    }
    function Is-TabCount([int]$count) {
        return (Get-Content -LiteralPath $ini -Raw) -match "(?m)^TabCount=$count\r?$"
    }
    function Get-Rectangle([string]$line, [string]$name) {
        $match = [regex]::Match($line, ('(?:^| )' + $name + '=\((-?\d+),(-?\d+),(\d+),(\d+)\)'))
        if (-not $match.Success) { throw "Missing rectangle $name from mode log: $line" }
        @(1..4 | ForEach-Object { [int]$match.Groups[$_].Value })
    }
    function Test-ImmersionEdges($process) {
        $process.Refresh()
        $window = $process.MainWindowHandle
        $geometry = @((Read-ProcessLog $process) -split '\r?\n' | Where-Object { $_ -match 'window\.restore\.applied' })[-1]
        $monitor = Get-Rectangle $geometry 'monitor'
        $size = [Math]::Min(650, $monitor[2] - 16)
        foreach ($gap in 0, 5) {
            # The five-pixel offset is a controlled equivalent of a Ctrl drag
            # that ends inside snap distance without touching the monitor edge.
            $x = $monitor[0] + $gap
            $y = $monitor[1] + 100
            if (-not [WinUiSmokeNative]::SetWindowPos($window, [IntPtr]::Zero,
                $x, $y, $size, 420, 0x14)) { throw 'Could not place test window.' }
            $oldCount = @((Read-ProcessLog $process) -split '\r?\n' |
                Where-Object { $_ -match 'window\.mode\.changed mode=immersion_hole' }).Count
            Send-WindowMessage $window 0x0312 101 # WM_HOTKEY / Immersion
            Wait-Check 'entered circular immersion' {
                @((Read-ProcessLog $process) -split '\r?\n' |
                    Where-Object { $_ -match 'window\.mode\.changed mode=immersion_hole' }).Count -gt $oldCount
            }
            $lines = (Read-ProcessLog $process) -split '\r?\n'
            $from = @($lines | Where-Object { $_ -match 'window\.mode\.before mode=normal .*action=immersion' })[-1]
            $to = @($lines | Where-Object { $_ -match 'window\.mode\.changed mode=immersion_hole' })[-1]
            $original = Get-Rectangle $from 'window'
            if ($original[0] -ne $x) { throw "Win32 test window did not reach the intended x=$x." }
            $beforePage = Get-Rectangle $from 'webview_client'
            $afterPage = Get-Rectangle $to 'webview_client'
            $immersedRect = Get-Rectangle $to 'window'
            $expectedX = if ($gap -eq 0) { $monitor[0] } else { $x + $beforePage[0] }
            if ($immersedRect[0] -ne $expectedX -or
                $beforePage[2] -ne $afterPage[2] -or $beforePage[3] -ne $afterPage[3]) {
                throw "Unexpected immersive geometry (gap=$gap): $from / $to"
            }
            Start-Sleep -Milliseconds 300 # Production debounce for the same window hotkey
            $restoreCount = @($lines | Where-Object { $_ -match 'window\.mode\.changed mode=normal ' }).Count
            Send-WindowMessage $window 0x0312 101
            Wait-Check 'returned from immersion' {
                @((Read-ProcessLog $process) -split '\r?\n' |
                    Where-Object { $_ -match 'window\.mode\.changed mode=normal ' }).Count -gt $restoreCount
            }
            $restored = @((Read-ProcessLog $process) -split '\r?\n' |
                Where-Object { $_ -match 'window\.mode\.changed mode=normal ' })[-1]
            if (((Get-Rectangle $restored 'window') -join ',') -ne ($original -join ',')) {
                throw "Leaving immersion did not restore original Win32 geometry (gap=$gap)."
            }
            Start-Sleep -Milliseconds 300
        }
        Write-Host 'PASS: Windows HWND/WebView2 bounds for exact edge docking and a five-pixel gap'
    }
    function Close-Checked($process) {
        $process.Refresh()
        if (-not $process.CloseMainWindow()) { throw "Could not post WM_CLOSE to $($process.Id)." }
        if (-not $process.WaitForExit(12000)) { throw 'Normal shutdown timed out.' }
        if ($process.ExitCode -ne 0) { throw "Normal shutdown returned $($process.ExitCode)." }
        if ((Read-ProcessLog $process) -notmatch 'application\.shutdown') {
            throw 'No application.shutdown event after closing the window.'
        }
    }

    $first = Start-Process -FilePath $exe -WorkingDirectory $stage -PassThru
    $processes += $first
    Wait-Ready $first
    Write-Host 'PASS: first launch, toolbar attached, local WebView2 navigation completed'
    $second = Start-Process -FilePath $exe -WorkingDirectory $stage -PassThru
    $processes += $second
    $repeatError = $null
    if (-not $second.WaitForExit(12000)) { $repeatError = 'Duplicate launch did not exit.' }
    elseif ($second.ExitCode -ne 0) { $repeatError = "Duplicate launch returned $($second.ExitCode), not success." }
    if ($first.HasExited) { throw 'First instance exited during duplicate launch.' }
    if (-not $repeatError) { Write-Host 'PASS: duplicate launch exited successfully and kept the first instance running' }
    # Deliver the same messages that the toolbar callbacks enqueue; this
    # exercises the running browser and session but isn't a visual input test.
    $first.Refresh()
    $window = $first.MainWindowHandle
    Send-WindowMessage $window 0x0111 1003 # WM_COMMAND / AddTab
    Wait-Check 'new tab and local page B' { (Is-Page $first 'WinUI second tab') -and (Is-TabCount 2) }
    Send-WindowMessage $window 0x805A 0 0 # WM_APP+90 / Select tab 0
    Wait-Check 'switch to local page A' { Is-Page $first 'WinUI smoke' }
    Send-WindowMessage $window 0x805A 1 0 # WM_APP+90 / Close tab 0
    Wait-Check 'close active tab and return to B' { (Is-Page $first 'WinUI second tab') -and (Is-TabCount 1) }
    Write-Host 'PASS: tab creation, switching and closing, driven via window messages'
    Wait-Check 'WinUI address box and Go button appear in UI Automation' {
        (Get-Control $window 'Browser.Address') -and (Get-Control $window 'Browser.Go')
    }
    [void][WinUiSmokeNative]::SetForegroundWindow($window)
    $address = Get-Control $window 'Browser.Address'
    $address.SetFocus()
    Wait-Check 'focused WinUI address box suppresses global hotkeys' {
        [WinUiSmokeNative]::IsTypingGuardActive($window)
    }
    $addressValue = $address.GetCurrentPattern([Windows.Automation.ValuePattern]::Pattern)
    $addressValue.SetValue($url)
    $go = Get-Control $window 'Browser.Go'
    $go.GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke()
    Wait-Check 'WinUI address and Go navigate to page A' { Is-Page $first 'WinUI smoke' }
    Write-Host 'PASS: address box focus, hotkey suppression and address navigation via UI Automation'
    $keyboardError = $null
    $desktopErrors = @()
    if ($DesktopInput) {
        try {
            Assert-KeyboardNavigation $first $homeUri 'WinUI second tab'
            Assert-KeyboardNavigation $first $url 'WinUI smoke'
            Write-Host 'PASS: real Ctrl+A, keyboard address entry and Enter in both directions'
        } catch {
            $keyboardError = $_.Exception.Message
            Write-Warning $keyboardError
            # Keep independent desktop scenarios running and retain the
            # original keyboard assertion as a failure at the end.
            $control = Get-Control $window 'Browser.Address'
            $control.GetCurrentPattern([Windows.Automation.ValuePattern]::Pattern).SetValue($url)
            $go = Get-Control $window 'Browser.Go'
            $go.GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke()
            Wait-Check 'restore fixture after failed keyboard regression' { Is-Page $first 'WinUI smoke' }
        }
    }
    # All primary toolbar commands must have direct, accessible controls.
    foreach ($entry in @('Browser.Star','Browser.Bookmarks','Browser.Presets','Browser.Settings')) {
        Wait-Check "direct toolbar entry $entry" {
            $control = Get-Control $window $entry
            $control -and -not $control.Current.IsOffscreen -and $control.Current.IsEnabled
        }
    }
    # Bookmarks has always opened a quick-access menu; management is its
    # last item. Do not change the existing user interaction to satisfy a test.
    if ($DesktopInput) {
        [void][WinUiSmokeNative]::SetForegroundWindow($window)
        (Get-Control $window 'Browser.Bookmarks').GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke()
        Wait-Check 'bookmark quick-access menu opens' { [WinUiSmokeNative]::IsMenuOpen($window) }
        [WinUiDesktopInput]::Press(0x23) # End selects the final Manage bookmarks item
        [WinUiDesktopInput]::Press(0x0D) # Enter
        Wait-Check 'bookmark management opens from the quick-access menu' {
            $popup = [WinUiSmokeNative]::FindWindowByClass('XiaoChuangBookmarksV14Smoke')
            $popup -and [WinUiSmokeNative]::IsWindowVisible($popup)
        }
        Send-WindowMessage ([WinUiSmokeNative]::FindWindowByClass('XiaoChuangBookmarksV14Smoke')) 0x0010 0
        Wait-Check 'bookmark management closes' {
            -not [WinUiSmokeNative]::IsWindowVisible([WinUiSmokeNative]::FindWindowByClass('XiaoChuangBookmarksV14Smoke'))
        }
        Write-Host 'PASS: direct bookmark button, original quick-access menu and management window'
    }
    foreach ($entry in @(
        @{ Id='Browser.Presets'; Class='XiaoChuangPresetsV14Smoke' }
    )) {
        (Get-Control $window $entry.Id).GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke()
        Wait-Check "direct entry $($entry.Id) opens its dialog" {
            $popup = [WinUiSmokeNative]::FindWindowByClass($entry.Class)
            $popup -and [WinUiSmokeNative]::IsWindowVisible($popup)
        }
        Send-WindowMessage ([WinUiSmokeNative]::FindWindowByClass($entry.Class)) 0x0010 0
        Wait-Check "dialog $($entry.Id) closes" {
            -not [WinUiSmokeNative]::IsWindowVisible([WinUiSmokeNative]::FindWindowByClass($entry.Class))
        }
    }
    (Get-Control $window 'Browser.Settings').GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke()
    $settingsClass = 'XiaoChuangSettingsV14Smoke'
    Wait-Check 'settings window opens' {
        $hwnd = [WinUiSmokeNative]::FindWindowByClass($settingsClass)
        [uint32]$ownerId = 0
        $null = [WinUiSmokeNative]::GetWindowThreadProcessId($hwnd, [ref]$ownerId)
        $ownerId -eq $first.Id -and [WinUiSmokeNative]::IsWindowVisible($hwnd)
    }
    $settingsWindow = [WinUiSmokeNative]::FindWindowByClass($settingsClass)
    Wait-Check 'settings toggle appears in UI Automation' { Get-Control $settingsWindow 'Settings.2006' }
    $autoPause = Get-Control $settingsWindow 'Settings.2006'
    $toggle = $autoPause.GetCurrentPattern([Windows.Automation.TogglePattern]::Pattern)
    if ($toggle.Current.ToggleState -ne [Windows.Automation.ToggleState]::On) {
        throw 'AutoPause did not load its initial state.'
    }
    $toggle.Toggle()
    Wait-Check 'settings toggle persists to config' {
        (Get-Content -LiteralPath $ini -Raw) -match '(?m)^AutoPause=0\r?$'
    }
    Write-Host 'PASS: visible settings toggle persisted its new value'
    if ($DesktopInput) {
        try { Test-DesktopSettingsScroll $settingsWindow }
        catch { $desktopErrors += $_.Exception.Message; Write-Warning $_.Exception.Message }
    }
    Send-WindowMessage $settingsWindow 0x0010 0 # WM_CLOSE
    Wait-Check 'settings window closes' { -not [WinUiSmokeNative]::IsWindowVisible($settingsWindow) }
    Write-Host 'PASS: settings host showed and hid'
    Close-Checked $first
    Write-Host 'PASS: first instance shut down normally'
    $restart = Start-Process -FilePath $exe -WorkingDirectory $stage -PassThru
    $processes += $restart
    Wait-Ready $restart
    Wait-Check 'restart restored the address-bar page' { Is-Page $restart 'WinUI smoke' }
    $restart.Refresh()
    Send-WindowMessage $restart.MainWindowHandle 0x0111 1010
    Wait-Check 'settings on restart restored the changed toggle' {
        $hwnd = [WinUiSmokeNative]::FindWindowByClass($settingsClass)
        if (-not $hwnd) { return $false }
        $control = Get-Control $hwnd 'Settings.2006'
        if (-not $control) { return $false }
        $pattern = $control.GetCurrentPattern([Windows.Automation.TogglePattern]::Pattern)
        $pattern.Current.ToggleState -eq [Windows.Automation.ToggleState]::Off
    }
    Send-WindowMessage ([WinUiSmokeNative]::FindWindowByClass($settingsClass)) 0x0010 0
    Write-Host 'PASS: updated setting restored into the visible control after restart'
    Wait-Check 'settings host hidden before geometry smoke' {
        -not [WinUiSmokeNative]::IsWindowVisible([WinUiSmokeNative]::FindWindowByClass($settingsClass))
    }
    if ($DesktopInput) {
        Test-WebViewDesktopClick $restart 'WinUI clicked 1'
        Test-DesktopFrame $restart
    }
    Test-ImmersionEdges $restart
    $restart.Refresh()
    Send-WindowMessage $restart.MainWindowHandle 0x8044 0 # WM_APP+68 / RecreateWebView
    Wait-Check 'WebView2 recreation loaded the local page' {
        (Read-ProcessLog $restart) -match 'webview\.recovery\.begin' -and
        (Read-ProcessLog $restart) -match 'navigation\.completed generation=[2-9] .*success=1\b'
    }
    Write-Host 'PASS: rebuilt WebView2 controller navigated successfully'
    if ($DesktopInput) {
        try { Test-DesktopImmersion $restart $false }
        catch { $desktopErrors += $_.Exception.Message; Write-Warning $_.Exception.Message }
    }
    $restart.Refresh()
    $window = $restart.MainWindowHandle
    $beforeCpu = $restart.TotalProcessorTime.TotalMilliseconds
    $elapsed = [Diagnostics.Stopwatch]::StartNew()
    for ($i = 0; $i -lt 12; ++$i) { Send-WindowMessage $window 0x0111 1003 }
    Wait-Check 'twelve queued tab creations completed' { (Is-TabCount 13) -and (Is-Page $restart 'WinUI second tab') }
    Send-WindowMessage $window 0x805A 3 # WM_APP+90 / Close all tabs
    Wait-Check 'close all tabs restored a usable home tab' { (Is-TabCount 1) -and (Is-Page $restart 'WinUI second tab') }
    $restart.Refresh()
    Write-Host ('PASS: 12 queued tab creates and close-all; elapsed_ms={0} app_cpu_ms={1:F0} app_working_set_mib={2:F1}' -f
        $elapsed.ElapsedMilliseconds, ($restart.TotalProcessorTime.TotalMilliseconds - $beforeCpu),
        ($restart.WorkingSet64 / 1MB))
    if ($DesktopInput -and $env:XC_DESKTOP_SOAK_SECONDS) {
        Test-DesktopSoak $restart ([int]$env:XC_DESKTOP_SOAK_SECONDS) $url
    }
    Close-Checked $restart
    Write-Host 'PASS: clean restart and shutdown'
    if ($DesktopInput) {
        (Get-Content -LiteralPath $ini -Raw) -replace '(?m)^ImmersionStyle=0\r?$', 'ImmersionStyle=1' |
            Set-Content -LiteralPath $ini -Encoding ascii
        $autoProcess = Start-Process -FilePath $exe -WorkingDirectory $stage -PassThru
        $processes += $autoProcess
        Wait-Ready $autoProcess
        try { Test-DesktopImmersion $autoProcess $true }
        catch { $desktopErrors += $_.Exception.Message; Write-Warning $_.Exception.Message }
        Close-Checked $autoProcess
    }
    # Simulate an incomplete portable package without changing the installed
    # runtime or the normal build's directory.
    $missingBootstrap = Join-Path $stage 'missing-bootstrap'
    New-Item -ItemType Directory -Path $missingBootstrap | Out-Null
    foreach ($name in 'XiaoChuang.exe', 'WebView2Loader.dll') {
        Copy-Item -LiteralPath (Join-Path $BuildDirectory $name) -Destination $missingBootstrap
    }
    $missingExe = Join-Path $missingBootstrap 'XiaoChuang.exe'
    $missingProcess = Start-Process -FilePath $missingExe -WorkingDirectory $missingBootstrap -PassThru
    $processes += $missingProcess
    Wait-Check 'incomplete package shows a WinUI runtime error instead of the browser' {
        $missingProcess.Refresh()
        if ($missingProcess.HasExited) { throw "Missing-bootstrap launch exited before showing its error: $($missingProcess.ExitCode)" }
        $missingProcess.MainWindowTitle.StartsWith('WinUI 3')
    }
    if (-not $missingProcess.CloseMainWindow() -or -not $missingProcess.WaitForExit(5000) -or
        $missingProcess.ExitCode -ne 1 -or (Test-Path -LiteralPath (Join-Path $missingBootstrap 'config.ini'))) {
        throw 'The missing-bootstrap launch did not fail cleanly without creating config.ini.'
    }
    Write-Host 'PASS: missing bootstrap DLL shows a runtime error and exits without overwriting settings'
    if ($repeatError) { throw $repeatError }
    if ($keyboardError) { $desktopErrors += $keyboardError }
    if ($desktopErrors) { throw ($desktopErrors -join [Environment]::NewLine) }
} finally {
    foreach ($process in $processes) {
        if (-not $process.HasExited) {
            Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue
            $null = $process.WaitForExit(4000)
        }
    }
    Get-ChildItem -LiteralPath $stage -Filter 'XiaoChuang-*.log' -File -Recurse |
        ForEach-Object { Get-Content -LiteralPath $_.FullName | Write-Host }
    Remove-Item -LiteralPath $stage -Recurse -Force -ErrorAction SilentlyContinue
}
