#pragma once
#include "common/platform.h"
#include "nicguard/config.h"
#include "common/events.h"

class IpReporter {
public:
    bool Init(const Config& cfg, IEventSink* sink, std::wstring& err);
    void Tick();
    bool TestReport();

private:
    struct AdapterIp {
        std::wstring          alias;
        std::vector<std::string> ips;
    };

    std::vector<AdapterIp> CollectIps() const;
    std::wstring BuildMessage(const std::vector<AdapterIp>& items) const;
    bool Send(const std::wstring& message);

    Config      cfg_;
    IEventSink* sink_ = nullptr;
    bool enabled_   = false;
    bool sentOnce_  = false;

    std::wstring computer_;

    using Clock = std::chrono::steady_clock;
    Clock::time_point lastSentAt_;
};
