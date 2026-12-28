#include "quick_controls.h"

#include <wbemidl.h>
#include <wrl/client.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Devices.Radios.h>
#include <algorithm>
#include <array>
#include <bit>
#include <condition_variable>
#include <deque>
#include <mutex>

using Microsoft::WRL::ComPtr;
using namespace winrt::Windows::Devices::Radios;

namespace {
enum class Work { Refresh, Brightness, Power, Wifi, Bluetooth };
struct Request { Work kind; int value = 0; };
constexpr GUID Modes[] = {{0x961cc777,0x2547,0x4f9d,{0x81,0x74,0x7d,0x86,0x18,0x1b,0x8a,0x7a}},
                          {}, {0xded574b5,0x45a0,0x4f42,{0x87,0x37,0x46,0x34,0x5c,0x09,0xc2,0x38}}};

struct Bstr {
    BSTR value;
    explicit Bstr(const wchar_t* text) : value(SysAllocString(text)) {}
    ~Bstr() { SysFreeString(value); }
    operator BSTR() const { return value; }
    Bstr(const Bstr&) = delete;
};

struct Variant {
    VARIANT value{};
    ~Variant() { VariantClear(&value); }
};

ComPtr<IWbemServices> Wmi() {
    ComPtr<IWbemLocator> locator;
    ComPtr<IWbemServices> services;
    if (FAILED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(locator.GetAddressOf()))) ||
        FAILED(locator->ConnectServer(Bstr(L"ROOT\\WMI"), nullptr, nullptr, nullptr, WBEM_FLAG_CONNECT_USE_MAX_WAIT,
                                       nullptr, nullptr, services.GetAddressOf()))) return {};
    if (FAILED(CoSetProxyBlanket(services.Get(), RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL,
                                 RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE))) return {};
    return services;
}

ComPtr<IWbemClassObject> ActiveDisplay(IWbemServices* services, const wchar_t* query) {
    ComPtr<IEnumWbemClassObject> rows;
    ComPtr<IWbemClassObject> display;
    ULONG count = 0;
    if (services && SUCCEEDED(services->ExecQuery(Bstr(L"WQL"), Bstr(query), WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
                                                 nullptr, rows.GetAddressOf())) &&
        SUCCEEDED(rows->Next(1200, 1, display.GetAddressOf(), &count)) && count) return display;
    return {};
}

int ReadBrightness(IWbemServices* services) {
    const auto display = ActiveDisplay(services, L"SELECT CurrentBrightness FROM WmiMonitorBrightness WHERE Active=TRUE");
    Variant value;
    if (!display || FAILED(display->Get(L"CurrentBrightness", 0, &value.value, nullptr, nullptr))) return -1;
    return value.value.vt == VT_UI1 ? static_cast<int>(value.value.bVal) :
           value.value.vt == VT_I4 ? static_cast<int>(std::clamp(value.value.lVal, 0L, 100L)) : -1;
}

bool SetDisplayBrightness(IWbemServices* services, int value) {
    const auto display = ActiveDisplay(services, L"SELECT * FROM WmiMonitorBrightnessMethods WHERE Active=TRUE");
    Variant path;
    ComPtr<IWbemClassObject> type, method, parameters, output;
    ComPtr<IWbemCallResult> call;
    Bstr name(L"WmiSetBrightness");
    if (!display || FAILED(display->Get(L"__PATH", 0, &path.value, nullptr, nullptr)) || path.value.vt != VT_BSTR ||
        FAILED(services->GetObject(Bstr(L"WmiMonitorBrightnessMethods"), 0, nullptr, type.GetAddressOf(), nullptr)) ||
        FAILED(type->GetMethod(name.value, 0, method.GetAddressOf(), nullptr)) ||
        FAILED(method->SpawnInstance(0, parameters.GetAddressOf()))) return false;
    VARIANT timeout{}, brightness{};
    timeout.vt = VT_I4;
    timeout.lVal = 0;
    brightness.vt = VT_UI1;
    brightness.bVal = static_cast<BYTE>(std::clamp(value, 0, 100));
    if (FAILED(parameters->Put(L"Timeout", 0, &timeout, 0)) || FAILED(parameters->Put(L"Brightness", 0, &brightness, 0)) ||
        FAILED(services->ExecMethod(path.value.bstrVal, name, WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, parameters.Get(),
                                    nullptr, call.GetAddressOf())) ||
        call->GetResultObject(1600, output.GetAddressOf()) != WBEM_S_NO_ERROR || !output) return false;
    Variant result;
    return SUCCEEDED(output->Get(L"ReturnValue", 0, &result.value, nullptr, nullptr)) &&
           ((result.value.vt == VT_I4 && result.value.lVal == 0) || (result.value.vt == VT_UI4 && result.value.ulVal == 0));
}

