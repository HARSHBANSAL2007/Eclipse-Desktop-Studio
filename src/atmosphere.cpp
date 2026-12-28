#include "atmosphere.h"
#include "atmosphere_art.h"
#include "island.h"
#include "settings.h"

#include <d3d11_4.h>
#include <dcomp.h>
#include <dwmapi.h>
#include <dxgi1_6.h>
#include <mfapi.h>
#include <mfmediaengine.h>
#include <mfreadwrite.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <new>

namespace {
using Microsoft::WRL::ComPtr;
constexpr wchar_t WallpaperClass[] = L"Eclipse.AtmosphereWallpaper";
constexpr wchar_t PreviewClass[] = L"Eclipse.AtmospherePreview";
constexpr UINT EngineEvent = WM_APP + 1;
constexpr UINT_PTR VideoTimer = 1;
constexpr UINT_PTR LoadingTimer = 2;
thread_local Atmosphere* watchedAtmosphere = nullptr;

bool WallpaperApplication(HWND window) {
    if (!IsWindowVisible(window) || IsIconic(window) || window == GetShellWindow()) return false;
    DWORD process = 0, cloaked = 0;
    GetWindowThreadProcessId(window, &process);
    if (process == GetCurrentProcessId() ||
        (GetWindowLongPtrW(window, GWL_EXSTYLE) & (WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW))) return false;
    DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
    if (cloaked) return false;
    wchar_t name[64]{};
    GetClassNameW(window, name, ARRAYSIZE(name));
    for (const auto* ignored : {L"Progman", L"WorkerW", L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd", L"MultitaskingViewFrame"}) {
        if (wcscmp(name, ignored) == 0) return false;
    }
    return true;
}

bool AmdIntegratedDevice(ID3D11Device** selected) {
    ComPtr<IDXGIFactory6> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(factory.GetAddressOf())))) return false;
    for (UINT index = 0; ; ++index) {
        ComPtr<IDXGIAdapter1> adapter;
        if (FAILED(factory->EnumAdapterByGpuPreference(index, DXGI_GPU_PREFERENCE_MINIMUM_POWER,
                   IID_PPV_ARGS(adapter.GetAddressOf())))) return false;
        DXGI_ADAPTER_DESC1 desc{};
        constexpr UINT AmdVendor = 0x1002;
        if (FAILED(adapter->GetDesc1(&desc)) || desc.VendorId != AmdVendor || (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) continue;
        ComPtr<ID3D11Device> device;
        constexpr UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT;
        if (FAILED(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, flags, nullptr, 0,
                                     D3D11_SDK_VERSION, device.GetAddressOf(), nullptr, nullptr))) continue;
        D3D11_FEATURE_DATA_D3D11_OPTIONS2 features{};
        ComPtr<ID3D11VideoDevice> video;
        if (SUCCEEDED(device->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS2, &features, sizeof(features))) &&
            features.UnifiedMemoryArchitecture && SUCCEEDED(device.As(&video)) && video->GetVideoDecoderProfileCount()) {
            *selected = device.Detach();
            return true;
        }
    }
}

struct DesktopLayer { HWND parent = nullptr, icons = nullptr; };

DesktopLayer FindDesktopLayer() {
    const HWND programManager = FindWindowW(L"Progman", nullptr);
    if (!programManager) return {};
    const auto find = [programManager] {
        const HWND icons = FindWindowExW(programManager, nullptr, L"SHELLDLL_DefView", nullptr);
        const HWND wallpaper = FindWindowExW(programManager, nullptr, L"WorkerW", nullptr);
        if (icons && wallpaper && IsWindowVisible(icons)) return DesktopLayer{programManager, icons};
        DesktopLayer legacy;
        EnumWindows([](HWND candidate, LPARAM data) -> BOOL {
            if (!IsWindowVisible(candidate) || !FindWindowExW(candidate, nullptr, L"SHELLDLL_DefView", nullptr)) return TRUE;
            const HWND worker = FindWindowExW(nullptr, candidate, L"WorkerW", nullptr);
            if (!worker || !IsWindowVisible(worker)) return TRUE;
            *reinterpret_cast<DesktopLayer*>(data) = {worker, nullptr};
            return FALSE;
        }, reinterpret_cast<LPARAM>(&legacy));
        return legacy;
    };
    auto layer = find();
    if (!layer.parent) {
        // Explorer has no public live wallpaper host API. This request only creates a runtime desktop layer.
        constexpr UINT CreateWallpaperLayer = 0x052c;
        DWORD_PTR result = 0;
        SendMessageTimeoutW(programManager, CreateWallpaperLayer, 0xD, 1, SMTO_ABORTIFHUNG | SMTO_BLOCK, 600, &result);
        layer = find();
    }
    return layer;
}

bool ValidVideoPath(const std::wstring& file) {
    const std::filesystem::path path(file);
    if (file.size() > 2048 || file.find_first_of(L"\r\n\t") != std::wstring::npos || !path.is_absolute()) return false;
    const auto ext = path.extension();
    if (std::none_of(std::begin(AtmosphereExtensions), std::end(AtmosphereExtensions), [&](auto item) { return !_wcsicmp(ext.c_str(), item); })) return false;
    const auto drive = GetDriveTypeW(path.root_path().c_str());
    if (drive != DRIVE_FIXED && drive != DRIVE_REMOVABLE && drive != DRIVE_CDROM && drive != DRIVE_RAMDISK) return false;
    const auto flags = GetFileAttributesW(file.c_str());
    return flags != INVALID_FILE_ATTRIBUTES && !(flags & FILE_ATTRIBUTE_DIRECTORY);
}

