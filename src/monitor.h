#pragma once
#include "platform.h"
#include "config.h"
#include "nic.h"
#include "health.h"
#include "controller.h"
#include "events.h"
#include "verify.h"
#include "ipreport.h"

class Monitor {
public:
    Monitor(const Config& cfg, NicInfo nic,
            std::unique_ptr<IHealthCheck> health,
            std::unique_ptr<INicController> controller,
            IEventSink* sink, PostRestartVerifier* verifier,
            IpReporter* ipReporter);

    void Run(const std::atomic<bool>& stop);

private:
    enum class State { Healthy, Suspect, OutageTimer, Cooldown, Tripped };

    void Transition(const char* from, const char* to, const char* reason);
    void ResetToHealthy(const char* from, const char* reason);
    void DoRestart(const std::atomic<bool>& stop);

    Config    cfg_;
    NicInfo   nic_;
    std::unique_ptr<IHealthCheck>   health_;
    std::unique_ptr<INicController> controller_;
    IEventSink* sink_;
    PostRestartVerifier* verifier_;
    IpReporter* ipReporter_;

    State state_ = State::Healthy;
    int   failCount_        = 0;
    int   recoverCount_     = 0;
    int   restartsInWindow_ = 0;

    using Clock = std::chrono::steady_clock;
    Clock::time_point outageStart_;
    Clock::time_point cooldownStart_;
    Clock::time_point windowStart_;
};
