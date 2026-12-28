#include "taskbar_effect_protocol.h"
#include "control_audio.h"
#include "control_system.h"
#include <ocidl.h>
#include <xamlom.h>
#include <wrl.h>
#include <windows.ui.xaml.hosting.desktopwindowxamlsource.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

#undef GetCurrentTime
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.UI.Core.h>
#include <winrt/Windows.UI.Text.h>
#include <winrt/Windows.UI.Xaml.h>
#include <winrt/Windows.UI.Xaml.Automation.h>
#include <winrt/Windows.UI.Xaml.Automation.Peers.h>
#include <winrt/Windows.UI.Xaml.Controls.Primitives.h>
#include <winrt/Windows.UI.Xaml.Media.h>
#include <winrt/Windows.UI.Xaml.Media.Animation.h>
#include <winrt/Windows.UI.Xaml.Shapes.h>
#include <winrt/Windows.UI.Xaml.Controls.h>
#include <winrt/Windows.UI.Xaml.Hosting.h>
#include "taskbar_icons.h"

namespace {
using namespace taskbar;
using namespace Microsoft::WRL;
namespace wux=winrt::Windows::UI::Xaml;
using Shape=wux::Shapes::Shape;
using Brush=wux::Media::Brush;
constexpr UINT StatusChanged=WM_APP+49;
volatile LONG bootstrapRunning=0;

struct Close { void operator()(void* handle) const { if(handle) CloseHandle(handle); } };
using Handle=std::unique_ptr<void,Close>;
struct Unmap { void operator()(Channel* channel) const { if(channel) UnmapViewOfFile(channel); } };
struct Bstr { void operator()(wchar_t* value) const { SysFreeString(value); } };

void Notify(DWORD expectedOwner) {
    const auto window=FindWindowW(L"Eclipse.DesktopSettings",nullptr);
    DWORD owner=0;
    GetWindowThreadProcessId(window,&owner);
    if(owner==expectedOwner) PostMessageW(window,StatusChanged,0,0);
}

bool ReceiveFlyoutHandles(std::wstring_view values,Handle& mapping,Handle& signal,Handle& owner) {
    const auto self=GetCurrentProcess();
    Handle* outputs[]{&mapping,&signal,&owner};
    for(auto* output:outputs) {
        if(values.empty() || values.front()!=L':') return false;
        values.remove_prefix(1);
        const auto end=values.find(L':');
        const auto field=values.substr(0,end);
        if(field.empty() || field.size()>20 || field.find_first_not_of(L"0123456789")!=field.npos) return false;
        const auto raw=_wcstoui64(std::wstring(field).c_str(),nullptr,10);
        if(!raw || raw>MAXDWORD) return false;
        HANDLE copy=nullptr;
        if(!DuplicateHandle(self,reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(raw)),self,&copy,0,FALSE,DUPLICATE_SAME_ACCESS)) return false;
        output->reset(copy);
        values=end==values.npos?std::wstring_view{}:values.substr(end);
    }
    return values.empty();
}

struct QuickPanelLayout;
struct NativeTaskbarGeometry;
struct Target {
    struct Override {
        winrt::Windows::Foundation::IInspectable original{nullptr};
        bool changed=false;
    };
    InstanceHandle handle;
    wux::FrameworkElement element;
    wux::DependencyProperty property;
    winrt::Windows::Foundation::IInspectable original{nullptr};
    Brush applied{nullptr};
    bool overlay=false;
    bool radiusApplied=false;
    winrt::Windows::Foundation::IInspectable originalRadius{nullptr};
    std::array<Override,5> geometry{};
    HWND host=nullptr;
    LONG flyout=0;
    std::shared_ptr<QuickPanelLayout> quickLayout;
    std::shared_ptr<NativeTaskbarGeometry> taskbarLayout;
};

void SetProperty(Target& target,Target::Override& saved,const wux::DependencyProperty& property,
                 const winrt::Windows::Foundation::IInspectable& value) {
    if(value) {
        if(!saved.changed) saved.original=target.element.ReadLocalValue(property);
        target.element.SetValue(property,value);
        saved.changed=true;
    } else if(saved.changed) {
        if(saved.original==wux::DependencyProperty::UnsetValue()) target.element.ClearValue(property);
        else target.element.SetValue(property,saved.original);
        saved={};
    }
}

winrt::Windows::UI::Color Rgb(unsigned rgb,std::uint8_t alpha=255) {
    return {alpha,static_cast<std::uint8_t>(rgb>>16),static_cast<std::uint8_t>(rgb>>8),static_cast<std::uint8_t>(rgb)};
}

