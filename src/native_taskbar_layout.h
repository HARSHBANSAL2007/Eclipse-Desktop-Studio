// Changes the existing TaskbarFrame and its content in the same XAML tree as BackgroundFill.
struct NativeTaskbarGeometry : std::enable_shared_from_this<NativeTaskbarGeometry> {
    using Element=wux::FrameworkElement;
    using Value=winrt::Windows::Foundation::IInspectable;
    using Tree=wux::Media::VisualTreeHelper;
    using Grid=wux::Controls::Grid;

    explicit NativeTaskbarGeometry(const Element& background):background_(background) {}

    void Set(const NativeTaskbarLayout& options,unsigned padding,unsigned gap,HWND host) {
        host_=host;
        auto effective=options;
        if(!options.customInsets) {
            effective.padding=static_cast<int>(padding);
            effective.gap=static_cast<int>(gap);
        }
        const bool changed=options_!=effective;
        options_=effective;
        const bool active=options_.mode || options_.height || options_.appWidth || options_.traySize ||
            options_.traySpacing || options_.padding || options_.gap;
        if(!active) {Stop();return;}
        if(!frame_ && !Discover()) return;
        if(!layout_.value) {
            layout_=frame_.LayoutUpdated([weak=weak_from_this()](auto&&,auto&&) noexcept {
                try {if(const auto state=weak.lock()) state->Update(false);} catch(...) {}
            });
            Update(true);
        } else Update(changed);
    }

    void Stop() {
        if(layout_.value && frame_) frame_.LayoutUpdated(layout_);
        layout_={};
        Restore(layers_);
        Restore(controls_);
        signature_={};
        nonAppWidth_=0;
        frame_=repeater_=tray_=nullptr;
        root_=nullptr;
        support_=0;
    }

    LONG Support() const {return support_;}

    void ContentChanged() {
        if(queued_ || !frame_) return;
        queued_=true;
        try {
            frame_.Dispatcher().RunAsync(winrt::Windows::UI::Core::CoreDispatcherPriority::Low,[weak=weak_from_this()] {
                if(const auto state=weak.lock()) {
                    state->queued_=false;
                    if(state->frame_) state->Update(false);
                }
            });
        } catch(...) {queued_=false;}
    }

private:
    struct Override {
        Element element;
        wux::DependencyProperty property;
        Value original;
        std::function<bool(const Value&)> owns;
    };

    static void Restore(std::vector<Override>& changes) {
        for(auto it=changes.rbegin();it!=changes.rend();++it) {
            try {
                if(!it->owns(it->element.ReadLocalValue(it->property))) continue;
                if(it->original==wux::DependencyProperty::UnsetValue()) it->element.ClearValue(it->property);
                else it->element.SetValue(it->property,it->original);
            } catch(...) {}
        }
        changes.clear();
    }

    template<typename T>
    static void SetLocal(std::vector<Override>& changes,const Element& element,const wux::DependencyProperty& property,T value) {
        const auto local=element.ReadLocalValue(property);
        const auto found=std::find_if(changes.begin(),changes.end(),[&](const auto& entry){return entry.element==element && entry.property==property;});
        const auto current=local.try_as<winrt::Windows::Foundation::IReference<T>>();
        if(found==changes.end() && local!=wux::DependencyProperty::UnsetValue() && !current) return;
        if(current && current.Value()==value) return;
        const auto owns=[value](const Value& prior){
            const auto typed=prior.try_as<winrt::Windows::Foundation::IReference<T>>();
            return typed && typed.Value()==value;
        };
        if(found==changes.end()) changes.push_back({element,property,local,owns});
        else {
            if(!found->owns(local)) found->original=local;
            found->owns=owns;
        }
        element.SetValue(property,winrt::box_value(value));
    }

    template<typename Visit>
    static void Walk(const Element& element,int depth,int& budget,Visit& visit) {
        if(!element || depth>=20 || budget--<=0) return;
        if(!visit(element)) return;
        const auto count=Tree::GetChildrenCount(element);
        for(int i=0;i<count && budget>0;++i) Walk(Tree::GetChild(element,i).try_as<Element>(),depth+1,budget,visit);
    }

    bool Discover() {
        auto parent=Tree::GetParent(background_).try_as<Element>();
        for(int i=0;parent && i<12;++i) {
            if(parent.Name()==L"RootGrid" && !root_) root_=parent.try_as<Grid>();
            if(winrt::get_class_name(parent)==L"Taskbar.TaskbarFrame") {frame_=parent;break;}
            parent=Tree::GetParent(parent).try_as<Element>();
        }
        if(!frame_ || !root_) {frame_=nullptr;root_=nullptr;return false;}
        FindContent();
        return true;
    }

