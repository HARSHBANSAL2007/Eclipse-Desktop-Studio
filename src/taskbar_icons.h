#pragma once

namespace taskbar_icons {
namespace wux=winrt::Windows::UI::Xaml;
using Value=winrt::Windows::Foundation::IInspectable;

template<typename T>
struct PropertyOverride {
    Value original{nullptr};
    std::optional<T> applied;

    bool Owns(const Value& local) const {
        const auto value=local.try_as<winrt::Windows::Foundation::IReference<T>>();
        return applied && value && value.Value()==*applied;
    }

    void Set(const wux::FrameworkElement& element,const wux::DependencyProperty& property,const T* value) {
        const auto local=element.ReadLocalValue(property);
        if(applied && !Owns(local)) *this={};
        if(!value) {
            if(!applied) return;
            if(original==wux::DependencyProperty::UnsetValue()) element.ClearValue(property);
            else element.SetValue(property,original);
            *this={};
            return;
        }
        if(local!=wux::DependencyProperty::UnsetValue() && !local.try_as<winrt::Windows::Foundation::IReference<T>>()) return;
        if(applied && *applied==*value) return;
        if(!applied) original=local;
        element.SetValue(property,winrt::box_value(*value));
        applied=*value;
    }
};

struct Visual {
    InstanceHandle handle;
    wux::FrameworkElement element;
    bool isIcon;
    PropertyOverride<double> width, height;
    PropertyOverride<wux::Thickness> margin;
    wux::Thickness baseMargin{};

    void Apply(LONG settings) {
        if(isIcon) {
            const double size=settings&0xff;
            const auto value=size>=16 && size<=36?&size:nullptr;
            width.Set(element,wux::FrameworkElement::WidthProperty(),value);
            height.Set(element,wux::FrameworkElement::HeightProperty(),value);
        } else {
            const double spacing=(settings>>8)&0xff;
            const auto property=wux::FrameworkElement::MarginProperty();
            if(!margin.Owns(element.ReadLocalValue(property))) baseMargin=element.Margin();
            auto value=baseMargin;
            value.Left+=spacing/2;
            value.Right+=spacing/2;
            margin.Set(element,property,spacing>0 && spacing<=8?&value:nullptr);
        }
    }
};

inline std::shared_ptr<Visual> Find(InstanceHandle handle,const wux::FrameworkElement& element,bool icon) {
    if(!element) return {};
    if(icon?!element.try_as<wux::Controls::Image>():winrt::get_class_name(element)!=L"Taskbar.TaskListButton") return {};
    bool appButton=!icon;
    auto parent=wux::Media::VisualTreeHelper::GetParent(element);
    for(int depth=0;parent && depth<16;++depth) {
        const auto type=winrt::get_class_name(parent);
        if(type==L"Taskbar.TaskListButton") appButton=true;
        if(type==L"Taskbar.TaskbarFrame" && appButton)
            return std::make_shared<Visual>(Visual{handle,element,icon,{},{},{},{}});
        parent=wux::Media::VisualTreeHelper::GetParent(parent);
    }
    return {};
}
}