void ApplyTaskbarGeometry(Target& target,const Paint& paint) {
    if(!target.element.try_as<wux::Shapes::Rectangle>()) return;
    const bool active=paint.material!=Material::System;
    using Value=winrt::Windows::Foundation::IInspectable;
    const auto radius=active && paint.radius?winrt::box_value(static_cast<double>(paint.radius)):Value{nullptr};
    SetProperty(target,target.geometry[0],wux::Shapes::Rectangle::RadiusXProperty(),radius);
    SetProperty(target,target.geometry[1],wux::Shapes::Rectangle::RadiusYProperty(),radius);
    const Brush stroke=active && paint.border?wux::Media::SolidColorBrush(Rgb(paint.borderColor)):Brush{nullptr};
    SetProperty(target,target.geometry[3],Shape::StrokeProperty(),stroke);
    SetProperty(target,target.geometry[4],Shape::StrokeThicknessProperty(),
        stroke?winrt::box_value(static_cast<double>(paint.border)):Value{nullptr});
}

void Apply(Target& target, Paint paint) {
    const auto& property=target.property;
    if(target.applied && target.element.GetValue(property)!=target.applied) {
        target.original=target.element.ReadLocalValue(property);
        target.applied=nullptr;
    }
    if(const auto border=target.element.try_as<wux::Controls::Border>();border) {
        const auto radiusProperty=wux::Controls::Border::CornerRadiusProperty();
        if(paint.material!=Material::System && paint.radius) {
            if(!target.radiusApplied) target.originalRadius=border.ReadLocalValue(radiusProperty);
            const auto value=static_cast<double>(paint.radius);
            border.CornerRadius({value,value,value,value});
            target.radiusApplied=true;
        } else if(target.radiusApplied) {
            if(target.originalRadius==wux::DependencyProperty::UnsetValue()) border.ClearValue(radiusProperty);
            else border.SetValue(radiusProperty,target.originalRadius);
            target.radiusApplied=false;
        }
        if(!target.overlay) {
            const Brush stroke=paint.material!=Material::System && paint.border?
                wux::Media::SolidColorBrush(Rgb(paint.borderColor)):Brush{nullptr};
            SetProperty(target,target.geometry[0],wux::Controls::Border::BorderBrushProperty(),stroke);
            SetProperty(target,target.geometry[1],wux::Controls::Border::BorderThicknessProperty(),
                stroke?winrt::box_value(wux::Thickness{static_cast<double>(paint.border),static_cast<double>(paint.border),
                                                     static_cast<double>(paint.border),static_cast<double>(paint.border)}):nullptr);
        }
    }
    if(paint.material==Material::System) {
        ApplyTaskbarGeometry(target,paint);
        if(target.applied) {
            if(target.original==wux::DependencyProperty::UnsetValue()) target.element.ClearValue(property);
            else target.element.SetValue(property,target.original);
            target.applied=nullptr;
        }
        return;
    }
    if(target.overlay) paint.material=Material::Clear;
    const auto alpha=static_cast<std::uint8_t>(paint.material==Material::Clear?0:(paint.opacity*255+50)/100);
    const auto rgba=Rgb(paint.rgb,alpha);
    Brush brush{nullptr};
    if(paint.material==Material::Acrylic) {
        wux::Media::AcrylicBrush acrylic;
        acrylic.BackgroundSource(wux::Media::AcrylicBackgroundSource::Backdrop);
        acrylic.TintColor({255,rgba.R,rgba.G,rgba.B});
        acrylic.TintOpacity(static_cast<double>(paint.opacity)/100);
        acrylic.FallbackColor(rgba);
        brush=acrylic;
    } else if(paint.material==Material::Gradient) {
        wux::Media::LinearGradientBrush gradient;
        constexpr winrt::Windows::Foundation::Point ends[]{{1.f,0.f},{0.f,1.f},{1.f,1.f},{0.f,1.f}};
        gradient.StartPoint(paint.direction==3?winrt::Windows::Foundation::Point{1.f,0.f}:winrt::Windows::Foundation::Point{});
        gradient.EndPoint(ends[std::min(paint.direction,3u)]);
        wux::Media::GradientStop left,right;
        left.Color(rgba);left.Offset(0);
        right.Color(paint.customGradient?Rgb(paint.gradientColor,alpha):
            winrt::Windows::UI::Color{alpha,static_cast<std::uint8_t>(rgba.R/3),static_cast<std::uint8_t>(rgba.G/3),static_cast<std::uint8_t>(rgba.B/3)});
        right.Offset(1);
        gradient.GradientStops().Append(left);
        gradient.GradientStops().Append(right);
        brush=gradient;
    } else brush=wux::Media::SolidColorBrush(rgba);
    target.element.SetValue(property,brush);
    target.applied=brush;
    ApplyTaskbarGeometry(target,paint);
}

#include "start_companion.h"
#include "quick_panel_layout.h"
#include "native_flyouts.h"
#include "native_taskbar_layout.h"

