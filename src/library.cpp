#include "library.h"

#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <tlhelp32.h>
#include <urlmon.h>
#include <wrl/client.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>
#include <algorithm>
#include <array>
#include <fstream>

using Microsoft::WRL::ComPtr;

namespace {
constexpr size_t MaxLibrary = 256 * 1024;
constexpr size_t MaxPath = 4096;
constexpr int ShortcutDialog = 102, ShortcutName = 401, ShortcutUrl = 402, ShortcutError = 403;

std::filesystem::path KnownFolder(REFKNOWNFOLDERID id) {
    PWSTR raw = nullptr;
    std::filesystem::path result;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &raw))) result = raw;
    CoTaskMemFree(raw);
    return result;
}

std::wstring Wide(std::string_view text) {
    if (text.empty()) return {};
    const auto count = static_cast<int>(text.size());
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), count, nullptr, 0);
    if (!length) return {};
    std::wstring result(static_cast<size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), count, result.data(), length);
    return result;
}

std::string Utf8(std::wstring_view text) {
    if (text.empty()) return {};
    const auto count = static_cast<int>(text.size());
    const int length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), count, nullptr, 0, nullptr, nullptr);
    if (!length) return {};
    std::string result(static_cast<size_t>(length), '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), count, result.data(), length, nullptr, nullptr);
    return result;
}

std::wstring Trim(std::wstring text) {
    const size_t first = text.find_first_not_of(L" \t\r\n");
    return first == std::wstring::npos ? L"" : text.substr(first, text.find_last_not_of(L" \t\r\n") - first + 1);
}

bool Equal(std::wstring_view first, std::wstring_view second) {
    return CompareStringOrdinal(first.data(), static_cast<int>(first.size()), second.data(), static_cast<int>(second.size()),
                                TRUE) == CSTR_EQUAL;
}

bool HasFile(const std::wstring& path) {
    if (path.empty() || path.size() > MaxPath || !std::filesystem::path(path).is_absolute() ||
        std::any_of(path.begin(), path.end(), [](wchar_t character) { return character < L' '; })) return false;
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool AppendFile(std::vector<std::wstring>& output, const std::wstring& path) {
    if (output.size() >= ShelfSlots || !HasFile(path)) return false;
    const auto normalized = std::filesystem::path(path).lexically_normal().wstring();
    if (std::any_of(output.begin(), output.end(), [&](const auto& item) { return Equal(item, normalized); })) return false;
    output.push_back(normalized);
    return true;
}

std::filesystem::path LookUpExe(const wchar_t* name) {
    const auto key = std::wstring(L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\") + name;
    for (const HKEY hive : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE}) {
        wchar_t path[4096]{};
        DWORD bytes = sizeof(path);
        if (RegGetValueW(hive, key.c_str(), nullptr, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, nullptr, path, &bytes) == ERROR_SUCCESS) {
            auto value = std::filesystem::path(path);
            if (value.is_absolute() && HasFile(value.wstring()) && Equal(value.filename().wstring(), name)) return value;
        }
    }
    for (const auto* id : {&FOLDERID_ProgramFiles, &FOLDERID_ProgramFilesX86, &FOLDERID_LocalAppData}) {
        const auto directory = KnownFolder(*id);
        if (directory.empty()) continue;
        const auto candidate = Equal(name, L"msedge.exe") ? directory / L"Microsoft\\Edge\\Application" / name :
                               directory / L"Google\\Chrome\\Application" / name;
        if ((Equal(name, L"msedge.exe") || Equal(name, L"chrome.exe")) && HasFile(candidate.wstring())) return candidate;
    }
    const DWORD size = GetEnvironmentVariableW(L"PATH", nullptr, 0);
    if (!size || size > 32768) return {};
    std::wstring path(size, L'\0');
    const DWORD length = GetEnvironmentVariableW(L"PATH", path.data(), size);
    if (!length || length >= size) return {};
    std::wstring_view search(path.data(), length);
    while (!search.empty()) {
        const auto end = search.find(L';');
        auto entry = search.substr(0, end);
        if (entry.size() > 1 && entry.front() == L'"' && entry.back() == L'"') {
            entry.remove_prefix(1);
            entry.remove_suffix(1);
        }
        const std::filesystem::path directory(entry);
        if (directory.is_absolute()) {
            const auto candidate = directory / name;
            if (HasFile(candidate.wstring())) return candidate;
        }
        if (end == std::wstring_view::npos) break;
        search.remove_prefix(end + 1);
    }
    return {};
}

std::filesystem::path ClaudeExe() {
    const auto profile = KnownFolder(FOLDERID_Profile);
    const auto installed = profile / L".local" / L"bin" / L"claude.exe";
    return !profile.empty() && HasFile(installed.wstring()) ? installed : LookUpExe(L"claude.exe");
}

bool ShellOpen(HWND owner, const wchar_t* target, const wchar_t* args = nullptr, const wchar_t* directory = nullptr) {
    return reinterpret_cast<INT_PTR>(ShellExecuteW(owner, L"open", target, args, directory, SW_SHOWNORMAL)) > 32;
}

INT_PTR CALLBACK ShortcutDialogProc(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* current = reinterpret_cast<WebShortcut*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (message == WM_INITDIALOG) {
        current = reinterpret_cast<WebShortcut*>(lParam);
        SetWindowLongPtrW(dialog, DWLP_USER, reinterpret_cast<LONG_PTR>(current));
        SendDlgItemMessageW(dialog, ShortcutName, EM_SETLIMITTEXT, 20, 0);
        SendDlgItemMessageW(dialog, ShortcutUrl, EM_SETLIMITTEXT, 2048, 0);
        SetDlgItemTextW(dialog, ShortcutName, current->name.c_str());
        SetDlgItemTextW(dialog, ShortcutUrl, current->url.c_str());
        return TRUE;
    }
    if (message != WM_COMMAND) return FALSE;
    if (LOWORD(wParam) == IDCANCEL) { EndDialog(dialog, IDCANCEL); return TRUE; }
    if (LOWORD(wParam) != IDOK || !current) return FALSE;
    wchar_t name[21]{}, url[2049]{};
    GetDlgItemTextW(dialog, ShortcutName, name, ARRAYSIZE(name));
    GetDlgItemTextW(dialog, ShortcutUrl, url, ARRAYSIZE(url));
    auto candidate = MakeShortcut(name, url);
    if (!candidate) {
        SetDlgItemTextW(dialog, ShortcutError, L"Enter a name and an HTTP or HTTPS website address.");
        return TRUE;
    }
    *current = std::move(*candidate);
    EndDialog(dialog, IDOK);
    return TRUE;
}
}

