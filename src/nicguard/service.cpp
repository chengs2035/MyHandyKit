#include "nicguard/service.h"
#include "common/logger.h"
#include "common/util.h"

namespace {

SERVICE_STATUS_HANDLE g_statusHandle = nullptr;
std::atomic<bool>     g_stopPending{false};
int (*g_body)() = nullptr;
std::wstring g_serviceName;

std::wstring LastErrorText(DWORD code) {
    return L"code " + std::to_wstring((unsigned long)code);
}

DWORD WINAPI ServiceHandler(DWORD control, DWORD, LPVOID, LPVOID) {
    if (control == SERVICE_CONTROL_STOP || control == SERVICE_CONTROL_SHUTDOWN) {
        g_stopPending.store(true);
        g_appStop.store(true);
        ReportServiceStatus(SERVICE_STOP_PENDING, NO_ERROR, 1);
        return NO_ERROR;
    }
    return ERROR_CALL_NOT_IMPLEMENTED;
}

void WINAPI ServiceMain(DWORD, LPWSTR*) {
    g_statusHandle = RegisterServiceCtrlHandlerExW(g_serviceName.c_str(), ServiceHandler, nullptr);
    if (!g_statusHandle) {
        DebugPrint(L"RegisterServiceCtrlHandlerEx failed: " + LastErrorText(GetLastError()));
        return;
    }
    ReportServiceStatus(SERVICE_START_PENDING, NO_ERROR, 1);

    if (!g_body) {
        ReportServiceStatus(SERVICE_STOPPED, ERROR_SERVICE_SPECIFIC_ERROR, 0);
        return;
    }
    ReportServiceStatus(SERVICE_RUNNING, NO_ERROR, 0);
    int rc = g_body();
    g_stopPending.store(false);
    ReportServiceStatus(SERVICE_STOPPED, rc == 0 ? NO_ERROR : ERROR_SERVICE_SPECIFIC_ERROR, 0);
}

SC_HANDLE OpenManager(DWORD access, std::wstring& err) {
    SC_HANDLE h = OpenSCManagerW(nullptr, nullptr, access);
    if (!h) err = L"OpenSCManager failed: " + LastErrorText(GetLastError());
    return h;
}

} // namespace

void ReportServiceStatus(DWORD state, DWORD exitCode, DWORD checkPoint) {
    if (!g_statusHandle) return;
    SERVICE_STATUS st{};
    st.dwServiceType             = SERVICE_WIN32_OWN_PROCESS;
    st.dwCurrentState            = state;
    st.dwControlsAccepted        = (state == SERVICE_RUNNING)
                                 ? (SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN) : 0;
    st.dwWin32ExitCode           = exitCode;
    st.dwServiceSpecificExitCode = 0;
    st.dwCheckPoint              = checkPoint;
    st.dwWaitHint                = (state == SERVICE_START_PENDING || state == SERVICE_STOP_PENDING)
                                 ? 30000 : 0;
    SetServiceStatus(g_statusHandle, &st);
}

bool InstallService(const Config& cfg, const std::wstring& exePath,
                    const std::wstring& cfgPath, std::wstring& err) {
    if (!IsElevated()) {
        err = L"installing a service requires Administrator privileges";
        return false;
    }
    std::wstring mgrErr;
    SC_HANDLE mgr = OpenManager(SC_MANAGER_CREATE_SERVICE, mgrErr);
    if (!mgr) { err = mgrErr; return false; }

    std::wstring fullCfg(cfgPath);
    if (fullCfg.find(L':') == std::wstring::npos) {
        std::vector<wchar_t> buf(32768, L'\0');
        DWORD n = GetFullPathNameW(cfgPath.c_str(), (DWORD)buf.size(), buf.data(), nullptr);
        if (n && n < buf.size()) fullCfg.assign(buf.data(), n);
    }
    std::wstring image = L"\"" + exePath + L"\" --service --config \"" + fullCfg + L"\"";

    DWORD startType = (cfg.service.startType == "demand") ? SERVICE_DEMAND_START : SERVICE_AUTO_START;
    SC_HANDLE svc = CreateServiceW(mgr,
                                   cfg.service.name.c_str(),
                                   cfg.service.displayName.c_str(),
                                   SERVICE_ALL_ACCESS,
                                   SERVICE_WIN32_OWN_PROCESS,
                                   startType,
                                   SERVICE_ERROR_NORMAL,
                                   image.c_str(),
                                   nullptr, nullptr, nullptr, nullptr, nullptr);
    if (!svc) {
        DWORD code = GetLastError();
        CloseServiceHandle(mgr);
        err = (code == ERROR_SERVICE_EXISTS)
            ? L"service already exists; uninstall it first"
            : L"CreateService failed: " + LastErrorText(code);
        return false;
    }

    SERVICE_DESCRIPTIONW desc{};
    desc.lpDescription = const_cast<wchar_t*>(cfg.service.description.c_str());
    ChangeServiceConfig2W(svc, SERVICE_CONFIG_DESCRIPTION, &desc);

    CloseServiceHandle(svc);
    CloseServiceHandle(mgr);
    return true;
}