class VideoEvents final : public IMFMediaEngineNotify {
public:
    explicit VideoEvents(HWND receiver) : receiver_(receiver) {}
    void Disconnect() { receiver_.store(nullptr); }
    STDMETHODIMP QueryInterface(REFIID type, void** result) override {
        if (!result) return E_POINTER;
        *result = nullptr;
        if (type != __uuidof(IUnknown) && type != __uuidof(IMFMediaEngineNotify)) return E_NOINTERFACE;
        *result = static_cast<IMFMediaEngineNotify*>(this);
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++references_; }
    STDMETHODIMP_(ULONG) Release() override {
        const ULONG count = --references_;
        if (!count) delete this;
        return count;
    }
    STDMETHODIMP EventNotify(DWORD event, DWORD_PTR first, DWORD) override {
        if (event == MF_MEDIA_ENGINE_EVENT_NOTIFYSTABLESTATE) SetEvent(reinterpret_cast<HANDLE>(first));
        else if (event == MF_MEDIA_ENGINE_EVENT_CANPLAY || event == MF_MEDIA_ENGINE_EVENT_ERROR ||
                 event == MF_MEDIA_ENGINE_EVENT_FIRSTFRAMEREADY || event == MF_MEDIA_ENGINE_EVENT_FORMATCHANGE) {
            if (const HWND receiver = receiver_.load()) PostMessageW(receiver, EngineEvent, event, 0);
        }
        return S_OK;
    }

private:
    std::atomic<ULONG> references_{1};
    std::atomic<HWND> receiver_;
};
}

bool AtmosphereMediaAvailable(const std::wstring& path) { return ValidVideoPath(path); }

HBITMAP AtmosphereVideoThumbnail(const std::wstring& path) {
    if(FAILED(MFStartup(MF_VERSION,MFSTARTUP_LITE))) return nullptr;
    struct MediaScope { ~MediaScope(){MFShutdown();} } media;
    ComPtr<IMFAttributes> attributes;
    ComPtr<IMFSourceReader> reader;
    ComPtr<IMFMediaType> format;
    constexpr DWORD video=static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
    if(FAILED(MFCreateAttributes(attributes.GetAddressOf(),1)) ||
       FAILED(attributes->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING,TRUE)) ||
       FAILED(MFCreateSourceReaderFromURL(path.c_str(),attributes.Get(),reader.GetAddressOf())) ||
       FAILED(reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS),FALSE)) || FAILED(reader->SetStreamSelection(video,TRUE)) ||
       FAILED(MFCreateMediaType(format.GetAddressOf())) || FAILED(format->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Video)) ||
       FAILED(format->SetGUID(MF_MT_SUBTYPE,MFVideoFormat_RGB32)) || FAILED(reader->SetCurrentMediaType(video,nullptr,format.Get()))) return nullptr;
    ComPtr<IMFSample> sample;
    for(int i=0;i<12 && !sample;++i) {
        DWORD flags=0;
        if(FAILED(reader->ReadSample(video,0,nullptr,&flags,nullptr,sample.GetAddressOf())) ||
           (flags&(MF_SOURCE_READERF_ERROR|MF_SOURCE_READERF_ENDOFSTREAM))) return nullptr;
    }
    UINT32 width=0,height=0;
    format.Reset();
    ComPtr<IMFMediaBuffer> buffer;
    if(!sample || FAILED(reader->GetCurrentMediaType(video,format.GetAddressOf())) ||
       FAILED(MFGetAttributeSize(format.Get(),MF_MT_FRAME_SIZE,&width,&height)) || !width || !height || width>4096 || height>4096 ||
       FAILED(sample->ConvertToContiguousBuffer(buffer.GetAddressOf()))) return nullptr;
    ComPtr<IMF2DBuffer> rows;
    BYTE* pixels=nullptr;
    LONG stride=0;
    bool locked2D=SUCCEEDED(buffer.As(&rows)) && SUCCEEDED(rows->Lock2D(&pixels,&stride));
    if(!locked2D) {
        DWORD bytes=0;
        if(FAILED(buffer->Lock(&pixels,nullptr,&bytes))) return nullptr;
        UINT32 stored=0;
        stride=SUCCEEDED(format->GetUINT32(MF_MT_DEFAULT_STRIDE,&stored))?static_cast<LONG>(stored):static_cast<LONG>(width*4);
        const auto pitch=static_cast<UINT32>(std::abs(static_cast<long long>(stride)));
        if(pitch<width*4 || static_cast<UINT64>(pitch)*height>bytes) {buffer->Unlock();return nullptr;}
        if(stride<0) pixels+=static_cast<size_t>(pitch)*(height-1);
    }
    BITMAPINFO info{};
    info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth=static_cast<LONG>(width);
    info.bmiHeader.biHeight=-static_cast<LONG>(height);
    info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;
    void* destination=nullptr;
    const auto image=CreateDIBSection(nullptr,&info,DIB_RGB_COLORS,&destination,nullptr,0);
    if(image) for(UINT32 y=0;y<height;++y)
        memcpy(static_cast<BYTE*>(destination)+static_cast<size_t>(width)*4*y,pixels+static_cast<ptrdiff_t>(stride)*y,width*4);
    if(locked2D) rows->Unlock2D();else buffer->Unlock();
    return image;
}

