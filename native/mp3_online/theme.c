// The launcher's look (2026-12-08, user picked "A, dark slate"): one dark palette for every page, our own drawing
// for buttons, checkboxes and radio buttons (they still behave and answer like Windows' own: BM_GETCHECK, BM_CLICK,
// BN_CLICKED, so the room code, the controller code and the tests don't change), Windows' dark themes for text
// boxes, drop-down lists and scroll bars, a dark title bar, and our own Yes / No box instead of MessageBox.
// Included by launcher.c (it uses g_win, g_font, g_font_big and S()).
#include <commctrl.h>
#include <uxtheme.h>

// ---- the palette ----
#define TH_BG RGB(27, 29, 35)            // the page
#define TH_HEAD RGB(21, 23, 28)          // the band at the top of the page
#define TH_CARD RGB(34, 37, 45)          // panels (player list, chat, check table)
#define TH_CARD_LINE RGB(44, 48, 58)     // their border and row lines
#define TH_ROW RGB(38, 42, 51)           // every other row
#define TH_SEL RGB(38, 52, 92)           // a picked row
#define TH_FIELD RGB(21, 23, 28)         // text boxes
#define TH_FIELD_LINE RGB(58, 63, 75)    // their border
#define TH_TEXT RGB(230, 232, 238)       // text
#define TH_TEXT2 RGB(154, 163, 181)      // secondary text
#define TH_MUTED RGB(125, 133, 150)      // hints, headings of columns
#define TH_FAINT RGB(91, 98, 114)        // empty, switched off
#define TH_ACCENT RGB(76, 125, 255)      // the one main button of a page, checks, focus
#define TH_ACCENT_HOT RGB(102, 145, 255)
#define TH_ACCENT_DOWN RGB(60, 104, 220)
#define TH_BTN RGB(42, 46, 56)           // other buttons
#define TH_BTN_HOT RGB(52, 57, 69)
#define TH_BTN_DOWN RGB(34, 37, 45)
#define TH_BTN_LINE RGB(58, 63, 75)
#define TH_GOOD RGB(95, 208, 138)
#define TH_BAD RGB(255, 122, 110)
#define TH_WARN RGB(255, 176, 87)
#define TH_YOU RGB(255, 205, 90)         // your own row / lines (gold, as the game's own highlight)
#define TH_HEAD_H 48                     // the top band's height (unscaled)

static HBRUSH g_th_bg, g_th_head, g_th_field, g_th_card;
static HFONT g_th_bold;

static void th_init(void) {
    LOGFONTW lf;
    g_th_bg = CreateSolidBrush(TH_BG);
    g_th_head = CreateSolidBrush(TH_HEAD);
    g_th_field = CreateSolidBrush(TH_FIELD);
    g_th_card = CreateSolidBrush(TH_CARD);
    memset(&lf, 0, sizeof lf);
    lf.lfHeight = -MulDiv(10, g_dpi, 72);
    lf.lfWeight = FW_SEMIBOLD;
    wcscpy(lf.lfFaceName, L"Segoe UI");
    g_th_bold = CreateFontIndirectW(&lf);
}

// A dark title bar (Windows 10 2004+ and 11; older ones keep theirs).
static void th_window(HWND w) {
    HMODULE m = LoadLibraryW(L"dwmapi.dll");
    if (m) {
        HRESULT(WINAPI * set)(HWND, DWORD, LPCVOID, DWORD) =
            (HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD))GetProcAddress(m, "DwmSetWindowAttribute");
        BOOL on = TRUE;
        COLORREF cap = TH_HEAD, txt = TH_TEXT;
        if (set) {
            if (set(w, 20, &on, sizeof on) != S_OK) set(w, 19, &on, sizeof on);  // DWMWA_USE_IMMERSIVE_DARK_MODE
            set(w, 35, &cap, sizeof cap);                                          // DWMWA_CAPTION_COLOR (Windows 11)
            set(w, 36, &txt, sizeof txt);                                          // DWMWA_TEXT_COLOR
        }
    }
}

