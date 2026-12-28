#pragma once

#include <windows.h>
#include <pdh.h>
#include <array>
#include <atomic>
#include <memory>
#include <string>
#include <vector>

struct ControlNetwork {
    std::wstring connection, networks, ethernet, bluetooth;
    static ControlNetwork Read();
};

struct ControlNetworkJob {
    std::atomic<bool> ready{false};
    ControlNetwork result;
    static std::shared_ptr<ControlNetworkJob> Start();
};

struct ControlBrightness {
    std::atomic<int> result{-2};
    static std::shared_ptr<ControlBrightness> Start(HMONITOR monitor,int requested=-1);
};

bool ControlDisplayMode(HWND owner,const wchar_t* device,const DEVMODEW& before,DEVMODEW requested);

struct ControlStats {
    struct Gpu {
        std::wstring name,engine;
        double use=-1,dedicated=-1,shared=-1;
    };
    double cpu=-1,frequency=-1,ram=-1,ramAvailable=-1,diskRead=-1,diskWrite=-1,download=-1,upload=-1;
    std::vector<std::pair<std::wstring,double>> cores;
    std::vector<Gpu> gpus;
    ULONGLONG uptime=0;
};

class ControlMonitor {
public:
    ~ControlMonitor() { Stop(); }
    void Start();
    void Stop();
    void Sample();
    const ControlStats& Read() const {return stats_;}
    const std::array<float,60>& History() const {return history_;}
    unsigned HistoryIndex() const {return historyIndex_;}

private:
    static constexpr size_t Count=9;
    PDH_HQUERY query_=nullptr;
    std::array<PDH_HCOUNTER,Count> counters_{};
    std::vector<std::pair<std::wstring,std::wstring>> adapters_;
    ControlStats stats_;
    ULONGLONG idle_=0,total_=0;
    std::array<float,60> history_{};
    unsigned historyIndex_=0;
};
