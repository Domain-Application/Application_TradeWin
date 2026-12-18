// AcSyncDlg.cpp : AutoCount Sync screen. Jobs run in AcSync.exe; this screen edits AUTOCOUNT_SCHEDULE,
// starts a job on demand, lists the invoices by AutoCount state and posts selected ones again.

#include "stdafx.h"
#include "menu.h"
#include "openrs.h"
#include "AutoCountApi.h"
#include "AcSyncDlg.h"

#ifdef _DEBUG
#define new DEBUG_NEW
#undef THIS_FILE
static char THIS_FILE[] = __FILE__;
#endif

static const char *s_jobs[3] = { "PULL", "POST", "COMPARE" };

static CString SqlQ(const CString &s) { CString t = s; t.Replace("'", "''"); return t; }

static CString Clean(CString s)
{
    s.Replace("\r", "");
    s.Replace("\n", " | ");
    s.TrimLeft(); s.TrimRight();
    return s;
}

// how often the jobs run, in words a customer understands
struct AcFreq { const char *label; BOOL every; const char *time; int min; };
static const AcFreq s_freq[] = {
    { "Every 30 minutes",                          TRUE,  "",                               30  },
    { "Every hour",                                TRUE,  "",                               60  },
    { "Every 2 hours",                             TRUE,  "",                               120 },
    { "Every 4 hours",                             TRUE,  "",                               240 },
    { "Once a day, at 06:00",                      FALSE, "06:00",                          0   },
    { "Twice a day, at 06:00 and 18:00",           FALSE, "06:00,18:00",                    0   },
    { "Office hours: 08:00 to 18:00, every 2 hours", FALSE, "08:00,10:00,12:00,14:00,16:00,18:00", 0 },
};
static const int NFREQ = sizeof(s_freq) / sizeof(s_freq[0]);

// the technical result text written by AcSync.exe, in plain words
static CString Plain(CString s)
{
    s = Clean(s);
    s.Replace("Debtor", "Customers");  s.Replace("Creditor", "Suppliers");  s.Replace("GL account", "Accounts");
    s.Replace("Product", "Products");  s.Replace("Location", "Locations");  s.Replace("Productss", "Products");
    s.Replace("Posted ", "Sent ");  s.Replace("not sent", "not sent");  s.Replace("(reason on the sync screen)", "(the reasons are in the list below)");
    s.Replace("DELETED IN AUTOCOUNT", "deleted in AutoCount");  s.Replace("voided", "cancelled");  s.Replace("not readable", "could not check");
    s.Replace("GL account skipped", "Accounts skipped");
    return s;
}

CAcSyncDlg::CAcSyncDlg(CWnd *pParent) : CDialog(CAcSyncDlg::IDD, pParent)
{
    for(int i = 0; i < 3; i++) { m_cEvery[i] = FALSE; m_cMin[i] = 0; m_prevSel[i] = 1; }
}

BEGIN_MESSAGE_MAP(CAcSyncDlg, CDialog)
    ON_BN_CLICKED(IDC_ACS_SAVE, OnSave)
    ON_BN_CLICKED(IDC_ACS_HELP, OnHelp)
    ON_CBN_SELCHANGE(IDC_ACS_MODE1, OnMode1)
    ON_CBN_SELCHANGE(IDC_ACS_MODE2, OnMode2)
    ON_CBN_SELCHANGE(IDC_ACS_MODE3, OnMode3)
    ON_BN_CLICKED(IDC_ACS_REFRESH, OnRefresh)
    ON_CBN_SELCHANGE(IDC_ACS_FILTER, OnFilter)
    ON_BN_CLICKED(IDC_ACS_POSTSEL, OnPostSelected)
    ON_BN_CLICKED(IDC_ACS_RUN1, OnRun1)
    ON_BN_CLICKED(IDC_ACS_RUN2, OnRun2)
    ON_BN_CLICKED(IDC_ACS_RUN3, OnRun3)
    ON_NOTIFY(NM_CUSTOMDRAW, IDC_ACS_LIST, OnCustomDrawList)
    ON_BN_CLICKED(IDC_ACS_EINVPOST, OnPostEinvoiced)        // 2026-12-18 added
END_MESSAGE_MAP()

