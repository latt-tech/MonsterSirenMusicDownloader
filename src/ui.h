#pragma once
#include <windows.h>
#include <commctrl.h>

namespace ui {

COLORREF Bg();
COLORREF Surface();
COLORREF Text();
COLORREF Muted();
COLORREF Accent();

HBRUSH BgBrush();
HBRUSH SurfaceBrush();
HFONT BodyFont();
HFONT BoldFont();
HFONT SmallFont();
HFONT TitleFont();
void InitFonts();

// 创建带悬停效果的圆角扁平按钮
HWND MakeButton(HWND parent, const wchar_t* text, int id, bool primary);
void DrawButton(const DRAWITEMSTRUCT* dis);

// ListView 现代配色（CDRF_NEWFONT）
LRESULT ListViewCustomDraw(NMLVCUSTOMDRAW* cd);
void StyleListView(HWND lv, HFONT font);

} // namespace ui
