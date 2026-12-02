#include "nicguard/config.h"
#include "common/util.h"

namespace {

bool ReadUtf8File(const std::wstring& path, std::string& out, std::string& err) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        err = "cannot open config file (code " + std::to_string((unsigned long)GetLastError()) + ")";
        return false;
    }
    char buf[4096];
    DWORD n = 0;
    while (ReadFile(h, buf, sizeof(buf), &n, nullptr) && n > 0) out.append(buf, n);
    CloseHandle(h);
    if (out.size() >= 3 && (unsigned char)out[0] == 0xEF &&
        (unsigned char)out[1] == 0xBB && (unsigned char)out[2] == 0xBF) {
        out.erase(0, 3);
    }
    return true;
}

bool ParseIni(const std::string& text, std::map<std::string, std::string>& kv,
              std::vector<std::string>& keys, std::string& err) {
    std::string section;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t nl = text.find('\n', pos);
        size_t end = (nl == std::string::npos) ? text.size() : nl;
        std::string line = Trim(text.substr(pos, end - pos));
        if (!line.empty() && line[0] != ';' && line[0] != '#') {
            if (line[0] == '[') {
                size_t close = line.find(']');
                if (close == std::string::npos) {
                    err = "malformed section: " + line;
                    return false;
                }
                section = ToLower(Trim(line.substr(1, close - 1)));
            } else {
                size_t eq = line.find('=');
                if (eq == std::string::npos) {
                    err = "malformed line: " + line;
                    return false;
                }
                std::string k = ToLower(section + "." + Trim(line.substr(0, eq)));
                kv[k] = Trim(line.substr(eq + 1));
                keys.push_back(k);
            }
        }
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }
    return true;
}

class Ini {
public:
    Ini(std::map<std::string, std::string> kv, std::string& err) : kv_(std::move(kv)), err_(err) {}

    std::string Get(const std::string& k, const std::string& def) const {
        auto it = kv_.find(k);
        return (it == kv_.end()) ? def : it->second;
    }

    int Int(const std::string& k, int def, int lo, int hi) {
        auto it = kv_.find(k);
        if (it == kv_.end() || it->second.empty()) return def;
        char* tail = nullptr;
        long v = std::strtol(it->second.c_str(), &tail, 10);
        if (tail == it->second.c_str() || *tail != '\0' || v < lo || v > hi) {
            if (err_.empty()) {
                err_ = "invalid value for " + k + ": '" + it->second +
                       "' (expected integer " + std::to_string(lo) + ".." + std::to_string(hi) + ")";
            }
            return def;
        }
        return (int)v;
    }

    bool Bool(const std::string& k, bool def) {
        auto it = kv_.find(k);
        if (it == kv_.end() || it->second.empty()) return def;
        std::string v = ToLower(it->second);
        if (v == "true" || v == "1" || v == "yes" || v == "on") return true;
        if (v == "false" || v == "0" || v == "no" || v == "off") return false;
        if (err_.empty()) err_ = "invalid boolean for " + k + ": '" + it->second + "'";
        return def;
    }

private:
    std::map<std::string, std::string> kv_;
    std::string& err_;
};

bool Allowed(const std::string& v, const std::vector<std::string>& list) {
    return std::find(list.begin(), list.end(), v) != list.end();
}

} // namespace

