// moviewin_win32.c - PicoTube's movie maker (Y): a video file or a link
// (YouTube ...) to a PicoTube movie (NAME.PTV + NAME.MP3, ptvconv.c), saved
// on this PC; then, if wanted, in the outbox: the cartridge fetches it to its
// card's /MOVIES (on the MSX: PicoTube, F).
#include <windows.h>
#include <commctrl.h>
#include <shlobj.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "ptvconv.h"
#include "ptvwrite.h"
#include "proc.h"
#include "config.h"
#include "msxlink.h"
#include "sys.h"
#include "ui.h"
#include "util.h"
#include "vesp.h"

enum { ID_TOOLS = 100, ID_RECHECK, ID_GET_FF, ID_GET_YT, ID_SRC, ID_BROWSE, ID_PASTE, ID_MODE, ID_BRIGHT,
       ID_DIR, ID_DIR_PICK, ID_DIR_OPEN, ID_COOKIES, ID_KBPS, ID_MP3, ID_WIFI, ID_AUTOSEND, ID_GO, ID_STOP, ID_PROG, ID_STATUS, ID_BOX, ID_BOX_DEL, ID_BOX_ADD, ID_HINT,
       ID_OPEN_LINK, ID_COPY_LINK, ID_SHOW_FILE, ID_VIEW, ID_TO_CARD, ID_BORDERS };
#define WM_CARD (WM_APP + 2)
#define WM_TOOLS (WM_APP + 1)
#define TIMER 1

static HWND win, owner;
static HFONT font;
static int dpi = 96;
static ptv_tools tools;
static volatile bool checking;
static int last_phase = -1;

static int S(int v) { return MulDiv(v, dpi, 96); }

static wchar_t *W(const char *s)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    wchar_t *w = malloc(sizeof(wchar_t) * (n > 0 ? n : 1));
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n); else w[0] = 0;
    return w;
}
static void set_text(int id, const char *s) { wchar_t *w = W(s); SetDlgItemTextW(win, id, w); free(w); }
static void get_text(int id, char *out, int n)
{
    wchar_t w[2048];
    GetDlgItemTextW(win, id, w, 2048);
    WideCharToMultiByte(CP_UTF8, 0, w, -1, out, n, NULL, NULL);
}

static HWND add(const wchar_t *cls, const wchar_t *text, DWORD style, int x, int y, int w, int h, int id)
{
    HWND c = CreateWindowExW(!wcscmp(cls, L"EDIT") || !wcscmp(cls, L"LISTBOX") || !wcscmp(cls, WC_LISTVIEWW) ? WS_EX_CLIENTEDGE : 0, cls, text,
                             WS_CHILD | WS_VISIBLE | style, S(x), S(y), S(w), S(h), win, (HMENU)(INT_PTR)id, NULL, NULL);
    SendMessageW(c, WM_SETFONT, (WPARAM)font, TRUE);
    return c;
}

// ---------------------------------------------------------------- the programs
static int check_main(void *a)
{
    (void)a;
    ptvconv_check(&tools);
    checking = false;
    if (win) PostMessageW(win, WM_TOOLS, 0, 0);
    return 0;
}
static void recheck(void)
{
    if (checking) return;
    checking = true;
    set_text(ID_TOOLS, "Looking for ffmpeg, yt-dlp and Python ...");
    sys_thread *t = sys_thread_start(check_main, NULL);
    if (t) sys_thread_detach(t); else checking = false;
}

static void tool_line(char *o, size_t n, const char *name, const ptv_tool *t, const char *missing)
{
    size_t k = strlen(o);
    if (t->ok) snprintf(o + k, n - k, "%-8s  OK   %s\r\n", name, t->version);
    else snprintf(o + k, n - k, "%-8s  --   %s\r\n", name, missing);
}

static void show_tools(void)
{
    char t[2000] = "";
    tool_line(t, sizeof t, "ffmpeg", &tools.ffmpeg, "not found: needed (Get ffmpeg)");
    tool_line(t, sizeof t, "ffprobe", &tools.ffprobe, "not found: needed (comes with ffmpeg)");
    tool_line(t, sizeof t, "yt-dlp", &tools.ytdlp, "not found: only for links (Get yt-dlp)");
    // YouTube's JavaScript challenge (yt-dlp 2025.11 on): Deno, else Node 20+
    if (tools.deno.ok) tool_line(t, sizeof t, "Deno", &tools.deno, "");
    else if (tools.node.ok) tool_line(t, sizeof t, "Node", &tools.node, "");
    else { ptv_tool none = { "", "", false }; tool_line(t, sizeof t, "Deno", &none, "not found: YouTube needs it (Get Deno)"); }
    set_text(ID_TOOLS, t);
    EnableWindow(GetDlgItem(win, ID_GET_FF), TRUE);
    // (ffmpeg there, no JavaScript program: the button gets Deno)
    SetDlgItemTextW(win, ID_GET_FF, tools.ffmpeg.ok && !tools.deno.ok && !tools.node.ok ? L"Get Deno" : L"Get ffmpeg");
    SetDlgItemTextW(win, ID_GET_YT, tools.ytdlp.ok ? L"Update yt-dlp" : L"Get yt-dlp");
}

// a command in a console window the user sees (installing: its questions and answers)
static void console(const char *cmd)
{
    char cl[1400];
    // (/s and quotes round it all: cmd takes off just those, the command's own quotes stay)
    snprintf(cl, sizeof cl, "/s /k \"%s\"", cmd);
    wchar_t *w = W(cl);
    ShellExecuteW(win, L"open", L"cmd.exe", w, NULL, SW_SHOWNORMAL);
    free(w);
}
static bool have_winget(void) { char p[1024]; return proc_which("winget", p, sizeof p); }

static void get_ffmpeg(void)
{
    if (have_winget())
    {
        if (MessageBoxW(win, L"Install ffmpeg with winget (Gyan.FFmpeg)?\n\nA console window shows it; then press Check again here.\n"
                             L"(PicoAmp may need a restart to see the new PATH; or copy ffmpeg.exe and ffprobe.exe next to PicoAmp.exe.)",
                        L"PicoTube movies", MB_YESNO | MB_ICONQUESTION) == IDYES)
            console("winget install --id Gyan.FFmpeg -e");
    }
    else plat_open_url("https://www.gyan.dev/ffmpeg/builds/");
}

// Deno: the JavaScript program yt-dlp solves YouTube's challenge with
static void get_deno(void)
{
    if (have_winget())
    {
        if (MessageBoxW(win, L"Install Deno with winget (DenoLand.Deno)?\n\nyt-dlp needs it for YouTube since November 2025 "
                             L"(YouTube's JavaScript challenge). A console window shows it; then press Check again here.\n"
                             L"(PicoAmp may need a restart to see the new PATH.)",
                        L"PicoTube movies", MB_YESNO | MB_ICONQUESTION) == IDYES)
            console("winget install --id DenoLand.Deno -e");
    }
    else plat_open_url("https://deno.com/");
}

static void get_ytdlp(void)
{
    char cmd[1200];
    ptvconv_pip_cmd(&tools, cmd, sizeof cmd);
    if (tools.ytdlp.ok && !tools.ytdlp_module)
    {
        // yt-dlp.exe updates itself
        snprintf(cmd, sizeof cmd, "\"%s\" -U", tools.ytdlp.path);
        console(cmd);
    }
    else if (cmd[0])
    {
        if (MessageBoxW(win, L"Install or update yt-dlp with Python's pip?\n\nA console window shows it; then press Check again here.",
                        L"PicoTube movies", MB_YESNO | MB_ICONQUESTION) == IDYES)
            console(cmd);
    }
    else if (have_winget())
    {
        if (MessageBoxW(win, L"Install yt-dlp with winget (yt-dlp.yt-dlp)?\n\nA console window shows it; then press Check again here.",
                        L"PicoTube movies", MB_YESNO | MB_ICONQUESTION) == IDYES)
            console("winget install --id yt-dlp.yt-dlp -e");
    }
    else plat_open_url("https://github.com/yt-dlp/yt-dlp/releases/latest");
}

