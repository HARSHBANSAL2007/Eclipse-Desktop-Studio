#pragma once
#include <algorithm>
#include <cstdint>

struct NativeTaskbarLayout {
    int mode=0, width=640, alignment=1, height=0, appWidth=0, traySize=0, traySpacing=0;
    int padding=0, gap=0, customInsets=0;
    bool operator==(const NativeTaskbarLayout&) const = default;
};

inline std::int64_t EncodeNativeTaskbarLayout(const NativeTaskbarLayout& o) {
    return o.mode | (static_cast<std::int64_t>(o.width)<<2) | (static_cast<std::int64_t>(o.alignment)<<15) |
        (static_cast<std::int64_t>(o.height)<<17) | (static_cast<std::int64_t>(o.appWidth)<<24) |
        (static_cast<std::int64_t>(o.traySize)<<31) | (static_cast<std::int64_t>(o.traySpacing)<<37) |
        (static_cast<std::int64_t>(o.padding)<<42) | (static_cast<std::int64_t>(o.gap)<<50) |
        (static_cast<std::int64_t>(o.customInsets)<<55);
}

inline NativeTaskbarLayout DecodeNativeTaskbarLayout(std::int64_t field) {
    const auto value=static_cast<std::uint64_t>(field);
    const auto bits=[value](int shift,unsigned mask,int low,int high){
        return std::clamp(static_cast<int>((value>>shift)&mask),low,high);
    };
    return {bits(0,3,0,2),bits(2,8191,160,4096),bits(15,3,0,2),bits(17,127,0,80),
        bits(24,127,0,92),bits(31,63,0,32),bits(37,31,0,16),bits(42,255,0,128),bits(50,31,0,16),bits(55,1,0,1)};
}