template<class Operation>
auto WaitFor(const Operation& operation) {
    if (operation.wait_for(std::chrono::milliseconds(1800)) == winrt::Windows::Foundation::AsyncStatus::Started) {
        operation.Cancel();
        throw winrt::hresult_canceled();
    }
    return operation.GetResults();
}

int RadioValue(const Radio& radio) {
    if (!radio) return -1;
    const auto state = radio.State();
    return state == RadioState::On ? 1 : state == RadioState::Off ? 0 : -1;
}

struct RadioWatch {
    Radio radio{nullptr};
    winrt::event_token token{};
    ~RadioWatch() { if (radio && token.value) radio.StateChanged(token); }
};

struct PowerModes {
    using Function = DWORD (WINAPI*)(GUID*);
    HMODULE library = LoadLibraryExW(L"powrprof.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    Function read = Resolve("PowerGetEffectiveOverlayScheme");
    Function write = Resolve("PowerSetActiveOverlayScheme");
    ~PowerModes() { if (library) FreeLibrary(library); }
    Function Resolve(const char* name) const {
        if (!library) return nullptr;
        const FARPROC address = GetProcAddress(library, name);
        static_assert(sizeof(Function) == sizeof(address));
        return std::bit_cast<Function>(address);
    }
    int Read() const {
        GUID guid{};
        if (!read || !write || read(&guid) != ERROR_SUCCESS) return -1;
        for (int index = 0; index < static_cast<int>(std::size(Modes)); ++index) if (IsEqualGUID(guid, Modes[index])) return index;
        return -1;
    }
    bool Set(int value) const {
        if (!write || value < 0 || value >= static_cast<int>(std::size(Modes))) return false;
        GUID selected = Modes[value];
        return write(&selected) == ERROR_SUCCESS;
    }
};
}

struct QuickControls::State {
    explicit State(HWND owner) : window(owner) {}
    void Enqueue(Work kind, int value = 0) {
        std::lock_guard lock(mutex);
        if (!window) return;
        if (kind == Work::Brightness || kind == Work::Refresh) std::erase_if(queue, [kind](const auto& item) {return item.kind == kind;});
        if (queue.size() < 12) queue.push_back({kind, value});
        wake.notify_one();
    }
    void Notify() const { if (window) PostMessageW(window, IslandQuickChanged, 0, 0); }
    HWND window;
    std::mutex mutex;
    std::condition_variable wake;
    std::deque<Request> queue;
    QuickState snapshot;
    bool permissionPending = false;
};

QuickControls::~QuickControls() { Stop(); }

void QuickControls::Refresh(HWND window) {
    if (!state_) {
        state_ = std::make_shared<State>(window);
        worker_ = std::jthread([state = state_] { Run(state); });
    }
    state_->Enqueue(Work::Refresh);
}

void QuickControls::Stop() {
    if (!state_) return;
    { std::lock_guard lock(state_->mutex); state_->window = nullptr; }
    state_->wake.notify_one();
    if (worker_.joinable()) worker_.join();
    state_.reset();
}

