// AutoCountApi.cpp : post TradeWin invoices to AutoCount Cloud Accounting (Integration API)
// Design and proven AutoCount behaviour: ToBeUpdate20261209\README_AutoCount.md

#include "stdafx.h"
#include "menu.h"
#include "openrs.h"
#include "AutoCountApi.h"
#include <wininet.h>
#include <math.h>
#pragma comment(lib, "wininet.lib")

#ifdef _DEBUG
#define new DEBUG_NEW
#undef THIS_FILE
static char THIS_FILE[] = __FILE__;
#endif

// code page conversion; AutoCount sends and expects UTF-8
static CString Recode(const char *s, int len, UINT fromCp, UINT toCp)
{
    if(len <= 0) return "";
    int wn = MultiByteToWideChar(fromCp, 0, s, len, NULL, 0);
    WCHAR *w = new WCHAR[wn + 1];
    MultiByteToWideChar(fromCp, 0, s, len, w, wn);
    int n = WideCharToMultiByte(toCp, 0, w, wn, NULL, 0, NULL, NULL);
    CString out;
    WideCharToMultiByte(toCp, 0, w, wn, out.GetBuffer(n + 1), n, NULL, NULL);
    out.ReleaseBuffer(n);
    delete [] w;
    return out;
}

static CString Trimmed(const char *s)
{
    CString t = s;
    t.TrimLeft(); t.TrimRight();
    return t;
}

static CString SqlQuote(const CString &s)
{
    CString t = s;
    t.Replace("'", "''");
    return t;
}

static CString JsonStr(const CString &s)
{
    CString t;
    for(int i = 0; i < s.GetLength(); i++) {
        unsigned char c = (unsigned char)s[i];
        if(c == '"' || c == '\\') { t += '\\'; t += (char)c; }
        else if(c == '\n') t += "\\n";
        else if(c == '\r') t += "\\r";
        else if(c == '\t') t += "\\t";
        else if(c < 0x20) { CString u; u.Format("\\u%04x", c); t += u; }
        else t += (char)c;
    }
    return "\"" + t + "\"";
}

static CString UrlEncode(const CString &s)
{
    CString t;
    for(int i = 0; i < s.GetLength(); i++) {
        unsigned char c = (unsigned char)s[i];
        if(isalnum(c) || c == '-' || c == '_' || c == '.') t += (char)c;
        else { CString h; h.Format("%%%02X", c); t += h; }
    }
    return t;
}

static CString UrlDecode(const CString &s)
{
    CString t;
    for(int i = 0; i < s.GetLength(); i++) {
        if(s[i] == '%' && i + 2 < s.GetLength()) {
            t += (char)strtol(s.Mid(i + 1, 2), NULL, 16);
            i += 2;
        }
        else t += s[i];
    }
    return t;
}

// value of the first "key": in a JSON text, string or number; "" when absent or null
CString AcJsonGet(const CString &json, const char *key)
{
    CString k;
    k.Format("\"%s\":", key);
    int p = json.Find(k);
    if(p < 0) return "";
    p += k.GetLength();
    while(p < json.GetLength() && json[p] == ' ') p++;
    if(p >= json.GetLength()) return "";
    CString v;
    if(json[p] == '"') {
        for(p++; p < json.GetLength() && json[p] != '"'; p++) {
            if(json[p] == '\\' && p + 1 < json.GetLength()) p++;
            v += json[p];
        }
        return v;
    }
    for(; p < json.GetLength() && json[p] != ',' && json[p] != '}' && json[p] != ']'; p++) v += json[p];
    v.TrimRight();
    return (v == "null") ? "" : v;
}

static int JsonCount(const CString &json, const char *key)
{
    CString k;
    k.Format("\"%s\":", key);
    int n = 0;
    for(int p = json.Find(k); p >= 0; p = json.Find(k, p + 1)) n++;
    return n;
}

static CString Setting(const char *field)
{
    CString s;
    s.Format("SELECT TOP 1 ISNULL(%s,'') FROM dbo.AUTOCOUNT_SETTING ORDER BY PKKEY", field);
    return Trimmed(SqlText(s));
}

