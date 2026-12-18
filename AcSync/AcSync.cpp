// AcSync.cpp : AutoCount sync runner for the Windows Task Scheduler and for the AutoCount Sync screen of menu.exe.
//   AcSync.exe /run                       run every enabled job of AUTOCOUNT_SCHEDULE that is due (schedule: every 5 minutes)
//   AcSync.exe /job=PULL|POST|COMPARE|ALL [/manual]   run now, whatever the schedule says
// Reads PROVIDER.SYS (first line) from its own folder, like menu.exe. Exit code 0 ok, 1 partly, 2 failed or cannot start.
// Notes: ToBeUpdate20261209\README_AutoCount.md, "Sync".

#include "AcSyncShim.h"
#include "../AutoCountApi.h"
#include <stdio.h>

_ConnectionPtr cnn;
AcShimUser user = { { "", "ACSYNC", "", "" } };

static FILE *s_log = NULL;
static BOOL s_quiet = FALSE;

static void Log(const char *text)
{
    SYSTEMTIME t;
    GetLocalTime(&t);
    char line[2400];
    _snprintf(line, sizeof(line) - 1, "%04d-%02d-%02d %02d:%02d:%02d  %s", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, text);
    line[sizeof(line) - 1] = 0;
    if(!s_quiet) printf("%s\n", line);
    if(s_log) { fprintf(s_log, "%s\n", line); fflush(s_log); }
}

int AcMsg(const char *text, UINT flags)
{
    CString t = text;
    t.Replace("\r", "");
    t.Replace("\n", " | ");
    Log(t);
    return (flags & MB_YESNO) ? IDYES : IDOK;
}

static CString VarText(const _variant_t &v)
{
    if(v.vt == VT_NULL || v.vt == VT_EMPTY) return "";
    try { return CString((LPCTSTR)_bstr_t(v)); }
    catch(_com_error &) { return ""; }
}

OpenRs::OpenRs(CString sql)
{
    bOpen = FALSE;
    rows = 0;
    try {
        rs.CreateInstance(__uuidof(Recordset));
        rs->CursorLocation = adUseClient;
        rs->Open((LPCTSTR)sql, _variant_t((IDispatch *)cnn), adOpenStatic, adLockReadOnly, adCmdText);
        rows = rs->RecordCount;
        bOpen = TRUE;
    }
    catch(_com_error &e) {
        Log(CString("SQL error: ") + (LPCTSTR)e.Description());
    }
}

OpenRs::~OpenRs()
{
    try { if(bOpen && rs->State != adStateClosed) rs->Close(); } catch(_com_error &) { }
}

CString OpenRs::dbText(int field)
{
    try { return VarText(rs->Fields->Item[(long)(field - 1)]->Value); }
    catch(_com_error &) { return ""; }
}

CString SqlText(CString sql, int fld, _ConnectionPtr)
{
    OpenRs r(sql);
    return (r.bOpen && r.rows > 0) ? r.dbText(fld) : CString("");
}

double SqlValue(CString sql, int fld, _ConnectionPtr cn)
{
    return atof(SqlText(sql, fld, cn));
}

BOOL RunSql(const char *sql, BOOL showError, BOOL, _ConnectionPtr)
{
    try {
        _variant_t affected;
        cnn->CommandTimeout = 300;
        cnn->Execute(_bstr_t(sql), &affected, adCmdText | adExecuteNoRecords);
        return TRUE;
    }
    catch(_com_error &e) {
        if(showError) Log(CString("SQL error: ") + (LPCTSTR)e.Description());
        return FALSE;
    }
}

static CString QuoteSql(const CString &s) { CString t = s; t.Replace("'", "''"); return t; }

static CString ExeFolder()
{
    char path[MAX_PATH];
    GetModuleFileName(NULL, path, MAX_PATH);
    CString p = path;
    return p.Left(p.ReverseFind('\\') + 1);
}

