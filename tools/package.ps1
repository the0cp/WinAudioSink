[CmdletBinding()]
param([string] $Compiler = 'makensis.exe')
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$app = Get-Item -LiteralPath "$root\dist\WinAudioSink.exe"
$version = $app.VersionInfo
if ($version.ProductName -ne 'WinAudioSink' -or !$version.ProductVersion) {
    throw 'Build WinAudioSink before packaging.'
}

# Package the exact portable executable, including when adding an installer to an existing release.
$parts = $version.FileMajorPart, $version.FileMinorPart, $version.FileBuildPart, $version.FilePrivatePart
& $Compiler /V2 /WX "/DVERSION=$($version.ProductVersion)" "/DNUMERIC_VERSION=$($parts -join '.')" "$PSScriptRoot\installer.nsi"
if ($LASTEXITCODE) { throw 'Installer compilation failed.' }

$files = $app, (Get-Item -LiteralPath "$root\dist\WinAudioSink-Setup.exe")
$files | ForEach-Object {
    $hash = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
    "$hash  $($_.Name)"
} | Set-Content -LiteralPath "$root\dist\SHA256SUMS.txt" -Encoding ascii
$files | Select-Object FullName, Length
