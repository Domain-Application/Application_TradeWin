// UiTheme.h : colours, fonts and flat drawing helpers shared by the new (Security) screens.
//Notes: docs/CPP_PROGRAMMING_NOTES.md.

#if !defined(UITHEME_H_INCLUDED)
#define UITHEME_H_INCLUDED

#define UI_BG       RGB(241,244,248)
#define UI_BAR      RGB(24,35,56)
#define UI_CARD     RGB(255,255,255)
#define UI_BORDER   RGB(220,226,234)
#define UI_TEXT     RGB(30,41,59)
#define UI_MUTED    RGB(100,116,139)
#define UI_ON_DARK  RGB(226,232,240)
#define UI_BLUE     RGB(37,99,235)
#define UI_GREEN    RGB(22,163,74)
#define UI_AMBER    RGB(217,119,6)
#define UI_RED      RGB(220,38,38)
#define UI_GREY     RGB(148,163,184)

CFont *UiFont(int pixelHeight,BOOL bold=FALSE);
void UiRoundRect(CDC *dc,const CRect &rc,COLORREF fill,COLORREF border,int radius=12,int borderWidth=1);
void UiText(CDC *dc,const CRect &rc,const char *text,CFont *font,COLORREF color,UINT format=DT_LEFT|DT_VCENTER|DT_SINGLELINE);
CFont *UiFitFont(CDC *dc,const char *text,int maxPx,int width,BOOL bold=FALSE);   //largest size (6 px steps) that fits width
int UiTextWidth(CDC *dc,const char *text,CFont *font);
void UiPill(CDC *dc,const CRect &rc,const char *text,COLORREF fill);
//Status card: coloured dot, title, value (e.g. "PLC" / "Offline").
void UiStatusCard(CDC *dc,const CRect &rc,const char *title,const char *value,COLORREF state);

//Off-screen copy of a client area: draw into it; the destructor copies it to the screen in one go (no flicker).
class CUiMemDC : public CDC
{
public:
    CUiMemDC(CDC *target,const CRect &client);
    ~CUiMemDC();
private:
    CDC *m_target;
    CRect m_rc;
    CBitmap m_bmp;
    CBitmap *m_old;
};

//Flat rounded button (BS_OWNERDRAW). Disabled buttons are drawn grey.
class CThemeButton : public CButton
{
public:
    CThemeButton();
    BOOL Create(const char *caption,const CRect &rc,CWnd *parent,UINT id,COLORREF fill,int fontPx=20);
    void SetFill(COLORREF fill);
    virtual void DrawItem(LPDRAWITEMSTRUCT dis);
private:
    void DrawCaption(CDC *dc,const CRect &rc,const CString &caption,COLORREF color);
    COLORREF m_fill;
    int m_fontPx;
};

#endif
