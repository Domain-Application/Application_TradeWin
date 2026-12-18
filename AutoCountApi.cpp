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

BOOL    AcSilent = FALSE;       // TRUE while a screen posts many invoices: no question and no result dialog per invoice
CString AcLastMessage;          // the last message the post / check wanted to show

static int AcSay(const CString &text, UINT flags = MB_OK)
{
    AcLastMessage = text;
    if(AcSilent) return (flags & MB_YESNO) ? IDYES : IDOK;
    return AfxMessageBox(text, flags);
}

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

// text for one JSON \uXXXX code point in the ANSI code page (no-break space becomes a plain space)
static CString JsonUnicode(unsigned int cp)
{
    if(cp == 0xA0) return " ";
    if(cp < 0x80) return CString((char)cp);
    WCHAR w = (WCHAR)cp;
    char mb[8];
    int n = WideCharToMultiByte(CP_ACP, 0, &w, 1, mb, sizeof(mb), NULL, NULL);
    if(n <= 0) return "?";
    return CString(mb, n);
}

// value of the first "key": in a JSON text (key case does not matter), string or number; "" when absent or null
CString AcJsonGet(const CString &json, const char *key)
{
    CString k, lowJson = json;
    k.Format("\"%s\":", key);
    k.MakeLower();
    lowJson.MakeLower();
    int p = lowJson.Find(k);
    if(p < 0) return "";
    p += k.GetLength();
    while(p < json.GetLength() && json[p] == ' ') p++;
    if(p >= json.GetLength()) return "";
    CString v;
    if(json[p] == '"') {
        for(p++; p < json.GetLength() && json[p] != '"'; p++) {
            if(json[p] == '\\' && p + 1 < json.GetLength()) {
                p++;
                if(json[p] == 'u' && p + 4 < json.GetLength()) {
                    v += JsonUnicode((unsigned int)strtol(json.Mid(p + 1, 4), NULL, 16));
                    p += 4;
                    continue;
                }
                if(json[p] == 'n') { v += ' '; continue; }
                if(json[p] == 't') { v += ' '; continue; }
                if(json[p] == 'r') continue;
            }
            v += json[p];
        }
        return v;
    }
    for(; p < json.GetLength() && json[p] != ',' && json[p] != '}' && json[p] != ']'; p++) v += json[p];
    v.TrimRight();
    return (v == "null") ? "" : v;
}

// the objects of the "data" array of a listing response, one JSON text each; returns totalCount (-1 if absent)
static int AcSplitData(const CString &json, CStringArray &objs)
{
    CString low = json;
    low.MakeLower();
    int p = low.Find("\"data\":[");
    if(p >= 0) {
        p += 8;
        int depth = 0, start = -1;
        BOOL inStr = FALSE;
        for(; p < json.GetLength(); p++) {
            char c = json[p];
            if(inStr) {
                if(c == '\\') p++;
                else if(c == '"') inStr = FALSE;
                continue;
            }
            if(c == '"') inStr = TRUE;
            else if(c == '{') { if(depth++ == 0) start = p; }
            else if(c == '}') { if(--depth == 0 && start >= 0) { objs.Add(json.Mid(start, p - start + 1)); start = -1; } }
            else if(c == ']' && depth == 0) break;
        }
    }
    CString t = AcJsonGet(json.Right(60), "totalCount");
    return t.IsEmpty() ? -1 : atoi(t);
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

static DWORD AcTimeoutMs = 0;     // 0 = Windows default; set while the automatic refresh runs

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
    if(hNet && AcTimeoutMs) {       // the automatic refresh must never hold the screen when AutoCount is down
        DWORD t = AcTimeoutMs;
        InternetSetOption(hNet, INTERNET_OPTION_CONNECT_TIMEOUT, &t, sizeof(t));
        InternetSetOption(hNet, INTERNET_OPTION_SEND_TIMEOUT, &t, sizeof(t));
        InternetSetOption(hNet, INTERNET_OPTION_RECEIVE_TIMEOUT, &t, sizeof(t));
    }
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
    if(pk == 0) {
        long e = LatestPost(Trimmed(invoice), purchase, "'E'");
        return e ? "AutoCount: not sent yet" + PostField(e, "MESSAGE") : CString("AutoCount: not posted");
    }
    CString st = PostField(pk, "STATUS"), doc = PostField(pk, "AC_DOCNO"), chk = PostField(pk, "CHECK_MSG"), s;
    if(st == "S")      s = "AutoCount: posted as " + doc;
    else if(st == "D") s = "*** DELETED IN AUTOCOUNT ***\n" + doc + " is no longer in AutoCount.\nPost it again.";
    else               s = "AutoCount: post failed - " + PostField(pk, "MESSAGE");
    if(!chk.IsEmpty() && st == "S") s += "\n" + chk;
    return s;
}

