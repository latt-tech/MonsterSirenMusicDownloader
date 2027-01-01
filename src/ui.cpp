#include "ui.h"

namespace ui {

static HFONT g_body = nullptr, g_bold = nullptr, g_small = nullptr, g_title = nullptr;
static HBRUSH g_bgBrush = nullptr, g_surfaceBrush = nullptr;

COLORREF Bg() { return RGB(244, 246, 250); }
COLORREF Surface() { return RGB(255, 255, 255); }
COLORREF Text() { return RGB(32, 37, 50); }
COLORREF Muted() { return RGB(114, 122, 140); }
COLORREF Accent() { return RGB(204, 48, 68); }

static HFONT MakeFont(int height, int weight) {
    return CreateFontW(height, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
}

void InitFonts() {
    if (g_body) return;
    g_body = MakeFont(-16, FW_NORMAL);
    g_bold = MakeFont(-16, FW_BOLD);
    g_small = MakeFont(-13, FW_NORMAL);
    g_title = MakeFont(-24, FW_BOLD);
    g_bgBrush = CreateSolidBrush(Bg());
    g_surfaceBrush = CreateSolidBrush(Surface());
}

HBRUSH BgBrush() { InitFonts(); return g_bgBrush; }
HBRUSH SurfaceBrush() { InitFonts(); return g_surfaceBrush; }
HFONT BodyFont() { InitFonts(); return g_body; }
HFONT BoldFont() { InitFonts(); return g_bold; }
HFONT SmallFont() { InitFonts(); return g_small; }
HFONT TitleFont() { InitFonts(); return g_title; }

static WNDPROC g_oldBtnProc = nullptr;
static const wchar_t kPropHover[] = L"ModernBtnHover";
static const wchar_t kPropPrimary[] = L"ModernBtnPrimary";
static const wchar_t kPropOldProc[] = L"ModernBtnOldProc";

static LRESULT CALLBACK ModernBtnProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    WNDPROC oldProc = reinterpret_cast<WNDPROC>(GetPropW(hwnd, kPropOldProc));
    if (msg == WM_MOUSEMOVE) {
        if (!GetPropW(hwnd, kPropHover)) {
            SetPropW(hwnd, kPropHover, reinterpret_cast<HANDLE>(1));
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&tme);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
    } else if (msg == WM_MOUSELEAVE) {
        RemovePropW(hwnd, kPropHover);
        InvalidateRect(hwnd, nullptr, FALSE);
    } else if (msg == WM_ENABLE) {
        InvalidateRect(hwnd, nullptr, FALSE);
    } else if (msg == WM_DESTROY) {
        RemovePropW(hwnd, kPropHover);
        RemovePropW(hwnd, kPropOldProc);
    }
    return CallWindowProcW(oldProc, hwnd, msg, wp, lp);
}

HWND MakeButton(HWND parent, const wchar_t* text, int id, bool primary) {
    InitFonts();
    HWND h = CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                             0, 0, 100, 32, parent, reinterpret_cast<HMENU>(static_cast<intptr_t>(id)), nullptr, nullptr);
    if (!h) return nullptr;
    SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(g_body), TRUE);
    SetPropW(h, kPropPrimary, reinterpret_cast<HANDLE>(primary ? 1 : 0));
    WNDPROC oldProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(h, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(ModernBtnProc)));
    (void)g_oldBtnProc;
    SetPropW(h, kPropOldProc, reinterpret_cast<HANDLE>(oldProc));
    return h;
}

