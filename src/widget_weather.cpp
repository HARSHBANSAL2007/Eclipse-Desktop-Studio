#include "widget_weather.h"
#include <windows.h>
#include <winhttp.h>
#include <charconv>
#include <cmath>
#include <sstream>

namespace {
struct HttpClose {void operator()(void* value) const {if(value) WinHttpCloseHandle(value);}};
using Http=std::unique_ptr<void,HttpClose>;

bool Coordinates(std::wstring_view value,double& latitude,double& longitude) {
    if(value.empty() || value.size()>44 || value.find_first_not_of(L"0123456789+-. ,")!=value.npos) return false;
    const auto separator=value.find(L',');
    if(separator==value.npos) return false;
    std::wistringstream input{std::wstring(value)};
    input.imbue(std::locale::classic());
    wchar_t comma=0;
    if(!(input>>latitude>>comma>>longitude) || comma!=L',') return false;
    input>>std::ws;
    return input.eof() && std::isfinite(latitude) && std::isfinite(longitude) &&
        std::abs(latitude)<=90 && std::abs(longitude)<=180;
}

std::string Download(double latitude,double longitude) {
    std::wostringstream address;
    address.imbue(std::locale::classic());
    address<<L"/v1/forecast?latitude="<<latitude<<L"&longitude="<<longitude<<L"&current=temperature_2m,weather_code";
    const Http session(WinHttpOpen(L"Eclipse Widgets/1.0",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0));
    if(!session || !WinHttpSetTimeouts(session.get(),3000,4000,3000,4000)) return {};
    const Http connection(WinHttpConnect(session.get(),L"api.open-meteo.com",INTERNET_DEFAULT_HTTPS_PORT,0));
    if(!connection) return {};
    const Http request(WinHttpOpenRequest(connection.get(),L"GET",address.str().c_str(),nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_SECURE));
    if(!request) return {};
    DWORD redirect=WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    if(!WinHttpSetOption(request.get(),WINHTTP_OPTION_REDIRECT_POLICY,&redirect,sizeof(redirect)) ||
       !WinHttpSendRequest(request.get(),WINHTTP_NO_ADDITIONAL_HEADERS,0,WINHTTP_NO_REQUEST_DATA,0,0,0) ||
       !WinHttpReceiveResponse(request.get(),nullptr)) return {};
    DWORD status=0,size=sizeof(status);
    if(!WinHttpQueryHeaders(request.get(),WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX,&status,&size,WINHTTP_NO_HEADER_INDEX) || status!=200) return {};
    std::string data;
    char buffer[2048]{};
    for(DWORD bytes=0;data.size()<16384;){
        if(!WinHttpReadData(request.get(),buffer,sizeof(buffer),&bytes)) return {};
        if(!bytes) return data;
        data.append(buffer,bytes);
    }
    return {};
}

bool Field(std::string_view object,std::string_view key,double& value) {
    const auto first=object.find(key);
    if(first==object.npos) return false;
    const auto colon=object.find(':',first+key.size());
    if(colon==object.npos) return false;
    auto rest=object.substr(colon+1);
    const auto start=rest.find_first_not_of(" \r\n\t");
    if(start==rest.npos) return false;
    rest.remove_prefix(start);
    const auto parsed=std::from_chars(rest.data(),rest.data()+rest.size(),value);
    return parsed.ec==std::errc{} && std::isfinite(value);
}

void ReadWeather(WidgetWeather& weather,double latitude,double longitude) {
    const auto data=Download(latitude,longitude);
    const auto current=data.find("\"current\"");
    if(current==data.npos) return;
    const auto open=data.find('{',current),close=data.find('}',open);
    if(open==data.npos || close==data.npos) return;
    const std::string_view object(data.data()+open,close-open);
    double temp=0,code=0;
    if(!Field(object,"\"temperature_2m\"",temp) || !Field(object,"\"weather_code\"",code) ||
       temp<-100 || temp>90 || code<0 || code>99) return;
    weather.temperature=std::to_wstring(static_cast<int>(std::lround(temp)))+L" \u00b0C";
    const auto condition=code==0?L"Clear":code<=3?L"Cloudy":code<=48?L"Fog":code<=57?L"Drizzle":
        code<=67?L"Rain":code<=77?L"Snow":code<=82?L"Showers":code<=86?L"Snow showers":L"Thunderstorms";
    weather.description=std::wstring(condition)+L"  \u00b7  Open-Meteo";
}
}

bool WidgetWeather::ValidLocation(std::wstring_view location) {
    double latitude=0,longitude=0;
    return Coordinates(location,latitude,longitude);
}

std::shared_ptr<WidgetWeather> WidgetWeather::Fetch(std::wstring_view location) {
    struct Request {std::shared_ptr<WidgetWeather> weather;double latitude=0,longitude=0;};
    auto request=std::make_unique<Request>();
    if(!Coordinates(location,request->latitude,request->longitude)) return {};
    auto result=std::make_shared<WidgetWeather>();
    request->weather=result;
    if(!TrySubmitThreadpoolCallback([](PTP_CALLBACK_INSTANCE,void* context){
        const std::unique_ptr<Request> job(static_cast<Request*>(context));
        try {ReadWeather(*job->weather,job->latitude,job->longitude);} catch(...) {}
        job->weather->ready.store(true);
    },request.get(),nullptr)) return {};
    request.release();
    return result;
}
