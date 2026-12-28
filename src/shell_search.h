#pragma once
#include "settings.h"

struct ShellFileResults {
    bool available = false;
    std::vector<ShellSettings::Entry> entries;
};
ShellFileResults SearchIndexedFiles(const std::wstring& query);
