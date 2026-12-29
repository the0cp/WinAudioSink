# WinAudioSink privacy policy

Effective December 29, 2026

WinAudioSink plays audio from a paired Bluetooth device through your Windows PC. It runs locally, requires no account, and includes no advertising, analytics, or tracking.

## What the app uses

- **Device information.** WinAudioSink reads the names and identifiers of paired Bluetooth audio sources and the current Windows audio output so you can choose a device and see where audio will play.
- **Audio playback.** Windows handles the audio stream. To detect and recover from a silent connection, WinAudioSink checks local audio endpoint and session information, playback state, mute and volume settings, and peak levels. It does not record, save, or upload audio.
- **Preferences.** WinAudioSink remembers the identifier of the last connected device and your preferences, including automatic connection and closing to the tray. Windows manages the sign-in startup setting.

## Storage and control

Settings are kept on your PC under your Windows user profile and protected by Windows account permissions. Connecting a different device replaces the saved identifier. You can disconnect at any time, turn off automatic connection in Settings, or choose Exit to stop the app.

To clear the Microsoft Store edition's local app data, use **Settings → Apps → WinAudioSink → Advanced options → Reset** in Windows. For the standalone edition, turn off **Start at sign-in** and exit the app. Its preferences remain in `HKEY_CURRENT_USER\Software\BluetoothReceiver` until removed. Windows manages Bluetooth pairing separately.

## Sharing and contact

WinAudioSink does not send this information to the developer, advertisers, or other third parties. Microsoft Store and Windows services operate under [Microsoft's privacy statement](https://privacy.microsoft.com/privacystatement).

For questions about this policy, [contact the developer on GitHub](https://github.com/the0cp/WinAudioSink/issues). Issues are public. Please omit personal information, device identifiers, and audio files.
