#pragma once
#include "clipboard/clip_types.h"

struct HotkeyConfig {
    bool     ctrl = true;
    bool     alt = false;
    bool     shift = true;
    bool     win = false;
    unsigned key = 'V';
    std::wstring label = L"Ctrl+Shift+V";
};

struct ClipConfig {
    int  historyLimit = 500;
    int  maxItemKb = 4096;
    bool persist = true;
    std::wstring dataDir;       // absolute path after resolution
    bool dedupe = true;
    bool suppressSelfWrite = true;

    HotkeyConfig hotkey;

    int  panelWidth = 720;
    int  panelHeight = 480;
    int  thumbSize = 64;
    bool trayClickPanel = true;
    bool clearSearchOnClose = true;
    bool autoPaste = true;      // restore the previous window and send Ctrl+V after picking

    bool autostartEnabled = false;

    std::wstring logFile;
    std::string  logLevel = "info";
};

// Returns true on success; err receives a human-readable UTF-8 error.
bool LoadClipConfig(const std::wstring& path, const std::wstring& exeDir,
                    ClipConfig& out, std::string& err);