bool UninstallService(const Config& cfg, std::wstring& err) {
    if (!IsElevated()) {
        err = L"uninstalling a service requires Administrator privileges";
        return false;
    }
    std::wstring mgrErr;
    SC_HANDLE mgr = OpenManager(SC_MANAGER_ALL_ACCESS, mgrErr);
    if (!mgr) { err = mgrErr; return false; }

    SC_HANDLE svc = OpenServiceW(mgr, cfg.service.name.c_str(), SERVICE_ALL_ACCESS);
    if (!svc) {
        DWORD code = GetLastError();
        CloseServiceHandle(mgr);
        err = (code == ERROR_SERVICE_DOES_NOT_EXIST)
            ? L"service is not installed"
            : L"OpenService failed: " + LastErrorText(code);
        return false;
    }
    bool ok = DeleteService(svc) != FALSE;
    if (!ok) err = L"DeleteService failed: " + LastErrorText(GetLastError());
    CloseServiceHandle(svc);
    CloseServiceHandle(mgr);
    return ok;
}

bool QueryService(const Config& cfg, std::wstring& status, std::wstring& err) {
    std::wstring mgrErr;
    SC_HANDLE mgr = OpenManager(SC_MANAGER_CONNECT, mgrErr);
    if (!mgr) { err = mgrErr; return false; }

    SC_HANDLE svc = OpenServiceW(mgr, cfg.service.name.c_str(), SERVICE_QUERY_STATUS);
    if (!svc) {
        DWORD code = GetLastError();
        CloseServiceHandle(mgr);
        err = (code == ERROR_SERVICE_DOES_NOT_EXIST)
            ? L"service is not installed"
            : L"OpenService failed: " + LastErrorText(code);
        return false;
    }
    SERVICE_STATUS st{};
    bool ok = QueryServiceStatus(svc, &st) != FALSE;
    if (ok) {
        switch (st.dwCurrentState) {
        case SERVICE_STOPPED:      status = L"STOPPED"; break;
        case SERVICE_START_PENDING:status = L"START_PENDING"; break;
        case SERVICE_STOP_PENDING: status = L"STOP_PENDING"; break;
        case SERVICE_RUNNING:      status = L"RUNNING"; break;
        case SERVICE_CONTINUE_PENDING: status = L"CONTINUE_PENDING"; break;
        case SERVICE_PAUSE_PENDING: status = L"PAUSE_PENDING"; break;
        case SERVICE_PAUSED:       status = L"PAUSED"; break;
        default:                   status = L"UNKNOWN"; break;
        }
    } else {
        err = L"QueryServiceStatus failed: " + LastErrorText(GetLastError());
    }
    CloseServiceHandle(svc);
    CloseServiceHandle(mgr);
    return ok;
}

int RunAsService(const Config& cfg, int (*body)(), std::wstring& err) {
    g_serviceName = cfg.service.name;
    g_body        = body;
    g_statusHandle = nullptr;
    g_stopPending.store(false);

    SERVICE_TABLE_ENTRYW table[] = {
        { const_cast<wchar_t*>(g_serviceName.c_str()), ServiceMain },
        { nullptr, nullptr }
    };
    if (!StartServiceCtrlDispatcherW(table)) {
        DWORD code = GetLastError();
        if (code == ERROR_FAILED_SERVICE_CONTROLLER_CONNECT) {
            err = L"service mode requires launch by the Service Control Manager; "
                  L"use --console for interactive mode";
        } else {
            err = L"StartServiceCtrlDispatcher failed: " + LastErrorText(code);
        }
        return 1;
    }
    return 0;
}
