#pragma once
#include "common/platform.h"
#include "nicguard/config.h"

bool InstallService(const Config& cfg, const std::wstring& exePath,
                    const std::wstring& cfgPath, std::wstring& err);
bool UninstallService(const Config& cfg, std::wstring& err);
bool QueryService(const Config& cfg, std::wstring& status, std::wstring& err);

// Blocks in StartServiceCtrlDispatcher until the service stops.
// body() runs the normal guard loop and returns its exit code.
int RunAsService(const Config& cfg, int (*body)(), std::wstring& err);

// Called by the service control handler to report state changes.
void ReportServiceStatus(DWORD state, DWORD exitCode, DWORD checkPoint = 0);
