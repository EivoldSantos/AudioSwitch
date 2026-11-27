param(
    [string]$Version = "0.1.0",
    [string]$TargetDir = "target/release",
    [string]$OutDir = "dist/release"
)
# Empacota desktop portátil, CLI e instalador NSIS com avisos de licença e SHA-256.
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

$target = Join-Path $root $TargetDir
$out = Join-Path $root $OutDir
$desktopExe = Join-Path $target "audioswitch.exe"
$cliExe = Join-Path $target "audioswitch-cli.exe"
if (-not (Test-Path $desktopExe)) { throw "Missing $desktopExe. Build the desktop first." }
if (-not (Test-Path $cliExe)) { throw "Missing $cliExe. Build audioswitch-core first." }

$legal = @(
    @{ src = "LICENSE"; name = "LICENSE" }
    @{ src = "COPYING"; name = "COPYING" }
    @{ src = "legal/NOTICE.md"; name = "NOTICE.md" }
    @{ src = "legal/SOURCE.txt"; name = "SOURCE.txt" }
    @{ src = "docs/BUILD.md"; name = "BUILD.md" }
    @{ src = "native/ffmpeg/COPYING.LGPLv2.1"; name = "ffmpeg-COPYING.LGPLv2.1" }
    @{ src = "native/opencv/LICENSE"; name = "opencv-LICENSE" }
    @{ src = "native/zlib-ng/LICENSE.md"; name = "zlib-ng-LICENSE.md" }
)

function Copy-Legal([string]$dest) {
    New-Item -ItemType Directory -Force -Path $dest | Out-Null
    foreach ($item in $legal) {
        $from = Join-Path $root $item.src
        if (-not (Test-Path $from)) { throw "Missing legal file $($item.src)" }
        Copy-Item -LiteralPath $from -Destination (Join-Path $dest $item.name)
    }
}

if (Test-Path $out) { Remove-Item -Recurse -Force $out }
New-Item -ItemType Directory -Force -Path $out | Out-Null

$portableName = "AudioSwitch-$Version-windows-x64-portable"
$cliName = "AudioSwitch-$Version-windows-x64-cli"
$portableDir = Join-Path $out $portableName
$cliDir = Join-Path $out $cliName
Copy-Legal $portableDir
Copy-Legal $cliDir
Copy-Item -LiteralPath $desktopExe -Destination (Join-Path $portableDir "AudioSwitch.exe")
Copy-Item -LiteralPath $cliExe -Destination (Join-Path $cliDir "audioswitch-cli.exe")

$nsis = Get-ChildItem -Path (Join-Path $target "bundle/nsis") -Filter "*.exe" -ErrorAction SilentlyContinue | Select-Object -First 1
if ($nsis) {
    Copy-Item -LiteralPath $nsis.FullName -Destination (Join-Path $out "AudioSwitch-$Version-windows-x64-setup.exe")
}

Compress-Archive -Path (Join-Path $portableDir "*") -DestinationPath (Join-Path $out "$portableName.zip") -Force
Compress-Archive -Path (Join-Path $cliDir "*") -DestinationPath (Join-Path $out "$cliName.zip") -Force

$sums = Join-Path $out "SHA256SUMS.txt"
$lines = @()
Get-ChildItem -Path $out -File | Where-Object { $_.Name -ne "SHA256SUMS.txt" } | Sort-Object Name | ForEach-Object {
    $hash = (Get-FileHash -Algorithm SHA256 -LiteralPath $_.FullName).Hash.ToLowerInvariant()
    $lines += "$hash  $($_.Name)"
}
$git = ""
try { $git = (git -C $root rev-parse HEAD 2>$null).Trim() } catch { }
$lines = @("# AudioSwitch $Version", $(if ($git) { "# git $git" } else { "# git unknown" }), "") + $lines
Set-Content -LiteralPath $sums -Value $lines -Encoding utf8

Write-Output "Release layout: $out"
Get-ChildItem -Path $out | ForEach-Object { Write-Output ("  {0}" -f $_.Name) }
