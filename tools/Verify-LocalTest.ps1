#Requires -Version 7.0
# Local verification only. No browser launch, desktop access, network or packaging.
[CmdletBinding()]
param([switch]$IncludeSmokeBuild)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
$vswhere = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Microsoft Visual Studio\Installer\vswhere.exe'
$vs = & $vswhere -latest -products '*' -requires Microsoft.Component.MSBuild Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs -or $LASTEXITCODE) { throw 'The local MSVC build tools were not found.' }
$msbuild = Join-Path $vs 'MSBuild\Current\Bin\MSBuild.exe'
$node = (Get-Command node.exe -CommandType Application | Select-Object -First 1).Source
$run = Join-Path $root ('lab\verify-' + (Get-Date -Format 'yyyyMMdd-HHmmss') + '-' + [guid]::NewGuid().ToString('N').Substring(0,6))
New-Item -ItemType Directory -Path $run | Out-Null
Write-Output "Local build directory $run"

function Invoke-CheckedTool {
    param([string]$Name, [string]$Executable, [string[]]$Arguments)
    $log = Join-Path $run "$Name.log"
    & $Executable @Arguments *> $log
    $status = $LASTEXITCODE
    $lines = @(Get-Content -LiteralPath $log -Encoding utf8)
    if ($status -ne 0 -or ($lines -match '^\[FAIL|^FAIL |: (warning|error) [A-Z]+[0-9]+')) {
        $lines | Select-Object -Last 22 | Write-Output
        throw "Failed $Name ($status), see $log"
    }
    Write-Output "$Name OK"
    if ($Executable -ne $msbuild) {
        $lines | Select-Object -Last 6 | Write-Output
    }
}

function Build-LocalProject {
    param([string]$Name, [string]$Project, [string[]]$Extra)
    $options = @((Join-Path $root $Project), '/m', '/v:m', '/p:Configuration=Release', '/p:Platform=x64',
        '/p:LocalHostTest=true', '/p:VisualHost=false', '/p:TreatWarningAsError=true',
        "/p:OutDir=$run\$Name\", "/p:IntDir=$run\obj$Name\")
    Invoke-CheckedTool $Name $msbuild ($options + $Extra)
}

Build-LocalProject 'core' 'tests\XiaoChuang.Tests.vcxproj' @()
$core = Join-Path $run 'core\XiaoChuang.Tests.exe'
Invoke-CheckedTool 'tests' $core @()
Invoke-CheckedTool 'media' $node @((Join-Path $root 'tests\MediaBridgeTests.cjs'), $core)
Invoke-CheckedTool 'offline' $node @((Join-Path $root 'tests\HostCheckTests.cjs'))
Build-LocalProject 'render' 'tests\RenderTests.vcxproj' @()
Build-LocalProject 'B' '小窗.vcxproj' @('/p:WindowToVisual=true', '/p:SmokeTestAsInvoker=false')
Invoke-CheckedTool 'memory' (Join-Path $run 'render\RenderTests.exe') @((Join-Path $run 'render'), (Join-Path $run 'B\XiaoChuang.exe'))
Build-LocalProject 'A' '小窗.vcxproj' @('/p:WindowToVisual=false', '/p:SmokeTestAsInvoker=false')
if ($IncludeSmokeBuild) {
    # Only compile the conditional paths. Never run either GUI build.
    Build-LocalProject 'smokeB' '小窗.vcxproj' @('/p:WindowToVisual=true', '/p:SmokeTestAsInvoker=true')
}
Invoke-CheckedTool 'benchmark' $core @('--benchmark-config')
$loader = Join-Path $root 'packages\Microsoft.Web.WebView2.1.0.4078.44\build\native\x64\WebView2Loader.dll'
$loaderHash = (Get-FileHash -LiteralPath $loader -Algorithm SHA256).Hash
foreach ($variant in 'B','A') {
    foreach ($file in 'XiaoChuang.exe','WebView2Loader.dll') {
        $path = Join-Path $run "$variant\$file"
        $bytes = [IO.File]::ReadAllBytes($path)
        $pe = [BitConverter]::ToInt32($bytes, 0x3c)
        if ([BitConverter]::ToUInt32($bytes, $pe) -ne 0x4550 -or
            [BitConverter]::ToUInt16($bytes, $pe + 4) -ne 0x8664) { throw "Expected x64 PE at $path" }
        $hash = (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash
        if ($file -eq 'WebView2Loader.dll') {
            if ($hash -ne $loaderHash) { throw "The loader in $variant does not match the x64 SDK." }
        } else {
            # Static checks only. A request marker cannot prove what a runtime activates.
            $info = (Get-Item -LiteralPath $path).VersionInfo
            $wide = [Text.Encoding]::Unicode.GetString($bytes)
            $ascii = [Text.Encoding]::ASCII.GetString($bytes)
            $isHybrid = $variant -eq 'B'
            $id = if ($isHybrid) { 'LocalB' } else { 'Local' }
            $product = $info.ProductVersion
            if ($product -ne '1.5.1-test.1') { throw "Unexpected product $product" }
            $numeric = '1.5.1.1'
            if ($info.FileVersion -ne $numeric -or !$info.IsPreRelease -or
                !$wide.Contains("MiniWindowBrowser-v$product-$id-SingleInstance") -or
                !$wide.Contains('XiaoChuang.exe.WebView2') -or
                !$wide.Contains('COREWEBVIEW2_FORCED_HOSTING_MODE') -or
                $wide.Contains('COREWEBVIEW2_HOSTING_MODE_WINDOW_TO_VISUAL') -ne $isHybrid -or
                !$ascii.Contains('actual=unknown') -or
                $ascii.Contains($root) -or $wide.Contains($root) -or
                $ascii.Contains($env:USERPROFILE) -or $wide.Contains($env:USERPROFILE) -or
                $ascii -notmatch '<requestedExecutionLevel\s+level=["'']asInvoker["'']' -or
                $wide.Contains('XiaoChuangMainWindowV14Smoke')) {
                throw "Unexpected version, manifest, host request or test marker in $path"
            }
            Write-Output "$variant product=$product requestOnly=true manifest=asInvoker"
        }
        Write-Output "$variant $file $hash"
    }
}
Write-Output "Complete $run"