class Tap final:public RuntimeClass<RuntimeClassFlags<ClassicCom>,IObjectWithSite,IVisualTreeServiceCallback2,FtmBase> {
public:
    HRESULT STDMETHODCALLTYPE SetSite(IUnknown* newSite) noexcept override {
        if(!newSite) return S_OK;
        try {
            site_=newSite;
            if(FAILED(site_.As(&diagnostics_))) return E_NOINTERFACE;
            BSTR parameter=nullptr;
            const auto hr=diagnostics_->GetInitializationData(&parameter);
            const std::unique_ptr<wchar_t,Bstr> name(parameter);
            const std::wstring_view parameters=name?std::wstring_view(name.get()):std::wstring_view{};
            if(FAILED(hr) || !parameters.starts_with(L"Local\\EclipseTaskbarAppearance-"))
                return E_INVALIDARG;
            const auto delimiter=parameters.find(L':');
            const bool shared=delimiter!=parameters.npos;
            if(shared) {
                if(!ReceiveFlyoutHandles(parameters.substr(delimiter),mapping_,signal_,owner_)) return E_ACCESSDENIED;
            } else mapping_.reset(OpenFileMappingW(FILE_MAP_WRITE,FALSE,name.get()));
            if(!mapping_) return E_ACCESSDENIED;
            channel_.reset(static_cast<Channel*>(MapViewOfFile(mapping_.get(),FILE_MAP_WRITE,0,0,sizeof(Channel))));
            if(!channel_ || channel_->protocol!=Protocol || !channel_->owner) return E_INVALIDARG;
            if(shared) {
                if(!PackagedPanel(channel_->surface) || GetProcessId(owner_.get())!=channel_->owner) return E_ACCESSDENIED;
            } else {
                const auto dashboard=FindWindowW(L"Eclipse.DesktopSettings",nullptr);
                DWORD owner=0;
                GetWindowThreadProcessId(dashboard,&owner);
                if(owner!=channel_->owner) return E_ACCESSDENIED;
                owner_.reset(OpenProcess(SYNCHRONIZE,FALSE,owner));
                signal_.reset(OpenEventW(SYNCHRONIZE,FALSE,(std::wstring(name.get())+L"-change").c_str()));
            }
            if(!owner_ || !signal_) return E_ACCESSDENIED;
            if(InterlockedCompareExchange(&channel_->attached,1,0)!=0) return E_ACCESSDENIED;
            AddRef();
            const Handle thread(CreateThread(nullptr,0,[](void* parameter)->DWORD {
                auto* tap=static_cast<Tap*>(parameter);
                tap->Work();
                tap->Release();
                return 0;
            },this,0,nullptr));
            if(!thread) {InterlockedExchange(&channel_->finished,1);Release();return HRESULT_FROM_WIN32(GetLastError());}
            return S_OK;
        } catch(...) {return winrt::to_hresult();}
    }
    HRESULT STDMETHODCALLTYPE GetSite(REFIID id,void** result) noexcept override {
        return site_?site_->QueryInterface(id,result):E_FAIL;
    }
    HRESULT STDMETHODCALLTYPE OnElementStateChanged(InstanceHandle,VisualElementState,LPCWSTR) noexcept override {return S_OK;}
    HRESULT STDMETHODCALLTYPE OnVisualTreeChange(ParentChildRelation,VisualElement element,VisualMutationType mutation) noexcept override {
        try {
            if(mutation==Remove) {
                std::shared_ptr<taskbar_icons::Visual> removed;
                std::shared_ptr<CompanionTarget> companion;
                std::shared_ptr<Target> quickDetail;
                {
                    std::lock_guard guard(lock_);
                    const auto detail=std::find_if(targets_.begin(),targets_.end(),[&](const auto& item){
                        return item->handle==element.Handle && (item->flyout || item->taskbarLayout);
                    });
                    if(detail!=targets_.end()) quickDetail=*detail;
                    std::erase_if(targets_,[&](const auto& item){return item->handle==element.Handle;});
                    std::erase_if(sources_,[&](const auto& item){return item.first==element.Handle;});
                    const auto icon=std::find_if(icons_.begin(),icons_.end(),[&](const auto& item){return item->handle==element.Handle;});
                    if(icon!=icons_.end()) {removed=*icon;icons_.erase(icon);}
                    const auto panel=std::find_if(companions_.begin(),companions_.end(),
                        [&](const auto& item){return item->visual.handle==element.Handle;});
                    if(panel!=companions_.end()) {companion=*panel;companions_.erase(panel);}
                }
                if(removed) removed->Apply(0);
                if(removed && channel_->surface==taskbar::Surface::Taskbar) RefreshTaskbarContents();
                if(companion) companion->Update({});
                if(quickDetail) {
                    if(quickDetail->flyout) PaintFlyout(*quickDetail,true);
                    else PaintTaskbar(*quickDetail,true);
                }
                return S_OK;
            }
            // The diagnostics API allocates these strings for the subscriber.
            const std::unique_ptr<wchar_t,Bstr> type(element.Type), name(element.Name);
            InterlockedIncrement(&channel_->events);
            if(channel_->surface==taskbar::Surface::Taskbar && type &&
               std::wstring_view(type.get())==L"Windows.UI.Xaml.Hosting.DesktopWindowXamlSource") {
                auto source=FromHandle(element.Handle).try_as<wux::Hosting::DesktopWindowXamlSource>();
                if(source) {
                    std::lock_guard guard(lock_);
                    sources_.emplace_back(element.Handle,std::move(source));
                }
                return S_OK;
            }
            if(Stopping()) return S_OK;
            const std::wstring_view elementName=name?std::wstring_view(name.get()):std::wstring_view{};
            if(channel_->surface==Surface::Search) {
                const bool frame=elementName==L"AppBorder" || elementName==L"AccentAppBorder";
                const bool tint=elementName==L"LayerBorder" || elementName==L"AccentLayerBorder";
                if(!frame && !tint) return S_OK;
                const auto border=FromHandle(element.Handle).try_as<wux::Controls::Border>();
                if(!border) return S_OK;
                auto parent=wux::Media::VisualTreeHelper::GetParent(border);
                bool valid=false;
                for(int depth=0;parent && depth<24;++depth) {
                    if(winrt::get_class_name(parent)==L"Cortana.UI.Views.TaskbarSearchPage"){valid=true;break;}
                    parent=wux::Media::VisualTreeHelper::GetParent(parent);
                }
                if(!valid) return S_OK;
                const auto property=wux::Controls::Border::BackgroundProperty();
                auto target=std::make_shared<Target>(Target{element.Handle,border,property,border.ReadLocalValue(property),nullptr,tint,false,nullptr});
                {
                    std::lock_guard guard(lock_);
                    if(std::any_of(targets_.begin(),targets_.end(),[&](const auto& old){return old->handle==element.Handle;})) return S_OK;
                    targets_.push_back(target);
                }
                Apply(*target,ReadPaint(*channel_));
                if(frame) {
                    InterlockedOr(&channel_->flyoutSupport,SearchFrame);
                    InterlockedIncrement(&channel_->applied);
                    Notify(channel_->owner);
                }
                return S_OK;
            }
            if(FlyoutSurface(channel_->surface)) {
                if(IsFlyoutCandidate(elementName) || (type && std::wstring_view(type.get())==L"Windows.UI.Xaml.Controls.CalendarViewDayItem"))
                    TrackFlyout(element.Handle,elementName);
                return S_OK;
            }
            const bool start=channel_->surface==taskbar::Surface::Start;
            if(start && IsCompanionCandidate(elementName) && TrackCompanion(element.Handle,elementName)) return S_OK;
            if(!start && type && (elementName==L"Icon" || std::wstring_view(type.get())==L"Taskbar.TaskListButton")) {
                AddIcon(element.Handle,elementName==L"Icon");
                RefreshTaskbarContents();
            }
            const bool overlay=start && elementName==L"AcrylicOverlay";
            if(start ? (elementName!=L"AcrylicBorder" && !overlay) : elementName!=L"BackgroundFill") return S_OK;
            const auto object=FromHandle(element.Handle);
            const auto elementObject=object.try_as<wux::FrameworkElement>();
            if(!elementObject || (start?!object.try_as<wux::Controls::Border>():!object.try_as<Shape>())) return S_OK;
            auto parent=wux::Media::VisualTreeHelper::GetParent(elementObject);
            bool valid=false, mainMenu=false, classicContent=false;
            for(int depth=0;parent && depth<16;++depth) {
                if(!start && winrt::get_class_name(parent)==L"Taskbar.TaskbarFrame") {valid=true;break;}
                if(start) {
                    const auto root=parent.try_as<wux::FrameworkElement>();
                    if(root && root.Name()==L"CompanionRoot") break;
                    mainMenu=mainMenu || (root && root.Name()==L"MainMenu" && root.try_as<wux::Controls::Grid>());
                    classicContent=classicContent || (root && root.Name()==L"RootContent" && root.try_as<wux::Controls::Grid>());
                    const auto typeName=winrt::get_class_name(parent);
                    if((mainMenu && typeName==L"StartMenu.StartBlendedFlexFrame") ||
                       (classicContent && typeName==L"StartDocked.LauncherFrame")) {valid=true;break;}
                }
                parent=wux::Media::VisualTreeHelper::GetParent(parent);
            }
            if(!valid || Stopping()) return S_OK;
            const auto property=start?wux::Controls::Border::BackgroundProperty():Shape::FillProperty();
            auto target=std::make_shared<Target>(Target{element.Handle,elementObject,property,
                elementObject.ReadLocalValue(property),nullptr,overlay,false,nullptr});
            {
                std::lock_guard guard(lock_);
                if(std::any_of(targets_.begin(),targets_.end(),[&](const auto& old){return old->handle==element.Handle;})) return S_OK;
                targets_.push_back(target);
            }
            target->host=FindTaskbarHost(*target);
            if(start) Apply(*target,ReadPaint(*channel_));
            else PaintTaskbar(*target,false);
            if(!overlay) InterlockedIncrement(&channel_->applied);
            Notify(channel_->owner);
            return S_OK;
        } catch(...) {return S_OK;}
    }

private:
    void RefreshTaskbarContents() {
        std::vector<std::shared_ptr<Target>> items;
        {std::lock_guard guard(lock_);items=targets_;}
        for(const auto& item:items) if(item->element.Dispatcher().HasThreadAccess() && item->taskbarLayout)
            item->taskbarLayout->ContentChanged();
    }

