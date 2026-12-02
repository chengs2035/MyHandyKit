#include "clipboard/clip_ui.h"
#include "clipboard/clip_system.h"
#include "common/util.h"

#include <gdiplus.h>
#include <commctrl.h>

namespace {

const wchar_t* kMainClass = L"MyHandyKitClipboardMain";
const wchar_t* kPanelClass = L"MyHandyKitClipboardPanel";

// Synthesize a key press/release pair via SendInput (more reliable than the
// legacy keybd_event, which some sessions/UIPI levels drop).
static void SendKey(WORD vk) {
    INPUT down{};
    down.type = INPUT_KEYBOARD;
    down.ki.wVk = vk;
    INPUT up = down;
    up.ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(1, &down, sizeof(INPUT));
    SendInput(1, &up, sizeof(INPUT));
}

LRESULT CALLBACK MainProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    ClipUI* self = nullptr;
    if (msg == WM_CREATE) {
        self = (ClipUI*)((CREATESTRUCTW*)lp)->lpCreateParams;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)self);
    } else {
        self = (ClipUI*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    }
    if (self) return self->WndProc(hwnd, msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT CALLBACK PanelProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    ClipUI* self = (ClipUI*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    if (self) return self->WndProc(hwnd, msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

bool ClipUI::Init(const ClipConfig& cfg, ClipStore& store, ClipMonitor& monitor,
                  std::string& err) {
    cfg_ = const_cast<ClipConfig*>(&cfg);
    store_ = &store;
    monitor_ = &monitor;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = MainProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = kMainClass;
    RegisterClassExW(&wc);

    hwnd_ = CreateWindowExW(0, kMainClass, L"MyHandyKit Clipboard", 0, 0, 0, 0, 0,
                            HWND_MESSAGE, nullptr, wc.hInstance, this);
    if (!hwnd_) {
        err = "cannot create message window";
        return false;
    }

    WNDCLASSEXW pc{};
    pc.cbSize = sizeof(pc);
    pc.lpfnWndProc = PanelProc;
    pc.hInstance = wc.hInstance;
    pc.lpszClassName = kPanelClass;
    pc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    RegisterClassExW(&pc);

    font_ = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei");
    smallFont_ = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei");

    monitor_->SetWindow(hwnd_);

    UINT mods = ClipSystem::HotkeyModifiers(cfg_->hotkey);
    hotkeyRegistered_ = RegisterHotKey(hwnd_, 1, mods, cfg_->hotkey.key) != FALSE;

    nid_.cbSize = sizeof(nid_);
    nid_.hWnd = hwnd_;
    nid_.uID = 1;
    nid_.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE;
    nid_.uCallbackMessage = WM_TRAYICON;
    nid_.hIcon = LoadIcon(GetModuleHandleW(nullptr), MAKEINTRESOURCE(1));
    if (!nid_.hIcon) nid_.hIcon = LoadIcon(nullptr, IDI_APPLICATION);
    wcscpy_s(nid_.szTip, L"MyHandyKit 剪贴板历史");
    trayAdded_ = Shell_NotifyIconW(NIM_ADD, &nid_) != FALSE;

    return true;
}

void ClipUI::Shutdown() {
    if (hotkeyRegistered_) UnregisterHotKey(hwnd_, 1);
    if (trayAdded_) Shell_NotifyIconW(NIM_DELETE, &nid_);
    if (panel_) DestroyWindow(panel_);
    if (font_) DeleteObject(font_);
    if (smallFont_) DeleteObject(smallFont_);
    if (hwnd_) DestroyWindow(hwnd_);
}

int ClipUI::RunMessageLoop() {
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (PreTranslateMessage(msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}

bool ClipUI::PreTranslateMessage(const MSG& msg) {
    if (!panelVisible_ || !panel_) return false;

    // Right-click on the list: show item-specific menu. Child controls do not
    // bubble WM_RBUTTONUP to the parent, so intercept it here.
    if (msg.message == WM_RBUTTONUP && msg.hwnd == list_) {
        POINT pt = msg.pt;
        LRESULT r = SendMessageW(list_, LB_ITEMFROMPOINT, 0, MAKELPARAM(pt.x, pt.y));
        if (HIWORD(r) == 0 && LOWORD(r) < visibleIds_.size()) {
            selected_ = (int)LOWORD(r);
            SendMessageW(list_, LB_SETCURSEL, selected_, 0);
        }
        menuOpen_ = true;
        ShowItemContextMenu(pt, selected_);
        menuOpen_ = false;
        return true;
    }

    if (msg.message != WM_KEYDOWN && msg.message != WM_SYSKEYDOWN) return false;
    if (msg.hwnd != panel_ && msg.hwnd != search_ && msg.hwnd != list_ &&
        !IsChild(panel_, msg.hwnd)) return false;

    // Let the search box keep normal text editing keys (letters, digits,
    // Backspace, Home/End) so typing a filter still works.
    bool inSearch = (msg.hwnd == search_);
    WPARAM key = msg.wParam;

    switch (key) {
        case VK_ESCAPE:
            HidePanel();
            return true;
        case VK_UP:
            MoveSelection(-1);
            return true;
        case VK_DOWN:
            MoveSelection(1);
            return true;
        case VK_PRIOR:
            MoveSelection(-5);
            return true;
        case VK_NEXT:
            MoveSelection(5);
            return true;
        case VK_HOME:
            if (!inSearch) { SelectAt(0); return true; }
            break;
        case VK_END:
            if (!inSearch) { SelectAt((int)visibleIds_.size() - 1); return true; }
            break;
        case VK_RETURN:
            OnListClick(selected_, false);
            return true;
        case VK_DELETE:
            DeleteSelected();
            return true;
        case VK_F2:
            TogglePinned(selected_);
            return true;
    }
    return false;
}

void ClipUI::BuildPanel(HWND parent) {
    int w = cfg_->panelWidth;
    int h = cfg_->panelHeight;
    RECT wa{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int x = (wa.right + wa.left - w) / 2;
    int y = (wa.bottom + wa.top - h) / 2;

    panel_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, kPanelClass, L"剪贴板历史",
                             WS_POPUP | WS_BORDER | WS_CLIPCHILDREN,
                             x, y, w, h, parent, nullptr, GetModuleHandleW(nullptr), this);
    SetWindowLongPtrW(panel_, GWLP_USERDATA, (LONG_PTR)this);

    search_ = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                              WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                              10, 10, w - 20, 26, panel_, (HMENU)IDC_SEARCH,
                              GetModuleHandleW(nullptr), nullptr);
    SendMessageW(search_, WM_SETFONT, (WPARAM)font_, TRUE);

    list_ = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", L"",
                            WS_CHILD | WS_VISIBLE | LBS_OWNERDRAWFIXED |
                            LBS_HASSTRINGS | WS_VSCROLL | LBS_NOTIFY,
                            10, 44, w - 20, h - 84, panel_, (HMENU)IDC_LIST,
                            GetModuleHandleW(nullptr), nullptr);
    SendMessageW(list_, WM_SETFONT, (WPARAM)font_, TRUE);

    status_ = CreateWindowExW(0, L"STATIC", L"",
                              WS_CHILD | WS_VISIBLE | SS_LEFT,
                              12, h - 34, w - 24, 22, panel_, (HMENU)IDC_STATUS,
                              GetModuleHandleW(nullptr), nullptr);
    SendMessageW(status_, WM_SETFONT, (WPARAM)smallFont_, TRUE);

    RefreshList();
}

int ClipUI::ItemHeight() const {
    return cfg_->thumbSize + 14;
}

void ClipUI::RefreshList() {
    if (!list_) return;

    wchar_t query[512]{};
    GetWindowTextW(search_, query, 512);
    std::wstring q = ToLowerWide(TrimWide(query));

    visibleIds_.clear();
    SendMessageW(list_, LB_RESETCONTENT, 0, 0);

    for (const auto& e : store_->Entries()) {
        if (!q.empty()) {
            std::wstring hay = ToLowerWide(e.preview + L" " + e.text);
            if (hay.find(q) == std::wstring::npos) continue;
        }
        visibleIds_.push_back(e.id);
        SendMessageW(list_, LB_ADDSTRING, 0, (LPARAM)(e.preview.c_str()));
    }
    if (selected_ >= (int)visibleIds_.size()) selected_ = 0;
    if (!visibleIds_.empty())
        SendMessageW(list_, LB_SETCURSEL, selected_, 0);
    UpdateStatus();
}

void ClipUI::UpdateStatus() {
    if (!status_) return;
    size_t pinned = 0;
    for (const auto& e : store_->Entries()) if (e.pinned) ++pinned;
    std::wstring s = L"共 " + std::to_wstring(store_->Entries().size()) + L" 条" +
                     L"（固定 " + std::to_wstring(pinned) + L"） · " +
                     cfg_->hotkey.label + L" 下一项 · Enter 粘贴到原窗口 · F2 固定 · Del 删除 · Esc 关闭";
    SetWindowTextW(status_, s.c_str());
}

void ClipUI::DrawItem(LPDRAWITEMSTRUCT dis) {
    if (dis->itemID == (UINT)-1 || dis->itemID >= visibleIds_.size()) return;
    const ClipEntry* e = store_->Find(visibleIds_[dis->itemID]);
    if (!e) return;

    HDC dc = dis->hDC;
    RECT rc = dis->rcItem;
    bool selected = (dis->itemState & ODS_SELECTED) != 0;
    int th = cfg_->thumbSize;
    int pad = 6;

    HBRUSH bg = selected ? CreateSolidBrush(RGB(200, 220, 245)) :
                           CreateSolidBrush(RGB(255, 255, 255));
    FillRect(dc, &rc, bg);
    DeleteObject(bg);

    // Thumbnail area.
    RECT thumb{ rc.left + pad, rc.top + pad, rc.left + pad + th, rc.top + pad + th };
    HBRUSH tb = CreateSolidBrush(RGB(235, 235, 235));
    FillRect(dc, &thumb, tb);
    DeleteObject(tb);

    if (e->kind == ClipKind::Image && !e->mediaFile.empty()) {
        Gdiplus::Bitmap* bmp = Gdiplus::Bitmap::FromFile(store_->MediaPath(e->mediaFile).c_str());
        if (bmp) {
            Gdiplus::Graphics g(dc);
            g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            double scale = std::min((double)th / bmp->GetWidth(), (double)th / bmp->GetHeight());
            int dw = (int)(bmp->GetWidth() * scale);
            int dh = (int)(bmp->GetHeight() * scale);
            g.DrawImage(bmp, thumb.left + (th - dw) / 2, thumb.top + (th - dh) / 2, dw, dh);
            delete bmp;
        }
    } else {
        const wchar_t* glyph = L"T";
        if (e->kind == ClipKind::Files) glyph = L"F";
        else if (e->kind == ClipKind::Html) glyph = L"H";
        HFONT old = (HFONT)SelectObject(dc, font_);
        SetTextColor(dc, RGB(90, 90, 120));
        SetBkMode(dc, TRANSPARENT);
        DrawTextW(dc, glyph, -1, &thumb, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(dc, old);
    }

    // Text lines.
    RECT tr{ thumb.right + 10, rc.top + pad, rc.right - pad, rc.bottom - pad };
    HFONT oldFont = (HFONT)SelectObject(dc, font_);
    SetTextColor(dc, selected ? RGB(0, 0, 0) : RGB(40, 40, 40));
    SetBkMode(dc, TRANSPARENT);

    std::wstring line1 = std::wstring(KindName(e->kind)) + (e->pinned ? L" [固定]" : L"");
    DrawTextW(dc, line1.c_str(), -1, &tr, DT_LEFT | DT_TOP | DT_SINGLELINE);

    RECT tr2 = tr;
    tr2.top += 18;
    std::wstring line2 = e->preview;
    if (line2.size() > 120) line2 = line2.substr(0, 120) + L"...";
    DrawTextW(dc, line2.c_str(), -1, &tr2, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_END_ELLIPSIS);

    SelectObject(dc, oldFont);

    if (dis->itemState & ODS_FOCUS) DrawFocusRect(dc, &rc);
}

void ClipUI::OnListClick(int index, bool pinAction) {
    if (index < 0 || index >= (int)visibleIds_.size()) return;
    unsigned long long id = visibleIds_[index];
    if (pinAction) {
        const ClipEntry* e = store_->Find(id);
        if (e) {
            store_->SetPinned(id, !e->pinned);
            if (cfg_->persist) { std::string err; store_->SaveNow(err); }
        }
        RefreshList();
        return;
    }
    if (monitor_->WriteToClipboard(id)) {
        RestoreAndPaste();
    }
}

void ClipUI::ShowContextMenu(HWND hwnd, POINT pt, int index) {
    HMENU menu = CreatePopupMenu();
    (void)index;   // tray menu is global; per-item actions live in the panel
    AppendMenuW(menu, MF_STRING, IDM_OPEN, L"打开面板");
    AppendMenuW(menu, MF_STRING, IDM_CLEAR_UNPINNED, L"清空未固定项");
    AppendMenuW(menu, MF_STRING, IDM_CLEAR_ALL, L"清空全部");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_EXIT, L"退出");
    menuOpen_ = true;
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
    menuOpen_ = false;
    DestroyMenu(menu);
}

void ClipUI::ShowItemContextMenu(POINT pt, int index) {
    HMENU menu = CreatePopupMenu();
    if (index >= 0 && index < (int)visibleIds_.size()) {
        const ClipEntry* e = store_->Find(visibleIds_[index]);
        AppendMenuW(menu, MF_STRING, IDM_PIN, e && e->pinned ? L"取消固定 (F2)" : L"固定 (F2)");
        AppendMenuW(menu, MF_STRING, IDM_DELETE, L"删除此条 (Del)");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    }
    AppendMenuW(menu, MF_STRING, IDM_CLEAR_UNPINNED, L"清空未固定项");
    AppendMenuW(menu, MF_STRING, IDM_CLEAR_ALL, L"清空全部");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_EXIT, L"退出");
    SetForegroundWindow(panel_);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, panel_, nullptr);
    DestroyMenu(menu);
    PostMessageW(panel_, WM_NULL, 0, 0);   // let the menu dismiss cleanly
}

void ClipUI::SelectAt(int index) {
    if (visibleIds_.empty()) return;
    selected_ = std::max(0, std::min((int)visibleIds_.size() - 1, index));
    SendMessageW(list_, LB_SETCURSEL, selected_, 0);
}

void ClipUI::MoveSelection(int delta) {
    if (visibleIds_.empty()) return;
    int n = (int)visibleIds_.size();
    selected_ = (selected_ + delta) % n;
    if (selected_ < 0) selected_ += n;
    SendMessageW(list_, LB_SETCURSEL, selected_, 0);
}

void ClipUI::TogglePinned(int index) {
    if (index < 0 || index >= (int)visibleIds_.size()) return;
    unsigned long long id = visibleIds_[index];
    const ClipEntry* e = store_->Find(id);
    if (!e) return;
    store_->SetPinned(id, !e->pinned);
    if (cfg_->persist) { std::string err; store_->SaveNow(err); }
    RefreshList();
    SelectAt(index);
}

void ClipUI::DeleteSelected() {
    if (selected_ < 0 || selected_ >= (int)visibleIds_.size()) return;
    store_->Delete(visibleIds_[selected_]);
    if (cfg_->persist) { std::string err; store_->SaveNow(err); }
    if (selected_ >= (int)visibleIds_.size()) selected_ = (int)visibleIds_.size() - 1;
    RefreshList();
    SelectAt(selected_);
}

void ClipUI::OnKeyDown(WPARAM key, bool inSearch) {
    switch (key) {
        case VK_ESCAPE: HidePanel(); break;
        case VK_RETURN: OnListClick(selected_, false); break;
        case VK_UP:     MoveSelection(-1); break;
        case VK_DOWN:   MoveSelection(1); break;
        case VK_DELETE: DeleteSelected(); break;
        case VK_F2:     TogglePinned(selected_); break;
        case VK_HOME:   if (!inSearch) SelectAt(0); break;
        case VK_END:    if (!inSearch) SelectAt((int)visibleIds_.size() - 1); break;
    }
}

void ClipUI::ShowPanel() {
    // Capture the window the user was working in BEFORE we steal foreground.
    if (!panelVisible_) {
        HWND fg = GetForegroundWindow();
        GUITHREADINFO gti{};
        gti.cbSize = sizeof(gti);
        DWORD tid = GetWindowThreadProcessId(fg, nullptr);
        GetGUIThreadInfo(tid, &gti);
        if (fg && fg != hwnd_ && fg != panel_ && IsWindow(fg)) {
            restoreHwnd_ = fg;
            restoreFocus_ = gti.hwndFocus && IsWindow(gti.hwndFocus) ? gti.hwndFocus : fg;
        } else {
            restoreHwnd_ = nullptr;
            restoreFocus_ = nullptr;
        }
    }
    if (!panel_) BuildPanel(hwnd_);
    RefreshList();
    ShowWindow(panel_, SW_SHOW);
    SetForegroundWindow(panel_);
    SetFocus(search_);
    panelVisible_ = true;
}

void ClipUI::HidePanel() {
    if (panel_ && IsWindowVisible(panel_)) ShowWindow(panel_, SW_HIDE);
    panelVisible_ = false;
    if (cfg_->clearSearchOnClose && search_) SetWindowTextW(search_, L"");
}

void ClipUI::RestoreAndPaste() {
    HidePanel();

    HWND target = restoreHwnd_;
    HWND focusTarget = (restoreFocus_ && IsWindow(restoreFocus_)) ? restoreFocus_ : target;
    restoreHwnd_ = nullptr;
    restoreFocus_ = nullptr;

    if (!cfg_->autoPaste || !target || !IsWindow(target) ||
        target == hwnd_ || target == panel_) return;

    // Bring the original window back to the foreground. Windows restricts
    // SetForegroundWindow across processes; attaching to its input queue
    // (and a synthetic ALT tap) is the standard workaround.
    DWORD targetTid = GetWindowThreadProcessId(target, nullptr);
    DWORD currentTid = GetCurrentThreadId();
    bool attached = (targetTid && targetTid != currentTid &&
                     AttachThreadInput(currentTid, targetTid, TRUE) != FALSE);

    SendKey(VK_MENU);   // release foreground lock
    SetForegroundWindow(target);
    if (attached) {
        SetFocus(focusTarget);   // restore focus to the actual control (EDIT, etc.)
        AttachThreadInput(currentTid, targetTid, FALSE);
    }
    Sleep(120);   // let the target process activation

    // Preferred path: real Ctrl+V keystrokes into the focused window.
    // Fallback: if the foreground could not be restored (e.g. automation
    // sessions or foreground-lock restrictions), post WM_PASTE straight to
    // the focused control — it does not require the window to be foreground.
    if (GetForegroundWindow() == target || GetAncestor(GetForegroundWindow(), GA_ROOT) == target) {
        INPUT keys[4] = {};
        keys[0].type = INPUT_KEYBOARD; keys[0].ki.wVk = VK_CONTROL;
        keys[1].type = INPUT_KEYBOARD; keys[1].ki.wVk = 'V';
        keys[2].type = INPUT_KEYBOARD; keys[2].ki.wVk = 'V'; keys[2].ki.dwFlags = KEYEVENTF_KEYUP;
        keys[3].type = INPUT_KEYBOARD; keys[3].ki.wVk = VK_CONTROL; keys[3].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(4, keys, sizeof(INPUT));
    } else if (focusTarget && IsWindow(focusTarget)) {
        SendMessageTimeoutW(focusTarget, WM_PASTE, 0, 0,
                            SMTO_ABORTIFHUNG, 500, nullptr);
    }
}

void ClipUI::TogglePanel() {
    if (panelVisible_) HidePanel();
    else ShowPanel();
}

LRESULT ClipUI::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE:
            return 0;

        case WM_CLIPBOARDUPDATE:
            monitor_->OnClipboardUpdate();
            if (panelVisible_) RefreshList();
            return 0;

        case WM_HOTKEY:
            // Cold: open panel. Hot: advance to next entry (wraps around).
            // Use Esc to close — this makes one hotkey enough to browse.
            if (panelVisible_) MoveSelection(1);
            else ShowPanel();
            return 0;

        case WM_TRAYICON:
            if ((UINT)lp == WM_LBUTTONUP || (UINT)lp == WM_LBUTTONDBLCLK) {
                if (cfg_->trayClickPanel) TogglePanel();
            } else if ((UINT)lp == WM_RBUTTONUP) {
                POINT pt{};
                GetCursorPos(&pt);
                SetForegroundWindow(hwnd_);
                ShowContextMenu(hwnd, pt, -1);
                PostMessageW(hwnd, WM_NULL, 0, 0);
            }
            return 0;

        case WM_COMMAND: {
            int id = LOWORD(wp);
            int code = HIWORD(wp);
            if (code == EN_CHANGE && LOWORD(wp) == IDC_SEARCH) {
                selected_ = 0;
                RefreshList();
                return 0;
            }
            if (code == LBN_SELCHANGE && LOWORD(wp) == IDC_LIST) {
                selected_ = (int)SendMessageW(list_, LB_GETCURSEL, 0, 0);
                return 0;
            }
            if (code == LBN_DBLCLK && LOWORD(wp) == IDC_LIST) {
                OnListClick(selected_, false);
                return 0;
            }
            switch (id) {
                case IDM_OPEN:      ShowPanel(); break;
                case IDM_CLEAR_UNPINNED:
                    store_->ClearUnpinned();
                    if (cfg_->persist) { std::string err; store_->SaveNow(err); }
                    if (panelVisible_) RefreshList();
                    break;
                case IDM_CLEAR_ALL:
                    store_->Clear();
                    if (cfg_->persist) { std::string err; store_->SaveNow(err); }
                    if (panelVisible_) RefreshList();
                    break;
                case IDM_EXIT:
                    PostQuitMessage(0);
                    break;
                case IDM_PIN:
                    TogglePinned(selected_);
                    break;
                case IDM_DELETE:
                    DeleteSelected();
                    break;
            }
            return 0;
        }

        case WM_DRAWITEM:
            if ((int)wp == IDC_LIST) DrawItem((LPDRAWITEMSTRUCT)lp);
            return TRUE;

        case WM_MEASUREITEM: {
            LPMEASUREITEMSTRUCT mis = (LPMEASUREITEMSTRUCT)lp;
            if ((int)wp == IDC_LIST) mis->itemHeight = ItemHeight();
            return TRUE;
        }

        case WM_KEYDOWN:
            OnKeyDown(wp, hwnd == search_);
            return 0;

        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE && hwnd == panel_ && !menuOpen_) {
                HidePanel();
            }
            return 0;

        case WM_DESTROY:
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
