#include "nicguard/verify.h"
#include "common/httpclient.h"
#include "common/logger.h"
#include "common/util.h"

namespace {

PostRestartVerifier::CheckResult TcpReachable(const std::wstring& host,
                                              unsigned short port, int timeoutMs) {
    const std::wstring endpoint = host + L":" + std::to_wstring((unsigned long)port);
    ADDRINFOW hints{};
    hints.ai_family   = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    ADDRINFOW* res = nullptr;
    if (GetAddrInfoW(host.c_str(), nullptr, &hints, &res) != 0 || !res) {
        return { false, L"tcp " + endpoint + L" DNS resolve failed" };
    }
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) {
        FreeAddrInfoW(res);
        return { false, L"tcp " + endpoint + L" socket failed" };
    }
    u_long nonblock = 1;
    ioctlsocket(s, FIONBIO, &nonblock);
    sockaddr_in sa{};
    sa.sin_family = AF_INET;
    sa.sin_port   = htons(port);
    sa.sin_addr   = reinterpret_cast<sockaddr_in*>(res->ai_addr)->sin_addr;
    FreeAddrInfoW(res);

    bool ok = false;
    std::wstring why;
    if (connect(s, reinterpret_cast<sockaddr*>(&sa), sizeof(sa)) == 0) {
        ok = true;
    } else {
        int e = WSAGetLastError();
        if (e == WSAEWOULDBLOCK || e == WSAEINPROGRESS) {
            fd_set wset, eset;
            FD_ZERO(&wset); FD_ZERO(&eset);
            FD_SET(s, &wset); FD_SET(s, &eset);
            timeval tv{};
            tv.tv_sec  = timeoutMs / 1000;
            tv.tv_usec = (timeoutMs % 1000) * 1000;
            int sel = select(0, nullptr, &wset, &eset, &tv);
            if (sel > 0) {
                if (FD_ISSET(s, &eset)) {
                    why = L"connect error";
                } else if (FD_ISSET(s, &wset)) {
                    int soerr = 0, slen = sizeof(soerr);
                    getsockopt(s, SOL_SOCKET, SO_ERROR,
                               reinterpret_cast<char*>(&soerr), &slen);
                    ok = (soerr == 0);
                    if (!ok) why = L"SO_ERROR=" + std::to_wstring((unsigned long)soerr);
                }
            } else if (sel == 0) {
                why = L"timeout";
            } else {
                why = L"select error";
            }
        } else {
            why = L"connect err=" + std::to_wstring((unsigned long)e);
        }
    }
    closesocket(s);
    return ok ? PostRestartVerifier::CheckResult{ true, L"tcp " + endpoint + L" ok" }
              : PostRestartVerifier::CheckResult{ false, L"tcp " + endpoint + L" " + why };
}

} // namespace

bool PostRestartVerifier::Init(const Config& cfg, const NicInfo& nic,
                               IEventSink* sink, std::wstring& err) {
    cfg_ = cfg;
    nic_ = nic;
    sink_ = sink;
    enabled_ = cfg_.postVerify.enabled;
    if (!enabled_) return true;

    wchar_t nameBuf[MAX_COMPUTERNAME_LENGTH + 1]{};
    DWORD size = sizeof(nameBuf) / sizeof(nameBuf[0]);
    computer_ = GetComputerNameW(nameBuf, &size) ? std::wstring(nameBuf) : std::wstring(L"(unknown)");
    tcpHost_ = Utf8ToWide(cfg_.postVerify.host);

    if (cfg_.notify.enabled && cfg_.notify.url.empty()) {
        err = L"notify.url is empty while notification is enabled";
        return false;
    }
    return true;
}

void PostRestartVerifier::OnRestartFinished(bool realRestart) {
    if (!enabled_) return;
    pending_      = true;
    realRestart_  = realRestart;
    attempts_     = 0;
    restartAt_    = Clock::now();
    lastAttemptAt_ = restartAt_;
    restartTime_  = Utf8ToWide(NowString());
    LOGI << L"post-restart verify scheduled: delay=" << cfg_.postVerify.delaySec
         << L"s mode=" << cfg_.postVerify.mode
         << L" real_restart=" << (realRestart ? L"yes" : L"no");
}

PostRestartVerifier::CheckResult PostRestartVerifier::CheckInternet() {
    if (cfg_.postVerify.mode == "http") {
        HttpResult r = HttpRequest(L"GET", cfg_.postVerify.url, "", "",
                                   cfg_.notify.proxy, cfg_.postVerify.timeoutMs);
        bool ok = r.ok && r.status >= 200 && r.status < 400;
        std::wstring detail = L"http " + Utf8ToWide(RedactUrl(cfg_.postVerify.url)) +
                              L" status=" + std::to_wstring((unsigned long)r.status);
        if (!r.ok) detail += L" " + r.error;
        return { ok, detail };
    }
    return TcpReachable(tcpHost_, cfg_.postVerify.port, cfg_.postVerify.timeoutMs);
}