// ---------------------------------------------------------------- YouTube's sign-in
// (cfg.movie_cookies: "" none, "firefox", or a cookies.txt; the list shows which)
static void cookies_fill(HWND c)
{
    SendMessageW(c, CB_RESETCONTENT, 0, 0);
    SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)L"None (until YouTube asks: \"not a bot\")");
    SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)L"Firefox's cookies (signed in to YouTube there)");
    wchar_t f[1200];
    if (cfg.movie_cookies[0] && u_stricmp(cfg.movie_cookies, "firefox"))
    {
        wchar_t w[1100];
        MultiByteToWideChar(CP_UTF8, 0, cfg.movie_cookies, -1, w, 1100);
        swprintf(f, 1200, L"cookies.txt: %ls", w);
    }
    else swprintf(f, 1200, L"A cookies.txt file ...");
    SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)f);
    SendMessageW(c, CB_SETCURSEL, !cfg.movie_cookies[0] ? 0 : !u_stricmp(cfg.movie_cookies, "firefox") ? 1 : 2, 0);
}

static void cookies_pick(HWND c)
{
    int i = (int)SendMessageW(c, CB_GETCURSEL, 0, 0);
    if (i == 0) cfg.movie_cookies[0] = 0;
    else if (i == 1) u_copy(cfg.movie_cookies, sizeof cfg.movie_cookies, "firefox");
    else
    {
        wchar_t file[1100] = L"";
        OPENFILENAMEW of = { sizeof of };
        of.hwndOwner = win;
        of.lpstrFilter = L"cookies.txt (Netscape format)\0*.txt\0All files\0*.*\0";
        of.lpstrFile = file;
        of.nMaxFile = 1100;
        of.lpstrTitle = L"YouTube's cookies for yt-dlp (exported from a browser signed in to YouTube)";
        of.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER;
        if (GetOpenFileNameW(&of)) WideCharToMultiByte(CP_UTF8, 0, file, -1, cfg.movie_cookies, (int)sizeof cfg.movie_cookies, NULL, NULL);
    }
    config_save();
    cookies_fill(c);
}

// ---------------------------------------------------------------- choosing
static void browse(void)
{
    wchar_t file[2048] = L"";
    OPENFILENAMEW of = { sizeof of };
    of.hwndOwner = win;
    of.lpstrFilter = L"Videos\0*.mp4;*.mkv;*.avi;*.mov;*.webm;*.wmv;*.mpg;*.mpeg;*.m4v;*.flv;*.ts;*.3gp\0All files\0*.*\0";
    of.lpstrFile = file;
    of.nMaxFile = 2048;
    of.lpstrTitle = L"A video for PicoTube";
    of.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER;
    if (GetOpenFileNameW(&of)) SetDlgItemTextW(win, ID_SRC, file);
}

static void show_box(void);

// Add...: movies (and MP3s) made before, from anywhere, into the card's list
static void add_files(void)
{
    enum { N = 32768 };
    wchar_t *file = calloc(N, sizeof *file);
    if (!file) return;
    char d[1024];
    get_text(ID_DIR, d, sizeof d);
    wchar_t *wd = W(d);
    OPENFILENAMEW of = { sizeof of };
    of.hwndOwner = win;
    of.lpstrFilter = L"PicoTube movies (*.PTV)\0*.ptv\0PicoTube movies and MP3s\0*.ptv;*.mp3\0All files\0*.*\0";
    of.lpstrFile = file;
    of.nMaxFile = N;
    of.lpstrInitialDir = wd;
    of.lpstrTitle = L"Movies for the PicoVerse's card";
    of.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_ALLOWMULTISELECT;
    if (GetOpenFileNameW(&of))
    {
        // one file: its path; more: the folder, then the names (each ended by a 0, then a 0)
        const wchar_t *dir = file, *n = file + wcslen(file) + 1;
        if (!*n) n = NULL;
        do
        {
            wchar_t full[2048];
            if (n) swprintf(full, 2048, L"%ls\\%ls", dir, n);
            else swprintf(full, 2048, L"%ls", dir);
            char u[4096];
            WideCharToMultiByte(CP_UTF8, 0, full, -1, u, sizeof u, NULL, NULL);
            ptvconv_outbox_add(u);
            if (n) n += wcslen(n) + 1;
        } while (n && *n);
        show_box();
    }
    free(wd);
    free(file);
}

static void paste(void)
{
    if (!OpenClipboard(win)) return;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    wchar_t *t = h ? GlobalLock(h) : NULL;
    if (t) { SetDlgItemTextW(win, ID_SRC, t); GlobalUnlock(h); }
    CloseClipboard();
}

static void pick_dir(void)
{
    BROWSEINFOW bi = { 0 };
    bi.hwndOwner = win;
    bi.lpszTitle = L"Where PicoTube's movies are saved";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE id = SHBrowseForFolderW(&bi);
    if (!id) return;
    wchar_t p[MAX_PATH];
    if (SHGetPathFromIDListW(id, p)) SetDlgItemTextW(win, ID_DIR, p);
    CoTaskMemFree(id);
}

// the modes (the bigger pictures: each step 10% wider and taller; PicoTube 1.14 and
// later)
#define N_MODES 9
static const char *const modes[N_MODES] = { "s8", "s8x110", "s8x121", "s8x133", "s5", "s5l", "s5x110", "s5x121", "s5x133" };
static const wchar_t *const mode_names[N_MODES] = {
    L"SCREEN 8, 128 x 106 (best)", L"SCREEN 8, 140 x 116", L"SCREEN 8, 156 x 128",
    L"SCREEN 8, 172 x 140", L"SCREEN 5, 128 x 106", L"SCREEN 5 large, 192 x 144",
    L"SCREEN 5, 212 x 158", L"SCREEN 5, 232 x 174", L"SCREEN 5, 252 x 192" };

static void save_settings(void)
{
    char d[1024];
    get_text(ID_DIR, d, sizeof d);
    u_copy(cfg.movie_dir, sizeof cfg.movie_dir, strcmp(d, ptvconv_default_dir()) ? d : "");
    int m = (int)SendDlgItemMessageW(win, ID_MODE, CB_GETCURSEL, 0, 0);
    u_copy(cfg.movie_mode, sizeof cfg.movie_mode, m >= 0 && m < N_MODES ? modes[m] : "s8");
    cfg.movie_bright = (int)SendDlgItemMessageW(win, ID_BRIGHT, CB_GETCURSEL, 0, 0) - 2;
    int kb = (int)SendDlgItemMessageW(win, ID_KBPS, CB_GETCURSEL, 0, 0);
    cfg.movie_kbps = kb == 1 ? 128 : kb == 2 ? 64 : kb == 3 ? 0 : 96;
    cfg.movie_mp3 = IsDlgButtonChecked(win, ID_MP3) == BST_CHECKED;
    cfg.movie_keep_borders = IsDlgButtonChecked(win, ID_BORDERS) != BST_CHECKED;
    cfg.movie_send = IsDlgButtonChecked(win, ID_AUTOSEND) == BST_CHECKED;
    int wf = (int)SendDlgItemMessageW(win, ID_WIFI, CB_GETCURSEL, 0, 0);
    cfg.movie_wifi = wf == 1 ? 48 : wf == 2 ? -1 : 64;
    config_save();
}