BOOL CAcSyncDlg::OnInitDialog()
{
    CDialog::OnInitDialog();

    CListCtrl *list = (CListCtrl *)GetDlgItem(IDC_ACS_LIST);
    list->SetExtendedStyle(LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);
    static const char *cols[] = { "Type", "Invoice", "Date", "Customer", "Amount", "Status", "AutoCount No.", "Note" };
    static const int widths[] = { 60, 95, 80, 95, 90, 250, 120, 420 };
    for(int i = 0; i < 8; i++) list->InsertColumn(i, cols[i], i == 4 ? LVCFMT_RIGHT : LVCFMT_LEFT, widths[i]);

    CComboBox *f = (CComboBox *)GetDlgItem(IDC_ACS_FILTER);
    f->AddString("Invoices that need attention");
    f->AddString("Invoices not sent yet");
    f->AddString("All invoices");
    f->SetCurSel(0);
    for(int r = 0; r < 3; r++) {
        CComboBox *m = (CComboBox *)GetDlgItem(IDC_ACS_MODE1 + r);
        for(int k = 0; k < NFREQ; k++) m->AddString(s_freq[k].label);
        m->AddString("Choose my own times...");            // always the last item
        m->SetCurSel(1);
    }

    m_tables = SqlValue("SELECT CASE WHEN OBJECT_ID('dbo.AUTOCOUNT_SCHEDULE') IS NULL OR OBJECT_ID('dbo.AutoCountInvoiceStatus') IS NULL THEN 0 ELSE 1 END") > 0
        ? "" : "The AutoCount tables are not set up yet. Ask your IT person to run 2. AutoCountSync.sql.";
    if(!m_tables.IsEmpty()) {
        SetDlgItemText(IDC_ACS_INFO, m_tables);
        for(int id = IDC_ACS_ENABLE1; id <= IDC_ACS_SAVE; id++) {
            if(id != IDC_ACS_INFO && GetDlgItem(id)) GetDlgItem(id)->EnableWindow(FALSE);
        }
        return TRUE;
    }
    LoadSchedule();
    LoadList();
    return TRUE;
}

void CAcSyncDlg::OnCancel()
{
    if(m_tables.IsEmpty()) SaveSchedule();           // closing keeps what was chosen
    CDialog::OnCancel();
}

void CAcSyncDlg::OnHelp()
{
    AfxMessageBox(
        "WHAT THIS SCREEN DOES\n"
        "TradeWin sends your invoices to AutoCount (your accounting program), so nobody has to type them again.\n\n"
        "THE 3 JOBS\n"
        "1. Update customers, suppliers and products: copies the lists from AutoCount into TradeWin. "
        "Do this after a new customer or product was created in AutoCount.\n"
        "2. Send invoices: sends the invoices that are ready. An invoice is only sent when everything is filled in correctly "
        "(AutoCount customer, product and GL codes). The ones that are not ready are listed below with the reason.\n"
        "3. Check sent invoices: asks AutoCount if the invoices you sent are still there. "
        "If somebody deleted one in AutoCount, it turns red below and you can send it again.\n\n"
        "DO IT NOW\n"
        "Press the button on the right of the job (Update now / Send now / Check now).\n\n"
        "LET TRADEWIN DO IT BY ITSELF\n"
        "Tick Automatic, choose how often, press Save. "
        "(This needs the AutoCount task to be installed on one computer: ask your IT person.)\n\n"
        "THE LIST BELOW\n"
        "Red = deleted in AutoCount. Orange = failed. Grey = not sent yet (the Note says why). Green = sent OK.\n"
        "To send again: click the invoice (hold Ctrl or Shift to pick several) and press 'Send selected invoices again'.",
        MB_ICONINFORMATION);
}

void CAcSyncDlg::LoadSchedule()
{
    for(int r = 0; r < 3; r++) {
        CString q;
        q.Format("SELECT ENABLED, RUN_MODE, ISNULL(RUN_TIME,''), ISNULL(INTERVAL_MIN,0), "
                 "ISNULL(CONVERT(varchar(10),LAST_START,103) + ' ' + CONVERT(varchar(5),LAST_START,108),''), "
                 "ISNULL(LAST_STATUS,''), ISNULL(LAST_MESSAGE,''), "
                 "CASE WHEN RUNNING_SINCE IS NOT NULL AND RUNNING_SINCE >= DATEADD(MINUTE,-30,GETDATE()) THEN 1 ELSE 0 END "
                 "FROM dbo.AUTOCOUNT_SCHEDULE WHERE JOB='%s'", s_jobs[r]);
        OpenRs rs(q);
        if(!rs.bOpen || rs.rows <= 0) continue;
        CheckDlgButton(IDC_ACS_ENABLE1 + r, atoi(rs.dbText(1)) != 0 ? BST_CHECKED : BST_UNCHECKED);

        BOOL every = rs.dbText(2).Left(1) == "I";
        CString t = rs.dbText(3);
        t.TrimRight();
        int mins = atoi(rs.dbText(4));
        int sel = -1;
        for(int k = 0; k < NFREQ; k++) {
            if(s_freq[k].every == every && (every ? s_freq[k].min == mins : t == s_freq[k].time)) { sel = k; break; }
        }
        CComboBox *cb = (CComboBox *)GetDlgItem(IDC_ACS_MODE1 + r);
        if(sel < 0) {                                       // not one of the ready choices: it is the user's own times
            m_cEvery[r] = every; m_cTime[r] = t; m_cMin[r] = mins;
            sel = NFREQ;
        }
        SetCustomLabel(r);
        cb->SetCurSel(sel);
        m_prevSel[r] = sel;

        CString last, st = rs.dbText(6);
        st.TrimRight();
        if(atoi(rs.dbText(8)) != 0) last = "Running now...";
        else if(rs.dbText(5).IsEmpty()) last = "Not done yet";
        else last = "Last done: " + rs.dbText(5) + "  -  " + (st == "S" ? "OK" : st == "P" ? "partly done" : "FAILED") + "\n" + Plain(rs.dbText(7));
        SetDlgItemText(IDC_ACS_LAST1 + r, last);
    }
}

