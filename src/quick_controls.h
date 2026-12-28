#pragma once

#include <windows.h>
#include <memory>
#include <string>
#include <thread>

constexpr UINT IslandQuickChanged = WM_APP + 25;

struct QuickState {
    int brightness = -1;
    int wifi = -1;
    int bluetooth = -1;
    int power = -1;
    std::wstring notice;
};

class QuickControls {
public:
    ~QuickControls();
    void Refresh(HWND window);
    void Stop();
    void SetBrightness(int value);
    void SetPower(int value);
    void ToggleRadio(bool wifi);
    QuickState Read() const;

private:
    struct State;
    static void Run(const std::shared_ptr<State>& state);
    std::shared_ptr<State> state_;
    std::jthread worker_;
};
