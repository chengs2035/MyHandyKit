#include "nicguard/health.h"
#include "common/util.h"

namespace {

bool ResolveIPv4(const std::wstring& host, IN_ADDR& out) {
    if (host.empty()) return false;
    if (InetPtonW(AF_INET, host.c_str(), &out) == 1) return true;
    ADDRINFOW hints{};
    hints.ai_family   = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    ADDRINFOW* res    = nullptr;
    if (GetAddrInfoW(host.c_str(), nullptr, &hints, &res) != 0 || !res) return false;
    auto* sa = reinterpret_cast<sockaddr_in*>(res->ai_addr);
    std::memcpy(&out, &sa->sin_addr, sizeof(IN_ADDR));
    FreeAddrInfoW(res);
    return true;
}

class IProbe {
public:
    virtual ~IProbe() = default;
    virtual bool Init(std::wstring& err) = 0;
    virtual ProbeResult Check() = 0;
};

class LinkProbe : public IProbe {
public:
    LinkProbe(unsigned long ifIndex, std::wstring alias)
        : ifIndex_(ifIndex), alias_(std::move(alias)) {}
    bool Init(std::wstring&) override { return true; }
    ProbeResult Check() override {
        std::string err;
        auto nics = EnumNics(err);
        if (!err.empty()) return { false, L"link: " + Utf8ToWide(err) };

        const NicInfo* found = nullptr;
        for (const auto& n : nics) {
            if (n.ifIndex == ifIndex_) { found = &n; break; }
        }
        // A disable/enable cycle can renumber a virtual adapter; rebind by alias.
        if (!found && !alias_.empty()) {
            for (const auto& n : nics) {
                if (n.alias == alias_) { found = &n; ifIndex_ = n.ifIndex; break; }
            }
        }
        if (!found) {
            return { false, L"link: interface '" + alias_ + L"' (ifIndex=" +
                            std::to_wstring((unsigned long)ifIndex_) + L") not found" };
        }
        bool ok = found->linkConnected && found->operUp;
        return { ok, L"link=" + found->stateText };
    }
private:
    unsigned long ifIndex_;
    std::wstring  alias_;
};

class IcmpProbe : public IProbe {
public:
    IcmpProbe(std::wstring target, int timeoutMs)
        : target_(std::move(target)), timeoutMs_(timeoutMs) {}
    ~IcmpProbe() override {
        if (handle_ != INVALID_HANDLE_VALUE) IcmpCloseHandle(handle_);
    }
    bool Init(std::wstring& err) override {
        if (!ResolveIPv4(target_, addr_)) {
            err = L"cannot resolve probe target: " + target_;
            return false;
        }
        handle_ = IcmpCreateFile();
        if (handle_ == INVALID_HANDLE_VALUE) {
            err = L"IcmpCreateFile failed, code " + std::to_wstring((unsigned long)GetLastError());
            return false;
        }
        return true;
    }
    ProbeResult Check() override {
        char payload[32]{};
        DWORD replySize = (DWORD)(sizeof(ICMP_ECHO_REPLY) + sizeof(payload) + 8);
        std::vector<BYTE> buf(replySize, 0);
        DWORD n = IcmpSendEcho(handle_, addr_.S_un.S_addr, payload, (DWORD)sizeof(payload),
                               nullptr, buf.data(), replySize, (DWORD)timeoutMs_);
        if (n == 0) {
            return { false, L"icmp " + target_ + L" unreachable (err " +
                            std::to_wstring((unsigned long)GetLastError()) + L")" };
        }
        const auto* rep = reinterpret_cast<const ICMP_ECHO_REPLY*>(buf.data());
        if (rep->Status != IP_SUCCESS) {
            return { false, L"icmp " + target_ + L" status=" +
                            std::to_wstring((unsigned long)rep->Status) };
        }
        return { true, L"icmp " + target_ + L" ok" };
    }
private:
    std::wstring target_;
    int          timeoutMs_;
    IN_ADDR      addr_{};
    HANDLE       handle_ = INVALID_HANDLE_VALUE;
};

class TcpProbe : public IProbe {
public:
    TcpProbe(std::wstring target, unsigned short port, int timeoutMs)
        : target_(std::move(target)), port_(port), timeoutMs_(timeoutMs) {}
    bool Init(std::wstring& err) override {
        if (!ResolveIPv4(target_, addr_)) {
            err = L"cannot resolve probe target: " + target_;
            return false;
        }
        return true;
    }
    ProbeResult Check() override {
        const std::wstring endpoint = target_ + L":" + std::to_wstring((unsigned long)port_);
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == INVALID_SOCKET) return { false, L"tcp " + endpoint + L" socket failed" };