BOOL CAcSyncDlg::SaveSchedule()
{
    for(int r = 0; r < 3; r++) {
        int sel = ((CComboBox *)GetDlgItem(IDC_ACS_MODE1 + r))->GetCurSel();
        BOOL every = FALSE, on = IsDlgButtonChecked(IDC_ACS_ENABLE1 + r) == BST_CHECKED;
        CString t;
        int mins = 0;
        if(sel >= 0 && sel < NFREQ) { every = s_freq[sel].every; t = s_freq[sel].time; mins = s_freq[sel].min; }
        else { every = m_cEvery[r]; t = m_cTime[r]; mins = m_cMin[r]; }
        CString n;
        n.Format("%d", mins);
        CString q;
        q.Format("UPDATE dbo.AUTOCOUNT_SCHEDULE SET ENABLED=%d, RUN_MODE='%c', RUN_TIME=%s, INTERVAL_MIN=%s WHERE JOB='%s'",
            on ? 1 : 0, every ? 'I' : 'D', t.IsEmpty() ? "NULL" : (LPCTSTR)("'" + SqlQ(t) + "'"),
            mins > 0 ? (LPCTSTR)n : "NULL", s_jobs[r]);
        RunSql(q, TRUE);
    }
    return TRUE;
}

void CAcSyncDlg::OnSave()
{
    if(SaveSchedule()) AfxMessageBox("Saved. TradeWin will do the ticked jobs by itself.", MB_ICONINFORMATION);
}

void CAcSyncDlg::LoadList()
{
    CListCtrl *list = (CListCtrl *)GetDlgItem(IDC_ACS_LIST);
    list->SetRedraw(FALSE);
    list->DeleteAllItems();
    m_state.RemoveAll(); m_type.RemoveAll(); m_invoice.RemoveAll();

    int sel = ((CComboBox *)GetDlgItem(IDC_ACS_FILTER))->GetCurSel();
    CString where = sel == 0 ? "STATE_CODE IN ('D','F','E')" : sel == 1 ? "STATE_CODE <> 'P'" : "1=1";
    CString q = "SELECT TOP 3000 INV_TYPE, INVOICE, CONVERT(varchar(10),[DATE],103), ACCODE, CONVERT(varchar(30),AMOUNT), STATE_CODE, STATE_TEXT, "
                "ISNULL(AC_DOCNO,''), ISNULL(MESSAGE,'') FROM dbo.AutoCountInvoiceStatus WHERE " + where +
                " ORDER BY CASE STATE_CODE WHEN 'D' THEN 1 WHEN 'F' THEN 2 WHEN 'E' THEN 3 WHEN 'W' THEN 4 ELSE 5 END, [DATE], INVOICE";
    OpenRs rs(q);
    int n = 0;
    for(; rs.bOpen && rs.rows > 0 && !rs.rs->EndOfFile; rs.rs->MoveNext(), n++) {
        CString type = rs.dbText(1), invoice = rs.dbText(2), code = rs.dbText(6);
        type.TrimRight(); invoice.TrimRight(); code.TrimRight();
        m_type.Add(type); m_invoice.Add(invoice); m_state.Add(code);
        int i = list->InsertItem(n, type == "AP" ? "Purchase" : "Sales");
        list->SetItemText(i, 1, invoice);
        list->SetItemText(i, 2, rs.dbText(3));
        CString cust = rs.dbText(4); cust.TrimRight();
        list->SetItemText(i, 3, cust);
        list->SetItemText(i, 4, rs.dbText(5));
        list->SetItemText(i, 5, code == "D" ? "DELETED in AutoCount - please send again" : code == "F" ? "Failed - see the Note" :
            code == "E" ? "Not sent - see the Note" : code == "W" ? "Waiting to be sent" : "Sent OK");
        list->SetItemText(i, 6, rs.dbText(8));
        list->SetItemText(i, 7, Clean(rs.dbText(9)));
        list->SetItemData(i, n);
    }
    list->SetRedraw(TRUE);

    CString info, q2 = "SELECT STATE_CODE, COUNT(*) FROM dbo.AutoCountInvoiceStatus GROUP BY STATE_CODE";
    int d = 0, f = 0, e = 0, w = 0, p = 0;
    OpenRs c(q2);
    for(; c.bOpen && c.rows > 0 && !c.rs->EndOfFile; c.rs->MoveNext()) {
        CString code = c.dbText(1); code.TrimRight();
        int k = atoi(c.dbText(2));
        if(code == "D") d = k; else if(code == "F") f = k; else if(code == "E") e = k; else if(code == "W") w = k; else if(code == "P") p = k;
    }
    info.Format("Need attention: %d      Waiting to be sent: %d      Sent OK: %d", d + f + e, w, p);
    SetDlgItemText(IDC_ACS_INFO, info);
}

