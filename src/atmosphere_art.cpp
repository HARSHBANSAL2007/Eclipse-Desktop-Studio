#include "atmosphere_art.h"
#include <d3dcompiler.h>
#include <wincodec.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <mmreg.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <vector>

namespace {
using Microsoft::WRL::ComPtr;
constexpr char Shader[] = R"(
cbuffer C : register(b0) {
 float4 screen; float4 appearance; float4 motion; float4 placement;
 float4 bands[4];
};
Texture2D picture: register(t0);
SamplerState sampler1: register(s0);
struct V { float4 pos:SV_Position; float2 uv:TEXCOORD; };
V VS(uint id:SV_VertexID) {
 V v; v.uv=float2((id<<1)&2,id&2); v.pos=float4(v.uv*float2(2,-2)+float2(-1,1),0,1); return v;
}
float hash(float2 q) {return frac(sin(dot(q,float2(127.1,311.7)))*43758.5453);}
float noise(float2 p) {float2 i=floor(p),f=frac(p); f=f*f*(3-2*f);
 return lerp(lerp(hash(i),hash(i+float2(1,0)),f.x),lerp(hash(i+float2(0,1)),hash(i+1),f.x),f.y);}
float3 palette(float t) {return .50+.48*cos(6.283*(appearance.x+t+float3(0,.667,.333)));}
float band(uint i){return bands[i/4][i%4];}
float4 PS(V v):SV_Target {
 float2 uv=v.uv, p=(uv-.5)*float2(screen.x,1);
 float t=screen.y, mode=screen.z;
 if(mode==0) {
  float2 tc=(uv-.5)*placement.xy+.5;
  return float4(any(tc<0)||any(tc>1)?0:picture.Sample(sampler1,tc).rgb,1);
 }
 p-=motion.xy*motion.z;
 float r=length(p), a=atan2(p.y,p.x), density=lerp(7,48,appearance.y);
 float strength=0, tone=.02;
 if(mode==1 || mode==11){
  float2 grid=p*density; float seed=hash(floor(grid)); float2 offset=float2(seed,hash(floor(grid)+3));
  float d=length(frac(grid)-(.15+.7*offset)+.10*sin(t+seed*32));
  float pulse=mode==11?1+3*band(0):1;
  strength=exp(-d*d*60/pulse)*(.35+.65*seed)*(.68+.32*sin(t*2+seed*61));
  tone=seed*.25;
 } else if(mode==2){
  float ridge=p.y+.12*sin(p.x*3+t*.35)+.07*sin(p.x*7-t*.4);
  strength=exp(-abs(ridge)*8)*(.44+.55*noise(float2(p.x*5+t*.2,p.y*4)));
  tone=ridge*.2+p.x*.16;
 } else if(mode==3 || mode==12){
  float amp=mode==12?.10+.27*band(0):.14;
  float wave=p.y+amp*sin(p.x*6+t)+.04*sin(p.x*16-t*.6);
  strength=.7*exp(-abs(wave)*14)+.28*exp(-abs(wave+.17)*21);
  tone=wave*.5+p.x*.11;
 } else if(mode==4){
  float edge=abs(r-.21); strength=exp(-edge*40)*(.6+.4*sin(a*6+t));
  strength*=smoothstep(.19,.213,r); tone=a*.06;
 } else if(mode==5){
  float column=floor(uv.x*density), y=uv.y*density-t*(1+hash(float2(column,4))*2);
  float cell=hash(float2(column,floor(y))), trail=frac(y*.11+hash(float2(column,7)));
  strength=step(.32,cell)*step(.23,frac(y))*pow(trail,5);
  tone=cell*.12;
 } else if(mode==6){
  float2 q=p*3; float n=noise(q+float2(t*.12,0))+.5*noise(q*2-float2(0,t*.1))+.25*noise(q*4+.11*t);
  strength=smoothstep(.65,1.4,n)*exp(-r*1.4); tone=n*.21;
 } else if(mode==7){
  float2 q=p*6; float c=cos(t*.22),s=sin(t*.22); q=mul(float2x2(c,-s,s,c),q);
  float d=abs(frac(max(abs(q.x),abs(q.y))-.23*t)-.5);
  strength=exp(-d*20)*exp(-r*1.6); tone=r*.2;
 } else if(mode==8 || mode==13){
  float n=.4+.35*sin(p.x*2+p.y*3+t*.22);
  strength=n*exp(-r*1.7)*(mode==13?.22+2*band(0):.29);
  tone=p.x*.17;
 } else if(mode==9){
  uint i=min(15,(uint)(uv.x*16));
  strength=step(1-uv.y,band(i)*.85)*step(.18,frac(uv.x*16));
  tone=i*.025;
 } else if(mode==10){
  uint i=min(15,(uint)((a+3.14159)*2.54648));
  strength=step(.18,r)*step(r,.19+band(i)*.31)+exp(-abs(r-.18)*60)*.22;
  tone=i*.027;
 }
 float3 color=float3(.012,.017,.029)+palette(tone)*min(1,strength*appearance.w*(.65+.65*appearance.z));
 return float4(color,1);
})";

