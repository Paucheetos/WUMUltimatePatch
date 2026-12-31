$ErrorActionPreference = "Stop"

$root = $PSScriptRoot
$buildDir = Join-Path $root "build"

$vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path $vswhere)) {
    throw "Visual Studio Installer (vswhere.exe) not found. Install Visual Studio or Build Tools with C++ x86 workload."
}

$vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vsPath) {
    throw "No Visual Studio installation with C++ x86/x64 tools found."
}

$vsVer = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationVersion
$major = [int]($vsVer.Split('.')[0])
$generator = switch ($major) {
    16 { "Visual Studio 16 2019" }
    17 { "Visual Studio 17 2022" }
    18 { "Visual Studio 18 2026" }
    default { $null }
}

$vcvars = Join-Path $vsPath "VC\Auxiliary\Build\vcvars32.bat"
if (-not (Test-Path $vcvars)) {
    throw "vcvars32.bat not found at $vcvars"
}

$cmakeCmd = Get-Command cmake -ErrorAction SilentlyContinue
if ($cmakeCmd) {
    $cmake = $cmakeCmd.Source
} else {
    $cmake = Join-Path $vsPath "Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
    if (-not (Test-Path $cmake)) {
        throw "cmake.exe not found in PATH or Visual Studio installation."
    }
}

$genArg = if ($generator) { "-G `"$generator`" -A Win32" } else { "-A Win32" }
$cmd = "`"$vcvars`" && `"$cmake`" -S `"$root`" -B `"$buildDir`" $genArg && `"$cmake`" --build `"$buildDir`" --config Release"
cmd.exe /c $cmd
if ($LASTEXITCODE -ne 0) { throw "Build failed with exit code $LASTEXITCODE" }

foreach ($name in @("Launcher.exe", "dinput8.dll")) {
    $bin = Join-Path $buildDir "Release\$name"
    if (-not (Test-Path $bin)) { throw "Expected output not found at $bin" }
    Write-Host "Build succeeded: $bin" -ForegroundColor Green
}
