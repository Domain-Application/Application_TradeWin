// MainToolbar.cpp : main toolbar images drawn in code (tile, line icon, label) instead of res\Toolbar.bmp.
//Notes: docs/CPP_PROGRAMMING_NOTES.md, "Main toolbar".

#include "stdafx.h"
#include "menu.h"
#include "UiTheme.h"
#include "MainToolbar.h"

#ifdef _DEBUG
#define new DEBUG_NEW
#undef THIS_FILE
static char THIS_FILE[] = __FILE__;
#endif

#define TB_SS       4               //tiles and icons are drawn 4x larger, then scaled down = smooth edges
#define TB_PAD      7               //CToolBar button = image + 7 px
#define TB_TICKET   RGB(37,99,235)
#define TB_BILL     RGB(13,148,136)
#define TB_TABLE    RGB(124,58,237)
#define TB_REPORT   RGB(217,119,6)
#define TB_WHITE    RGB(255,255,255)

enum { IC_NONE, IC_WEIGH, IC_RECEIVE, IC_DESPATCH, IC_DNOTE, IC_ORDER, IC_INVOICE,
       IC_PERSON, IC_BOX, IC_TRUCK, IC_BARS, IC_ADJUST, IC_REJECT, IC_EXIT };
enum { BR_NONE, BR_FILL, BR_INK, BR_BG };
enum { ST_NORMAL, ST_HOT, ST_DISABLED };

struct TbButton { UINT id; const char *label; int icon; COLORREF accent; };

//IDs as in IDR_MAINFRAME TOOLBAR in menu.rc; colour = menu group (weighing, bill, table, report).
static const TbButton s_buttons[] = {
    { ID00011,  "Receiving",          IC_RECEIVE,  TB_TICKET },
    { ID00012,  "Despatch",           IC_DESPATCH, TB_TICKET },
    { ID00016,  "Scale\nWeighing",    IC_WEIGH,    TB_TICKET },
    { ID00017,  "Scale\nDespatch",    IC_DESPATCH, TB_TICKET },
    { ID00026,  "Public\nWeighing",   IC_WEIGH,    TB_TICKET },
    { ID00021,  "Receiving\nNote",    IC_DNOTE,    TB_BILL },
    { ID00022,  "Despatch\nNote",     IC_DNOTE,    TB_BILL },
    { ID00023,  "Direct\nDelivery",   IC_TRUCK,    TB_BILL },
    { ID00027,  "Goods\nRejected",    IC_REJECT,   TB_BILL },
    { ID00031,  "Purchase\nInvoice",  IC_INVOICE,  TB_TABLE },
    { ID00032,  "Sales\nInvoice",     IC_INVOICE,  TB_TABLE },
    { ID00431,  "Purchase\nOrder",    IC_ORDER,    TB_TABLE },
    { ID00432,  "Sales\nOrder",       IC_ORDER,    TB_TABLE },
    { ID00421,  "Buyer/\nSeller",     IC_PERSON,   TB_TABLE },
    { ID00411,  "Product",            IC_BOX,      TB_TABLE },
    { ID00071,  "Stock\nAdjust",      IC_ADJUST,   TB_REPORT },
    { ID00005,  "Summary\nReport",    IC_BARS,     TB_REPORT },
    { IDD_EXITPROGRAM, "Exit",        IC_EXIT,     UI_RED },
};
static const TbButton s_unknown = { 0, "", IC_NONE, UI_GREY };

static const TbButton &TbFind(UINT id)
{
    for(int i=0; i<sizeof(s_buttons)/sizeof(s_buttons[0]); i++) {
        if(s_buttons[i].id==id) return s_buttons[i];
    }
    return s_unknown;
}

static COLORREF TbMix(COLORREF a,COLORREF b,int pctA)
{
    return RGB((GetRValue(a)*pctA + GetRValue(b)*(100-pctA))/100,
               (GetGValue(a)*pctA + GetGValue(b)*(100-pctA))/100,
               (GetBValue(a)*pctA + GetBValue(b)*(100-pctA))/100);
}

struct TbLayout { int w, h, icon, font, lineH; };