class Atmosphere::Playback {
public:
    explicit Playback(HWND dashboard) : dashboard_(dashboard) {}
    ~Playback() { Close(); }
    static bool Register(HINSTANCE instance);
    bool Open(HINSTANCE instance, const AtmosphereVideo& options, const AtmosphereDisplay* display, const RECT& bounds,
              double resume = 0, bool preferAmd = true);
    void Update(const AtmosphereVideo& options, bool pause);
    void Resize(const RECT& bounds);
    bool Attached() const { return window_ && IsWindow(GetParent(window_)); }
    bool Visible() const { return presented_ && !error_; }
    bool Paused() const { return paused_; }
    const wchar_t* Error() const { return error_; }
    double Position() const { return art_ ? resume_ + (artTick_ ? static_cast<double>(GetTickCount64()-artTick_)/1000 : 0) :
        engine_ && ready_ ? engine_->GetCurrentTime() : resume_; }
    bool UsingPreferredAdapter() const { return usingAmd_; }
    const AtmosphereVideo& Options() const { return options_; }
    RECT Bounds() const { return bounds_; }

private:
    static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT Message(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    bool CreateGraphics(bool preferAmd);
    bool CreateEngine();
    void Paint(bool force);
    void PresentFrame();
    void Arm();
    void Fail(const wchar_t* error);
    void Close();
    void Notify() const { PostMessageW(dashboard_, AtmosphereChanged, 0, 0); }

    HWND dashboard_ = nullptr, window_ = nullptr;
    RECT bounds_{};
    UINT width_ = 0, height_ = 0;
    bool preview_ = false, fill_ = true, fast_ = false, paused_ = false;
    bool started_ = false, ready_ = false, presented_ = false, redraw_ = true;
    bool pendingFrame_ = false;
    bool usingAmd_ = false;
    std::unique_ptr<AtmosphereArt> art_;
    AtmosphereVideo options_;
    ULONGLONG artTick_ = 0;
    double resume_ = 0;
    unsigned transferFailures_ = 0;
    const wchar_t* error_ = nullptr;
    std::wstring file_;
    ComPtr<VideoEvents> notify_;
    ComPtr<ID3D11Device> device_;
    ComPtr<IDCompositionDevice> composition_;
    ComPtr<IDCompositionTarget> target_;
    ComPtr<IDCompositionVisual> visual_;
    ComPtr<IDXGISwapChain1> swap_;
    ComPtr<IMFDXGIDeviceManager> manager_;
    ComPtr<IMFMediaEngine> engine_;
};

bool Atmosphere::Playback::Register(HINSTANCE instance) {
    WNDCLASSEXW type{sizeof(type)};
    type.hInstance = instance;
    type.lpfnWndProc = Procedure;
    type.lpszClassName = WallpaperClass;
    if (!RegisterClassExW(&type)) return false;
    type.lpszClassName = PreviewClass;
    return RegisterClassExW(&type) != 0;
}

bool Atmosphere::Playback::Open(HINSTANCE instance, const AtmosphereVideo& options, const AtmosphereDisplay* display, const RECT& bounds,
                                  double resume, bool preferAmd) {
    preview_ = display == nullptr;
    file_ = options.file;
    options_ = options;
    fill_ = options.fill;
    fast_ = options.highFrameRate;
    paused_ = !preview_ && options.paused;
    resume_ = std::isfinite(resume) && resume > 0 ? resume : 0;
    if (!options.preset && !ValidVideoPath(file_)) { Fail(L"Choose an accessible local wallpaper file."); return false; }
    auto layer = preview_ ? DesktopLayer{dashboard_, nullptr} : FindDesktopLayer();
    if (!layer.parent) { Fail(L"Explorer’s wallpaper layer is unavailable on this desktop."); return false; }
    bounds_ = bounds;
    if (display) {
        bounds_ = display->bounds;
        MapWindowPoints(HWND_DESKTOP, layer.parent, reinterpret_cast<POINT*>(&bounds_), 2);
    }
    width_ = static_cast<UINT>(std::max(1L, bounds_.right - bounds_.left));
    height_ = static_cast<UINT>(std::max(1L, bounds_.bottom - bounds_.top));
    const DWORD ex = WS_EX_NOREDIRECTIONBITMAP | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT;
    window_ = CreateWindowExW(ex, preview_ ? PreviewClass : WallpaperClass, display ? display->label.c_str() : L"", WS_CHILD | WS_CLIPSIBLINGS,
        bounds_.left, bounds_.top, static_cast<int>(width_), static_cast<int>(height_), layer.parent, nullptr, instance, this);
    if (!window_ || !SetWindowPos(window_, layer.icons ? layer.icons : HWND_BOTTOM, 0, 0, 0, 0,
                                   SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE)) {
        Fail(L"Eclipse could not attach its video surface below the desktop icons."); return false;
    }
    if (!CreateGraphics(preferAmd)) { Fail(L"Windows could not initialize the wallpaper surface."); return false; }
    if (options.preset || _wcsicmp(std::filesystem::path(file_).extension().c_str(), L".mp4")) {
        art_ = std::make_unique<AtmosphereArt>();
        if (!art_->Open(device_.Get(), options)) { Fail(L"Could not load the image or GPU preset."); return false; }
        ready_ = true;
        if (!paused_) artTick_ = GetTickCount64();
        Paint(true);
        if (window_) Arm();
        return window_ != nullptr;
    }
    if (!CreateEngine()) { Fail(L"Windows could not initialize MP4 playback."); return false; }
    SetTimer(window_, LoadingTimer, 12000, nullptr);
    return true;
}

bool Atmosphere::Playback::CreateGraphics(bool preferAmd) {
    constexpr UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT;
    usingAmd_ = preferAmd && AmdIntegratedDevice(device_.GetAddressOf());
    auto result = usingAmd_ ? S_OK : D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, nullptr, 0,
                                   D3D11_SDK_VERSION, device_.GetAddressOf(), nullptr, nullptr);
    if (FAILED(result)) result = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                nullptr, 0, D3D11_SDK_VERSION, device_.ReleaseAndGetAddressOf(), nullptr, nullptr);
    if (FAILED(result)) return false;
    ComPtr<ID3D11Multithread> multithread;
    if (SUCCEEDED(device_.As(&multithread))) multithread->SetMultithreadProtected(TRUE);
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory2> factory;
    if (FAILED(device_.As(&dxgi)) || FAILED(dxgi->GetAdapter(adapter.GetAddressOf())) ||
        FAILED(adapter->GetParent(IID_PPV_ARGS(factory.GetAddressOf())))) return false;
    DXGI_SWAP_CHAIN_DESC1 description{};
    description.Width = width_;
    description.Height = height_;
    description.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    description.SampleDesc.Count = 1;
    description.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    description.BufferCount = 2;
    description.Scaling = DXGI_SCALING_STRETCH;
    description.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    description.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    return SUCCEEDED(factory->CreateSwapChainForComposition(device_.Get(), &description, nullptr, swap_.GetAddressOf())) &&
        SUCCEEDED(DCompositionCreateDevice(dxgi.Get(), IID_PPV_ARGS(composition_.GetAddressOf()))) &&
        SUCCEEDED(composition_->CreateTargetForHwnd(window_, TRUE, target_.GetAddressOf())) &&
        SUCCEEDED(composition_->CreateVisual(visual_.GetAddressOf())) && SUCCEEDED(visual_->SetContent(swap_.Get())) &&
        SUCCEEDED(target_->SetRoot(visual_.Get())) && SUCCEEDED(composition_->Commit());
}

