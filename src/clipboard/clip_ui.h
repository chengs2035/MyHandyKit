#pragma once
#include "clipboard/clip_types.h"
#include "clipboard/clip_config.h"
#include "clipboard/clip_store.h"
#include "clipboard/clip_monitor.h"

// Owns the tray icon, hotkey, and floating history panel.
// All windows live on the GUI thread and are driven by RunMessageLoop().
class ClipUI {
public:
    bool Init(const ClipConfig& cfg, ClipStore& store, ClipMonitor& monitor,
              std::string& err);
    void Shutdown();
    int  RunMessageLoop();

    // Called by the main window proc.
    LRESULT WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

    void ShowPanel();
    void HidePanel();
    void TogglePanel();

    // Called from the message loop before TranslateMessage/DispatchMessage.
    // Returns true when the message was consumed.
    bool PreTranslateMessage(const MSG& msg);

private:
    static constexpr UINT WM_TRAYICON = WM_APP + 1;
    static constexpr int  IDM_OPEN = 1001;
    static constexpr int  IDM_CLEAR_UNPINNED = 1002;
    static constexpr int  IDM_CLEAR_ALL = 1003;
    static constexpr int  IDM_SETTINGS = 1004;
    static constexpr int  IDM_EXIT = 1005;
    static constexpr int  IDM_PIN = 1006;
    static constexpr int  IDM_DELETE = 1007;
    static constexpr int  IDC_SEARCH = 2001;
    static constexpr int  IDC_LIST = 2002;
    static constexpr int  IDC_STATUS = 2003;

    void BuildPanel(HWND parent);
    void RefreshList();
    void DrawItem(LPDRAWITEMSTRUCT dis);
    int  ItemHeight() const;
    void OnListClick(int index, bool pinAction);
    void OnKeyDown(WPARAM key, bool inSearch);
    void MoveSelection(int delta);
    void SelectAt(int index);
    void TogglePinned(int index);
    void DeleteSelected();
    void ShowContextMenu(HWND hwnd, POINT pt, int index);
    void ShowItemContextMenu(POINT pt, int index);
    void UpdateStatus();
    void RestoreAndPaste();

    ClipConfig* cfg_ = nullptr;
    ClipStore* store_ = nullptr;
    ClipMonitor* monitor_ = nullptr;

    HWND hwnd_ = nullptr;       // hidden main message window
    HWND panel_ = nullptr;      // floating panel
    HWND search_ = nullptr;
    HWND list_ = nullptr;
    HWND status_ = nullptr;
    HFONT font_ = nullptr;
    HFONT smallFont_ = nullptr;
    NOTIFYICONDATAW nid_{};
    bool trayAdded_ = false;
    bool hotkeyRegistered_ = false;
    bool panelVisible_ = false;
    bool menuOpen_ = false;     // suppress WM_ACTIVATE auto-close while a menu is up
    HWND restoreHwnd_ = nullptr;  // foreground window before the panel was opened
    HWND restoreFocus_ = nullptr; // focused control inside that window (e.g. an EDIT)
    std::vector<unsigned long long> visibleIds_;   // filtered list, maps listbox index -> id
    int selected_ = 0;
};
