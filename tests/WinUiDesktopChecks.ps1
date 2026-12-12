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
    $edit = Get-Control $hwnd 'Browser.Address'
    $pattern = $edit.GetCurrentPattern([Windows.Automation.ValuePattern]::Pattern)
    $previous = $pattern.Current.Value
    [WinUiDesktopInput]::ReplaceAddressAndEnter($target)
    try {
        Wait-Check 'Ctrl+A replaced address and Enter reached the requested page' { Is-Page $process $title }
    } catch {
        $now = $pattern.Current.Value
        $process.Refresh()
        throw ("{0} Wanted={1}; actual title={2}; field matches target={3}; field is unchanged={4}; characters={5}" -f
            $_.Exception.Message, $title, $process.MainWindowTitle, ($now -eq $target), ($now -eq $previous), $now.Length)
    }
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
    $entered = $false
    $restored = $false
    $cursorOverride = $false
    $autoClickObscured = $false
    try {
        [void][WinUiSmokeNative]::SetForegroundWindow($hwnd)
        Start-Sleep -Milliseconds 400
        [WinUiDesktopInput]::Press(0x30) # The normal user-facing 0 shortcut.
        $mode = if ($autoHide) { 'immersion_autohide' } else { 'immersion_hole' }
        Wait-Check "global hotkey enters $mode" {
            (Read-ProcessLog $process) -match "window\.mode\.changed mode=$mode "
        }
        $entered = $true
        # Pin the sink immediately below the browser in the same z-order band,
        # so no runner terminal or shell surface sits between them.
        if (-not [WinUiSmokeNative]::SetWindowPos($sink.Handle, $hwnd, $normal.Left, $normal.Top,
            ($normal.Right - $normal.Left), ($normal.Bottom - $normal.Top), 0x50)) {
            throw 'Could not place the independent test window immediately below the browser.'
        }
        $immersed = [WinUiDesktopInput]::Bounds($hwnd)
        if (-not $autoHide) {
            # Verify the test sink separately. On a shared CI desktop another
            # utility window can cover the old title strip even while the actual
            # click-through point is usable; use an exposed candidate, or briefly
            # raise the sink for its positive control and then restore z-order.
            $controlY = [int](($normal.Top + $immersed.Top) / 2)
            $controlX = $null
            foreach ($offset in 100, 220, 350, 460) {
                $candidate = $normal.Left + $offset
                if ([WinUiDesktopInput]::RootAt($candidate, $controlY) -eq $sink.Handle) {
                    $controlX = $candidate
                    break
                }
            }
            if ($null -eq $controlX) {
                [void][WinUiSmokeNative]::SetWindowPos($sink.Handle, [IntPtr](-1), 0, 0, 0, 0, 0x13)
                $controlX = $normal.Left + 220
                Wait-Check 'independent window exposed for its control click' {
                    [WinUiDesktopInput]::RootAt($controlX, $controlY) -eq $sink.Handle
                }
            }
            [WinUiDesktopInput]::Click($controlX, $controlY)
            Wait-Check 'control mouse click reached the exposed test window' { $sink.Clicks -ge 1 }
            if (-not [WinUiSmokeNative]::SetWindowPos($sink.Handle, $hwnd, 0, 0, 0, 0, 0x13)) {
                throw 'Could not return click sink behind the browser.'
            }
        }
        $centerX = [int](($immersed.Left + $immersed.Right) / 2)
        $centerY = [int](($immersed.Top + $immersed.Bottom) / 2)
        [void][WinUiDesktopInput]::SetCursorPos($centerX, $centerY)
        if ($autoHide) {
            $sink.TryShowCursor()
            [void][WinUiDesktopInput]::SetCursorPos(($centerX + 1), $centerY)
            Start-Sleep -Milliseconds 250
            $flags = [WinUiSmokeNative]::ReadCursorFlags($hwnd)
            if ($flags -lt 0) { throw 'The running app could not read CURSORINFO.' }
            if (($flags -band 1) -eq 0) {
                # The app's documented policy requires a visible cursor.
                # Validate the rest of the live path without pretending the
                # hosted desktop supplied the visibility condition.
                Wait-Check 'a suppressed cursor leaves configured opacity unchanged' {
                    [WinUiDesktopInput]::Alpha($hwnd) -eq 166
                }
                Write-Host 'PASS: suppressed cursor does not trigger auto-hide'
                Write-Warning "The runner suppresses the cursor (CURSORINFO flags=$flags); use the smoke-only visibility probe for auto-hide."
                Send-WindowMessage $hwnd 0x804D 1
                $cursorOverride = $true
            }
            try {
                Wait-Check 'visible hover makes the layered window fully transparent' { [WinUiDesktopInput]::Alpha($hwnd) -eq 0 }
            } catch {
                throw ("{0}; flags={1}; alpha={2}; smoke_override={3}" -f $_.Exception.Message,
                    [WinUiSmokeNative]::ReadCursorFlags($hwnd), [WinUiDesktopInput]::Alpha($hwnd), $cursorOverride)
            }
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
        [void][WinUiDesktopInput]::SetCursorPos($centerX, $centerY)
        if (-not $autoHide) {
            Wait-Check 'circular hole catches up before the click' {
                [WinUiDesktopInput]::RegionPoint($hwnd, $cx, $cy) -eq 0
            }
        }
        if ($autoHide -and [WinUiDesktopInput]::RootAt($centerX, $centerY) -ne $sink.Handle) {
            # Entering auto-hide activates an unrelated runner window in some
            # sessions. Raise only our two windows, with no activation, to
            # guarantee browser -> click sink -> runner host order.
            $sink.TryActivate()
            if (-not [WinUiSmokeNative]::SetWindowPos($sink.Handle, [IntPtr](-1), 0, 0, 0, 0, 0x13) -or
                -not [WinUiSmokeNative]::SetWindowPos($hwnd, [IntPtr](-1), 0, 0, 0, 0, 0x13)) {
                throw 'Could not stack the two owned test windows.'
            }
            Start-Sleep -Milliseconds 250
        }
        $hit = [WinUiDesktopInput]::RootAt($centerX, $centerY)
        if ($autoHide -and $hit -ne $sink.Handle) {
            $hitClass = [WinUiDesktopInput]::ClassName($hit)
            if ($hit -ne $hwnd -and $hitClass -eq 'CASCADIA_HOSTING_WINDOW_CLASS' -and
                [WinUiDesktopInput]::Alpha($hwnd) -eq 0) {
                $autoClickObscured = $true
                Write-Warning 'SKIP: Windows Terminal covers the independent click sink in auto-hide mode. Native hit testing excludes the transparent browser; no mouse click was sent to the terminal.'
            } else {
                throw ("Transparent window hit is {0} [{1}], expected sink {2}; browser={3}, alpha={4}" -f
                    $hit, $hitClass, $sink.Handle, $hwnd, [WinUiDesktopInput]::Alpha($hwnd))
            }
        }
        if (-not $autoClickObscured) {
            $before = $sink.Clicks
            [WinUiDesktopInput]::Click($centerX, $centerY)
            try {
                Wait-Check 'desktop mouse click reached the independent window underneath' { $sink.Clicks -gt $before }
            } catch {
                throw ("{0}; hit_target={1}; sink={2}; browser={3}; clicks={4}/{5}; alpha={6}" -f
                    $_.Exception.Message, $hit, $sink.Handle, $hwnd, $before, $sink.Clicks, [WinUiDesktopInput]::Alpha($hwnd))
            }
        }
        if (-not $autoHide) {
            # Reproduce the original failure: move outside the previous hole
            # and click immediately, before waiting for the next timer tick.
            $before = $sink.Clicks
            [WinUiDesktopInput]::Click(($centerX + 75), $centerY)
            Wait-Check 'click still passes through immediately after cursor movement' { $sink.Clicks -gt $before }
        }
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
        $restored = $true
        Wait-Check 'address box is available after restoring chrome' {
            $box = Get-Control $hwnd 'Browser.Address'
            $box -and -not $box.Current.IsOffscreen
        }
        $probeNote = if ($cursorOverride) { ', smoke-only cursor visibility' } else { '' }
        if ($autoClickObscured) {
            Write-Host "PASS: real keyboard, Win32 hit-test pass-through, hover opacity and toolbar restoration ($mode$probeNote; underlay click not sampled)"
        } else {
            Write-Host "PASS: real keyboard, clipping/opacity, mouse pass-through and toolbar restoration ($mode$probeNote)"
        }
    } finally {
        if ($cursorOverride) { Send-WindowMessage $hwnd 0x804D 2 }
        if ($entered -and -not $restored) {
            # Restore only after a failed check, so independent smoke cases can
            # still run. The original failure remains visible and fails CI.
            Start-Sleep -Milliseconds 350
            Send-WindowMessage $hwnd 0x0312 101
            Wait-Check 'restore normal window after a failed immersion assertion' {
                $box = Get-Control $hwnd 'Browser.Address'
                $box -and -not $box.Current.IsOffscreen
            }
        }
        $sink.Dispose()
    }
}