bool Atmosphere::Playback::CreateEngine() {
    if (FAILED(MFStartup(MF_VERSION))) return false;
    started_ = true;
    UINT token = 0;
    ComPtr<IMFAttributes> attributes;
    ComPtr<IMFMediaEngineClassFactory> factory;
    notify_.Attach(new (std::nothrow) VideoEvents(window_));
    if (!notify_ || FAILED(MFCreateDXGIDeviceManager(&token, manager_.GetAddressOf())) ||
        FAILED(manager_->ResetDevice(device_.Get(), token)) || FAILED(MFCreateAttributes(attributes.GetAddressOf(), 3)) ||
        FAILED(attributes->SetUnknown(MF_MEDIA_ENGINE_CALLBACK, notify_.Get())) ||
        FAILED(attributes->SetUnknown(MF_MEDIA_ENGINE_DXGI_MANAGER, manager_.Get())) ||
        FAILED(attributes->SetUINT32(MF_MEDIA_ENGINE_VIDEO_OUTPUT_FORMAT, DXGI_FORMAT_B8G8R8A8_UNORM)) ||
        FAILED(CoCreateInstance(CLSID_MFMediaEngineClassFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(factory.GetAddressOf()))) ||
        FAILED(factory->CreateInstance(0, attributes.Get(), engine_.GetAddressOf()))) return false;
    if (FAILED(engine_->SetMuted(TRUE)) || FAILED(engine_->SetVolume(0)) || FAILED(engine_->SetLoop(TRUE))) return false;
    ComPtr<IMFMediaEngineEx> extended;
    ComPtr<IMFByteStream> stream;
    if (FAILED(engine_.As(&extended)) || FAILED(MFCreateFile(MF_ACCESSMODE_READ, MF_OPENMODE_FAIL_IF_NOT_EXIST,
       MF_FILEFLAGS_NONE, file_.c_str(), stream.GetAddressOf()))) return false;
    BSTR url = SysAllocString(L"Atmosphere.mp4");
    if (!url) return false;
    const auto result = extended->SetSourceFromByteStream(stream.Get(), url);
    SysFreeString(url);
    return SUCCEEDED(result);
}

void Atmosphere::Playback::Resize(const RECT& bounds) {
    if (!window_ || EqualRect(&bounds_, &bounds)) return;
    bounds_ = bounds;
    SetWindowPos(window_, nullptr, bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top,
                 SWP_NOACTIVATE | SWP_NOZORDER);
    redraw_ = true;
    if (ready_) Paint(true);
}

void Atmosphere::Playback::Update(const AtmosphereVideo& options, bool pause) {
    if ((!engine_ && !art_) || error_) return;
    const bool scaleChanged = fill_ != options.fill || options_.scale != options.scale || options_.crop != options.crop;
    const bool timerChanged = fast_ != options.highFrameRate || options_.fps != options.fps || paused_ != pause;
    const bool artChanged = art_ && (options_.hue != options.hue || options_.density != options.density || options_.intensity != options.intensity || options_.glow != options.glow);
    if (art_ && paused_ != pause) { resume_ = Position(); artTick_ = pause ? 0 : GetTickCount64(); }
    options_ = options;
    if (scaleChanged) redraw_ = true;
    paused_ = pause;
    fast_ = options.highFrameRate;
    fill_ = options.fill;
    if (ready_ && presented_ && timerChanged) {
        const auto result = engine_ ? (paused_ ? engine_->Pause() : engine_->Play()) : S_OK;
        if (FAILED(result)) { Fail(L"Windows could not change the wallpaper playback state."); return; }
        Arm();
    }
    if (ready_ && (scaleChanged || artChanged || (art_ && timerChanged))) Paint(true);
}