static void go(void)
{
    ptv_job j;
    memset(&j, 0, sizeof j);
    get_text(ID_SRC, j.src, sizeof j.src);
    // (a path pasted in quotes)
    char *s = j.src;
    while (*s == ' ' || *s == '"') s++;
    memmove(j.src, s, strlen(s) + 1);
    for (int l = (int)strlen(j.src); l && (j.src[l - 1] == ' ' || j.src[l - 1] == '"' || j.src[l - 1] == '\r' || j.src[l - 1] == '\n'); ) j.src[--l] = 0;
    if (!j.src[0]) { MessageBoxW(win, L"Choose a video file, or paste a link.", L"PicoTube movies", MB_OK | MB_ICONINFORMATION); return; }
    if (!ptvconv_is_link(j.src) && !sys_file_exists(j.src))
    { MessageBoxW(win, L"That file is not there.", L"PicoTube movies", MB_OK | MB_ICONWARNING); return; }
    save_settings();
    get_text(ID_DIR, j.out_dir, sizeof j.out_dir);
    u_copy(j.mode, sizeof j.mode, cfg.movie_mode);
    j.bright = cfg.movie_bright;
    j.fps = 25;
    j.kbps = cfg.movie_kbps;
    j.keep_mp3 = cfg.movie_mp3;
    j.keep_borders = cfg.movie_keep_borders;
    j.max_kbs = cfg.movie_wifi > 0 ? cfg.movie_wifi : 0;
    if (!ptvconv_start(&j)) return;
    last_phase = PTV_IDLE;
    set_text(ID_STATUS, "Starting ...");
}

// ---------------------------------------------------------------- the outbox
static ptv_out box[64];
static int n_box;

// The table under "Show:": the card's list (the outbox: what PicoTube's F fetches), a
// folder on this PC, or the PicoVerse's card itself (over the USB cable: PicoTube 1.9
// answers, vesp_card). Each movie with what its header says: the screen, the sound,
// the WiFi's limit, KB a second, and the link it was made from (YouTube ...)
typedef struct
{
    char name[260], path[1100];
    char kind;                      // 'u' up, 'v' a partition, 'd' a folder, 'f' a movie, 'i' a line of news
    uint64_t size;
    uint32_t ms;
    int64_t added;                  // when it came (this PC: Unix seconds; the card: YYYYMMDD)
    uint32_t day;                   // (that day, YYYYMMDD: shown)
    int scr, bw, bh;
    bool note, info;
    unsigned snd, lim, avg;
    char state[64], src[240];
} row_t;
static row_t *rows;
static int n_rows, cap_rows;
static int view;                    // 0 the card's list, 1 this PC, 2 the card (USB)
static char pc_dir[1100], card_path[220];
static volatile bool card_busy;
static char *card_text;             // (the worker's answer, for WM_CARD)
static char card_err[160];

static row_t *new_row(void)
{
    if (n_rows == cap_rows)
    {
        int c = cap_rows ? cap_rows * 2 : 64;
        row_t *n = realloc(rows, sizeof *rows * (size_t)c);
        if (!n) return NULL;
        rows = n;
        cap_rows = c;
    }
    row_t *w = &rows[n_rows++];
    memset(w, 0, sizeof *w);
    return w;
}

static void row_info(row_t *w)
{
    FILE *pf = sys_fopen(w->path, "rb");
    ptv_info in;
    if (pf && ptvw_info(pf, &in))
    {
        w->info = true;
        w->ms = in.ms;
        w->scr = in.screen; w->bw = in.bw; w->bh = in.bh;
        w->note = in.note;
        w->snd = in.snd_kbps; w->lim = in.limit_kbs; w->avg = in.avg_kbs;
        snprintf(w->src, sizeof w->src, "%s", in.src);
    }
    if (pf) fclose(pf);
}

// the order: a click on a column's heading (Name, Size, Length, Screen, Added) sorts by
// it, again the other way round; folders stay first, by name
static int sort_col, sort_dir = 1;  // (1 up, -1 down)
static int row_cmp(const void *a, const void *b)
{
    const row_t *x = a, *y = b;
    static const char order[] = "iuvdf";
    const char *px = strchr(order, x->kind), *py = strchr(order, y->kind);
    if (px != py) return (int)(px - py);
    if (x->kind == 'v') return strcmp(x->path, y->path);
    if (x->kind == 'f' && sort_col)
    {
        int64_t p = 0, q = 0;
        switch (sort_col)
        {
        case 1: p = (int64_t)x->size; q = (int64_t)y->size; break;
        case 2: p = x->ms; q = y->ms; break;
        case 3: p = (x->scr ? x->scr : 99) * 100000LL - x->bw * x->bh; q = (y->scr ? y->scr : 99) * 100000LL - y->bw * y->bh; break;
        case 4: p = x->added; q = y->added; break;
        }
        if (p != q) return (p < q ? -1 : 1) * sort_dir;
        return u_stricmp(x->name, y->name);
    }
    return u_stricmp(x->name, y->name) * (sort_col ? 1 : sort_dir);
}

static void lv_text(HWND lv, int row, int col, const char *t)
{
    wchar_t *w = W(t);
    LVITEMW it = { LVIF_TEXT, row, col };
    it.pszText = w;
    if (col == 0) SendMessageW(lv, LVM_INSERTITEMW, 0, (LPARAM)&it);
    else SendMessageW(lv, LVM_SETITEMTEXTW, (WPARAM)row, (LPARAM)&it);
    free(w);
}

static int box_sel(void)
{
    return (int)SendDlgItemMessageW(win, ID_BOX, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED);
}

static row_t *sel_row(void)
{
    int i = box_sel();
    return i >= 0 && i < n_rows ? &rows[i] : NULL;
}