    void PaintTaskbar(Target& target,bool restore) {
        if(restore) {
            if(target.taskbarLayout) {target.taskbarLayout->Stop();target.taskbarLayout.reset();}
            Apply(target,{});
            return;
        }
        if(!Key(target)) target.host=FindTaskbarHost(target);
        const auto key=Key(target);
        const auto paint=ReadPaint(*channel_,key);
        if(paint.material==Material::System) {PaintTaskbar(target,true);return;}
        const auto layout=ReadLayout(*channel_,key);
        if(!target.taskbarLayout) target.taskbarLayout=std::make_shared<NativeTaskbarGeometry>(target.element);
        target.taskbarLayout->Set(layout,paint.horizontal,paint.vertical,target.host);
        const auto support=target.taskbarLayout->Support();
        if(support && (InterlockedOr(&channel_->layoutSupport,support)&support)!=support) Notify(channel_->owner);
        Apply(target,paint);
    }

    void PaintFlyout(Target& target,bool restore=false) {
        if(target.flyout==QuickBody) {
            const auto paint=restore?Paint{}:ReadPaint(*channel_);
            if(paint.material==Material::System) {
                if(target.quickLayout) {target.quickLayout->Remove();target.quickLayout.reset();}
                SetProperty(target,target.geometry[0],wux::Controls::Grid::PaddingProperty(),nullptr);
                return;
            }
            if(!target.quickLayout) {
                auto layout=std::make_shared<QuickPanelLayout>(target.element.as<wux::Controls::Grid>());
                layout->spacing=[&target](double height) {
                    SetProperty(target,target.geometry[0],wux::Controls::Grid::PaddingProperty(),
                        winrt::box_value(wux::Thickness{0,height,0,0}));
                };
                layout->command=[this](PanelAction action) {
                    if(channel_->surface!=Surface::FlyoutsModern || Stopping()) return;
                    InterlockedExchange(&channel_->panelAction,static_cast<LONG>(action));
                    Notify(channel_->owner);
                };
                target.quickLayout=layout;
                layout->Mount();
            }
            target.quickLayout->SetAppearance(paint.accent,InterlockedCompareExchange(&channel_->panelModules,0,0));
        } else if(IsQuickDetail(target.flyout)) {
            ApplyQuickDetail(target,restore?Paint{}:ReadPaint(*channel_));
        } else if(IsNotificationDetail(target.flyout)) {
            if(restore) ApplyNotificationDetail(target,{});
            else if(const auto style=ReadCompanion(*channel_)) ApplyNotificationDetail(target,style->paint);
        } else if(restore) ApplyFlyout(target,{});
        else if(target.flyout==QuickRegion || target.flyout==QuickMediaRegion) {
            auto style=ReadPaint(*channel_);
            if(style.material!=Material::System) {
                if(!style.radius) style.radius=23;
                if(!style.border) {style.border=1;style.borderColor=0x51404a;}
            }
            ApplyFlyout(target,style);
        } else if(const auto style=ReadCompanion(*channel_)) ApplyFlyout(target,style->paint);
    }

