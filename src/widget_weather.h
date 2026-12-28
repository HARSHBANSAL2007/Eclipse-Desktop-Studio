#pragma once
#include <atomic>
#include <memory>
#include <string>
#include <string_view>

struct WidgetWeather {
    std::atomic<bool> ready{false};
    std::wstring temperature, description;
    static bool ValidLocation(std::wstring_view location);
    static std::shared_ptr<WidgetWeather> Fetch(std::wstring_view location);
};