// the rows into the table (the selection kept where it can be)
static void show_rows(bool keep)
{
    HWND lv = GetDlgItem(win, ID_BOX);
    int sel = keep ? box_sel() : 0;
    SendMessageW(lv, WM_SETREDRAW, FALSE, 0);
    SendMessageW(lv, LVM_DELETEALLITEMS, 0, 0);
    for (int i = 0; i < n_rows; i++)
    {
        row_t *w = &rows[i];
        char t[64];
        if (w->kind == 'u') { lv_text(lv, i, 0, ".. (up)"); continue; }
        if (w->kind == 'i') { lv_text(lv, i, 0, w->name); continue; }
        if (w->kind == 'v' || w->kind == 'd')
        {
            snprintf(t, sizeof t, "%s", w->kind == 'v' ? "[partition]" : "[folder]");
            char nm[300];
            snprintf(nm, sizeof nm, "%s %s", w->kind == 'v' ? "\xF0\x9F\x92\xBE" : "\xF0\x9F\x93\x81", w->name);
            lv_text(lv, i, 0, nm);
            lv_text(lv, i, 1, t);
            continue;
        }
        lv_text(lv, i, 0, w->name);
        snprintf(t, sizeof t, "%.1f MB", w->size / 1048576.0);
        lv_text(lv, i, 1, t);
        if (w->ms) { snprintf(t, sizeof t, "%u:%02u", (unsigned)(w->ms / 60000), (unsigned)(w->ms / 1000 % 60)); lv_text(lv, i, 2, t); }
        if (w->info && w->scr)
        {
            snprintf(t, sizeof t, "%d (%dx%d)", w->scr, w->bw, w->bh);
            lv_text(lv, i, 3, t);
        }
        if (w->day) { snprintf(t, sizeof t, "%04u-%02u-%02u", (unsigned)(w->day / 10000), (unsigned)(w->day / 100 % 100), (unsigned)(w->day % 100)); lv_text(lv, i, 4, t); }
        if (w->note)
        {
            snprintf(t, sizeof t, "%u kbit/s", w->snd);
            lv_text(lv, i, 5, w->snd ? t : "-");
            if (w->lim) snprintf(t, sizeof t, "WiFi %u KB/s", w->lim); else snprintf(t, sizeof t, "none (card, USB)");
            lv_text(lv, i, 6, t);
            snprintf(t, sizeof t, "%u", w->avg);
            lv_text(lv, i, 7, t);
        }
        else if (w->info) lv_text(lv, i, 7, "(no note)");
        lv_text(lv, i, 8, w->state);
        lv_text(lv, i, 9, w->src[0] ? w->src : view == 2 ? "" : "(a file)");
    }
    if (sel >= 0 && sel < n_rows)
    {
        LVITEMW it = { 0 };
        it.stateMask = it.state = LVIS_SELECTED | LVIS_FOCUSED;
        SendMessageW(lv, LVM_SETITEMSTATE, (WPARAM)sel, (LPARAM)&it);
        SendMessageW(lv, LVM_ENSUREVISIBLE, (WPARAM)sel, FALSE);
    }
    SendMessageW(lv, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(lv, NULL, TRUE);
}

// the heading's arrow on the sorted column
static void sort_arrow(void)
{
    HWND hd = (HWND)SendDlgItemMessageW(win, ID_BOX, LVM_GETHEADER, 0, 0);
    for (int c = 0; hd && c < 5; c++)
    {
        HDITEMW hi = { HDI_FORMAT };
        SendMessageW(hd, HDM_GETITEMW, (WPARAM)c, (LPARAM)&hi);
        hi.fmt &= ~(HDF_SORTUP | HDF_SORTDOWN);
        if (c == sort_col) hi.fmt |= sort_dir > 0 ? HDF_SORTUP : HDF_SORTDOWN;
        SendMessageW(hd, HDM_SETITEMW, (WPARAM)c, (LPARAM)&hi);
    }
}

static void sort_by(int col)
{
    if (col < 0 || col > 4) return;
    // (first: the name A-Z, the screen 5 then 8; the size, length, date: the biggest, newest first)
    if (col == sort_col) sort_dir = -sort_dir;
    else { sort_col = col; sort_dir = col == 0 || col == 3 ? 1 : -1; }
    sort_arrow();
    HWND lv = GetDlgItem(win, ID_BOX);
    row_t *w = sel_row();
    char keep[1100] = "";
    if (w) snprintf(keep, sizeof keep, "%s", w->path);
    if (rows && n_rows) qsort(rows, (size_t)n_rows, sizeof *rows, row_cmp);
    int at = 0;
    for (int i = 0; keep[0] && i < n_rows; i++) if (!strcmp(rows[i].path, keep)) { at = i; break; }
    LVITEMW it = { 0 };
    it.stateMask = it.state = LVIS_SELECTED | LVIS_FOCUSED;
    show_rows(false);
    SendMessageW(lv, LVM_SETITEMSTATE, (WPARAM)at, (LPARAM)&it);
    SendMessageW(lv, LVM_ENSUREVISIBLE, (WPARAM)at, FALSE);
}

// the right-hand buttons and the hint, as the view wants them
static void view_buttons(void)
{
    static const wchar_t *const add_t[] = { L"Add...", L"To the card", L"Refresh" };
    static const wchar_t *const del_t[] = { L"Remove", L"Delete", L"Delete" };
    SetDlgItemTextW(win, ID_BOX_ADD, add_t[view]);
    SetDlgItemTextW(win, ID_BOX_DEL, del_t[view]);
    static const char *const hint[] = {
        "(The MSX link, K, must be on. Each movie leaves the list once the card has it. Right click: its link.)",
        "(Double click a folder to open it. Delete: into the recycle bin. Right click: its link, the file.)",
        "(PicoTube 1.9 on the USB cable answers. Double click a folder or a partition. Delete: from the card.)" };
    set_text(ID_HINT, hint[view]);
}

// ---- the card's list (the outbox)
static void show_box(void)
{
    if (view != 0) return;
    ptv_out now[64];
    int n = ptvconv_outbox_list(now, 64);
    if (n == n_box && !memcmp(now, box, sizeof *box * (size_t)n)) return;
    memcpy(box, now, sizeof *box * (size_t)n);
    n_box = n;
    n_rows = 0;
    for (int i = 0; i < n; i++)
    {
        row_t *w = new_row();
        if (!w) break;
        w->kind = 'f';
        snprintf(w->name, sizeof w->name, "%s", box[i].name);
        snprintf(w->path, sizeof w->path, "%s", box[i].path);
        w->size = box[i].size;
        if (box[i].fetching) snprintf(w->state, sizeof w->state, "the MSX fetches it: %d%%", box[i].size ? (int)(box[i].sent * 100 / box[i].size) : 0);
        else if (box[i].sent) snprintf(w->state, sizeof w->state, "waiting (%d%% fetched)", box[i].size ? (int)(box[i].sent * 100 / box[i].size) : 0);
        else snprintf(w->state, sizeof w->state, "waiting for the MSX");
        row_info(w);
    }
    show_rows(true);
}

// ---- a folder on this PC
static bool in_box(const char *path)
{
    ptv_out o[64];
    int n = ptvconv_outbox_list(o, 64);
    for (int i = 0; i < n; i++) if (!strcmp(o[i].path, path)) return true;
    return false;
}

static void list_pc(void)
{
    n_rows = 0;
    if (!pc_dir[0])
    {
        get_text(ID_DIR, pc_dir, sizeof pc_dir);
        if (!pc_dir[0]) snprintf(pc_dir, sizeof pc_dir, "%s", ptvconv_default_dir());
    }
    // (up, unless at a drive's top)
    size_t l = strlen(pc_dir);
    while (l > 3 && (pc_dir[l - 1] == '\\' || pc_dir[l - 1] == '/')) pc_dir[--l] = 0;
    const char *sl = strrchr(pc_dir, '\\'), *s2 = strrchr(pc_dir, '/');
    if (s2 > sl) sl = s2;
    if (sl && sl[1]) { row_t *w = new_row(); if (w) w->kind = 'u'; }
    sys_dirent *d = NULL;
    int n = 0;
    if (!sys_list_dir(pc_dir, &d, &n))
    {
        row_t *w = new_row();
        if (w) { w->kind = 'i'; snprintf(w->name, sizeof w->name, "(cannot read %s)", pc_dir); }
    }
    for (int i = 0; i < n; i++)
    {
        const char *nm = d[i].name;
        size_t k = strlen(nm);
        if (nm[0] == '.' || nm[0] == '$') continue;
        if (!d[i].is_dir && (k < 5 || u_stricmp(nm + k - 4, ".ptv"))) continue;
        row_t *w = new_row();
        if (!w) break;
        w->kind = d[i].is_dir ? 'd' : 'f';
        snprintf(w->path, sizeof w->path, "%s\\%s", pc_dir, nm);
        if (d[i].is_dir) { snprintf(w->name, sizeof w->name, "%s", nm); continue; }
        snprintf(w->name, sizeof w->name, "%.*s", (int)(k - 4), nm);
        w->size = d[i].size;
        w->added = d[i].added;
        if (d[i].added > 0)
        {
            time_t t = (time_t)d[i].added;
            struct tm tm;
            localtime_s(&tm, &t);
            w->day = (uint32_t)((tm.tm_year + 1900) * 10000 + (tm.tm_mon + 1) * 100 + tm.tm_mday);
        }
        row_info(w);
        if (in_box(w->path)) snprintf(w->state, sizeof w->state, "in the card's list");
    }
    sys_free_dir(d, n);
    qsort(rows, (size_t)n_rows, sizeof *rows, row_cmp);
    show_rows(false);
    char t[1200];
    snprintf(t, sizeof t, "This PC: %s", pc_dir);
    wchar_t *w = W(t);
    SendDlgItemMessageW(win, ID_VIEW, CB_DELETESTRING, 1, 0);
    SendDlgItemMessageW(win, ID_VIEW, CB_INSERTSTRING, 1, (LPARAM)w);
    SendDlgItemMessageW(win, ID_VIEW, CB_SETCURSEL, 1, 0);
    free(w);
}

// ---- the PicoVerse's card, over the cable (a worker asks; WM_CARD shows it)
typedef struct { char q[400]; } card_job;
static int card_main(void *arg)
{
    card_job *j = arg;
    size_t cap = 1 << 18, n = 0;
    char *all = malloc(cap), *one = malloc(4096);
    char err[160] = "";
    if (all && one)
    {
        all[0] = 0;
        if (!vesp_connected()) snprintf(err, sizeof err, "No PicoVerse on the USB cable (PicoTube 1.9 or later, PicoAmp's cable on).");
        else if (j->q[0] != 'L') { if (vesp_card(j->q, one, 4096, 8000)) snprintf(all, cap, "%s", one); else snprintf(err, sizeof err, "The cartridge does not answer (PicoTube 1.9 or later?)."); }
        else
        {
            // a folder: its parts, until "."
            long from = 0;
            for (int guard = 0; guard < 400; guard++)
            {
                char q[440];
                snprintf(q, sizeof q, "%s\t%ld", j->q, from);
                if (!vesp_card(q, one, 4096, 8000)) { snprintf(err, sizeof err, "The cartridge does not answer (PicoTube 1.9 or later?)."); break; }
                char *more = NULL;
                for (char *line = one; line && *line;)
                {
                    char *nl = strchr(line, '\n');
                    if (nl) *nl = 0;
                    if (line[0] == '+') more = line;
                    else if (strcmp(line, ".") && n + strlen(line) + 2 < cap) { n += (size_t)snprintf(all + n, cap - n, "%s\n", line); }
                    line = nl ? nl + 1 : NULL;
                }
                if (!more) break;
                from = atol(more + 2);
            }
        }
    }
    free(card_text);
    card_text = all;
    snprintf(card_err, sizeof card_err, "%s", err);
    free(one);
    free(j);
    card_busy = false;
    if (win) PostMessageW(win, WM_CARD, 0, 0);
    return 0;
}

static void card_ask(const char *q)
{
    if (card_busy) return;
    card_job *j = calloc(1, sizeof *j);
    if (!j) return;
    snprintf(j->q, sizeof j->q, "%s", q);
    card_busy = true;
    sys_thread *t = sys_thread_start(card_main, j);
    if (!t) { card_busy = false; free(j); return; }
    sys_thread_detach(t);
    n_rows = 0;
    row_t *w = new_row();
    if (w) { w->kind = 'i'; snprintf(w->name, sizeof w->name, "(asking the PicoVerse ...)"); }
    show_rows(false);
}

static void list_card(void)
{
    if (!card_path[0]) card_ask("V");
    else { char q[260]; snprintf(q, sizeof q, "L %s", card_path); card_ask(q); }
}

// the worker's answer: partitions ("v 0: LABEL"), a folder ("d NAME", "f ..."), "ok", "e WHY"
static void card_answered(void)
{
    if (card_text && !strncmp(card_text, "e NO SUCH FOLDER", 16) && !strcmp(card_path, "0:/MOVIES")) { card_path[2] = 0; list_card(); return; }
    n_rows = 0;
    if (card_path[0]) { row_t *w = new_row(); if (w) w->kind = 'u'; }
    if (card_err[0]) { row_t *w = new_row(); if (w) { w->kind = 'i'; snprintf(w->name, sizeof w->name, "%s", card_err); } }
    for (char *line = card_text; line && *line;)
    {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        row_t *w = NULL;
        if (line[0] == 'v' && line[1] == ' ' && (w = new_row()))
        {
            w->kind = 'v';
            snprintf(w->path, sizeof w->path, "%.2s", line + 2);
            const char *lb = line + 5;
            snprintf(w->name, sizeof w->name, "Partition %c%s%s", line[2] + 1, *lb ? ": " : "", lb);
        }
        else if (line[0] == 'd' && line[1] == ' ' && (w = new_row()))
        {
            w->kind = 'd';
            snprintf(w->name, sizeof w->name, "%s", line + 2);
            snprintf(w->path, sizeof w->path, "%s%s%s", card_path, card_path[2] ? "/" : "/", line + 2);
        }
        else if (line[0] == 'f' && line[1] == ' ' && (w = new_row()))
        {
            // f SIZE MS SCREEN BW BH SOUND LIMIT AVG [DATE] \t LINK \t NAME (DATE YYYYMMDD: PicoTube 1.14)
            w->kind = 'f';
            unsigned long long sz = 0;
            unsigned long ms = 0, day = 0;
            sscanf(line + 2, "%llu %lu %d %d %d %u %u %u %lu", &sz, &ms, &w->scr, &w->bw, &w->bh, &w->snd, &w->lim, &w->avg, &day);
            w->day = (uint32_t)day;
            w->added = (int64_t)day;
            w->size = sz;
            w->ms = (uint32_t)ms;
            w->info = w->scr != 0;
            w->note = w->snd || w->lim || w->avg;
            char *t1 = strchr(line, '\t'), *t2 = t1 ? strchr(t1 + 1, '\t') : NULL;
            if (t1 && t2)
            {
                snprintf(w->src, sizeof w->src, "%.*s", (int)(t2 - t1 - 1), t1 + 1);
                const char *nm = t2 + 1;
                size_t k = strlen(nm);
                snprintf(w->name, sizeof w->name, "%.*s", (int)(k > 4 ? k - 4 : k), nm);
                snprintf(w->path, sizeof w->path, "%s/%s", card_path, nm);
            }
            snprintf(w->state, sizeof w->state, "on the card");
        }
        else if (line[0] == 'e' && line[1] == ' ' && (w = new_row()))
        {
            w->kind = 'i';
            snprintf(w->name, sizeof w->name, "(the cartridge: %s)", line + 2);
        }
        line = nl ? nl + 1 : NULL;
    }
    qsort(rows, (size_t)n_rows, sizeof *rows, row_cmp);
    show_rows(false);
}

static void show_view(void)
{
    view_buttons();
    n_box = -1;
    if (view == 0) show_box();
    else if (view == 1) list_pc();
    else list_card();
}

// a double click (or Enter): into a folder or partition, up; a movie: its original
static void row_open(void)
{
    row_t *w = sel_row();
    if (!w) return;
    if (w->kind == 'u')
    {
        if (view == 1)
        {
            char *a = strrchr(pc_dir, '\\'), *b = strrchr(pc_dir, '/');
            if (b > a) a = b;
            if (a) { if (a - pc_dir <= 2) a[1] = 0; else *a = 0; }
            list_pc();
        }
        else if (view == 2)
        {
            char *a = strrchr(card_path, '/');
            if (a && a > card_path + 2) *a = 0;
            else if (a) card_path[2] = 0;
            else card_path[0] = 0;
            list_card();
        }
        return;
    }
    if (w->kind == 'd' || w->kind == 'v')
    {
        if (view == 1) { snprintf(pc_dir, sizeof pc_dir, "%s", w->path); list_pc(); }
        else if (view == 2) { snprintf(card_path, sizeof card_path, "%s", w->path); list_card(); }
        return;
    }
    if (w->kind == 'f' && w->src[0]) plat_open_url(w->src);
}

static void row_delete(void)
{
    row_t *w = sel_row();
    if (!w) return;
    if (view == 0) { ptvconv_outbox_remove(box_sel()); show_box(); return; }
    if (w->kind != 'f') return;
    wchar_t m[600], *nm = W(w->name);
    swprintf(m, 600, view == 1 ? L"\"%ls\" into the recycle bin?" : L"Delete \"%ls\" from the PicoVerse's card?", nm);
    free(nm);
    if (MessageBoxW(win, m, L"PicoTube movies", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    if (view == 1) { sys_trash_file(w->path); list_pc(); return; }
    char q[1200];
    snprintf(q, sizeof q, "D %s", w->path);
    card_ask(q);                    // (its answer: then the folder again)
}

static void copy_text(const char *t)
{
    wchar_t *w = W(t);
    size_t n = (wcslen(w) + 1) * sizeof(wchar_t);
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, n);
    if (g && OpenClipboard(win))
    {
        memcpy(GlobalLock(g), w, n);
        GlobalUnlock(g);
        EmptyClipboard();
        if (!SetClipboardData(CF_UNICODETEXT, g)) GlobalFree(g);
        CloseClipboard();
    }
    else if (g) GlobalFree(g);
    free(w);
}

static void box_menu(int x, int y)
{
    row_t *w = sel_row();
    if (!w || w->kind != 'f') return;
    HMENU m = CreatePopupMenu();
    UINT on = w->src[0] ? MF_STRING : MF_STRING | MF_GRAYED;
    AppendMenuW(m, on, ID_OPEN_LINK, L"Open the original (YouTube ...)");
    AppendMenuW(m, on, ID_COPY_LINK, L"Copy its link");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    if (view != 2) AppendMenuW(m, MF_STRING, ID_SHOW_FILE, L"Show the file");
    if (view == 1) AppendMenuW(m, MF_STRING, ID_TO_CARD, L"Into the card's list (F on the MSX fetches it)");
    AppendMenuW(m, MF_STRING, ID_BOX_DEL, view == 0 ? L"Remove from the list" : view == 1 ? L"Delete (recycle bin)" : L"Delete from the card");
    TrackPopupMenu(m, TPM_RIGHTBUTTON, x, y, 0, win, NULL);
    DestroyMenu(m);
}

static void ask_send(const ptv_state *s)
{
    char m[1600];
    snprintf(m, sizeof m, "\"%s\" is saved in\n%s\n\nSend it to the PicoVerse's card (/MOVIES)?\n\n"
                          "On the MSX: PicoTube, F. The cartridge fetches it from this PC (over the WiFi) before it shows the movies.",
             s->name, s->ptv);
    // (the tick upfront: no question)
    if (IsDlgButtonChecked(win, ID_AUTOSEND) != BST_CHECKED)
    {
        wchar_t *w = W(m);
        int r = MessageBoxW(win, w, L"PicoTube movies", MB_YESNO | MB_ICONQUESTION);
        free(w);
        if (r != IDYES) return;
    }
    if (s->mp3[0]) ptvconv_outbox_add(s->mp3);
    ptvconv_outbox_add(s->ptv);
    show_box();
    if (!msxlink_on() && MessageBoxW(win, L"The MSX link (K) is off: the cartridge cannot reach this PC. Switch it on?",
                                     L"PicoTube movies", MB_YESNO | MB_ICONQUESTION) == IDYES)
        ui_msx_link(true);
}

static void tick(void)
{
    ptv_state s;
    ptvconv_state(&s);
    bool busy = ptvconv_busy();
    EnableWindow(GetDlgItem(win, ID_GO), !busy);
    EnableWindow(GetDlgItem(win, ID_STOP), busy);
    if (s.phase != PTV_IDLE)
    {
        static const char *ph[] = { "", "fetching", "sound", "pictures", "", "", "" };
        char l[400];
        if (busy) snprintf(l, sizeof l, "%s:  %s", ph[s.phase], s.msg);
        else snprintf(l, sizeof l, "%s", s.msg);
        char cur[400];
        get_text(ID_STATUS, cur, sizeof cur);
        if (strcmp(cur, l)) set_text(ID_STATUS, l);
        // the whole bar: fetching 0-30 % (links), the sound 10 %, the pictures the rest
        int f0 = s.link ? 30 : 0, s1 = f0 + 10;
        int total = s.phase == PTV_DONE ? 100 : s.phase == PTV_DOWNLOAD ? s.pct * 30 / 100 : s.phase == PTV_SOUND ? f0 + s.pct / 10
                  : s.phase == PTV_PICTURES ? s1 + s.pct * (100 - s1) / 100 : 0;
        SendDlgItemMessageW(win, ID_PROG, PBM_SETPOS, (WPARAM)total, 0);
    }
    if (s.phase != last_phase && last_phase >= 0 && s.phase == PTV_DONE) { last_phase = s.phase; if (!s.preview) ask_send(&s); }
    else if (s.phase == PTV_FAILED && last_phase != PTV_FAILED && last_phase >= 0)
    {
        last_phase = s.phase;
        wchar_t *w = W(s.msg);
        MessageBoxW(win, w, L"PicoTube movies: it did not work", MB_OK | MB_ICONWARNING);
        free(w);
    }
    last_phase = s.phase;
    show_box();
}

// ---------------------------------------------------------------- the window
static void build(void)
{
    NONCLIENTMETRICSW nm = { sizeof nm };
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof nm, &nm, 0, (UINT)dpi);
    font = CreateFontIndirectW(&nm.lfMessageFont);
    HFONT mono = CreateFontW(-S(12), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, FIXED_PITCH, L"Consolas");

    add(L"BUTTON", L"The programs it uses", BS_GROUPBOX, 10, 6, 600, 112, 0);
    HWND t = add(L"STATIC", L"", SS_LEFT | SS_NOPREFIX, 22, 26, 470, 62, ID_TOOLS);
    SendMessageW(t, WM_SETFONT, (WPARAM)mono, TRUE);
    // YouTube's "not a bot" check: yt-dlp signs in with a browser's cookies (Firefox: Chrome
    // and Edge lock theirs since 2024), or a cookies.txt
    add(L"STATIC", L"YouTube sign-in:", SS_LEFT, 22, 93, 100, 18, 0);
    HWND ck = add(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 124, 89, 368, 200, ID_COOKIES);
    cookies_fill(ck);
    add(L"BUTTON", L"Check again", BS_PUSHBUTTON, 500, 24, 100, 26, ID_RECHECK);
    add(L"BUTTON", L"Get ffmpeg", BS_PUSHBUTTON, 500, 54, 100, 26, ID_GET_FF);
    add(L"BUTTON", L"Get yt-dlp", BS_PUSHBUTTON, 500, 84, 100, 26, ID_GET_YT);

    add(L"STATIC", L"A video file, or a link (YouTube ...):", SS_LEFT, 12, 130, 400, 18, 0);
    add(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, 12, 150, 420, 24, ID_SRC);
    add(L"BUTTON", L"File ...", BS_PUSHBUTTON | WS_TABSTOP, 440, 149, 80, 26, ID_BROWSE);
    add(L"BUTTON", L"Paste link", BS_PUSHBUTTON | WS_TABSTOP, 526, 149, 84, 26, ID_PASTE);

    add(L"STATIC", L"Mode:", SS_LEFT, 12, 188, 50, 18, 0);
    HWND m = add(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 64, 184, 210, 200, ID_MODE);
    for (int i = 0; i < N_MODES; i++) SendMessageW(m, CB_ADDSTRING, 0, (LPARAM)mode_names[i]);
    SendMessageW(m, CB_SETDROPPEDWIDTH, 320, 0);      // (the sizes' longer names)
    int cur = 0;
    for (int i = 0; i < N_MODES; i++) if (!strcmp(cfg.movie_mode, modes[i])) cur = i;
    SendMessageW(m, CB_SETCURSEL, cur, 0);
    add(L"STATIC", L"Light:", SS_LEFT, 292, 188, 50, 18, 0);
    HWND b = add(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 342, 184, 90, 200, ID_BRIGHT);
    const wchar_t *br[] = { L"-2 darker", L"-1", L"0", L"+1", L"+2", L"+3 lighter" };
    for (int i = 0; i < 6; i++) SendMessageW(b, CB_ADDSTRING, 0, (LPARAM)br[i]);
    SendMessageW(b, CB_SETCURSEL, (WPARAM)(cfg.movie_bright + 2), 0);

    add(L"STATIC", L"Sound:", SS_LEFT, 446, 188, 46, 18, 0);
    HWND k = add(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 494, 184, 116, 200, ID_KBPS);
    SendMessageW(k, CB_ADDSTRING, 0, (LPARAM)L"96 kbit/s");
    SendMessageW(k, CB_ADDSTRING, 0, (LPARAM)L"128 kbit/s");
    SendMessageW(k, CB_ADDSTRING, 0, (LPARAM)L"64 kbit/s");
    SendMessageW(k, CB_ADDSTRING, 0, (LPARAM)L"AAC (the video's own; PicoTube 1.14)");
    SendMessageW(k, CB_SETDROPPEDWIDTH, 260, 0);
    SendMessageW(k, CB_SETCURSEL, cfg.movie_kbps == 128 ? 1 : cfg.movie_kbps == 64 ? 2 : cfg.movie_kbps == 0 ? 3 : 0, 0);
    add(L"BUTTON", L"Also an MP3 (the sound)", BS_AUTOCHECKBOX | WS_TABSTOP, 12, 216, 150, 20, ID_MP3);
    add(L"BUTTON", L"Cut black borders", BS_AUTOCHECKBOX | WS_TABSTOP, 164, 216, 124, 20, ID_BORDERS);
    CheckDlgButton(win, ID_BORDERS, cfg.movie_keep_borders ? BST_UNCHECKED : BST_CHECKED);
    add(L"STATIC", L"For:", SS_LEFT, 292, 218, 40, 18, 0);
    HWND wl = add(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 342, 214, 268, 200, ID_WIFI);
    SendMessageW(wl, CB_ADDSTRING, 0, (LPARAM)L"the WiFi too: at most 64 KB/s");
    SendMessageW(wl, CB_ADDSTRING, 0, (LPARAM)L"a weak WiFi: at most 48 KB/s");
    SendMessageW(wl, CB_ADDSTRING, 0, (LPARAM)L"the card only: no limit (sharpest)");
    SendMessageW(wl, CB_SETCURSEL, cfg.movie_wifi == 48 ? 1 : cfg.movie_wifi == -1 ? 2 : 0, 0);
    CheckDlgButton(win, ID_MP3, cfg.movie_mp3 ? BST_CHECKED : BST_UNCHECKED);
    add(L"STATIC", L"Save in:", SS_LEFT, 12, 252, 60, 18, 0);
    add(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, 74, 248, 358, 24, ID_DIR);
    set_text(ID_DIR, cfg.movie_dir[0] ? cfg.movie_dir : ptvconv_default_dir());
    add(L"BUTTON", L"Folder ...", BS_PUSHBUTTON | WS_TABSTOP, 440, 247, 80, 26, ID_DIR_PICK);
    add(L"BUTTON", L"Open", BS_PUSHBUTTON | WS_TABSTOP, 526, 247, 84, 26, ID_DIR_OPEN);

    add(L"BUTTON", L"Convert", BS_DEFPUSHBUTTON | WS_TABSTOP, 12, 286, 110, 30, ID_GO);
    add(L"BUTTON", L"Stop", BS_PUSHBUTTON | WS_TABSTOP, 130, 286, 80, 30, ID_STOP);
    HWND p = add(PROGRESS_CLASSW, L"", 0, 220, 291, 390, 20, ID_PROG);
    SendMessageW(p, PBM_SETRANGE32, 0, 100);
    add(L"STATIC", L"Video files: anything ffmpeg reads. Links: what yt-dlp fetches (only videos you may download).",
        SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, 12, 324, 598, 18, ID_STATUS);

    add(L"BUTTON", L"Each new movie into the card's list without asking (PicoTube's F fetches it to /MOVIES)",
        BS_AUTOCHECKBOX | WS_TABSTOP, 12, 348, 598, 20, ID_AUTOSEND);
    add(L"STATIC", L"Show:", SS_LEFT, 12, 378, 44, 18, 0);
    HWND vw = add(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 58, 374, 464, 200, ID_VIEW);
    SendMessageW(vw, CB_ADDSTRING, 0, (LPARAM)L"The card's list: for the PicoVerse's card, fetched on F");
    SendMessageW(vw, CB_ADDSTRING, 0, (LPARAM)L"This PC: the movie folder");
    SendMessageW(vw, CB_ADDSTRING, 0, (LPARAM)L"The PicoVerse's card, over the USB cable");
    SendMessageW(vw, CB_SETCURSEL, 0, 0);
    CheckDlgButton(win, ID_AUTOSEND, cfg.movie_send ? BST_CHECKED : BST_UNCHECKED);
    HWND lv = add(WC_LISTVIEWW, L"", LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_TABSTOP, 12, 402, 510, 100, ID_BOX);
    SendMessageW(lv, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_DOUBLEBUFFER | LVS_EX_INFOTIP);
    static const wchar_t *const cols[] = { L"Name", L"Size", L"Length", L"Screen", L"Added", L"Sound", L"Limit", L"KB/s", L"State", L"Original" };
    static const int cw[] = { 200, 70, 52, 90, 76, 70, 110, 66, 140, 260 };
    for (int c = 0; c < 10; c++)
    {
        LVCOLUMNW co = { LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM | LVCF_FMT };
        co.fmt = c == 1 || c == 2 || c == 7 ? LVCFMT_RIGHT : LVCFMT_LEFT;
        co.cx = S(cw[c]);
        co.pszText = (wchar_t *)cols[c];
        co.iSubItem = c;
        SendMessageW(lv, LVM_INSERTCOLUMNW, (WPARAM)c, (LPARAM)&co);
    }
    sort_arrow();
    add(L"BUTTON", L"Add...", BS_PUSHBUTTON | WS_TABSTOP, 530, 402, 80, 26, ID_BOX_ADD);
    add(L"BUTTON", L"Remove", BS_PUSHBUTTON | WS_TABSTOP, 530, 434, 80, 26, ID_BOX_DEL);
    add(L"STATIC", L"", SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS, 12, 508, 598, 18, ID_HINT);
    view_buttons();
}

// a bigger window: the list grows (to the right and down), its buttons and the hint follow
static void layout(void)
{
    RECT rc;
    GetClientRect(win, &rc);
    int w = rc.right, h = rc.bottom;
    int lw = w - S(12) - S(100), lh = h - S(402) - S(34);
    if (lw < S(300)) lw = S(300);
    if (lh < S(60)) lh = S(60);
    HDWP d = BeginDeferWindowPos(5);
    d = DeferWindowPos(d, GetDlgItem(win, ID_VIEW), NULL, 0, 0, lw - S(46), S(200), SWP_NOZORDER | SWP_NOMOVE);
    d = DeferWindowPos(d, GetDlgItem(win, ID_BOX), NULL, S(12), S(402), lw, lh, SWP_NOZORDER);
    d = DeferWindowPos(d, GetDlgItem(win, ID_BOX_ADD), NULL, S(12) + lw + S(8), S(402), 0, 0, SWP_NOZORDER | SWP_NOSIZE);
    d = DeferWindowPos(d, GetDlgItem(win, ID_BOX_DEL), NULL, S(12) + lw + S(8), S(434), 0, 0, SWP_NOZORDER | SWP_NOSIZE);
    d = DeferWindowPos(d, GetDlgItem(win, ID_HINT), NULL, S(12), S(402) + lh + S(8), w - S(24), S(18), SWP_NOZORDER);
    EndDeferWindowPos(d);
}

static LRESULT CALLBACK win_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m)
    {
    case WM_COMMAND:
        switch (LOWORD(wp))
        {
        case ID_RECHECK: recheck(); return 0;
        case ID_GET_FF: if (tools.ffmpeg.ok && !tools.deno.ok && !tools.node.ok) get_deno(); else get_ffmpeg(); return 0;
        case ID_GET_YT: get_ytdlp(); return 0;
        case ID_BROWSE: browse(); return 0;
        case ID_PASTE: paste(); return 0;
        case ID_DIR_PICK: pick_dir(); return 0;
        case ID_DIR_OPEN:
        {
            char d[1024];
            get_text(ID_DIR, d, sizeof d);
            sys_mkdir(d);
            plat_open_folder(d);
            return 0;
        }
        case IDOK: if (GetFocus() == GetDlgItem(h, ID_BOX)) { row_open(); return 0; } go(); return 0;     // (Enter in the table: open)
        case ID_GO: go(); return 0;
        case ID_STOP: ptvconv_cancel(); return 0;
        case ID_BOX_ADD:
            if (view == 0) add_files();
            else if (view == 1) SendMessageW(h, WM_COMMAND, ID_TO_CARD, 0);
            else list_card();
            return 0;
        case ID_BOX_DEL: row_delete(); return 0;
        case ID_COOKIES:
            if (HIWORD(wp) == CBN_SELCHANGE) cookies_pick((HWND)lp);
            return 0;
        case ID_VIEW:
            if (HIWORD(wp) == CBN_SELCHANGE)
            {
                view = (int)SendDlgItemMessageW(h, ID_VIEW, CB_GETCURSEL, 0, 0);
                if (view == 1) pc_dir[0] = 0;               // (the movie folder first)
                if (view == 2) snprintf(card_path, sizeof card_path, "0:/MOVIES");     // (else the card's top)
                show_view();
            }
            return 0;
        case ID_TO_CARD:
        {
            row_t *w = sel_row();
            if (w && w->kind == 'f' && view == 1) { ptvconv_outbox_add(w->path); list_pc(); }
            return 0;
        }
        case ID_OPEN_LINK: { row_t *w = sel_row(); if (w && w->src[0]) plat_open_url(w->src); return 0; }
        case ID_COPY_LINK: { row_t *w = sel_row(); if (w && w->src[0]) copy_text(w->src); return 0; }
        case ID_SHOW_FILE:
        {
            row_t *w = sel_row();
            if (w && w->kind == 'f' && view != 2)
            {
                char a[1200];
                snprintf(a, sizeof a, "/select,\"%s\"", w->path);
                wchar_t *w = W(a);
                ShellExecuteW(win, L"open", L"explorer.exe", w, NULL, SW_SHOWNORMAL);
                free(w);
            }
            return 0;
        }
        case IDCANCEL: SendMessageW(h, WM_CLOSE, 0, 0); return 0;
        }
        break;
    case WM_DROPFILES:
    {
        wchar_t f[2048];
        if (DragQueryFileW((HDROP)wp, 0, f, 2048)) SetDlgItemTextW(h, ID_SRC, f);
        DragFinish((HDROP)wp);
        return 0;
    }
    case WM_NOTIFY:
    {
        NMHDR *nh = (NMHDR *)lp;
        if (nh->idFrom != ID_BOX) break;
        if (nh->code == NM_RCLICK)
        {
            POINT pt;
            GetCursorPos(&pt);
            box_menu(pt.x, pt.y);
            return 0;
        }
        if (nh->code == NM_DBLCLK || nh->code == NM_RETURN) { row_open(); return 0; }
        if (nh->code == LVN_COLUMNCLICK) { sort_by(((NMLISTVIEW *)lp)->iSubItem); return 0; }
        if (nh->code == LVN_KEYDOWN && ((NMLVKEYDOWN *)lp)->wVKey == VK_BACK && view) { int i; for (i = 0; i < n_rows && rows[i].kind != 'u'; i++) { } if (i < n_rows) { LVITEMW it = { 0 }; it.stateMask = it.state = LVIS_SELECTED | LVIS_FOCUSED; SendMessageW(nh->hwndFrom, LVM_SETITEMSTATE, (WPARAM)i, (LPARAM)&it); row_open(); } return 0; }
        if (nh->code == LVN_KEYDOWN && ((NMLVKEYDOWN *)lp)->wVKey == VK_F5) { show_view(); return 0; }
        if (nh->code == LVN_KEYDOWN && ((NMLVKEYDOWN *)lp)->wVKey == VK_DELETE) { SendMessageW(h, WM_COMMAND, ID_BOX_DEL, 0); return 0; }
        if (nh->code == LVN_KEYDOWN && ((NMLVKEYDOWN *)lp)->wVKey == 'C' && GetKeyState(VK_CONTROL) < 0) { SendMessageW(h, WM_COMMAND, ID_COPY_LINK, 0); return 0; }
        if (nh->code == LVN_KEYDOWN && ((NMLVKEYDOWN *)lp)->wVKey == VK_APPS) { RECT r; GetWindowRect(nh->hwndFrom, &r); box_menu(r.left + S(20), r.top + S(20)); return 0; }
        break;
    }
    case WM_SIZE: if (GetDlgItem(h, ID_BOX)) layout(); return 0;
    case WM_CARD:
    {
        // a deletion's answer: the folder again; else what it lists
        bool del = card_text && (!strncmp(card_text, "ok", 2)) && !card_err[0];
        if (del) { list_card(); return 0; }
        if (view == 2) card_answered();
        return 0;
    }
    case WM_GETMINMAXINFO:
    {
        RECT r = { 0, 0, S(622), S(536) };
        AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW, FALSE, WS_EX_ACCEPTFILES, (UINT)dpi);
        ((MINMAXINFO *)lp)->ptMinTrackSize.x = r.right - r.left;
        ((MINMAXINFO *)lp)->ptMinTrackSize.y = r.bottom - r.top;
        return 0;
    }
    case WM_TOOLS: show_tools(); return 0;
    case WM_TIMER: tick(); return 0;
    case WM_CTLCOLORSTATIC:
        SetBkMode((HDC)wp, TRANSPARENT);
        return (LRESULT)GetSysColorBrush(COLOR_BTNFACE);
    case WM_CLOSE:
        if (ptvconv_busy() && MessageBoxW(h, L"A movie is being made. Stop it?", L"PicoTube movies", MB_YESNO | MB_ICONQUESTION) != IDYES) return 0;
        ptvconv_cancel();
        save_settings();
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        KillTimer(h, TIMER);
        win = NULL;
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