void Atmosphere::Playback::Arm() {
    KillTimer(window_, VideoTimer);
    if (art_ && !art_->Animated()) return;
    constexpr UINT intervals[]{0,67,34,17};
    if ((!paused_ || !presented_) && !SetTimer(window_, VideoTimer, options_.fps ? intervals[options_.fps] : fast_ ? 16 : 33, nullptr)) {
        Fail(L"Eclipse could not schedule video frames.");
    }
}

void Atmosphere::Playback::Paint(bool force) {
    if (!ready_ || (!engine_ && !art_) || !swap_) return;
    LONGLONG stamp = 0;
    if (engine_ && !force && !redraw_ && engine_->OnVideoStreamTick(&stamp) != S_OK) {
        if (pendingFrame_) PresentFrame();
        return;
    }
    DWORD naturalWidth = 0, naturalHeight = 0, aspectX = 0, aspectY = 0;
    if (engine_ && (FAILED(engine_->GetNativeVideoSize(&naturalWidth, &naturalHeight)) || !naturalWidth || !naturalHeight)) return;
    const auto w = static_cast<UINT>(std::max(1L, bounds_.right - bounds_.left));
    const auto h = static_cast<UINT>(std::max(1L, bounds_.bottom - bounds_.top));
    const bool updateTransform = redraw_ || w != width_ || h != height_;
    if (w != width_ || h != height_) {
        if (FAILED(swap_->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, 0))) {
            Fail(L"Windows could not resize the video surface."); return;
        }
        width_ = w;
        height_ = h;
    }
    if (art_) {
        ComPtr<ID3D11Texture2D> texture;
        POINT cursor{};GetCursorPos(&cursor);ScreenToClient(window_,&cursor);
        const float mx=std::clamp(static_cast<float>(cursor.x)/static_cast<float>(w)-.5f,-.5f,.5f);
        const float my=std::clamp(static_cast<float>(cursor.y)/static_cast<float>(h)-.5f,-.5f,.5f);
        if (FAILED(swap_->GetBuffer(0,IID_PPV_ARGS(texture.GetAddressOf()))) || !art_->Draw(texture.Get(),options_,Position(),mx,my,paused_)) {
            Fail(L"Windows could not draw the wallpaper preset."); return;
        }
    } else {
    const float video = SUCCEEDED(engine_->GetVideoAspectRatio(&aspectX, &aspectY)) && aspectX && aspectY ?
        static_cast<float>(aspectX) / static_cast<float>(aspectY) : static_cast<float>(naturalWidth) / static_cast<float>(naturalHeight);
    const float screen = static_cast<float>(w) / static_cast<float>(h);
    MFVideoNormalizedRect source{0, 0, 1, 1};
    RECT destination{0, 0, static_cast<LONG>(w), static_cast<LONG>(h)};
    const auto scale = options_.scale ? options_.scale : fill_ ? 2 : 1;
    if (updateTransform) {
        // Media Foundation preserves the video's aspect ratio in the transfer.
        // Stretch the composed result about the surface centre to remove its bars.
        const float x = scale == 3 ? std::max(1.f, screen / video) : 1.f;
        const float y = scale == 3 ? std::max(1.f, video / screen) : 1.f;
        const D2D_MATRIX_3X2_F transform{x, 0, 0, y, (1 - x) * static_cast<float>(w) / 2,
                                        (1 - y) * static_cast<float>(h) / 2};
        if (FAILED(visual_->SetTransform(transform)) || FAILED(composition_->Commit())) {
            Fail(L"Windows could not set the video scaling.");
            return;
        }
    }
    if (scale == 2 || scale == 5) {
        if (video > screen) { source.left = (1 - screen / video) / 2; source.right = 1 - source.left; }
        else { source.top = (1 - video / screen) / 2; source.bottom = 1 - source.top; }
    }
    if (scale == 5) {
        const float z=1+static_cast<float>(options_.crop)*.02f;
        source.left=.5f+(source.left-.5f)/z; source.right=.5f+(source.right-.5f)/z;
        source.top=.5f+(source.top-.5f)/z; source.bottom=.5f+(source.bottom-.5f)/z;
    }
    if (scale == 4) {
        const auto cw=static_cast<LONG>(std::min<DWORD>(w,naturalWidth)),ch=static_cast<LONG>(std::min<DWORD>(h,naturalHeight));
        destination.left=(static_cast<LONG>(w)-cw)/2;destination.top=(static_cast<LONG>(h)-ch)/2;
        destination.right=destination.left+cw; destination.bottom=destination.top+ch;
    }
    ComPtr<ID3D11Texture2D> texture;
    const MFARGB black{0, 0, 0, 255};
    if (FAILED(swap_->GetBuffer(0, IID_PPV_ARGS(texture.GetAddressOf()))) ||
        FAILED(engine_->TransferVideoFrame(texture.Get(), &source, &destination, &black))) {
        if (++transferFailures_ >= 45) Fail(L"Windows could not decode or render the video frames.");
        return;
    }
    }
    redraw_ = false;
    transferFailures_ = 0;
    PresentFrame();
}

