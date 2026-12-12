# Dot-sourced by WinUiStartupSmoke.ps1 in the interactive Windows runner.
function Assert-KeyboardNavigation($process, [string]$target, [string]$title) {
    $process.Refresh()
    $hwnd = $process.MainWindowHandle
    [void][WinUiSmokeNative]::SetForegroundWindow($hwnd)
    (Get-Control $hwnd 'Browser.Address').SetFocus()
    Wait-Check 'address box ready for keyboard input' {
        [WinUiDesktopInput]::GetForegroundWindow() -eq $hwnd -and
            [WinUiSmokeNative]::IsTypingGuardActive($hwnd)
    }
    [WinUiDesktopInput]::ReplaceAddressAndEnter($target)
    Wait-Check 'Ctrl+A replaced address and Enter reached the requested page' { Is-Page $process $title }
}

function Test-WebViewDesktopClick($process, [string]$expected) {
    $process.Refresh()
    $hwnd = $process.MainWindowHandle
    [void][WinUiSmokeNative]::SetForegroundWindow($hwnd)
    $view = [WinUiDesktopInput]::Bounds($hwnd)
    $x = [int](($view.Left + $view.Right) / 2)
    $y = [int](($view.Top + $view.Bottom) / 2)
    Wait-Check 'the local WebView fixture paints its known color on the desktop' {
        [WinUiDesktopInput]::DesktopColorNear($x, $y, 27, 104, 79)
    }
    [WinUiDesktopInput]::Click($x, $y)
    Wait-Check 'desktop click reached the WebView DOM' { Is-Page $process $expected }
    Write-Host 'PASS: pixels painted by WebView2 and a real desktop mouse click reached the page'
}

function Test-DesktopImmersion($process, [bool]$autoHide) {
    $process.Refresh()
    $hwnd = $process.MainWindowHandle
    $normal = [WinUiDesktopInput]::Bounds($hwnd)
    $sink = [WinUiDesktopInput+ClickSink]::new($normal.Left, $normal.Top,
        $normal.Right - $normal.Left, $normal.Bottom - $normal.Top)
    try {
        [void][WinUiSmokeNative]::SetForegroundWindow($hwnd)
        Start-Sleep -Milliseconds 400
        [WinUiDesktopInput]::Press(0x30) # The normal user-facing 0 shortcut.
        $mode = if ($autoHide) { 'immersion_autohide' } else { 'immersion_hole' }
        Wait-Check "global hotkey enters $mode" {
            (Read-ProcessLog $process) -match "window\.mode\.changed mode=$mode "
        }
        $immersed = [WinUiDesktopInput]::Bounds($hwnd)
        $centerX = [int](($immersed.Left + $immersed.Right) / 2)
        $centerY = [int](($immersed.Top + $immersed.Bottom) / 2)
        [void][WinUiDesktopInput]::SetCursorPos($centerX, $centerY)
        if ($autoHide) {
            Wait-Check 'hover makes the layered window fully transparent' { [WinUiDesktopInput]::Alpha($hwnd) -eq 0 }
        } else {
            $cx = $centerX - $immersed.Left
            $cy = $centerY - $immersed.Top
            Wait-Check 'circular window region excludes cursor but preserves nearby content' {
                [WinUiDesktopInput]::RegionPoint($hwnd, $cx, $cy) -eq 0 -and
                    [WinUiDesktopInput]::RegionPoint($hwnd, ($cx + 75), $cy) -eq 1
            }
            [void][WinUiDesktopInput]::SetCursorPos(($centerX + 75), $centerY)
            Wait-Check 'hole follows pointer, old center becomes visible again' {
                [WinUiDesktopInput]::RegionPoint($hwnd, $cx, $cy) -eq 1 -and
                    [WinUiDesktopInput]::RegionPoint($hwnd, ($cx + 75), $cy) -eq 0
            }
        }
        [WinUiDesktopInput]::Click($centerX, $centerY)
        Wait-Check 'desktop mouse click reached the independent window underneath' { $sink.Clicks -eq 1 }
        [void][WinUiDesktopInput]::SetCursorPos(($immersed.Left + 8), ($normal.Top + 10))
        if ($autoHide) {
            Wait-Check 'leaving restores the configured 65 percent opacity' { [WinUiDesktopInput]::Alpha($hwnd) -eq 166 }
        } else {
            [void][WinUiDesktopInput]::SetCursorPos(($immersed.Right + 60), $centerY)
            Wait-Check 'moving far outside clears the circular clipping region' {
                [WinUiDesktopInput]::RegionPoint($hwnd, 15, 15) -eq -1
            }
        }
        $normalBefore = @(((Read-ProcessLog $process) -split '\r?\n') |
            Where-Object { $_ -match 'window\.mode\.changed mode=normal ' }).Count
        [WinUiDesktopInput]::Press(0x30)
        Wait-Check 'global hotkey restores the title and toolbar' {
            @(((Read-ProcessLog $process) -split '\r?\n') |
                Where-Object { $_ -match 'window\.mode\.changed mode=normal ' }).Count -gt $normalBefore
        }
        Wait-Check 'address box is available after restoring chrome' {
            $box = Get-Control $hwnd 'Browser.Address'
            $box -and -not $box.Current.IsOffscreen
        }
        Write-Host "PASS: real keyboard, clipping/opacity, mouse pass-through and toolbar restoration ($mode)"
    } finally { $sink.Dispose() }
}
