#pragma once
#include "clipboard/clip_types.h"
#include "clipboard/clip_config.h"
#include "clipboard/clip_store.h"

// Monitors clipboard changes via a hidden HWND_MESSAGE window and
// AddClipboardFormatListener (Vista+). Must live on the GUI thread.
class ClipMonitor {
public:
    bool Init(const ClipConfig& cfg, ClipStore& store, std::string& err);
    void Shutdown();

    // Binds the listener to the UI window (call once after window creation).
    void SetWindow(HWND hwnd);

    // Called from WM_CLIPBOARDUPDATE by the UI window's WndProc.
    void OnClipboardUpdate();

    // Writes a history entry to the clipboard for pasting.
    bool WriteToClipboard(unsigned long long id);

    // Call before writing to the clipboard so this tool's own write is not
    // recorded as a new history entry.
    void BeginSelfWrite();
    void EndSelfWrite();

    // Static window proc message hook, called by clip_ui's WndProc.
    static constexpr UINT WM_CLIPBOARD_UPDATE = WM_APP + 0x100;

private:
    bool Capture(std::string& err);

    ClipConfig* cfg_ = nullptr;
    ClipStore*  store_ = nullptr;
    HWND        hwnd_ = nullptr;
    bool        listening_ = false;
    bool        selfWriting_ = false;
    std::wstring lastHash_;
    unsigned long long lastId_ = 0;
};