function Test-DesktopFrame($process) {
    $process.Refresh()
    $hwnd = $process.MainWindowHandle
    $geometry = @(((Read-ProcessLog $process) -split '\r?\n') |
        Where-Object { $_ -match 'window\.restore\.applied' })[-1]
    $monitor = Get-Rectangle $geometry 'monitor'
    $work = Get-Rectangle $geometry 'work'
    $dpi = [int][regex]::Match($geometry, 'dpi=(\d+)').Groups[1].Value
    $captionWidth = [int][Math]::Round(32 * $dpi / 96)
    $gutter = [int][Math]::Round(18 * $dpi / 96)
    $width = [Math]::Min(600, $work[2] - 140)
    $height = [Math]::Min(400, $work[3] - 160)
    if (-not [WinUiSmokeNative]::SetWindowPos($hwnd, [IntPtr]::Zero, ($monitor[0]+86),
        ($monitor[1]+100), $width, $height, 0x14)) { throw 'Unable to place the window for the mouse drag.' }
    [void][WinUiSmokeNative]::SetForegroundWindow($hwnd)
    Start-Sleep -Milliseconds 250
    foreach ($ctrlHeld in $true, $false) {
        $rect = [WinUiDesktopInput]::Bounds($hwnd)
        $x = $rect.Right - 3 * $captionWidth - $gutter
        $y = $rect.Top + $gutter
        $destinationX = $x + $monitor[0] + 5 - $rect.Left
        # Move away before the next drag so both cases cross the OS drag threshold.
        if ($rect.Left -lt ($monitor[0] + 40)) {
            if (-not [WinUiSmokeNative]::SetWindowPos($hwnd, [IntPtr]::Zero, ($monitor[0]+86),
                $rect.Top, $width, $height, 0x14)) { throw 'Could not reset starting rectangle.' }
            Start-Sleep -Milliseconds 100
            $rect = [WinUiDesktopInput]::Bounds($hwnd)
            $x = $rect.Right - 3 * $captionWidth - $gutter
        }
        $dragCount = @(((Read-ProcessLog $process) -split '\r?\n') |
            Where-Object { $_ -match 'window\.drag\.end' }).Count
        [WinUiDesktopInput]::Drag($x, $y, $destinationX, $y, $ctrlHeld)
        $wanted = if ($ctrlHeld) { $monitor[0] + 5 } else { $monitor[0] }
        Wait-Check "drag end: Ctrl=$ctrlHeld, expected left=$wanted" {
            @(((Read-ProcessLog $process) -split '\r?\n') |
                Where-Object { $_ -match 'window\.drag\.end' }).Count -gt $dragCount -and
                [WinUiDesktopInput]::Bounds($hwnd).Left -eq $wanted
        }
        $endLine = @(((Read-ProcessLog $process) -split '\r?\n') |
            Where-Object { $_ -match 'window\.drag\.end' })[-1]
        $expectedFlags = if ($ctrlHeld) { 'ctrl_used=1 snapped=0' } else { 'ctrl_used=0 snapped=1' }
        if ($endLine -notmatch $expectedFlags) { throw "Incorrect drag state: $endLine" }
    }
    $rect = [WinUiDesktopInput]::Bounds($hwnd)
    [WinUiDesktopInput]::Drag(($rect.Right - 3), ($rect.Bottom - 3),
        ($rect.Right + 47), ($rect.Bottom + 39), $false)
    Wait-Check 'bottom-right mouse resizing increases both dimensions' {
        $newRect = [WinUiDesktopInput]::Bounds($hwnd)
        $newRect.Right -gt ($rect.Right + 20) -and $newRect.Bottom -gt ($rect.Bottom + 20)
    }
    $rect = [WinUiDesktopInput]::Bounds($hwnd)
    [WinUiDesktopInput]::Click(($rect.Right - [int](1.5 * $captionWidth)), ($rect.Top + $gutter))
    Wait-Check 'caption maximize button fits the monitor work area' {
        $max = [WinUiDesktopInput]::Bounds($hwnd)
        $max.Left -eq $work[0] -and $max.Top -eq $work[1] -and
            ($max.Right - $max.Left) -eq $work[2] -and ($max.Bottom - $max.Top) -eq $work[3]
    }
    Start-Sleep -Milliseconds 600
    $max = [WinUiDesktopInput]::Bounds($hwnd)
    [WinUiDesktopInput]::Click(($max.Right - [int](1.5 * $captionWidth)), ($max.Top + $gutter))
    Wait-Check 'caption restore returns to the previous rectangle' {
        $restored = [WinUiDesktopInput]::Bounds($hwnd)
        $restored.Left -eq $rect.Left -and $restored.Top -eq $rect.Top -and
            $restored.Right -eq $rect.Right -and $restored.Bottom -eq $rect.Bottom
    }
    Write-Host 'PASS: real Ctrl drag, normal edge snap, bottom-right resize and caption maximize/restore'
}