std::wstring PostRestartVerifier::BuildMessage(const std::wstring& detail) const {
    std::wostringstream os;
    os << L"【MyHandyKit】网卡重启后互联网连通性验证通过\n"
       << L"主机: " << computer_ << L"\n"
       << L"网卡: " << nic_.alias << L" (ifIndex=" << nic_.ifIndex << L")\n"
       << L"重启时间: " << restartTime_ << L"\n"
       << L"验证时间: " << Utf8ToWide(NowString()) << L"\n"
       << L"验证延迟: " << cfg_.postVerify.delaySec << L" 秒\n"
       << L"检测结果: " << detail << L"\n"
       << L"说明: 网卡重启后互联网连接已恢复。";
    return os.str();
}

void PostRestartVerifier::DoNotify(const std::wstring& detail) {
    if (!cfg_.notify.enabled || cfg_.notify.url.empty()) return;

    const std::wstring message = BuildMessage(detail);
    const std::string body = "{\"msgtype\":\"text\",\"text\":{\"content\":\"" +
                             JsonEscape(WideToUtf8(message)) + "\"}}";
    const std::wstring target = Utf8ToWide(RedactUrl(cfg_.notify.url));

    // Never send a "network recovered" message for a simulated restart.
    const bool allowReal = !cfg_.notify.dryRun && realRestart_;
    if (!allowReal) {
        std::wstring flat = message;
        std::replace(flat.begin(), flat.end(), L'\n', L' ');
        LOGW << L"[DRY-RUN] notification suppressed (would POST " << target << L")";
        LOGI << L"[DRY-RUN] message: " << flat;
        if (sink_) sink_->Publish(MakeEvent("notify", {
            { "result", "suppressed" },
            { "reason", realRestart_ ? "dry_run" : "restart_was_simulated" },
            { "target", RedactUrl(cfg_.notify.url) }
        }));
        return;
    }

    HttpResult r = HttpRequest(L"POST", cfg_.notify.url, body,
                               "application/json; charset=utf-8",
                               cfg_.notify.proxy, cfg_.notify.timeoutMs);
    const int errcode = ParseWeComErrCode(r.body);
    const bool ok = r.ok && r.status == 200 && errcode == 0;
    if (ok) {
        LOGI << L"notification sent OK to " << target << L" (errcode=0)";
    } else {
        LOGE << L"notification FAILED to " << target
             << L" http=" << (unsigned long)r.status
             << L" errcode=" << (unsigned long)errcode << L" " << r.error;
    }
    if (sink_) sink_->Publish(MakeEvent("notify", {
        { "result", ok ? "ok" : "failed" },
        { "http_status", std::to_string(r.status) },
        { "errcode", std::to_string(errcode) },
        { "target", RedactUrl(cfg_.notify.url) }
    }));
}

bool PostRestartVerifier::TestNotify() {
    if (!enabled_) {
        LOGW << L"post_restart_verify is disabled in config";
        return false;
    }
    OnRestartFinished(true);
    CheckResult r = CheckInternet();
    LOGI << L"test internet check: online=" << (r.online ? L"true" : L"false")
         << L" detail=" << r.detail;
    if (!r.online) return false;
    DoNotify(r.detail);
    return true;
}

void PostRestartVerifier::Tick() {
    if (!enabled_ || !pending_) return;

    using namespace std::chrono;
    auto now = Clock::now();
    long sinceRestart = (long)duration_cast<seconds>(now - restartAt_).count();
    if (sinceRestart < cfg_.postVerify.delaySec) return;

    if (attempts_ > 0) {
        long sinceLast = (long)duration_cast<seconds>(now - lastAttemptAt_).count();
        if (sinceLast < cfg_.postVerify.retryIntervalSec) return;
    }
    lastAttemptAt_ = now;
    ++attempts_;

    CheckResult result = CheckInternet();
    LOGI << L"internet check #" << attempts_ << L" online="
         << (result.online ? L"true" : L"false") << L" detail=" << result.detail;
    if (sink_) sink_->Publish(MakeEvent("internet_check", {
        { "attempt", std::to_string(attempts_) },
        { "online", result.online ? "true" : "false" },
        { "detail", WideToUtf8(result.detail) }
    }));

    if (result.online) {
        DoNotify(result.detail);
        pending_ = false;
        LOGI << L"post-restart verification completed";
        return;
    }

    const int maxAttempts = cfg_.postVerify.retryCount + 1;
    if (attempts_ >= maxAttempts) {
        LOGW << L"internet still unreachable after " << attempts_
             << L" attempts; no notification was sent";
        if (sink_) sink_->Publish(MakeEvent("alert", {
            { "type", "post_restart_verify_failed" },
            { "attempts", std::to_string(attempts_) }
        }));
        pending_ = false;
    } else {
        LOGW << L"internet check failed, retrying in "
             << cfg_.postVerify.retryIntervalSec << L"s ("
             << attempts_ << L"/" << maxAttempts << L")";
    }
}
