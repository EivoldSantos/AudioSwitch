$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$src = Join-Path $root 'core\src'
$hits = Get-ChildItem -Path $src -Include *.cpp,*.hpp -File | ForEach-Object {
    Select-String -Path $_.FullName -Pattern 'std::ifstream|std::ofstream|fs::path\s*\('
}
if ($hits) {
    $hits | ForEach-Object { Write-Output ("{0}:{1}: {2}" -f $_.Path, $_.LineNumber, $_.Line.Trim()) }
    throw "core/src cannot use std::ifstream, std::ofstream or fs::path(string). Use io_utf8."
}
Write-Output 'UTF-8 I/O check passed.'
