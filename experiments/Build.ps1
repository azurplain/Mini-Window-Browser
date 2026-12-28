# Run with pwsh -NoProfile -File experiments/Build.ps1 from a Windows checkout.
$ErrorActionPreference = 'Stop'
Push-Location (Join-Path $PSScriptRoot '..')
try {
    $vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (!$vs) { throw 'MSVC x64 tools missing' }
    Import-Module "$vs\Common7\Tools\Microsoft.VisualStudio.DevShell.dll"
    Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64'
    $sdk = 'packages\Microsoft.Web.WebView2.1.0.4078.44\build\native'
    if (!(Test-Path "$sdk\include\WebView2.h")) { throw 'Restore packages.config first' }
    foreach ($name in 'core','A','B','C','smokeA','smokeB') {
        $project = if ($name -eq 'core') { 'tests/XiaoChuang.Tests.vcxproj' } else { '小窗.vcxproj' }
        & "$vs\MSBuild\Current\Bin\MSBuild.exe" $project /m /v:m /p:Configuration=Release /p:Platform=x64 /p:LocalHostTest=true `
            "/p:OutDir=$PWD\lab\final\$name\" "/p:IntDir=$PWD\lab\obj$name\" `
            "/p:VisualHost=$($name -eq 'C')" "/p:WindowToVisual=$($name.EndsWith('B'))" "/p:SmokeTestAsInvoker=$($name.StartsWith('smoke'))"
        if ($LASTEXITCODE) { throw "Build failed for $name" }
    }
} finally { Pop-Location }
