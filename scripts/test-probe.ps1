param([Parameter(Mandatory)][string]$Cli)
$ErrorActionPreference = 'Stop'
$testDir = Join-Path ([IO.Path]::GetTempPath()) ('audioswitch-' + [Guid]::NewGuid())
[IO.Directory]::CreateDirectory($testDir) | Out-Null
$wavePath = Join-Path $testDir 'áudio teste.wav'
$badPath = Join-Path $testDir 'corrompido.wav'
try {
    $writer = [IO.BinaryWriter]::new([IO.File]::Create($wavePath))
    try {
        $writer.Write([Text.Encoding]::ASCII.GetBytes('RIFF'))
        $writer.Write([uint32]16036)
        $writer.Write([Text.Encoding]::ASCII.GetBytes('WAVEfmt '))
        $writer.Write([uint32]16)
        $writer.Write([uint16]1)
        $writer.Write([uint16]1)
        $writer.Write([uint32]8000)
        $writer.Write([uint32]16000)
        $writer.Write([uint16]2)
        $writer.Write([uint16]16)
        $writer.Write([Text.Encoding]::ASCII.GetBytes('data'))
        $writer.Write([uint32]16000)
        $writer.Write([byte[]]::new(16000))
    } finally {
        $writer.Dispose()
    }
    $output = & $Cli probe $wavePath
    if ($LASTEXITCODE -ne 0) { throw 'Probe of valid WAV failed' }
    $result = $output | ConvertFrom-Json
    if (!$result.ok -or $result.schemaVersion -ne 1 -or
        $result.durationSeconds -ne 1 -or $result.streams.Count -ne 1 -or
        $result.streams[0].codec -ne 'pcm_s16le' -or $result.streams[0].sampleRate -ne 8000) {
        throw "Unexpected WAV probe result: $output"
    }

    [IO.File]::WriteAllText($badPath, 'Invalid input')
    $output = & $Cli probe $badPath
    if ($LASTEXITCODE -ne 1) { throw 'Expected nonzero exit for invalid media' }
    $result = $output | ConvertFrom-Json
    if ($result.ok -or $result.error.code -ne 'open_failed') {
        throw "Unexpected error result: $output"
    }
    $missingPath = Join-Path $testDir 'ausente.mkv'
    $output = & $Cli probe $missingPath
    if ($LASTEXITCODE -ne 1) { throw 'Expected exit 1 for a missing file' }
    $result = $output | ConvertFrom-Json
    if ($result.ok -or $result.schemaVersion -ne 1 -or $result.error.code -ne 'file_not_found') {
        throw "Unexpected missing-file result: $output"
    }

    $output = & $Cli probe $testDir
    if ($LASTEXITCODE -ne 1) { throw 'Expected exit 1 for a directory' }
    $result = $output | ConvertFrom-Json
    if ($result.ok -or $result.error.code -ne 'not_a_file') {
        throw "Unexpected directory result: $output"
    }

    # Windows PowerShell 5.1 turns native stderr into errors under 'Stop'.
    $ErrorActionPreference = 'Continue'
    & $Cli 2>&1 | Out-Null
    $usageStatus = $LASTEXITCODE
    & $Cli probe 2>&1 | Out-Null
    $missingPathStatus = $LASTEXITCODE
    $ErrorActionPreference = 'Stop'
    if ($usageStatus -ne 2) { throw 'Expected exit 2 for missing arguments' }
    if ($missingPathStatus -ne 2) { throw 'Expected exit 2 for a missing probe path' }
    Write-Output 'Native media probe smoke test passed.'
} finally {
    [IO.File]::Delete($wavePath)
    [IO.File]::Delete($badPath)
    [IO.Directory]::Delete($testDir)
}
