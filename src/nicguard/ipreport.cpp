#include "nicguard/ipreport.h"
#include "common/httpclient.h"
#include "common/logger.h"
#include "common/util.h"

namespace {

bool IsReportableIp(const std::string& ip) {
    if (ip.empty() || ip == "0.0.0.0") return false;
    if (ip.rfind("127.", 0) == 0) return false;
    if (ip.rfind("169.254.", 0) == 0) return false;
    return true;
}

std::string IPv4ToString(const IP_ADAPTER_UNICAST_ADDRESS* ua) {
    const auto* sa = reinterpret_cast<const sockaddr_in*>(ua->Address.lpSockaddr);
    if (!sa || sa->sin_family != AF_INET) return "";
    char buf[INET_ADDRSTRLEN]{};
    if (!InetNtopA(AF_INET, &sa->sin_addr, buf, sizeof(buf))) return "";
    return std::string(buf);
}

} // namespace

bool IpReporter::Init(const Config& cfg, IEventSink* sink, std::wstring& err) {
    cfg_    = cfg;
    sink_   = sink;
    enabled_ = cfg.ipReport.enabled;
    if (!enabled_) return true;

    if (cfg.ipReport.url.empty()) {
        err = L"ip_report.url is empty while ip_report is enabled";
        return false;
    }
    const std::string& u = cfg.ipReport.url;
    if (u.rfind("http://", 0) != 0 && u.rfind("https://", 0) != 0) {
        err = L"ip_report.url must start with http:// or https://";
        return false;
    }

    wchar_t nameBuf[MAX_COMPUTERNAME_LENGTH + 1]{};
    DWORD size = sizeof(nameBuf) / sizeof(nameBuf[0]);
    computer_ = GetComputerNameW(nameBuf, &size) ? std::wstring(nameBuf) : std::wstring(L"(unknown)");
    lastSentAt_ = Clock::time_point{};
    return true;
}

std::vector<IpReporter::AdapterIp> IpReporter::CollectIps() const {
    std::vector<AdapterIp> out;
    ULONG size = 15000;
    std::vector<char> buf(size, 0);
    auto* addresses = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data());
    ULONG ret = GetAdaptersAddresses(AF_INET,
                                     GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
                                     GAA_FLAG_SKIP_DNS_SERVER,
                                     nullptr, addresses, &size);
    if (ret == ERROR_BUFFER_OVERFLOW) {
        buf.assign(size, 0);
        addresses = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data());
        ret = GetAdaptersAddresses(AF_INET,
                                   GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
                                   GAA_FLAG_SKIP_DNS_SERVER,
                                   nullptr, addresses, &size);
    }
    if (ret != NO_ERROR) {
        LOGE << L"GetAdaptersAddresses failed, code " << (unsigned long)ret;
        return out;
    }

    for (auto* a = addresses; a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp) continue;
        AdapterIp item;
        item.alias = a->FriendlyName ? a->FriendlyName : L"";
        if (item.alias.empty()) item.alias = L"(unnamed)";

        for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
            std::string ip = IPv4ToString(u);
            if (!IsReportableIp(ip)) continue;
            if (std::find(item.ips.begin(), item.ips.end(), ip) == item.ips.end()) {
                item.ips.push_back(ip);
            }
        }
        if (!item.ips.empty()) out.push_back(std::move(item));
    }
    return out;
}

std::wstring IpReporter::BuildMessage(const std::vector<AdapterIp>& items) const {
    std::wostringstream os;
    os << L"【MyHandyKit】网卡 IP 报告\n"
       << L"主机: " << computer_ << L"\n"
       << L"时间: " << Utf8ToWide(NowString()) << L"\n";
    if (items.empty()) {
        os << L"未发现已启用且有 IPv4 地址的网卡";
    } else {
        int index = 1;
        for (const auto& item : items) {
            os << L"网卡" << index++ << L" " << item.alias << L"：";
            for (size_t i = 0; i < item.ips.size(); ++i) {
                if (i) os << L", ";
                os << Utf8ToWide(item.ips[i]);
            }
            os << L"\n";
        }
    }
    return os.str();
}

bool IpReporter::Send(const std::wstring& message) {
    const std::string body = "{\"msgtype\":\"text\",\"text\":{\"content\":\"" +
                             JsonEscape(WideToUtf8(message)) + "\"}}";
    const std::wstring target = Utf8ToWide(RedactUrl(cfg_.ipReport.url));
    const std::string eventTarget = RedactUrl(cfg_.ipReport.url);

    if (cfg_.ipReport.dryRun) {
        std::wstring flat = message;
        std::replace(flat.begin(), flat.end(), L'\n', L' ');
        LOGW << L"[DRY-RUN] ip report suppressed (would POST " << target << L")";
        LOGI << L"[DRY-RUN] message: " << flat;
        if (sink_) sink_->Publish(MakeEvent("ip_report", {
            { "result", "suppressed" }, { "target", eventTarget }
        }));
        return true;
    }

    HttpResult r = HttpRequest(L"POST", cfg_.ipReport.url, body,
                               "application/json; charset=utf-8",
                               cfg_.ipReport.proxy, cfg_.ipReport.timeoutMs);
    const int errcode = ParseWeComErrCode(r.body);
    const bool ok = r.ok && r.status == 200 && errcode == 0;
    if (ok) {
        LOGI << L"ip report sent OK to " << target << L" (errcode=0)";
    } else {
        LOGE << L"ip report FAILED to " << target
             << L" http=" << (unsigned long)r.status
             << L" errcode=" << (unsigned long)errcode << L" " << r.error;
    }
    if (sink_) sink_->Publish(MakeEvent("ip_report", {
        { "result", ok ? "ok" : "failed" },
        { "http_status", std::to_string(r.status) },
        { "errcode", std::to_string(errcode) },
        { "target", eventTarget }
    }));
    return ok;
}

bool IpReporter::TestReport() {
    if (!enabled_) {
        LOGW << L"ip_report is disabled in config";
        return false;
    }
    auto items = CollectIps();
    std::wstring message = BuildMessage(items);
    LOGI << L"ip report interfaces found: " << items.size();
    return Send(message);
}

void IpReporter::Tick() {
    if (!enabled_) return;
    auto now = Clock::now();
    if (sentOnce_) {
        long elapsed = (long)std::chrono::duration_cast<std::chrono::seconds>(
            now - lastSentAt_).count();
        if (elapsed < cfg_.ipReport.intervalSec) return;
    }
    lastSentAt_ = now;
    sentOnce_   = true;

    auto items = CollectIps();
    std::wstring message = BuildMessage(items);
    Send(message);
}