static BOOL Connect()
{
    CString file = ExeFolder() + "PROVIDER.SYS", cs;
    FILE *f = fopen(file, "r");
    if(!f) f = fopen("PROVIDER.SYS", "r");          // started by menu.exe: its current folder
    if(!f) { Log("Cannot open " + file + "; AcSync.exe must sit in the TradeWin program folder"); return FALSE; }
    char line[1024];
    while(fgets(line, sizeof(line), f)) {
        cs = line;
        cs.TrimLeft(); cs.TrimRight();
        if(!cs.IsEmpty()) break;
    }
    fclose(f);
    if(cs.Left(9).CompareNoCase("Provider=")) { Log("PROVIDER.SYS: first line is not an ADO connection string"); return FALSE; }
    try {
        cnn.CreateInstance(__uuidof(Connection));
        cnn->ConnectionTimeout = 30;
        cnn->Open((LPCTSTR)cs, "", "", adConnectUnspecified);
    }
    catch(_com_error &e) {
        Log(CString("Cannot connect to the database: ") + (LPCTSTR)e.Description());
        return FALSE;
    }
    return TRUE;
}

static CString RunUser()
{
    char u[256] = "", c[256] = "";
    DWORD n = sizeof(u), m = sizeof(c);
    GetUserName(u, &n);
    GetComputerName(c, &m);
    CString s;
    s.Format("%s@%s", u, c);
    return s;
}

// one job: take the lock (one run at a time, a run older than 30 minutes counts as dead), run, write the log and the schedule row
static int RunJob(const char *job, char trigger)
{
    CString j = job, token, q;
    token.Format("%s-%lu-%lu", (LPCTSTR)RunUser(), GetCurrentProcessId(), GetTickCount());
    q.Format("UPDATE dbo.AUTOCOUNT_SCHEDULE SET RUNNING_SINCE=GETDATE(), RUNNING_TOKEN=N'%s', LAST_START=GETDATE() "
             "WHERE JOB='%s' AND (RUNNING_SINCE IS NULL OR RUNNING_SINCE < DATEADD(MINUTE,-30,GETDATE()))", (LPCTSTR)QuoteSql(token), job);
    RunSql(q, TRUE);
    q.Format("SELECT COUNT(*) FROM dbo.AUTOCOUNT_SCHEDULE WHERE JOB='%s' AND RUNNING_TOKEN=N'%s'", job, (LPCTSTR)QuoteSql(token));
    if(SqlValue(q) < 1) { Log(j + ": skipped, it is already running (or the schedule row is missing)"); return 0; }

    Log(j + ": start");
    q.Format("INSERT dbo.AUTOCOUNT_SYNC_LOG (JOB,TRIGGERED,STARTED,RUN_USER) VALUES ('%s','%c',GETDATE(),N'%s')", job, trigger, (LPCTSTR)QuoteSql(RunUser()));
    RunSql(q, TRUE);
    q.Format("SELECT ISNULL(MAX(PKKEY),0) FROM dbo.AUTOCOUNT_SYNC_LOG WHERE JOB='%s'", job);
    long logKey = (long)SqlValue(q);

    CString summary;
    int rc;
    if(j == "PULL")         rc = AcPullMaster(summary);
    else if(j == "POST")    rc = AcPostBatch(summary);
    else                    rc = AcCompareAll(summary);
    char st = rc == 0 ? 'S' : (rc == 1 ? 'P' : 'F');
    Log(j + ": " + summary);

    q.Format("UPDATE dbo.AUTOCOUNT_SYNC_LOG SET ENDED=GETDATE(), STATUS='%c', MESSAGE=N'%s' WHERE PKKEY=%ld", st, (LPCTSTR)QuoteSql(summary.Left(1000)), logKey);
    RunSql(q, TRUE);
    q.Format("UPDATE dbo.AUTOCOUNT_SCHEDULE SET LAST_END=GETDATE(), LAST_STATUS='%c', LAST_MESSAGE=N'%s', RUNNING_SINCE=NULL, RUNNING_TOKEN=NULL "
             "WHERE JOB='%s' AND RUNNING_TOKEN=N'%s'", st, (LPCTSTR)QuoteSql(summary.Left(1000)), job, (LPCTSTR)QuoteSql(token));
    RunSql(q, TRUE);
    return rc;
}

