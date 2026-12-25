[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
$dist = Join-Path $PSScriptRoot '..\dist'
$portable = Get-Item -LiteralPath "$dist\WinAudioSink.exe"
$setup = Get-Item -LiteralPath "$dist\WinAudioSink-Setup.exe"
$folder = "$env:LOCALAPPDATA\Programs\WinAudioSink"
$shortcut = Join-Path ([Environment]::GetFolderPath('Programs')) 'WinAudioSink.lnk'
$registration = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\WinAudioSink'
$run = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
$startup = (Get-ItemProperty -LiteralPath $run).BluetoothReceiver
$installed = "$folder\WinAudioSink.exe"

foreach ($path in $folder, $shortcut, $registration) {
    if (Test-Path -LiteralPath $path) { throw "Existing installation found at $path. Use a clean account." }
}

try {
    foreach ($step in 'install', 'reinstall') {
        $process = Start-Process -FilePath $setup.FullName -ArgumentList '/S' -WindowStyle Hidden -Wait -PassThru
        if ($process.ExitCode) { throw "Setup failed with code $($process.ExitCode)" }
        if ((Get-FileHash -LiteralPath $installed).Hash -ne (Get-FileHash -LiteralPath $portable.FullName).Hash) {
            throw 'Installed and portable executables differ.'
        }
        if (!(Test-Path -LiteralPath $shortcut)) { throw 'Start menu shortcut is missing.' }
        $link = (New-Object -ComObject WScript.Shell).CreateShortcut($shortcut)
        if ($link.TargetPath -ne $installed -or $link.Arguments -or $link.WorkingDirectory -ne $folder) {
            throw 'Incorrect Start menu shortcut.'
        }
        $entry = Get-ItemProperty -LiteralPath $registration
        if ($entry.DisplayVersion -ne $portable.VersionInfo.ProductVersion -or
            $entry.UninstallString -ne ('"' + $folder + '\Uninstall.exe"')) {
            throw 'Incorrect uninstall registration.'
        }
        Write-Output "PASS $step, portable binary match, Start menu shortcut and uninstall registration"
    }
} finally {
    if (Test-Path -LiteralPath "$folder\Uninstall.exe") {
        $process = Start-Process -FilePath "$folder\Uninstall.exe" -ArgumentList '/S' -WindowStyle Hidden -Wait -PassThru
        if ($process.ExitCode) { throw "Uninstall failed with code $($process.ExitCode)" }
    }
}
foreach ($path in $folder, $shortcut, $registration) {
    if (Test-Path -LiteralPath $path) { throw "Uninstall left behind $path" }
}
if ((Get-ItemProperty -LiteralPath $run).BluetoothReceiver -ne $startup) { throw 'Sign-in setting changed.' }
Write-Output 'PASS uninstall and sign-in setting preservation'
