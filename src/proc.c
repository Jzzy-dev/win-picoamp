// proc.c - see proc.h
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "proc.h"
#include "sys.h"

#ifdef _WIN32
#include <windows.h>

struct proc { HANDLE h, out; char buf[4096]; size_t have, at; bool end; };

static wchar_t *w_of(const char *s)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    wchar_t *w = malloc(sizeof(wchar_t) * (n > 0 ? n : 1));
    if (n <= 0) w[0] = 0; else MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    return w;
}

// one argument as the C runtime reads it back: in quotes, \ before " doubled
static void quote(char **o, size_t *len, size_t *cap, const char *a)
{
    size_t need = *len + strlen(a) * 2 + 4;
    if (need > *cap) { *cap = need * 2; *o = realloc(*o, *cap); }
    char *p = *o + *len;
    if (*len) *p++ = ' ';
    *p++ = '"';
    for (const char *s = a; ; s++)
    {
        size_t bs = 0;
        while (*s == '\\') { bs++; s++; }
        if (!*s) { while (bs--) { *p++ = '\\'; *p++ = '\\'; } break; }
        if (*s == '"') { while (bs--) { *p++ = '\\'; *p++ = '\\'; } *p++ = '\\'; *p++ = '"'; }
        else { while (bs--) *p++ = '\\'; *p++ = *s; }
    }
    *p++ = '"';
    *p = 0;
    *len = (size_t)(p - *o);
}

proc *proc_start(const char *const *argv, bool merge)
{
    char *cl = NULL;
    size_t len = 0, cap = 0;
    for (int i = 0; argv[i]; i++) quote(&cl, &len, &cap, argv[i]);
    if (!cl) return NULL;
    SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
    HANDLE rd, wr, nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, NULL);
    if (!CreatePipe(&rd, &wr, &sa, 1 << 16)) { free(cl); CloseHandle(nul); return NULL; }
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si = { sizeof si };
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = nul;
    si.hStdOutput = wr;
    si.hStdError = merge ? wr : nul;
    PROCESS_INFORMATION pi;
    wchar_t *wcl = w_of(cl), *app = NULL;
    // a full path: exactly that program
    if (strchr(argv[0], '\\') || strchr(argv[0], '/')) app = w_of(argv[0]);
    BOOL ok = CreateProcessW(app, wcl, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    free(wcl); free(app); free(cl);
    CloseHandle(wr);
    CloseHandle(nul);
    if (!ok) { CloseHandle(rd); return NULL; }
    CloseHandle(pi.hThread);
    proc *p = calloc(1, sizeof *p);
    p->h = pi.hProcess;
    p->out = rd;
    return p;
}

static long raw_read(proc *p, void *b, size_t n)
{
    DWORD got = 0;
    if (!ReadFile(p->out, b, (DWORD)(n > 1u << 30 ? 1u << 30 : n), &got, NULL))
        return GetLastError() == ERROR_BROKEN_PIPE ? 0 : -1;
    return (long)got;
}

int proc_wait(proc *p)
{
    if (!p) return -1;
    CloseHandle(p->out);
    WaitForSingleObject(p->h, INFINITE);
    DWORD code = (DWORD)-1;
    GetExitCodeProcess(p->h, &code);
    CloseHandle(p->h);
    free(p);
    return (int)code;
}

void proc_kill(proc *p) { if (p) TerminateProcess(p->h, 1); }

static bool is_file(const char *path)
{
    wchar_t *w = w_of(path);
    DWORD a = GetFileAttributesW(w);
    free(w);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

bool proc_which(const char *name, char *out, size_t n)
{
    wchar_t me[MAX_PATH];
    char dir[MAX_PATH * 3] = "", t[MAX_PATH * 4];
    DWORD k = GetModuleFileNameW(NULL, me, MAX_PATH);
    if (k && k < MAX_PATH)
    {
        WideCharToMultiByte(CP_UTF8, 0, me, -1, dir, sizeof dir, NULL, NULL);
        char *s = strrchr(dir, '\\');
        if (s) *s = 0;
        snprintf(t, sizeof t, "%s\\%s.exe", dir, name);
        if (is_file(t)) { snprintf(out, n, "%s", t); return true; }
        snprintf(t, sizeof t, "%s\\tools\\%s.exe", dir, name);
        if (is_file(t)) { snprintf(out, n, "%s", t); return true; }
    }
    wchar_t wn[64], found[MAX_PATH];
    MultiByteToWideChar(CP_UTF8, 0, name, -1, wn, 64);
    if (SearchPathW(NULL, wn, L".exe", MAX_PATH, found, NULL))
    {
        // (not the Microsoft Store's stand-in for python: it only offers the Store)
        if (!wcsstr(found, L"\\WindowsApps\\") || wcscmp(wn, L"python"))
        {
            WideCharToMultiByte(CP_UTF8, 0, found, -1, out, (int)n, NULL, NULL);
            return true;
        }
    }
    const char *la = getenv("LOCALAPPDATA");
    if (la)
    {
        snprintf(t, sizeof t, "%s\\Microsoft\\WinGet\\Links\\%s.exe", la, name);
        if (is_file(t)) { snprintf(out, n, "%s", t); return true; }
    }
    return false;
}

bool proc_rename(const char *from, const char *to)
{
    wchar_t *a = w_of(from), *b = w_of(to);
    BOOL ok = MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED);
    free(a); free(b);
    return ok;
}