    void FindContent() {
        repeater_=tray_=nullptr;
        auto find=[&](const Element& element) {
            if(element.Name()==L"TaskbarFrameRepeater") repeater_=element;
            if(winrt::get_class_name(element)==L"SystemTray.SystemTrayFrame") {tray_=element;return false;}
            return !(repeater_ && tray_);
        };
        int budget=600;
        Walk(root_,0,budget,find);
    }

    double AccessibleAppWidth() const {
        using Peer=wux::Automation::Peers::FrameworkElementAutomationPeer;
        try {
            auto framePeer=Peer::FromElement(frame_);
            if(!framePeer) framePeer=Peer::CreatePeerForElement(frame_);
            if(!framePeer) return 0;
            const auto items=framePeer.GetChildren();
            if(!items) return 0;
            double physical=0;
            for(const auto& item:items) {
                const auto id=item.GetAutomationId();
                if(std::wstring_view(id).starts_with(L"Appid:") && !item.IsOffscreen())
                    physical+=item.GetBoundingRectangle().Width;
            }
            const auto actual=frame_.ActualWidth();
            const auto peerWidth=framePeer.GetBoundingRectangle().Width;
            return actual>0 && peerWidth>0?physical*actual/peerWidth:0;
        } catch(...) {return 0;}
    }

    double NaturalWidth(double hostWidth) {
        if(!repeater_) return hostWidth;
        double width=0, appWidths=0;
        const auto finiteWidth=[](const Element& visual) {
            if(!visual || visual.Visibility()!=wux::Visibility::Visible || visual.ActualWidth()<=0) return 0.0;
            const auto margin=visual.Margin();
            return visual.ActualWidth()+std::max(0.0,margin.Left+margin.Right);
        };
        const auto count=Tree::GetChildrenCount(repeater_);
        for(int i=0;i<count;++i) {
            const auto child=Tree::GetChild(repeater_,i).try_as<Element>();
            const auto extent=finiteWidth(child);
            if(!extent) continue;
            double apps=0,tray=0;
            int budget=220;
            auto measure=[&](const Element& element) {
                if(element.Visibility()!=wux::Visibility::Visible) return false;
                if(element==tray_) {tray=finiteWidth(element);return false;}
                if(winrt::get_class_name(element)==L"Taskbar.TaskListButton") {
                    apps+=finiteWidth(element);
                    return false;
                }
                return true;
            };
            Walk(child,0,budget,measure);
            appWidths+=apps;
            if(apps>0 || tray>0) width+=apps+tray;
            else if(extent<hostWidth*.25) width+=extent;
        }
        // Leave room for native overflow and for the ends of the rounded outline.
        const auto buttons=appWidths>30?appWidths:AccessibleAppWidth();
        if(buttons<=30) return hostWidth;
        // The tray extension can include surplus space allocated by the frame repeater.
        // When the app strip grows, that surplus shrinks by the same amount. Separate
        // the two measurements so flex space cannot cancel an added app button.
        const double chrome=std::max(0.0,width-appWidths);
        if(!nonAppWidth_ || hostWidth!=signature_[0]) nonAppWidth_=chrome;
        return std::max(chrome,nonAppWidth_)+buttons+2*std::max(8,options_.padding)+24;
    }

    void ApplyControls() {
        if(!options_.appWidth && !options_.traySize && !options_.traySpacing) return;
        int budget=900;
        auto apps=[&](const Element& element) {
            if(options_.appWidth && winrt::get_class_name(element)==L"Taskbar.TaskListButton") {
                const auto width=static_cast<double>(std::max(30,options_.appWidth));
                SetLocal(controls_,element,Element::MinWidthProperty(),width);
                SetLocal(controls_,element,Element::WidthProperty(),width);
                support_|=2;
                return false;
            }
            return true;
        };
        if(options_.appWidth) Walk(repeater_,0,budget,apps);
        if(!tray_ || (!options_.traySize && !options_.traySpacing)) return;
        auto icons=[&](const Element& element) {
            const auto name=winrt::get_class_name(element);
            const bool icon=name==L"SystemTray.NotifyIconView" || name==L"SystemTray.ChevronIconView" || name==L"SystemTray.IconView";
            if(icon && options_.traySpacing) {
                auto margin=element.Margin();
                margin.Left=margin.Right=static_cast<double>(options_.traySpacing)/2;
                SetLocal(controls_,element,Element::MarginProperty(),margin);
                support_|=4;
            }
            if(options_.traySize && (element.try_as<wux::Controls::Image>() || element.try_as<wux::Controls::FontIcon>())) {
                const auto size=static_cast<double>(std::clamp(options_.traySize,12,32));
                SetLocal(controls_,element,Element::WidthProperty(),size);
                SetLocal(controls_,element,Element::HeightProperty(),size);
                support_|=4;
            }
            return true;
        };
        budget=650;
        Walk(tray_,0,budget,icons);
    }

