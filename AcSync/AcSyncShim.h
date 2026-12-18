// AcSyncShim.h : lets ..\AutoCountApi.cpp (written for menu.exe) compile in the console exe AcSync.exe.
// The three menu headers it includes are switched off, and the few menu functions it uses are provided here:
// SqlText / SqlValue / RunSql / OpenRs on its own ADO connection, user.dat[1], and AfxMessageBox that logs
// instead of showing a dialog (a question is always answered Yes).
#if !defined(ACSYNC_SHIM_H_INCLUDED)
#define ACSYNC_SHIM_H_INCLUDED

#define AFX_STDAFX_H__D6EA9608_A1F2_11D0_8F37_945AC87D3839__INCLUDED_
#define AFX_MENU_H__D6EA9606_A1F2_11D0_8F37_945AC87D3839__INCLUDED_
#define AFX_OPENRS_H__B777C182_0785_11D3_BD5E_A31FA7CFA924__INCLUDED_

#include <afxwin.h>
#include <afxcoll.h>
#include <comdef.h>
#import "c:\PROGRAM FILES (x86)\COMMON FILES\SYSTEM\ADO\MSADO60.TLB" no_namespace rename("EOF", "EndOfFile")

extern _ConnectionPtr cnn;

class OpenRs {
public:
    OpenRs(CString sql);
    ~OpenRs();
    CString dbText(int field);              // 1-based, "" for NULL
    _RecordsetPtr rs;
    long rows;
    BOOL bOpen;
};

CString SqlText(CString sql, int fld = 1, _ConnectionPtr cn = NULL);
double  SqlValue(CString sql, int fld = 1, _ConnectionPtr cn = NULL);
BOOL    RunSql(const char *sql, BOOL showError = FALSE, BOOL rollBack = FALSE, _ConnectionPtr cn = NULL);

struct AcShimUser { const char *dat[4]; };
extern AcShimUser user;

int AcMsg(const char *text, UINT flags = 0);
#define AfxMessageBox AcMsg

class AcNoCursor { };
#define CWaitCursor AcNoCursor

#endif
