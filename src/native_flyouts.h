bool IsQuickDetail(LONG part) {
    return part==QuickBody || part==QuickTile || part==QuickTrack || part==QuickFooter;
}

bool IsNotificationDetail(LONG part) {
    return part==NotificationCard || part==NotificationHeader || part==CalendarHeader || part==CalendarDay;
}

bool IsFlyoutCandidate(std::wstring_view name) {
    return name==L"ControlCenterRegion" || name==L"MediaTransportControlsRegion" ||
        name==L"NotificationCenterGrid" || name==L"CalendarCenterGrid" ||
        name==L"L1Grid" || name==L"FooterGrid" || name==L"ToggleButton" ||
        name==L"SplitL2Button" || name==L"HorizontalDecreaseRect" || name==L"HorizontalTrackRect" ||
        name==L"ItemOpaquePlating" || name==L"NotificationCenterTopBanner" || name==L"CalendarHeader";
}

// Keep property changes within the verified Windows flyout trees.
LONG IdentifyFlyout(const wux::FrameworkElement& element,std::wstring_view name) {
    LONG part=0;
    if(element.try_as<wux::Controls::Grid>()) {
        if(name==L"ControlCenterRegion") part=QuickRegion;
        else if(name==L"MediaTransportControlsRegion") part=QuickMediaRegion;
        else if(name==L"NotificationCenterGrid") part=NotificationRegion;
        else if(name==L"CalendarCenterGrid") part=CalendarRegion;
        else if(name==L"L1Grid") part=QuickBody;
        else if(name==L"FooterGrid") part=QuickFooter;
        else if(name==L"NotificationCenterTopBanner") part=NotificationHeader;
    } else if(name==L"ItemOpaquePlating" && element.try_as<wux::Controls::Border>()) part=NotificationCard;
    else if(name==L"CalendarHeader" && element.try_as<wux::Controls::StackPanel>()) part=CalendarHeader;
    else if(element.try_as<wux::Controls::CalendarViewDayItem>()) part=CalendarDay;
    else if((name==L"HorizontalDecreaseRect" || name==L"HorizontalTrackRect") &&
              element.try_as<wux::Shapes::Rectangle>()) part=QuickTrack;
    else if((name==L"ToggleButton" || name==L"SplitL2Button") && element.try_as<wux::Controls::Control>() &&
            winrt::get_class_name(element)==L"ControlCenter.PaginatedToggleButton") part=QuickTile;
    if(!part) return 0;
    auto parent=wux::Media::VisualTreeHelper::GetParent(element);
    for(int depth=0;parent && depth<40;++depth) {
        const auto type=winrt::get_class_name(parent);
        const bool quick=part==QuickRegion || part==QuickMediaRegion || IsQuickDetail(part);
        if((quick && type==L"ControlCenter.ControlCenterPage") ||
           (!quick && type==L"ActionCenter.NotificationCenterPage")) return part;
        parent=wux::Media::VisualTreeHelper::GetParent(parent);
    }
    return 0;
}

void ApplyQuickDetail(Target& target,const Paint& paint) {
    using Value=winrt::Windows::Foundation::IInspectable;
    using Grid=wux::Controls::Grid;
    const bool active=paint.material!=Material::System;
    const Brush accent=active?wux::Media::SolidColorBrush(Rgb(paint.accent)):Brush{nullptr};
    if(target.flyout==QuickTile) {
        SetProperty(target,target.geometry[0],wux::Controls::Control::CornerRadiusProperty(),
            active?winrt::box_value(wux::CornerRadius{15,15,15,15}):Value{nullptr});
    } else if(target.flyout==QuickTrack) {
        const bool fill=target.element.Name()==L"HorizontalDecreaseRect";
        const Brush track=active && !fill?wux::Media::SolidColorBrush(Rgb(paint.accent,83)):Brush{nullptr};
        SetProperty(target,target.geometry[0],Shape::FillProperty(),fill?accent:track);
        SetProperty(target,target.geometry[1],wux::FrameworkElement::HeightProperty(),active?winrt::box_value(6.0):Value{nullptr});
        SetProperty(target,target.geometry[2],wux::Shapes::Rectangle::RadiusXProperty(),active?winrt::box_value(3.0):Value{nullptr});
        SetProperty(target,target.geometry[3],wux::Shapes::Rectangle::RadiusYProperty(),active?winrt::box_value(3.0):Value{nullptr});
    } else if(target.flyout==QuickFooter) {
        const Brush band=active?wux::Media::SolidColorBrush(Rgb(paint.accent,24)):Brush{nullptr};
        SetProperty(target,target.geometry[0],wux::Controls::Panel::BackgroundProperty(),band);
        SetProperty(target,target.geometry[1],Grid::CornerRadiusProperty(),
            active?winrt::box_value(wux::CornerRadius{0,0,17,17}):Value{nullptr});
    }
}

