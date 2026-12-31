param(
    [string]$GameDir = "C:\Program Files (x86)\Steam\steamapps\common\WormsXHD"
)

$ErrorActionPreference = "Stop"

if (-not (Test-Path $GameDir)) {
    throw "Game directory not found: $GameDir"
}

# Back up original Launcher.exe once before replacing it
$dstLauncher = Join-Path $GameDir "Launcher.exe"
$bakLauncher = Join-Path $GameDir "Launcher.exe.orig"
if ((Test-Path $dstLauncher) -and (-not (Test-Path $bakLauncher))) {
    Copy-Item -LiteralPath $dstLauncher -Destination $bakLauncher -Force
    Write-Host "Backed up original Launcher.exe -> $bakLauncher" -ForegroundColor DarkGray
}

foreach ($name in @("Launcher.exe", "dinput8.dll")) {
    $src = Join-Path $PSScriptRoot "build\Release\$name"
    if (-not (Test-Path $src)) {
        throw "$name not built yet. Run .\build.ps1 first!"
    }
    $dst = Join-Path $GameDir $name
    Copy-Item -LiteralPath $src -Destination $dst -Force
    Write-Host "Installed $name -> $dst" -ForegroundColor Green
}

$assetsDir = Join-Path $PSScriptRoot "assets"
if (Test-Path $assetsDir) {
    $assets = Get-ChildItem -Path $assetsDir -Recurse -File
    foreach ($file in $assets) {
        $rel = $file.FullName.Substring($assetsDir.Length).TrimStart('\', '/')
        $dst = Join-Path $GameDir $rel
        $dstDir = Split-Path -Parent $dst
        if (-not (Test-Path $dstDir)) {
            New-Item -ItemType Directory -Path $dstDir -Force | Out-Null
        }
        # Back up original CG shaders once before overwriting
        if ($rel -match '^CG\\.*\.cg$' -and (Test-Path $dst)) {
            $bak = "$dst.orig"
            if (-not (Test-Path $bak)) {
                Copy-Item -LiteralPath $dst -Destination $bak -Force
                Write-Host "Backed up original -> $bak" -ForegroundColor DarkGray
            }
        }
        Copy-Item -LiteralPath $file.FullName -Destination $dst -Force
        Write-Host "Installed asset -> $rel" -ForegroundColor Green
    }
}

Write-Host "Done! Run Launcher.exe to configure WUM Patch and WUM Mouse Fix." -ForegroundColor Cyan