// Where a control sits: in the top band or on the page (its background).
static int th_in_head(HWND c) {
    RECT r;
    HWND p = GetParent(c);
    if (p != g_win) return 0;
    GetWindowRect(c, &r);
    MapWindowPoints(NULL, p, (POINT*)&r, 2);
    return r.top < S(TH_HEAD_H);
}
static COLORREF th_back(HWND c) { return th_in_head(c) ? TH_HEAD : TH_BG; }

static void th_round(HDC dc, const RECT* r, COLORREF fill, COLORREF line, int rad) {
    HBRUSH b = CreateSolidBrush(fill);
    HPEN p = CreatePen(PS_SOLID, 1, line);
    HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p);
    RoundRect(dc, r->left, r->top, r->right, r->bottom, rad, rad);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(b);
    DeleteObject(p);
}

// ---- buttons, checkboxes, radio buttons: owner-drawn; the kind and state are kept as window properties ----
#define TH_KIND_PUSH 1
#define TH_KIND_MAIN 2   // the main button of its page (was BS_DEFPUSHBUTTON)
#define TH_KIND_CHECK 3
#define TH_KIND_RADIO 4
static int th_kind(HWND c) { return (int)(INT_PTR)GetPropW(c, L"th_kind"); }
static int th_checked(HWND c) { return (int)(INT_PTR)GetPropW(c, L"th_check"); }
static void th_set_checked(HWND c, int on) {
    if (on && th_kind(c) == TH_KIND_RADIO) {  // a radio button: the others of its group go off
        HWND s = c;
        while (!(GetWindowLongW(s, GWL_STYLE) & WS_GROUP) && (s = GetWindow(s, GW_HWNDPREV)) != NULL) {}
        for (s = s ? s : c; s; s = GetWindow(s, GW_HWNDNEXT)) {
            if (s != c && th_kind(s) == TH_KIND_RADIO && th_checked(s)) {
                SetPropW(s, L"th_check", (HANDLE)0);
                InvalidateRect(s, NULL, FALSE);
            }
            {
                HWND n = GetWindow(s, GW_HWNDNEXT);
                if (n && (GetWindowLongW(n, GWL_STYLE) & WS_GROUP)) break;
            }
        }
    }
    SetPropW(c, L"th_check", (HANDLE)(INT_PTR)(on ? 1 : 0));
    InvalidateRect(c, NULL, FALSE);
}

static LRESULT CALLBACK th_btn_proc(HWND c, UINT m, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR ref) {
    int k = th_kind(c);
    (void)id;
    (void)ref;
    switch (m) {
    case WM_MOUSEMOVE:
        if (!GetPropW(c, L"th_hot")) {
            TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, c, 0};
            SetPropW(c, L"th_hot", (HANDLE)1);
            TrackMouseEvent(&t);
            InvalidateRect(c, NULL, FALSE);
        }
        break;
    case WM_MOUSELEAVE:
        RemovePropW(c, L"th_hot");
        InvalidateRect(c, NULL, FALSE);
        break;
    case BM_GETCHECK:
        if (k == TH_KIND_CHECK || k == TH_KIND_RADIO) return th_checked(c) ? BST_CHECKED : BST_UNCHECKED;
        break;
    case BM_SETCHECK:
        if (k == TH_KIND_CHECK || k == TH_KIND_RADIO) {
            th_set_checked(c, wp == BST_CHECKED);
            return 0;
        }
        break;
    case WM_LBUTTONUP:  // a click that counts (released inside while pressed): the check changes first, then
    case WM_KEYUP:      // BN_CLICKED goes to the page as before (space bar too)
        if ((k == TH_KIND_CHECK || k == TH_KIND_RADIO) && (SendMessageW(c, BM_GETSTATE, 0, 0) & BST_PUSHED) &&
            (m == WM_LBUTTONUP || wp == VK_SPACE)) {
            POINT p = {(short)LOWORD(lp), (short)HIWORD(lp)};
            RECT r;
            GetClientRect(c, &r);
            if (m == WM_KEYUP || PtInRect(&r, p)) th_set_checked(c, k == TH_KIND_RADIO ? 1 : !th_checked(c));
        }
        break;
    case WM_NCDESTROY:
        RemovePropW(c, L"th_kind");
        RemovePropW(c, L"th_check");
        RemovePropW(c, L"th_hot");
        RemoveWindowSubclass(c, th_btn_proc, 1);
        break;
    }
    return DefSubclassProc(c, m, wp, lp);
}

