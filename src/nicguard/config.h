#pragma once
#include "common/platform.h"

struct PostVerifyConfig {
    bool          enabled           = true;
    int           delaySec          = 180;
    std::string   mode              = "tcp";   // tcp | http
    std::string   host              = "qyapi.weixin.qq.com";
    unsigned short port             = 443;
    std::string   url               = "https://www.qq.com";
    int           timeoutMs         = 3000;
    int           retryCount        = 2;
    int           retryIntervalSec  = 30;
};

// Webhook URL contains a secret key: never log it in full.
struct NotifyConfig {
    bool        enabled   = true;
    std::string url;
    std::string proxy;          // empty = system proxy settings
    int         timeoutMs = 5000;
    bool        dryRun    = false;
};

struct IpReportConfig {
    bool        enabled     = false;
    int         intervalSec = 3600;
    std::string url;
    std::string proxy;
    int         timeoutMs   = 5000;
    bool        dryRun      = false;
};

struct ServiceConfig {
    bool         enabled     = false;
    std::wstring name        = L"MyHandyKit";
    std::wstring displayName = L"MyHandyKit - NIC watchdog";
    std::wstring description = L"Monitors a NIC and restarts it after a prolonged outage";
    std::string  startType   = "auto";   // auto | demand
};

struct Config {
    unsigned long ifIndex = 0;
    std::wstring  name;
    std::string   mac;

    int  checkIntervalSec  = 10;
    int  failThreshold     = 3;
    int  outageWaitSec     = 1800;
    bool cancelOnRecovery  = true;
    int  successThreshold  = 2;
    int  cooldownSec       = 300;
    int  maxRestarts       = 3;
    int  restartWindowSec  = 86400;

    std::string   probeMode   = "link";
    std::string   probeTarget;
    unsigned short tcpPort    = 443;
    int           timeoutMs   = 1500;

    std::string method        = "netsh";
    int         toggleDelayMs = 3000;
    bool        dryRun        = true;

    std::wstring logFile  = L"MyHandyKit.log";
    std::string  logLevel = "info";

    PostVerifyConfig postVerify;
    NotifyConfig     notify;
    IpReportConfig   ipReport;
    ServiceConfig    service;
};

bool LoadConfig(const std::wstring& path, Config& out, std::string& err);