function Test-DesktopSoak($process, [int]$seconds, [string]$fixture) {
    if ($seconds -lt 15) { return }
    $process.Refresh()
    $hwnd = $process.MainWindowHandle
    [void][WinUiSmokeNative]::SetForegroundWindow($hwnd)
    Wait-Check 'address box present before starting continuous WebView checks' { Get-Control $hwnd 'Browser.Address' }
    $box = Get-Control $hwnd 'Browser.Address'
    $box.GetCurrentPattern([Windows.Automation.ValuePattern]::Pattern).SetValue($fixture)
    $go = Get-Control $hwnd 'Browser.Go'
    $go.GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke()
    Wait-Check 'the soak fixture opens' { Is-Page $process 'WinUI smoke' }
    $baselineCpu = $process.TotalProcessorTime.TotalMilliseconds
    $peakMiB = $process.WorkingSet64 / 1MB
    $beforeFailures = @(((Read-ProcessLog $process) -split '\r?\n') |
        Where-Object { $_ -match 'webview\.(process_failed|recovery\.begin)' }).Count
    $watch = [Diagnostics.Stopwatch]::StartNew()
    $count = 0
    do {
        ++$count
        $view = [WinUiDesktopInput]::Bounds($hwnd)
        $x = [int](($view.Left + $view.Right) / 2)
        $y = [int](($view.Top + $view.Bottom) / 2)
        Wait-Check 'rendered pixels in soak fixture' { [WinUiDesktopInput]::DesktopColorNear($x, $y, 27, 104, 79) }
        [WinUiDesktopInput]::Click($x, $y)
        Wait-Check "WebView click $count in soak fixture" { Is-Page $process "WinUI clicked $count" }
        $process.Refresh()
        $peakMiB = [Math]::Max($peakMiB, $process.WorkingSet64 / 1MB)
        Write-Host ("Soak sample {0}; seconds={1:F0}; app_working_set_mib={2:F1}" -f
            $count, $watch.Elapsed.TotalSeconds, ($process.WorkingSet64 / 1MB))
        if ($watch.Elapsed.TotalSeconds -lt $seconds) { Start-Sleep -Seconds 10 }
    } while ($watch.Elapsed.TotalSeconds -lt $seconds)
    $afterFailures = @(((Read-ProcessLog $process) -split '\r?\n') |
        Where-Object { $_ -match 'webview\.(process_failed|recovery\.begin)' }).Count
    if ($afterFailures -ne $beforeFailures) { throw 'Unexpected WebView process failure or recovery during soak.' }
    Write-Host ('PASS: local-page render/input soak, seconds={0:F0} clicks={1} sampled_peak_main_mib={2:F1} main_cpu_ms={3:F0}' -f
        $watch.Elapsed.TotalSeconds, $count, $peakMiB,
        ($process.TotalProcessorTime.TotalMilliseconds - $baselineCpu))
}

