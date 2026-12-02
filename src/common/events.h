#pragma once
#include "common/platform.h"
#include "common/logger.h"
#include "common/util.h"

// Extension seam for future networking: Monitor stays transport-agnostic.
struct GuardEvent {
    std::string kind;       // probe | state_change | restart | alert
    std::string timestamp;
    std::string data;       // UTF-8 JSON object
};

class IEventSink {
public:
    virtual ~IEventSink() = default;
    virtual void Publish(const GuardEvent& e) = 0;
};

inline GuardEvent MakeEvent(const std::string& kind,
                            const std::vector<std::pair<std::string, std::string>>& kv) {
    return GuardEvent{ kind, NowString(), JsonObject(kv) };
}

class LogEventSink : public IEventSink {
public:
    void Publish(const GuardEvent& e) override {
        LOGD << L"EVENT " << e.kind << L" " << e.data;
    }
};
