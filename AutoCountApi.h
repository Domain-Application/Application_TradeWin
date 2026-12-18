// AutoCountApi.h : post TradeWin invoices to AutoCount Cloud Accounting (Integration API)
#if !defined(AUTOCOUNTAPI_H__INCLUDED_)
#define AUTOCOUNTAPI_H__INCLUDED_

#if _MSC_VER > 1000
#pragma once
#endif

extern BOOL    AcSilent;        // TRUE = AcPostInvoice / AcCheckInvoice show no dialog (batch use)
extern CString AcLastMessage;   // the message that would have been shown

struct AcResponse {
    int     status;     // HTTP status, 0 = no response
    CString location;   // Location header (POST 201)
    CString body;       // response body (ANSI)
    CString error;      // WinInet error text when status is 0
};

BOOL    AcRequest(const char *method, const char *path, const CString &json, AcResponse &r);
CString AcJsonGet(const CString &json, const char *key);
BOOL    AcIsPosted(const char *invoice, BOOL purchase);
CString AcStatusText(const char *invoice, BOOL purchase);
void    AcPostInvoice(const char *invoice, BOOL purchase);
void    AcCheckInvoice(const char *invoice, BOOL purchase);
int     AcAutoRefresh(const char *invoice, BOOL purchase);   // silent, short timeout; -1 = AutoCount not reachable
void    AcTestConnection();

// batch jobs run by AcSync.exe: 0 = ok, 1 = partly, 2 = failed; summary = one line for the log
int     AcPullMaster(CString &summary);
int     AcPostBatch(CString &summary);
int     AcCompareAll(CString &summary);

#endif