    void TrackFlyout(InstanceHandle handle,std::wstring_view name) {
        const auto element=FromHandle(handle).try_as<wux::FrameworkElement>();
        if(!element) return;
        const auto part=IdentifyFlyout(element,name);
        if(!part || Stopping()) return;
        const auto property=(IsQuickDetail(part) || IsNotificationDetail(part))?
            wux::DependencyProperty{nullptr}:wux::Controls::Panel::BackgroundProperty();
        auto target=std::make_shared<Target>(Target{handle,element,property,property?element.ReadLocalValue(property):nullptr,nullptr,false,false,nullptr});
        target->flyout=part;
        {
            std::lock_guard guard(lock_);
            if(std::any_of(targets_.begin(),targets_.end(),[handle](const auto& old){return old->handle==handle;})) return;
            targets_.push_back(target);
        }
        PaintFlyout(*target);
        const auto known=InterlockedOr(&channel_->flyoutSupport,part);
        InterlockedIncrement(&channel_->applied);
        if(!(known&part)) Notify(channel_->owner);
    }

    bool TrackCompanion(InstanceHandle handle,std::wstring_view name) {
        const auto element=FromHandle(handle).try_as<wux::FrameworkElement>();
        const auto part=IdentifyCompanionPart(element,name);
        if(!part) return false;
        const bool painted=*part==CompanionPart::Background || *part==CompanionPart::Overlay;
        const auto property=painted?wux::Controls::Border::BackgroundProperty():wux::UIElement::VisibilityProperty();
        auto target=std::make_shared<CompanionTarget>(CompanionTarget{
            Target{handle,element,property,element.ReadLocalValue(property),nullptr,*part==CompanionPart::Overlay,false,nullptr},
            *part,nullptr});
        {
            std::lock_guard guard(lock_);
            if(std::any_of(companions_.begin(),companions_.end(),[handle](const auto& item){return item->visual.handle==handle;})) return true;
            companions_.push_back(target);
        }
        if(const auto settings=ReadCompanion(*channel_);settings && !Stopping()) target->Update(*settings);
        const auto bit=static_cast<LONG>(*part);
        if(!(InterlockedOr(&channel_->companionSupport,bit)&bit)) Notify(channel_->owner);
        return true;
    }

