enum class CompanionPart : LONG { Background=1, Overlay=2, Container=4 };

bool IsCompanionCandidate(std::wstring_view name) {
    return name==L"AcrylicBorder" || name==L"AcrylicOverlay" || name==L"CompanionRoot";
}

std::optional<CompanionPart> IdentifyCompanionPart(const wux::FrameworkElement& element,std::wstring_view name) {
    if(!element) return {};
    const bool container=name==L"CompanionRoot";
    if(container && !element.try_as<wux::Controls::Grid>()) return {};
    if(!container && !element.try_as<wux::Controls::Border>()) return {};
    bool panel=false, rightContainer=false;
    auto node=wux::Media::VisualTreeHelper::GetParent(element);
    for(int depth=0;node && depth<16;++depth) {
        const auto root=node.try_as<wux::Controls::Grid>();
        if(root && root.Name()==L"CompanionRoot") panel=true;
        if(root && root.Name()==L"RightCompanionContainerGrid") rightContainer=true;
        if(winrt::get_class_name(node)==L"StartMenu.StartBlendedFlexFrame") {
            if(container && rightContainer) return CompanionPart::Container;
            if(panel) return name==L"AcrylicBorder"?CompanionPart::Background:CompanionPart::Overlay;
            break;
        }
        node=wux::Media::VisualTreeHelper::GetParent(node);
    }
    return {};
}

struct CompanionStyle {
    Paint paint;
    bool hidden=false;
};

std::optional<CompanionStyle> ReadCompanion(Channel& channel) {
    for(unsigned attempt=0;attempt<4;++attempt) {
        const auto revision=InterlockedCompareExchange(&channel.revision,0,0);
        if(revision&1) continue;
        auto paint=Decode(InterlockedCompareExchange64(&channel.companionPaint,0,0));
        const auto geometry=InterlockedCompareExchange64(&channel.companionDetails,0,0);
        const auto colors=InterlockedCompareExchange64(&channel.companionColors,0,0);
        const bool hidden=InterlockedCompareExchange(&channel.companionHidden,0,0)!=0;
        if(revision!=InterlockedCompareExchange(&channel.revision,0,0)) continue;
        paint.horizontal=static_cast<unsigned>(geometry&0xff);
        paint.vertical=static_cast<unsigned>((geometry>>8)&0xff);
        paint.border=static_cast<unsigned>((geometry>>16)&0xff);
        paint.direction=static_cast<unsigned>((geometry>>24)&0xff);
        paint.customGradient=((geometry>>32)&1)!=0;
        paint.accent=static_cast<unsigned>((geometry>>40)&0xffffff);
        paint.borderColor=static_cast<unsigned>(colors&0xffffff);
        paint.gradientColor=static_cast<unsigned>((colors>>24)&0xffffff);
        return CompanionStyle{paint,hidden};
    }
    return {};
}

struct CompanionTarget {
    Target visual;
    CompanionPart part;
    wux::Media::Animation::Storyboard visibility{nullptr};

    void Update(const CompanionStyle& style) {
        if(part==CompanionPart::Background || part==CompanionPart::Overlay) {
            Apply(visual,style.paint);
            return;
        }
        if(style.hidden && !visibility) {
            using namespace wux::Media::Animation;
            ObjectAnimationUsingKeyFrames animation;
            DiscreteObjectKeyFrame hidden;
            hidden.KeyTime({});
            hidden.Value(winrt::box_value(wux::Visibility::Collapsed));
            animation.KeyFrames().Append(hidden);
            animation.EnableDependentAnimation(true);
            Storyboard::SetTarget(animation,visual.element);
            Storyboard::SetTargetProperty(animation,L"Visibility");
            Storyboard clock;
            clock.Children().Append(animation);
            clock.Begin();
            visibility=std::move(clock);
        } else if(!style.hidden && visibility) {
            visibility.Stop();
            visibility=nullptr;
        }
    }
};