#else   // ---------------------------------------------------------------- POSIX (the test build)
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/wait.h>

struct proc { pid_t pid; int out; char buf[4096]; size_t have, at; bool end; };

proc *proc_start(const char *const *argv, bool merge)
{
    int fd[2];
    if (pipe(fd)) return NULL;
    pid_t pid = fork();
    if (pid < 0) { close(fd[0]); close(fd[1]); return NULL; }
    if (!pid)
    {
        int nul = open("/dev/null", O_RDWR);
        dup2(nul, 0);
        dup2(fd[1], 1);
        dup2(merge ? fd[1] : nul, 2);
        close(fd[0]);
        execvp(argv[0], (char *const *)argv);
        _exit(127);
    }
    close(fd[1]);
    proc *p = calloc(1, sizeof *p);
    p->pid = pid;
    p->out = fd[0];
    return p;
}

static long raw_read(proc *p, void *b, size_t n)
{
    for (;;)
    {
        ssize_t k = read(p->out, b, n);
        if (k >= 0) return (long)k;
        if (errno != EINTR) return -1;
    }
}

int proc_wait(proc *p)
{
    if (!p) return -1;
    close(p->out);
    int st = 0;
    while (waitpid(p->pid, &st, 0) < 0 && errno == EINTR) { }
    free(p);
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

void proc_kill(proc *p) { if (p) kill(p->pid, SIGTERM); }

bool proc_which(const char *name, char *out, size_t n)
{
    // PICOAMP_TOOLS: a folder first (the tests)
    const char *first = getenv("PICOAMP_TOOLS"), *path = getenv("PATH");
    char t[4096];
    struct stat st;
    if (first)
    {
        snprintf(t, sizeof t, "%s/%s", first, name);
        if (!stat(t, &st) && S_ISREG(st.st_mode) && !access(t, X_OK)) { snprintf(out, n, "%s", t); return true; }
        if (getenv("PICOAMP_TOOLS_ONLY")) return false;
    }
    for (const char *p = path ? path : ""; *p; )
    {
        const char *e = strchr(p, ':');
        size_t l = e ? (size_t)(e - p) : strlen(p);
        snprintf(t, sizeof t, "%.*s/%s", (int)l, p, name);
        if (l && !stat(t, &st) && S_ISREG(st.st_mode) && !access(t, X_OK)) { snprintf(out, n, "%s", t); return true; }
        p += l + (e ? 1 : 0);
        if (!e) break;
    }
    return false;
}

bool proc_rename(const char *from, const char *to) { return !rename(from, to); }
#endif

long proc_read(proc *p, void *buf, size_t n)
{
    if (p->at < p->have)
    {
        size_t k = p->have - p->at < n ? p->have - p->at : n;
        memcpy(buf, p->buf + p->at, k);
        p->at += k;
        return (long)k;
    }
    return raw_read(p, buf, n);
}

bool proc_line(proc *p, char *line, size_t n)
{
    size_t l = 0;
    for (;;)
    {
        if (p->at >= p->have)
        {
            if (p->end) break;
            long k = raw_read(p, p->buf, sizeof p->buf);
            if (k <= 0) { p->end = true; break; }
            p->have = (size_t)k;
            p->at = 0;
        }
        char c = p->buf[p->at++];
        if (c == '\n' || c == '\r')
        {
            if (!l) continue;           // ("\r\n", empty lines)
            line[l] = 0;
            return true;
        }
        if (l + 1 < n) line[l++] = c;
    }
    line[l] = 0;
    return l > 0;
}

int proc_run(const char *const *argv, char *first, size_t n)
{
    proc *p = proc_start(argv, true);
    if (first && n) first[0] = 0;
    if (!p) return -1;
    char line[512];
    bool got = false;
    while (proc_line(p, line, sizeof line))
        if (!got && first) { snprintf(first, n, "%s", line); got = true; }
    return proc_wait(p);
}
