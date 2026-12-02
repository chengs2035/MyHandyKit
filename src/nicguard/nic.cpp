#include "nicguard/nic.h"
#include "common/util.h"

namespace {

void FillFromRow(const MIB_IF_ROW2& row, NicInfo& n) {
    n.ifIndex     = row.InterfaceIndex;
    n.alias       = SafeWstr(row.Alias, sizeof(row.Alias) / sizeof(row.Alias[0]));
    n.description = SafeWstr(row.Description, sizeof(row.Description) / sizeof(row.Description[0]));

    // MSVC SDK names these PhysAddress*, mingw-w64 names them PhysicalAddress*.
#if defined(_MSC_VER)
    const ULONG  addrLen = row.PhysAddressLength;
    const UCHAR* addr    = row.PhysAddress;
#else
    const ULONG  addrLen = row.PhysicalAddressLength;
    const UCHAR* addr    = row.PhysicalAddress;
#endif
    std::wostringstream os;
    for (ULONG i = 0; i < addrLen && i < 32; ++i) {
        if (i) os << L"-";
        os << std::uppercase << std::hex << std::setw(2) << std::setfill(L'0')
           << (unsigned)addr[i];
    }
    n.macDisplay = os.str();
    n.mac = NormalizeMac(WideToUtf8(n.macDisplay));

    // Unknown is normal on virtual adapters; only explicit Disconnected is down.
    n.linkConnected = (row.MediaConnectState != MediaConnectStateDisconnected);
    n.operUp        = (row.OperStatus == IfOperStatusUp);
    n.type          = row.Type;
    n.stateText     = std::wstring(n.linkConnected ? L"LinkUp" : L"LinkDown") + L"/" +
                      std::wstring(n.operUp ? L"OperUp" : L"OperDown");
}

} // namespace

std::vector<NicInfo> EnumNics(std::string& err) {
    std::vector<NicInfo> list;
    MIB_IF_TABLE2* table = nullptr;
    DWORD r = GetIfTable2(&table);
    if (r != NO_ERROR) {
        err = "GetIfTable2 failed, code " + std::to_string((unsigned long)r);
        return list;
    }
    for (ULONG i = 0; i < table->NumEntries; ++i) {
        NicInfo n;
        FillFromRow(table->Table[i], n);
        list.push_back(std::move(n));
    }
    FreeMibTable(table);
    return list;
}

bool ReadNicState(unsigned long ifIndex, NicInfo& out, std::string& err) {
    MIB_IF_ROW2 row{};
    row.InterfaceIndex = (NET_IFINDEX)ifIndex;
    DWORD r = GetIfEntry2(&row);
    if (r != NO_ERROR) {
        err = "GetIfEntry2 failed, code " + std::to_string((unsigned long)r);
        return false;
    }
    FillFromRow(row, out);
    return true;
}

bool FindNic(const Config& cfg, NicInfo& out, std::string& err) {
    std::string enumErr;
    auto nics = EnumNics(enumErr);
    if (!enumErr.empty()) {
        err = enumErr;
        return false;
    }

    std::vector<NicInfo> matches;
    for (const auto& n : nics) {
        bool hit = false;
        if (cfg.ifIndex != 0) {
            hit = (n.ifIndex == cfg.ifIndex);
        } else if (!cfg.name.empty()) {
            std::wstring wanted = ToLowerWide(cfg.name);
            hit = (ToLowerWide(n.alias) == wanted || ToLowerWide(n.description) == wanted);
        } else if (!cfg.mac.empty()) {
            hit = (n.mac == cfg.mac);
        }
        if (hit) matches.push_back(n);
    }

    if (matches.empty()) {
        err = "no interface matched the configured target; run 'MyHandyKit.exe --list-nics'";
        return false;
    }
    if (matches.size() > 1) {
        err = "more than one interface matched; use general.interface_ifindex to disambiguate";
        return false;
    }
    out = matches.front();
    return true;
}
