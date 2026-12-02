#include "clipboard/clip_system.h"

namespace ClipSystem {

bool SingleInstance::Acquire(const wchar_t* name) {
    mutex_ = CreateMutexW(nullptr, TRUE, name);
    if (!mutex_) return false;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        Release();
        return false;
    }
    return true;
}

void SingleInstance::Release() {
    if (mutex_) {
        ReleaseMutex(mutex_);
        CloseHandle(mutex_);
        mutex_ = nullptr;
    }
}

static const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t* kValueName = L"MyHandyKit.Clipboard";

bool InstallAutostart(const std::wstring& exePath, std::wstring& msg) {
    HKEY key = nullptr;
    LONG rc = RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &key);
    if (rc != ERROR_SUCCESS) {
        msg = L"cannot open Run key (code " + std::to_wstring(rc) + L")";
        return false;
    }
    std::wstring quoted = L"\"" + exePath + L"\"";
    rc = RegSetValueExW(key, kValueName, 0, REG_SZ,
                        (const BYTE*)quoted.c_str(),
                        (DWORD)((quoted.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
    if (rc != ERROR_SUCCESS) {
        msg = L"cannot set Run value (code " + std::to_wstring(rc) + L")";
        return false;
    }
    msg = L"autostart installed: " + quoted;
    return true;
}

bool UninstallAutostart(std::wstring& msg) {
    HKEY key = nullptr;
    LONG rc = RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &key);
    if (rc != ERROR_SUCCESS) {
        msg = L"cannot open Run key (code " + std::to_wstring(rc) + L")";
        return false;
    }
    rc = RegDeleteValueW(key, kValueName);
    RegCloseKey(key);
    if (rc != ERROR_SUCCESS && rc != ERROR_FILE_NOT_FOUND) {
        msg = L"cannot delete Run value (code " + std::to_wstring(rc) + L")";
        return false;
    }
    msg = L"autostart removed";
    return true;
}

bool QueryAutostart(std::wstring& value, bool& installed, std::wstring& msg) {
    HKEY key = nullptr;
    LONG rc = RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_QUERY_VALUE, &key);
    if (rc != ERROR_SUCCESS) {
        installed = false;
        msg = L"cannot open Run key (code " + std::to_wstring(rc) + L")";
        return false;
    }
    wchar_t buf[32768]{};
    DWORD size = sizeof(buf);
    DWORD type = 0;
    rc = RegQueryValueExW(key, kValueName, nullptr, &type, (BYTE*)buf, &size);
    RegCloseKey(key);
    if (rc == ERROR_FILE_NOT_FOUND) {
        installed = false;
        msg = L"autostart not installed";
        return true;
    }
    if (rc != ERROR_SUCCESS) {
        installed = false;
        msg = L"cannot query Run value (code " + std::to_wstring(rc) + L")";
        return false;
    }
    installed = true;
    value = buf;
    msg = L"autostart installed: " + value;
    return true;
}

UINT HotkeyModifiers(const HotkeyConfig& hk) {
    UINT mods = 0;
    if (hk.ctrl)  mods |= MOD_CONTROL;
    if (hk.alt)   mods |= MOD_ALT;
    if (hk.shift) mods |= MOD_SHIFT;
    if (hk.win)   mods |= MOD_WIN;
    return mods;
}

} // namespace ClipSystem