//Label font: largest of 12..10 px where every label line fits; 0 = too narrow, icons only (tooltips keep the names).
static TbLayout TbMeasure(CDC *dc,int w)
{
    TbLayout L;
    L.w = w;
    L.font = 0;
    for(int px=12; px>=10 && !L.font; px--) {
        CFont *old = dc->SelectObject(UiFont(px));
        BOOL fits = TRUE;
        for(int i=0; fits && i<sizeof(s_buttons)/sizeof(s_buttons[0]); i++) {
            CString lines = s_buttons[i].label, line;
            for(int k=0; fits && AfxExtractSubString(line, lines, k, '\n'); k++) {
                fits = dc->GetTextExtent(line).cx <= w - 4;
            }
        }
        dc->SelectObject(old);
        if(fits) L.font = px;
    }
    if(L.font) {
        L.lineH = L.font + 2;
        L.icon = max(20, min(34, w*48/100));
        L.h = 4 + L.icon + 2 + 2*L.lineH + 2;
    }
    else {
        L.lineH = 0;
        L.icon = max(18, min(30, w - 14));
        L.h = w;
    }
    return L;
}

//Draws one icon in a 100x100 design box mapped onto the 4x bitmap.
class CTbPainter
{
public:
    CTbPainter(CDC *dc,const CRect &box,COLORREF ink,COLORREF fill,COLORREF bg) : m_dc(dc), m_box(box)
    {
        LOGBRUSH lb = { BS_SOLID, ink, 0 };
        m_pen.CreatePen(PS_GEOMETRIC | PS_SOLID | PS_ENDCAP_ROUND | PS_JOIN_ROUND, 2*TB_SS, &lb);    //exactly 2 px after scaling
        m_fill.CreateSolidBrush(fill);
        m_ink.CreateSolidBrush(ink);
        m_bg.CreateSolidBrush(bg);
        m_oldPen = dc->SelectObject(&m_pen);
        m_oldBrush = (CBrush *)dc->SelectStockObject(NULL_BRUSH);
    }
    ~CTbPainter() { m_dc->SelectObject(m_oldPen); m_dc->SelectObject(m_oldBrush); }
    void Rect(int l,int t,int r,int b,int brush,int radius=0)
    {
        Use(brush);
        if(radius) m_dc->RoundRect(X(l), Y(t), X(r), Y(b), X(radius)-X(0), X(radius)-X(0));
        else m_dc->Rectangle(X(l), Y(t), X(r), Y(b));
    }
    void Ellipse(int l,int t,int r,int b,int brush) { Use(brush); m_dc->Ellipse(X(l), Y(t), X(r), Y(b)); }
    void Pie(int l,int t,int r,int b,int x1,int y1,int x2,int y2,int brush)
    {
        Use(brush);
        m_dc->Pie(X(l), Y(t), X(r), Y(b), X(x1), Y(y1), X(x2), Y(y2));
    }
    void Line(int x1,int y1,int x2,int y2) { m_dc->MoveTo(X(x1), Y(y1)); m_dc->LineTo(X(x2), Y(y2)); }
    void Poly(const POINT *pts,int n,int brush)
    {
        POINT p[12];
        for(int i=0; i<n && i<12; i++) { p[i].x = X(pts[i].x); p[i].y = Y(pts[i].y); }
        Use(brush);
        m_dc->Polygon(p, min(n, 12));
    }
private:
    //Snapped to whole final pixels, so lines and edges stay sharp after the 4x scale-down.
    int X(int v) const { return m_box.left + (v*m_box.Width()/100 + TB_SS/2)/TB_SS*TB_SS; }
    int Y(int v) const { return m_box.top + (v*m_box.Height()/100 + TB_SS/2)/TB_SS*TB_SS; }
    void Use(int brush)
    {
        if(brush==BR_FILL) m_dc->SelectObject(&m_fill);
        else if(brush==BR_INK) m_dc->SelectObject(&m_ink);
        else if(brush==BR_BG) m_dc->SelectObject(&m_bg);
        else m_dc->SelectStockObject(NULL_BRUSH);
    }
    CDC *m_dc;
    CRect m_box;
    CPen m_pen;
    CBrush m_fill, m_ink, m_bg;
    CPen *m_oldPen;
    CBrush *m_oldBrush;
};

static void TbTruck(CTbPainter &p,int dy)
{
    static const POINT cab[] = { {60,32}, {78,32}, {94,50}, {94,66}, {60,66} };
    static const POINT win[] = { {66,38}, {76,38}, {86,50}, {66,50} };
    POINT c[5], w[4];
    int i;
    for(i=0; i<5; i++) { c[i].x = cab[i].x; c[i].y = cab[i].y + dy; }
    for(i=0; i<4; i++) { w[i].x = win[i].x; w[i].y = win[i].y + dy; }
    p.Rect(6, 22+dy, 60, 66+dy, BR_FILL, 6);
    p.Poly(c, 5, BR_FILL);
    p.Poly(w, 4, BR_INK);
    p.Ellipse(14, 58+dy, 34, 78+dy, BR_BG);
    p.Ellipse(66, 58+dy, 86, 78+dy, BR_BG);
}