function Test-DesktopSettingsScroll([IntPtr]$hwnd) {
    # Resize an idle disposable settings window so that the long Web/video
    # page has to scroll even on a large CI work area.
    if (-not [WinUiSmokeNative]::SetWindowPos($hwnd, [IntPtr]::Zero,
        0, 0, 620, 430, 0x16)) { throw 'Unable to size the settings window.' }
    [void][WinUiSmokeNative]::SetForegroundWindow($hwnd)
    $root = [Windows.Automation.AutomationElement]::FromHandle($hwnd)
    # "Web and video" in the application's Chinese settings sidebar.
    $label = -join ([char[]](0x7f51,0x9875,0x4e0e,0x89c6,0x9891))
    $condition = [Windows.Automation.PropertyCondition]::new(
        [Windows.Automation.AutomationElement]::NameProperty, $label)
    Wait-Check 'long settings page can be reached from the sidebar' {
        $menuItem = $root.FindFirst([Windows.Automation.TreeScope]::Descendants, $condition)
        $menuItem -and -not $menuItem.Current.IsOffscreen
    }
    $menuItem = $root.FindFirst([Windows.Automation.TreeScope]::Descendants, $condition)
    $item = $menuItem.Current.BoundingRectangle
    [WinUiDesktopInput]::Click([int]($item.Left + $item.Width / 2), [int]($item.Top + $item.Height / 2))
    Wait-Check 'sidebar click switched settings pages' { Get-Control $hwnd 'Settings.2020' }
    $element = Get-Control $hwnd 'Settings.ScrollSurface'
    $scroll = $element.GetCurrentPattern([Windows.Automation.ScrollPattern]::Pattern)
    if (-not $scroll.Current.VerticallyScrollable) { throw 'Long settings page does not have a scroll range.' }
    # Positive control for the provider/scroll range independent of mouse
    # delivery. Reset to the top before using the physical pointer.
    $scroll.SetScrollPercent([Windows.Automation.ScrollPattern]::NoScroll, 100)
    Wait-Check 'settings scroll provider reaches the bottom' { $scroll.Current.VerticalScrollPercent -gt 90 }
    $scroll.SetScrollPercent([Windows.Automation.ScrollPattern]::NoScroll, 0)
    Wait-Check 'settings scroll provider returns to the top' { $scroll.Current.VerticalScrollPercent -lt 1 }

    $bounds = $element.Current.BoundingRectangle
    $frame = [WinUiDesktopInput]::Bounds($hwnd)
    $left = [Math]::Max($frame.Left + 200, [int]$bounds.Left)
    $right = [Math]::Min($frame.Right - 10, [int]$bounds.Right)
    $top = [Math]::Max($frame.Top + 45, [int]$bounds.Top)
    $bottom = [Math]::Min($frame.Bottom - 12, [int]$bounds.Bottom)
    $point = $null
    foreach ($fractionY in .4,.6,.25,.75) {
        foreach ($fractionX in .68,.45,.3,.83) {
            $cx = [int]($left + $fractionX * ($right - $left))
            $cy = [int]($top + $fractionY * ($bottom - $top))
            if ($left -lt $right -and $top -lt $bottom -and [WinUiDesktopInput]::RootAt($cx, $cy) -eq $hwnd) {
                $point = @($cx,$cy)
                break
            }
        }
        if ($point) { break }
    }
    if (-not $point) {
        throw "No visible hit in the settings scroll viewport. Native bounds=($($frame.Left),$($frame.Top),$($frame.Right),$($frame.Bottom)); UIA bounds=$bounds."
    }
    $x,$y = $point
    [void][WinUiDesktopInput]::SetCursorPos($x, $y)
    Start-Sleep -Milliseconds 150
    Write-Host "Settings wheel target is the native settings window at ($x,$y)"
    for ($notch=0; $notch -lt 4; ++$notch) {
        [WinUiDesktopInput]::Wheel($x, $y, -120)
        Start-Sleep -Milliseconds 65
    }
    Wait-Check 'physical wheel scrolls WinUI settings content down' { $scroll.Current.VerticalScrollPercent -gt 5 }
    for ($notch=0; $notch -lt 4; ++$notch) {
        [WinUiDesktopInput]::Wheel($x, $y, 120)
        Start-Sleep -Milliseconds 65
    }
    Wait-Check 'physical wheel returns WinUI settings content to top' { $scroll.Current.VerticalScrollPercent -lt 1 }
    Write-Host 'PASS: actual mouse sidebar selection and bidirectional WinUI settings scrolling'
}