class SignalCapture {
public:
    ~SignalCapture() { if(client_) client_->Stop(); }
    std::uint64_t Read() {
        const auto tick=GetTickCount64();
        if(tick==lastRead_) return generation_;
        lastRead_=tick;
        if (!input_) {
            const auto now=GetTickCount64();
            if (now < retry_) return generation_;
            retry_=now+3000;
            Open();
        }
        if (!input_) return generation_;
        UINT32 packet=0;
        bool changed=false;
        for (unsigned i=0;i<10 && SUCCEEDED(input_->GetNextPacketSize(&packet)) && packet;++i) {
            BYTE* memory=nullptr; UINT32 frames=0; DWORD flags=0;
            if (FAILED(input_->GetBuffer(&memory,&frames,&flags,nullptr,nullptr))) break;
            for (UINT32 f=0; f<frames; ++f) {
                if (++decimator_ < stride_) continue;
                decimator_=0;
                float sample=0;
                if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT) && memory) {
                    if (floating_) sample=reinterpret_cast<float*>(memory)[f*channels_];
                    else sample=static_cast<float>(reinterpret_cast<short*>(memory)[f*channels_])/32768.0f;
                }
                samples_[count_++ % samples_.size()]=std::isfinite(sample)?sample:0;
                changed=true;
            }
            input_->ReleaseBuffer(frames);
        }
        if(changed) ++generation_;
        return generation_;
    }
    bool Available() const {return static_cast<bool>(input_);}
    float At(size_t index) const {return samples_[(count_+index)%samples_.size()];}
    static constexpr size_t SampleCount=256;
private:
    void Open() {
        ComPtr<IMMDeviceEnumerator> enumerator; ComPtr<IMMDevice> endpoint; ComPtr<IAudioClient> client;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(enumerator.GetAddressOf()))) ||
            FAILED(enumerator->GetDefaultAudioEndpoint(eRender,eMultimedia,endpoint.GetAddressOf())) ||
            FAILED(endpoint->Activate(__uuidof(IAudioClient),CLSCTX_ALL,nullptr,reinterpret_cast<void**>(client.GetAddressOf())))) return;
        WAVEFORMATEX* format=nullptr;
        if (FAILED(client->GetMixFormat(&format))) return;
        const auto tag=format->wFormatTag;
        const WORD subtype=tag==WAVE_FORMAT_EXTENSIBLE && format->cbSize>=22 ?
            static_cast<WORD>(reinterpret_cast<WAVEFORMATEXTENSIBLE*>(format)->SubFormat.Data1):tag;
        floating_=subtype==WAVE_FORMAT_IEEE_FLOAT && format->wBitsPerSample==32;
        channels_=format->nChannels;
        stride_=std::max(1ul,format->nSamplesPerSec/12000);
        const bool usable=channels_ && (floating_ || (subtype==WAVE_FORMAT_PCM && format->wBitsPerSample==16));
        const auto result=usable?client->Initialize(AUDCLNT_SHAREMODE_SHARED,AUDCLNT_STREAMFLAGS_LOOPBACK,2000000,0,format,nullptr):E_FAIL;
        CoTaskMemFree(format);
        ComPtr<IAudioCaptureClient> input;
        if (SUCCEEDED(result) && SUCCEEDED(client->GetService(IID_PPV_ARGS(input.GetAddressOf()))) && SUCCEEDED(client->Start())) {
            input_=std::move(input); client_=std::move(client);
        }
    }
    ComPtr<IAudioClient> client_;
    ComPtr<IAudioCaptureClient> input_;
    size_t count_=0;
    unsigned channels_=0, stride_=1, decimator_=0;
    bool floating_=false;
    ULONGLONG retry_=0;
    std::array<float,256> samples_{};
    std::uint64_t generation_=0;
    ULONGLONG lastRead_=0;
};