void CAcSyncDlg::OnRefresh() { LoadSchedule(); LoadList(); }
void CAcSyncDlg::OnFilter()  { LoadList(); }

void CAcSyncDlg::OnCustomDrawList(NMHDR *pNMHDR, LRESULT *pResult)
{
    NMLVCUSTOMDRAW *cd = (NMLVCUSTOMDRAW *)pNMHDR;
    *pResult = CDRF_DODEFAULT;
    if(cd->nmcd.dwDrawStage == CDDS_PREPAINT) { *pResult = CDRF_NOTIFYITEMDRAW; return; }
    if(cd->nmcd.dwDrawStage != CDDS_ITEMPREPAINT) return;
    int row = (int)cd->nmcd.lItemlParam;
    if(row < 0 || row >= m_state.GetSize()) return;
    CString st = m_state[row];
    if(st == "D")      { cd->clrText = RGB(190, 0, 0);   cd->clrTextBk = RGB(255, 222, 222); }   // deleted in AutoCount: the loud one
    else if(st == "F") { cd->clrText = RGB(190, 90, 0);  cd->clrTextBk = RGB(255, 240, 215); }
    else if(st == "E") { cd->clrText = RGB(90, 90, 90);  cd->clrTextBk = RGB(240, 240, 240); }
    else if(st == "P") { cd->clrText = RGB(0, 110, 0); }
    *pResult = CDRF_NEWFONT;
}

void CAcSyncDlg::OnPostSelected()
{
    CListCtrl *list = (CListCtrl *)GetDlgItem(IDC_ACS_LIST);
    CStringArray types, invoices;
    int skipped = 0;
    for(POSITION pos = list->GetFirstSelectedItemPosition(); pos; ) {
        int row = (int)list->GetItemData(list->GetNextSelectedItem(pos));
        if(m_state[row] == "P") { skipped++; continue; }
        types.Add(m_type[row]); invoices.Add(m_invoice[row]);
    }
    if(invoices.GetSize() == 0) {
        AfxMessageBox(skipped ? "The selected invoices were already sent." : "Click the invoices you want to send first.", MB_ICONINFORMATION);
        return;
    }
    CString ask;
    ask.Format("Send %d invoice(s) to AutoCount now?", invoices.GetSize());
    if(AfxMessageBox(ask, MB_ICONQUESTION | MB_YESNO) != IDYES) return;

    CWaitCursor wait;
    int ok = 0, bad = 0;
    CString why;
    AcSilent = TRUE;
    for(int i = 0; i < invoices.GetSize(); i++) {
        BOOL purchase = types[i] == "AP";
        AcLastMessage = "";
        AcPostInvoice(invoices[i], purchase);
        if(AcIsPosted(invoices[i], purchase)) ok++;
        else { bad++; if(why.GetLength() < 600) why += "\n" + invoices[i] + ": " + Clean(AcLastMessage).Left(150); }
        Sleep(1500);                    // 100 requests a minute is the AutoCount limit
    }
    AcSilent = FALSE;
    ask.Format("Sent %d, not sent %d.", ok, bad);
    AfxMessageBox(ask + why, bad ? MB_ICONEXCLAMATION : MB_ICONINFORMATION);
    LoadList();
}

