#pragma once
#include "settings.h"
#include <d3d11.h>
#include <memory>

class AtmosphereArt {
public:
    AtmosphereArt();
    ~AtmosphereArt();
    bool Open(ID3D11Device* device, const AtmosphereVideo& options);
    bool Draw(ID3D11Texture2D* target, const AtmosphereVideo& options, double time, float mouseX, float mouseY, bool paused);
    bool Animated() const;
private:
    struct State;
    std::unique_ptr<State> state_;
};

class AtmosphereAudioMeter {
public:
    AtmosphereAudioMeter();
    ~AtmosphereAudioMeter();
    bool Read(std::array<float,16>& levels,std::array<float,64>& wave);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