    void UpdateCompanions(bool restore) {
        std::vector<std::shared_ptr<CompanionTarget>> companions;
        {std::lock_guard guard(lock_);companions=companions_;}
        for(const auto& item:companions) {
            try {
                const auto done=item->visual.element.Dispatcher().RunAsync(winrt::Windows::UI::Core::CoreDispatcherPriority::Normal,
                    [item,restore,self=ComPtr<Tap>(this)] {
                        try {
                            if(restore) item->Update({});
                            else if(!self->Stopping()) {
                                if(const auto settings=ReadCompanion(*self->channel_)) item->Update(*settings);
                            }
                        } catch(...) {}
                    });
                if(done.wait_for(std::chrono::milliseconds(400))!=winrt::Windows::Foundation::AsyncStatus::Completed && !restore)
                    done.Cancel();
            } catch(...) {}
        }
    }

    void AddIcon(InstanceHandle handle,bool icon) {
        const auto visual=taskbar_icons::Find(handle,FromHandle(handle).try_as<wux::FrameworkElement>(),icon);
        if(!visual) return;
        {
            std::lock_guard guard(lock_);
            if(std::any_of(icons_.begin(),icons_.end(),[handle](const auto& old){return old->handle==handle;})) return;
            icons_.push_back(visual);
        }
        const LONG feature=icon?1:2;
        if(!(InterlockedOr(&channel_->iconSupport,feature)&feature)) Notify(channel_->owner);
        visual->Apply(InterlockedCompareExchange(&channel_->icons,0,0));
    }

    void UpdateIcons(bool restore) {
        std::vector<std::shared_ptr<taskbar_icons::Visual>> items;
        {std::lock_guard guard(lock_);items=icons_;}
        while(!items.empty()) {
            try {
                const auto dispatcher=items.back()->element.Dispatcher();
                std::vector<std::shared_ptr<taskbar_icons::Visual>> onThread;
                std::erase_if(items,[&](const auto& item) {
                    if(item->element.Dispatcher()!=dispatcher) return false;
                    onThread.push_back(item);return true;
                });
                const auto done=dispatcher.RunAsync(winrt::Windows::UI::Core::CoreDispatcherPriority::Normal,
                    [items=std::move(onThread),restore,self=ComPtr<Tap>(this)] {
                        if(!restore && self->Stopping()) return;
                        const auto settings=restore?0:InterlockedCompareExchange(&self->channel_->icons,0,0);
                        for(const auto& item:items) {
                            try {item->Apply(settings);} catch(...) {}
                        }
                    });
                if(done.wait_for(std::chrono::milliseconds(400))!=winrt::Windows::Foundation::AsyncStatus::Completed && !restore)
                    done.Cancel();
            } catch(...) {break;}
        }
    }

