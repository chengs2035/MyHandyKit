#pragma once
#include "common/platform.h"
#include "nicguard/config.h"

struct NicInfo {
    unsigned long ifIndex = 0;
    std::wstring  alias;         // interface name used by netsh
    std::wstring  description;   // adapter description
    std::string   mac;           // normalized, uppercase, no separators
    std::wstring  macDisplay;    // "00-11-22-33-44-55"
    bool          linkConnected = false;
    bool          operUp = false;
    unsigned long type = 0;
    std::wstring  stateText;
};

std::vector<NicInfo> EnumNics(std::string& err);
bool ReadNicState(unsigned long ifIndex, NicInfo& out, std::string& err);
bool FindNic(const Config& cfg, NicInfo& out, std::string& err);