    void Update(bool force) {
        if(updating_) return;
        updating_=true;
        struct Guard {bool& flag;~Guard(){flag=false;}} guard{updating_};
        const auto xaml=frame_.XamlRoot();
        if(!xaml) return;
        double hostWidth=xaml.Size().Width,hostHeight=xaml.Size().Height;
        RECT bounds{};
        const auto dpi=host_?GetDpiForWindow(host_):0;
        if(dpi && GetWindowRect(host_,&bounds)) {
            hostWidth=(bounds.right-bounds.left)*96.0/dpi;
            hostHeight=(bounds.bottom-bounds.top)*96.0/dpi;
        }
        if(hostWidth<120 || hostHeight<24 || hostHeight>120) return;
        if(!repeater_ || !tray_) FindContent();
        if(!repeater_) return;
        const auto children=Tree::GetChildrenCount(repeater_);
        const auto natural=NaturalWidth(hostWidth);
        const std::array<double,5> signature{hostWidth,hostHeight,natural,tray_?tray_.ActualWidth():0,static_cast<double>(children)};
        if(!force && signature==signature_) return;
        const bool childrenChanged=signature_[4]!=signature[4] || signature_[2]!=signature[2];
        signature_=signature;
        if(force) {Restore(layers_);support_=0;}
        if(force || childrenChanged) Restore(controls_);
        if(force || childrenChanged) ApplyControls();

        // A tray hosted beside the frame has an independent layout. Keep the full native footprint there.
        const bool canNarrow=static_cast<bool>(tray_);
        const double request=options_.mode==1?std::max(static_cast<double>(options_.width),natural):natural;
        const double width=canNarrow && options_.mode?std::clamp(std::ceil(request),std::min(160.0,hostWidth),hostWidth):hostWidth;
        const bool narrow=width<hostWidth-2;
        if(narrow || (support_&1)) {
            constexpr wux::HorizontalAlignment alignment[]{wux::HorizontalAlignment::Left,wux::HorizontalAlignment::Center,wux::HorizontalAlignment::Right};
            for(const auto& item:{frame_,Element(root_)}) {
                SetLocal(layers_,item,Element::MinWidthProperty(),width);
                SetLocal(layers_,item,Element::MaxWidthProperty(),width);
                SetLocal(layers_,item,Element::WidthProperty(),width);
                SetLocal(layers_,item,Element::HorizontalAlignmentProperty(),alignment[options_.alignment]);
            }
            support_|=1;
        }

        if(tray_ && (options_.gap || options_.height)) {
            const double minimum=std::min(40.0,hostHeight);
            const double gap=std::min(static_cast<double>(options_.gap),hostHeight-minimum);
            const double requestedHeight=options_.height?static_cast<double>(options_.height):hostHeight-gap;
            const double height=std::clamp(requestedHeight,minimum,hostHeight-gap);
            SetLocal(layers_,root_,Element::HeightProperty(),height);
            SetLocal(layers_,root_,Element::VerticalAlignmentProperty(),wux::VerticalAlignment::Bottom);
            SetLocal(layers_,root_,Element::MarginProperty(),wux::Thickness{0,0,0,gap});
            SetLocal(layers_,repeater_,Element::VerticalAlignmentProperty(),wux::VerticalAlignment::Center);
            support_|=8;
        }
        if(options_.padding && tray_) {
            const auto pad=std::clamp((width-natural)/2+static_cast<double>(options_.padding),0.0,static_cast<double>(options_.padding));
            SetLocal(layers_,repeater_,Element::MarginProperty(),wux::Thickness{pad,0,pad,0});
        }
    }

    Element background_,frame_{nullptr},repeater_{nullptr},tray_{nullptr};
    Grid root_{nullptr};
    winrt::event_token layout_{};
    NativeTaskbarLayout options_;
    std::vector<Override> layers_,controls_;
    std::array<double,5> signature_{};
    double nonAppWidth_=0;
    LONG support_=0;
    HWND host_=nullptr;
    bool updating_=false,queued_=false;
};