    winrt::Windows::Foundation::IInspectable FromHandle(InstanceHandle handle) {
        ComPtr<::IInspectable> raw;
        winrt::Windows::Foundation::IInspectable object{nullptr};
        if(SUCCEEDED(diagnostics_->GetIInspectableFromHandle(handle,raw.GetAddressOf())))
            winrt::copy_from_abi(object,raw.Get());
        return object;
    }
    static LONG64 Key(const Target& target) {
        if(!target.host || !IsWindow(target.host)) return 0;
        return MonitorKey(MonitorFromWindow(target.host,MONITOR_DEFAULTTONULL));
    }
    HWND FindTaskbarHost(const Target& target) {
        if(channel_->surface!=taskbar::Surface::Taskbar) return nullptr;
        const auto root=target.element.XamlRoot();
        if(!root || !root.Content()) return nullptr;
        std::vector<std::pair<InstanceHandle,wux::Hosting::DesktopWindowXamlSource>> sources;
        { std::lock_guard guard(lock_);sources=sources_; }
        for(const auto& [handle,source]:sources) {
            try {
                if(source.Content()!=root.Content()) continue;
                const auto native=source.try_as<IDesktopWindowXamlSourceNative>();
                HWND window=nullptr;
                if(!native || FAILED(native->get_WindowHandle(&window)) || !window) continue;
                const auto tray=GetAncestor(window,GA_ROOT);
                wchar_t name[48]{};
                if(GetClassNameW(tray,name,ARRAYSIZE(name)) &&
                   (wcscmp(name,L"Shell_TrayWnd")==0 || wcscmp(name,L"Shell_SecondaryTrayWnd")==0)) return tray;
            } catch(...) {}
        }
        return nullptr;
    }
    bool Stopping() const {
        return InterlockedCompareExchange(&channel_->stop,0,0)!=0 || WaitForSingleObject(owner_.get(),0)!=WAIT_TIMEOUT;
    }
    void SetExisting(bool restore) {
        std::vector<std::shared_ptr<Target>> items;
        { std::lock_guard guard(lock_);items=targets_; }
        for(const auto& item:items) {
            try {
                const auto done=item->element.Dispatcher().RunAsync(winrt::Windows::UI::Core::CoreDispatcherPriority::Normal,
                    [item,restore,self=ComPtr<Tap>(this)] {
                    try {
                        if(item->flyout) {
                            if(restore || !self->Stopping()) self->PaintFlyout(*item,restore);
                        }
                        else if(self->channel_->surface==taskbar::Surface::Taskbar) {
                            if(restore || !self->Stopping()) self->PaintTaskbar(*item,restore);
                        }
                        else if(restore) Apply(*item,{});
                        else if(!self->Stopping()) {
                            if(!Key(*item)) item->host=self->FindTaskbarHost(*item);
                            Apply(*item,ReadPaint(*self->channel_,Key(*item)));
                        }
                    } catch(...) {}
                });
                if(done.wait_for(std::chrono::milliseconds(400))!=winrt::Windows::Foundation::AsyncStatus::Completed &&
                   !restore)
                    done.Cancel();
            } catch(...) {}
        }
        if(channel_->surface==taskbar::Surface::Taskbar) UpdateIcons(restore);
        else UpdateCompanions(restore);
    }
    void Work() noexcept {
        const auto com=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
        if(SUCCEEDED(com)) {
            try {
                ComPtr<IVisualTreeService3> service;
                const auto result=Stopping()?E_ABORT:diagnostics_.As(&service);
                const auto advised=SUCCEEDED(result)?service->AdviseVisualTreeChange(this):result;
                InterlockedExchange(&channel_->result,advised);
                if(SUCCEEDED(advised)) {
                    const HANDLE wait[]{owner_.get(),signal_.get()};
                    const bool waitForPanel=DeferredPanel(channel_->surface);
                    const auto limit=GetTickCount64()+6000;
                    while(!Stopping()) {
                        const bool found=InterlockedCompareExchange(&channel_->applied,0,0)!=0;
                        const auto now=GetTickCount64();
                        if(!found && !waitForPanel && now>=limit) break;
                        const auto event=WaitForMultipleObjects(ARRAYSIZE(wait),wait,FALSE,found||waitForPanel?INFINITE:static_cast<DWORD>(limit-now));
                        if(event!=WAIT_OBJECT_0+1 || Stopping()) break;
                        SetExisting(false);
                    }
                    SetExisting(true);
                    service->UnadviseVisualTreeChange(this);
                }
            } catch(...) {try {SetExisting(true);} catch(...) {}}
            CoUninitialize();
        }
        InterlockedExchange(&channel_->finished,1);
        Notify(channel_->owner);
    }
    ComPtr<IUnknown> site_;
    ComPtr<IXamlDiagnostics> diagnostics_;
    Handle mapping_,owner_,signal_;
    std::unique_ptr<Channel,Unmap> channel_;
    std::mutex lock_;
    std::vector<std::shared_ptr<Target>> targets_;
    std::vector<std::shared_ptr<taskbar_icons::Visual>> icons_;
    std::vector<std::shared_ptr<CompanionTarget>> companions_;
    std::vector<std::pair<InstanceHandle,wux::Hosting::DesktopWindowXamlSource>> sources_;
};