void Atmosphere::Playback::PresentFrame() {
    // All wallpaper windows share the dashboard thread. A busy video surface
    // must not block playback on the other displays.
    const UINT flags = engine_ && presented_ && !paused_ ? DXGI_PRESENT_DO_NOT_WAIT : 0;
    const auto result = swap_->Present(1, flags);
    pendingFrame_ = result == DXGI_ERROR_WAS_STILL_DRAWING;
    if (pendingFrame_) return;
    if (FAILED(result)) { Fail(L"Windows lost the wallpaper display surface."); return; }
    if (!presented_) {
        presented_ = true;
        KillTimer(window_, LoadingTimer);
        ShowWindow(window_, SW_SHOWNOACTIVATE);
        if (paused_) { if (engine_) engine_->Pause(); KillTimer(window_, VideoTimer); }
        Notify();
    }
}

void Atmosphere::Playback::Fail(const wchar_t* error) {
    error_ = error;
    Close();
    Notify();
}

void Atmosphere::Playback::Close() {
    if (window_) {
        KillTimer(window_, VideoTimer);
        KillTimer(window_, LoadingTimer);
        ShowWindow(window_, SW_HIDE);
    }
    if (notify_) notify_->Disconnect();
    if (engine_) engine_->Shutdown();
    engine_.Reset();
    art_.reset();
    notify_.Reset();
    manager_.Reset();
    if (target_) target_->SetRoot(nullptr);
    if (composition_) composition_->Commit();
    visual_.Reset();
    target_.Reset();
    composition_.Reset();
    swap_.Reset();
    if (device_) {
        ComPtr<ID3D11DeviceContext> context;
        device_->GetImmediateContext(context.GetAddressOf());
        context->ClearState();
        context->Flush();
        ComPtr<IDXGIDevice3> dxgi;
        if (SUCCEEDED(device_.As(&dxgi))) dxgi->Trim();
    }
    device_.Reset();
    if (window_) DestroyWindow(window_);
    if (started_) MFShutdown();
    started_ = false;
}

LRESULT CALLBACK Atmosphere::Playback::Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCCREATE) {
        const auto self = static_cast<Playback*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<Playback*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    return self ? self->Message(window, message, wParam, lParam) : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT Atmosphere::Playback::Message(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_NCHITTEST: return HTTRANSPARENT;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_ERASEBKGND: return 1;
    case WM_NCDESTROY:
        window_ = nullptr;
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        break;
    case WM_TIMER:
        if (wParam == VideoTimer) Paint(false);
        if (wParam == LoadingTimer) Fail(L"No usable video frames arrived. Check the MP4 codec and file.");
        return 0;
    case EngineEvent:
        if (wParam == MF_MEDIA_ENGINE_EVENT_ERROR) Fail(L"Windows could not play this MP4. Check the video codec and file.");
        else if (wParam == MF_MEDIA_ENGINE_EVENT_CANPLAY && !ready_) {
            if (resume_ > 0 && resume_ < engine_->GetDuration()) engine_->SetCurrentTime(resume_);
            if (!engine_->HasVideo() || FAILED(engine_->Play())) Fail(L"This MP4 does not contain a playable video track.");
            else { ready_ = true; Arm(); }
        } else if (wParam == MF_MEDIA_ENGINE_EVENT_FIRSTFRAMEREADY || wParam == MF_MEDIA_ENGINE_EVENT_FORMATCHANGE) redraw_ = true;
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

struct Atmosphere::Wallpaper {
    explicit Wallpaper(const AtmosphereDisplay& screen) : display(screen) {}
    AtmosphereDisplay display;
    AtmosphereVideo video;
    std::unique_ptr<Playback> player;
    double resume = 0;
    ULONGLONG pauseSince = 0;
    bool covered = false, released = false, preferAmd = true;
};

Atmosphere::Atmosphere() = default;
Atmosphere::~Atmosphere() { Stop(); }

void Atmosphere::Initialize(HINSTANCE instance, HWND dashboard) {
    dashboard_ = dashboard;
    if (Playback::Register(instance)) instance_ = instance;
    CollectDisplays();
}

void Atmosphere::CollectDisplays() {
    displays_.clear();
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR monitor, HDC, LPRECT, LPARAM parameter) -> BOOL {
        MONITORINFOEXW info{};
        info.cbSize = sizeof(info);
        if (!GetMonitorInfoW(monitor, &info)) return TRUE;
        DISPLAY_DEVICEW device{sizeof(device)};
        std::wstring key = info.szDevice;
        if (EnumDisplayDevicesW(info.szDevice, 0, &device, EDD_GET_DEVICE_INTERFACE_NAME) && device.DeviceID[0]) key = device.DeviceID;
        CharLowerBuffW(key.data(), static_cast<DWORD>(key.size()));
        const std::wstring_view name(info.szDevice);
        const auto number = name.find(L"DISPLAY");
        const bool primary = (info.dwFlags & MONITORINFOF_PRIMARY) != 0;
        std::wstring label = number == name.npos ? std::wstring(name) : L"Display " + std::wstring(name.substr(number + 7));
        if (primary) label += L" (primary)";
        auto& displays = *reinterpret_cast<std::vector<AtmosphereDisplay>*>(parameter);
        displays.push_back({monitor, info.rcMonitor, std::move(key), std::move(label), primary});
        return TRUE;
    }, reinterpret_cast<LPARAM>(&displays_));
    std::sort(displays_.begin(), displays_.end(), [](const auto& a, const auto& b) {
        if (a.primary != b.primary) return a.primary;
        return a.label < b.label;
    });
}

