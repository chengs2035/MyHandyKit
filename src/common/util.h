#pragma once
#include "common/platform.h"

std::wstring Utf8ToWide(const std::string& s);
std::string  WideToUtf8(const std::wstring& s);
std::string  Trim(const std::string& s);
std::wstring TrimWide(const std::wstring& s);
std::string  ToLower(std::string s);
std::wstring ToLowerWide(std::wstring s);
std::string  NormalizeMac(const std::string& s);
std::string  NowString();
std::wstring GetExeDir();
std::wstring JoinPath(const std::wstring& dir, const std::wstring& leaf);
bool         IsElevated();
void         PrintWide(const std::wstring& s);
void         SleepInterruptible(int milliseconds, const std::atomic<bool>& stop);
std::string  JsonEscape(const std::string& s);
std::string  JsonObject(const std::vector<std::pair<std::string, std::string>>& kv);
std::string  RedactUrl(const std::string& url);
std::wstring SafeWstr(const wchar_t* p, size_t capacity);

extern std::atomic<bool> g_appStop;       // set by console Ctrl+C or service STOP
extern std::atomic<bool> g_quietConsole;  // service mode: log to file / debug output only
void DebugPrint(const std::wstring& s);