class Factory final:public RuntimeClass<RuntimeClassFlags<ClassicCom>,IClassFactory> {
public:
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer,REFIID id,void** result) noexcept override {
        if(outer) return CLASS_E_NOAGGREGATION;
        const auto tap=Make<Tap>();
        return tap?tap->QueryInterface(id,result):E_OUTOFMEMORY;
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL) noexcept override {return S_OK;}
};

struct AttachArgs { HMODULE self; DWORD owner; ULONGLONG token; };
DWORD WINAPI Attach(void* raw) noexcept {
    const auto args=*static_cast<AttachArgs*>(raw);
    HeapFree(GetProcessHeap(),0,raw);
    try {
        wchar_t path[32768]{};
        const auto size=GetModuleFileNameW(args.self,path,ARRAYSIZE(path));
        const auto xaml=GetModuleHandleW(L"Windows.UI.Xaml.dll");
        const auto symbol=xaml?GetProcAddress(xaml,"InitializeXamlDiagnosticsEx"):nullptr;
        decltype(&InitializeXamlDiagnosticsEx) initialize=nullptr;
        memcpy(&initialize,&symbol,sizeof(initialize));
        const auto name=ChannelName(args.owner,args.token);
        const Handle mapping(OpenFileMappingW(FILE_MAP_WRITE,FALSE,name.c_str()));
        const std::unique_ptr<Channel,Unmap> channel(mapping?static_cast<Channel*>(MapViewOfFile(mapping.get(),FILE_MAP_WRITE,0,0,sizeof(Channel))):nullptr);
        if(channel && channel->protocol==Protocol && channel->owner==args.owner) {
            if(initialize && size && size<ARRAYSIZE(path)) {
                for(unsigned index=1;index<=12;++index) {
                    if(InterlockedCompareExchange(&channel->stop,0,0)) break;
                    HRESULT status=E_FAIL;
                    const auto endpoint=L"VisualDiagConnection"+std::to_wstring(index);
                    std::thread([&]{status=initialize(endpoint.c_str(),GetCurrentProcessId(),nullptr,path,TapClass,name.c_str());}).join();
                    if(!InterlockedCompareExchange(&channel->attached,0,0)) InterlockedExchange(&channel->result,status);
                    if(SUCCEEDED(status)) {
                        for(unsigned attempt=0;attempt<10 && !InterlockedCompareExchange(&channel->attached,0,0);++attempt) Sleep(70);
                        if(InterlockedCompareExchange(&channel->attached,0,0)) break;
                    } else if(status!=HRESULT_FROM_WIN32(ERROR_NOT_FOUND)) break;
                }
            }
            if(!InterlockedCompareExchange(&channel->attached,0,0)) {
                InterlockedExchange(&channel->finished,1);
                Notify(args.owner);
            }
        }
    } catch(...) {}
    InterlockedExchange(&bootstrapRunning,0);
    FreeLibraryAndExitThread(args.self,0);
}
}

STDAPI DllGetClassObject(REFCLSID cls,REFIID id,void** result) {
    if(cls!=taskbar::TapClass) return CLASS_E_CLASSNOTAVAILABLE;
    const auto factory=Make<Factory>();
    return factory?factory->QueryInterface(id,result):E_OUTOFMEMORY;
}

extern "C" __declspec(dllexport) LRESULT CALLBACK EclipseTaskbarAttach(int code, WPARAM wp, LPARAM lp) {
    if(code>=0 && lp) {
        const auto& message=*reinterpret_cast<const CWPSTRUCT*>(lp);
        if(message.message==RegisterWindowMessageW(taskbar::HookName) && message.wParam && message.lParam &&
           InterlockedCompareExchange(&bootstrapRunning,1,0)==0) {
            HMODULE self=nullptr;
            if(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,reinterpret_cast<LPCWSTR>(&EclipseTaskbarAttach),&self)) {
                auto* args=static_cast<AttachArgs*>(HeapAlloc(GetProcessHeap(),0,sizeof(AttachArgs)));
                if(args) {
                    *args={self,static_cast<DWORD>(message.wParam),static_cast<ULONGLONG>(message.lParam)};
                    if(const Handle thread{CreateThread(nullptr,0,Attach,args,0,nullptr)};thread) return CallNextHookEx(nullptr,code,wp,lp);
                    HeapFree(GetProcessHeap(),0,args);
                }
                FreeLibrary(self);
            }
            InterlockedExchange(&bootstrapRunning,0);
        }
    }
    return CallNextHookEx(nullptr,code,wp,lp);
}