// the AutoCount doc no is kept on the invoice itself next to the TradeWin invoice no (column from DEV_C_AlterTable_AutoCountDocNo.sql)
static void SaveDocNo(const CString &invoice, BOOL purchase, const CString &docNo)
{
    CString s;
    s.Format("IF COL_LENGTH('dbo.%s','AC_DOCNO') IS NOT NULL UPDATE dbo.%s SET AC_DOCNO=N'%s' WHERE INVOICE=N'%s'",
        purchase ? "APINV_WB" : "ARINV_WB", purchase ? "APINV_WB" : "ARINV_WB", (LPCTSTR)SqlQuote(docNo), (LPCTSTR)SqlQuote(invoice));
    RunSql(s, TRUE);
}

// master + details JSON from dbo.AutoCountPostHeader / dbo.AutoCountPostLines
static BOOL BuildJson(const CString &invoice, BOOL purchase, CString &json, CString &refNo, CString &amount,
                      CString &uuid, int &lines)
{
    CString q;
    q.Format("SELECT DOCNO, DOCDATE, ISNULL(AC_CODE,''), ISNULL(AC_NAME,''), ISNULL(CREDIT_TERM,''), ISNULL(LOCATION,''), "
        "ISNULL(SUPPLIER_INV_NO,''), ISNULL(EINV_UUID,''), CONVERT(varchar(30),AMOUNT), ISNULL(ADDRESS,''), ISNULL(EMAIL,''), ISNULL(SALES_AGENT,'') "
        "FROM dbo.AutoCountPostHeader(N'%s',%d)",
        (LPCTSTR)SqlQuote(invoice), purchase ? 1 : 0);
    OpenRs h(q);
    if(h.rows <= 0) return FALSE;
    refNo  = Trimmed(h.dbText(1));     // the document no sent to AutoCount = the TradeWin invoice no (with the test prefix when one is set)
    uuid   = Trimmed(h.dbText(8));
    amount = Trimmed(h.dbText(9));
    CString m;
    m  = "{\"docNo\":" + JsonStr(refNo) + ",\"docDate\":" + JsonStr(Trimmed(h.dbText(2)));
    m += purchase ? ",\"creditorCode\":" : ",\"debtorCode\":";
    m += JsonStr(Trimmed(h.dbText(3)));
    m += purchase ? ",\"creditorName\":" : ",\"debtorName\":";
    m += JsonStr(Trimmed(h.dbText(4)));
    m += ",\"creditTerm\":" + JsonStr(Trimmed(h.dbText(5)));
    if(!Trimmed(h.dbText(10)).IsEmpty()) m += ",\"address\":" + JsonStr(Trimmed(h.dbText(10)));     // AutoCount's own, else the TradeWin customer's
    if(!Trimmed(h.dbText(11)).IsEmpty()) m += ",\"email\":" + JsonStr(Trimmed(h.dbText(11)));
    if(!purchase && !Trimmed(h.dbText(12)).IsEmpty()) m += ",\"salesAgent\":" + JsonStr(Trimmed(h.dbText(12)));
    m += purchase ? ",\"purchaseLocation\":" : ",\"salesLocation\":";
    m += JsonStr(Trimmed(h.dbText(6)));
    m += ",\"ref\":" + JsonStr(invoice);
    m += ",\"description\":" + JsonStr((purchase ? "TradeWin Purchase Invoice " : "TradeWin Sales Invoice ") + invoice);
    m += ",\"currencyRate\":1,\"inclusiveTax\":false,\"isRoundAdj\":false";
    if(purchase) m += ",\"supplierInvoiceNo\":" + JsonStr(Trimmed(h.dbText(7)));
    else         m += ",\"submitEInvoice\":false,\"submitConsolidatedEInvoice\":false";   // never send eInvoiceUuid
    m += "}";

    q.Format("SELECT ISNULL(ACCNO,''), ISNULL(PRODUCT_CODE,''), ISNULL(DESCRIPTION,''), CONVERT(varchar(30),QTY), "
        "CONVERT(varchar(30),UPRICE), CONVERT(varchar(30),DISCOUNT), ISNULL(CLASSIFICATION,'') FROM dbo.AutoCountPostLines(N'%s',%d) ORDER BY LINE_SQNO, SUB_SQNO",
        (LPCTSTR)SqlQuote(invoice), purchase ? 1 : 0);
    OpenRs d(q);
    CString det;
    for(lines = 0; d.rows > 0 && !d.rs->EndOfFile; d.rs->MoveNext(), lines++) {
        CString one = "{\"accNo\":" + JsonStr(Trimmed(d.dbText(1)));
        CString product = Trimmed(d.dbText(2)), discount = Trimmed(d.dbText(6));
        if(!product.IsEmpty()) one += ",\"productCode\":" + JsonStr(product);
        if(!purchase && !Trimmed(d.dbText(7)).IsEmpty()) one += ",\"classificationCode\":" + JsonStr(Trimmed(d.dbText(7)));
        one += ",\"description\":" + JsonStr(Trimmed(d.dbText(3)));
        one += ",\"qty\":" + Trimmed(d.dbText(4)) + ",\"unitPrice\":" + Trimmed(d.dbText(5));
        if(atof(discount) != 0) one += ",\"discount\":" + JsonStr(discount);   // amount, proven with "20" = RM 20 off
        det += (lines ? "," : "") + one + "}";
    }
    if(lines == 0) return FALSE;
    json = "{\"master\":" + m + ",\"details\":[" + det + "]}";
    return TRUE;
}