void CAcSyncDlg::RunNow(int row)
{
    if(!SaveSchedule()) return;
    char path[MAX_PATH];
    GetModuleFileName(NULL, path, MAX_PATH);
    CString exe = path;
    exe = exe.Left(exe.ReverseFind('\\') + 1) + "AcSync.exe";
    if(GetFileAttributes(exe) == 0xFFFFFFFF) {
        AfxMessageBox("The AutoCount program (AcSync.exe) is not in the TradeWin folder:\n" + exe, MB_ICONSTOP);
        return;
    }
    CString cmd = "\"" + exe + "\" /job=" + s_jobs[row] + " /manual /quiet";
    STARTUPINFO si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    if(!CreateProcess(NULL, cmd.GetBuffer(cmd.GetLength() + 1), NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        cmd.ReleaseBuffer();
        AfxMessageBox("Cannot start the AutoCount program (AcSync.exe).", MB_ICONSTOP);
        return;
    }
    cmd.ReleaseBuffer();
    for(int d1 = IDC_ACS_ENABLE1; d1 <= IDC_ACS_SAVE; d1++) if(GetDlgItem(d1)) GetDlgItem(d1)->EnableWindow(FALSE);
    SetDlgItemText(IDC_ACS_LAST1 + row, "Running now...");
    CWaitCursor wait;
    while(MsgWaitForMultipleObjects(1, &pi.hProcess, FALSE, INFINITE, QS_ALLINPUT) != WAIT_OBJECT_0) {
        MSG msg;
        while(PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessage(&msg); }
    }
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    for(int d2 = IDC_ACS_ENABLE1; d2 <= IDC_ACS_SAVE; d2++) if(GetDlgItem(d2)) GetDlgItem(d2)->EnableWindow(TRUE);
    LoadSchedule();
    LoadList();
    if(code == 2) AfxMessageBox("It did not work. The reason is shown next to the job, and in AcSync.log in the TradeWin folder.", MB_ICONEXCLAMATION);
}

void CAcSyncDlg::OnRun1() { RunNow(0); }
void CAcSyncDlg::OnRun2() { RunNow(1); }
void CAcSyncDlg::OnRun3() { RunNow(2); }

// ---- AutoCount Settings (API URL, book, key, start date) kept in AUTOCOUNT_SETTING; opened from Company Profile ----
BEGIN_MESSAGE_MAP(CAcSettingDlg, CDialog)
    ON_BN_CLICKED(IDC_ACST_SHOW, OnShow)
    ON_EN_CHANGE(IDC_ACST_PREFIX, OnPrefixChange)
    ON_WM_CTLCOLOR()
END_MESSAGE_MAP()

CAcSettingDlg::CAcSettingDlg(CWnd *pParent) : CDialog(CAcSettingDlg::IDD, pParent) {}

BOOL CAcSettingDlg::OnInitDialog()
{
    CDialog::OnInitDialog();
    if(SqlValue("SELECT CASE WHEN OBJECT_ID('dbo.AUTOCOUNT_SETTING') IS NULL THEN 0 ELSE 1 END") <= 0) {
        AfxMessageBox("AUTOCOUNT_SETTING table is missing: run 1. AlterTable_AutoCount.sql first.", MB_ICONEXCLAMATION);
        EndDialog(IDCANCEL);
        return TRUE;
    }
    OpenRs c("SELECT TOP 1 ISNULL(API_URL,''), ISNULL(ACCOUNT_BOOK_ID,''), ISNULL(KEY_ID,''), ISNULL(API_KEY,''), "
        "ISNULL(CONVERT(varchar(10),START_DATE,120),''), ISNULL(TEST_DOCNO_PREFIX,'') FROM dbo.AUTOCOUNT_SETTING ORDER BY PKKEY");
    if(c.bOpen && c.rows > 0 && !c.rs->EndOfFile) {
        for(int i = 0; i < 6; i++) {
            CString t = c.dbText(i + 1);
            t.TrimRight();
            SetDlgItemText(IDC_ACST_URL + i, t);
        }
    }
    ShowMode();
    return TRUE;
}

// there is no separate AutoCount test system: the book is always the real one, "test" only means a prefix in front of the doc no
void CAcSettingDlg::ShowMode()
{
    CString prefix, book, t;
    GetDlgItemText(IDC_ACST_PREFIX, prefix);
    GetDlgItemText(IDC_ACST_BOOK, book);
    prefix.TrimLeft(); prefix.TrimRight();
    if(prefix.IsEmpty()) t.Format("LIVE: invoices are posted into AutoCount book %s with the TradeWin invoice no as the AutoCount document no.", (LPCTSTR)book);
    else t.Format("TEST: document no is posted as %s<invoice no> (e.g. %sINV001), but still into the real AutoCount book %s.", (LPCTSTR)prefix, (LPCTSTR)prefix, (LPCTSTR)book);
    SetDlgItemText(IDC_ACST_MODE, t);
    GetDlgItem(IDC_ACST_MODE)->Invalidate();
}

void CAcSettingDlg::OnPrefixChange()
{
    ShowMode();
}

HBRUSH CAcSettingDlg::OnCtlColor(CDC *pDC, CWnd *pWnd, UINT nCtlColor)
{
    HBRUSH hb = CDialog::OnCtlColor(pDC, pWnd, nCtlColor);
    if(pWnd->GetDlgCtrlID() == IDC_ACST_MODE) {
        CString p;
        GetDlgItemText(IDC_ACST_PREFIX, p);
        p.TrimLeft(); p.TrimRight();
        pDC->SetTextColor(p.IsEmpty() ? RGB(0, 110, 0) : RGB(190, 90, 0));
    }
    return hb;
}

void CAcSettingDlg::OnShow()
{
    CEdit *e = (CEdit *)GetDlgItem(IDC_ACST_APIKEY);
    e->SetPasswordChar(((CButton *)GetDlgItem(IDC_ACST_SHOW))->GetCheck() ? 0 : '*');
    e->Invalidate();
}

void CAcSettingDlg::OnOK()
{
    CString v[6];
    for(int i = 0; i < 6; i++) { GetDlgItemText(IDC_ACST_URL + i, v[i]); v[i].TrimLeft(); v[i].TrimRight(); }
    if(!v[4].IsEmpty() && SqlValue("SELECT ISDATE('" + SqlQ(v[4]) + "')") != 1) {
        AfxMessageBox("Post start date must be a date such as 2026-12-14, or empty.", MB_ICONEXCLAMATION);
        GetDlgItem(IDC_ACST_START)->SetFocus();
        return;
    }
    if(v[0].IsEmpty() || v[1].IsEmpty() || v[2].IsEmpty() || v[3].IsEmpty()) {
        if(AfxMessageBox("API URL, Account Book ID, Key ID or API Key is empty: posting to AutoCount will not work.\nSave anyway?", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    }
    CString q;
    q.Format("IF EXISTS (SELECT 1 FROM dbo.AUTOCOUNT_SETTING) UPDATE dbo.AUTOCOUNT_SETTING SET API_URL=N'%s', ACCOUNT_BOOK_ID=N'%s', KEY_ID=N'%s', API_KEY=N'%s', START_DATE=%s, TEST_DOCNO_PREFIX=%s "
        "ELSE INSERT INTO dbo.AUTOCOUNT_SETTING (API_URL,ACCOUNT_BOOK_ID,KEY_ID,API_KEY,START_DATE,TEST_DOCNO_PREFIX) VALUES (N'%s',N'%s',N'%s',N'%s',%s,%s)",
        (LPCTSTR)SqlQ(v[0]), (LPCTSTR)SqlQ(v[1]), (LPCTSTR)SqlQ(v[2]), (LPCTSTR)SqlQ(v[3]),
        v[4].IsEmpty() ? "NULL" : (LPCTSTR)("'" + SqlQ(v[4]) + "'"), v[5].IsEmpty() ? "NULL" : (LPCTSTR)("N'" + SqlQ(v[5]) + "'"),
        (LPCTSTR)SqlQ(v[0]), (LPCTSTR)SqlQ(v[1]), (LPCTSTR)SqlQ(v[2]), (LPCTSTR)SqlQ(v[3]),
        v[4].IsEmpty() ? "NULL" : (LPCTSTR)("'" + SqlQ(v[4]) + "'"), v[5].IsEmpty() ? "NULL" : (LPCTSTR)("N'" + SqlQ(v[5]) + "'"));
    RunSql(q, TRUE);
    CDialog::OnOK();
}

BEGIN_MESSAGE_MAP(CStkProfile, CStaff)
    ON_BN_CLICKED(IDC_ACS_SETTING, OnAcSetting)
END_MESSAGE_MAP()

void CStkProfile::OnAcSetting()
{
    CAcSettingDlg dlg(this);
    dlg.DoModal();
}

// ---- "Choose my own times..." ----
void CAcSyncDlg::SetCustomLabel(int r)
{
    CComboBox *cb = (CComboBox *)GetDlgItem(IDC_ACS_MODE1 + r);
    int cur = cb->GetCurSel();
    CString lbl = "Choose my own times...";
    if(m_cEvery[r] && m_cMin[r] > 0) lbl.Format("My own: every %d minutes", m_cMin[r]);
    else if(!m_cEvery[r] && !m_cTime[r].IsEmpty()) lbl = "My own: at " + m_cTime[r];
    cb->DeleteString(NFREQ);
    cb->InsertString(NFREQ, lbl);
    if(cur == NFREQ) cb->SetCurSel(NFREQ);
}

void CAcSyncDlg::ModeChanged(int r)
{
    CComboBox *cb = (CComboBox *)GetDlgItem(IDC_ACS_MODE1 + r);
    int sel = cb->GetCurSel();
    if(sel != NFREQ) { m_prevSel[r] = sel; return; }
    CAcTimesDlg d(this);
    if(m_cEvery[r]) d.m_mins = m_cMin[r]; else d.m_times = m_cTime[r];
    if(d.DoModal() != IDOK) { cb->SetCurSel(m_prevSel[r]); return; }
    m_cEvery[r] = d.m_mins > 0;
    m_cMin[r]   = d.m_mins;
    m_cTime[r]  = d.m_mins > 0 ? CString("") : d.m_times;
    SetCustomLabel(r);
    cb->SetCurSel(NFREQ);
    m_prevSel[r] = NFREQ;
}

void CAcSyncDlg::OnMode1() { ModeChanged(0); }
void CAcSyncDlg::OnMode2() { ModeChanged(1); }
void CAcSyncDlg::OnMode3() { ModeChanged(2); }

CAcTimesDlg::CAcTimesDlg(CWnd *pParent) : CDialog(CAcTimesDlg::IDD, pParent), m_mins(0) {}

BOOL CAcTimesDlg::OnInitDialog()
{
    CDialog::OnInitDialog();
    SetDlgItemText(IDC_ACT_TIMES, m_times);
    if(m_mins > 0) SetDlgItemInt(IDC_ACT_MINS, m_mins);
    return TRUE;
}

void CAcTimesDlg::OnOK()
{
    CString t, n;
    GetDlgItemText(IDC_ACT_TIMES, t);
    GetDlgItemText(IDC_ACT_MINS, n);
    t.TrimLeft(); t.TrimRight(); n.TrimLeft(); n.TrimRight();
    int mins = atoi(n);
    if(!t.IsEmpty() && mins > 0) {
        AfxMessageBox("Fill in only one of the two: the times, or the minutes.", MB_ICONEXCLAMATION);
        return;
    }
    if(t.IsEmpty() && mins < 1) {
        AfxMessageBox("Type the times (for example 06:00,12:00,18:00) or the minutes between runs.", MB_ICONEXCLAMATION);
        return;
    }
    if(mins > 0) { m_mins = mins; m_times = ""; CDialog::OnOK(); return; }
    CString clean;                                          // "6:30, 12:00" -> "06:30,12:00"; each time once
    for(int p = 0; p < t.GetLength(); ) {
        int q = t.Find(',', p);
        CString one = t.Mid(p, q < 0 ? t.GetLength() : q - p);
        p = q < 0 ? t.GetLength() : q + 1;
        one.TrimLeft(); one.TrimRight();
        if(one.IsEmpty()) continue;
        int colon = one.Find(':'), h = colon > 0 ? atoi(one.Left(colon)) : -1, m = colon > 0 ? atoi(one.Mid(colon + 1)) : -1;
        if(colon < 1 || colon > 2 || one.GetLength() - colon != 3 || h < 0 || h > 23 || m < 0 || m > 59) {
            AfxMessageBox("Write each time as hour:minute, for example 06:00 or 18:30, separated by commas.", MB_ICONEXCLAMATION);
            return;
        }
        CString hhmm;
        hhmm.Format("%02d:%02d", h, m);
        if(("," + clean + ",").Find("," + hhmm + ",") < 0) clean += (clean.IsEmpty() ? "" : ",") + hhmm;
    }
    if(clean.GetLength() > 100) { AfxMessageBox("Too many times.", MB_ICONEXCLAMATION); return; }
    m_mins = 0;
    m_times = clean;
    CDialog::OnOK();
}

// ---- 2026-12-18 added: "Send all e-invoiced invoices to AutoCount" ----
// Asks From / To (From defaults to the post start date in Company Profile > AutoCount Settings, To to today), then sends every
// invoice in those dates that has a valid e-invoice and is not in AutoCount yet; invoices without one are left out.
// Kept apart so the old buttons stay untouched.
CAcEinvRangeDlg::CAcEinvRangeDlg(CWnd *pParent) : CDialog(CAcEinvRangeDlg::IDD, pParent) {}

void CAcEinvRangeDlg::DoDataExchange(CDataExchange *pDX)
{
    CDialog::DoDataExchange(pDX);
    DDX_DateTimeCtrl(pDX, IDC_ACER_FROM, m_from);
    DDX_DateTimeCtrl(pDX, IDC_ACER_TO, m_to);
}

BOOL CAcEinvRangeDlg::OnInitDialog()
{
    CDialog::OnInitDialog();
    SendDlgItemMessage(IDC_ACER_FROM, DTM_SETFORMAT, 0, (LPARAM)"dd/MM/yyyy");
    SendDlgItemMessage(IDC_ACER_TO, DTM_SETFORMAT, 0, (LPARAM)"dd/MM/yyyy");
    SYSTEMTIME range[2];
    memset(range, 0, sizeof(range));
    m_start.GetAsSystemTime(range[0]);
    SendDlgItemMessage(IDC_ACER_FROM, DTM_SETRANGE, GDTR_MIN, (LPARAM)range);    // From cannot go before the post start date
    SetDlgItemText(IDC_ACER_NOTE, "From cannot be before the post start date " + m_start.Format("%d/%m/%Y") + ".");
    return TRUE;
}

void CAcEinvRangeDlg::OnOK()
{
    if(!UpdateData(TRUE)) return;
    CString f = m_from.Format("%Y%m%d"), t = m_to.Format("%Y%m%d");
    if(f < m_start.Format("%Y%m%d")) {
        AfxMessageBox("From cannot be before the post start date " + m_start.Format("%d/%m/%Y") + ".", MB_ICONEXCLAMATION);
        return;
    }
    if(t < f) { AfxMessageBox("To cannot be before From.", MB_ICONEXCLAMATION); return; }
    CDialog::OnOK();
}

void CAcSyncDlg::OnPostEinvoiced()
{
    if(!m_tables.IsEmpty()) { AfxMessageBox(m_tables, MB_ICONEXCLAMATION); return; }
    CString start = SqlText("SELECT TOP 1 ISNULL(CONVERT(varchar(8),START_DATE,112),'') FROM dbo.AUTOCOUNT_SETTING ORDER BY PKKEY");
    start.TrimRight();
    if(start.GetLength() != 8) {
        AfxMessageBox("The post start date is empty.\nSet it first: Company Profile > AutoCount Settings > Post start date.", MB_ICONEXCLAMATION);
        return;
    }
    CAcEinvRangeDlg range(this);
    range.m_start = CTime(atoi(start.Left(4)), atoi(start.Mid(4, 2)), atoi(start.Right(2)), 0, 0, 0);
    range.m_from  = range.m_start;
    CTime now = CTime::GetCurrentTime();
    range.m_to    = CTime(now.GetYear(), now.GetMonth(), now.GetDay(), 0, 0, 0);
    if(range.DoModal() != IDOK) return;
    CString fromText = range.m_from.Format("%d/%m/%Y"), toText = range.m_to.Format("%d/%m/%Y");

    // valid e-invoice = submitted to LHDN, validated, not cancelled or rejected (same test as EINV_UUID in dbo.AutoCountPostHeader)
    CString einv = "EXISTS (SELECT 1 FROM dbo.EINV_API e WHERE e.REFNO = s.INVOICE AND e.TypeCode = CASE WHEN s.INV_TYPE = 'AP' THEN '11' ELSE '01' END "
                   "AND e.API_FLAG = 1 AND e.DOCUMENT_FLAG = 1 AND ISNULL(e.DOCUMENT_ID,'') <> '' AND e.CANCEL_USER IS NULL AND e.REJECT_USER IS NULL)";
    CString from = " FROM dbo.AutoCountInvoiceStatus s WHERE s.STATE_CODE <> 'P' AND s.[DATE] >= '" + range.m_from.Format("%Y%m%d") +
                   "' AND s.[DATE] < DATEADD(DAY, 1, '" + range.m_to.Format("%Y%m%d") + "') AND ";
    int noEinv = (int)SqlValue("SELECT COUNT(*)" + from + "NOT " + einv);

    CStringArray types, invoices;
    OpenRs rs("SELECT s.INV_TYPE, s.INVOICE" + from + einv + " ORDER BY s.[DATE], s.INVOICE");
    for(; rs.bOpen && rs.rows > 0 && !rs.rs->EndOfFile; rs.rs->MoveNext()) {
        CString t = rs.dbText(1), inv = rs.dbText(2);
        t.TrimRight(); inv.TrimRight();
        types.Add(t); invoices.Add(inv);
    }
    CString ask;
    int n = invoices.GetSize();
    if(n == 0) {
        ask.Format("Nothing to send from %s to %s.\n\nAn invoice is sent only when its e-invoice was submitted and is valid, "
                   "and it is not in AutoCount yet.\nInvoices in these dates without a valid e-invoice: %d.",
                   (LPCTSTR)fromText, (LPCTSTR)toText, noEinv);
        AfxMessageBox(ask, MB_ICONINFORMATION);
        return;
    }
    ask.Format("Send %d invoice(s) dated %s to %s to AutoCount now?\n\n"
               "Only invoices whose e-invoice was submitted and is valid are sent.\n"
               "%d invoice(s) without a valid e-invoice are NOT sent.\n\nThis takes about %d minute(s).",
               n, (LPCTSTR)fromText, (LPCTSTR)toText, noEinv, (n * 3 + 59) / 60);
    if(AfxMessageBox(ask, MB_ICONQUESTION | MB_YESNO) != IDYES) return;

    CWaitCursor wait;
    int ok = 0, bad = 0;
    CString why, step;
    AcSilent = TRUE;
    for(int i = 0; i < n; i++) {
        step.Format("Sending %d of %d: %s ...", i + 1, n, (LPCTSTR)invoices[i]);
        SetDlgItemText(IDC_ACS_INFO, step);
        GetDlgItem(IDC_ACS_INFO)->UpdateWindow();
        BOOL purchase = types[i] == "AP";
        AcLastMessage = "";
        AcPostInvoice(invoices[i], purchase);
        if(AcIsPosted(invoices[i], purchase)) ok++;
        else { bad++; if(why.GetLength() < 600) why += "\n" + invoices[i] + ": " + Clean(AcLastMessage).Left(150); }
        Sleep(1500);                    // 100 requests a minute is the AutoCount limit
    }
    AcSilent = FALSE;
    ask.Format("Sent %d, not sent %d.", ok, bad);
    AfxMessageBox(ask + why, bad ? MB_ICONEXCLAMATION : MB_ICONINFORMATION);
    LoadList();
}
