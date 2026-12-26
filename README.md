# <img src="images/icon.png" width="36" alt=""> WinAudioSink

**A modern, lightweight Bluetooth audio receiver for Windows 10 and 11.**

Play phone audio through your PC’s speakers or headphones. No phone app required.

**Windows x64** · [Installer](https://github.com/the0cp/WinAudioSink/releases/latest/download/WinAudioSink-Setup.exe) (185 KiB) · [Portable EXE](https://github.com/the0cp/WinAudioSink/releases/latest/download/WinAudioSink.exe) (286 KiB) · [Release notes & SHA-256](https://github.com/the0cp/WinAudioSink/releases/latest)

<p align="center">
  <img src="images/light.png" width="396" alt="WinAudioSink in light mode showing two paired phones">
  <img src="images/dark.png" width="396" alt="WinAudioSink in dark mode with Pixel 8 connected and Galaxy S24 ready to switch">
</p>

## Use your PC as a Bluetooth speaker

1. Pair your phone in Windows Bluetooth settings.
2. Open **WinAudioSink** from the Start menu or run the portable EXE. Select **Connect** next to your phone.
3. Play music or a video. If needed, select your PC as the phone’s media output.

The resizable window fits your paired devices. Minimize it to the taskbar or close it to the system tray to keep listening. To quit on close, turn off **Settings → Close to tray**.

If your phone reconnects but stays silent, WinAudioSink automatically tries to restore playback on supported devices.

Uses Windows’ built-in **A2DP Sink** for media playback from one device at a time. Requires Windows 10 version 2004 or later, or Windows 11.

[MIT license](LICENSE)

<details>
<summary>Build from source</summary>

WinAudioSink is a native Win32 app built with C++/WinRT. Install Visual Studio 2022 or later with Desktop development with C++, Windows SDK 10.0.26100 and PowerShell 7.

```powershell
pwsh -File .\build.ps1
```

Run `dist\WinAudioSink.exe`. To package the installer and generate SHA-256 checksums, add [NSIS 3](https://nsis.sourceforge.io/Download/) to your PATH and run `pwsh -File .\tools\package.ps1`.

</details>