// every reason PostAutoCountError finds, "" when the invoice can be posted; FALSE in ok when the function is missing
static CString PostErrorsText(const CString &invoice, BOOL purchase, BOOL &ok)
{
    CString q;
    q.Format("SELECT ERROR_MSG FROM dbo.PostAutoCountError(N'%s',%d)", (LPCTSTR)SqlQuote(invoice), purchase ? 1 : 0);
    OpenRs e(q);
    ok = e.bOpen;
    if(!e.bOpen || e.rows <= 0) return "";
    CString all;
    for(int n = 0; !e.rs->EndOfFile && n < 30; e.rs->MoveNext(), n++) all += "\n- " + Trimmed(e.dbText(1));
    return all;
}

static BOOL ShowPostErrors(const CString &invoice, BOOL purchase)
{
    BOOL ok;
    CString all = PostErrorsText(invoice, purchase, ok);
    if(!ok) {
        AcSay("Cannot run dbo.PostAutoCountError; has the AutoCount database update been run?", MB_ICONSTOP);
        return TRUE;
    }
    if(all.IsEmpty()) return FALSE;
    AcSay("Cannot post " + invoice + " to AutoCount:\n" + all, MB_ICONSTOP);
    return TRUE;
}

void AcPostInvoice(const char *invoiceNo, BOOL purchase)
{
    CString invoice = Trimmed(invoiceNo);
    if(invoice.IsEmpty() || ShowPostErrors(invoice, purchase)) return;

    CString json, refNo, docNo, amount, uuid;
    int lines = 0;
    if(!BuildJson(invoice, purchase, json, refNo, amount, uuid, lines)) {
        AcSay("Cannot read the invoice lines for AutoCount.", MB_ICONSTOP);
        return;
    }
    CString ask;
    ask.Format("Post %s to AutoCount %s?\n\nDocument No: %s\nLines: %d\nTotal: %s",
        (LPCTSTR)invoice, purchase ? "Purchase Invoice" : "Invoice", (LPCTSTR)refNo, lines, (LPCTSTR)amount);
    if(AcSay(ask, MB_ICONQUESTION | MB_YESNO) != IDYES) return;

    docNo = refNo;                   // AutoCount takes the TradeWin invoice no as its document no (a duplicate is refused by AutoCount)
    CWaitCursor wait;
    AcResponse r;
    AcRequest("POST", DocPath(purchase), json, r);
    if(r.status != 201) {
        CString err = ResponseError(r);
        LogPost(invoice, purchase, docNo, 'F', err, uuid, "", lines, json);
        AcSay("Post to AutoCount failed.\n\n" + err, MB_ICONSTOP);
        return;
    }
    int p = r.location.Find("docNo=");
    if(p >= 0) docNo = UrlDecode(r.location.Mid(p + 6));
    if(docNo.IsEmpty()) {            // posted, but AutoCount did not say which number it used
        LogPost(invoice, purchase, "", 'S', "Posted, but AutoCount did not return the doc no: find it by Ref " + refNo, uuid, "", lines, json);
        AcSay("Posted to AutoCount, but AutoCount did not return the document no.\nFind it in AutoCount by Ref " + refNo + ".", MB_ICONEXCLAMATION);
        return;
    }

    // read it back: the AutoCount total must equal the TradeWin total, else take it out again
    AcResponse g;
    AcRequest("GET", DocPath(purchase) + "?docNo=" + UrlEncode(docNo), "", g);
    if(g.status != 200) {
        LogPost(invoice, purchase, docNo, 'S', "Posted; read-back failed: " + ResponseError(g), uuid, "", lines, json);
        SaveDocNo(invoice, purchase, docNo);
        AcSay("Posted to AutoCount as " + docNo + ", but reading it back failed:\n" + ResponseError(g)
            + "\n\nPress Refresh later.", MB_ICONEXCLAMATION);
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
        AcSay("Post to AutoCount failed.\n\n" + err, MB_ICONSTOP);
        return;
    }
    LogPost(invoice, purchase, docNo, 'S', "Posted", uuid, acTotal, JsonCount(g.body, "dtlKey"), json);
    SaveDocNo(invoice, purchase, docNo);
    AcSay("Posted to AutoCount as " + docNo + ", total " + acTotal + ".", MB_ICONINFORMATION);
}