// one HTTPS call; path is below /{accountBookId}, e.g. "/invoice?docNo=X"
BOOL AcRequest(const char *method, const char *path, const CString &json, AcResponse &r)
{
    r.status = 0;
    r.location = r.body = r.error = "";
    CString host = Setting("API_URL");
    int p = host.Find("://");
    if(p >= 0) host = host.Mid(p + 3);
    p = host.Find('/');
    CString basePath = (p >= 0) ? host.Mid(p) : "";
    if(p >= 0) host = host.Left(p);
    basePath.TrimRight('/');
    CString fullPath = basePath + "/" + Setting("ACCOUNT_BOOK_ID") + path;
    CString headers;
    headers.Format("Content-Type: application/json\r\nAccept: application/json\r\nKey-ID: %s\r\nAPI-Key: %s\r\n",
        (LPCTSTR)Setting("KEY_ID"), (LPCTSTR)Setting("API_KEY"));
    CString body = Recode(json, json.GetLength(), CP_ACP, CP_UTF8);

    HINTERNET hNet = InternetOpen("TradeWin", INTERNET_OPEN_TYPE_PRECONFIG, NULL, NULL, 0);
    HINTERNET hCon = hNet ? InternetConnect(hNet, host, INTERNET_DEFAULT_HTTPS_PORT, NULL, NULL, INTERNET_SERVICE_HTTP, 0, 0) : NULL;
    HINTERNET hReq = hCon ? HttpOpenRequest(hCon, method, fullPath, "HTTP/1.1", NULL, NULL,
        INTERNET_FLAG_SECURE | INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_NO_COOKIES |
        INTERNET_FLAG_NO_UI | INTERNET_FLAG_NO_AUTO_REDIRECT, 0) : NULL;
    BOOL ok = hReq && HttpSendRequest(hReq, headers, headers.GetLength(),
        body.IsEmpty() ? NULL : (LPVOID)(LPCTSTR)body, body.GetLength());
    if(!ok) {
        r.error.Format("Cannot reach AutoCount (%s), Windows error %lu", (LPCTSTR)host, GetLastError());
    }
    else {
        DWORD code = 0, len = sizeof(code);
        HttpQueryInfo(hReq, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &code, &len, NULL);
        r.status = (int)code;
        char loc[2048];
        len = sizeof(loc) - 1;
        if(HttpQueryInfo(hReq, HTTP_QUERY_LOCATION, loc, &len, NULL)) { loc[len] = 0; r.location = loc; }
        CString raw;
        char buf[4096];
        DWORD got = 0;
        while(InternetReadFile(hReq, buf, sizeof(buf), &got) && got > 0) {
            int old = raw.GetLength();
            memcpy(raw.GetBuffer(old + got) + old, buf, got);
            raw.ReleaseBuffer(old + got);
        }
        if(raw.GetLength() >= 3 && (unsigned char)raw[0] == 0xEF) raw = raw.Mid(3);   // UTF-8 BOM
        r.body = Recode(raw, raw.GetLength(), CP_UTF8, CP_ACP);
    }
    if(hReq) InternetCloseHandle(hReq);
    if(hCon) InternetCloseHandle(hCon);
    if(hNet) InternetCloseHandle(hNet);
    return r.status != 0;
}

static CString ResponseError(const AcResponse &r)
{
    if(r.status == 0) return r.error;
    CString msg = AcJsonGet(r.body, "message");
    if(msg.IsEmpty()) msg = r.body.Left(300);
    CString s;
    s.Format("AutoCount HTTP %d: %s", r.status, (LPCTSTR)msg);
    return s;
}

static CString InvType(BOOL purchase) { return purchase ? "AP" : "AR"; }
static CString DocPath(BOOL purchase) { return purchase ? "/purchaseinvoice" : "/invoice"; }
static CString CodeKey(BOOL purchase) { return purchase ? "creditorCode" : "debtorCode"; }

static CString SqlOrNull(const CString &v, BOOL quote)
{
    if(v.IsEmpty()) return "NULL";
    return quote ? "N'" + SqlQuote(v) + "'" : v;
}

static void LogPost(const char *invoice, BOOL purchase, const CString &docNo, char status, const CString &msg,
                    const CString &uuid, const CString &total, int lines, const CString &json)
{
    CString nLines;
    if(lines >= 0) nLines.Format("%d", lines);
    CString s;
    s.Format("INSERT INTO dbo.AUTOCOUNT_POST (INV_TYPE,INVOICE,AC_DOCNO,STATUS,MESSAGE,EINV_UUID,AC_TOTAL,AC_LINES,REQUEST_JSON,POST_USER,POST_TIME) "
        "VALUES ('%s',N'%s',N'%s','%c',N'%s',%s,%s,%s,N'%s',N'%s',GETDATE())",
        (LPCTSTR)InvType(purchase), (LPCTSTR)SqlQuote(invoice), (LPCTSTR)SqlQuote(docNo), status,
        (LPCTSTR)SqlQuote(msg.Left(1000)), (LPCTSTR)SqlOrNull(uuid, TRUE), (LPCTSTR)SqlOrNull(total, FALSE),
        (LPCTSTR)SqlOrNull(nLines, FALSE), (LPCTSTR)SqlQuote(json), (LPCTSTR)SqlQuote(Trimmed(user.dat[1])));
    RunSql(s, TRUE);
}

