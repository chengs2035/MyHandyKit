#pragma once
#include "clipboard/clip_types.h"
#include "clipboard/clip_config.h"

namespace ClipSystem {

// Single-instance guard. Returns false if another copy is already running.
class SingleInstance {
public:
    bool Acquire(const wchar_t* name);
    void Release();
private:
    HANDLE mutex_ = nullptr;
};

// HKCU\Software\Microsoft\Windows\CurrentVersion\Run
bool InstallAutostart(const std::wstring& exePath, std::wstring& msg);
bool UninstallAutostart(std::wstring& msg);
bool QueryAutostart(std::wstring& value, bool& installed, std::wstring& msg);

// Translates HotkeyConfig into MOD_* flags and a virtual key code.
UINT HotkeyModifiers(const HotkeyConfig& hk);

} // namespace ClipSystem