std::shared_ptr<SignalCapture> DefaultCapture() {
    static thread_local std::weak_ptr<SignalCapture> shared;
    if(auto existing=shared.lock()) return existing;
    auto result=std::make_shared<SignalCapture>();
    shared=result;
    return result;
}

class Signal {
public:
    void Close() {capture_.reset();generation_=0;values_.fill(0);}
    void Read(const AtmosphereVideo& o) {
        if(!capture_) capture_=DefaultCapture();
        const auto latest=capture_->Read();
        if(!capture_->Available()) return;
        const bool changed=latest!=generation_;
        generation_=latest;
        const float smoothing=static_cast<float>(o.smoothing)*.0098f;
        for (unsigned b=0;b<16;++b) {
            float re=0,im=0;
            if (changed) {
                const float shift=std::exp2((static_cast<float>(o.response)-50)*.02f);
                const float k=std::min(115.0f, std::pow(1.27f,static_cast<float>(b))*2*shift);
                for (size_t n=0;n<SignalCapture::SampleCount;++n) {
                    const auto phase=static_cast<float>(n)/static_cast<float>(SignalCapture::SampleCount);
                    const auto angle=2*std::numbers::pi_v<float>*phase;
                    const float x=capture_->At(n)*(.5f-.5f*std::cos(angle));
                    re+=x*std::cos(k*angle); im+=x*std::sin(k*angle);
                }
            }
            const float level=std::min(1.0f,std::hypot(re,im)*static_cast<float>(o.sensitivity)*.00065f);
            values_[b]=std::lerp(level,values_[b],smoothing);
        }
    }
    const std::array<float,16>& Levels() const {return values_;}
    bool Available() const {return capture_ && capture_->Available();}
    void Wave(std::array<float,64>& wave) const {
        if(!Available()){wave.fill(0);return;}
        for(size_t i=0;i<wave.size();++i) wave[i]=capture_->At(i*SignalCapture::SampleCount/wave.size());
    }
private:
    std::shared_ptr<SignalCapture> capture_;
    std::uint64_t generation_=0;
    std::array<float,16> values_{};
};

struct ImageFrame { std::vector<BYTE> pixels; unsigned delay; };
unsigned Metadata(IWICMetadataQueryReader* reader,const wchar_t* name,unsigned fallback) {
    PROPVARIANT value{};
    if (!reader || FAILED(reader->GetMetadataByName(name,&value))) return fallback;
    const unsigned result=value.vt==VT_UI2?value.uiVal:value.vt==VT_UI1?value.bVal:fallback;
    PropVariantClear(&value);
    return result;
}
}

struct AtmosphereArt::State {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11VertexShader> vertex;
    ComPtr<ID3D11PixelShader> pixel;
    ComPtr<ID3D11Buffer> constants;
    ComPtr<ID3D11Texture2D> image;
    ComPtr<ID3D11ShaderResourceView> view;
    ComPtr<ID3D11SamplerState> sampler;
    std::vector<ImageFrame> frames;
    unsigned width=0,height=0,total=0,preset=0;
    size_t uploaded=SIZE_MAX;
    Signal signal;

