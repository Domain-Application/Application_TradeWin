// UiTheme.cpp : flat drawing helpers for the new screens.
//Notes: docs/CPP_PROGRAMMING_NOTES.md.

#include "stdafx.h"
#include "UiTheme.h"

#ifndef CLEARTYPE_QUALITY
#define CLEARTYPE_QUALITY 5         //not in the VC6 SDK headers
#endif

struct UiFontEntry { int px; BOOL bold; CFont *font; };
static UiFontEntry s_fonts[64];         //room for the sizes CThemeButton steps through when a caption is too wide
static int s_fontCount = 0;

//Fonts live until the program ends; the cache is keyed by size and weight.
CFont *UiFont(int pixelHeight,BOOL bold)
{
    for(int i=0; i<s_fontCount; i++) {
        if(s_fonts[i].px==pixelHeight && s_fonts[i].bold==bold) return s_fonts[i].font;
    }
    CFont *f = new CFont;
    f->CreateFont(-pixelHeight, 0, 0, 0, bold ? FW_BOLD : FW_NORMAL, FALSE, FALSE, FALSE,
                  DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                  DEFAULT_PITCH | FF_SWISS, "Segoe UI");
    if(s_fontCount < (int)(sizeof(s_fonts)/sizeof(s_fonts[0]))) {
        s_fonts[s_fontCount].px = pixelHeight;
        s_fonts[s_fontCount].bold = bold;
        s_fonts[s_fontCount].font = f;
        s_fontCount++;
    }
    return f;
}

CFont *UiFitFont(CDC *dc,const char *text,int maxPx,int width,BOOL bold)
{
    int px = maxPx;
    for(; px > 14; px -= 6) {
        CFont *old = dc->SelectObject(UiFont(px, bold));
        int w = dc->GetTextExtent(text).cx;
        dc->SelectObject(old);
        if(w <= width) break;
    }
    return UiFont(max(px, 14), bold);
}

int UiTextWidth(CDC *dc,const char *text,CFont *font)
{
    CFont *old = dc->SelectObject(font);
    int w = dc->GetTextExtent(text).cx;
    dc->SelectObject(old);
    return w;
}

CUiMemDC::CUiMemDC(CDC *target,const CRect &client)
{
    m_target = target;
    m_rc = client;
    CreateCompatibleDC(target);
    m_bmp.CreateCompatibleBitmap(target, client.Width(), client.Height());
    m_old = SelectObject(&m_bmp);
}

CUiMemDC::~CUiMemDC()
{
    m_target->BitBlt(m_rc.left, m_rc.top, m_rc.Width(), m_rc.Height(), this, m_rc.left, m_rc.top, SRCCOPY);
    SelectObject(m_old);
}

void UiRoundRect(CDC *dc,const CRect &rc,COLORREF fill,COLORREF border,int radius,int borderWidth)
{
    CBrush brush(fill);
    CPen pen(PS_SOLID, borderWidth, border);
    CBrush *oldBrush = dc->SelectObject(&brush);
    CPen *oldPen = dc->SelectObject(&pen);
    dc->RoundRect(rc, CPoint(radius, radius));
    dc->SelectObject(oldBrush);
    dc->SelectObject(oldPen);
}

void UiText(CDC *dc,const CRect &rc,const char *text,CFont *font,COLORREF color,UINT format)
{
    CFont *oldFont = dc->SelectObject(font);
    dc->SetTextColor(color);
    dc->SetBkMode(TRANSPARENT);
    CRect r = rc;
    dc->DrawText(text, -1, r, format | DT_NOPREFIX);
    dc->SelectObject(oldFont);
}

void UiPill(CDC *dc,const CRect &rc,const char *text,COLORREF fill)
{
    UiRoundRect(dc, rc, fill, fill, rc.Height());
    UiText(dc, rc, text, UiFont(14, TRUE), RGB(255,255,255), DT_CENTER|DT_VCENTER|DT_SINGLELINE);
}

