// AutoCountApi.h : post TradeWin invoices to AutoCount Cloud Accounting (Integration API)
#if !defined(AUTOCOUNTAPI_H__INCLUDED_)
#define AUTOCOUNTAPI_H__INCLUDED_

#if _MSC_VER > 1000
#pragma once
#endif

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

#endif