static void th_draw_button(const DRAWITEMSTRUCT* d) {
    HWND c = d->hwndItem;
    HDC dc = d->hDC;
    RECT r = d->rcItem;
    int k = th_kind(c), hot = GetPropW(c, L"th_hot") != NULL, down = (d->itemState & ODS_SELECTED) != 0,
        off = (d->itemState & ODS_DISABLED) != 0;
    wchar_t t[160];
    HBRUSH bb = CreateSolidBrush(th_back(c));
    HGDIOBJ of;
    FillRect(dc, &r, bb);
    DeleteObject(bb);
    GetWindowTextW(c, t, 160);
    of = SelectObject(dc, (HFONT)SendMessageW(c, WM_GETFONT, 0, 0));
    SetBkMode(dc, TRANSPARENT);
    if (k == TH_KIND_CHECK || k == TH_KIND_RADIO) {
        int box = S(16), y = (r.top + r.bottom - box) / 2, on = th_checked(c);
        RECT b = {r.left + S(1), y, r.left + S(1) + box, y + box};
        COLORREF fill = on ? (off ? TH_FAINT : TH_ACCENT) : TH_FIELD,
                 line = on ? fill : off ? TH_CARD_LINE : hot ? TH_TEXT2 : TH_BTN_LINE;
        th_round(dc, &b, fill, line, k == TH_KIND_RADIO ? box : S(5));
        if (on && k == TH_KIND_CHECK) {  // the tick
            HPEN p = CreatePen(PS_SOLID, S(2), RGB(255, 255, 255));
            HGDIOBJ op = SelectObject(dc, p);
            MoveToEx(dc, b.left + S(4), b.top + S(8), NULL);
            LineTo(dc, b.left + S(7), b.top + S(11));
            LineTo(dc, b.left + S(12), b.top + S(5));
            SelectObject(dc, op);
            DeleteObject(p);
        } else if (on) {  // the dot
            RECT dt = {b.left + S(5), b.top + S(5), b.right - S(5), b.bottom - S(5)};
            th_round(dc, &dt, RGB(255, 255, 255), RGB(255, 255, 255), box);
        }
        r.left = b.right + S(8);
        SetTextColor(dc, off ? TH_FAINT : TH_TEXT);
        DrawTextW(dc, t, -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    } else {
        int main = k == TH_KIND_MAIN;
        COLORREF fill = off ? TH_BTN_DOWN
                      : main ? (down ? TH_ACCENT_DOWN : hot ? TH_ACCENT_HOT : TH_ACCENT)
                             : (down ? TH_BTN_DOWN : hot ? TH_BTN_HOT : TH_BTN),
                 line = off ? TH_CARD_LINE : main ? fill : TH_BTN_LINE;
        th_round(dc, &r, fill, line, S(8));
        SetTextColor(dc, off ? TH_FAINT : main ? RGB(255, 255, 255) : TH_TEXT);
        DrawTextW(dc, t, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    }
    SelectObject(dc, of);
}

// ---- text boxes: a dark box with a thin border (blue while typing in it) ----
static LRESULT CALLBACK th_edit_proc(HWND c, UINT m, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR ref) {
    (void)id;
    (void)ref;
    if (m == WM_NCPAINT && (GetWindowLongW(c, GWL_STYLE) & WS_BORDER)) {
        LRESULT res = DefSubclassProc(c, m, wp, lp);
        HDC dc = GetWindowDC(c);
        RECT r;
        HBRUSH b = CreateSolidBrush(GetFocus() == c ? TH_ACCENT : TH_FIELD_LINE);
        GetWindowRect(c, &r);
        OffsetRect(&r, -r.left, -r.top);
        FrameRect(dc, &r, b);
        DeleteObject(b);
        ReleaseDC(c, dc);
        return res;
    }
    if (m == WM_SETFOCUS || m == WM_KILLFOCUS) {
        LRESULT res = DefSubclassProc(c, m, wp, lp);
        SetWindowPos(c, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        return res;
    }
    if (m == WM_NCDESTROY) RemoveWindowSubclass(c, th_edit_proc, 2);
    return DefSubclassProc(c, m, wp, lp);
}

// Every control from mk(): its look.
static void th_control(HWND c, const wchar_t* cls, DWORD style) {
    if (!_wcsicmp(cls, L"BUTTON")) {
        DWORD type = style & BS_TYPEMASK;
        int k = type == BS_AUTOCHECKBOX || type == BS_CHECKBOX ? TH_KIND_CHECK
              : type == BS_AUTORADIOBUTTON || type == BS_RADIOBUTTON ? TH_KIND_RADIO
              : type == BS_DEFPUSHBUTTON ? TH_KIND_MAIN : TH_KIND_PUSH;
        SetPropW(c, L"th_kind", (HANDLE)(INT_PTR)k);
        SetWindowLongW(c, GWL_STYLE, (GetWindowLongW(c, GWL_STYLE) & ~BS_TYPEMASK) | BS_OWNERDRAW);
        SetWindowSubclass(c, th_btn_proc, 1, 0);
    } else if (!_wcsicmp(cls, L"EDIT")) {
        SetWindowTheme(c, L"DarkMode_CFD", NULL);
        SetWindowSubclass(c, th_edit_proc, 2, 0);
    } else if (!_wcsicmp(cls, L"COMBOBOX")) {
        SetWindowTheme(c, L"DarkMode_CFD", NULL);
    } else if (!_wcsicmp(cls, L"LISTBOX")) {
        SetWindowTheme(c, L"DarkMode_Explorer", NULL);
    }
}

// Text that is quieter than the rest (hints, notes).
static void th_muted(HWND c) { SetPropW(c, L"th_muted", (HANDLE)1); }

// WM_CTLCOLOR*: the colours of text, text boxes and lists. 0 = not ours.
static LRESULT th_ctlcolor(UINT m, HDC dc, HWND c) {
    wchar_t cls[16] = L"";
    GetClassNameW(c, cls, 16);
    SetBkMode(dc, TRANSPARENT);
    if (m == WM_CTLCOLOREDIT || m == WM_CTLCOLORLISTBOX || (m == WM_CTLCOLORSTATIC && !_wcsicmp(cls, L"Edit"))) {
        SetTextColor(dc, (GetWindowLongW(c, GWL_STYLE) & WS_DISABLED) ? TH_FAINT : TH_TEXT);
        SetBkColor(dc, TH_FIELD);
        SetBkMode(dc, OPAQUE);
        return (LRESULT)g_th_field;
    }
    if (m == WM_CTLCOLORSTATIC || m == WM_CTLCOLORBTN) {
        int head = th_in_head(c);
        SetTextColor(dc, GetPropW(c, L"th_muted") ? TH_MUTED : TH_TEXT);
        SetBkColor(dc, head ? TH_HEAD : TH_BG);
        return (LRESULT)(head ? g_th_head : g_th_bg);
    }
    return 0;
}

// The page: the top band and its line (WM_PAINT, before the focus frame).
static void th_paint_page(HDC dc) {
    RECT r;
    HBRUSH line = CreateSolidBrush(TH_CARD_LINE);
    GetClientRect(g_win, &r);
    r.bottom = S(TH_HEAD_H);
    FillRect(dc, &r, g_th_head);
    r.top = r.bottom;
    r.bottom = r.top + 1;
    FillRect(dc, &r, line);
    DeleteObject(line);
}

// A panel's frame: the card colour with a thin border, drawn by the panels themselves.
static void th_card(HDC dc, const RECT* r) {
    HBRUSH line = CreateSolidBrush(TH_CARD_LINE);
    FillRect(dc, r, g_th_card);
    FrameRect(dc, r, line);
    DeleteObject(line);
}

// ---- our Yes / No (or OK) box, in the same look ----
static int g_th_box_answer;
static HWND g_th_box_label;
static LRESULT CALLBACK th_box_proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_DRAWITEM:
        th_draw_button((const DRAWITEMSTRUCT*)lp);
        return TRUE;
    case WM_CTLCOLORSTATIC:
        SetBkMode((HDC)wp, TRANSPARENT);
        SetTextColor((HDC)wp, TH_TEXT);
        return (LRESULT)g_th_bg;
    case WM_COMMAND:
        if (LOWORD(wp) == IDYES || LOWORD(wp) == IDNO || LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL) {
            g_th_box_answer = LOWORD(wp) == IDCANCEL ? IDNO : LOWORD(wp);
            DestroyWindow(w);
        }
        return 0;
    case WM_CLOSE:
        g_th_box_answer = IDNO;
        DestroyWindow(w);
        return 0;
    }
    return DefWindowProcW(w, m, wp, lp);
}

// text: the question; yes_no: Yes + No, else OK. Returns IDYES / IDNO / IDOK. Modal over the launcher.
static int th_box(const wchar_t* text, int yes_no) {
    static int reg;
    HINSTANCE hi = GetModuleHandleW(NULL);
    HWND w, b1, b2 = NULL;
    RECT pr, tr = {0, 0, S(420), 0};
    HDC dc;
    HGDIOBJ of;
    int cw, ch, tw;
    MSG msg;
    if (!reg) {
        WNDCLASSW wc;
        memset(&wc, 0, sizeof wc);
        wc.lpfnWndProc = th_box_proc;
        wc.hInstance = hi;
        wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
        wc.hbrBackground = g_th_bg;
        wc.hIcon = LoadIconW(hi, MAKEINTRESOURCEW(1));
        wc.lpszClassName = L"mp3online_box";
        RegisterClassW(&wc);
        reg = 1;
    }
    dc = GetDC(g_win);
    of = SelectObject(dc, g_font);
    DrawTextW(dc, text, -1, &tr, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(dc, of);
    ReleaseDC(g_win, dc);
    tw = S(420);
    cw = tw + S(48);
    ch = tr.bottom + S(24 + 24 + 36 + 20);
    {
        RECT r = {0, 0, cw, ch};
        AdjustWindowRect(&r, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE);
        GetWindowRect(g_win, &pr);
        w = CreateWindowExW(WS_EX_DLGMODALFRAME, L"mp3online_box", L"Mario Party 3 online",
                            WS_POPUP | WS_CAPTION | WS_SYSMENU, (pr.left + pr.right - (r.right - r.left)) / 2,
                            (pr.top + pr.bottom - (r.bottom - r.top)) / 2, r.right - r.left, r.bottom - r.top, g_win,
                            NULL, hi, NULL);
    }
    th_window(w);
    g_th_box_label = CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX, S(24), S(24),
                                     tw, tr.bottom, w, NULL, hi, NULL);
    SendMessageW(g_th_box_label, WM_SETFONT, (WPARAM)g_font, 0);
    if (yes_no) {
        b1 = CreateWindowExW(0, L"BUTTON", L"Yes", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                             cw - S(24 + 110 + 10 + 110), ch - S(20 + 36), S(110), S(36), w, (HMENU)IDYES, hi, NULL);
        b2 = CreateWindowExW(0, L"BUTTON", L"No", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                             cw - S(24 + 110), ch - S(20 + 36), S(110), S(36), w, (HMENU)IDNO, hi, NULL);
    } else {
        b1 = CreateWindowExW(0, L"BUTTON", L"OK", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                             cw - S(24 + 110), ch - S(20 + 36), S(110), S(36), w, (HMENU)IDOK, hi, NULL);
    }
    SendMessageW(b1, WM_SETFONT, (WPARAM)g_font, 0);
    th_control(b1, L"BUTTON", BS_DEFPUSHBUTTON);
    if (b2) {
        SendMessageW(b2, WM_SETFONT, (WPARAM)g_font, 0);
        th_control(b2, L"BUTTON", BS_PUSHBUTTON);
    }
    g_th_box_answer = 0;
    EnableWindow(g_win, FALSE);
    ShowWindow(w, SW_SHOW);
    SetFocus(b1);
    while (IsWindow(w) && GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && (msg.wParam == VK_RETURN || msg.wParam == VK_ESCAPE)) {
            HWND f = GetFocus();
            SendMessageW(w, WM_COMMAND, msg.wParam == VK_ESCAPE ? IDCANCEL
                                        : f == b2                ? IDNO
                                        : yes_no                 ? IDYES
                                                                 : IDOK, 0);
            continue;
        }
        if (IsDialogMessageW(w, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    EnableWindow(g_win, TRUE);
    SetForegroundWindow(g_win);
    return g_th_box_answer ? g_th_box_answer : IDNO;
}