// the window is a dialog in all but name: Tab, Enter and Esc as in one
bool moviewin_message(MSG *msg)
{
    return win && IsDialogMessageW(win, msg);
}

void plat_movie_window(void)
{
    if (win) { ShowWindow(win, SW_RESTORE); SetForegroundWindow(win); return; }
    static bool reg;
    if (!reg)
    {
        INITCOMMONCONTROLSEX ic = { sizeof ic, ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES };
        InitCommonControlsEx(&ic);
        WNDCLASSEXW wc = { sizeof wc };
        wc.lpfnWndProc = win_proc;
        wc.hInstance = GetModuleHandleW(NULL);
        wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(1));
        wc.lpszClassName = L"PicoAmpMovies";
        RegisterClassExW(&wc);
        reg = true;
    }
    extern HWND plat_main_window(void);
    owner = plat_main_window();
    dpi = owner ? (int)GetDpiForWindow(owner) : 96;
    RECT r = { 0, 0, S(622), S(536) };
    DWORD st = WS_OVERLAPPEDWINDOW;                                 // (resizable: the list grows)
    AdjustWindowRectExForDpi(&r, st, FALSE, WS_EX_ACCEPTFILES, (UINT)dpi);
    win = CreateWindowExW(WS_EX_ACCEPTFILES, L"PicoAmpMovies", L"PicoAmp - movies for PicoTube (MSX)", st,
                          CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, NULL, NULL, GetModuleHandleW(NULL), NULL);
    if (!win) return;
    build();
    layout();
    n_box = -1;
    show_box();
    last_phase = ptvconv_busy() ? 0 : -1;
    SetTimer(win, TIMER, 250, NULL);
    ShowWindow(win, SW_SHOWNORMAL);
    recheck();
}