    bool Load(const std::wstring& file) {
        ComPtr<IWICImagingFactory> factory; ComPtr<IWICBitmapDecoder> decoder;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(factory.GetAddressOf()))) ||
            FAILED(factory->CreateDecoderFromFilename(file.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnDemand,decoder.GetAddressOf()))) return false;
        GUID format{}; UINT count=0;
        if (FAILED(decoder->GetContainerFormat(&format)) || FAILED(decoder->GetFrameCount(&count)) || !count || count>600) return false;
        const bool gif=format==GUID_ContainerFormatGif;
        if (!gif) count=1;
        ComPtr<IWICBitmapFrameDecode> first;
        if (FAILED(decoder->GetFrame(0,first.GetAddressOf())) || FAILED(first->GetSize(&width,&height))) return false;
        if (gif) {
            ComPtr<IWICMetadataQueryReader> reader;
            decoder->GetMetadataQueryReader(reader.GetAddressOf());
            width=Metadata(reader.Get(),L"/logscrdesc/Width",width);
            height=Metadata(reader.Get(),L"/logscrdesc/Height",height);
        }
        if (!width || !height || width>8192 || height>8192 || static_cast<uint64_t>(width)*height*4*count>128ull*1024*1024) return false;
        std::vector<BYTE> canvas(static_cast<size_t>(width)*height*4);
        for (UINT i=0;i<count;++i) {
            ComPtr<IWICBitmapFrameDecode> frame; ComPtr<IWICFormatConverter> converter; ComPtr<IWICMetadataQueryReader> reader;
            UINT w=0,h=0;
            if (FAILED(decoder->GetFrame(i,frame.GetAddressOf())) || FAILED(frame->GetSize(&w,&h)) ||
                FAILED(factory->CreateFormatConverter(converter.GetAddressOf())) ||
                FAILED(converter->Initialize(frame.Get(),GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom))) return false;
            if (gif) frame->GetMetadataQueryReader(reader.GetAddressOf());
            const auto left=Metadata(reader.Get(),L"/imgdesc/Left",0),top=Metadata(reader.Get(),L"/imgdesc/Top",0);
            if (left>width || top>height || w>width-left || h>height-top) return false;
            std::vector<BYTE> data(static_cast<size_t>(w)*h*4);
            if (FAILED(converter->CopyPixels(nullptr,w*4,static_cast<UINT>(data.size()),data.data()))) return false;
            const auto dispose=Metadata(reader.Get(),L"/grctlext/Disposal",0);
            auto saved=dispose==3?canvas:std::vector<BYTE>{};
            for (UINT y=0;y<h;++y) for (UINT x=0;x<w;++x) {
                const auto* from=&data[(static_cast<size_t>(y)*w+x)*4];
                auto* to=&canvas[(static_cast<size_t>(y+top)*width+x+left)*4];
                for (unsigned c=0;c<4;++c) to[c]=static_cast<BYTE>(from[c]+static_cast<unsigned>(to[c])*(255-from[3])/255);
            }
            const auto delay=std::max(20u,Metadata(reader.Get(),L"/grctlext/Delay",10)*10);
            frames.push_back({canvas,delay}); total+=delay;
            if (dispose==3) canvas=std::move(saved);
            else if (dispose==2) for (UINT y=top;y<top+h;++y) std::fill_n(canvas.data()+(static_cast<size_t>(y)*width+left)*4,w*4,BYTE{});
        }
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=width;desc.Height=height;desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        return SUCCEEDED(device->CreateTexture2D(&desc,nullptr,image.GetAddressOf())) &&
               SUCCEEDED(device->CreateShaderResourceView(image.Get(),nullptr,view.GetAddressOf()));
    }
};

AtmosphereArt::AtmosphereArt():state_(std::make_unique<State>()) {}
AtmosphereArt::~AtmosphereArt()=default;
bool AtmosphereArt::Animated() const { return state_->preset!=0 || state_->frames.size()>1; }

