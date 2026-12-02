#pragma once
#include "common/platform.h"
#include "nicguard/config.h"
#include "nicguard/nic.h"
#include "common/events.h"

// Kept out of Monitor so the outage state machine stays transport-agnostic.
class PostRestartVerifier {
public:
    struct CheckResult {
        bool        online = false;
        std::wstring detail;
    };

    bool Init(const Config& cfg, const NicInfo& nic, IEventSink* sink, std::wstring& err);

    void OnRestartFinished(bool realRestart);
    void Tick();
    bool TestNotify();

private:
    CheckResult CheckInternet();
    void        DoNotify(const std::wstring& detail);
    std::wstring BuildMessage(const std::wstring& detail) const;

    Config      cfg_;
    NicInfo     nic_;
    IEventSink* sink_ = nullptr;

    bool enabled_     = false;
    bool pending_     = false;
    bool realRestart_ = false;
    int  attempts_    = 0;

    std::wstring computer_;
    std::wstring restartTime_;
    std::wstring tcpHost_;

    using Clock = std::chrono::steady_clock;
    Clock::time_point restartAt_;
    Clock::time_point lastAttemptAt_;
};
