#include "nicguard/monitor.h"
#include "common/logger.h"
#include "common/util.h"

Monitor::Monitor(const Config& cfg, NicInfo nic,
                 std::unique_ptr<IHealthCheck> health,
                 std::unique_ptr<INicController> controller,
                 IEventSink* sink, PostRestartVerifier* verifier,
                 IpReporter* ipReporter)
    : cfg_(cfg), nic_(std::move(nic)),
      health_(std::move(health)), controller_(std::move(controller)),
      sink_(sink), verifier_(verifier), ipReporter_(ipReporter) {}

void Monitor::Transition(const char* from, const char* to, const char* reason) {
    LOGI << L"state " << from << L" -> " << to << L" : " << reason;
    if (sink_) sink_->Publish(MakeEvent("state_change", {
        { "from", from }, { "to", to }, { "reason", reason }
    }));
}

void Monitor::ResetToHealthy(const char* from, const char* reason) {
    Transition(from, "HEALTHY", reason);
    state_        = State::Healthy;
    failCount_    = 0;
    recoverCount_ = 0;
}

void Monitor::DoRestart(const std::atomic<bool>& stop) {
    if (sink_) sink_->Publish(MakeEvent("restart", {
        { "phase", "begin" },
        { "ifindex", std::to_string((unsigned long)nic_.ifIndex) },
        { "dry_run", cfg_.dryRun ? "true" : "false" }
    }));

    LOGW << L"outage persisted for " << cfg_.outageWaitSec << L"s -> invoking NIC restart";
    RestartResult rr = controller_->Restart(nic_, stop);
    ++restartsInWindow_;
    // A simulated or failed restart must never produce a real "recovered" notice.
    if (verifier_) verifier_->OnRestartFinished(rr.attempted && rr.succeeded);

    if (rr.succeeded) LOGI << L"restart finished: " << rr.detail;
    else              LOGE << L"restart FAILED: " << rr.detail;

    if (sink_) sink_->Publish(MakeEvent("restart", {
        { "phase", "done" },
        { "ok", rr.succeeded ? "true" : "false" },
        { "attempted", rr.attempted ? "true" : "false" },
        { "count", std::to_string(restartsInWindow_) },
        { "detail", WideToUtf8(rr.detail) }
    }));

    state_         = State::Cooldown;
    cooldownStart_ = Clock::now();
    LOGW << L"entering cooldown for " << cfg_.cooldownSec << L"s (no checks, no restarts)";
}

void Monitor::Run(const std::atomic<bool>& stop) {
    using namespace std::chrono;
    windowStart_ = Clock::now();

    LOGI << L"monitor started: ifIndex=" << nic_.ifIndex
         << L" wait=" << cfg_.outageWaitSec << L"s"
         << L" interval=" << cfg_.checkIntervalSec << L"s"
         << L" dry_run=" << (cfg_.dryRun ? L"true" : L"false");
    LOGI << L"health: " << health_->Describe();

    while (!stop.load()) {
        if (verifier_) verifier_->Tick();
        if (ipReporter_) ipReporter_->Tick();
        auto now = Clock::now();

        // Rolling budget window, also clears TRIPPED.
        if (duration_cast<seconds>(now - windowStart_).count() >= cfg_.restartWindowSec) {
            if (restartsInWindow_ > 0) LOGI << L"restart window rolled over, counter reset";
            restartsInWindow_ = 0;
            windowStart_      = now;
            if (state_ == State::Tripped) {
                ResetToHealthy("TRIPPED", "restart window rolled over");
            }
        }

        if (state_ == State::Cooldown) {
            long elapsed = (long)duration_cast<seconds>(now - cooldownStart_).count();
            if (elapsed >= cfg_.cooldownSec) {
                ResetToHealthy("COOLDOWN", "cooldown elapsed");
            } else {
                LOGD << L"cooldown " << elapsed << L"/" << cfg_.cooldownSec << L"s";
            }
            SleepInterruptible(cfg_.checkIntervalSec * 1000, stop);
            continue;
        }

        ProbeResult r = health_->Check();
        LOGD << L"probe healthy=" << (r.healthy ? L"true" : L"false")
             << L" detail=" << r.detail;
        if (sink_) sink_->Publish(MakeEvent("probe", {
            { "healthy", r.healthy ? "true" : "false" },
            { "detail", WideToUtf8(r.detail) }
        }));

        if (state_ == State::Healthy) {
            if (!r.healthy) {
                failCount_ = 1;
                state_     = State::Suspect;
                Transition("HEALTHY", "SUSPECT", "first failed probe");
            }

        } else if (state_ == State::Suspect) {
            if (r.healthy) {
                failCount_ = 0;
                ResetToHealthy("SUSPECT", "transient failure cleared");
            } else {
                ++failCount_;
                if (failCount_ >= cfg_.failThreshold) {
                    outageStart_  = now;
                    recoverCount_ = 0;
                    state_        = State::OutageTimer;
                    Transition("SUSPECT", "OUTAGE", "failure threshold reached");
                    LOGW << L"outage CONFIRMED; waiting " << cfg_.outageWaitSec
                         << L"s before restarting the NIC";
                    if (sink_) sink_->Publish(MakeEvent("alert", {
                        { "type", "outage_confirmed" },
                        { "wait_sec", std::to_string(cfg_.outageWaitSec) }
                    }));
                }
            }

        } else if (state_ == State::OutageTimer) {
            if (r.healthy) {
                if (cfg_.cancelOnRecovery) {
                    ++recoverCount_;
                    if (recoverCount_ >= cfg_.successThreshold) {
                        ResetToHealthy("OUTAGE", "network recovered during wait; restart CANCELLED");
                        if (sink_) sink_->Publish(MakeEvent("alert", {
                            { "type", "recovery_cancelled_restart" }
                        }));
                    }
                }
            } else {
                recoverCount_ = 0;
            }

            if (state_ == State::OutageTimer) {
                long waited = (long)duration_cast<seconds>(now - outageStart_).count();
                if (waited >= cfg_.outageWaitSec) {
                    // Never restart a link that recovered at the last moment.
                    ProbeResult confirm = health_->Check();
                    if (confirm.healthy) {
                        ResetToHealthy("OUTAGE", "final re-check passed; restart CANCELLED");
                    } else if (restartsInWindow_ >= cfg_.maxRestarts) {
                        state_ = State::Tripped;
                        Transition("OUTAGE", "TRIPPED", "max restarts reached");
                        LOGE << L"CIRCUIT TRIPPED: restart budget exhausted, manual intervention required";
                        if (sink_) sink_->Publish(MakeEvent("alert", {
                            { "type", "circuit_tripped" },
                            { "count", std::to_string(restartsInWindow_) }
                        }));
                    } else {
                        DoRestart(stop);
                    }
                } else {
                    LOGD << L"outage wait " << waited << L"/" << cfg_.outageWaitSec << L"s";
                }
            }

        } else if (state_ == State::Tripped) {
        }

        SleepInterruptible(cfg_.checkIntervalSec * 1000, stop);
    }

    LOGI << L"monitor stopped";
}
