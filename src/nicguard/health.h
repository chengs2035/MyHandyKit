#pragma once
#include "common/platform.h"
#include "nicguard/config.h"
#include "nicguard/nic.h"

struct ProbeResult {
    bool        healthy = false;
    std::wstring detail;
};

class IHealthCheck {
public:
    virtual ~IHealthCheck() = default;
    virtual bool Init(std::wstring& err) = 0;
    virtual ProbeResult Check() = 0;
    virtual std::wstring Describe() const = 0;
};

std::unique_ptr<IHealthCheck> CreateHealthCheck(const Config& cfg,
                                                const NicInfo& nic,
                                                std::wstring& err);