// Ask AutoCount about a posted invoice (read only). 3 = deleted there (marked D, can be posted again), 2 = changed there,
// 1 = same, -1 = no answer / refused (msg = why); docNo and msg are filled for every result. Caller makes sure the invoice has a post.
static int CheckCore(const CString &invoice, BOOL purchase, long pk, CString &docNo, CString &msg)
{
    docNo = PostField(pk, "AC_DOCNO");
    AcResponse g;
    AcRequest("GET", DocPath(purchase) + "?docNo=" + UrlEncode(docNo), "", g);
    CString s;
    if(g.status == 404) {
        s.Format("UPDATE dbo.AUTOCOUNT_POST SET STATUS='D', CHECK_MSG=N'Deleted in AutoCount', CHECK_TIME=GETDATE() WHERE PKKEY=%ld", pk);
        RunSql(s, TRUE);
        msg = docNo + " is not in AutoCount any more (deleted there).\nThe invoice can be edited and posted again.";
        return 3;
    }
    if(g.status != 200) {
        msg = ResponseError(g);
        return -1;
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
    msg = diff.IsEmpty() ? "Checked OK" : "Changed in AutoCount:" + diff;
    s.Format("UPDATE dbo.AUTOCOUNT_POST SET CHECK_MSG=N'%s', CHECK_TIME=GETDATE() WHERE PKKEY=%ld", (LPCTSTR)SqlQuote(msg.Left(1000)), pk);
    RunSql(s, TRUE);
    return diff.IsEmpty() ? 1 : 2;
}

// Refresh button: check AutoCount, tell the user the result; never changes AutoCount
void AcCheckInvoice(const char *invoiceNo, BOOL purchase)
{
    CString invoice = Trimmed(invoiceNo);
    long pk = LatestPost(invoice, purchase, "'S'");
    if(pk == 0) {
        AcSay(AcStatusText(invoice, purchase), MB_ICONINFORMATION);
        return;
    }
    CWaitCursor wait;
    CString docNo, msg;
    int r = CheckCore(invoice, purchase, pk, docNo, msg);
    if(r == 3)       AcSay(msg, MB_ICONEXCLAMATION);
    else if(r < 0)   AcSay("Refresh failed.\n\n" + msg, MB_ICONSTOP);
    else AcSay(docNo + ": " + msg + (r == 2 ? "\n\nAutoCount was not changed. Please check it with the accounts staff." : ""),
        r == 1 ? MB_ICONINFORMATION : MB_ICONEXCLAMATION);
}

// Automatic refresh when an invoice is selected on the screen: silent, short timeout, never forced.
// Returns 0 = nothing to do (not posted / checked a moment ago / AutoCount not set up), 1 ok, 2 changed, 3 deleted in AutoCount,
// -1 = AutoCount could not be reached or refused (the screen then keeps the last known status). After a failure it does
// not try again for a minute, so a down AutoCount does not slow the screen down.
int AcAutoRefresh(const char *invoiceNo, BOOL purchase)
{
    static DWORD lastFail = 0, lastTick = 0;
    static CString lastInvoice;
    CString invoice = Trimmed(invoiceNo);
    if(invoice.IsEmpty() || !PostTableReady()) return 0;
    long pk = LatestPost(invoice, purchase, "'S'");
    if(pk == 0) return 0;
    DWORD now = GetTickCount();
    if(lastFail && now - lastFail < 60000) return -1;
    CString key = InvType(purchase) + invoice;
    if(key == lastInvoice && lastTick && now - lastTick < 30000) return 0;
    if(Setting("ACCOUNT_BOOK_ID").IsEmpty() || Setting("KEY_ID").IsEmpty() || Setting("API_KEY").IsEmpty()) return 0;
    CString docNo, msg;
    AcTimeoutMs = 3000;
    int r = CheckCore(invoice, purchase, pk, docNo, msg);
    AcTimeoutMs = 0;
    if(r < 0) { lastFail = now ? now : 1; return -1; }
    lastFail = 0;
    lastInvoice = key;
    lastTick = now;
    return r;
}

// Test connection: read-only GET of a docNo that does not exist. 404 (or 200) means the key and book were accepted.
void AcTestConnection()
{
    if(Setting("ACCOUNT_BOOK_ID").IsEmpty() || Setting("KEY_ID").IsEmpty() || Setting("API_KEY").IsEmpty()) {
        AfxMessageBox("AutoCount is not set up: ACCOUNT_BOOK_ID, KEY_ID or API_KEY is empty in AUTOCOUNT_SETTING.", MB_ICONEXCLAMATION);
        return;
    }
    CWaitCursor wait;
    AcResponse r;
    AcRequest("GET", "/invoice?docNo=TW-CONNECTION-TEST", "", r);
    CString m;
    if(r.status == 200 || r.status == 404)
        m.Format("AutoCount connection OK (HTTP %d).\nAccount book %s, key accepted.", r.status, (LPCTSTR)Setting("ACCOUNT_BOOK_ID"));
    else if(r.status == 401)
        m = "AutoCount rejected the API key (HTTP 401).\nThe key is wrong, deleted, disabled or expired. Create a new key in AutoCount and update AUTOCOUNT_SETTING.";
    else if(r.status == 403)
        m = "AutoCount accepted the key but it has no permission (HTTP 403).\nCheck the key's permissions (Invoice / Purchase Invoice get, create, delete) in AutoCount.";
    else
        m = ResponseError(r);
    AfxMessageBox(m, (r.status == 200 || r.status == 404) ? MB_ICONINFORMATION : MB_ICONEXCLAMATION);
}

// ---------------------------------------------------------------------------------------------
// Batch jobs for AcSync.exe (scheduled or started from the AutoCount Sync screen). Same rules as the buttons.
// Each returns 0 = ok, 1 = partly, 2 = failed, and a one-line summary for AUTOCOUNT_SYNC_LOG.
// ---------------------------------------------------------------------------------------------
#define AC_PACE_MS      700         // the API allows 100 requests a minute
#define AC_POST_MAX     300         // invoices tried in one POST run
#define AC_FAIL_STOP    5           // POST run stops after this many failures in a row (key or network problem)

// all objects of a listing, page by page; GET lists put page= on the query, POST lists send {"page":n}
static BOOL AcListAll(const char *method, const CString &path, CStringArray &objs, CString &err, const char *postFormat = "{\"page\":%d}", const char *queryPageBody = NULL)
{
    for(int page = 1; page <= 500; page++) {
        CString full = path, body;
        if(queryPageBody) { body = queryPageBody; full.Format("%s%cpage=%d", (LPCTSTR)path, path.Find('?') >= 0 ? '&' : '?', page); }   // page on the query, body is the filter
        else if(!strcmp(method, "POST")) body.Format(postFormat, page);
        else full.Format("%s%cpage=%d", (LPCTSTR)path, path.Find('?') >= 0 ? '&' : '?', page);
        AcResponse r;
        AcRequest(method, full, body, r);
        if(r.status != 200) { err = ResponseError(r); return FALSE; }
        CStringArray part;
        int total = AcSplitData(r.body, part);
        if(part.GetSize() == 0) break;
        for(int i = 0; i < part.GetSize(); i++) objs.Add(part[i]);
        if(total >= 0 && objs.GetSize() >= total) break;
        Sleep(AC_PACE_MS);
    }
    return TRUE;
}

static CString SqlBool(const CString &v) { return v.CompareNoCase("true") == 0 ? "1" : (v.IsEmpty() ? "NULL" : "0"); }

// replace the local copy of one master table in one transaction; rows[i] = "(values)" text
static BOOL ReplaceMaster(const char *table, const char *cols, const CStringArray &rows)
{
    CString sql;
    sql.Format("SET XACT_ABORT ON; BEGIN TRAN; DELETE FROM dbo.%s;", table);
    for(int i = 0; i < rows.GetSize(); i += 100) {
        CString ins;
        ins.Format("INSERT dbo.%s (%s,PULL_TIME) VALUES ", table, cols);
        for(int k = i; k < rows.GetSize() && k < i + 100; k++) ins += (k > i ? "," : "") + rows[k];
        sql += ins + ";";
    }
    sql += " COMMIT;";
    return RunSql(sql, TRUE);
}

// debtor (sales) or creditor (purchase) listing -> AUTOCOUNT_DEBTOR / AUTOCOUNT_CREDITOR; -1 = failed, else rows pulled
static int PullParty(BOOL purchase, CString &note)
{
    const char *name = purchase ? "Creditor" : "Debtor";
    CStringArray objs, rows;
    CString err;
    if(!AcListAll("GET", purchase ? "/creditor/listing?field=CreditTerm&field=IsActive&field=Address&field=EmailAddress"
                                  : "/debtor/listing?field=CreditTerm&field=IsActive&field=Address&field=EmailAddress&field=SalesAgent", objs, err)) {
        note.Format("%s: %s", name, (LPCTSTR)err);
        return -1;
    }
    if(objs.GetSize() == 0) { note.Format("%s: AutoCount returned none, local copy kept", name); return 0; }
    for(int i = 0; i < objs.GetSize(); i++) {
        CString code = Trimmed(AcJsonGet(objs[i], "accNo"));
        if(code.IsEmpty()) continue;
        CString v;
        v.Format(purchase ? "(N'%s',N'%s',N'%s',N'%s',%s,N'%s',N'%s',GETDATE())" : "(N'%s',N'%s',N'%s',N'%s',%s,N'%s',N'%s',N'%s',GETDATE())",
            (LPCTSTR)SqlQuote(code),
            (LPCTSTR)SqlQuote(Trimmed(AcJsonGet(objs[i], "companyName")).Left(200)),
            (LPCTSTR)SqlQuote(Trimmed(AcJsonGet(objs[i], "creditTerm")).Left(50)),
            (LPCTSTR)SqlQuote(Trimmed(AcJsonGet(objs[i], "currencyCode")).Left(10)),
            (LPCTSTR)SqlBool(AcJsonGet(objs[i], "isActive")),
            (LPCTSTR)SqlQuote(Trimmed(AcJsonGet(objs[i], "address")).Left(500)),
            (LPCTSTR)SqlQuote(Trimmed(AcJsonGet(objs[i], "emailAddress")).Left(255)),
            (LPCTSTR)SqlQuote(Trimmed(AcJsonGet(objs[i], "salesAgent")).Left(50)));      // creditors have no sales agent: the format has no slot for it
        rows.Add(v);
    }
    if(!ReplaceMaster(purchase ? "AUTOCOUNT_CREDITOR" : "AUTOCOUNT_DEBTOR", purchase ? "ACC_NO,COMPANY_NAME,CREDIT_TERM,CURRENCY,IS_ACTIVE,ADDRESS,EMAIL"
                                              : "ACC_NO,COMPANY_NAME,CREDIT_TERM,CURRENCY,IS_ACTIVE,ADDRESS,EMAIL,SALES_AGENT", rows)) {
        note.Format("%s: cannot save the local copy; has script 2. AutoCountSync.sql been run?", name);
        return -1;
    }
    note.Format("%s %d", name, rows.GetSize());
    return (int)rows.GetSize();
}

// product listing -> AUTOCOUNT_PRODUCT; the API key may not be allowed to list products (then it is skipped, not a failure)
static int PullProduct(CString &note)
{
    CStringArray objs, rows;
    CString err;
    if(!AcListAll("POST", "/product/listing", objs, err)) {
        note = "Product skipped: " + err + " (the API key may not have the product listing permission)";
        return -2;
    }
    if(objs.GetSize() == 0) { note = "Product: AutoCount returned none, local copy kept"; return 0; }
    for(int i = 0; i < objs.GetSize(); i++) {
        CString code = Trimmed(AcJsonGet(objs[i], "productCode"));
        if(code.IsEmpty()) continue;
        CString v;
        v.Format("(N'%s',N'%s',N'%s',N'%s',GETDATE())", (LPCTSTR)SqlQuote(code.Left(30)),
            (LPCTSTR)SqlQuote(Trimmed(AcJsonGet(objs[i], "productName")).Left(200)),
            (LPCTSTR)SqlQuote(Trimmed(AcJsonGet(objs[i], "unit")).Left(20)),
            (LPCTSTR)SqlQuote(Trimmed(AcJsonGet(objs[i], "status")).Left(20)));
        rows.Add(v);
    }
    if(!ReplaceMaster("AUTOCOUNT_PRODUCT", "PRODUCT_CODE,PRODUCT_NAME,UNIT,STATUS", rows)) {
        note = "Product: cannot save the local copy";
        return -1;
    }
    note.Format("Product %d", rows.GetSize());
    return (int)rows.GetSize();
}

// GL accounts (AutoCount account no + description) -> AUTOCOUNT_ACCOUNT, for the Sales / Purchase GLCode drop lists
static int PullAccount(CString &note)
{
    CStringArray objs, rows;
    CString err;
    if(!AcListAll("POST", "/account/listing?leafOnly=true", objs, err, NULL, "{\"filterByAccTypes\":false,\"filterBySpecialAccTypes\":false}")) {
        note = "GL account skipped: " + err + " (the API key may not have the account listing permission)";
        return -2;
    }
    if(objs.GetSize() == 0) { note = "GL account: AutoCount returned none, local copy kept"; return 0; }
    for(int i = 0; i < objs.GetSize(); i++) {
        CString code = Trimmed(AcJsonGet(objs[i], "accNo"));
        if(code.IsEmpty()) continue;
        CString v;
        v.Format("(N'%s',N'%s',N'%s',GETDATE())", (LPCTSTR)SqlQuote(code.Left(40)),
            (LPCTSTR)SqlQuote(Trimmed(AcJsonGet(objs[i], "description")).Left(200)),
            (LPCTSTR)SqlQuote(Trimmed(AcJsonGet(objs[i], "accType")).Left(40)));
        rows.Add(v);
    }
    if(!ReplaceMaster("AUTOCOUNT_ACCOUNT", "ACC_NO,DESCRIPTION,ACC_TYPE", rows)) {
        note = "GL account: cannot save the local copy";
        return -1;
    }
    note.Format("GL account %d", rows.GetSize());
    return (int)rows.GetSize();
}

// AutoCount locations -> AUTOCOUNT_LOCATION, for the Location drop list of the customer screen
static int PullLocation(CString &note)
{
    CStringArray objs, rows;
    CString err;
    if(SqlValue("SELECT CASE WHEN OBJECT_ID('dbo.AUTOCOUNT_LOCATION') IS NULL THEN 0 ELSE 1 END") <= 0) {
        note = "Location skipped: AUTOCOUNT_LOCATION is missing (run 2. AutoCountSync.sql again)";
        return -2;
    }
    if(!AcListAll("GET", "/location/listing", objs, err)) {
        note = "Location skipped: " + err + " (the API key may not have the location listing permission)";
        return -2;
    }
    if(objs.GetSize() == 0) { note = "Location: AutoCount returned none, local copy kept"; return 0; }
    for(int i = 0; i < objs.GetSize(); i++) {
        CString code = Trimmed(AcJsonGet(objs[i], "location"));
        if(code.IsEmpty()) continue;
        CString v;
        v.Format("(N'%s',N'%s',GETDATE())", (LPCTSTR)SqlQuote(code.Left(30)), (LPCTSTR)SqlQuote(Trimmed(AcJsonGet(objs[i], "description")).Left(200)));
        rows.Add(v);
    }
    if(!ReplaceMaster("AUTOCOUNT_LOCATION", "LOCATION,DESCRIPTION", rows)) {
        note = "Location: cannot save the local copy";
        return -1;
    }
    note.Format("Location %d", rows.GetSize());
    return (int)rows.GetSize();
}

// the credit terms in use by the pulled debtors and creditors -> AUTOCOUNT_CREDITTERM (drop list)
static void PullCreditTerm()
{
    RunSql("SET XACT_ABORT ON; BEGIN TRAN; DELETE FROM dbo.AUTOCOUNT_CREDITTERM; "
           "INSERT dbo.AUTOCOUNT_CREDITTERM (TERM,DESCRIPTION,PULL_TIME) SELECT DISTINCT CREDIT_TERM, CREDIT_TERM, GETDATE() FROM "
           "(SELECT CREDIT_TERM FROM dbo.AUTOCOUNT_DEBTOR UNION SELECT CREDIT_TERM FROM dbo.AUTOCOUNT_CREDITOR) t "
           "WHERE ISNULL(CREDIT_TERM,'') <> ''; COMMIT", TRUE);
}

int AcPullMaster(CString &summary)
{
    if(!PostTableReady() || SqlValue("SELECT CASE WHEN OBJECT_ID('dbo.AUTOCOUNT_DEBTOR') IS NULL THEN 0 ELSE 1 END") <= 0) {
        summary = "AutoCount sync tables are missing: run 2. AutoCountSync.sql first";
        return 2;
    }
    if(SqlValue("SELECT CASE WHEN OBJECT_ID('dbo.AUTOCOUNT_ACCOUNT') IS NULL OR OBJECT_ID('dbo.AUTOCOUNT_CREDITTERM') IS NULL THEN 0 ELSE 1 END") <= 0) {
        summary = "AUTOCOUNT_ACCOUNT / AUTOCOUNT_CREDITTERM are missing: run 2. AutoCountSync.sql again";
        return 2;
    }
    CString n1, n2, n3, n4, n5;
    int d = PullParty(FALSE, n1);
    Sleep(AC_PACE_MS);
    int c = PullParty(TRUE, n2);
    if(d >= 0 && c >= 0) PullCreditTerm();
    Sleep(AC_PACE_MS);
    int p = PullProduct(n3);
    Sleep(AC_PACE_MS);
    int a = PullAccount(n4);
    Sleep(AC_PACE_MS);
    int l = PullLocation(n5);
    summary = n1 + "; " + n2 + "; " + n3 + "; " + n4 + "; " + n5;
    int failed = (d < 0) + (c < 0) + (p == -1) + (a == -1) + (l == -1);
    if(failed == 0) return 0;
    return (d < 0 && c < 0) ? 2 : 1;
}

// the reason an invoice is not sent is kept as one status E row, so the sync screen can show it
static void LogNotSent(const CString &invoice, BOOL purchase, const CString &msg)
{
    CString s;
    s.Format("DELETE FROM dbo.AUTOCOUNT_POST WHERE INV_TYPE='%s' AND INVOICE=N'%s' AND STATUS='E'",
        (LPCTSTR)InvType(purchase), (LPCTSTR)SqlQuote(invoice));
    RunSql(s, TRUE);
    s.Format("INSERT INTO dbo.AUTOCOUNT_POST (INV_TYPE,INVOICE,STATUS,MESSAGE,POST_USER,POST_TIME) VALUES ('%s',N'%s','E',N'%s',N'%s',GETDATE())",
        (LPCTSTR)InvType(purchase), (LPCTSTR)SqlQuote(invoice), (LPCTSTR)SqlQuote(msg.Left(1000)), (LPCTSTR)SqlQuote(Trimmed(user.dat[1])));
    RunSql(s, TRUE);
}

// invoices waiting to be posted (never tried, not sent, or failed fewer than 3 times); deleted-in-AutoCount ones wait for the user
int AcPostBatch(CString &summary)
{
    if(!PostTableReady() || SqlValue("SELECT CASE WHEN OBJECT_ID('dbo.AutoCountInvoiceStatus') IS NULL THEN 0 ELSE 1 END") <= 0) {
        summary = "AutoCount sync objects are missing: run 2. AutoCountSync.sql first";
        return 2;
    }
    CStringArray types, invoices;
    {
        CString q;
        q.Format("SELECT TOP %d s.INV_TYPE, s.INVOICE FROM dbo.AutoCountInvoiceStatus s WHERE s.STATE_CODE IN ('W','E') "
            "OR (s.STATE_CODE = 'F' AND (SELECT COUNT(*) FROM dbo.AUTOCOUNT_POST x WHERE x.INV_TYPE = s.INV_TYPE AND x.INVOICE = s.INVOICE AND x.STATUS = 'F') < 3) "
            "ORDER BY s.[DATE], s.INVOICE", AC_POST_MAX);
        OpenRs c(q);
        for(; c.bOpen && c.rows > 0 && !c.rs->EndOfFile; c.rs->MoveNext()) {
            types.Add(Trimmed(c.dbText(1)));
            invoices.Add(Trimmed(c.dbText(2)));
        }
    }
    int posted = 0, notSent = 0, failed = 0, inARow = 0, n;
    for(n = 0; n < invoices.GetSize() && inARow < AC_FAIL_STOP; n++) {
        BOOL purchase = types[n] == "AP", ok;
        CString err = PostErrorsText(invoices[n], purchase, ok);
        if(!ok) { summary = "Cannot run dbo.PostAutoCountError; run the AutoCount SQL scripts"; return 2; }
        if(!err.IsEmpty()) { LogNotSent(invoices[n], purchase, err); notSent++; continue; }
        AcPostInvoice(invoices[n], purchase);
        if(LatestPost(invoices[n], purchase, "'S'") > 0) { posted++; inARow = 0; }
        else { failed++; inARow++; }
        Sleep(AC_PACE_MS * 2);
    }
    summary.Format("Posted %d, not sent %d (reason on the sync screen), failed %d", posted, notSent, failed);
    if(inARow >= AC_FAIL_STOP) summary += "; stopped after repeated failures";
    if(failed == 0) return 0;
    return posted > 0 ? 1 : 2;
}

// Are the invoices we posted still in AutoCount? One listing per type for the posted date range; an invoice
// that is not in the listing is confirmed with its own GET (404 = deleted there: status D, shown on the sync screen).
int AcCompareAll(CString &summary)
{
    if(!PostTableReady() || SqlValue("SELECT CASE WHEN OBJECT_ID('dbo.AutoCountInvoiceStatus') IS NULL THEN 0 ELSE 1 END") <= 0) {
        summary = "AutoCount sync objects are missing: run 2. AutoCountSync.sql first";
        return 2;
    }
    CStringArray types, invoices, docs, dates, amounts;
    {
        OpenRs c("SELECT INV_TYPE, INVOICE, AC_DOCNO, CONVERT(varchar(10),[DATE],120), CONVERT(varchar(30),AMOUNT) "
                 "FROM dbo.AutoCountInvoiceStatus WHERE STATE_CODE = 'P' ORDER BY INV_TYPE, [DATE]");
        for(; c.bOpen && c.rows > 0 && !c.rs->EndOfFile; c.rs->MoveNext()) {
            types.Add(Trimmed(c.dbText(1)));  invoices.Add(Trimmed(c.dbText(2)));  docs.Add(Trimmed(c.dbText(3)));
            dates.Add(Trimmed(c.dbText(4)));  amounts.Add(Trimmed(c.dbText(5)));
        }
    }
    int same = 0, changed = 0, deleted = 0, voided = 0, unread = 0, n;
    CString deletedList;
    for(int t = 0; t < 2; t++) {
        BOOL purchase = t == 1;
        CString minDate, maxDate;
        for(n = 0; n < invoices.GetSize(); n++) {
            if(types[n] != InvType(purchase)) continue;
            if(minDate.IsEmpty() || dates[n] < minDate) minDate = dates[n];
            if(maxDate.IsEmpty() || dates[n] > maxDate) maxDate = dates[n];
        }
        if(minDate.IsEmpty()) continue;

        CStringArray objs;
        CString err;
        CMapStringToString total, cancelled;
        BOOL listed = AcListAll("GET", DocPath(purchase) + "/listing?startDate=" + minDate + "T00:00:00&endDate=" + maxDate + "T23:59:59", objs, err);
        for(n = 0; listed && n < objs.GetSize(); n++) {
            CString key = Trimmed(AcJsonGet(objs[n], "docNo"));
            key.MakeLower();
            total[key] = AcJsonGet(objs[n], "finalTotal");
            cancelled[key] = AcJsonGet(objs[n], "cancelled");
        }
        for(n = 0; n < invoices.GetSize(); n++) {
            if(types[n] != InvType(purchase)) continue;
            CString key = docs[n], tw = amounts[n], acTotal, flag;
            key.MakeLower();
            long pk = LatestPost(invoices[n], purchase, "'S'");
            if(pk == 0) continue;
            if(key.IsEmpty()) { unread++; continue; }     // posted but the AutoCount doc no is unknown: nothing to compare
            if(listed && total.Lookup(key, acTotal)) {
                cancelled.Lookup(key, flag);
                CString msg, s;
                if(flag == "true")                                { msg = "VOIDED in AutoCount"; voided++; }
                else if(fabs(atof(acTotal) - atof(tw)) >= 0.005)  { msg = "Changed in AutoCount: total AutoCount " + acTotal + ", TradeWin " + tw; changed++; }
                else                                              { msg = "Checked OK"; same++; }
                s.Format("UPDATE dbo.AUTOCOUNT_POST SET CHECK_MSG=N'%s', CHECK_TIME=GETDATE() WHERE PKKEY=%ld", (LPCTSTR)SqlQuote(msg), pk);
                RunSql(s, TRUE);
                continue;
            }
            // not in the listing (or no listing): confirm one by one
            AcCheckInvoice(invoices[n], purchase);
            if(LatestPost(invoices[n], purchase, "'D'") > 0 && LatestPost(invoices[n], purchase, "'S'") == 0) {
                deleted++;
                if(deletedList.GetLength() < 200) deletedList += (deletedList.IsEmpty() ? "" : ", ") + invoices[n];
            }
            else if(LatestPost(invoices[n], purchase, "'S'") > 0) {
                CString chk = PostField(LatestPost(invoices[n], purchase, "'S'"), "CHECK_MSG");
                if(chk.Left(7) == "Changed") changed++; else if(chk == "Checked OK") same++; else unread++;
            }
            Sleep(AC_PACE_MS);
        }
    }
    summary.Format("Checked %d: OK %d, changed %d, voided %d, DELETED IN AUTOCOUNT %d%s%s, not readable %d",
        same + changed + voided + deleted + unread, same, changed, voided, deleted,
        deleted ? ": " : "", (LPCTSTR)deletedList, unread);
    return unread > 0 ? 1 : 0;
}