void Atmosphere::Apply(const AtmosphereSettings& settings, bool suspended) {
    releaseSeconds_ = settings.releaseAfterSeconds;
    batteryPause_ = settings.batteryPause;
    spanning_ = settings.spanning;
    if (!settings.enabled || suspended || !instance_) {
        WatchDesktop(false);
        wallpapers_.clear();
        status_ = !instance_ ? L"Wallpaper surfaces are unavailable" : suspended && settings.enabled ?
            L"Wallpaper suspended" : L"Wallpaper disabled";
        return;
    }
    status_ = {};
    auto previous = std::move(wallpapers_);
    wallpapers_.clear();
    auto targets = displays_;
    if (spanning_ && !targets.empty()) {
        auto combined = targets.front();
        for (const auto& screen : targets) UnionRect(&combined.bounds, &combined.bounds, &screen.bounds);
        targets.assign(1, std::move(combined));
    }
    for (const auto& screen : targets) {
        auto video = settings.Individual(screen.key, screen.primary);
        if (settings.duplicate) {
            video.file = settings.duplicateFile;
            video.preset = settings.duplicatePreset;
        }
        if (video.file.empty() && !video.preset) continue;
        const auto found = std::find_if(previous.begin(), previous.end(), [&](const auto& slot) { return slot && slot->display.key == screen.key; });
        auto slot = found == previous.end() ? std::make_unique<Wallpaper>(screen) : std::move(*found);
        if (slot->video.file != video.file || slot->video.preset != video.preset) {
            slot->player.reset();
            slot->resume = 0;
            slot->pauseSince = 0;
            slot->released = false;
            slot->preferAmd = true;
        } else if (slot->player && (!EqualRect(&slot->display.bounds, &screen.bounds) ||
                   !slot->player->Attached() || slot->player->Error())) {
            slot->resume = slot->player->Position();
            slot->player.reset();
        }
        slot->display = screen;
        slot->video = std::move(video);
        wallpapers_.push_back(std::move(slot));
    }
    previous.clear();
    WatchDesktop(!wallpapers_.empty());
    CheckVisibility();
}

void Atmosphere::Preview(const AtmosphereVideo& video, const RECT& bounds) {
    StopPreview();
    if (!instance_) return;
    preview_ = std::make_unique<Playback>(dashboard_);
    if (!preview_->Open(instance_, video, nullptr, bounds) && preview_->UsingPreferredAdapter()) {
        preview_ = std::make_unique<Playback>(dashboard_);
        preview_->Open(instance_, video, nullptr, bounds, 0, false);
    }
}

void Atmosphere::UpdatePreview(const AtmosphereVideo& video) { if (Previewing()) preview_->Update(video, false); }
void Atmosphere::ResizePreview(const RECT& bounds) { if (preview_) preview_->Resize(bounds); }
void Atmosphere::StopPreview() { preview_.reset(); }
bool Atmosphere::Previewing() const { return preview_ && !preview_->Error(); }

void Atmosphere::RefreshDesktop(const AtmosphereSettings& settings, bool suspended) {
    CollectDisplays();
    Apply(settings, suspended);
}

void Atmosphere::Stop() {
    StopPreview();
    WatchDesktop(false);
    wallpapers_.clear();
}

void Atmosphere::WatchDesktop(bool enabled) {
    if (enabled) {
        watchedAtmosphere = this;
        if (!foreground_) foreground_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, WindowEvent, 0, 0,
                                                        WINEVENT_OUTOFCONTEXT);
        if (!location_) location_ = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr, WindowEvent, 0, 0,
                                                    WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        if (!visibility_) visibility_ = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_HIDE, nullptr, WindowEvent, 0, 0,
                                                        WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        if (!minimize_) minimize_ = SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND, nullptr, WindowEvent, 0, 0,
                                                    WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        if (std::any_of(wallpapers_.begin(), wallpapers_.end(), [](const auto& slot) { return slot->video.policy == 3; })) {
            // Some virtual desktops miss a foreground event. Check just the
            // active window and monitor, and reconcile only when either changes.
            SetTimer(dashboard_, AtmosphereForegroundTimer, 700, nullptr);
        } else KillTimer(dashboard_, AtmosphereForegroundTimer);
        return;
    }
    if (watchedAtmosphere == this) watchedAtmosphere = nullptr;
    if (foreground_) UnhookWinEvent(foreground_);
    if (location_) UnhookWinEvent(location_);
    if (visibility_) UnhookWinEvent(visibility_);
    if (minimize_) UnhookWinEvent(minimize_);
    foreground_ = location_ = visibility_ = minimize_ = nullptr;
    if (dashboard_) {
        KillTimer(dashboard_, AtmosphereVisibilityTimer);
        KillTimer(dashboard_, AtmosphereReleaseTimer);
        KillTimer(dashboard_, AtmosphereForegroundTimer);
    }
    visibilityPending_ = false;
}

void CALLBACK Atmosphere::WindowEvent(HWINEVENTHOOK, DWORD event, HWND window, LONG object, LONG child, DWORD, DWORD) {
    auto* module = watchedAtmosphere;
    if (!module || module->visibilityPending_ || !window) return;
    if (event >= EVENT_OBJECT_CREATE && (object != OBJID_WINDOW || child != CHILDID_SELF || GetAncestor(window, GA_ROOT) != window)) return;
    module->visibilityPending_ = SetTimer(module->dashboard_, AtmosphereVisibilityTimer, 100, nullptr) != 0;
}

void Atmosphere::EnergySaverChanged(bool active) {
    energySaver_ = active;
    if (batteryPause_) CheckVisibility();
}

void Atmosphere::CheckForeground() {
    const HWND window = GetForegroundWindow();
    const auto display = window ? MonitorFromWindow(window, MONITOR_DEFAULTTONULL) : nullptr;
    if (window != lastForeground_ || display != lastForegroundDisplay_) CheckVisibility();
}

