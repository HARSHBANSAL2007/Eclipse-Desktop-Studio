#include "audio.h"

#include <wrl/implements.h>
#include <algorithm>
#include <cmath>

using namespace Microsoft::WRL;

namespace {
class EndpointEvents : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IAudioEndpointVolumeCallback, FtmBase> {
public:
    EndpointEvents(HWND window, WPARAM kind) : window_(window), kind_(kind) {}
    HRESULT STDMETHODCALLTYPE OnNotify(PAUDIO_VOLUME_NOTIFICATION_DATA) override {
        PostMessageW(window_, IslandAudioChanged, kind_, 0);
        return S_OK;
    }
private:
    HWND window_;
    WPARAM kind_;
};

class DeviceEvents : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IMMNotificationClient, FtmBase> {
public:
    explicit DeviceEvents(HWND window) : window_(window) {}
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow, ERole role, LPCWSTR) override {
        if (role == eConsole) Notify();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { Notify(); return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }
private:
    void Notify() const { PostMessageW(window_, IslandEndpointChanged, 0, 0); }
    HWND window_;
};
}

void IslandAudio::Start(HWND window) {
    Stop();
    window_ = window;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(enumerator_.GetAddressOf())))) return;
    auto events = Make<DeviceEvents>(window);
    if (events && SUCCEEDED(enumerator_->RegisterEndpointNotificationCallback(events.Get()))) deviceEvents_ = events;
    Rebind();
}

void IslandAudio::Disconnect() {
    if (outputEvents_) output_->UnregisterControlChangeNotify(outputEvents_.Get());
    if (inputEvents_) input_->UnregisterControlChangeNotify(inputEvents_.Get());
    outputEvents_.Reset();
    inputEvents_.Reset();
    output_.Reset();
    input_.Reset();
}

void IslandAudio::Stop() {
    Disconnect();
    if (deviceEvents_) enumerator_->UnregisterEndpointNotificationCallback(deviceEvents_.Get());
    deviceEvents_.Reset();
    enumerator_.Reset();
    window_ = nullptr;
}

void IslandAudio::Rebind() {
    Disconnect();
    if (!enumerator_) return;
    const auto bind = [this](EDataFlow flow, ComPtr<IAudioEndpointVolume>& endpoint,
                             ComPtr<IAudioEndpointVolumeCallback>& callback) {
        ComPtr<IMMDevice> device;
        if (FAILED(enumerator_->GetDefaultAudioEndpoint(flow, eConsole, device.GetAddressOf())) ||
            FAILED(device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_INPROC_SERVER, nullptr,
                                    reinterpret_cast<void**>(endpoint.GetAddressOf())))) return;
        auto events = Make<EndpointEvents>(window_, static_cast<WPARAM>(flow));
        if (events && SUCCEEDED(endpoint->RegisterControlChangeNotify(events.Get()))) callback = events;
    };
    bind(eRender, output_, outputEvents_);
    bind(eCapture, input_, inputEvents_);
}

AudioState IslandAudio::Read() const {
    AudioState state;
    float volume = 0;
    BOOL muted = FALSE;
    if (output_ && SUCCEEDED(output_->GetMasterVolumeLevelScalar(&volume))) {
        state.volume = static_cast<int>(std::lround(volume * 100));
        if (SUCCEEDED(output_->GetMute(&muted))) state.muted = muted != FALSE;
    }
    if (input_ && SUCCEEDED(input_->GetMute(&muted))) {
        state.microphoneAvailable = true;
        state.microphoneMuted = muted != FALSE;
    }
    return state;
}

bool IslandAudio::ChangeVolume(float delta) const {
    float level = 0;
    return output_ && SUCCEEDED(output_->GetMasterVolumeLevelScalar(&level)) &&
           SUCCEEDED(output_->SetMasterVolumeLevelScalar(std::clamp(level + delta, 0.0f, 1.0f), nullptr));
}

bool IslandAudio::SetVolume(float level) const {
    return output_ && SUCCEEDED(output_->SetMasterVolumeLevelScalar(std::clamp(level, 0.0f, 1.0f), nullptr));
}

bool IslandAudio::ToggleOutputMute() const {
    BOOL mute = FALSE;
    return output_ && SUCCEEDED(output_->GetMute(&mute)) && SUCCEEDED(output_->SetMute(!mute, nullptr));
}

bool IslandAudio::ToggleMicrophone() const {
    BOOL mute = FALSE;
    return input_ && SUCCEEDED(input_->GetMute(&mute)) && SUCCEEDED(input_->SetMute(!mute, nullptr));
}