bool AtmosphereArt::Open(ID3D11Device* device,const AtmosphereVideo& options) {
    auto& s=*state_;
    s.device=device;s.preset=static_cast<unsigned>(options.preset);device->GetImmediateContext(s.context.GetAddressOf());
    ComPtr<ID3DBlob> vs,ps;
    if (FAILED(D3DCompile(Shader,sizeof(Shader)-1,nullptr,nullptr,nullptr,"VS","vs_4_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,vs.GetAddressOf(),nullptr)) ||
        FAILED(D3DCompile(Shader,sizeof(Shader)-1,nullptr,nullptr,nullptr,"PS","ps_4_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,ps.GetAddressOf(),nullptr)) ||
        FAILED(device->CreateVertexShader(vs->GetBufferPointer(),vs->GetBufferSize(),nullptr,s.vertex.GetAddressOf())) ||
        FAILED(device->CreatePixelShader(ps->GetBufferPointer(),ps->GetBufferSize(),nullptr,s.pixel.GetAddressOf()))) return false;
    D3D11_BUFFER_DESC buffer{}; buffer.ByteWidth=128;buffer.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    D3D11_SAMPLER_DESC sampler{};sampler.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;sampler.MaxLOD=D3D11_FLOAT32_MAX;
    sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
    return SUCCEEDED(device->CreateBuffer(&buffer,nullptr,s.constants.GetAddressOf())) &&
           SUCCEEDED(device->CreateSamplerState(&sampler,s.sampler.GetAddressOf())) &&
           (s.preset || s.Load(options.file));
}

bool AtmosphereArt::Draw(ID3D11Texture2D* target,const AtmosphereVideo& o,double time,float mx,float my,bool paused) {
    auto& s=*state_;
    D3D11_TEXTURE2D_DESC desc{}; target->GetDesc(&desc);
    const float w=static_cast<float>(desc.Width),h=static_cast<float>(desc.Height),aspect=w/h;
    float sx=1,sy=1;
    if (s.image) {
        size_t index=0;
        auto ms=static_cast<unsigned>(std::fmod(time*1000,static_cast<double>(s.total)));
        while(index+1<s.frames.size() && ms>=s.frames[index].delay) ms-=s.frames[index++].delay;
        if (index!=s.uploaded) {
            s.context->UpdateSubresource(s.image.Get(),0,nullptr,s.frames[index].pixels.data(),s.width*4,0);
            s.uploaded=index;
        }
        const float imageAspect=static_cast<float>(s.width)/static_cast<float>(s.height);
        const int scale=o.scale?o.scale:o.fill?2:1;
        if (scale==1 || scale==2 || scale==5) {
            const auto ratio=aspect/imageAspect;
            if ((ratio>1)==(scale==1)) sx=ratio; else sy=1/ratio;
            if (scale==5) {const auto zoom=1+static_cast<float>(o.crop)*.02f;sx/=zoom;sy/=zoom;}
        } else if(scale==4) {sx=w/static_cast<float>(s.width);sy=h/static_cast<float>(s.height);}
    }
    if (s.preset>=9 && !paused) s.signal.Read(o); else s.signal.Close();
    alignas(16) std::array<float,32> values{aspect,static_cast<float>(time)*static_cast<float>(o.speed)/100,static_cast<float>(s.preset),0,
        static_cast<float>(o.hue)/360,static_cast<float>(o.density)/100,static_cast<float>(o.glow)/100,static_cast<float>(o.intensity)/65,
        mx,my,o.mouse?static_cast<float>(o.parallax)/500:0,0,sx,sy,0,0};
    std::copy(s.signal.Levels().begin(),s.signal.Levels().end(),values.begin()+16);
    ComPtr<ID3D11RenderTargetView> output;
    if (FAILED(s.device->CreateRenderTargetView(target,nullptr,output.GetAddressOf()))) return false;
    const D3D11_VIEWPORT viewport{0,0,w,h,0,1};
    s.context->RSSetViewports(1,&viewport);
    ID3D11RenderTargetView* rt=output.Get();
    s.context->OMSetRenderTargets(1,&rt,nullptr);
    s.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    s.context->VSSetShader(s.vertex.Get(),nullptr,0);s.context->PSSetShader(s.pixel.Get(),nullptr,0);
    s.context->UpdateSubresource(s.constants.Get(),0,nullptr,values.data(),0,0);
    ID3D11Buffer* constants=s.constants.Get();
    ID3D11ShaderResourceView* view=s.view.Get(); ID3D11SamplerState* sampler=s.sampler.Get();
    s.context->PSSetConstantBuffers(0,1,&constants);s.context->PSSetShaderResources(0,1,&view);
    s.context->PSSetSamplers(0,1,&sampler);s.context->Draw(3,0);s.context->OMSetRenderTargets(0,nullptr,nullptr);
    return true;
}

struct AtmosphereAudioMeter::Impl {Signal signal;};
AtmosphereAudioMeter::AtmosphereAudioMeter():impl_(std::make_unique<Impl>()) {}
AtmosphereAudioMeter::~AtmosphereAudioMeter()=default;
bool AtmosphereAudioMeter::Read(std::array<float,16>& levels,std::array<float,64>& wave) {
    impl_->signal.Read(AtmosphereVideo{});
    levels=impl_->signal.Levels();
    impl_->signal.Wave(wave);
    return impl_->signal.Available();
}