IslandLibrary::IslandLibrary(const std::filesystem::path& directory)
    : web_{{L"YT Music", L"https://music.youtube.com/"}, {L"YouTube", L"https://www.youtube.com/"},
           {L"Spotify", L"https://open.spotify.com/"}} {
    if (!directory.empty()) path_ = directory / L"island-library.txt";
}

std::optional<WebShortcut> MakeShortcut(std::wstring name, std::wstring url) {
    name = Trim(std::move(name));
    url = Trim(std::move(url));
    if (name.empty() || url.empty() || name.size() > 20 || url.size() > 2048 ||
        std::any_of(name.begin(), name.end(), [](wchar_t c) { return c < L' '; }) ||
        std::any_of(url.begin(), url.end(), [](wchar_t c) { return c <= L' ' || c == L'"' || c == L'\\'; })) return std::nullopt;
    if (url.find(L"://") == std::wstring::npos) url = L"https://" + url;
    ComPtr<IUri> address;
    DWORD scheme = 0;
    BOOL hasHost = FALSE, hasUser = FALSE;
    if (FAILED(CreateUri(url.c_str(), Uri_CREATE_CANONICALIZE, 0, address.GetAddressOf())) ||
        FAILED(address->GetScheme(&scheme)) || (scheme != URL_SCHEME_HTTP && scheme != URL_SCHEME_HTTPS) ||
        FAILED(address->HasProperty(Uri_PROPERTY_HOST, &hasHost)) || !hasHost ||
        FAILED(address->HasProperty(Uri_PROPERTY_USER_INFO, &hasUser)) || hasUser) return std::nullopt;
    BSTR raw = nullptr;
    if (FAILED(address->GetAbsoluteUri(&raw)) || !raw) return std::nullopt;
    url.assign(raw, SysStringLen(raw));
    SysFreeString(raw);
    if (url.size() > 2048 || url.find_first_of(L"\"\\\t\r\n") != std::wstring::npos) return std::nullopt;
    return WebShortcut{std::move(name), std::move(url)};
}

std::wstring WebHost(std::wstring_view url) {
    const auto start = url.find(L"://");
    if (start != std::wstring_view::npos) url.remove_prefix(start + 3);
    url = url.substr(0, url.find_first_of(L"/?#"));
    if (url.starts_with(L"www.")) url.remove_prefix(4);
    return std::wstring(url);
}

