#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <string>

namespace PluginConfigDlg {
    // Searches for a matching .ini / .cfg file for the given plugin (relative path like "plugins\\Foo.asi").
    std::wstring FindConfigFile(const wchar_t* exeDir, const wchar_t* pluginRelPath);

    // Opens a themed modal scrollable visual settings dialog for the given plugin's .ini file.
    // Returns true if the user saved changes.
    bool ShowModal(
        HWND hParent,
        HFONT hFont,
        const wchar_t* pluginDisplayName,
        const wchar_t* configPath,
        bool isRussian);
}
