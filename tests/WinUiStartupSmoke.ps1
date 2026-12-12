param([Parameter(Mandatory)][string]$BuildDirectory)

$ErrorActionPreference = 'Stop'
if (-not [Environment]::UserInteractive) { throw 'WinUI smoke requires an interactive Windows session.' }
$stage = Join-Path ([IO.Path]::GetTempPath()) ("XiaoChuang-winui-" + [guid]::NewGuid())
New-Item -ItemType Directory -Path $stage | Out-Null
$processes = @()
try {
    foreach ($name in 'XiaoChuang.exe', 'WebView2Loader.dll', 'Microsoft.WindowsAppRuntime.Bootstrap.dll') {
        Copy-Item -LiteralPath (Join-Path $BuildDirectory $name) -Destination $stage
    }
    $exe = Join-Path $stage 'XiaoChuang.exe'
    $page = Join-Path $stage 'startup.html'
    '<!doctype html><meta charset="utf-8"><title>WinUI smoke</title><p>Local fixture</p>' |
        Set-Content -LiteralPath $page -Encoding utf8
    $url = [Uri]::new($page).AbsoluteUri
    @"
[Settings]
HomeUrl=$url
SystemTray=0
[Session]
TabCount=1
TabUrl0=$url
TabTitle0=Startup
"@ | Set-Content -LiteralPath (Join-Path $stage 'config.ini') -Encoding ascii

    function Read-ProcessLog($process) {
        $prefix = ' pid=' + $process.Id + ' '
        @(Get-ChildItem -LiteralPath $stage -Filter 'XiaoChuang-*.log' -File -Recurse |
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
    Close-Checked $first
    Write-Host 'PASS: first instance shut down normally'
    $restart = Start-Process -FilePath $exe -WorkingDirectory $stage -PassThru
    $processes += $restart
    Wait-Ready $restart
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