void DrawButton(const DRAWITEMSTRUCT* dis) {
    InitFonts();
    bool primary = GetPropW(dis->hwndItem, kPropPrimary) != nullptr;
    bool hover = GetPropW(dis->hwndItem, kPropHover) != nullptr;
    bool pressed = (dis->itemState & ODS_SELECTED) != 0;
    bool disabled = (dis->itemState & ODS_DISABLED) != 0;

    COLORREF fill = Surface(), border = RGB(216, 221, 232), text = Text();
    if (primary) {
        fill = pressed ? RGB(174, 35, 53) : (hover ? RGB(220, 74, 92) : Accent());
        border = fill;
        text = RGB(255, 255, 255);
    } else {
        fill = pressed ? RGB(232, 236, 244) : (hover ? RGB(240, 243, 249) : Surface());
        border = hover ? RGB(190, 199, 218) : border;
    }
    if (disabled) {
        fill = RGB(236, 238, 243);
        border = RGB(224, 228, 236);
        text = RGB(160, 166, 180);
    }

    HDC mem = CreateCompatibleDC(dis->hDC);
    int w = dis->rcItem.right - dis->rcItem.left;
    int h = dis->rcItem.bottom - dis->rcItem.top;
    HBITMAP bmp = CreateCompatibleBitmap(dis->hDC, w, h);
    HGDIOBJ oldBmp = SelectObject(mem, bmp);

    RECT rc{0, 0, w, h};
    HBRUSH bgBrush = CreateSolidBrush(Bg());
    FillRect(mem, &rc, bgBrush);
    DeleteObject(bgBrush);
    HBRUSH bodyBrush = CreateSolidBrush(fill);
    HBRUSH oldBrush = static_cast<HBRUSH>(SelectObject(mem, bodyBrush));
    HPEN pen = CreatePen(PS_SOLID, 1, border);
    HPEN oldPen = static_cast<HPEN>(SelectObject(mem, pen));
    RoundRect(mem, 0, 0, w - 1, h - 1, 12, 12);
    SelectObject(mem, oldBrush);
    SelectObject(mem, oldPen);
    DeleteObject(bodyBrush);
    DeleteObject(pen);

    wchar_t caption[256] = {};
    GetWindowTextW(dis->hwndItem, caption, ARRAYSIZE(caption));
    SetBkMode(mem, TRANSPARENT);
    SetTextColor(mem, text);
    HFONT font = reinterpret_cast<HFONT>(SendMessageW(dis->hwndItem, WM_GETFONT, 0, 0));
    HGDIOBJ oldFont = SelectObject(mem, font ? font : g_body);
    DrawTextW(mem, caption, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(mem, oldFont);

    BitBlt(dis->hDC, dis->rcItem.left, dis->rcItem.top, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
}

LRESULT ListViewCustomDraw(NMLVCUSTOMDRAW* cd) {
    switch (cd->nmcd.dwDrawStage) {
        case CDDS_PREPAINT:
            return CDRF_NOTIFYITEMDRAW;
        case CDDS_ITEMPREPAINT: {
            HWND lv = cd->nmcd.hdr.hwndFrom;
            bool selected = (ListView_GetItemState(lv, static_cast<int>(cd->nmcd.dwItemSpec), LVIS_SELECTED) != 0);
            if (selected) {
                cd->clrTextBk = RGB(251, 232, 235);
                cd->clrText = RGB(150, 28, 44);
            } else {
                cd->clrTextBk = (cd->nmcd.dwItemSpec % 2 == 0) ? Surface() : RGB(247, 249, 252);
                cd->clrText = Text();
            }
            return CDRF_NEWFONT;
        }
    }
    return CDRF_DODEFAULT;
}

void StyleListView(HWND lv, HFONT font) {
    ListView_SetExtendedListViewStyle(lv, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
    ListView_SetBkColor(lv, Surface());
    ListView_SetTextColor(lv, Text());
    ListView_SetTextBkColor(lv, Surface());
    // 通过空白小图标行映像把行高撑到 34px，增加呼吸感
    HIMAGELIST img = ImageList_Create(1, 34, ILC_COLOR32, 1, 1);
    ListView_SetImageList(lv, img, LVSIL_SMALL);
    HWND header = ListView_GetHeader(lv);
    if (header && font) SendMessageW(header, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
}

} // namespace ui
