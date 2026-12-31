param(
    [string]$GameDir = "C:\Program Files (x86)\Steam\steamapps\common\WormsXHD",
    [switch]$RemoveConfig
)

$ErrorActionPreference = "Stop"

# Restore original Launcher.exe if backup exists
$dstLauncher = Join-Path $GameDir "Launcher.exe"
$bakLauncher = Join-Path $GameDir "Launcher.exe.orig"
if (Test-Path $bakLauncher) {
    Move-Item -LiteralPath $bakLauncher -Destination $dstLauncher -Force
    Write-Host "Restored original Launcher.exe" -ForegroundColor Yellow
}

$dstDll = Join-Path $GameDir "dinput8.dll"
if (Test-Path $dstDll) {
    Remove-Item -LiteralPath $dstDll -Force
    Write-Host "Removed $dstDll" -ForegroundColor Yellow
}

$assetsDir = Join-Path $PSScriptRoot "assets"
if (Test-Path $assetsDir) {
    $assets = Get-ChildItem -Path $assetsDir -Recurse -File
    foreach ($file in $assets) {
        $rel = $file.FullName.Substring($assetsDir.Length).TrimStart('\', '/')
        $dst = Join-Path $GameDir $rel
        if ($rel -match '^CG\\.*\.cg$') {
            $bak = "$dst.orig"
            if (Test-Path $bak) {
                Move-Item -LiteralPath $bak -Destination $dst -Force
                Write-Host "Restored original -> $rel" -ForegroundColor Yellow
            }
        } elseif (Test-Path $dst) {
            Remove-Item -LiteralPath $dst -Force
            Write-Host "Removed asset -> $rel" -ForegroundColor Yellow
        }
    }
}

if ($RemoveConfig) {
    $ini = Join-Path $GameDir "WUM.Patch.ini"
    if (Test-Path $ini) {
        Remove-Item -LiteralPath $ini -Force
        Write-Host "Removed $ini" -ForegroundColor Yellow
    }
}

Write-Host "Uninstall complete." -ForegroundColor Green
