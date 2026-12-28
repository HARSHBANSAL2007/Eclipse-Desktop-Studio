struct QuickPanelLayout : std::enable_shared_from_this<QuickPanelLayout> {
    using Grid=wux::Controls::Grid;
    using Button=wux::Controls::Button;
    using Stack=wux::Controls::StackPanel;
    using Text=wux::Controls::TextBlock;
    enum class Tab { System, Audio, Performance, Eclipse };

    explicit QuickPanelLayout(const Grid& grid):host(grid) {}

    void Mount() {
        const auto grid=host.get();
        if(!grid) return;
        headingBox.Height(29);
        headingBox.BorderThickness({3,0,0,0});
        headingBox.Padding({8,0,0,0});
        Text heading;
        heading.Text(L"Control Centre");
        heading.FontSize(19);
        heading.FontWeight(winrt::Windows::UI::Text::FontWeights::SemiBold());
        heading.VerticalAlignment(wux::VerticalAlignment::Center);
        headingBox.Child(heading);
        Grid top;
        top.Children().Append(headingBox);
        expand.HorizontalAlignment(wux::HorizontalAlignment::Right);
        expand.Click([weak=weak_from_this()](auto&&,auto&&) {if(const auto self=weak.lock()) self->Expand();});
        top.Children().Append(expand);
        root.Name(L"EclipseQuickPanelTabs");
        root.Orientation(wux::Controls::Orientation::Vertical);
        root.Spacing(5);
        root.VerticalAlignment(wux::VerticalAlignment::Top);
        root.Children().Append(top);
        Grid navigation;
        constexpr const wchar_t* names[]{L"System",L"Audio",L"Performance",L"Eclipse"};
        for(int i=0;i<static_cast<int>(std::size(names));++i) {
            wux::Controls::ColumnDefinition column;
            column.Width({i==2?1.28:1.0,wux::GridUnitType::Star});
            navigation.ColumnDefinitions().Append(column);
            auto& button=tabs[i];
            StyleButton(button,names[i]);
            button.HorizontalAlignment(wux::HorizontalAlignment::Stretch);
            button.Margin({0,0,i==3?0.0:4.0,0});
            button.Click([weak=weak_from_this(),i](auto&&,auto&&) {
                if(const auto self=weak.lock()) self->Select(static_cast<Tab>(i));
            });
            Grid::SetColumn(button,i);
            navigation.Children().Append(button);
        }
        root.Children().Append(navigation);
        content.MaxHeight(142);
        content.VerticalScrollBarVisibility(wux::Controls::ScrollBarVisibility::Auto);
        content.VerticalScrollMode(wux::Controls::ScrollMode::Auto);
        content.HorizontalScrollMode(wux::Controls::ScrollMode::Disabled);
        rows.Spacing(4);
        content.Content(rows);
        root.Children().Append(content);
        grid.Children().Append(root);
        Select(Tab::System);
    }

    void SetAppearance(unsigned color,LONG modules) {
        accent=color;
        const bool changed=moduleState!=modules;
        moduleState=modules;
        headingBox.BorderBrush(wux::Media::SolidColorBrush(Rgb(color)));
        UpdateTabs();
        if(changed && selected==Tab::Eclipse) UpdateModuleLabels();
    }

    void Remove() {
        StopPerformance();
        audio.reset();
        RestoreOrder();
        if(const auto grid=host.get()) {
            std::uint32_t index=0;
            const auto children=grid.Children();
            if(children.IndexOf(root,index)) children.RemoveAt(index);
        }
    }

    std::function<void(double)> spacing;
    std::function<void(PanelAction)> command;

private:
    static void StyleButton(const Button& button,const winrt::hstring& label) {
        button.Content(winrt::box_value(label));
        button.FontSize(12);
        button.CornerRadius({8,8,8,8});
        button.Padding({6,3,6,3});
        button.MinHeight(26);
    }

    static Text Label(std::wstring_view label) {
        Text result;
        result.Text(winrt::hstring(label));
        result.FontSize(13);
        result.TextTrimming(wux::TextTrimming::CharacterEllipsis);
        return result;
    }

    void UpdateTabs() {
        for(size_t i=0;i<tabs.size();++i) {
            auto& button=tabs[i];
            const bool active=i==static_cast<size_t>(selected);
            button.Background(wux::Media::SolidColorBrush(Rgb(accent,active?90:24)));
            wux::Automation::AutomationProperties::SetItemStatus(button,active?L"Selected":L"");
        }
    }

    void Select(Tab tab) {
        StopPerformance();
        audio.reset();
        selected=tab;
        rows.Children().Clear();
        moduleButtons.clear();
        UpdateTabs();
        const bool showBody=tab!=Tab::System || expanded;
        content.Visibility(showBody?wux::Visibility::Visible:wux::Visibility::Collapsed);
        const double extra=tab==Tab::System?(expanded?32.0:0.0):tab==Tab::Performance?62.0:150.0;
        const double pad=68.0+extra;
        spacing(pad);
        root.Margin({16,8-pad,16,0});
        ArrangeSystem(tab==Tab::System && expanded);
        StyleButton(expand,expanded?L"Compact":L"Expand");
        expand.Visibility(tab==Tab::System?wux::Visibility::Visible:wux::Visibility::Collapsed);
        if(tab==Tab::System && expanded) {
            SYSTEM_POWER_STATUS power{};
            auto battery=std::wstring(L"Battery status unavailable");
            if(GetSystemPowerStatus(&power)) {
                if(power.BatteryFlag!=255 && (power.BatteryFlag&128)) battery=L"No battery";
                else if(power.BatteryLifePercent<=100) battery=L"Battery  "+std::to_wstring(power.BatteryLifePercent)+L"%";
                if(power.ACLineStatus==1) battery+=L"  ·  Plugged in";
            }
            rows.Children().Append(Label(battery));
        } else if(tab==Tab::Audio) ShowAudio();
        else if(tab==Tab::Performance) ShowPerformance();
        else if(tab==Tab::Eclipse) ShowModules();
    }

    void Expand() {
        expanded=!expanded;
        Select(Tab::System);
    }

    void RestoreOrder() {
        if(!sliders || !tiles) return;
        const auto row=Grid::RowProperty();
        const auto restore=[&](const wux::FrameworkElement& element,const winrt::Windows::Foundation::IInspectable& original) {
            if(original==wux::DependencyProperty::UnsetValue()) element.ClearValue(row);
            else element.SetValue(row,original);
        };
        restore(sliders,sliderRow);
        restore(tiles,tileRow);
        firstRow.Height(firstHeight);
        secondRow.Height(secondHeight);
        sliders=nullptr;
        tiles=nullptr;
        sliderRow=nullptr;
        tileRow=nullptr;
        firstRow=nullptr;
        secondRow=nullptr;
    }

    void ArrangeSystem(bool expandedSystem) {
        RestoreOrder();
        const auto grid=host.get();
        if(!grid || !expandedSystem) return;
        wux::FrameworkElement nativeSliders{nullptr},nativeTiles{nullptr};
        for(const auto& node:grid.Children()) {
            const auto child=node.try_as<wux::FrameworkElement>();
            if(!child || !child.try_as<wux::Controls::ContentControl>()) continue;
            if(child.Name()==L"SlidersGroup") nativeSliders=child;
            else if(child.Name()==L"TogglesGroup") nativeTiles=child;
        }
        if(!nativeSliders || !nativeTiles || Grid::GetRowSpan(nativeSliders)!=1 || Grid::GetRowSpan(nativeTiles)!=1) return;
        const auto first=Grid::GetRow(nativeTiles),second=Grid::GetRow(nativeSliders);
        const auto definitions=grid.RowDefinitions();
        if(first<0 || first>=second || static_cast<size_t>(second)>=definitions.Size()) return;
        for(const auto& node:grid.Children()) {
            const auto child=node.try_as<wux::FrameworkElement>();
            if(!child || child==root || child==nativeSliders || child==nativeTiles) continue;
            const auto row=Grid::GetRow(child),end=row+Grid::GetRowSpan(child);
            if((row<=first && first<end) || (row<=second && second<end)) return;
        }
        sliders=nativeSliders;
        tiles=nativeTiles;
        firstRow=definitions.GetAt(first);
        secondRow=definitions.GetAt(second);
        firstHeight=firstRow.Height();
        secondHeight=secondRow.Height();
        const auto row=Grid::RowProperty();
        sliderRow=sliders.ReadLocalValue(row);
        tileRow=tiles.ReadLocalValue(row);
        Grid::SetRow(sliders,first);
        Grid::SetRow(tiles,second);
        firstRow.Height(secondHeight);
        secondRow.Height(firstHeight);
    }

    void ShowAudio() {
        audio=std::make_unique<ControlAudio>();
        audio->Refresh(true,false);
        const auto& apps=audio->Apps();
        rows.Children().Append(Label(apps.empty()?L"No app audio sessions on the default output":L"Application audio · default output"));
        const auto weak=weak_from_this();
        for(const auto& app:apps) {
            if(app.level.volume<0) continue;
            Stack row;
            Text name=Label(app.name);
            row.Children().Append(name);
            Grid controls;
            wux::Controls::Slider slider;
            slider.Minimum(0);
            slider.Maximum(100);
            slider.Value(app.level.volume);
            slider.Margin({0,0,78,0});
            wux::Automation::AutomationProperties::SetName(slider,app.name+L" volume");
            slider.ValueChanged([weak,id=app.id](auto&&,const wux::Controls::Primitives::RangeBaseValueChangedEventArgs& e) {
                if(const auto self=weak.lock();self && self->audio) self->audio->SetApp(id,static_cast<int>(e.NewValue()),false);
            });
            controls.Children().Append(slider);
            Button mute;
            StyleButton(mute,app.level.muted?L"Unmute":L"Mute");
            mute.HorizontalAlignment(wux::HorizontalAlignment::Right);
            wux::Automation::AutomationProperties::SetName(mute,app.name+L" mute");
            mute.Click([weak,id=app.id,muted=app.level.muted](const winrt::Windows::Foundation::IInspectable& sender,auto&&) mutable {
                if(const auto self=weak.lock();self && self->audio && self->audio->SetApp(id,-1,!muted)) {
                    muted=!muted;
                    sender.as<Button>().Content(winrt::box_value(winrt::hstring(muted?L"Unmute":L"Mute")));
                }
            });
            controls.Children().Append(mute);
            row.Children().Append(controls);
            rows.Children().Append(row);
        }
    }

    void StopPerformance() {
        if(timer) {timer.Stop();timer.Tick(tick);timer=nullptr;}
        if(performance) performance.reset();
    }

    void ShowPerformance() {
        auto reading=Label(L"Sampling CPU and memory…");
        rows.Children().Append(reading);
        Button refresh;
        StyleButton(refresh,L"Refresh performance");
        refresh.Click([weak=weak_from_this(),reading](auto&&,auto&&) {
            if(const auto self=weak.lock()) self->SamplePerformance(reading);
        });
        rows.Children().Append(refresh);
        SamplePerformance(reading);
    }

    void SamplePerformance(const Text& reading) {
        StopPerformance();
        performance=std::make_unique<ControlMonitor>();
        performance->Start();
        reading.Text(L"Sampling CPU and memory…");
        timer=wux::DispatcherTimer{};
        timer.Interval(std::chrono::milliseconds(850));
        tick=timer.Tick([weak=weak_from_this(),reading](auto&&,auto&&) {
            const auto self=weak.lock();
            if(!self || !self->performance) return;
            self->performance->Sample();
            const auto& sample=self->performance->Read();
            const auto percentage=[](double value) {
                return value<0?std::wstring(L"Unavailable"):std::to_wstring(static_cast<int>(value+0.5))+L"%";
            };
            reading.Text(L"CPU  "+percentage(sample.cpu)+L"     Memory  "+percentage(sample.ram));
            self->StopPerformance();
        });
        timer.Start();
    }

    void ShowModules() {
        const auto actionButton=[&](const wchar_t* name,PanelAction action) {
            Button button;
            StyleButton(button,name);
            button.Click([weak=weak_from_this(),action](auto&&,auto&&) {
                if(const auto self=weak.lock();self && self->command) self->command(action);
            });
            return button;
        };
        moduleButtons.push_back(actionButton(L"Island",PanelAction::Island));
        moduleButtons.push_back(actionButton(L"Lyrics",PanelAction::Lyrics));
        moduleButtons.push_back(actionButton(L"Desktop clock",PanelAction::Clock));
        moduleButtons.push_back(actionButton(L"Atmosphere",PanelAction::Atmosphere));
        for(int i=0;i<2;++i) {
            Grid line;
            for(int j=0;j<2;++j) {
                wux::Controls::ColumnDefinition column;
                column.Width({1,wux::GridUnitType::Star});
                line.ColumnDefinitions().Append(column);
                const auto& button=moduleButtons[i*2+j];
                button.HorizontalAlignment(wux::HorizontalAlignment::Stretch);
                button.Margin({0,0,j?0.0:4.0,0});
                Grid::SetColumn(button,j);
                line.Children().Append(button);
            }
            rows.Children().Append(line);
        }
        rows.Children().Append(actionButton(L"Open Eclipse settings",PanelAction::Settings));
        UpdateModuleLabels();
    }

    void UpdateModuleLabels() {
        constexpr const wchar_t* names[]{L"Island",L"Lyrics",L"Desktop clock",L"Atmosphere"};
        for(size_t i=0;i<moduleButtons.size();++i) {
            const auto label=std::wstring(names[i])+((moduleState&(1L<<i))?L" · On":L" · Off");
            moduleButtons[i].Content(winrt::box_value(winrt::hstring(label)));
        }
    }

    winrt::weak_ref<Grid> host;
    Stack root,rows;
    wux::Controls::Border headingBox;
    wux::Controls::ScrollViewer content;
    Button expand;
    std::array<Button,4> tabs;
    std::vector<Button> moduleButtons;
    Tab selected=Tab::System;
    bool expanded=false;
    unsigned accent=0;
    LONG moduleState=0;
    std::unique_ptr<ControlAudio> audio;
    std::unique_ptr<ControlMonitor> performance;
    wux::DispatcherTimer timer{nullptr};
    winrt::event_token tick{};
    wux::FrameworkElement sliders{nullptr},tiles{nullptr};
    winrt::Windows::Foundation::IInspectable sliderRow{nullptr},tileRow{nullptr};
    wux::Controls::RowDefinition firstRow{nullptr},secondRow{nullptr};
    wux::GridLength firstHeight{},secondHeight{};
};