// FALSE until the AutoCount database update has been run, so the invoice screens keep working before it
static BOOL PostTableReady()
{
    static BOOL ready = FALSE;
    if(!ready) ready = SqlValue("SELECT CASE WHEN OBJECT_ID('dbo.AUTOCOUNT_POST') IS NULL THEN 0 ELSE 1 END") > 0;
    return ready;
}

// PKKEY of the latest log row of an invoice with one of the given statuses, 0 when none
static long LatestPost(const char *invoice, BOOL purchase, const char *statuses)
{
    if(!PostTableReady()) return 0;
    CString s;
    s.Format("SELECT ISNULL(MAX(PKKEY),0) FROM dbo.AUTOCOUNT_POST WHERE INV_TYPE='%s' AND INVOICE=N'%s' AND STATUS IN (%s)",
        (LPCTSTR)InvType(purchase), (LPCTSTR)SqlQuote(invoice), statuses);
    return (long)SqlValue(s);
}

static CString PostField(long pk, const char *field)
{
    CString s;
    s.Format("SELECT ISNULL(CONVERT(nvarchar(1000),%s),'') FROM dbo.AUTOCOUNT_POST WHERE PKKEY=%ld", field, pk);
    return Trimmed(SqlText(s));
}

BOOL AcIsPosted(const char *invoice, BOOL purchase)
{
    return LatestPost(Trimmed(invoice), purchase, "'S'") > 0;
}

CString AcStatusText(const char *invoice, BOOL purchase)
{
    if(!PostTableReady()) return "";
    long pk = LatestPost(Trimmed(invoice), purchase, "'S','F','D'");
    if(pk == 0) return "AutoCount: not posted";
    CString st = PostField(pk, "STATUS"), doc = PostField(pk, "AC_DOCNO"), chk = PostField(pk, "CHECK_MSG"), s;
    if(st == "S")      s = "AutoCount: posted as " + doc;
    else if(st == "D") s = "AutoCount: " + doc + " was deleted in AutoCount, can post again";
    else               s = "AutoCount: post failed - " + PostField(pk, "MESSAGE");
    if(!chk.IsEmpty() && st == "S") s += "\n" + chk;
    return s;
}

// master + details JSON from dbo.AutoCountPostHeader / dbo.AutoCountPostLines
static BOOL BuildJson(const CString &invoice, BOOL purchase, CString &json, CString &docNo, CString &amount,
                      CString &uuid, int &lines)
{
    CString q;
    q.Format("SELECT DOCNO, DOCDATE, ISNULL(AC_CODE,''), ISNULL(AC_NAME,''), ISNULL(CREDIT_TERM,''), ISNULL(LOCATION,''), "
        "ISNULL(SUPPLIER_INV_NO,''), ISNULL(EINV_UUID,''), CONVERT(varchar(30),AMOUNT) FROM dbo.AutoCountPostHeader(N'%s',%d)",
        (LPCTSTR)SqlQuote(invoice), purchase ? 1 : 0);
    OpenRs h(q);
    if(h.rows <= 0) return FALSE;
    docNo  = Trimmed(h.dbText(1));
    uuid   = Trimmed(h.dbText(8));
    amount = Trimmed(h.dbText(9));
    CString m;
    m  = "{\"docNo\":" + JsonStr(docNo) + ",\"docDate\":" + JsonStr(Trimmed(h.dbText(2)));
    m += purchase ? ",\"creditorCode\":" : ",\"debtorCode\":";
    m += JsonStr(Trimmed(h.dbText(3)));
    m += purchase ? ",\"creditorName\":" : ",\"debtorName\":";
    m += JsonStr(Trimmed(h.dbText(4)));
    m += ",\"creditTerm\":" + JsonStr(Trimmed(h.dbText(5)));
    m += purchase ? ",\"purchaseLocation\":" : ",\"salesLocation\":";
    m += JsonStr(Trimmed(h.dbText(6)));
    m += ",\"ref\":" + JsonStr(invoice);
    m += ",\"description\":" + JsonStr((purchase ? "TradeWin Purchase Invoice " : "TradeWin Sales Invoice ") + invoice);
    m += ",\"currencyRate\":1,\"inclusiveTax\":false,\"isRoundAdj\":false";
    if(purchase) m += ",\"supplierInvoiceNo\":" + JsonStr(Trimmed(h.dbText(7)));
    else         m += ",\"submitEInvoice\":false,\"submitConsolidatedEInvoice\":false";   // never send eInvoiceUuid
    m += "}";

    q.Format("SELECT ISNULL(ACCNO,''), ISNULL(PRODUCT_CODE,''), ISNULL(DESCRIPTION,''), CONVERT(varchar(30),QTY), "
        "CONVERT(varchar(30),UPRICE), CONVERT(varchar(30),DISCOUNT) FROM dbo.AutoCountPostLines(N'%s',%d) ORDER BY LINE_SQNO, SUB_SQNO",
        (LPCTSTR)SqlQuote(invoice), purchase ? 1 : 0);
    OpenRs d(q);
    CString det;
    for(lines = 0; d.rows > 0 && !d.rs->EndOfFile; d.rs->MoveNext(), lines++) {
        CString one = "{\"accNo\":" + JsonStr(Trimmed(d.dbText(1)));
        CString product = Trimmed(d.dbText(2)), discount = Trimmed(d.dbText(6));
        if(!product.IsEmpty()) one += ",\"productCode\":" + JsonStr(product);
        one += ",\"description\":" + JsonStr(Trimmed(d.dbText(3)));
        one += ",\"qty\":" + Trimmed(d.dbText(4)) + ",\"unitPrice\":" + Trimmed(d.dbText(5));
        if(atof(discount) != 0) one += ",\"discount\":" + JsonStr(discount);   // amount, proven with "20" = RM 20 off
        det += (lines ? "," : "") + one + "}";
    }
    if(lines == 0) return FALSE;
    json = "{\"master\":" + m + ",\"details\":[" + det + "]}";
    return TRUE;
}

