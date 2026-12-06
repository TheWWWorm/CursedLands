param(
    [Parameter(Mandatory=$true)][string]$Game,
    [Parameter(Mandatory=$true)][string]$Output,
    [Parameter(Mandatory=$true)][string]$SourceCommit,
    [string]$Version = '',
    [string]$LauncherBuild = '.dev/launcher',
    [string]$PrivateKey = (Join-Path $env:LOCALAPPDATA 'CursedLands/release-signing/update-private-key.xml')
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
function Absolute-Path([string]$Value) {
    if (-not [IO.Path]::IsPathRooted($Value)) { $Value = Join-Path $repo $Value }
    return [IO.Path]::GetFullPath($Value)
}
$Game = Absolute-Path $Game
$Output = Absolute-Path $Output
$LauncherBuild = Absolute-Path $LauncherBuild
$PrivateKey = Absolute-Path $PrivateKey
if ($SourceCommit -notmatch '^[0-9a-fA-F]{40}$') { throw 'SourceCommit must be the exact tested game source commit.' }
if (-not $Version) {
    $Version = ((Get-Content -LiteralPath (Join-Path $repo 'unreal/CursedLandsUE/Config/DefaultGame.ini') | Where-Object { $_ -match '^ProjectVersion=' }) -replace '^ProjectVersion=', '').Trim()
}
if (-not (Test-Path -LiteralPath $PrivateKey -PathType Leaf)) { throw 'The private update signing key is missing. Keep it outside game, build and output folders.' }
$tool = Join-Path $LauncherBuild 'ReleaseTool.exe'
if (-not (Test-Path -LiteralPath $tool -PathType Leaf)) { throw 'Run tools/build_launcher.ps1 before packaging.' }
& python (Join-Path $repo 'tools/check_release_assets.py') $Game $LauncherBuild
if ($LASTEXITCODE -ne 0) { throw 'Input asset validation failed.' }
& $tool pack $Game $LauncherBuild $Output $Version $PrivateKey
if ($LASTEXITCODE -ne 0) { throw 'Launcher packaging failed.' }
& $tool verify $Output (Join-Path $LauncherBuild 'update-public-key.xml')
if ($LASTEXITCODE -ne 0) { throw 'Signed package verification failed.' }
& python (Join-Path $repo 'tools/check_release_assets.py') $Output
if ($LASTEXITCODE -ne 0) { throw 'Output asset validation failed.' }
$artifacts = @(Get-ChildItem -LiteralPath $Output -File | Where-Object Extension -eq '.zip' | ForEach-Object {
    [ordered]@{ name = $_.Name; bytes = $_.Length; sha256 = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant() }
})
$receipt = [ordered]@{
    schema = 1
    game_version = $Version
    game_source_commit = $SourceCommit
    launcher_source_commit = (& git -C $repo rev-parse HEAD).Trim()
    launcher_working_tree = @(& git -C $repo status --porcelain -- launcher tools/build_launcher.ps1 tools/package_launcher.ps1)
    created_utc = [DateTime]::UtcNow.ToString('o')
    published = $false
    artifacts = $artifacts
}
$receipt | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $Output 'local-build-receipt.json') -Encoding utf8
Write-Output "Verified local launcher packages: $Output"
