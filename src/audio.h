#pragma once
#include "recovery.h"
#include <windows.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Devices.Enumeration.h>
#include <winrt/Windows.Media.Audio.h>
#include <winrt/Windows.Media.Devices.h>
#include <winrt/Windows.System.h>
#include <chrono>
#include <functional>
#include <string>
#include <vector>

inline constexpr wchar_t settingsKey[] = L"Software\\BluetoothReceiver";

struct Source {
    winrt::hstring id;
    std::wstring name;
};

class Receiver {
  public:
    std::vector<Source> devices;
    winrt::hstring active;
    winrt::hstring failed;
    std::wstring error;
    std::wstring output = L"Default audio output";
    bool scanning = true;
    bool connecting = false;
    std::function<void()> changed;

    void start(bool autoConnect);
    void disconnect();
    void stop();
    winrt::fire_and_forget connect(winrt::hstring id);

  private:
    AudioRecovery recovery;
    winrt::Windows::System::DispatcherQueue queue{nullptr};
    winrt::Windows::Devices::Enumeration::DeviceWatcher watcher{nullptr};
    winrt::Windows::Media::Audio::AudioPlaybackConnection connection{nullptr};
    winrt::event_token stateToken{};
    winrt::event_token outputToken{};
    winrt::hstring last;
    std::chrono::steady_clock::time_point readyAfter{};
    bool stopped = false;
    winrt::fire_and_forget readOutput();
};
