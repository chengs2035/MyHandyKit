#include "clipboard/clip_config.h"
#include "common/util.h"

#include <map>

std::vector<std::string> Split(const std::string& s, char sep);

namespace {

bool ReadUtf8File(const std::wstring& path, std::string& out, std::string& err) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        err = "cannot open config file (code " + std::to_string((unsigned long)GetLastError()) + ")";
        return false;
    }
    char buf[4096];
    DWORD n = 0;
    while (ReadFile(h, buf, sizeof(buf), &n, nullptr) && n > 0) out.append(buf, n);
    CloseHandle(h);
    if (out.size() >= 3 && (unsigned char)out[0] == 0xEF &&
        (unsigned char)out[1] == 0xBB && (unsigned char)out[2] == 0xBF) {
        out.erase(0, 3);
    }
    return true;
}

bool ParseIni(const std::string& text, std::map<std::string, std::string>& kv,
              std::string& err) {
    std::string section;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t nl = text.find('\n', pos);
        size_t end = (nl == std::string::npos) ? text.size() : nl;
        std::string line = Trim(text.substr(pos, end - pos));
        if (!line.empty() && line[0] != ';' && line[0] != '#') {
            if (line[0] == '[') {
                size_t close = line.find(']');
                if (close == std::string::npos) {
                    err = "malformed section: " + line;
                    return false;
                }
                section = ToLower(Trim(line.substr(1, close - 1)));
            } else {
                size_t eq = line.find('=');
                if (eq == std::string::npos) {
                    err = "malformed line: " + line;
                    return false;
                }
                kv[ToLower(section + "." + Trim(line.substr(0, eq)))] = Trim(line.substr(eq + 1));
            }
        }
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }
    return true;
}

class Ini {
public:
    explicit Ini(std::map<std::string, std::string> kv) : kv_(std::move(kv)) {}

    std::string Get(const std::string& k, const std::string& def) const {
        auto it = kv_.find(k);
        return (it == kv_.end() || it->second.empty()) ? def : it->second;
    }

    int Int(const std::string& k, int def, int lo, int hi) const {
        auto it = kv_.find(k);
        if (it == kv_.end() || it->second.empty()) return def;
        char* tail = nullptr;
        long v = std::strtol(it->second.c_str(), &tail, 10);
        if (tail == it->second.c_str() || *tail != '\0' || v < lo || v > hi) return def;
        return (int)v;
    }

    bool Bool(const std::string& k, bool def) const {
        auto it = kv_.find(k);
        if (it == kv_.end() || it->second.empty()) return def;
        std::string v = ToLower(it->second);
        if (v == "true" || v == "1" || v == "yes" || v == "on") return true;
        if (v == "false" || v == "0" || v == "no" || v == "off") return false;
        return def;
    }

private:
    std::map<std::string, std::string> kv_;
};

