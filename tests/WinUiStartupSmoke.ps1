param([Parameter(Mandatory)][string]$BuildDirectory)

$ErrorActionPreference = 'Stop'
if (-not [Environment]::UserInteractive) { throw 'WinUI smoke requires an interactive Windows session.' }
$stage = Join-Path ([IO.Path]::GetTempPath()) ("XiaoChuang-winui-" + [guid]::NewGuid())
New-Item -ItemType Directory -Path $stage | Out-Null
$processes = @()
try {
    Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class WinUiSmokeNative {
    [DllImport("user32.dll", SetLastError = true)]
    public static extern bool PostMessage(IntPtr window, uint message, UIntPtr wParam, IntPtr lParam);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern IntPtr FindWindow(string cls, string title);
    public static IntPtr FindWindowByClass(string cls) => FindWindow(cls, null);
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
    '<!doctype html><meta charset="utf-8"><title>WinUI smoke</title><p>Local fixture</p>' |
        Set-Content -LiteralPath $page -Encoding utf8
    $url = [Uri]::new($page).AbsoluteUri
    $otherPage = Join-Path $stage 'other.html'
    '<!doctype html><meta charset="utf-8"><title>WinUI second tab</title><p>Other fixture</p>' |
        Set-Content -LiteralPath $otherPage -Encoding utf8
    $home = [Uri]::new($otherPage).AbsoluteUri
    $ini = Join-Path $stage 'config.ini'
    @"
[Settings]
HomeUrl=$home
SystemTray=0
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
    function Is-Page($process, [string]$title) {
        $process.Refresh()
        return (-not $process.HasExited) -and $process.MainWindowTitle.StartsWith($title + ' - ')
    }
    function Is-TabCount([int]$count) {
        return (Get-Content -LiteralPath $ini -Raw) -match "(?m)^TabCount=$count\r?$"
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
    Send-WindowMessage $window 0x0111 1010 # WM_COMMAND / Settings
    $settingsClass = 'XiaoChuangSettingsV14Smoke'
    Wait-Check 'settings window opens' {
        $hwnd = [WinUiSmokeNative]::FindWindowByClass($settingsClass)
        [uint32]$ownerId = 0
        $null = [WinUiSmokeNative]::GetWindowThreadProcessId($hwnd, [ref]$ownerId)
        $ownerId -eq $first.Id -and [WinUiSmokeNative]::IsWindowVisible($hwnd)
    }
    $settingsWindow = [WinUiSmokeNative]::FindWindowByClass($settingsClass)
    Send-WindowMessage $settingsWindow 0x0010 0 # WM_CLOSE
    Wait-Check 'settings window closes' { -not [WinUiSmokeNative]::IsWindowVisible($settingsWindow) }
    Write-Host 'PASS: settings host showed and hid'
    Close-Checked $first
    Write-Host 'PASS: first instance shut down normally'
    $restart = Start-Process -FilePath $exe -WorkingDirectory $stage -PassThru
    $processes += $restart
    Wait-Ready $restart
    Wait-Check 'restart restored page B' { Is-Page $restart 'WinUI second tab' }
    Close-Checked $restart
    Write-Host 'PASS: clean restart and shutdown'
    if ($repeatError) { throw $repeatError }
    Write-Host 'PASS: duplicate launch exited successfully and kept the first instance running'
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
