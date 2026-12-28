#pragma once
#include "graphics.h"
#include "media.h"
#include "settings.h"
#include <functional>
#include <memory>

constexpr UINT ShellRefresh = WM_APP + 48;
constexpr UINT ShellHotKey = 180;

struct ExplorerTaskbarStatus {
    std::wstring build;
    unsigned displays = 0;
    int autoHide = -1;
};
ExplorerTaskbarStatus ReadExplorerTaskbar();

class ShellModule {
public:
    ShellModule();
    ~ShellModule();
    bool Initialize(HINSTANCE instance, HWND owner, Graphics& graphics, MediaService& media, ShellSettings& settings,
                    std::function<bool()> save);
    void Apply(bool enabled, bool gaming, bool motion, Color accent, bool contrast, std::wstring image = {});
    void MonitorsChanged();
    void Refresh();
    void Toggle();
    void MediaChanged();
    void Stop();
    bool ShortcutAvailable() const;
    bool NativeTaskbarAvailable() const;
    bool IsOpen() const;
private:
    struct State;
    std::unique_ptr<State> state_;
};
