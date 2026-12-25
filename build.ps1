[CmdletBinding()]
param([switch] $DeviceFixture)
$ErrorActionPreference = 'Stop'
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'Install Visual Studio with the Desktop development with C++ workload and a Windows SDK.' }
& "$vs\Common7\Tools\Launch-VsDevShell.ps1" -Arch amd64 -HostArch amd64 -SkipAutomaticLocation
Push-Location $PSScriptRoot
try {
    New-Item -ItemType Directory -Force build, dist | Out-Null
    & .\tools\icon.ps1 -Directory "$PSScriptRoot\build"
    rc.exe /nologo /fo build\app.res src\app.rc
    if ($LASTEXITCODE) { throw 'Resource compilation failed.' }
    $receiver = if ($DeviceFixture) { 'tests\devices.cpp' } else { 'src\audio.cpp', 'src\recovery.cpp' }
    $executable = if ($DeviceFixture) { 'build\ReceiverFixture.exe' } else { 'dist\WinAudioSink.exe' }
    cl.exe /nologo /std:c++20 /permissive- /EHsc /utf-8 /W4 /O1 /MT /Gy /MP /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN /Fo:build\ src\main.cpp $receiver build\app.res "/Fe:$executable" /link /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF windowsapp.lib CoreMessaging.lib user32.lib shell32.lib gdi32.lib gdiplus.lib advapi32.lib dwmapi.lib ole32.lib comctl32.lib cfgmgr32.lib
    if ($LASTEXITCODE) { throw 'C++ build failed.' }
    Get-Item -LiteralPath $executable | Select-Object FullName,Length
} finally {
    Pop-Location
}
