#include "common/platform.h"
#include "common/util.h"
#include "nicguard/config.h"
#include "common/logger.h"
#include "nicguard/nic.h"
#include "nicguard/health.h"
#include "nicguard/controller.h"
#include "nicguard/monitor.h"
#include "common/events.h"
#include "nicguard/verify.h"
#include "nicguard/ipreport.h"
#include "nicguard/service.h"

namespace {

BOOL WINAPI OnConsoleCtrl(DWORD type) {
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT || type == CTRL_CLOSE_EVENT) {
        g_appStop.store(true);
        return TRUE;
    }
    return FALSE;
}

struct Options {
    std::wstring configPath;
    bool listNics       = false;
    bool checkOnce      = false;
    bool testNotify     = false;
    bool testIpReport   = false;
    bool installSvc     = false;
    bool uninstallSvc   = false;
    bool querySvc       = false;
    bool asService      = false;
    bool forceConsole   = false;
    bool help           = false;
    bool bad            = false;
    int  dryRunOverride = -1;   // -1 = use config, 0 = force off, 1 = force on
    std::wstring badArg;
};

Options ParseArgs(int argc, wchar_t** argv) {
    Options o;
    for (int i = 1; i < argc; ++i) {
        std::wstring a = argv[i] ? argv[i] : L"";
        if (a == L"--help" || a == L"-h") {
            o.help = true;
        } else if (a == L"--list-nics") {
            o.listNics = true;
        } else if (a == L"--check-once") {
            o.checkOnce = true;
        } else if (a == L"--test-notify") {
            o.testNotify = true;
        } else if (a == L"--test-ip-report") {
            o.testIpReport = true;
        } else if (a == L"--install-service") {
            o.installSvc = true;
        } else if (a == L"--uninstall-service") {
            o.uninstallSvc = true;
        } else if (a == L"--query-service") {
            o.querySvc = true;
        } else if (a == L"--service") {
            o.asService = true;
        } else if (a == L"--console") {
            o.forceConsole = true;
        } else if (a == L"--dry-run") {
            o.dryRunOverride = 1;
        } else if (a == L"--no-dry-run") {
            o.dryRunOverride = 0;
        } else if (a == L"--config") {
            if (i + 1 >= argc) {
                o.bad = true;
                o.badArg = L"--config requires a path";
            } else {
                o.configPath = argv[++i];
            }
        } else {
            o.bad = true;
            o.badArg = L"unknown option: " + a;
        }
    }
    return o;
}

void PrintUsage() {
    PrintWide(
        L"\r\n"
        L"MyHandyKit - local Windows ops toolkit (NIC watchdog, health probe, IP report)\r\n"
        L"\r\n"
        L"Usage: MyHandyKit.exe [options]\r\n"
        L"\r\n"
        L"  --config <path>   config file (default: config.ini next to the exe)\r\n"
        L"  --list-nics       list interfaces (ifIndex / link state / MAC), then exit\r\n"
        L"  --check-once      run one health check, print result, then exit\r\n"
        L"                    exit code 0 = healthy, 1 = unhealthy\r\n"
        L"  --test-notify     one-shot: probe Internet, then POST the webhook now\r\n"
        L"                    (uses notify.dry_run; exit 0 = probe online)\r\n"
        L"  --test-ip-report    one-shot: list all NIC IPv4 addresses and POST them now\r\n"
        L"                    (uses ip_report.dry_run; exit 0 = send attempted OK)\r\n"
        L"  --install-service   register as a Windows service (needs Administrator)\r\n"
        L"  --uninstall-service remove the Windows service (needs Administrator)\r\n"
        L"  --query-service     show service state\r\n"
        L"  --service           run as a service (used by SCM; forced)\r\n"
        L"  --console           force interactive console mode\r\n"
        L"  --dry-run         force dry-run: never touch the NIC\r\n"
        L"  --no-dry-run      allow real NIC restarts (needs Administrator)\r\n"
        L"  -h, --help        show this help\r\n"
        L"\r\n"
        L"Typical flow:\r\n"
        L"  1) MyHandyKit.exe --list-nics\r\n"
        L"  2) edit config.ini (interface_ifindex, probe.*, outage_wait_sec)\r\n"
        L"  3) MyHandyKit.exe --check-once\r\n"
        L"  4) set recovery.dry_run = false, then run as Administrator\r\n"
        L"\r\n");
}

LogLevel ParseLevel(const std::string& s) {
    if (s == "debug") return LogLevel::Debug;
    if (s == "warn")  return LogLevel::Warn;
    if (s == "error") return LogLevel::Error;
    return LogLevel::Info;
}

