#include "shell_search.h"
#include <windows.h>
#include <searchapi.h>
#include <oleauto.h>
#include <wrl/client.h>
#include <array>

namespace {
using Microsoft::WRL::ComPtr;
struct AutomationValue {
    VARIANT value{};
    ~AutomationValue() { VariantClear(&value); }
};
struct TaskMemory { void operator()(wchar_t* p) const { CoTaskMemFree(p); } };
bool Call(IDispatch* object, const wchar_t* name, WORD kind, VARIANT* result = nullptr, VARIANT* args = nullptr, UINT count = 0) {
    if (!object) return false;
    DISPID member = 0;
    auto key = const_cast<wchar_t*>(name);
    if (FAILED(object->GetIDsOfNames(IID_NULL, &key, 1, LOCALE_USER_DEFAULT, &member))) return false;
    DISPID property = DISPID_PROPERTYPUT;
    DISPPARAMS parameters{args, kind == DISPATCH_PROPERTYPUT ? &property : nullptr, count,
                          kind == DISPATCH_PROPERTYPUT ? 1u : 0u};
    return SUCCEEDED(object->Invoke(member, IID_NULL, LOCALE_USER_DEFAULT, kind, &parameters, result, nullptr, nullptr));
}
ComPtr<IDispatch> GetObject(IDispatch* object, const wchar_t* name, WORD kind = DISPATCH_PROPERTYGET, VARIANT* args = nullptr, UINT count = 0) {
    AutomationValue result;
    ComPtr<IDispatch> value;
    if (Call(object,name,kind,&result.value,args,count)) {
        if (result.value.vt == VT_DISPATCH) value = result.value.pdispVal;
        else if (result.value.vt == VT_UNKNOWN && result.value.punkVal)
            result.value.punkVal->QueryInterface(IID_PPV_ARGS(value.GetAddressOf()));
    }
    return value;
}
ShellFileResults Query(const std::wstring& input) {
    ShellFileResults results;
    ComPtr<ISearchManager> manager;
    ComPtr<ISearchCatalogManager> catalog;
    ComPtr<ISearchQueryHelper> helper;
    if (FAILED(CoCreateInstance(__uuidof(CSearchManager), nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(manager.GetAddressOf()))) ||
        FAILED(manager->GetCatalog(L"SystemIndex", catalog.GetAddressOf())) ||
        FAILED(catalog->GetQueryHelper(helper.GetAddressOf())) ||
        FAILED(helper->put_QuerySelectColumns(L"System.ItemPathDisplay")) ||
        FAILED(helper->put_QueryMaxResults(24))) return results;
    wchar_t* raw = nullptr;
    if (FAILED(helper->get_ConnectionString(&raw))) return results;
    std::unique_ptr<wchar_t,TaskMemory> connectionString(raw);
    raw = nullptr;
    if (FAILED(helper->GenerateSQLFromUserQuery(input.c_str(),&raw))) return results;
    std::unique_ptr<wchar_t,TaskMemory> sql(raw);
    CLSID ado{};
    ComPtr<IDispatch> connection;
    if (FAILED(CLSIDFromProgID(L"ADODB.Connection",&ado)) ||
        FAILED(CoCreateInstance(ado,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(connection.GetAddressOf())))) return results;
    VARIANT timeout{};
    timeout.vt=VT_I4;timeout.lVal=3;
    Call(connection.Get(),L"ConnectionTimeout",DISPATCH_PROPERTYPUT,nullptr,&timeout,1);
    Call(connection.Get(),L"CommandTimeout",DISPATCH_PROPERTYPUT,nullptr,&timeout,1);
    AutomationValue server;
    server.value.vt=VT_BSTR;server.value.bstrVal=SysAllocString(connectionString.get());
    if(!server.value.bstrVal || !Call(connection.Get(),L"Open",DISPATCH_METHOD,nullptr,&server.value,1)) return results;
    AutomationValue command;
    command.value.vt=VT_BSTR;command.value.bstrVal=SysAllocString(sql.get());
    if(!command.value.bstrVal) return results;
    auto rows=GetObject(connection.Get(),L"Execute",DISPATCH_METHOD,&command.value,1);
    if(!rows) return results;
    results.available=true;
    const auto fields=GetObject(rows.Get(),L"Fields");
    VARIANT column{};column.vt=VT_I4;column.lVal=0;
    const auto field=GetObject(fields.Get(),L"Item",DISPATCH_PROPERTYGET,&column,1);
    for(int row=0;field && row<24;++row) {
        AutomationValue eof;
        if(!Call(rows.Get(),L"EOF",DISPATCH_PROPERTYGET,&eof.value) || eof.value.vt!=VT_BOOL || eof.value.boolVal!=VARIANT_FALSE) break;
        AutomationValue value;
        if(Call(field.Get(),L"Value",DISPATCH_PROPERTYGET,&value.value) && value.value.vt==VT_BSTR && value.value.bstrVal) {
            std::filesystem::path path(value.value.bstrVal);
            if(path.is_absolute() && !path.native().starts_with(L"\\\\") && !path.filename().empty())
                results.entries.push_back({L"file:"+path.native(),path.filename().native(),L"Indexed file"});
        }
        if(!Call(rows.Get(),L"MoveNext",DISPATCH_METHOD)) break;
    }
    Call(rows.Get(),L"Close",DISPATCH_METHOD);
    Call(connection.Get(),L"Close",DISPATCH_METHOD);
    return results;
}
}
ShellFileResults SearchIndexedFiles(const std::wstring& query) {
    if(FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED))) return {};
    auto result=Query(query);
    CoUninitialize();
    return result;
}
