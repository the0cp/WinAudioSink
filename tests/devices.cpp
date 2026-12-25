// Linked only into ReceiverFixture.exe. The real panel sees a controllable list of audio sources.
#include "../src/audio.h"
#include <commctrl.h>
#include <algorithm>

namespace {
// Exercise the production decision on one-second samples without changing the system mixer.
static_assert([] {
    StreamStart stream;
    for (int i = 0; i < 10; ++i)
        if (stream.needsRecovery(false, 0) || stream.needsRecovery(std::nullopt, 0)) return false;
    for (int i = 0; i < 3; ++i)
        if (stream.needsRecovery(true, 0)) return false;
    if (stream.needsRecovery(std::nullopt, 0)) return false;
    for (int i = 1; i <= 20; ++i)
        if (stream.needsRecovery(true, 0) != (i == 4 || i == 8)) return false;
    if (stream.needsRecovery(false, 0)) return false;
    for (int i = 1; i <= 4; ++i)
        if (stream.needsRecovery(true, 0) != (i == 4)) return false;
    if (stream.needsRecovery(true, 0.01f)) return false;
    for (int i = 0; i < 20; ++i)
        if (stream.needsRecovery(true, 0)) return false;
    return true;
}(), "Only recover a silent stream start, with at most two attempts until playback pauses");

void setCount(Receiver& receiver, size_t count) {
    const wchar_t* names[] = {L"Pixel 8", L"Galaxy S24", L"iPhone 15", L"OnePlus 12",
                              L"Work phone with a very long Bluetooth device name"};
    receiver.devices.clear();
    for (size_t i = 0; i < count; ++i) {
        const auto id = std::to_wstring(i + 1);
        receiver.devices.push_back({winrt::hstring(id), i < std::size(names) ? names[i] : L"Phone " + id});
    }
    if (std::ranges::find(receiver.devices, receiver.active, &Source::id) == receiver.devices.end())
        receiver.disconnect();
    receiver.changed();
}

LRESULT CALLBACK fixtureProc(HWND hwnd, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data) {
    auto& receiver = *reinterpret_cast<Receiver*>(data);
    if (message == WM_APP + 65 && w <= 100) {
        setCount(receiver, w);
        return 0;
    }
    return DefSubclassProc(hwnd, message, w, l);
}
} // namespace

void Receiver::start(bool) {
    const auto hwnd = FindWindowW(L"BluetoothReceiver.Flyout", nullptr);
    winrt::check_bool(SetWindowSubclass(hwnd, fixtureProc, 1, reinterpret_cast<DWORD_PTR>(this)));
    scanning = false;
    output = L"Speakers (Realtek Audio)";
    setCount(*this, 3);
}

winrt::fire_and_forget Receiver::connect(winrt::hstring id) {
    active = id;
    changed();
    co_return;
}

void Receiver::disconnect() { active.clear(); }
void Receiver::stop() {}
