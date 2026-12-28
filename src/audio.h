#pragma once

#include <windows.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <wrl/client.h>

constexpr UINT IslandAudioChanged = WM_APP + 22;
constexpr UINT IslandEndpointChanged = WM_APP + 23;

struct AudioState {
    int volume = -1;
    bool muted = false;
    bool microphoneAvailable = false;
    bool microphoneMuted = false;
};

class IslandAudio {
public:
    ~IslandAudio() { Stop(); }
    void Start(HWND window);
    void Stop();
    void Rebind();
    AudioState Read() const;
    bool ChangeVolume(float delta) const;
    bool SetVolume(float level) const;
    bool ToggleOutputMute() const;
    bool ToggleMicrophone() const;

private:
    void Disconnect();
    HWND window_ = nullptr;
    Microsoft::WRL::ComPtr<IMMDeviceEnumerator> enumerator_;
    Microsoft::WRL::ComPtr<IMMNotificationClient> deviceEvents_;
    Microsoft::WRL::ComPtr<IAudioEndpointVolume> output_, input_;
    Microsoft::WRL::ComPtr<IAudioEndpointVolumeCallback> outputEvents_, inputEvents_;
};