// jobs whose time has come: daily at each HH:MM of RUN_TIME (a comma list; each time runs once a day, after that time)
// or every INTERVAL_MIN minutes. Times are compared as 'yyyy-mm-dd hh:mm:ss' texts, which sort like dates.
static void DueJobs(CStringArray &jobs)
{
    CString now = SqlText("SELECT CONVERT(varchar(19),GETDATE(),120)");
    CString today = now.Left(10);
    OpenRs r("SELECT JOB, RUN_MODE, ISNULL(RUN_TIME,''), ISNULL(INTERVAL_MIN,0), ISNULL(CONVERT(varchar(19),LAST_START,120),''), "
             "DATEDIFF(MINUTE, ISNULL(LAST_START,'19000101'), GETDATE()) FROM dbo.AUTOCOUNT_SCHEDULE "
             "WHERE ENABLED=1 AND (RUNNING_SINCE IS NULL OR RUNNING_SINCE < DATEADD(MINUTE,-30,GETDATE())) "
             "ORDER BY CASE JOB WHEN 'PULL' THEN 1 WHEN 'POST' THEN 2 ELSE 3 END");
    for(; r.bOpen && r.rows > 0 && !r.rs->EndOfFile; r.rs->MoveNext()) {
        CString job = r.dbText(1), mode = r.dbText(2), times = r.dbText(3), last = r.dbText(5);
        job.TrimRight(); mode.TrimRight(); times.TrimRight(); last.TrimRight();
        BOOL due = FALSE;
        if(mode == "I") {
            int every = atoi(r.dbText(4));
            due = every > 0 && (last.IsEmpty() || atoi(r.dbText(6)) >= every);
        }
        else {
            for(int p = 0; p < times.GetLength() && !due; ) {
                int q = times.Find(',', p);
                CString t = times.Mid(p, q < 0 ? times.GetLength() : q - p);
                p = q < 0 ? times.GetLength() : q + 1;
                t.TrimLeft(); t.TrimRight();
                if(t.GetLength() != 5 || t[2] != ':') continue;
                CString slot = today + " " + t + ":00";
                if(now >= slot && (last.IsEmpty() || last < slot)) due = TRUE;
            }
        }
        if(due) jobs.Add(job);
    }
}

int main(int argc, char *argv[])
{
    if(!AfxWinInit(::GetModuleHandle(NULL), NULL, ::GetCommandLine(), 0)) return 2;
    CoInitialize(NULL);

    CString logFile = ExeFolder() + "AcSync.log";
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if(GetFileAttributesEx(logFile, GetFileExInfoStandard, &fa) && fa.nFileSizeLow > 1000000) DeleteFile(logFile);
    s_log = fopen(logFile, "a");

    BOOL run = FALSE, manual = FALSE;
    CString job;
    for(int i = 1; i < argc; i++) {
        CString a = argv[i];
        if(!a.CompareNoCase("/run")) run = TRUE;
        else if(!a.CompareNoCase("/manual")) manual = TRUE;
        else if(!a.CompareNoCase("/quiet")) s_quiet = TRUE;
        else if(!a.Left(5).CompareNoCase("/job=")) { job = a.Mid(5); job.MakeUpper(); }
    }
    if(!run && job.IsEmpty()) {
        printf("AcSync.exe /run                         run the jobs that are due\n"
               "AcSync.exe /job=PULL|POST|COMPARE|ALL [/manual]   run now\n");
        return 2;
    }
    if(!Connect()) return 2;
    if(SqlValue("SELECT CASE WHEN OBJECT_ID('dbo.AUTOCOUNT_SCHEDULE') IS NULL THEN 0 ELSE 1 END") < 1) {
        Log("AUTOCOUNT_SCHEDULE is missing: run 2. AutoCountSync.sql first");
        return 2;
    }

    CStringArray jobs;
    if(run) DueJobs(jobs);
    else if(job == "ALL") { jobs.Add("PULL"); jobs.Add("POST"); jobs.Add("COMPARE"); }
    else if(job == "PULL" || job == "POST" || job == "COMPARE") jobs.Add(job);
    else { Log("Unknown job " + job); return 2; }

    int worst = 0;
    if(run && jobs.GetSize() == 0) Log("nothing due");
    for(int k = 0; k < jobs.GetSize(); k++) {
        int rc = RunJob(jobs[k], run ? 'S' : (manual ? 'M' : 'S'));
        if(rc > worst) worst = rc;
    }
    if(s_log) fclose(s_log);
    return worst;
}