static BOOL ShowPostErrors(const CString &invoice, BOOL purchase)
{
    CString q;
    q.Format("SELECT ERROR_MSG FROM dbo.PostAutoCountError(N'%s',%d)", (LPCTSTR)SqlQuote(invoice), purchase ? 1 : 0);
    OpenRs e(q);
    if(!e.bOpen) {
        AfxMessageBox("Cannot run dbo.PostAutoCountError; has the AutoCount database update been run?", MB_ICONSTOP);
        return TRUE;
    }
    if(e.rows <= 0) return FALSE;
    CString all = "Cannot post " + invoice + " to AutoCount:\n";
    for(int n = 0; !e.rs->EndOfFile && n < 30; e.rs->MoveNext(), n++) all += "\n- " + Trimmed(e.dbText(1));
    AfxMessageBox(all, MB_ICONSTOP);
    return TRUE;
}

void AcPostInvoice(const char *invoiceNo, BOOL purchase)
{
    CString invoice = Trimmed(invoiceNo);
    if(invoice.IsEmpty() || ShowPostErrors(invoice, purchase)) return;

    CString json, docNo, amount, uuid;
    int lines = 0;
    if(!BuildJson(invoice, purchase, json, docNo, amount, uuid, lines)) {
        AfxMessageBox("Cannot read the invoice lines for AutoCount.", MB_ICONSTOP);
        return;
    }
    CString ask;
    ask.Format("Post %s to AutoCount %s?\n\nDocument No: %s\nLines: %d\nTotal: %s",
        (LPCTSTR)invoice, purchase ? "Purchase Invoice" : "Invoice", (LPCTSTR)docNo, lines, (LPCTSTR)amount);
    if(AfxMessageBox(ask, MB_ICONQUESTION | MB_YESNO) != IDYES) return;

    CWaitCursor wait;
    AcResponse r;
    AcRequest("POST", DocPath(purchase), json, r);
    if(r.status != 201) {
        CString err = ResponseError(r);
        LogPost(invoice, purchase, docNo, 'F', err, uuid, "", lines, json);
        AfxMessageBox("Post to AutoCount failed.\n\n" + err, MB_ICONSTOP);
        return;
    }
    int p = r.location.Find("docNo=");
    if(p >= 0) docNo = UrlDecode(r.location.Mid(p + 6));

    // read it back: the AutoCount total must equal the TradeWin total, else take it out again
    AcResponse g;
    AcRequest("GET", DocPath(purchase) + "?docNo=" + UrlEncode(docNo), "", g);
    if(g.status != 200) {
        LogPost(invoice, purchase, docNo, 'S', "Posted; read-back failed: " + ResponseError(g), uuid, "", lines, json);
        AfxMessageBox("Posted to AutoCount as " + docNo + ", but reading it back failed:\n" + ResponseError(g)
            + "\n\nPress Check AutoCount later.", MB_ICONEXCLAMATION);
        return;
    }
    CString acTotal = AcJsonGet(g.body, "finalTotal");
    if(fabs(atof(acTotal) - atof(amount)) >= 0.005) {
        AcResponse del;
        AcRequest("DELETE", DocPath(purchase) + "?docNo=" + UrlEncode(docNo), "", del);
        BOOL gone = (del.status == 200 || del.status == 204);
        CString err;
        err.Format("AutoCount total %s <> TradeWin total %s; %s", (LPCTSTR)acTotal, (LPCTSTR)amount,
            gone ? "the AutoCount document was deleted" : (LPCTSTR)("DELETE FAILED, delete " + docNo + " in AutoCount: " + ResponseError(del)));
        LogPost(invoice, purchase, docNo, gone ? 'F' : 'S', err, uuid, acTotal, JsonCount(g.body, "dtlKey"), json);
        AfxMessageBox("Post to AutoCount failed.\n\n" + err, MB_ICONSTOP);
        return;
    }
    LogPost(invoice, purchase, docNo, 'S', "Posted", uuid, acTotal, JsonCount(g.body, "dtlKey"), json);
    AfxMessageBox("Posted to AutoCount as " + docNo + ", total " + acTotal + ".", MB_ICONINFORMATION);
}

