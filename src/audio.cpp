#include "audio.h"
#include <algorithm>
#include <utility>
#include <winrt/Windows.Foundation.Collections.h>

using namespace winrt;
using namespace Windows::Devices::Enumeration;
using namespace Windows::Media::Audio;
using namespace Windows::Media::Devices;

static std::wstring failureCode(HRESULT code) {
    wchar_t text[48];
    swprintf_s(text, L"Connection failed (0x%08X)", static_cast<unsigned>(code));
    return text;
}

void Receiver::start(bool autoConnect) {
    queue = Windows::System::DispatcherQueue::GetForCurrentThread();
    wchar_t value[1024]{};
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, settingsKey, L"LastDevice", RRF_RT_REG_SZ, nullptr, value, &size) ==
        ERROR_SUCCESS)
        last = value;

    readOutput();
    outputToken = MediaDevice::DefaultAudioRenderDeviceChanged([this, ui = queue](auto const&, auto const&) {
        ui.TryEnqueue([this] {
            if (!stopped) readOutput();
        });
    });

    // DeviceWatcher callbacks arrive on worker threads. All model and window changes run on the UI queue.
    watcher = DeviceInformation::CreateWatcher(AudioPlaybackConnection::GetDeviceSelector());
    watcher.Added([this, ui = queue](auto const&, DeviceInformation const& device) {
        ui.TryEnqueue([this, id = device.Id(), name = device.Name()] {
            if (stopped || std::ranges::find(devices, id, &Source::id) != devices.end()) return;
            devices.insert(id == last ? devices.begin() : devices.end(),
                           Source{id, name.empty() ? L"Bluetooth device" : name.c_str()});
            changed();
        });
    });
    watcher.Removed([this, ui = queue](auto const&, DeviceInformationUpdate const& device) {
        ui.TryEnqueue([this, id = device.Id()] {
            if (stopped) return;
            if (active == id) disconnect();
            if (failed == id) {
                failed.clear();
                error.clear();
            }
            std::erase_if(devices, [&](const Source& source) { return source.id == id; });
            changed();
        });
    });
    watcher.EnumerationCompleted([this, ui = queue, autoConnect](auto const&, auto const&) {
        ui.TryEnqueue([this, autoConnect] {
            if (stopped) return;
            scanning = false;
            if (autoConnect && active.empty() && !devices.empty() && devices.front().id == last) connect(last);
            changed();
        });
    });
    watcher.Stopped([this, ui = queue](auto const& sender, auto const&) {
        if (sender.Status() != DeviceWatcherStatus::Aborted) return;
        ui.TryEnqueue([this] {
            if (stopped) return;
            scanning = false;
            error = L"Scan stopped. Restart the app.";
            changed();
        });
    });
    watcher.Start();
}

fire_and_forget Receiver::readOutput() {
    try {
        const auto id = MediaDevice::GetDefaultAudioRenderId(AudioDeviceRole::Default);
        if (id.empty()) {
            output = L"No audio output found";
        } else {
            const auto endpoint = co_await DeviceInformation::CreateFromIdAsync(id);
            if (stopped || id != MediaDevice::GetDefaultAudioRenderId(AudioDeviceRole::Default)) co_return;
            output = endpoint ? endpoint.Name().c_str() : L"No audio output found";
        }
    } catch (const hresult_error&) {
        output = L"Audio output unavailable";
    }
    if (!stopped) changed();
}

fire_and_forget Receiver::connect(hstring id) {
    disconnect();
    failed.clear();
    error.clear();
    active = id;
    connecting = true;
    changed();
    AudioPlaybackConnection session{nullptr};
    try {
        // Windows can deliver the previous A2DP disconnect to an immediately reopened session.
        const auto wait = readyAfter - std::chrono::steady_clock::now();
        if (wait > std::chrono::milliseconds::zero()) {
            const auto ui = queue;
            co_await resume_after(std::chrono::ceil<std::chrono::milliseconds>(wait));
            if (!(co_await resume_foreground(ui))) co_return;
            if (active != id || !connecting || connection) co_return;
        }
        session = AudioPlaybackConnection::TryCreateFromId(id);
        if (!session) {
            error = L"Check Bluetooth pairing";
        } else {
            connection = session;
            stateToken = session.StateChanged([this, ui = queue](auto const& sender, auto const&) {
                ui.TryEnqueue([this, sender] {
                    if (stopped || sender != connection || connecting) return;
                    if (sender.State() == AudioPlaybackConnectionState::Closed) {
                        disconnect();
                        changed();
                    }
                });
            });
            co_await session.StartAsync();
            // Cancel or removal can close the session while Windows is opening it.
            if (connection != session) co_return;
            const auto result = co_await session.OpenAsync();
            if (connection != session) co_return;
            switch (result.Status()) {
            case AudioPlaybackConnectionOpenResultStatus::Success: {
                // The state notification can lag a successful OpenAsync on Android.
                connecting = false;
                recovery.start(id);
                last = id;
                const auto status = RegSetKeyValueW(HKEY_CURRENT_USER, settingsKey, L"LastDevice", REG_SZ,
                                                    id.c_str(), (id.size() + 1) * sizeof(wchar_t));
                if (status != ERROR_SUCCESS) error = L"Connected. Device not saved.";
                changed();
                co_return;
            }
            case AudioPlaybackConnectionOpenResultStatus::RequestTimedOut:
                error = L"Connection timed out";
                break;
            case AudioPlaybackConnectionOpenResultStatus::DeniedBySystem:
                error = L"Windows denied the connection";
                break;
            default:
                error = failureCode(result.ExtendedError());
            }
        }
    } catch (const hresult_error& e) {
        if (session != connection) co_return;
        error = failureCode(e.code());
    }
    failed = id;
    disconnect();
    changed();
}

void Receiver::disconnect() {
    recovery.stop();
    connecting = false;
    active.clear();
    if (!connection) return;
    connection.StateChanged(stateToken);
    auto previous = std::exchange(connection, nullptr);
    try {
        previous.Close();
        readyAfter = std::chrono::steady_clock::now() + std::chrono::milliseconds(600);
    } catch (const hresult_error& e) {
        if (e.code() != RO_E_CLOSED) error = L"Couldn't close the connection";
    }
}

void Receiver::stop() {
    stopped = true;
    MediaDevice::DefaultAudioRenderDeviceChanged(outputToken);
    if (watcher && (watcher.Status() == DeviceWatcherStatus::Started ||
                    watcher.Status() == DeviceWatcherStatus::EnumerationCompleted))
        watcher.Stop();
    disconnect();
}
