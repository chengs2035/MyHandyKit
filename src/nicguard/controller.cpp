#include "nicguard/controller.h"
#include "common/logger.h"
#include "common/util.h"

namespace {

struct ProcRun {
    bool  started  = false;
    DWORD exitCode = 0;
};

// No shell / string concatenation from untrusted input; hard timeout.
ProcRun RunNetsh(const std::wstring& args, DWORD timeoutMs) {
    wchar_t sysDir[MAX_PATH]{};
    if (GetSystemDirectoryW(sysDir, MAX_PATH) == 0) return {};
    std::wstring app = std::wstring(sysDir) + L"\\netsh.exe";

    std::wstring cmd = L"\"" + app + L"\" " + args;
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(L'\0');

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};

    BOOL ok = CreateProcessW(app.c_str(), buf.data(), nullptr, nullptr, FALSE,
                             CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    if (!ok) return { false, GetLastError() };

    DWORD wait = WaitForSingleObject(pi.hProcess, timeoutMs);
    if (wait == WAIT_TIMEOUT) TerminateProcess(pi.hProcess, 1);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return { true, code };
}

class NetshController : public INicController {
public:
    explicit NetshController(const Config& cfg) : cfg_(cfg) {}

    RestartResult Restart(const NicInfo& nic, const std::atomic<bool>& stop) override {
        const std::wstring qname = L"\"" + nic.alias + L"\"";
        const std::wstring disableArgs = L"interface set interface name=" + qname + L" admin=DISABLED";
        const std::wstring enableArgs  = L"interface set interface name=" + qname + L" admin=ENABLED";

        if (cfg_.dryRun) {
            LOGW << L"[DRY-RUN] would run: netsh " << disableArgs;
            LOGW << L"[DRY-RUN] would run: netsh " << enableArgs;
            return { false, true, L"dry-run: no command was executed" };
        }
        if (nic.alias.empty() || nic.alias.find(L'"') != std::wstring::npos) {
            return { false, false, L"interface alias is empty or contains quotes; refusing netsh" };
        }

        LOGI << L"exec: netsh " << disableArgs;
        ProcRun dis = RunNetsh(disableArgs, 30000);
        LOGI << L"disable result: started=" << (dis.started ? L"true" : L"false")
             << L" exit=" << (unsigned long)dis.exitCode;
        if (!dis.started) {
            return { true, false,
                     L"failed to launch netsh, code " + std::to_wstring((unsigned long)dis.exitCode) };
        }

        SleepInterruptible(cfg_.toggleDelayMs, stop);

        // Retry so a transient error never leaves a NIC permanently disabled.
        bool enabled = false;
        DWORD lastCode = 0;
        for (int attempt = 1; attempt <= 3 && !stop.load(); ++attempt) {
            LOGI << L"exec: netsh " << enableArgs << L" (attempt " << attempt << L"/3)";
            ProcRun en = RunNetsh(enableArgs, 30000);
            lastCode = en.exitCode;
            if (en.started && en.exitCode == 0) { enabled = true; break; }
            LOGW << L"enable attempt " << attempt << L" failed, exit=" << (unsigned long)lastCode;
            if (attempt < 3) SleepInterruptible(1000, stop);
        }

        if (!enabled) {
            LOGE << L"CRITICAL: could NOT re-enable interface '" << nic.alias
                 << L"'. Manual intervention may be required!";
            return { true, false,
                     L"enable failed after 3 attempts, last exit " +
                     std::to_wstring((unsigned long)lastCode) };
        }
        if (dis.exitCode != 0) {
            LOGW << L"disable reported exit=" << (unsigned long)dis.exitCode
                 << L" but the interface was re-enabled successfully";
        }
        return { true, true, L"interface disable/enable completed" };
    }

private:
    Config cfg_;
};

} // namespace

std::unique_ptr<INicController> CreateNicController(const Config& cfg, std::wstring& err) {
    if (cfg.method != "netsh") {
        err = L"unsupported recovery method: " + Utf8ToWide(cfg.method);
        return nullptr;
    }
    return std::make_unique<NetshController>(cfg);
}