void Atmosphere::CheckVisibility() {
    KillTimer(dashboard_, AtmosphereVisibilityTimer);
    visibilityPending_ = false;
    if(preview_ && preview_->Error() && preview_->UsingPreferredAdapter()) {
        const auto options=preview_->Options();
        const auto bounds=preview_->Bounds();
        preview_=std::make_unique<Playback>(dashboard_);
        preview_->Open(instance_,options,nullptr,bounds,0,false);
    }
    if (wallpapers_.empty()) return;
    lastForeground_ = GetForegroundWindow();
    lastForegroundDisplay_ = lastForeground_ ? MonitorFromWindow(lastForeground_, MONITOR_DEFAULTTONULL) : nullptr;
    const HWND foreground = GetAncestor(lastForeground_, GA_ROOT);
    const HMONITOR foregroundDisplay = foreground && WallpaperApplication(foreground)
        ? MonitorFromWindow(foreground, MONITOR_DEFAULTTONULL) : nullptr;
    for (auto& slot : wallpapers_) {
        slot->covered = foregroundDisplay && slot->video.policy == 3 &&
            (spanning_ || slot->display.monitor == foregroundDisplay);
    }
    EnumWindows([](HWND window, LPARAM parameter) -> BOOL {
        if (!WallpaperApplication(window)) return TRUE;
        auto& module = *reinterpret_cast<Atmosphere*>(parameter);
        for (auto& slot : module.wallpapers_) {
            const int policy = slot->video.policy;
            if (slot->covered || (policy != 1 && policy != 2)) continue;
            const auto covered = [&](const AtmosphereDisplay& display) {
                const IslandDisplay screen{0, display.monitor, display.bounds, {}, {}};
                const bool same = MonitorFromWindow(window, MONITOR_DEFAULTTONULL) == screen.monitor;
                return CoversDisplay(window, screen) || (policy == 2 && same && IsZoomed(window));
            };
            slot->covered = module.spanning_ ? std::any_of(module.displays_.begin(),module.displays_.end(),covered) : covered(slot->display);
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(this));

    bool changed = false;
    const auto now = GetTickCount64();
    SYSTEM_POWER_STATUS power{};
    const bool saver = batteryPause_ && (energySaver_ ? *energySaver_ :
        GetSystemPowerStatus(&power) && power.SystemStatusFlag != 0);
    for (auto& slot : wallpapers_) {
        const bool pause = slot->video.paused || slot->covered || saver || slot->video.policy == 4;
        if (pause && !slot->pauseSince) slot->pauseSince = now;
        if (!pause) slot->pauseSince = 0;

        if (slot->covered && !slot->player) continue;
        if (pause && releaseSeconds_ && now - slot->pauseSince >= static_cast<ULONGLONG>(releaseSeconds_) * 1000) {
            if (slot->player) {
                slot->resume = slot->player->Position();
                slot->player.reset();
                slot->released = true;
                changed = true;
            }
            continue;
        }
        if (slot->player && slot->player->Error() && slot->player->UsingPreferredAdapter()) {
            slot->player.reset();
            slot->preferAmd = false;
        }
        if (!slot->player) {
            if (pause && slot->released) continue;
            auto video = slot->video;
            video.paused = pause;
            slot->player = std::make_unique<Playback>(dashboard_);
            if (!slot->player->Open(instance_, video, &slot->display, {}, slot->resume, slot->preferAmd) && slot->player->UsingPreferredAdapter()) {
                slot->preferAmd = false;
                slot->player = std::make_unique<Playback>(dashboard_);
                slot->player->Open(instance_, video, &slot->display, {}, slot->resume, false);
            }
            slot->released = false;
            changed = true;
        } else {
            changed |= slot->player->Paused() != pause;
            slot->player->Update(slot->video, pause);
        }
    }
    ScheduleRelease(now);
    if (changed) PostMessageW(dashboard_, AtmosphereChanged, 0, 0);
}

void Atmosphere::ScheduleRelease(ULONGLONG now) {
    KillTimer(dashboard_, AtmosphereReleaseTimer);
    if (!releaseSeconds_) return;
    ULONGLONG nearest = 0;
    for (const auto& slot : wallpapers_) {
        if (!slot->player || !slot->pauseSince) continue;
        const auto deadline = slot->pauseSince + static_cast<ULONGLONG>(releaseSeconds_) * 1000;
        if (!nearest || deadline < nearest) nearest = deadline;
    }
    if (nearest) SetTimer(dashboard_, AtmosphereReleaseTimer, nearest <= now ? 1u : static_cast<UINT>(nearest - now), nullptr);
}

std::wstring_view Atmosphere::Status(std::wstring_view display) const {
    if (preview_ && preview_->Error()) return preview_->Error();
    if (!status_.empty()) return status_;
    const auto found = std::find_if(wallpapers_.begin(), wallpapers_.end(), [&](const auto& slot) { return spanning_ || slot->display.key == display; });
    if (found == wallpapers_.end()) return L"No wallpaper assigned to this display";
    const auto& slot = **found;
    if (slot.player && slot.player->Error()) return slot.player->Error();
    if (slot.released) return L"Paused · Decoder and video surfaces released";
    if (slot.covered) return L"Paused by display playback policy";
    if (!slot.player || !slot.player->Visible()) return L"Opening video…";
    return slot.player->Paused() ? L"Wallpaper paused" : L"Wallpaper playing";
}