bool IslandLibrary::Load() {
    if (path_.empty()) return false;
    std::error_code error;
    if (!std::filesystem::exists(path_, error)) return !error;
    const auto size = std::filesystem::file_size(path_, error);
    if (error || size > MaxLibrary) return false;
    std::ifstream file(path_);
    std::string line;
    if (!std::getline(file, line) || line != "version=1") return false;
    std::vector<WebShortcut> web;
    std::vector<std::wstring> shelf;
    while (std::getline(file, line)) {
        if (line.starts_with("web\t") && web.size() < WebSlots) {
            const auto split = line.find('\t', 4);
            if (split == std::string::npos) return false;
            auto entry = MakeShortcut(Wide(std::string_view(line).substr(4, split - 4)), Wide(std::string_view(line).substr(split + 1)));
            if (!entry) return false;
            web.push_back(std::move(*entry));
        } else if (line.starts_with("file\t") && shelf.size() < ShelfSlots) {
            AppendFile(shelf, Wide(std::string_view(line).substr(5)));
        } else return false;
    }
    if (!file.eof()) return false;
    web_ = std::move(web);
    shelf_ = std::move(shelf);
    return true;
}

bool IslandLibrary::Commit(std::vector<WebShortcut> web, std::vector<std::wstring> shelf) {
    if (path_.empty()) return false;
    std::error_code error;
    std::filesystem::create_directories(path_.parent_path(), error);
    if (error) return false;
    auto temporary = path_;
    temporary += L".tmp";
    std::ofstream file(temporary, std::ios::trunc);
    file << "version=1\n";
    for (const auto& item : web) file << "web\t" << Utf8(item.name) << '\t' << Utf8(item.url) << '\n';
    for (const auto& item : shelf) file << "file\t" << Utf8(item) << '\n';
    file.close();
    if (!file || !MoveFileExW(temporary.c_str(), path_.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(temporary.c_str());
        return false;
    }
    web_ = std::move(web);
    shelf_ = std::move(shelf);
    return true;
}

bool IslandLibrary::SetWeb(size_t index, WebShortcut shortcut) {
    if (index > web_.size() || index >= WebSlots) return false;
    auto valid = MakeShortcut(std::move(shortcut.name), std::move(shortcut.url));
    if (!valid) return false;
    auto updated = web_;
    if (index == updated.size()) updated.push_back(std::move(*valid));
    else updated[index] = std::move(*valid);
    return Commit(std::move(updated), shelf_);
}

bool IslandLibrary::RemoveWeb(size_t index) {
    if (index >= web_.size()) return false;
    auto updated = web_;
    updated.erase(updated.begin() + static_cast<ptrdiff_t>(index));
    return Commit(std::move(updated), shelf_);
}

bool IslandLibrary::AddFiles(std::span<const std::wstring> paths) {
    std::vector<std::wstring> updated;
    for (const auto& path : paths) AppendFile(updated, path);
    if (updated.empty()) return false;
    for (const auto& path : shelf_) AppendFile(updated, path);
    if (updated == shelf_) return true;
    return Commit(web_, std::move(updated));
}

bool IslandLibrary::RemoveFile(size_t index) {
    if (index >= shelf_.size()) return false;
    auto updated = shelf_;
    updated.erase(updated.begin() + static_cast<ptrdiff_t>(index));
    return Commit(web_, std::move(updated));
}

bool IslandLibrary::ClearFiles() { return shelf_.empty() || Commit(web_, {}); }

bool IslandLibrary::PruneMissing() {
    auto updated = shelf_;
    std::erase_if(updated, [](const auto& path) { return !HasFile(path); });
    return updated.size() == shelf_.size() || Commit(web_, std::move(updated));
}

bool IslandLibrary::ImportBrim(const std::filesystem::path& source) {
    auto path = source;
    std::error_code error;
    if (path.empty()) {
        const auto roaming = KnownFolder(FOLDERID_RoamingAppData);
        if (roaming.empty()) return false;
        path = roaming / L"Brim" / L"config.json";
        if (!std::filesystem::exists(path, error) && !error) path = roaming / L"MediaIsland" / L"config.json";
    }
    const auto size = std::filesystem::file_size(path, error);
    if (error || size > MaxLibrary) return false;
    try {
        std::ifstream file(path, std::ios::binary);
        if (!file) return false;
        const std::string content{std::istreambuf_iterator<char>(file), {}};
        auto utf8 = std::string_view(content);
        if (utf8.starts_with("\xEF\xBB\xBF")) utf8.remove_prefix(3);
        const auto root = winrt::Windows::Data::Json::JsonObject::Parse(Wide(utf8));
        if (!root.HasKey(L"web_apps") && !root.HasKey(L"shelf")) return false;
        auto shortcuts = web_;
        if (root.HasKey(L"web_apps")) {
            shortcuts.clear();
            for (const auto& entry : root.GetNamedArray(L"web_apps")) {
                if (shortcuts.size() >= WebSlots) break;
                const auto object = entry.GetObject();
                auto item = MakeShortcut(std::wstring(object.GetNamedString(L"name", L"")).substr(0, 20),
                                         std::wstring(object.GetNamedString(L"url", L"")));
                if (item) shortcuts.push_back(std::move(*item));
            }
        }
        std::vector<std::wstring> shelf;
        if (root.HasKey(L"shelf")) {
            for (const auto& entry : root.GetNamedArray(L"shelf")) AppendFile(shelf, std::wstring(entry.GetString()));
        }
        for (const auto& link : shelf_) AppendFile(shelf, link);
        return Commit(std::move(shortcuts), std::move(shelf));
    } catch (const winrt::hresult_error&) {
        return false;
    }
}

bool OpenWebApp(HWND owner, std::wstring_view url) {
    const auto valid = MakeShortcut(L"Website", std::wstring(url));
    if (!valid) return false;
    const auto args = L"\"--app=" + valid->url + L"\"";
    for (const auto* exe : {L"msedge.exe", L"chrome.exe"}) {
        const auto browser = LookUpExe(exe);
        if (!browser.empty() && ShellOpen(owner, browser.c_str(), args.c_str())) return true;
    }
    return ShellOpen(owner, valid->url.c_str());
}

bool OpenShelfItem(HWND owner, const std::wstring& path) { return HasFile(path) && ShellOpen(owner, path.c_str()); }

bool OpenAgent(HWND owner, size_t index) {
    if (index >= std::size(AgentShortcuts)) return false;
    if (AgentShortcuts[index].url) return OpenWebApp(owner, AgentShortcuts[index].url);
    const auto cli = ClaudeExe();
    if (cli.empty()) return OpenWebApp(owner, L"https://code.claude.com/docs/en/overview");
    const auto profile = KnownFolder(FOLDERID_Profile);
    const auto terminal = LookUpExe(L"wt.exe");
    if (!terminal.empty()) {
        const auto arguments = L"new-tab \"" + cli.wstring() + L"\"";
        if (ShellOpen(owner, terminal.c_str(), arguments.c_str(), profile.c_str())) return true;
    }
    return ShellOpen(owner, cli.c_str(), nullptr, profile.c_str());
}

std::vector<DWORD> ClaudeSessions() {
    const auto cli = ClaudeExe();
    if (cli.empty()) return {};
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return {};
    std::vector<DWORD> result;
    PROCESSENTRY32W entry{sizeof(entry)};
    for (BOOL found = Process32FirstW(snapshot, &entry); found && result.size() < 3; found = Process32NextW(snapshot, &entry)) {
        if (!Equal(entry.szExeFile, L"claude.exe")) continue;
        const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
        if (!process) continue;
        wchar_t executable[4096]{};
        DWORD length = ARRAYSIZE(executable);
        if (QueryFullProcessImageNameW(process, 0, executable, &length) && Equal(executable, cli.wstring())) result.push_back(entry.th32ProcessID);
        CloseHandle(process);
    }
    CloseHandle(snapshot);
    return result;
}

namespace {
std::vector<std::wstring> PickFiles(HWND owner, bool shelf) {
    ComPtr<IFileOpenDialog> picker;
    ComPtr<IShellItemArray> selection;
    std::vector<std::wstring> paths;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(picker.GetAddressOf())))) return paths;
    picker->SetTitle(shelf ? L"Add files to the Eclipse Shelf" : L"Select Brim config.json");
    picker->SetOptions((shelf ? FOS_ALLOWMULTISELECT : 0) | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST);
    constexpr COMDLG_FILTERSPEC filter{L"Brim settings (*.json)", L"*.json"};
    if (!shelf) picker->SetFileTypes(1, &filter);
    if (FAILED(picker->Show(owner)) || FAILED(picker->GetResults(selection.GetAddressOf()))) return paths;
    DWORD count = 0;
    selection->GetCount(&count);
    for (DWORD index = 0; index < count && paths.size() < ShelfSlots; ++index) {
        ComPtr<IShellItem> item;
        PWSTR name = nullptr;
        if (SUCCEEDED(selection->GetItemAt(index, item.GetAddressOf())) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &name))) {
            paths.emplace_back(name);
        }
        CoTaskMemFree(name);
    }
    return paths;
}
}

std::vector<std::wstring> PickShelfFiles(HWND owner) { return PickFiles(owner, true); }

std::filesystem::path PickBrimConfig(HWND owner) {
    const auto files = PickFiles(owner, false);
    return files.empty() ? std::filesystem::path{} : std::filesystem::path(files.front());
}

bool EditShortcut(HINSTANCE instance, HWND owner, WebShortcut& value, bool existing) {
    if (!existing) value = {};
    return DialogBoxParamW(instance, MAKEINTRESOURCEW(ShortcutDialog), owner, ShortcutDialogProc,
                           reinterpret_cast<LPARAM>(&value)) == IDOK;
}
