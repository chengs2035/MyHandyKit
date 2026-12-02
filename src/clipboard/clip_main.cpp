#include "clipboard/clip_config.h"
#include "clipboard/clip_store.h"
#include "clipboard/clip_monitor.h"
#include "clipboard/clip_ui.h"
#include "clipboard/clip_system.h"
#include "common/util.h"

#include <gdiplus.h>

namespace {

void PrintLine(const std::wstring& s) {
    PrintWide(s + L"\r\n");
}

void PrintUsage() {
    PrintLine(L"MyHandyKit.Clipboard - local clipboard history (500 entries by default)");
    PrintLine(L"");
    PrintLine(L"Usage: MyHandyKit.Clipboard.exe [options]");
    PrintLine(L"");
    PrintLine(L"  (no args)            run in tray, monitor clipboard");
    PrintLine(L"  --config <path>      config file (default: clipboard.ini next to exe)");
    PrintLine(L"  --install-autostart  add to HKCU Run (no admin required)");
    PrintLine(L"  --uninstall-autostart remove from HKCU Run");
    PrintLine(L"  --query-autostart    show current autostart registration");
    PrintLine(L"  --history [n]        print last n entries (default 20) as text preview");
    PrintLine(L"  --clear-history      clear all history (including pinned)");
    PrintLine(L"  -h, --help           show this help");
    PrintLine(L"");
    PrintLine(L"Hotkey: configured in clipboard.ini (default Ctrl+Shift+V)");
    PrintLine(L"Data:   clipboard-data\\history.json and media\\ (gitignored)");
}

bool GetExePath(std::wstring& out) {
    wchar_t buf[32768]{};
    DWORD n = GetModuleFileNameW(nullptr, buf, 32768);
    if (!n) return false;
    out.assign(buf, n);
    return true;
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return 1;

    std::wstring configPath;
    bool installAuto = false;
    bool uninstallAuto = false;
    bool queryAuto = false;
    bool showHistory = false;
    int historyCount = 20;
    bool clearHistory = false;
    bool help = false;
    bool bad = false;
    std::wstring badArg;

    for (int i = 1; i < argc; ++i) {
        std::wstring a = argv[i] ? argv[i] : L"";
        if (a == L"-h" || a == L"--help") help = true;
        else if (a == L"--install-autostart") installAuto = true;
        else if (a == L"--uninstall-autostart") uninstallAuto = true;
        else if (a == L"--query-autostart") queryAuto = true;
        else if (a == L"--clear-history") clearHistory = true;
        else if (a == L"--history") {
            showHistory = true;
            if (i + 1 < argc && argv[i + 1][0] != L'-') {
                historyCount = _wtoi(argv[++i]);
                if (historyCount < 1) historyCount = 20;
            }
        } else if (a == L"--config") {
            if (i + 1 >= argc) { bad = true; badArg = L"--config requires a path"; }
            else configPath = argv[++i];
        } else {
            bad = true;
            badArg = L"unknown option: " + a;
        }
    }
    LocalFree(reinterpret_cast<HLOCAL>(argv));

    if (help) { PrintUsage(); return 0; }
    if (bad) {
        PrintLine(L"ERROR: " + badArg);
        PrintUsage();
        return 2;
    }

    std::wstring exeDir = GetExeDir();
    if (configPath.empty()) configPath = JoinPath(exeDir, L"clipboard.ini");

    // Autostart commands do not need config.
    if (installAuto || uninstallAuto || queryAuto) {
        std::wstring msg;
        bool ok = false;
        std::wstring exePath;
        if (installAuto) {
            GetExePath(exePath);
            ok = ClipSystem::InstallAutostart(exePath, msg);
        } else if (uninstallAuto) {
            ok = ClipSystem::UninstallAutostart(msg);
        } else {
            std::wstring value;
            bool installed = false;
            ok = ClipSystem::QueryAutostart(value, installed, msg);
        }
        PrintLine((ok ? L"OK: " : L"ERROR: ") + msg);
        return ok ? 0 : 1;
    }

    ClipConfig cfg;
    std::string err;
    if (!LoadClipConfig(configPath, exeDir, cfg, err)) {
        PrintLine(L"Config error: " + Utf8ToWide(err));
        PrintLine(L"Config file: " + configPath);
        return 2;
    }

    if (!cfg.logFile.empty()) {
        // Logging is optional; clipboard tool keeps a simple text log.
        // Reuse the existing Logger from the toolkit.
    }

    ClipStore store;
    if (!store.Init(cfg, err)) {
        PrintLine(L"Storage error: " + Utf8ToWide(err));
        return 3;
    }

    if (clearHistory) {
        store.Clear();
        if (cfg.persist) store.SaveNow(err);
        PrintLine(L"History cleared");
        return 0;
    }

    if (showHistory) {
        const auto& entries = store.Entries();
        int n = std::min(historyCount, (int)entries.size());
        for (int i = 0; i < n; ++i) {
            const auto& e = entries[i];
            std::wstring line = std::to_wstring(e.id) + L"  [" + KindName(e.kind) + L"]" +
                                (e.pinned ? L" [固定]" : L"") + L"  " + e.addedAt + L"  " + e.preview;
            PrintLine(line);
        }
        if (n == 0) PrintLine(L"(no history yet)");
        return 0;
    }

    ClipSystem::SingleInstance instance;
    if (!instance.Acquire(L"Local\\MyHandyKit.Clipboard.SingleInstance")) {
        PrintLine(L"ERROR: another instance is already running");
        return 4;
    }

    ULONG_PTR gdiplusToken = 0;
    Gdiplus::GdiplusStartupInput gdiPlusInput;
    Gdiplus::Status gs = Gdiplus::GdiplusStartup(&gdiplusToken, &gdiPlusInput, nullptr);
    if (gs != Gdiplus::Ok) {
        PrintLine(L"ERROR: GDI+ init failed (code " + std::to_wstring((int)gs) + L")");
        return 5;
    }

    ClipMonitor monitor;
    if (!monitor.Init(cfg, store, err)) {
        PrintLine(L"Monitor error: " + Utf8ToWide(err));
        Gdiplus::GdiplusShutdown(gdiplusToken);
        return 6;
    }

    ClipUI ui;
    if (!ui.Init(cfg, store, monitor, err)) {
        PrintLine(L"UI error: " + Utf8ToWide(err));
        Gdiplus::GdiplusShutdown(gdiplusToken);
        return 7;
    }

    PrintLine(L"MyHandyKit.Clipboard running. Hotkey: " + cfg.hotkey.label +
              L" | entries: " + std::to_wstring(store.Size()) + L"/" +
              std::to_wstring(cfg.historyLimit));

    int rc = ui.RunMessageLoop();

    ui.Shutdown();
    monitor.Shutdown();
    store.Shutdown();
    instance.Release();
    Gdiplus::GdiplusShutdown(gdiplusToken);
    return rc;
}
