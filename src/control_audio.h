#pragma once

#include <windows.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>
#include <string>
#include <vector>

class ControlAudio {
public:
    struct Level { int volume=-1; bool muted=false; float peak=-1; };
    struct Device { std::wstring id,name; bool systemDefault=false; };
    struct App {
        std::wstring id,name,path;
        Level level;
        Microsoft::WRL::ComPtr<ISimpleAudioVolume> control;
    };

    void Refresh(bool apps,bool meters);
    void RefreshMeters();
    void Choose(bool microphone,const std::wstring& id);
    bool Set(bool microphone,int volume,bool mute);
    bool SetApp(const std::wstring& id,int volume,bool mute);
    const std::vector<App>& Apps() const { return apps_; }
    const std::vector<Device>& Devices(bool microphone) const { return microphone?input_.devices:output_.devices; }
    const std::wstring& Selected(bool microphone) const { return microphone?input_.bound:output_.bound; }
    Level EndpointLevel(bool microphone) const { return microphone?input_.level:output_.level; }

private:
    struct Endpoint {
        std::vector<Device> devices;
        std::wstring requested,bound;
        Microsoft::WRL::ComPtr<IMMDevice> device;
        Microsoft::WRL::ComPtr<IAudioEndpointVolume> volume;
        Microsoft::WRL::ComPtr<IAudioMeterInformation> meter;
        Level level;
    };
    void RefreshEndpoint(Endpoint& endpoint,EDataFlow flow,bool meters);
    void RefreshApps();
    Microsoft::WRL::ComPtr<IMMDeviceEnumerator> enumerator_;
    Endpoint output_,input_;
    std::vector<App> apps_;
};