static void TbPage(CTbPainter &p)
{
    static const POINT page[] = { {20,6}, {62,6}, {82,26}, {82,94}, {20,94} };
    static const POINT fold[] = { {62,6}, {62,26}, {82,26} };
    p.Poly(page, 5, BR_FILL);
    p.Poly(fold, 3, BR_BG);
    p.Line(32, 42, 70, 42);
    p.Line(32, 56, 70, 56);
}

static void TbChartAxes(CTbPainter &p) { p.Line(8, 8, 8, 92); p.Line(8, 92, 94, 92); }

static void TbDrawIcon(CTbPainter &p,int icon)
{
    switch(icon) {
    case IC_WEIGH:
        TbTruck(p, 0);
        p.Rect(2, 84, 98, 94, BR_INK, 4);
        break;
    case IC_TRUCK:
        TbTruck(p, 10);
        break;
    case IC_RECEIVE:
        TbTruck(p, 0);
        p.Rect(2, 84, 98, 94, BR_INK, 4);
        p.Line(16, 44, 46, 44); p.Line(36, 34, 46, 44); p.Line(36, 54, 46, 44);
        break;
    case IC_DESPATCH:
        TbTruck(p, 0);
        p.Rect(2, 84, 98, 94, BR_INK, 4);
        p.Line(14, 44, 44, 44); p.Line(34, 34, 44, 44); p.Line(34, 54, 44, 44);
        p.Line(70, 20, 94, 20); p.Line(84, 12, 94, 20); p.Line(84, 28, 94, 20);
        break;
    case IC_REJECT:
        TbTruck(p, 10);
        p.Line(18, 34, 46, 62); p.Line(46, 34, 18, 62);
        break;
    case IC_ADJUST:
        p.Rect(8, 36, 64, 92, BR_FILL, 6);
        p.Line(8, 54, 64, 54);
        p.Line(82, 8, 82, 46); p.Line(70, 20, 82, 8); p.Line(94, 20, 82, 8);
        p.Line(82, 92, 82, 54); p.Line(70, 80, 82, 92); p.Line(94, 80, 82, 92);
        break;
    case IC_DNOTE:
        TbPage(p);
        p.Line(36, 76, 46, 84);
        p.Line(46, 84, 66, 66);
        break;
    case IC_INVOICE:
        TbPage(p);
        p.Rect(32, 70, 70, 80, BR_INK);
        break;
    case IC_ORDER: {
        p.Rect(14, 12, 86, 96, BR_FILL, 8);
        p.Rect(34, 4, 66, 20, BR_INK, 4);
        for(int y=40; y<=80; y+=20) { p.Line(26, y, 32, y+6); p.Line(32, y+6, 42, y-6); p.Line(52, y, 74, y); }
        break; }
    case IC_PERSON:
        p.Ellipse(31, 6, 69, 44, BR_FILL);
        p.Rect(12, 52, 88, 98, BR_FILL, 44);
        break;
    case IC_BOX: {
        static const POINT hex[] = { {50,6}, {92,27}, {92,73}, {50,94}, {8,73}, {8,27} };
        static const POINT top[] = { {50,6}, {92,27}, {50,48}, {8,27} };
        p.Poly(hex, 6, BR_FILL);
        p.Poly(top, 4, BR_BG);
        p.Line(50, 48, 50, 94);
        break; }
    case IC_BARS:
        TbChartAxes(p);
        p.Rect(20, 60, 34, 92, BR_INK);
        p.Rect(42, 40, 56, 92, BR_INK);
        p.Rect(64, 18, 78, 92, BR_INK);
        break;
    case IC_EXIT:
        p.Rect(10, 6, 56, 94, BR_FILL, 4);
        p.Ellipse(42, 46, 50, 54, BR_INK);
        p.Line(56, 50, 94, 50);
        p.Line(78, 34, 94, 50);
        p.Line(78, 66, 94, 50);
        break;
    }
}