bool ParseHotkey(const std::string& mods, const std::string& keyName,
                 HotkeyConfig& out, std::string& err) {
    out = HotkeyConfig{};
    for (const std::string& part : Split(mods, '+')) {
        std::string m = ToLower(Trim(part));
        if (m == "ctrl" || m == "control") out.ctrl = true;
        else if (m == "alt") out.alt = true;
        else if (m == "shift") out.shift = true;
        else if (m == "win") out.win = true;
        else if (!m.empty()) {
            err = "unknown hotkey modifier: " + m;
            return false;
        }
    }

    static const std::map<std::string, unsigned> keys = {
        {"space", VK_SPACE}, {"tab", VK_TAB}, {"enter", VK_RETURN},
        {"up", VK_UP}, {"down", VK_DOWN}, {"left", VK_LEFT}, {"right", VK_RIGHT},
        {"home", VK_HOME}, {"end", VK_END}, {"pgup", VK_PRIOR}, {"pgdn", VK_NEXT},
        {"esc", VK_ESCAPE}, {"backspace", VK_BACK}, {"delete", VK_DELETE},
        {"f1", VK_F1}, {"f2", VK_F2}, {"f3", VK_F3}, {"f4", VK_F4},
        {"f5", VK_F5}, {"f6", VK_F6}, {"f7", VK_F7}, {"f8", VK_F8},
        {"f9", VK_F9}, {"f10", VK_F10}, {"f11", VK_F11}, {"f12", VK_F12},
    };
    std::string k = ToLower(Trim(keyName));
    auto it = keys.find(k);
    if (it != keys.end()) {
        out.key = it->second;
    } else if (k.size() == 1 && ((k[0] >= 'a' && k[0] <= 'z') || (k[0] >= '0' && k[0] <= '9'))) {
        out.key = (unsigned char)std::toupper(k[0]);
    } else {
        err = "unknown hotkey key: " + keyName;
        return false;
    }
    if (!out.ctrl && !out.alt && !out.shift && !out.win) {
        err = "hotkey needs at least one modifier (ctrl/alt/shift/win)";
        return false;
    }

    std::wstring label;
    if (out.ctrl)  label += L"Ctrl+";
    if (out.alt)   label += L"Alt+";
    if (out.shift) label += L"Shift+";
    if (out.win)   label += L"Win+";
    if (out.key >= VK_F1 && out.key <= VK_F12) {
        label += L"F" + std::to_wstring(out.key - VK_F1 + 1);
    } else if (out.key >= 'A' && out.key <= 'Z') {
        label += (wchar_t)out.key;
    } else {
        label += L"#" + std::to_wstring(out.key);
    }
    out.label = label;
    return true;
}

} // namespace

// util.h has no Split; local implementation keeps this module self-contained.
std::vector<std::string> Split(const std::string& s, char sep) {
    std::vector<std::string> out;
    size_t pos = 0;
    while (pos <= s.size()) {
        size_t next = s.find(sep, pos);
        size_t end = (next == std::string::npos) ? s.size() : next;
        out.push_back(s.substr(pos, end - pos));
        if (next == std::string::npos) break;
        pos = next + 1;
    }
    return out;
}

bool LoadClipConfig(const std::wstring& path, const std::wstring& exeDir,
                    ClipConfig& out, std::string& err) {
    std::string text;
    if (!ReadUtf8File(path, text, err)) return false;

    std::map<std::string, std::string> kv;
    if (!ParseIni(text, kv, err)) return false;
    Ini ini(std::move(kv));

    out.historyLimit      = ini.Int("general.history_limit", 500, 10, 5000);
    out.maxItemKb         = ini.Int("general.max_item_kb", 4096, 16, 102400);
    out.persist           = ini.Bool("general.persist", true);
    out.dedupe            = ini.Bool("general.dedupe", true);
    out.suppressSelfWrite = ini.Bool("general.suppress_self_write", true);

    std::wstring dir = TrimWide(Utf8ToWide(ini.Get("general.data_dir", "clipboard-data")));
    if (dir.empty()) dir = L"clipboard-data";
    out.dataDir = (!dir.empty() && dir[0] == L'\\') ? dir : JoinPath(exeDir, dir);

    if (!ParseHotkey(ini.Get("hotkey.modifiers", "ctrl+shift"),
                     ini.Get("hotkey.key", "v"), out.hotkey, err)) return false;

    out.panelWidth        = ini.Int("ui.panel_width", 720, 400, 1600);
    out.panelHeight       = ini.Int("ui.panel_height", 480, 300, 1200);
    out.thumbSize         = ini.Int("ui.thumb_size", 64, 32, 128);
    out.trayClickPanel    = ToLower(ini.Get("ui.tray_click", "panel")) != "menu";
    out.clearSearchOnClose = ini.Bool("ui.clear_search_on_close", true);
    out.autoPaste         = ini.Bool("ui.auto_paste", true);

    out.autostartEnabled  = ini.Bool("autostart.enabled", false);

    out.logFile = TrimWide(Utf8ToWide(ini.Get("log.file", "clipboard.log")));
    out.logLevel = ToLower(ini.Get("log.level", "info"));
    if (out.logLevel != "debug" && out.logLevel != "info" &&
        out.logLevel != "warn" && out.logLevel != "error") out.logLevel = "info";

    return true;
}
