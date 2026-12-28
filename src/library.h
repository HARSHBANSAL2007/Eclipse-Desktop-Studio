#pragma once

#include <windows.h>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

struct WebShortcut {
    std::wstring name;
    std::wstring url;
};

inline constexpr size_t WebSlots = 6;
inline constexpr size_t ShelfSlots = 10;

class IslandLibrary {
public:
    explicit IslandLibrary(const std::filesystem::path& directory);
    bool Load();
    const std::vector<WebShortcut>& Web() const { return web_; }
    const std::vector<std::wstring>& Shelf() const { return shelf_; }
    bool SetWeb(size_t index, WebShortcut shortcut);
    bool RemoveWeb(size_t index);
    bool AddFiles(std::span<const std::wstring> paths);
    bool RemoveFile(size_t index);
    bool ClearFiles();
    bool PruneMissing();
    bool ImportBrim(const std::filesystem::path& source = {});

private:
    bool Commit(std::vector<WebShortcut> web, std::vector<std::wstring> shelf);
    std::filesystem::path path_;
    std::vector<WebShortcut> web_;
    std::vector<std::wstring> shelf_;
};

struct AgentShortcut { const wchar_t* name; const wchar_t* url; unsigned color; };
inline constexpr AgentShortcut AgentShortcuts[] = {
    {L"Claude", L"https://claude.ai", 0xd97757}, {L"ChatGPT", L"https://chatgpt.com", 0x13896f},
    {L"Gemini", L"https://gemini.google.com", 0x4f80da}, {L"Claude Code", nullptr, 0xc66c53},
};

std::optional<WebShortcut> MakeShortcut(std::wstring name, std::wstring url);
std::wstring WebHost(std::wstring_view url);
bool OpenWebApp(HWND owner, std::wstring_view url);
bool OpenShelfItem(HWND owner, const std::wstring& path);
bool OpenAgent(HWND owner, size_t index);
std::vector<DWORD> ClaudeSessions();
std::vector<std::wstring> PickShelfFiles(HWND owner);
std::filesystem::path PickBrimConfig(HWND owner);
bool EditShortcut(HINSTANCE instance, HWND owner, WebShortcut& value, bool existing);
