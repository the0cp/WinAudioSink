#include "recovery.h"
#include <ks.h>
#include <ksmedia.h>
#include <cfgmgr32.h>
#include <initguid.h>
#include <devpkey.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <devicetopology.h>
#include <audiopolicy.h>
#include <functiondiscoverykeys_devpkey.h>
#include <string_view>

using namespace winrt;

namespace {
// The A2DP capture endpoint is a child of the selected interface's device, hidden from normal input lists.
com_ptr<IMMDevice> captureDevice(IMMDeviceEnumerator* devices, const wchar_t* source) {
    wchar_t instance[MAX_DEVICE_ID_LEN]{};
    DEVPROPTYPE type{};
    ULONG size = sizeof(instance);
    DEVINST node{}, child{};
    if (CM_Get_Device_Interface_PropertyW(source, &DEVPKEY_Device_InstanceId, &type,
                                          reinterpret_cast<PBYTE>(instance), &size, 0) != CR_SUCCESS ||
        type != DEVPROP_TYPE_STRING || CM_Locate_DevNodeW(&node, instance, 0) != CR_SUCCESS ||
        CM_Get_Child(&child, node, 0) != CR_SUCCESS)
        return nullptr;

    constexpr std::wstring_view prefix = L"SWD\\MMDEVAPI\\";
    do {
        if (CM_Get_Device_IDW(child, instance, MAX_DEVICE_ID_LEN, 0) != CR_SUCCESS ||
            _wcsnicmp(instance, prefix.data(), prefix.size()) != 0)
            continue;
        com_ptr<IMMDevice> device;
        if (FAILED(devices->GetDevice(instance + prefix.size(), device.put()))) continue;
        auto endpoint = device.try_as<IMMEndpoint>();
        EDataFlow flow{};
        if (endpoint && SUCCEEDED(endpoint->GetDataFlow(&flow)) && flow == eCapture) return device;
    } while (CM_Get_Sibling(&child, child, 0) == CR_SUCCESS);
    return nullptr;
}

template <typename T> com_ptr<T> activate(IMMDevice* device) {
    com_ptr<T> result;
    device->Activate(__uuidof(T), CLSCTX_ALL, nullptr, result.put_void());
    return result;
}

std::optional<bool> isStreaming(IMMDevice* input) {
    // Reusing the topology across samples can return a stale Bluetooth jack state.
    auto topology = activate<IDeviceTopology>(input);
    com_ptr<IConnector> connector, adapter;
    if (!topology || FAILED(topology->GetConnector(0, connector.put())) ||
        FAILED(connector->GetConnectedTo(adapter.put())))
        return {};

    auto part = adapter.try_as<IPart>();
    com_ptr<IKsJackDescription2> capabilities;
    KSJACK_DESCRIPTION2 info{};
    if (!part || FAILED(part->Activate(CLSCTX_ALL, __uuidof(IKsJackDescription2), capabilities.put_void())) ||
        FAILED(capabilities->GetJackDescription2(0, &info)) ||
        !(info.JackCapabilities & JACKDESC2_PRESENCE_DETECT_CAPABILITY))
        return {};

    com_ptr<IKsJackDescription> jack;
    KSJACK_DESCRIPTION value{};
    if (FAILED(part->Activate(CLSCTX_ALL, __uuidof(IKsJackDescription), jack.put_void())) ||
        FAILED(jack->GetJackDescription(0, &value)))
        return {};
    return value.IsConnected != FALSE;
}

std::wstring property(IPropertyStore* properties, const PROPERTYKEY& key) {
    PROPVARIANT value{};
    if (FAILED(properties->GetValue(key, &value))) return {};
    std::wstring text;
    if (value.vt == VT_LPWSTR && value.pwszVal) text = value.pwszVal;
    PropVariantClear(&value);
    return text;
}

com_ptr<ISimpleAudioVolume> playbackSession(IMMDevice* input, IMMDevice* output) {
    com_ptr<IPropertyStore> properties;
    if (FAILED(input->OpenPropertyStore(STGM_READ, properties.put()))) return nullptr;
    const auto guid = property(properties.get(), PKEY_AudioEndpoint_GUID);
    const auto name = property(properties.get(), PKEY_Device_FriendlyName);
    if (guid.size() != 38 || name.empty()) return nullptr;

    auto manager = activate<IAudioSessionManager2>(output);
    com_ptr<IAudioSessionEnumerator> sessions;
    int count{};
    if (!manager || FAILED(manager->GetSessionEnumerator(sessions.put())) || FAILED(sessions->GetCount(&count)))
        return nullptr;

    // Windows tags the A2DP render session with the capture endpoint GUID.
    // Skip unknown formats and duplicate matches, including phones with the same name.
    const auto suffix = L"%b" + guid;
    com_ptr<ISimpleAudioVolume> match;
    for (int i = 0; i < count; ++i) {
        com_ptr<IAudioSessionControl> session;
        AudioSessionState state{};
        if (FAILED(sessions->GetSession(i, session.put())) || FAILED(session->GetState(&state)) ||
            state != AudioSessionStateActive)
            continue;
        LPWSTR display{};
        if (FAILED(session->GetDisplayName(&display))) continue;
        const bool sameName = display && display == name;
        CoTaskMemFree(display);
        if (!sameName) continue;

        auto control = session.try_as<IAudioSessionControl2>();
        LPWSTR id{};
        if (!control || FAILED(control->GetSessionIdentifier(&id)) || !id) continue;
        const auto size = wcslen(id);
        const bool sameEndpoint = size >= suffix.size() && !_wcsicmp(id + size - suffix.size(), suffix.c_str());
        CoTaskMemFree(id);
        if (!sameEndpoint) continue;
        if (match) return nullptr;
        match = session.try_as<ISimpleAudioVolume>();
    }
    return match;
}

bool audible(IMMDevice* device) {
    auto volume = activate<IAudioEndpointVolume>(device);
    BOOL muted{};
    float level{};
    return volume && SUCCEEDED(volume->GetMute(&muted)) && !muted &&
           SUCCEEDED(volume->GetMasterVolumeLevelScalar(&level)) && level > 0;
}

void restartAudio(IMMDeviceEnumerator* devices, IMMDevice* input, IAudioMeterInformation* meter, HANDLE cancel) {
    com_ptr<IMMDevice> output;
    if (FAILED(devices->GetDefaultAudioEndpoint(eRender, eMultimedia, output.put())) ||
        !audible(input) || !audible(output.get()))
        return;

    auto volume = playbackSession(input, output.get());
    BOOL muted{};
    float level{}, peak{};
    if (!volume || FAILED(volume->GetMasterVolume(&level)) || level <= 0 ||
        FAILED(meter->GetPeakValue(&peak)) || peak > 0 || FAILED(volume->GetMute(&muted)) || muted ||
        WaitForSingleObject(cancel, 0) != WAIT_TIMEOUT || volume->SetMute(TRUE, nullptr) != S_OK)
        return;

    // Cycling only the phone's render session restarts the stalled Windows A2DP capture path.
    // Disconnect wakes this wait and restores our mute before the connection is released.
    WaitForSingleObject(cancel, 1000);
    volume->SetMute(FALSE, nullptr);
}

void monitor(const wchar_t* source, HANDLE cancel) {
    com_ptr<IMMDeviceEnumerator> devices;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                                devices.put_void())))
        return;

    StreamStart stream;
    com_ptr<IMMDevice> input;
    com_ptr<IAudioMeterInformation> meter;
    while (WaitForSingleObject(cancel, 1000) == WAIT_TIMEOUT) {
        if (!input) {
            input = captureDevice(devices.get(), source);
            if (!input) continue;
            meter = activate<IAudioMeterInformation>(input.get());
            if (!meter) return;
        }
        float peak{};
        if (FAILED(meter->GetPeakValue(&peak))) {
            meter = nullptr;
            input = nullptr;
            stream.needsRecovery(std::nullopt, 0);
            continue;
        }
        if (stream.needsRecovery(isStreaming(input.get()), peak))
            restartAudio(devices.get(), input.get(), meter.get(), cancel);
    }
}
} // namespace

void AudioRecovery::start(const hstring& id) {
    source = id;
    cancel.attach(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!cancel) return;
    worker.attach(CreateThread(nullptr, 0, [](void* context) -> DWORD {
        const auto& self = *static_cast<AudioRecovery*>(context);
        if (SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) {
            monitor(self.source.c_str(), self.cancel.get());
            CoUninitialize();
        }
        return 0;
    }, this, 0, nullptr));
}

void AudioRecovery::stop() {
    if (worker) {
        SetEvent(cancel.get());
        WaitForSingleObject(worker.get(), INFINITE);
        worker.close();
    }
    cancel.close();
    source.clear();
}
