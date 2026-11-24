<#
.SYNOPSIS
    Local verification of CyEIP on Windows: configure, build, test, module isolation, install + find_package.

.DESCRIPTION
    No hosted CI is used for this project: run this script before every commit.
    It enters the Visual Studio developer environment by itself when needed, so it
    works from a plain PowerShell window.

.EXAMPLE
    .\tools\check.ps1
    .\tools\check.ps1 -Preset windows-msvc -Config Release
    .\tools\check.ps1 -SkipIsolation
#>
param(
    [ValidateSet('windows-clang', 'windows-msvc')]
    [string]$Preset = 'windows-clang',
    [ValidateSet('Debug', 'Release')]
    [string]$Config = 'Debug',
    [switch]$SkipIsolation,
    [switch]$SkipPackage,
    [switch]$Clean
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root
$modules = @('Core', 'Std', 'Net', 'Peer', 'Host', 'OpenAI', 'Cli')
$started = Get-Date

function Write-Step([string]$text) {
    Write-Host ''
    Write-Host "==> $text" -ForegroundColor Cyan
}

function Invoke-Native([string]$exe, [string[]]$arguments) {
    & $exe @arguments
    if ($LASTEXITCODE -ne 0) {
        throw "'$exe $($arguments -join ' ')' failed with exit code $LASTEXITCODE"
    }
}

function Enter-VsDevEnvironment {
    if ($env:VSCMD_VER -and (Get-Command cl.exe -ErrorAction SilentlyContinue)) { return }
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (-not (Test-Path $vswhere)) { throw 'Visual Studio 2022 (with C++ tools) is required: vswhere.exe not found.' }
    $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vs) { throw 'No Visual Studio installation with the C++ x64 tools was found.' }
    $vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
    # vcpkg builds the dependencies with the newest MSVC toolset installed; use the same one,
    # otherwise the standard library of the dependencies and of CyEIP do not match.
    $toolsets = Get-ChildItem (Join-Path $vs 'VC\Tools\MSVC') -Directory |
        Where-Object { Test-Path (Join-Path $_.FullName 'bin\Hostx64\x64\cl.exe') } |
        Sort-Object { [version]$_.Name } -Descending
    $toolset = if ($toolsets) { $toolsets[0].Name } else { '' }
    Write-Host "Using Visual Studio environment from $vs (MSVC toolset $toolset)"
    $vcvarsArgs = if ($toolset) { "-vcvars_ver=$toolset" } else { '' }
    $lines = & cmd.exe /s /c "`"$vcvars`" $vcvarsArgs >nul 2>&1 && set"
    foreach ($line in $lines) {
        $eq = $line.IndexOf('=')
        if ($eq -gt 0) { Set-Item -Path "env:$($line.Substring(0, $eq))" -Value $line.Substring($eq + 1) }
    }
}

function Assert-Tool([string]$name, [string]$hint) {
    if (-not (Get-Command $name -ErrorAction SilentlyContinue)) { throw "$name not found. $hint" }
}

Enter-VsDevEnvironment
if (-not $env:VCPKG_ROOT) {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    $vs = & $vswhere -latest -products * -property installationPath
    $bundled = Join-Path $vs 'VC\vcpkg'
    if (Test-Path (Join-Path $bundled 'vcpkg.exe')) { $env:VCPKG_ROOT = $bundled }
}
if (-not $env:VCPKG_ROOT -or -not (Test-Path (Join-Path $env:VCPKG_ROOT 'scripts\buildsystems\vcpkg.cmake'))) {
    throw 'vcpkg not found: install it (https://vcpkg.io) and set VCPKG_ROOT, or install the Visual Studio vcpkg component.'
}
Write-Host "Using vcpkg from $env:VCPKG_ROOT"
if ($Preset -eq 'windows-clang' -and -not (Get-Command clang-cl.exe -ErrorAction SilentlyContinue)) {
    $llvm = Join-Path $env:ProgramFiles 'LLVM\bin'
    if (Test-Path (Join-Path $llvm 'clang-cl.exe')) { $env:PATH = "$llvm;$env:PATH" }
}
Assert-Tool 'cmake.exe' 'Install the "C++ CMake tools for Windows" Visual Studio component or CMake 3.25+.'
Assert-Tool 'ninja.exe' 'Install the "C++ CMake tools for Windows" Visual Studio component or Ninja.'
if ($Preset -eq 'windows-clang') { Assert-Tool 'clang-cl.exe' 'Install LLVM (https://llvm.org) or use -Preset windows-msvc.' }

$build = Join-Path $root "build\$Preset"
if ($Clean -and (Test-Path $build)) { Remove-Item -Recurse -Force $build }
$buildPreset = "$Preset-$($Config.ToLower())"

Write-Step "Configure ($Preset)"
Invoke-Native 'cmake' @('--preset', $Preset, '-DCYEIP_WARNINGS_AS_ERRORS=ON')
Write-Step "Build ($buildPreset)"
Invoke-Native 'cmake' @('--build', '--preset', $buildPreset)
Write-Step "Test ($buildPreset)"
Invoke-Native 'ctest' @('--preset', $buildPreset)

if (-not $SkipIsolation) {
    foreach ($module in $modules) {
        Write-Step "Module isolation: $module"
        $dir = Join-Path $root "build\isolation\$Preset\$module"
        Invoke-Native 'cmake' @('--preset', $Preset, '-B', $dir, "-DCYEIP_MODULES=$module",
            '-DCYEIP_BUILD_RELAY=OFF', '-DCYEIP_BUILD_EXAMPLES=OFF', '-DCYEIP_WARNINGS_AS_ERRORS=ON')
        Invoke-Native 'cmake' @('--build', $dir, '--config', $Config)
        Invoke-Native 'ctest' @('--test-dir', $dir, '-C', $Config, '--output-on-failure', '--no-tests=error')
    }
}

if (-not $SkipPackage) {
    Write-Step 'Install + find_package consumer'
    $prefix = Join-Path $root "build\install\$Preset"
    if (Test-Path $prefix) { Remove-Item -Recurse -Force $prefix }
    Invoke-Native 'cmake' @('--install', $build, '--config', $Config, '--prefix', $prefix)
    $consumer = Join-Path $root "build\package\$Preset"
    # A fresh configure, so that the toolchain file is always applied.
    if (Test-Path $consumer) { Remove-Item -Recurse -Force $consumer }
    $compiler = if ($Preset -eq 'windows-clang') { 'clang-cl' } else { 'cl' }
    $toolchain = Join-Path $env:VCPKG_ROOT 'scripts\buildsystems\vcpkg.cmake'
    Invoke-Native 'cmake' @('-S', (Join-Path $root 'tests\package'), '-B', $consumer, '-G', 'Ninja',
        "-DCMAKE_BUILD_TYPE=$Config", "-DCMAKE_CXX_COMPILER=$compiler", "-DCMAKE_PREFIX_PATH=$prefix",
        "-DCMAKE_TOOLCHAIN_FILE=$toolchain", "-DVCPKG_INSTALLED_DIR=$(Join-Path $root 'build\vcpkg_installed')",
        '-DVCPKG_TARGET_TRIPLET=x64-windows-static-md', '-DVCPKG_MANIFEST_MODE=OFF')
    Invoke-Native 'cmake' @('--build', $consumer)
    Invoke-Native (Join-Path $consumer 'package_check.exe') @()
}

$elapsed = [int]((Get-Date) - $started).TotalSeconds
Write-Host ''
Write-Host "All checks passed ($Preset, $Config, ${elapsed}s)." -ForegroundColor Green