int ListNics() {
    std::string err;
    auto nics = EnumNics(err);
    if (!err.empty()) {
        PrintWide(L"ERROR: " + Utf8ToWide(err) + L"\r\n");
        return 2;
    }
    std::wostringstream os;
    os << L"\r\n"
       << L"ifIndex  State            MAC               Alias / Description\r\n"
       << L"-------  ---------------  ----------------  ------------------------------------\r\n";
    for (const auto& n : nics) {
        os << std::left << std::setw(8)  << n.ifIndex
           << L" "      << std::setw(16) << n.stateText
           << L" "      << std::setw(17) << n.macDisplay
           << L" "      << n.alias << L" / " << n.description << L"\r\n";
    }
    os << L"\r\nUse general.interface_ifindex to select one of the above.\r\n\r\n";
    PrintWide(os.str());
    return 0;
}

struct WsaGuard {
    bool ok = false;
    WsaGuard() {
        WSADATA data{};
        ok = (WSAStartup(MAKEWORD(2, 2), &data) == 0);
    }
    ~WsaGuard() { if (ok) WSACleanup(); }
};

} // namespace

static Options g_options;
static std::wstring g_configPath;

static int RunGuard() {
    const Options& opt = g_options;
    const std::wstring exeDir = GetExeDir();
    const std::wstring& cfgPath = g_configPath;

    Config cfg;
    std::string err;
    if (!LoadConfig(cfgPath, cfg, err)) {
        PrintWide(L"Config error: " + Utf8ToWide(err) + L"\r\n");
        PrintWide(L"Config file: " + cfgPath + L"\r\n");
        return 2;
    }
    if (opt.dryRunOverride >= 0) {
        cfg.dryRun = (opt.dryRunOverride == 1);
        cfg.notify.dryRun = (opt.dryRunOverride == 1);
        cfg.ipReport.dryRun = (opt.dryRunOverride == 1);
    }

    const LogLevel lvl = ParseLevel(cfg.logLevel);
    const std::wstring logPath = cfg.logFile.empty() ? L"" : JoinPath(exeDir, cfg.logFile);
    if (!Logger::Instance().Init(logPath, lvl)) {
        PrintWide(L"WARN: cannot open log file, continuing with console only\r\n");
        Logger::Instance().Init(L"", lvl);
    }

    WsaGuard wsa;
    if (!wsa.ok) {
        LOGE << L"WSAStartup failed";
        return 3;
    }

    NicInfo nic;
    if (!FindNic(cfg, nic, err)) {
        LOGE << L"interface lookup failed: " << err;
        return 4;
    }

    LOGI << L"=== MyHandyKit starting ===";
    LOGI << L"config    : " << cfgPath;
    LOGI << L"interface : ifIndex=" << nic.ifIndex << L" alias='" << nic.alias
         << L"' mac=" << nic.macDisplay << L" " << nic.stateText;
    LOGI << L"policy    : fail_threshold=" << cfg.failThreshold
         << L" wait=" << cfg.outageWaitSec << L"s"
         << L" cooldown=" << cfg.cooldownSec << L"s"
         << L" max_restarts=" << cfg.maxRestarts << L"/" << cfg.restartWindowSec << L"s";
    LOGI << L"dry_run   : " << (cfg.dryRun ? L"true" : L"false");
    LOGI << L"verify    : enabled=" << (cfg.postVerify.enabled ? L"true" : L"false")
         << L" delay=" << cfg.postVerify.delaySec << L"s"
         << L" mode=" << cfg.postVerify.mode
         << L" notify=" << (cfg.notify.enabled ? L"true" : L"false")
         << L" target=" << Utf8ToWide(RedactUrl(cfg.notify.url));
    LOGI << L"ip_report : enabled=" << (cfg.ipReport.enabled ? L"true" : L"false")
         << L" interval=" << cfg.ipReport.intervalSec << L"s"
         << L" dry_run=" << (cfg.ipReport.dryRun ? L"true" : L"false")
         << L" target=" << Utf8ToWide(RedactUrl(cfg.ipReport.url));

    // netsh needs the alias; confirm it resolves back to this ifIndex.
    Config byName;
    byName.name = nic.alias;
    NicInfo back;
    std::string aliasErr;
    if (!FindNic(byName, back, aliasErr) || back.ifIndex != nic.ifIndex) {
        LOGW << L"alias round-trip check failed for '" << nic.alias
             << L"'; netsh may not resolve this interface name";
    }

    std::wstring healthErr;
    auto health = CreateHealthCheck(cfg, nic, healthErr);
    if (!health) {
        LOGE << L"health check init failed: " << healthErr;
        return 6;
    }
    LOGI << L"health    : " << health->Describe();

    LogEventSink sink;
    PostRestartVerifier verifier;
    if (!verifier.Init(cfg, nic, &sink, healthErr)) {
        LOGE << L"post-restart verifier init failed: " << healthErr;
        return 8;
    }
    IpReporter ipReporter;
    if (!ipReporter.Init(cfg, &sink, healthErr)) {
        LOGE << L"ip reporter init failed: " << healthErr;
        return 9;
    }

    if (opt.checkOnce) {
        ProbeResult r = health->Check();
        LOGI << L"check-once: healthy=" << (r.healthy ? L"true" : L"false")
             << L" detail=" << r.detail;
        return r.healthy ? 0 : 1;
    }
    if (opt.testNotify) {
        LOGW << L"--test-notify: running one-shot probe + webhook send";
        return verifier.TestNotify() ? 0 : 1;
    }
    if (opt.testIpReport) {
        LOGW << L"--test-ip-report: listing NIC IPs and posting to ip_report target";
        return ipReporter.TestReport() ? 0 : 1;
    }

    if (cfg.dryRun) {
        LOGW << L"DRY-RUN is ON: the full state machine runs, but the NIC is NEVER touched";
    } else if (!IsElevated()) {
        LOGE << L"Administrator privileges are required to disable/enable a NIC. "
             << L"Run as Administrator, or keep recovery.dry_run = true";
        return 5;
    } else {
        LOGW << L"LIVE MODE: this process is allowed to disable and re-enable the NIC";
    }

    auto controller = CreateNicController(cfg, healthErr);
    if (!controller) {
        LOGE << L"controller init failed: " << healthErr;
        return 7;
    }

    SetConsoleCtrlHandler(OnConsoleCtrl, TRUE);
    Monitor monitor(cfg, nic, std::move(health), std::move(controller),
                    &sink, &verifier, &ipReporter);
    monitor.Run(g_appStop);
    SetConsoleCtrlHandler(OnConsoleCtrl, FALSE);

    LOGI << L"=== MyHandyKit stopped ===";
    return 0;
}