void ApplyNotificationDetail(Target& target,const Paint& paint) {
    using Value=winrt::Windows::Foundation::IInspectable;
    using Border=wux::Controls::Border;
    using Grid=wux::Controls::Grid;
    const bool active=paint.material!=Material::System;
    const unsigned accent=paint.accent?paint.accent:0xcba9ff;
    const Brush line=active?wux::Media::SolidColorBrush(Rgb(accent,104)):Brush{nullptr};
    const Brush panel=active?wux::Media::SolidColorBrush(Rgb(accent,32)):Brush{nullptr};
    if(target.flyout==NotificationCard) {
        SetProperty(target,target.geometry[0],Border::CornerRadiusProperty(),
            active?winrt::box_value(wux::CornerRadius{13,13,13,13}):Value{nullptr});
        SetProperty(target,target.geometry[1],Border::BorderBrushProperty(),line);
        SetProperty(target,target.geometry[2],Border::BorderThicknessProperty(),
            active?winrt::box_value(wux::Thickness{2,1,1,1}):Value{nullptr});
        SetProperty(target,target.geometry[3],Border::BackgroundProperty(),panel);
        SetProperty(target,target.geometry[4],wux::FrameworkElement::MarginProperty(),
            active?winrt::box_value(wux::Thickness{4,3,4,3}):Value{nullptr});
    } else if(target.flyout==NotificationHeader) {
        SetProperty(target,target.geometry[0],wux::Controls::Panel::BackgroundProperty(),panel);
        SetProperty(target,target.geometry[1],Grid::BorderBrushProperty(),line);
        SetProperty(target,target.geometry[2],Grid::BorderThicknessProperty(),
            active?winrt::box_value(wux::Thickness{3,0,0,0}):Value{nullptr});
        SetProperty(target,target.geometry[3],Grid::CornerRadiusProperty(),
            active?winrt::box_value(wux::CornerRadius{9,9,9,9}):Value{nullptr});
        SetProperty(target,target.geometry[4],wux::FrameworkElement::MarginProperty(),
            active?winrt::box_value(wux::Thickness{12,10,12,6}):Value{nullptr});
    } else if(target.flyout==CalendarHeader) {
        using Stack=wux::Controls::StackPanel;
        SetProperty(target,target.geometry[0],wux::Controls::Panel::BackgroundProperty(),panel);
        SetProperty(target,target.geometry[1],Stack::BorderBrushProperty(),line);
        SetProperty(target,target.geometry[2],Stack::BorderThicknessProperty(),
            active?winrt::box_value(wux::Thickness{3,0,0,0}):Value{nullptr});
        SetProperty(target,target.geometry[3],Stack::CornerRadiusProperty(),
            active?winrt::box_value(wux::CornerRadius{9,9,9,9}):Value{nullptr});
        SetProperty(target,target.geometry[4],wux::FrameworkElement::MarginProperty(),
            active?winrt::box_value(wux::Thickness{9,6,9,7}):Value{nullptr});
    } else if(target.flyout==CalendarDay) {
        SetProperty(target,target.geometry[0],wux::Controls::Control::CornerRadiusProperty(),
            active?winrt::box_value(wux::CornerRadius{9,9,9,9}):Value{nullptr});
        SetProperty(target,target.geometry[1],wux::Controls::Control::FontWeightProperty(),
            active?winrt::box_value(winrt::Windows::UI::Text::FontWeights::SemiBold()):Value{nullptr});
    }
}

void ApplyFlyout(Target& target,const Paint& paint) {
    using Value=winrt::Windows::Foundation::IInspectable;
    using Grid=wux::Controls::Grid;
    Apply(target,paint);
    const bool active=paint.material!=Material::System;
    const double radius=paint.radius,x=paint.horizontal,y=paint.vertical,width=paint.border;
    SetProperty(target,target.geometry[0],Grid::CornerRadiusProperty(),
        active && paint.radius?winrt::box_value(wux::CornerRadius{radius,radius,radius,radius}):Value{nullptr});
    const Brush stroke=active && paint.border?wux::Media::SolidColorBrush(Rgb(paint.borderColor)):Brush{nullptr};
    SetProperty(target,target.geometry[1],Grid::BorderBrushProperty(),stroke);
    SetProperty(target,target.geometry[2],Grid::BorderThicknessProperty(),
        stroke?winrt::box_value(wux::Thickness{width,width,width,width}):Value{nullptr});
    SetProperty(target,target.geometry[3],Grid::PaddingProperty(),
        active && (x || y)?winrt::box_value(wux::Thickness{x,y,x,y}):Value{nullptr});
}
