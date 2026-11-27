param(
    [string]$Version = "0.1.0",
    [string]$OutDir = "dist/release"
)
# Confere o layout de release da fase 7: zips, avisos e SHA-256.
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$out = Join-Path $root $OutDir
if (-not (Test-Path $out)) { throw "Missing $out. Run scripts/package-release.ps1 first." }

$required = @(
    "AudioSwitch-$Version-windows-x64-portable.zip",
    "AudioSwitch-$Version-windows-x64-cli.zip",
    "SHA256SUMS.txt"
)
foreach ($name in $required) {
    $path = Join-Path $out $name
    if (-not (Test-Path $path)) { throw "Missing release artifact $name" }
    if ((Get-Item $path).Length -lt 64) { throw "$name is too small" }
}

$portable = Join-Path $out "AudioSwitch-$Version-windows-x64-portable"
$cli = Join-Path $out "AudioSwitch-$Version-windows-x64-cli"
foreach ($dir in @($portable, $cli)) {
    foreach ($name in @("LICENSE", "COPYING", "NOTICE.md", "SOURCE.txt", "BUILD.md", "ffmpeg-COPYING.LGPLv2.1")) {
        $path = Join-Path $dir $name
        if (-not (Test-Path $path)) { throw "Missing $name in $(Split-Path $dir -Leaf)" }
    }
}
if (-not (Test-Path (Join-Path $portable "AudioSwitch.exe"))) { throw "Missing portable AudioSwitch.exe" }
if (-not (Test-Path (Join-Path $cli "audioswitch-cli.exe"))) { throw "Missing CLI audioswitch-cli.exe" }

$sums = Get-Content -LiteralPath (Join-Path $out "SHA256SUMS.txt")
$hashed = Get-ChildItem -Path $out -File | Where-Object { $_.Name -ne "SHA256SUMS.txt" }
foreach ($file in $hashed) {
    $hash = (Get-FileHash -Algorithm SHA256 -LiteralPath $file.FullName).Hash.ToLowerInvariant()
    $line = $sums | Where-Object { $_ -match [regex]::Escape($file.Name) }
    if (-not $line) { throw "SHA256SUMS.txt does not list $($file.Name)" }
    if ($line -notmatch $hash) { throw "SHA-256 mismatch for $($file.Name)" }
}

Write-Output "Release layout check passed."