//One button image: rounded tile, icon (drawn 4x, scaled down with HALFTONE), label lines centred under it.
static void TbDrawButton(CDC *dc,CDC *big,const CRect &rc,const TbLayout &L,const TbButton &b,int state)
{
    COLORREF accent = state==ST_DISABLED ? UI_GREY : b.accent;
    BOOL hot = state==ST_HOT;
    int W = L.w*TB_SS, H = L.h*TB_SS;

    big->FillSolidRect(0, 0, W, H, GetSysColor(COLOR_BTNFACE));
    UiRoundRect(big, CRect(TB_SS/2, TB_SS/2, W - TB_SS/2, H - TB_SS/2),
                hot ? accent : TbMix(accent, TB_WHITE, 10), hot ? accent : TbMix(accent, TB_WHITE, 35), 10*TB_SS, TB_SS);
    CString lines = b.label, line;
    int n = 0;
    while(AfxExtractSubString(line, lines, n, '\n')) n++;
    int blockTop = L.font ? max(2, (L.h - (L.icon + 2 + n*L.lineH))/2) : 0;    //icon + label centred in the tile
    int S = L.icon*TB_SS;
    int top = L.font ? blockTop*TB_SS : (H - S)/2/TB_SS*TB_SS;
    int left = (W - S)/2/TB_SS*TB_SS;
    CRect box(left, top, left + S, top + S);
    {
        CTbPainter p(big, box, hot ? TB_WHITE : accent, hot ? TbMix(TB_WHITE, accent, 45) : TbMix(accent, TB_WHITE, 38),
                     hot ? accent : TB_WHITE);
        TbDrawIcon(p, b.icon);
    }
    dc->SetStretchBltMode(HALFTONE);
    SetBrushOrgEx(dc->m_hDC, 0, 0, NULL);
    dc->StretchBlt(rc.left, rc.top, L.w, L.h, big, 0, 0, W, H, SRCCOPY);
    if(!L.font) return;

    CFont *old = dc->SelectObject(UiFont(L.font));
    dc->SetBkMode(TRANSPARENT);
    dc->SetTextColor(hot ? TB_WHITE : (state==ST_DISABLED ? UI_GREY : RGB(15,23,42)));
    dc->SetTextAlign(TA_CENTER | TA_BASELINE);
    int y = rc.top + blockTop + L.icon + 2;
    for(int k=0; k<n; k++) {
        AfxExtractSubString(line, lines, k, '\n');
        dc->TextOut(rc.left + L.w/2, y + k*L.lineH + (L.lineH + L.font*72/100)/2, line);    //caps centred in the line
    }
    dc->SetTextAlign(TA_LEFT | TA_TOP);
    dc->SelectObject(old);
}

int MainToolbarImageWidth(int clientWidth,int buttons,int extraPx)
{
    if(clientWidth <= 0) clientWidth = GetSystemMetrics(SM_CXSCREEN);
    int w = (clientWidth - 24 - extraPx)/max(1, buttons) - TB_PAD;     //24 = gripper and borders
    return max(36, min(72, w));
}

void MainToolbarApply(CToolBar &bar,int imageWidth,CImageList *lists)
{
    UINT ids[100];
    int images = 0, i;
    memset(ids, 0, sizeof(ids));
    for(i=0; i<bar.GetCount(); i++) {
        UINT id, style;
        int image;
        bar.GetButtonInfo(i, id, style, image);
        if(id && image>=0 && image<100) { ids[image] = id; images = max(images, image + 1); }
    }
    if(!images) return;

    CClientDC screen(&bar);
    CDC dc, big;
    dc.CreateCompatibleDC(&screen);
    big.CreateCompatibleDC(&screen);
    TbLayout L = TbMeasure(&dc, imageWidth);
    CBitmap bigBmp;
    bigBmp.CreateCompatibleBitmap(&screen, L.w*TB_SS, L.h*TB_SS);
    CBitmap *oldBig = big.SelectObject(&bigBmp);

    bar.SetSizes(CSize(L.w + TB_PAD, L.h + TB_PAD), CSize(L.w, L.h));
    for(int state=ST_NORMAL; state<=ST_DISABLED; state++) {
        CBitmap strip;
        strip.CreateCompatibleBitmap(&screen, L.w*images, L.h);
        CBitmap *old = dc.SelectObject(&strip);
        for(i=0; i<images; i++) TbDrawButton(&dc, &big, CRect(i*L.w, 0, (i + 1)*L.w, L.h), L, TbFind(ids[i]), state);
        dc.SelectObject(old);

        CImageList fresh;
        fresh.Create(L.w, L.h, ILC_COLOR24, images, 0);
        fresh.Add(&strip, (CBitmap *)NULL);
        if(state==ST_NORMAL) bar.GetToolBarCtrl().SetImageList(&fresh);
        else if(state==ST_HOT) bar.GetToolBarCtrl().SetHotImageList(&fresh);
        else bar.GetToolBarCtrl().SetDisabledImageList(&fresh);
        lists[state].DeleteImageList();         //the bar now uses the new list
        lists[state].Attach(fresh.Detach());
    }
    big.SelectObject(oldBig);
    bar.Invalidate();
}