        u_long nonblock = 1;
        ioctlsocket(s, FIONBIO, &nonblock);
        sockaddr_in sa{};
        sa.sin_family = AF_INET;
        sa.sin_port   = htons(port_);
        sa.sin_addr   = addr_;

        bool ok = false;
        std::wstring why;
        int r = connect(s, reinterpret_cast<sockaddr*>(&sa), sizeof(sa));
        if (r == 0) {
            ok = true;
        } else {
            int e = WSAGetLastError();
            if (e == WSAEWOULDBLOCK || e == WSAEINPROGRESS) {
                fd_set wset, eset;
                FD_ZERO(&wset); FD_ZERO(&eset);
                FD_SET(s, &wset); FD_SET(s, &eset);
                timeval tv{};
                tv.tv_sec  = timeoutMs_ / 1000;
                tv.tv_usec = (timeoutMs_ % 1000) * 1000;
                int sel = select(0, nullptr, &wset, &eset, &tv);
                if (sel > 0) {
                    if (FD_ISSET(s, &eset)) {
                        why = L"connect error";
                    } else if (FD_ISSET(s, &wset)) {
                        int soerr = 0, len = sizeof(soerr);
                        getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&soerr), &len);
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
        return ok ? ProbeResult{ true, L"tcp " + endpoint + L" ok" }
                  : ProbeResult{ false, L"tcp " + endpoint + L" " + why };
    }
private:
    std::wstring  target_;
    unsigned short port_;
    int           timeoutMs_;
    IN_ADDR       addr_{};
};

class CompositeHealthCheck : public IHealthCheck {
public:
    explicit CompositeHealthCheck(std::wstring description)
        : description_(std::move(description)) {}
    void Add(std::unique_ptr<IProbe> p) { probes_.push_back(std::move(p)); }
    bool Init(std::wstring& err) override {
        for (auto& p : probes_) if (!p->Init(err)) return false;
        return true;
    }
    ProbeResult Check() override {
        ProbeResult total{ true, L"" };
        for (auto& p : probes_) {
            ProbeResult r = p->Check();
            if (!total.detail.empty()) total.detail += L"; ";
            total.detail += r.detail;
            if (!r.healthy) total.healthy = false;
        }
        return total;
    }
    std::wstring Describe() const override { return description_; }
private:
    std::wstring description_;
    std::vector<std::unique_ptr<IProbe>> probes_;
};

} // namespace

std::unique_ptr<IHealthCheck> CreateHealthCheck(const Config& cfg,
                                                const NicInfo& nic,
                                                std::wstring& err) {
    std::wstring target = Utf8ToWide(cfg.probeTarget);
    std::wstring desc = L"mode=" + Utf8ToWide(cfg.probeMode) + L" target=" + target;

    auto composite = std::make_unique<CompositeHealthCheck>(desc);
    const std::string& mode = cfg.probeMode;

    if (mode == "link" || mode == "link_and_icmp" || mode == "link_and_tcp") {
        composite->Add(std::make_unique<LinkProbe>(nic.ifIndex, nic.alias));
    }
    if (mode == "icmp" || mode == "link_and_icmp") {
        composite->Add(std::make_unique<IcmpProbe>(target, cfg.timeoutMs));
    }
    if (mode == "tcp" || mode == "link_and_tcp") {
        composite->Add(std::make_unique<TcpProbe>(target, cfg.tcpPort, cfg.timeoutMs));
    }
    if (!composite->Init(err)) return nullptr;
    return composite;
}