int main() {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return 1;
    Options opt = ParseArgs(argc, argv);
    LocalFree(reinterpret_cast<HLOCAL>(argv));

    if (opt.help) { PrintUsage(); return 0; }
    if (opt.bad) {
        PrintWide(L"ERROR: " + opt.badArg + L"\r\n");
        PrintUsage();
        return 2;
    }
    if (opt.listNics) return ListNics();

    g_options = opt;
    const std::wstring exeDir = GetExeDir();
    g_configPath = opt.configPath.empty() ? JoinPath(exeDir, L"config.ini") : opt.configPath;

    Config cfg;
    std::string err;
    if (!LoadConfig(g_configPath, cfg, err)) {
        PrintWide(L"Config error: " + Utf8ToWide(err) + L"\r\n");
        PrintWide(L"Config file: " + g_configPath + L"\r\n");
        return 2;
    }
    if (opt.dryRunOverride >= 0) {
        cfg.dryRun = (opt.dryRunOverride == 1);
        cfg.notify.dryRun = (opt.dryRunOverride == 1);
    }

    if (opt.installSvc || opt.uninstallSvc || opt.querySvc) {
        std::wstring msg;
        bool ok = false;
        if (opt.installSvc) {
            wchar_t exeBuf[32768]{};
            DWORD n = GetModuleFileNameW(nullptr, exeBuf, 32768);
            std::wstring exePath(n ? exeBuf : L"", n);
            ok = InstallService(cfg, exePath, g_configPath, msg);
            if (ok) msg = L"service installed: " + cfg.service.name;
        } else if (opt.uninstallSvc) {
            ok = UninstallService(cfg, msg);
            if (ok) msg = L"service uninstalled: " + cfg.service.name;
        } else {
            std::wstring status;
            ok = QueryService(cfg, status, msg);
            if (ok) msg = cfg.service.name + L" : " + status;
        }
        PrintWide((ok ? L"OK: " : L"ERROR: ") + msg + L"\r\n");
        return ok ? 0 : 1;
    }

    const bool wantService = opt.asService || (cfg.service.enabled && !opt.forceConsole);
    if (wantService) {
        g_quietConsole.store(true);
        std::wstring svcErr;
        int rc = RunAsService(cfg, RunGuard, svcErr);
        if (!svcErr.empty()) {
            g_quietConsole.store(false);
            PrintWide(L"ERROR: " + svcErr + L"\r\n");
        }
        return rc;
    }
    return RunGuard();
}