bool LoadConfig(const std::wstring& path, Config& out, std::string& err) {
    std::string text;
    if (!ReadUtf8File(path, text, err)) return false;

    std::map<std::string, std::string> kv;
    std::vector<std::string> keys;
    if (!ParseIni(text, kv, keys, err)) return false;

    static const std::vector<std::string> known = {
        "general.interface_ifindex", "general.interface_name", "general.interface_mac",
        "general.check_interval_sec", "general.fail_threshold", "general.outage_wait_sec",
        "general.cancel_on_recovery", "general.success_threshold", "general.cooldown_sec",
        "general.max_restarts", "general.restart_window_sec",
        "probe.mode", "probe.target", "probe.tcp_port", "probe.timeout_ms",
        "recovery.method", "recovery.toggle_delay_ms", "recovery.dry_run",
        "log.file", "log.level",
        "post_restart_verify.enabled", "post_restart_verify.delay_sec",
        "post_restart_verify.mode", "post_restart_verify.host",
        "post_restart_verify.port", "post_restart_verify.url",
        "post_restart_verify.timeout_ms", "post_restart_verify.retry_count",
        "post_restart_verify.retry_interval_sec",
        "notify.enabled", "notify.url", "notify.proxy",
        "notify.timeout_ms", "notify.dry_run",
        "ip_report.enabled", "ip_report.interval_sec", "ip_report.url",
        "ip_report.proxy", "ip_report.timeout_ms", "ip_report.dry_run",
        "service.enabled", "service.name", "service.display_name",
        "service.description", "service.start_type"
    };
    for (const auto& k : keys) {
        if (!Allowed(k, known)) {
            err = "unknown config key: " + k;
            return false;
        }
    }

    Ini ini(std::move(kv), err);

    out.ifIndex         = (unsigned long)ini.Int("general.interface_ifindex", 0, 0, 1000000);
    out.name            = TrimWide(Utf8ToWide(ini.Get("general.interface_name", "")));
    out.mac             = NormalizeMac(ini.Get("general.interface_mac", ""));

    out.checkIntervalSec = ini.Int("general.check_interval_sec", 10, 1, 3600);
    out.failThreshold    = ini.Int("general.fail_threshold", 3, 1, 1000);
    out.outageWaitSec    = ini.Int("general.outage_wait_sec", 1800, 1, 604800);
    out.cancelOnRecovery = ini.Bool("general.cancel_on_recovery", true);
    out.successThreshold = ini.Int("general.success_threshold", 2, 1, 1000);
    out.cooldownSec      = ini.Int("general.cooldown_sec", 300, 0, 604800);
    out.maxRestarts      = ini.Int("general.max_restarts", 3, 1, 1000);
    out.restartWindowSec = ini.Int("general.restart_window_sec", 86400, 1, 604800);

    out.probeMode  = ToLower(ini.Get("probe.mode", "link"));
    out.probeTarget = ini.Get("probe.target", "");
    out.tcpPort    = (unsigned short)ini.Int("probe.tcp_port", 443, 1, 65535);
    out.timeoutMs  = ini.Int("probe.timeout_ms", 1500, 100, 60000);

    out.method        = ToLower(ini.Get("recovery.method", "netsh"));
    out.toggleDelayMs = ini.Int("recovery.toggle_delay_ms", 3000, 0, 600000);
    out.dryRun        = ini.Bool("recovery.dry_run", true);

    out.logFile  = Utf8ToWide(ini.Get("log.file", "MyHandyKit.log"));
    out.logLevel = ToLower(ini.Get("log.level", "info"));

    out.postVerify.enabled          = ini.Bool("post_restart_verify.enabled", true);
    out.postVerify.delaySec         = ini.Int("post_restart_verify.delay_sec", 180, 0, 86400);
    out.postVerify.mode             = ToLower(ini.Get("post_restart_verify.mode", "tcp"));
    out.postVerify.host             = ini.Get("post_restart_verify.host", "qyapi.weixin.qq.com");
    out.postVerify.port             = (unsigned short)ini.Int("post_restart_verify.port", 443, 1, 65535);
    out.postVerify.url              = ini.Get("post_restart_verify.url", "https://www.qq.com");
    out.postVerify.timeoutMs        = ini.Int("post_restart_verify.timeout_ms", 3000, 100, 60000);
    out.postVerify.retryCount       = ini.Int("post_restart_verify.retry_count", 2, 0, 100);
    out.postVerify.retryIntervalSec = ini.Int("post_restart_verify.retry_interval_sec", 30, 1, 3600);

    out.notify.enabled   = ini.Bool("notify.enabled", true);
    out.notify.url       = ini.Get("notify.url", "");
    out.notify.proxy     = ini.Get("notify.proxy", "");
    out.notify.timeoutMs = ini.Int("notify.timeout_ms", 5000, 100, 60000);
    out.notify.dryRun    = ini.Bool("notify.dry_run", false);

    out.ipReport.enabled     = ini.Bool("ip_report.enabled", false);
    out.ipReport.intervalSec = ini.Int("ip_report.interval_sec", 3600, 10, 604800);
    out.ipReport.url         = ini.Get("ip_report.url", "");
    out.ipReport.proxy       = ini.Get("ip_report.proxy", "");
    out.ipReport.timeoutMs   = ini.Int("ip_report.timeout_ms", 5000, 100, 60000);
    out.ipReport.dryRun      = ini.Bool("ip_report.dry_run", false);

    out.service.enabled     = ini.Bool("service.enabled", false);
    out.service.name        = TrimWide(Utf8ToWide(ini.Get("service.name", "MyHandyKit")));
    out.service.displayName = TrimWide(Utf8ToWide(ini.Get("service.display_name", "MyHandyKit - NIC watchdog")));
    out.service.description = TrimWide(Utf8ToWide(ini.Get("service.description", "Monitors a NIC and restarts it after a prolonged outage")));
    out.service.startType   = ToLower(ini.Get("service.start_type", "auto"));

    if (!err.empty()) return false;

    if (out.ifIndex == 0 && out.name.empty() && out.mac.empty()) {
        err = "no interface specified: set general.interface_ifindex (see --list-nics)";
        return false;
    }
    static const std::vector<std::string> modes = {
        "link", "icmp", "tcp", "link_and_icmp", "link_and_tcp"
    };
    if (!Allowed(out.probeMode, modes)) {
        err = "invalid probe.mode: " + out.probeMode;
        return false;
    }
    if (out.probeMode != "link" && out.probeTarget.empty()) {
        err = "probe.target is required for mode '" + out.probeMode + "' (or use mode = link)";
        return false;
    }
    if (out.method != "netsh") {
        err = "unsupported recovery.method: " + out.method + " (only 'netsh' is implemented)";
        return false;
    }
    static const std::vector<std::string> levels = { "debug", "info", "warn", "error" };
    if (!Allowed(out.logLevel, levels)) {
        err = "invalid log.level: " + out.logLevel;
        return false;
    }
    static const std::vector<std::string> verifyModes = { "tcp", "http" };
    if (!Allowed(out.postVerify.mode, verifyModes)) {
        err = "invalid post_restart_verify.mode: " + out.postVerify.mode;
        return false;
    }
    if (out.postVerify.enabled && out.postVerify.mode == "tcp" && out.postVerify.host.empty()) {
        err = "post_restart_verify.host is required for tcp mode";
        return false;
    }
    if (out.postVerify.enabled && out.postVerify.mode == "http" && out.postVerify.url.empty()) {
        err = "post_restart_verify.url is required for http mode";
        return false;
    }
    if (out.postVerify.enabled && out.notify.enabled) {
        if (out.notify.url.empty()) {
            err = "notify.url is required when post-restart notification is enabled";
            return false;
        }
        const std::string& u = out.notify.url;
        bool schemeOk = (u.rfind("http://", 0) == 0 || u.rfind("https://", 0) == 0);
        if (!schemeOk) {
            err = "notify.url must start with http:// or https://";
            return false;
        }
    }
    if (out.ipReport.enabled) {
        if (out.ipReport.url.empty()) {
            err = "ip_report.url is required when ip_report is enabled";
            return false;
        }
        const std::string& iu = out.ipReport.url;
        bool schemeOk = (iu.rfind("http://", 0) == 0 || iu.rfind("https://", 0) == 0);
        if (!schemeOk) {
            err = "ip_report.url must start with http:// or https://";
            return false;
        }
    }
    static const std::vector<std::string> startTypes = { "auto", "demand" };
    if (!Allowed(out.service.startType, startTypes)) {
        err = "invalid service.start_type: " + out.service.startType + " (auto|demand)";
        return false;
    }
    if (out.service.name.empty() || out.service.name.find(L'/') != std::wstring::npos ||
        out.service.name.find(L'\\') != std::wstring::npos) {
        err = "invalid service.name";
        return false;
    }
    return true;
}
