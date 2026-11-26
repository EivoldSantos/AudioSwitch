param([Parameter(Mandatory)][string[]]$Binary)
# Gate da fase 0: o binario nao pode importar DLLs de midia nem do runtime do VC.
# Exige dumpbin no PATH (terminal de desenvolvedor x64 ou ilammy/msvc-dev-cmd).
$ErrorActionPreference = 'Stop'
$forbidden = '^(avcodec|avformat|avutil|swresample|swscale|avfilter|ffmpeg|mkv|opencv|vcruntime|msvcp|concrt|python|node)'
$failed = $false
foreach ($path in $Binary) {
    $dumpbin = & dumpbin /dependents $path
    if ($LASTEXITCODE -ne 0) { throw "dumpbin failed for $path" }
    $imports = $dumpbin | ForEach-Object { $_.Trim() } | Where-Object { $_ -match '\.dll$' }
    $bad = $imports | Where-Object { $_ -match $forbidden }
    Write-Output ("{0}: {1} imports" -f (Split-Path $path -Leaf), @($imports).Count)
    $imports | ForEach-Object { Write-Output "  $_" }
    if ($bad) { Write-Error ("{0} imports forbidden DLLs: {1}" -f $path, ($bad -join ', ')); $failed = $true }
}
if ($failed) { exit 1 }
Write-Output 'Static link check passed.'
