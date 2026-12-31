$ErrorActionPreference = "Stop"

$root = $PSScriptRoot
$stage = Join-Path $env:TEMP "WUM_UltimatePatch_stage"
$zip = Join-Path $root "WUM_UltimatePatch.zip"

foreach ($name in @("Launcher.exe", "dinput8.dll")) {
    $bin = Join-Path $root "build\Release\$name"
    if (-not (Test-Path $bin)) {
        throw "$name not found at $bin. Run .\build.ps1 first!"
    }
}

if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory -Path $stage | Out-Null

Copy-Item (Join-Path $root "build\Release\Launcher.exe") (Join-Path $stage "Launcher.exe")
Copy-Item (Join-Path $root "build\Release\dinput8.dll") (Join-Path $stage "dinput8.dll")
Copy-Item (Join-Path $root "README.txt") (Join-Path $stage "README.txt")
Copy-Item (Join-Path $root "README_EN.txt") (Join-Path $stage "README_EN.txt")

$assetsDir = Join-Path $root "assets"
if (Test-Path $assetsDir) {
    foreach ($sub in @("CG", "Data", "Data2")) {
        $srcSub = Join-Path $assetsDir $sub
        if (Test-Path $srcSub) {
            Copy-Item -Path $srcSub -Destination (Join-Path $stage $sub) -Recurse -Force
        }
    }
}

if (Test-Path $zip) { Remove-Item -Force $zip }
Compress-Archive -Path (Join-Path $stage "*") -DestinationPath $zip -CompressionLevel Optimal
Remove-Item -Recurse -Force $stage

Add-Type -AssemblyName System.IO.Compression.FileSystem
$arc = [System.IO.Compression.ZipFile]::OpenRead($zip)
Write-Host ("Packaged {0} ({1} bytes, {2} entries)" -f $zip, (Get-Item $zip).Length, $arc.Entries.Count) -ForegroundColor Green
$arc.Entries | Sort-Object FullName | ForEach-Object {
    Write-Output ("{0,10}  {1}" -f $_.Length, $_.FullName)
}
$arc.Dispose()
