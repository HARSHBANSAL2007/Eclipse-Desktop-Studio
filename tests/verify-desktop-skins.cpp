#include "../src/widgets.h"

#include <fstream>
#include <iostream>

int wmain(int argc,wchar_t** argv) {
    if(argc!=3) return 1;
    const std::filesystem::path root(argv[1]),image(argv[2]);
    const auto skinFolder=root/L"skins-fixture";
    const auto resource=skinFolder/L"@Resources";
    const auto fixture=skinFolder/L"Clock"/L"Example.ini";
    std::filesystem::create_directories(resource);
    std::filesystem::create_directories(fixture.parent_path());
    std::filesystem::copy_file(image,resource/L"badge.png",std::filesystem::copy_options::overwrite_existing);
    {
        std::ofstream file(fixture,std::ios::binary);
        file<<"\xef\xbb\xbf[Rainmeter]\r\n@Include=missing.inc\r\n"
              "[Variables]\r\nInk=200,210,250,255\r\nBadge=badge.png\r\n"
              "[Style]\r\nFontColor=#Ink#\r\nFontFace=Segoe UI\r\nFontSize=30\r\n"
              "[Time]\r\nMeasure=Time\r\nFormat=%H:%M:%S\r\n"
              "[Cpu]\r\nMeasure=CPU\r\n"
              "[Clock]\r\nMeter=String\r\nMeterStyle=Style\r\nMeasureName=Time\r\nX=10\r\nY=8\r\nW=220\r\nH=60\r\n"
              "[Load]\r\nMeter=Bar\r\nMeasureName=CPU\r\nBarOrientation=Horizontal\r\nX=0r\r\nY=4R\r\nW=220\r\nH=12\r\n"
              "[Badge]\r\nMeter=Image\r\nImageName=#@##Badge#\r\nX=15R\r\nY=0r\r\nW=36\r\nH=36\r\n"
              "[Caption]\r\nMeter=String\r\nText=LOCAL ONLY\r\nLeftMouseUpAction=[\"ignored.exe\"]\r\nY=8R\r\n"
              "[Plugin]\r\nMeasure=Plugin\r\nPlugin=Process\r\n[Unsupported]\r\nMeter=String\r\nMeasureName=Plugin\r\n"
              "[RemoteImage]\r\nMeter=Image\r\nImageName=https://example.com/badge.png\r\n";
    }
    RainmeterImport converted;
    if(!ImportRainmeterSkin(fixture,converted) || converted.skipped!=2 || !converted.ignoredOptions ||
       converted.skin.elements.size()!=4 || converted.skin.plate!=WidgetPlate::Transparent || !converted.skin.through) return 2;
    const auto& clock=converted.skin.elements[0];
    const auto& bar=converted.skin.elements[1];
    if(clock.format!=L"HH:mm:ss" || clock.size!=40 || clock.color!=0xc8d2fa || clock.weight!=400 ||
       bar.x!=10 || bar.y!=72 || bar.kind!=WidgetPart::Cpu || bar.readout!=WidgetReadout::Bar ||
       converted.skin.elements[2].content.empty() || converted.skin.elements[3].kind!=WidgetPart::Text) return 3;
    const auto file=root/L"Converted.eclskin";
    if(!ExportDesktopSkin(file,converted.skin)) return 4;
    WidgetItem imported;
    if(!ImportDesktopSkin(file,root/L"assets",imported) || imported.elements.size()!=4 ||
       imported.elements[0].format!=clock.format || imported.elements[1].readout!=bar.readout ||
       !std::filesystem::is_regular_file(imported.elements[2].content) ||
       std::filesystem::file_size(imported.elements[2].content)!=std::filesystem::file_size(image)) return 5;
    {
        std::ofstream corrupt(file,std::ios::binary|std::ios::app);
        corrupt<<"unexpected bytes";
    }
    if(ImportDesktopSkin(file,root/L"assets",imported) || imported.elements.size()!=4) return 6;
    if(!SaveWidgetFile(root/L"converted.eclwidget",{true,true,2,{imported}})) return 9;
    auto horizon=MakeDesktopSkin(0);
    if(horizon.elements.size()!=2 || horizon.elements[0].format!=L"HH:mm" || MakeDesktopSkin(1).elements.size()!=9) return 7;
    const auto layout=root/L"horizon.eclwidget";
    WidgetDocument persisted;
    if(!SaveWidgetFile(layout,{true,true,2,{horizon}}) || !LoadWidgetFile(layout,persisted) ||
       persisted.items[0].elements[0].weight!=300 || persisted.items[0].elements[0].format!=L"HH:mm") return 8;
    std::cout<<"PASS Rainmeter conversion, relative meters, local images, skipped actions and plugins, packaged assets, parser rejection and settings round trip\n";
}
