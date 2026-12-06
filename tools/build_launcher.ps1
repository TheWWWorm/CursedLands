param(
    [string]$Output = ".dev/launcher",
    [switch]$Test,
    [switch]$ToolsOnly,
    [switch]$NativeOnly
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$source = Join-Path $repo 'launcher/windows'
if (-not [IO.Path]::IsPathRooted($Output)) { $Output = Join-Path $repo $Output }
$Output = [IO.Path]::GetFullPath($Output)
New-Item -ItemType Directory -Force -Path $Output | Out-Null
$compiler = Join-Path $env:WINDIR 'Microsoft.NET/Framework64/v4.0.30319/csc.exe'
if (-not (Test-Path -LiteralPath $compiler)) { throw 'Install .NET Framework 4.8 on Windows to build the launcher.' }
$references = @('System.dll', 'System.Core.dll', 'System.Drawing.dll', 'System.Windows.Forms.dll', 'System.Web.Extensions.dll', 'System.Net.Http.dll', 'System.IO.Compression.dll', 'System.IO.Compression.FileSystem.dll') | ForEach-Object { '/reference:' + $_ }
$common = @('/nologo', '/optimize+', '/platform:x64', '/warnaserror+', ('/win32manifest:' + (Join-Path $source 'app.manifest'))) + $references
function Compile-Launcher([string]$Name, [string]$Main, [string]$Target, [string[]]$Extra = @()) {
    & $compiler @common "/target:$Target" "/out:$Output/$Name" (Join-Path $source 'Common.cs') (Join-Path $source $Main) @Extra
    if ($LASTEXITCODE -ne 0) { throw "Compilation failed: $Name" }
}
Compile-Launcher 'ReleaseTool.exe' 'ReleaseTool.cs' 'exe'
if ($ToolsOnly) { return }
$publicKey = Join-Path $source 'update-public-key.xml'
if (-not (Test-Path -LiteralPath $publicKey)) { throw 'The trusted public update key is missing.' }
$ui = @(('/win32icon:' + (Join-Path $repo 'launcher/assets/icon.ico')))
$hostFiles = @((Join-Path $source 'GameClient.cs'), (Join-Path $source 'StartupSettings.cs'), (Join-Path $source 'GraphicsAdapter.cs'), ('/resource:' + $publicKey + ',CursedLands.UpdateKey.xml'))
Compile-Launcher 'LauncherHost.exe' 'LauncherHost.cs' 'exe' $hostFiles
Compile-Launcher 'Cursed Lands Launcher.exe' 'Bootstrap.cs' 'winexe' $ui
# Lets Windows offer the .NET Framework 4.8 download when it is missing.
Copy-Item -LiteralPath (Join-Path $source 'Bootstrap.exe.config') -Destination (Join-Path $Output 'Cursed Lands Launcher.exe.config') -Force
Copy-Item -LiteralPath $publicKey -Destination (Join-Path $Output 'update-public-key.xml') -Force
if ($Test) {
    Compile-Launcher 'LauncherTests.exe' 'LauncherTests.cs' 'exe' @((Join-Path $source 'GraphicsAdapter.cs'), (Join-Path $source 'StartupSettings.cs'), (Join-Path $source 'GameClient.cs'))
    & (Join-Path $Output 'LauncherTests.exe')
    if ($LASTEXITCODE -ne 0) { throw 'Launcher checks failed.' }
}
if (-not $NativeOnly) {
    Push-Location (Join-Path $repo 'launcher')
    try {
        & npm.cmd ci --no-audit --no-fund
        if ($LASTEXITCODE -ne 0) { throw 'Launcher dependency installation failed.' }
        # Electron 45 installs its runtime explicitly rather than in postinstall.
        & node node_modules/electron/install.js
        if ($LASTEXITCODE -ne 0) { throw 'Electron runtime installation failed.' }
        & node electron/build.cjs --output $Output
        if ($LASTEXITCODE -ne 0) { throw 'Electron launcher packaging failed.' }
        if ($Test) {
            & node electron/check.cjs --ui-only
            if ($LASTEXITCODE -ne 0) { throw 'Electron interface checks failed.' }
        }
    } finally { Pop-Location }
}
Get-Item -LiteralPath (Join-Path $Output 'LauncherHost.exe'), (Join-Path $Output 'Cursed Lands Launcher.exe') | Select-Object Name, Length
