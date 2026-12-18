// AcSyncDlg.h : AutoCount Sync screen - schedule master, run now, invoices that need attention.
// Jobs run in AcSync.exe (Windows task or the Run now buttons); notes: ToBeUpdate20261209\README_AutoCount.md, "Sync".
#if !defined(ACSYNCDLG_H__INCLUDED_)
#define ACSYNCDLG_H__INCLUDED_

#if _MSC_VER > 1000
#pragma once
#endif

#include "staff.h"

class CAcSettingDlg : public CDialog
{
public:
    CAcSettingDlg(CWnd *pParent = NULL);
    enum { IDD = IDD_ACSETTING };

protected:
    virtual BOOL OnInitDialog();
    virtual void OnOK();
    afx_msg void OnShow();
    afx_msg void OnPrefixChange();
    afx_msg HBRUSH OnCtlColor(CDC *pDC, CWnd *pWnd, UINT nCtlColor);
    DECLARE_MESSAGE_MAP()

private:
    void ShowMode();
};

// Company Profile screen with the extra "AutoCount Settings..." button
class CStkProfile : public CStaff
{
public:
    CStkProfile(UINT IDD, DB *pdf, int Idx, CWnd *pParent = NULL) : CStaff(IDD, pdf, Idx, pParent) {}

protected:
    afx_msg void OnAcSetting();
    DECLARE_MESSAGE_MAP()
};

class CAcTimesDlg : public CDialog
{
public:
    CAcTimesDlg(CWnd *pParent = NULL);
    enum { IDD = IDD_ACTIMES };
    CString m_times;                    // "06:00,12:00" (normalised)
    int m_mins;                         // minutes between runs, 0 = not used

protected:
    virtual BOOL OnInitDialog();
    virtual void OnOK();
};

// 2026-12-18 added: From / To dates for "Send all e-invoiced invoices to AutoCount"; From may not be before the post start date
class CAcEinvRangeDlg : public CDialog
{
public:
    CAcEinvRangeDlg(CWnd *pParent = NULL);
    enum { IDD = IDD_ACEINVRANGE };
    CTime m_start, m_from, m_to;

protected:
    virtual BOOL OnInitDialog();
    virtual void DoDataExchange(CDataExchange *pDX);
    virtual void OnOK();
};

class CAcSyncDlg : public CDialog
{
public:
    CAcSyncDlg(CWnd *pParent = NULL);
    enum { IDD = IDD_ACSYNC };

protected:
    virtual BOOL OnInitDialog();
    virtual void OnCancel();
    afx_msg void OnHelp();
    afx_msg void OnMode1();
    afx_msg void OnMode2();
    afx_msg void OnMode3();
    afx_msg void OnSave();
    afx_msg void OnRefresh();
    afx_msg void OnFilter();
    afx_msg void OnPostSelected();
    afx_msg void OnRun1();
    afx_msg void OnRun2();
    afx_msg void OnRun3();
    afx_msg void OnCustomDrawList(NMHDR *pNMHDR, LRESULT *pResult);
    afx_msg void OnPostEinvoiced();     // 2026-12-18 added: send every e-invoiced invoice from the post start date to today
    DECLARE_MESSAGE_MAP()

private:
    void LoadSchedule();
    BOOL SaveSchedule();
    void LoadList();
    void RunNow(int row);
    BOOL m_cEvery[3];                   // a schedule that is none of the choices in the list is kept as "Custom"
    CString m_cTime[3];
    int m_cMin[3];
    int m_prevSel[3];
    void ModeChanged(int row);
    void SetCustomLabel(int row);
    CString m_tables;               // "" when the AutoCount sync tables exist, else the reason they do not
    CStringArray m_state, m_type, m_invoice;     // per list row: state code, AR/AP, invoice no
};

#endif
