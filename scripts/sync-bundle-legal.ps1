# Copia avisos para apps/desktop/src-tauri/resources/ (NSIS e sidecar do exe).
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$dest = Join-Path $root "apps/desktop/src-tauri/resources"
New-Item -ItemType Directory -Force -Path $dest | Out-Null
$files = @{
    "LICENSE" = "LICENSE"
    "COPYING" = "COPYING"
    "legal/NOTICE.md" = "NOTICE.md"
    "legal/SOURCE.txt" = "SOURCE.txt"
}
foreach ($pair in $files.GetEnumerator()) {
    $from = Join-Path $root $pair.Key
    if (-not (Test-Path $from)) { throw "Missing $($pair.Key)" }
    Copy-Item -LiteralPath $from -Destination (Join-Path $dest $pair.Value) -Force
}
Write-Output "Bundled legal files into $dest"
