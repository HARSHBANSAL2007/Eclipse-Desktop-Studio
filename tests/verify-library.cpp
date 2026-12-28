#include "../src/library.h"
#include <roapi.h>
#include <fstream>
#include <iostream>

int wmain(int argc, wchar_t** argv) {
    if (argc != 2 || FAILED(RoInitialize(RO_INIT_SINGLETHREADED))) return 1;
    const auto root = std::filesystem::path(argv[1]);
    std::filesystem::create_directories(root);
    const auto fixture = root / L"fixture.txt";
    const auto config = root / L"config.json";
    const std::string source = R"({"web_apps":[{"name":"Brim import","url":"example.com"},{"name":"Invalid","url":"file:///C:/Windows"}],"shelf":[]})";
    std::ofstream(fixture) << "keep this file";
    std::ofstream(config) << source;
    IslandLibrary library(root);
    if (!library.Load() || library.Web().size() != 3) return 2;
    if (!library.ImportBrim(config) || library.Web().size() != 1 || library.Web()[0].url != L"https://example.com/") return 3;
    const std::wstring paths[]{fixture.wstring(), fixture.wstring(), (root / L"missing.txt").wstring()};
    if (!library.AddFiles(paths) || library.Shelf().size() != 1) return 4;
    IslandLibrary reopened(root);
    if (!reopened.Load() || reopened.Shelf() != library.Shelf() || reopened.Web()[0].name != L"Brim import") return 5;
    if (!reopened.ClearFiles() || !std::filesystem::exists(fixture) || !reopened.Shelf().empty()) return 6;
    std::ifstream original(config);
    const std::string unchanged{std::istreambuf_iterator<char>(original), {}};
    if (unchanged != source) return 7;
    RoUninitialize();
    std::cout << "PASS Brim JSON import, HTTP(S) validation, shelf deduplication, reload, and link-only removal\n";
}