void QuickControls::SetBrightness(int value) { if (state_) state_->Enqueue(Work::Brightness, value); }
void QuickControls::SetPower(int value) { if (state_) state_->Enqueue(Work::Power, value); }

QuickState QuickControls::Read() const {
    if (!state_) return {};
    std::lock_guard lock(state_->mutex);
    return state_->snapshot;
}

void QuickControls::ToggleRadio(bool wifi) {
    if (!state_) return;
    {
        std::lock_guard lock(state_->mutex);
        if (state_->permissionPending) return;
        state_->permissionPending = true;
    }
    const std::weak_ptr<State> weak = state_;
    const auto finish = [weak, wifi](bool allowed) {
        const auto state = weak.lock();
        if (!state) return;
        {
            std::lock_guard lock(state->mutex);
            state->permissionPending = false;
            if (!allowed && state->window) {
                state->snapshot.notice = L"Windows denied radio control";
                state->Notify();
            }
        }
        if (allowed) state->Enqueue(wifi ? Work::Wifi : Work::Bluetooth);
    };
    try {
        Radio::RequestAccessAsync().Completed([finish](auto const& request, auto) {
            try { finish(request.GetResults() == RadioAccessStatus::Allowed); }
            catch (const winrt::hresult_error&) { finish(false); }
        });
    } catch (const winrt::hresult_error&) { finish(false); }
}

void QuickControls::Run(const std::shared_ptr<State>& state) {
    try {
        winrt::init_apartment();
    } catch (const winrt::hresult_error&) { return; }
    {
        const auto services = Wmi();
        const PowerModes modes;
        RadioWatch wifi, bluetooth;
        QuickState result;
        while (true) {
            Request command{};
            {
                std::unique_lock lock(state->mutex);
                state->wake.wait(lock, [&] { return !state->window || !state->queue.empty(); });
                if (!state->window) break;
                command = state->queue.front();
                state->queue.pop_front();
            }
            result.notice.clear();
            try {
                if (command.kind == Work::Refresh) {
                    result.brightness = ReadBrightness(services.Get());
                    result.power = modes.Read();
                    if (!wifi.radio || !bluetooth.radio) {
                        const auto radios = WaitFor(Radio::GetRadiosAsync());
                        for (const auto& radio : radios) {
                            auto* target = radio.Kind() == RadioKind::WiFi ? &wifi : radio.Kind() == RadioKind::Bluetooth ? &bluetooth : nullptr;
                            if (!target || target->radio) continue;
                            target->radio = radio;
                            const std::weak_ptr<State> weak = state;
                            target->token = radio.StateChanged([weak](auto const&, auto const&) {
                                if (const auto service = weak.lock()) service->Enqueue(Work::Refresh);
                            });
                        }
                    }
                } else if (command.kind == Work::Brightness) {
                    if (!SetDisplayBrightness(services.Get(), command.value)) result.notice = L"Windows could not change brightness";
                    result.brightness = ReadBrightness(services.Get());
                } else if (command.kind == Work::Power) {
                    if (!modes.Set(command.value)) result.notice = L"Windows could not change the power mode";
                    result.power = modes.Read();
                } else {
                    const auto& radio = command.kind == Work::Wifi ? wifi.radio : bluetooth.radio;
                    if (!radio || RadioValue(radio) < 0 || WaitFor(radio.SetStateAsync(RadioValue(radio) > 0 ? RadioState::Off : RadioState::On)) !=
                        RadioAccessStatus::Allowed) result.notice = L"Windows could not change this radio";
                }
                result.wifi = RadioValue(wifi.radio);
                result.bluetooth = RadioValue(bluetooth.radio);
            } catch (const winrt::hresult_error&) { result.notice = L"Windows could not read the radio state"; }
            {
                std::lock_guard lock(state->mutex);
                state->snapshot = result;
                state->Notify();
            }
        }
    }
    winrt::uninit_apartment();
}
