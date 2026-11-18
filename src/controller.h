#pragma once
#include "platform.h"
#include "config.h"
#include "nic.h"

struct RestartResult {
    bool        attempted = false;   // false in dry-run mode
    bool        succeeded = false;
    std::wstring detail;
};

class INicController {
public:
    virtual ~INicController() = default;
    virtual RestartResult Restart(const NicInfo& nic, const std::atomic<bool>& stop) = 0;
};

std::unique_ptr<INicController> CreateNicController(const Config& cfg, std::wstring& err);
