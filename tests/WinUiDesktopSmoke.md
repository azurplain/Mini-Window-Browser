# WinUI desktop checks

Use only a disposable or otherwise idle, unlocked Windows desktop. The opt-in
desktop cases move the real pointer, click, and type Ctrl+A, Enter and the
global immersion shortcut. Do not run them while someone is using the desktop
or while another program owns the same hotkeys.

Build with `SmokeTestAsInvoker=true` and stage `XiaoChuang.exe`,
`WebView2Loader.dll` and `Microsoft.WindowsAppRuntime.Bootstrap.dll` together.
The Windows App Runtime 1.7 and WebView2 must already be installed. In Windows
PowerShell 5.1 run:

```powershell
$env:XC_DESKTOP_SOAK_SECONDS = '180'
.\tests\WinUiStartupSmoke.ps1 -BuildDirectory 'C:\path\to\smoke-build' -DesktopInput
```

Omit `-DesktopInput` to skip system keyboard, mouse and pixel probes. Tests
use a disposable copy of the executable and local HTML fixtures. The input
probe never saves desktop images, and the soak numbers cover only the process
named XiaoChuang, not WebView2 child processes. A passing VM run does not
measure physical multi-monitor, mixed-DPI, GPU, or real website behavior.


If the runner reports a suppressed system cursor, the test first verifies
that the documented auto-hide policy preserves configured opacity. It then
uses a smoke-build-only visibility input to exercise the live alpha,
underlying click, and restoration paths. That fallback is reported explicitly
and is not equivalent to hovering with a visible hardware pointer.