// Check AutoCount: 404 = deleted there (unlock, allow re-post); otherwise warn on any difference, never change AutoCount
void AcCheckInvoice(const char *invoiceNo, BOOL purchase)
{
    CString invoice = Trimmed(invoiceNo);
    long pk = LatestPost(invoice, purchase, "'S'");
    if(pk == 0) {
        AfxMessageBox(AcStatusText(invoice, purchase), MB_ICONINFORMATION);
        return;
    }
    CString docNo = PostField(pk, "AC_DOCNO");
    CWaitCursor wait;
    AcResponse g;
    AcRequest("GET", DocPath(purchase) + "?docNo=" + UrlEncode(docNo), "", g);
    CString s;
    if(g.status == 404) {
        s.Format("UPDATE dbo.AUTOCOUNT_POST SET STATUS='D', CHECK_MSG=N'Deleted in AutoCount', CHECK_TIME=GETDATE() WHERE PKKEY=%ld", pk);
        RunSql(s, TRUE);
        AfxMessageBox(docNo + " is not in AutoCount any more (deleted there).\nThe invoice can be edited and posted again.", MB_ICONEXCLAMATION);
        return;
    }
    if(g.status != 200) {
        AfxMessageBox("Check AutoCount failed.\n\n" + ResponseError(g), MB_ICONSTOP);
        return;
    }
    CString q;
    q.Format("SELECT ISNULL(AC_CODE,''), CONVERT(varchar(30),AMOUNT) FROM dbo.AutoCountPostHeader(N'%s',%d)",
        (LPCTSTR)SqlQuote(invoice), purchase ? 1 : 0);
    OpenRs h(q);
    CString twCode = h.rows > 0 ? Trimmed(h.dbText(1)) : "", twTotal = h.rows > 0 ? Trimmed(h.dbText(2)) : "";
    CString acCode = AcJsonGet(g.body, CodeKey(purchase)), acTotal = AcJsonGet(g.body, "finalTotal");
    int acLines = JsonCount(g.body, "dtlKey"), postLines = atoi(PostField(pk, "AC_LINES"));
    CString diff;
    if(acCode.CompareNoCase(twCode))                  diff += "\n- " + CodeKey(purchase) + ": AutoCount " + acCode + ", TradeWin " + twCode;
    if(fabs(atof(acTotal) - atof(twTotal)) >= 0.005) diff += "\n- total: AutoCount " + acTotal + ", TradeWin " + twTotal;
    if(acLines != postLines) { CString t; t.Format("\n- lines: AutoCount %d, posted %d", acLines, postLines); diff += t; }
    CString msg = diff.IsEmpty() ? "Checked OK" : "Changed in AutoCount:" + diff;
    s.Format("UPDATE dbo.AUTOCOUNT_POST SET CHECK_MSG=N'%s', CHECK_TIME=GETDATE() WHERE PKKEY=%ld", (LPCTSTR)SqlQuote(msg.Left(1000)), pk);
    RunSql(s, TRUE);
    AfxMessageBox(docNo + ": " + msg + (diff.IsEmpty() ? "" : "\n\nAutoCount was not changed. Please check it with the accounts staff."),
        diff.IsEmpty() ? MB_ICONINFORMATION : MB_ICONEXCLAMATION);
}
