#pragma once
#include "taskbar_effect_protocol.h"
#include <array>
#include <optional>
#include <memory>
#include <string_view>
#include <vector>

constexpr UINT TaskbarEffectChanged = WM_APP + 49;
constexpr UINT_PTR TaskbarGeometryTimer = 18;
struct TaskbarEffectOptions {
    bool requested = false;
    taskbar::Paint normal;
    std::array<std::optional<taskbar::Paint>,static_cast<size_t>(taskbar::State::Count)> states;
    std::vector<std::pair<LONG64,LONG64>> profiles;
    unsigned iconSize=0, iconSpacing=0;
    NativeTaskbarLayout layout;
    std::vector<std::pair<LONG64,LONG64>> layouts;
    taskbar::Paint companion;
    bool hideCompanion=false;
    LONG panelModules=0;
};

bool ParseTaskbarEffectArgument(std::wstring_view argument, TaskbarEffectOptions& options);

class TaskbarEffect {
public:
    TaskbarEffect();
    ~TaskbarEffect();
    void Configure(HWND owner, const TaskbarEffectOptions& options, taskbar::Surface surface = taskbar::Surface::Taskbar);
    void SetOptions(const TaskbarEffectOptions& options);
    void SetEnabled(bool enabled);
    bool Requested() const;
    long IconSupport() const;
    long LayoutSupport() const;
    long CompanionSupport() const;
    long FlyoutSupport() const;
    taskbar::PanelAction TakePanelAction();
    void Update();
    void Reflow();
    void ExplorerChanged();
    std::wstring_view Status() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