void UiStatusCard(CDC *dc,const CRect &rc,const char *title,const char *value,COLORREF state)
{
    UiRoundRect(dc, rc, UI_CARD, UI_BORDER, 12);
    BOOL oneLine = rc.Height() < 48;            //too short for title over value
    int cy = rc.top + rc.Height()/2, dotX = rc.left + (oneLine ? 12 : 18);
    CRect dot(dotX, cy-7, dotX+14, cy+7);
    CBrush brush(state);
    CPen pen(PS_SOLID, 1, state);
    CBrush *oldBrush = dc->SelectObject(&brush);
    CPen *oldPen = dc->SelectObject(&pen);
    dc->Ellipse(dot);
    dc->SelectObject(oldBrush);
    dc->SelectObject(oldPen);

    if(oneLine) {
        CRect line(dotX + 24, rc.top, rc.right - 10, rc.bottom);
        CString head = CString(title) + ":  ";
        int headW = UiTextWidth(dc, head, UiFont(13));
        if(headW + UiTextWidth(dc, value, UiFont(15, TRUE)) > line.Width()) {
            //Narrow card (restored window): title over value in two small lines, so the value keeps the whole width
            CRect t(line.left, rc.top + 2, line.right, cy + 1), v(line.left, cy, line.right, rc.bottom - 2);
            UiText(dc, t, title, UiFont(12), UI_MUTED, DT_LEFT|DT_BOTTOM|DT_SINGLELINE|DT_END_ELLIPSIS);
            UiText(dc, v, value, UiFont(14, TRUE), UI_TEXT, DT_LEFT|DT_TOP|DT_SINGLELINE|DT_END_ELLIPSIS);
            return;
        }
        UiText(dc, line, head, UiFont(13), UI_MUTED, DT_LEFT|DT_VCENTER|DT_SINGLELINE);
        line.left += headW;
        UiText(dc, line, value, UiFont(15, TRUE), UI_TEXT, DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS);
        return;
    }
    CRect titleRc(rc.left+46, rc.top+8, rc.right-14, cy);
    CRect valueRc(rc.left+46, cy-2, rc.right-14, rc.bottom-8);
    UiText(dc, titleRc, title, UiFont(13), UI_MUTED, DT_LEFT|DT_BOTTOM|DT_SINGLELINE|DT_END_ELLIPSIS);
    UiText(dc, valueRc, value, UiFont(18, TRUE), UI_TEXT, DT_LEFT|DT_TOP|DT_SINGLELINE|DT_END_ELLIPSIS);
}

CThemeButton::CThemeButton()
{
    m_fill = UI_BLUE;
    m_fontPx = 20;
}

BOOL CThemeButton::Create(const char *caption,const CRect &rc,CWnd *parent,UINT id,COLORREF fill,int fontPx)
{
    m_fill = fill;
    m_fontPx = fontPx;
    return CButton::Create(caption, WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_OWNERDRAW, rc, parent, id);
}

void CThemeButton::SetFill(COLORREF fill)
{
    if(fill==m_fill) return;
    m_fill = fill;
    Invalidate(FALSE);
}

void CThemeButton::DrawItem(LPDRAWITEMSTRUCT dis)
{
    CDC *dc = CDC::FromHandle(dis->hDC);
    CRect rc = dis->rcItem;
    BOOL disabled = (dis->itemState & ODS_DISABLED) != 0;
    BOOL pressed  = (dis->itemState & ODS_SELECTED) != 0;

    dc->FillSolidRect(rc, UI_BG);
    COLORREF fill = disabled ? RGB(203,213,225) : m_fill;
    if(pressed) fill = RGB(GetRValue(fill)*4/5, GetGValue(fill)*4/5, GetBValue(fill)*4/5);
    UiRoundRect(dc, rc, fill, fill, 14);

    CString caption;
    GetWindowText(caption);
    if((dis->itemState & ODS_FOCUS) && !disabled) {
        CRect focus = rc;
        focus.DeflateRect(5, 5);
        UiRoundRect(dc, focus, fill, RGB(255,255,255), 10, 1);
    }
    DrawCaption(dc, rc, caption, disabled ? RGB(100,116,139) : RGB(255,255,255));
}

//Largest size up to m_fontPx that fits on one line (smaller screens, more buttons); below 13 px the caption wraps
//onto two lines instead, so it is never cut off.
void CThemeButton::DrawCaption(CDC *dc,const CRect &rc,const CString &caption,COLORREF color)
{
    CRect inner = rc;
    inner.DeflateRect(8, 4);
    for(int px = m_fontPx; px >= 13; px--) {
        CFont *old = dc->SelectObject(UiFont(px, TRUE));
        int width = dc->GetTextExtent(caption).cx;
        dc->SelectObject(old);
        if(width <= inner.Width()) {
            UiText(dc, rc, caption, UiFont(px, TRUE), color, DT_CENTER|DT_VCENTER|DT_SINGLELINE);
            return;
        }
    }
    CFont *font = UiFont(max(13, m_fontPx * 3 / 4), TRUE);
    CRect calc = inner;
    CFont *old = dc->SelectObject(font);
    dc->DrawText(caption, -1, calc, DT_CENTER|DT_WORDBREAK|DT_CALCRECT|DT_NOPREFIX);
    dc->SelectObject(old);
    CRect r(inner.left, rc.top + (rc.Height() - calc.Height()) / 2, inner.right, rc.bottom);
    UiText(dc, r, caption, font, color, DT_CENTER|DT_WORDBREAK);
}
