// ptvconv.c - see ptvconv.h
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "ptvconv.h"
#include "ptvwrite.h"
#include "proc.h"
#include "sys.h"
#include "util.h"
#include "config.h"
#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
#endif

#define SLASH "/"

static sys_mutex *lock;
static void init_lock(void) { if (!lock) lock = sys_mutex_new(); }

// ------------------------------------------------------------------ the programs
static void ask(ptv_tool *t, const char *a1)
{
    const char *argv[] = { t->path, a1, NULL };
    char first[256];
    int code = proc_run(argv, first, sizeof first);
    t->ok = code == 0;
    // "ffmpeg version 7.1-full_build-www.gyan.dev Copyright ...": up to the copyright
    char *c = strstr(first, " Copyright");
    if (c) *c = 0;
    snprintf(t->version, sizeof t->version, "%.90s", t->ok ? first : "does not run");
}

void ptvconv_check(ptv_tools *t)
{
    memset(t, 0, sizeof *t);
    if (proc_which("ffmpeg", t->ffmpeg.path, sizeof t->ffmpeg.path)) ask(&t->ffmpeg, "-version");
    if (proc_which("ffprobe", t->ffprobe.path, sizeof t->ffprobe.path)) ask(&t->ffprobe, "-version");
    const char *pys[] = { "python", "python3", "py" };
    for (int i = 0; i < 3 && !t->python.ok; i++)
        if (proc_which(pys[i], t->python.path, sizeof t->python.path)) ask(&t->python, "--version");
    if (!t->python.ok) t->python.path[0] = 0;
    if (proc_which("yt-dlp", t->ytdlp.path, sizeof t->ytdlp.path)) ask(&t->ytdlp, "--version");
    if (!t->ytdlp.ok && t->python.ok)
    {
        const char *argv[] = { t->python.path, "-m", "yt_dlp", "--version", NULL };
        char first[96];
        if (proc_run(argv, first, sizeof first) == 0)
        {
            snprintf(t->ytdlp.path, sizeof t->ytdlp.path, "%s", t->python.path);
            snprintf(t->ytdlp.version, sizeof t->ytdlp.version, "%s (Python module)", first);
            t->ytdlp.ok = t->ytdlp_module = true;
        }
    }
    if (!t->ytdlp.ok) t->ytdlp.path[0] = 0;
    // a JavaScript program for YouTube's challenge: Deno (yt-dlp's first choice), else Node 20+
    if (proc_which("deno", t->deno.path, sizeof t->deno.path)) ask(&t->deno, "--version");
    if (!t->deno.ok) t->deno.path[0] = 0;
    if (proc_which("node", t->node.path, sizeof t->node.path)) ask(&t->node, "--version");
    if (t->node.ok && atoi(t->node.version + (t->node.version[0] == 'v')) < 20) { t->node.ok = false; snprintf(t->node.version, sizeof t->node.version, "too old (20 or newer)"); }
    if (!t->node.ok) t->node.path[0] = 0;
}

// yt-dlp's JavaScript program for YouTube (the one found: named, so it is used)
static int js_args(const ptv_tools *t, const char **argv, int a, char *buf, size_t n)
{
    if (t->deno.ok) snprintf(buf, n, "deno:%s", t->deno.path);
    else if (t->node.ok) snprintf(buf, n, "node:%s", t->node.path);
    else return a;
    argv[a++] = "--js-runtimes";
    argv[a++] = buf;
    return a;
}

void ptvconv_pip_cmd(const ptv_tools *t, char *out, int n)
{
    if (!t->python.ok) { out[0] = 0; return; }
    snprintf(out, (size_t)n, "\"%s\" -m pip install -U \"yt-dlp[default]\"", t->python.path);    // ([default]: with yt-dlp-ejs, for YouTube's JavaScript)
}

// ------------------------------------------------------------------ names
bool ptvconv_is_link(const char *s)
{
    while (*s == ' ') s++;
    return !strncmp(s, "http://", 7) || !strncmp(s, "https://", 8);
}

void ptvconv_safe_name(const char *s, char *out, int n)
{
    // Latin-1's letters without their accent (U+00C0 .. U+00FF)
    static const char l1[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
    int o = 0;
    bool sp = false;
    for (const unsigned char *p = (const unsigned char *)s; *p && o < n - 1 && o < 60; )
    {
        uint32_t c = *p++;
        if (c >= 0xC0)
        {
            int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1;
            c &= more == 3 ? 7 : more == 2 ? 15 : 31;
            while (more-- && (*p & 0xC0) == 0x80) c = c << 6 | (*p++ & 63);
        }
        char ch;
        if (c >= 0xC0 && c <= 0xFF) { ch = l1[c - 0xC0]; if (c == 0xDF) { ch = 's'; } }
        else if (c < 0x80 && ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || strchr(" .-_()!&,'+", (int)c))) ch = (char)c;
        else ch = ' ';
        if (ch == ' ') { if (o && !sp) { out[o++] = ' '; sp = true; } continue; }
        sp = false;
        out[o++] = ch;
    }
    while (o && (out[o - 1] == ' ' || out[o - 1] == '.')) o--;
    out[o] = 0;
    if (!o) snprintf(out, (size_t)n, "movie");
}

const char *ptvconv_default_dir(void)
{
    static char d[1100];
    if (d[0]) return d;
#ifdef _WIN32
    PWSTR p = NULL;
    if (SHGetKnownFolderPath(&FOLDERID_Videos, 0, NULL, &p) == S_OK)
    {
        char v[1024];
        WideCharToMultiByte(CP_UTF8, 0, p, -1, v, sizeof v, NULL, NULL);
        CoTaskMemFree(p);
        snprintf(d, sizeof d, "%s\\PicoTube", v);
        return d;
    }
#endif
    const char *h = getenv("PICOAMP_MOVIES");
    if (h) snprintf(d, sizeof d, "%s", h);
    else snprintf(d, sizeof d, "%s" SLASH "PicoTube", sys_config_dir());
    return d;
}

// ------------------------------------------------------------------ the job
static ptv_job   job;
static ptv_state st;
static volatile bool busy, cancel;
static proc     *running;           // (under lock: cancel kills it)
static ptv_tools tools;

static void set(int phase, int pct, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
#include <stdarg.h>
static void set(int phase, int pct, const char *fmt, ...)
{
    sys_lock(lock);
    if (phase >= 0) st.phase = phase;
    if (pct >= 0) st.pct = pct > 100 ? 100 : pct;
    if (fmt)
    {
        va_list a;
        va_start(a, fmt);
        vsnprintf(st.msg, sizeof st.msg, fmt, a);
        va_end(a);
    }
    sys_unlock(lock);
}

static proc *run(const char *const *argv, bool merge)
{
    sys_lock(lock);
    proc *p = cancel ? NULL : proc_start(argv, merge);
    running = p;
    sys_unlock(lock);
    return p;
}
static int finish(proc *p)
{
    sys_lock(lock);
    running = NULL;
    sys_unlock(lock);
    return proc_wait(p);
}

// YouTube's sign-in for yt-dlp (cfg.movie_cookies): Firefox's cookies, or a cookies.txt
static int cookie_args(const char **argv, int a)
{
    if (!u_stricmp(cfg.movie_cookies, "firefox")) { argv[a++] = "--cookies-from-browser"; argv[a++] = "firefox"; }
    else if (cfg.movie_cookies[0]) { argv[a++] = "--cookies"; argv[a++] = cfg.movie_cookies; }
    return a;
}

// yt-dlp's error, said for the people at the MSX and the PC: YouTube's bot check wants a sign-in
static bool wants_sign_in(const char *e) { return strstr(e, "Sign in to confirm") || strstr(e, "not a bot") || strstr(e, "cookies"); }
#define SIGN_IN_MSG (cfg.movie_cookies[0] ? "YouTube still asks for a sign-in: sign in to YouTube in Firefox again (or a new cookies.txt)" \
                                         : "YouTube asks for a sign-in: PicoAmp's movie window, YouTube sign-in (Firefox or cookies.txt)")

// yt-dlp: the link to a video file in dir; its title. false: failed (msg says)
static bool download(const char *link, const char *dir, char *file, size_t fn, char *title, size_t tn)
{
    char ffdir[1024];
    snprintf(ffdir, sizeof ffdir, "%s", tools.ffmpeg.path);
    char *s = strrchr(ffdir, '/'), *b = strrchr(ffdir, '\\');
    if (b > s) s = b;
    if (s) *s = 0;
    char tmpl[1200];
    snprintf(tmpl, sizeof tmpl, "%s" SLASH "%%(id)s.%%(ext)s", dir);
    const char *argv[40];
    int a = 0;
    argv[a++] = tools.ytdlp.path;
    if (tools.ytdlp_module) { argv[a++] = "-m"; argv[a++] = "yt_dlp"; }
    a = cookie_args(argv, a);
    char js[1100];
    a = js_args(&tools, argv, a, js, sizeof js);
    const char *rest[] = {
        "--newline", "--no-playlist", "--no-part", "--encoding", "utf-8",
        // small is enough: the MSX shows 128 x 106 at most (192 x 144 in S5 large)
        "-f", "bv*[height<=360]+ba[ext=m4a]/bv*[height<=360]+ba/b[height<=360]/wv*+ba/w",   // (the sound: YouTube's AAC first)
        "--merge-output-format", "mkv", "--ffmpeg-location", ffdir,
        "--no-simulate", "--print", "before_dl:TITLE %(title)s", "--print", "after_move:FILE %(filepath)s",
        "-o", tmpl, "--", link, NULL };
    for (int i = 0; rest[i] && a < 39; i++) argv[a++] = rest[i];
    argv[a] = NULL;
    proc *p = run(argv, true);
    if (!p) { set(-1, -1, "yt-dlp does not start"); return false; }
    char line[1200], last_err[300] = "";
    bool no_js = false;
    file[0] = title[0] = 0;
    // (all it says, in yt-dlp.log beside picoamp.ini: when it fails, what YouTube did)
    char lp[1100];
    snprintf(lp, sizeof lp, "%s" SLASH "yt-dlp.log", sys_config_dir());
    FILE *lf = sys_fopen(lp, "wb");
    if (lf)
    {
        fprintf(lf, "yt-dlp %s\r\n", tools.ytdlp.version);
        for (int i = 0; argv[i]; i++) fprintf(lf, i ? " %s" : "%s", argv[i]);
        fprintf(lf, "\r\n\r\n");
    }
    while (proc_line(p, line, sizeof line))
    {
        if (lf && strncmp(line, "[download] ", 11)) fprintf(lf, "%s\r\n", line);
        if (!strncmp(line, "TITLE ", 6)) snprintf(title, tn, "%s", line + 6);
        else if (!strncmp(line, "FILE ", 5)) snprintf(file, fn, "%s", line + 5);
        else if (!strncmp(line, "[download]", 10))
        {
            const char *pc = strchr(line, '%');
            if (pc)
            {
                const char *q = pc;
                while (q > line && (q[-1] == '.' || (q[-1] >= '0' && q[-1] <= '9'))) q--;
                set(-1, (int)atof(q), "Fetching \"%.60s\" ...", title[0] ? title : link);
            }
        }
        else if (!strncmp(line, "ERROR", 5)) snprintf(last_err, sizeof last_err, "%s", line);
        else if (strstr(line, "No supported JavaScript runtime")) no_js = true;
    }
    int code = finish(p);
    if (lf) { fprintf(lf, "\r\n(yt-dlp ended: %d)\r\n", code); fclose(lf); }
    if (cancel) return false;
    if (code || !file[0] || !sys_file_exists(file))
    {
        if (wants_sign_in(last_err)) set(-1, -1, "%s", SIGN_IN_MSG);
        else if ((no_js || strstr(last_err, "Requested format is not available")) && !tools.deno.ok && !tools.node.ok)
            set(-1, -1, "YouTube needs Deno for yt-dlp now: PicoAmp's movie window, Get Deno");
        else if (strstr(last_err, "Requested format is not available"))
            set(-1, -1, "yt-dlp found no video to fetch: PicoAmp's movie window, Update yt-dlp");
        else set(-1, -1, "yt-dlp: %s", last_err[0] ? last_err : "it did not fetch the video");
        return false;
    }
    if (!title[0]) snprintf(title, tn, "movie");
    return true;
}

typedef struct { int w, h; double dur; bool audio; int sw, sh, sn, sd; int cw, ch, cx, cy; char acodec[16], aprof[24]; int arate, ach; } probe_t;
// (acodec, aprof, arate, ach: the sound's codec, profile, sample rate, channels)
// (w, h: as shown; sw, sh: as stored, sn:sd its pixels' shape; cw ch cx cy: the part
// without black borders, as stored, cw 0: the whole)
static bool probe(const char *src, probe_t *pr)
{
    memset(pr, 0, sizeof *pr);
    const char *av[] = { tools.ffprobe.path, "-v", "error", "-select_streams", "v:0", "-show_entries",
                         "stream=width,height,sample_aspect_ratio:format=duration", "-of", "default=nw=1", src, NULL };
    proc *p = run(av, false);
    if (!p) return false;
    char line[256];
    int sn = 1, sd = 1;
    while (proc_line(p, line, sizeof line))
    {
        if (!strncmp(line, "width=", 6)) pr->w = atoi(line + 6);
        else if (!strncmp(line, "height=", 7)) pr->h = atoi(line + 7);
        else if (!strncmp(line, "duration=", 9)) pr->dur = atof(line + 9);
        else if (!strncmp(line, "sample_aspect_ratio=", 20)) { if (sscanf(line + 20, "%d:%d", &sn, &sd) != 2 || sn <= 0 || sd <= 0) sn = sd = 1; }
    }
    finish(p);
    if (pr->w <= 0 || pr->h <= 0) return false;
    pr->sw = pr->w;
    pr->sh = pr->h;
    pr->sn = sn;
    pr->sd = sd;
    pr->w = pr->w * sn / sd;                 // (as it is shown)
    const char *aa[] = { tools.ffprobe.path, "-v", "error", "-select_streams", "a:0", "-show_entries",
                         "stream=codec_type,codec_name,profile,sample_rate,channels", "-of", "default=nw=1", src, NULL };
    p = run(aa, false);
    if (p)
    {
        while (proc_line(p, line, sizeof line))
        {
            if (!strcmp(line, "codec_type=audio")) pr->audio = true;
            else if (!strncmp(line, "codec_name=", 11)) snprintf(pr->acodec, sizeof pr->acodec, "%s", line + 11);
            else if (!strncmp(line, "profile=", 8)) snprintf(pr->aprof, sizeof pr->aprof, "%s", line + 8);
            else if (!strncmp(line, "sample_rate=", 12)) pr->arate = atoi(line + 12);
            else if (!strncmp(line, "channels=", 9)) pr->ach = atoi(line + 9);
        }
        finish(p);
    }
    return true;
}

// Black borders: a 4:3 film in a 16:9 video (bars left and right), a 16:9 one in 4:3
// (above and below), or both. ffmpeg's cropdetect at a few places through the video
// (each a few pictures after a jump); the box that holds what all of them saw (a dark
// scene alone would look all border). Cut when it takes at least 5 % off a side's
// length, so the film itself fills the MSX's box.
static void borders(const char *src, probe_t *pr)
{
    pr->cw = 0;
    if (pr->sw <= 0 || pr->sh <= 0) return;
    int x1 = pr->sw, y1 = pr->sh, x2 = 0, y2 = 0, seen = 0;
    static const double at[] = { 0.12, 0.25, 0.38, 0.5, 0.62, 0.75, 0.88 };
    for (int i = 0; i < 7 && !cancel; i++)
    {
        char t[32];
        snprintf(t, sizeof t, "%.2f", pr->dur > 4 ? pr->dur * at[i] : 0.0);
        const char *av[] = { tools.ffmpeg.path, "-v", "info", "-nostdin", "-ss", t, "-i", src, "-an", "-sn",
                             "-vf", "cropdetect=limit=24:round=2:reset=0", "-frames:v", "8", "-f", "null", "-", NULL };
        proc *p = run(av, true);
        if (!p) return;
        char line[512];
        int w = 0, h = 0, x = 0, y = 0;
        while (proc_line(p, line, sizeof line))
        {
            const char *c = strstr(line, "crop=");
            if (c) sscanf(c + 5, "%d:%d:%d:%d", &w, &h, &x, &y);
        }
        finish(p);
        // (a dark place: next to nothing seen)
        if (w <= 0 || h <= 0 || (long)w * h < (long)pr->sw * pr->sh / 5) continue;
        if (x < x1) x1 = x;
        if (y < y1) y1 = y;
        if (x + w > x2) x2 = x + w;
        if (y + h > y2) y2 = y + h;
        seen++;
        if (pr->dur <= 4) break;
    }
    if (seen < (pr->dur > 4 ? 3 : 1) || x2 <= x1 || y2 <= y1) return;
    int w = (x2 - x1) & ~1, h = (y2 - y1) & ~1;
    if (w * 100 > pr->sw * 95 && h * 100 > pr->sh * 95) return;     // (no borders worth it)
    pr->cw = w; pr->ch = h; pr->cx = x1 & ~1; pr->cy = y1 & ~1;
    if (pr->cx + pr->cw > pr->sw) pr->cx = pr->sw - pr->cw;
    if (pr->cy + pr->ch > pr->sh) pr->cy = pr->sh - pr->ch;
    pr->w = pr->cw * pr->sn / pr->sd;        // (the film's own shape, as shown)
    pr->h = pr->ch;
}

static bool pictures(const char *src, const probe_t *pr, const char *out, const char *title, const char *sound_mp3)
{
    int screen, bw, bh, w, h;
    if (!ptvw_mode(job.mode, &screen, &bw, &bh)) ptvw_mode("s8", &screen, &bw, &bh);
    vs_fit(pr->w, pr->h, bw, bh, &w, &h);
    double fps = job.fps > 0 ? job.fps : 25;
    char vf[200], cut[80] = "";
    if (pr->cw) snprintf(cut, sizeof cut, "crop=%d:%d:%d:%d,", pr->cw, pr->ch, pr->cx, pr->cy);
    snprintf(vf, sizeof vf, "%sfps=%g,scale=%d:%d:flags=area,format=rgb24", cut, fps, w, h);
    const char *av[] = { tools.ffmpeg.path, "-v", "error", "-nostdin", "-i", src, "-an", "-vf", vf,
                         "-f", "rawvideo", "-pix_fmt", "rgb24", "-", NULL };
    ptvw pw;
    bool aac = sound_mp3 && job.kbps == 0;
    if (!ptvw_open(&pw, out, screen, bw, bh, fps, (uint32_t)(pr->dur * 1000), 5000, title, job.bright, job.still,
                   sound_mp3 ? (aac ? PTVW_SOUND | PTVW_SOUND_AAC : PTVW_SOUND) : 0))
    { set(-1, -1, "Cannot write %s", out); return false; }
    unsigned snd_kbps = 0;
    if (aac && pr->dur > 0)
    {
        // (AAC's rate: its bytes over the length)
        FILE *af = sys_fopen(sound_mp3, "rb");
        if (af) { fseek(af, 0, SEEK_END); snd_kbps = (unsigned)(ftell(af) * 8.0 / pr->dur / 1000.0 + 0.5); fclose(af); }
    }
    else if (sound_mp3) snd_kbps = ptvw_mp3_kbps(sound_mp3);
    ptvw_note(&pw, snd_kbps, job.max_kbs > 0 ? (unsigned)job.max_kbs : 0, job.bright);
    if (ptvconv_is_link(job.src)) ptvw_source(&pw, job.src);       // (the original's link: the lists open it)
    if (sound_mp3 && !ptvw_sound(&pw, sound_mp3)) { ptvw_close(&pw); set(-1, -1, "Cannot read the sound"); return false; }
    if (job.max_kbs > 0) ptvw_limit(&pw, (unsigned)job.max_kbs);
    proc *p = run(av, false);
    if (!p) { ptvw_close(&pw); set(-1, -1, "ffmpeg does not start"); return false; }
    size_t fsz = (size_t)w * h * 3, got = 0;
    uint8_t *rgb = malloc(fsz);
    bool ok = rgb != NULL;
    sys_lock(lock);
    snprintf(st.part, sizeof st.part, "%s", out);
    st.dur_ms = (uint32_t)(pr->dur * 1000);
    st.made_ms = 0;
    st.pics_t0 = sys_millis();
    sys_unlock(lock);
    while (ok && !cancel)
    {
        long k = proc_read(p, rgb + got, fsz - got);
        if (k <= 0) break;
        got += (size_t)k;
        if (got < fsz) continue;
        got = 0;
        if (!ptvw_picture(&pw, rgb, w, h)) { ok = false; set(-1, -1, "Cannot write %s (the disk full?)", out); break; }
        if (pw.pictures % 5 == 0)
        {
            // (PicoTube may be reading it as it grows)
            if (job.id[0]) fflush(pw.f);
            sys_lock(lock);
            st.made_ms = (uint32_t)(pw.pictures * 1000.0 / fps);
            sys_unlock(lock);
        }
        if (pw.pictures % 25 == 0)
        {
            double t = pw.pictures / fps;
            set(-1, pr->dur > 0 ? (int)(t * 100 / pr->dur) : -1, "Pictures: %d:%02d of %d:%02d (%s %dx%d, %lu KB%s)",
                (int)t / 60, (int)t % 60, (int)pr->dur / 60, (int)pr->dur % 60, job.mode, w, h, (unsigned long)(ftell(pw.f) / 1024),
                job.max_kbs > 0 ? ", the WiFi's limit" : "");
        }
    }
    if (cancel) proc_kill(p);
    int code = finish(p);
    free(rgb);
    sys_lock(lock);
    st.pictures = pw.pictures;
    st.length_ms = (uint32_t)(pr->dur * 1000);
    sys_unlock(lock);
    if (!ptvw_close(&pw)) ok = false;
    if (cancel) return false;
    if (ok && (code || !pw.pictures)) { ok = false; set(-1, -1, "ffmpeg could not read the video"); }
    return ok;
}

// AAC as the movie's sound (job.kbps 0): the video's own when it is AAC-LC the cartridge
// plays (YouTube's m4a: 128 kbit/s, 44.1 kHz), as it is: no second loss, no encoding
static bool aac_as_is(const probe_t *pr)
{
    return !strcmp(pr->acodec, "aac") && (!pr->aprof[0] || !strcmp(pr->aprof, "LC")) &&
           (pr->arate == 44100 || pr->arate == 48000 || pr->arate == 32000) && pr->ach >= 1 && pr->ach <= 2;
}

static bool sound(const char *src, const probe_t *pr, const char *out)
{
    char kb[16];
    snprintf(kb, sizeof kb, "%dk", job.kbps >= 32 && job.kbps <= 320 ? job.kbps : 96);
    // (no tags: the frames go into the movie as they are)
    const char *av[] = { tools.ffmpeg.path, "-v", "error", "-nostdin", "-y", "-i", src, "-vn", "-ac", "2", "-ar", "44100",
                         "-c:a", "libmp3lame", "-b:a", kb, "-id3v2_version", "0", "-write_xing", "0", "-f", "mp3",
                         "-progress", "pipe:1", "-nostats", out, NULL };
    // AAC: ADTS frames, the video's own (copied), else made at 128 kbit/s
    const char *copy[] = { tools.ffmpeg.path, "-v", "error", "-nostdin", "-y", "-i", src, "-vn", "-c:a", "copy", "-f", "adts",
                           "-progress", "pipe:1", "-nostats", out, NULL };
    const char *enc[] = { tools.ffmpeg.path, "-v", "error", "-nostdin", "-y", "-i", src, "-vn", "-ac", "2", "-ar", "44100",
                          "-c:a", "aac", "-b:a", "128k", "-f", "adts", "-progress", "pipe:1", "-nostats", out, NULL };
    bool aac = job.kbps == 0;
    proc *p = run(aac ? (aac_as_is(pr) ? copy : enc) : av, false);
    if (!p) return false;
    char line[256];
    while (proc_line(p, line, sizeof line))
        if (!strncmp(line, "out_time_ms=", 12) && pr->dur > 0)
        {
            double t = atof(line + 12) / 1e6;
            set(-1, (int)(t * 100 / pr->dur), "Sound: %d:%02d of %d:%02d", (int)t / 60, (int)t % 60, (int)pr->dur / 60, (int)pr->dur % 60);
        }
    int code = finish(p);
    if (!cancel && code) set(-1, -1, aac ? "ffmpeg could not make the sound (AAC)" : "ffmpeg could not make the sound (MP3)");
    return !cancel && !code;
}

static int job_main(void *arg)
{
    (void)arg;
    char src[2048], title[300] = "", name[96], dl_dir[1200] = "", dl_file[1200] = "";
    char ptv[1100], mp3[1100], part_v[1200], part_a[1200];
    bool link = ptvconv_is_link(job.src);
    bool ok = false;
    snprintf(src, sizeof src, "%s", job.src);
    sys_mkdir(job.out_dir);
    if (ptvconv_is_link(src))
    {
        set(PTV_DOWNLOAD, 0, "Fetching the video ...");
        snprintf(dl_dir, sizeof dl_dir, "%s" SLASH "download", job.out_dir);
        sys_mkdir(dl_dir);
        char *s = src;
        while (*s == ' ') s++;
        if (!download(s, dl_dir, dl_file, sizeof dl_file, title, sizeof title)) goto out;
        snprintf(src, sizeof src, "%s", dl_file);
    }
    else
    {
        const char *b = src, *s1 = strrchr(src, '/'), *s2 = strrchr(src, '\\');
        if (s1 && s1 + 1 > b) b = s1 + 1;
        if (s2 && s2 + 1 > b) b = s2 + 1;
        snprintf(title, sizeof title, "%s", b);
        char *dot = strrchr(title, '.');
        if (dot && dot != title) *dot = 0;
    }
    ptvconv_safe_name(title, name, sizeof name);
    snprintf(ptv, sizeof ptv, "%s" SLASH "%s.PTV", job.out_dir, name);
    snprintf(mp3, sizeof mp3, "%s" SLASH "%s.MP3", job.out_dir, name);
    snprintf(part_v, sizeof part_v, "%s.part", ptv);
    snprintf(part_a, sizeof part_a, "%s.part", mp3);
    sys_lock(lock);
    snprintf(st.name, sizeof st.name, "%s", name);
    sys_unlock(lock);

    probe_t pr;
    set(PTV_SOUND, 0, "Reading \"%s\" ...", name);
    if (!probe(src, &pr)) { if (!cancel) set(-1, -1, "ffprobe cannot read it (not a video?)"); goto out; }
    sys_lock(lock);
    st.link = link;
    st.sound = pr.audio;
    sys_unlock(lock);
    // the sound first: it goes into the movie with the pictures
    if (pr.audio)
    {
        set(PTV_SOUND, 0, "Sound ...");
        if (!sound(src, &pr, part_a)) goto out;
    }
    if (!job.keep_borders)
    {
        set(PTV_PICTURES, 0, "Looking for black borders ...");
        int sw = pr.w, sh = pr.h;
        borders(src, &pr);
        if (cancel) goto out;
        sys_lock(lock);
        if (pr.cw) snprintf(st.borders, sizeof st.borders, "black borders cut: %dx%d of %dx%d", pr.w, pr.h, sw, sh);
        else st.borders[0] = 0;
        sys_unlock(lock);
    }
    set(PTV_PICTURES, 0, "Pictures ...");
    if (!pictures(src, &pr, part_v, name, pr.audio ? part_a : NULL)) goto out;
    bool keep = pr.audio && job.keep_mp3 && job.kbps != 0;     // (an .MP3 beside it: not of AAC)
    if (!proc_rename(part_v, ptv) || (keep && !proc_rename(part_a, mp3))) { set(-1, -1, "Cannot write %s", ptv); goto out; }
    if (!keep) sys_delete(mp3);             // (an older one's: the movie has its sound)
    sys_lock(lock);
    snprintf(st.ptv, sizeof st.ptv, "%s", ptv);
    snprintf(st.mp3, sizeof st.mp3, "%s", keep ? mp3 : "");
    sys_unlock(lock);
    ok = true;
out:
    sys_delete(part_v);
    sys_delete(part_a);
    if (dl_file[0]) sys_delete(dl_file);    // (the fetched video: the movie is made)
    if (ok)
    {
        uint64_t kb = 0;
        FILE *f = sys_fopen(ptv, "rb");
        if (f) { fseek(f, 0, SEEK_END); kb = (uint64_t)ftell(f) / 1024; fclose(f); }
        set(PTV_DONE, 100, "Done: %s.PTV (%llu KB%s)%s%s%s", name, (unsigned long long)kb, st.sound ? ", with its sound" : ", no sound",
            st.mp3[0] ? " + .MP3" : "", st.borders[0] ? "; " : "", st.borders);
    }
    else if (cancel) set(PTV_CANCELLED, -1, "Stopped");
    else set(PTV_FAILED, -1, NULL);
    busy = false;
    return 0;
}

bool ptvconv_start(const ptv_job *j)
{
    init_lock();
    if (busy) return false;
    ptvconv_check(&tools);
    memset(&st, 0, sizeof st);
    if (!tools.ffmpeg.ok || !tools.ffprobe.ok) { st.phase = PTV_FAILED; snprintf(st.msg, sizeof st.msg, "ffmpeg and ffprobe are needed"); return true; }
    if (ptvconv_is_link(j->src) && !tools.ytdlp.ok) { st.phase = PTV_FAILED; snprintf(st.msg, sizeof st.msg, "Links need yt-dlp"); return true; }
    job = *j;
    if (!job.out_dir[0]) snprintf(job.out_dir, sizeof job.out_dir, "%s", ptvconv_default_dir());
    busy = true;
    cancel = false;
    st.phase = PTV_SOUND;
    snprintf(st.id, sizeof st.id, "%s", job.id);
    st.preview = job.preview;
    st.link = ptvconv_is_link(job.src);
    sys_thread *t = sys_thread_start(job_main, NULL);
    if (!t) { busy = false; st.phase = PTV_FAILED; snprintf(st.msg, sizeof st.msg, "No thread"); return true; }
    sys_thread_detach(t);
    return true;
}

bool ptvconv_adopt(const char *id, const char *ptv, const char *name, uint32_t ms)
{
    init_lock();
    if (busy) return false;
    sys_lock(lock);
    memset(&st, 0, sizeof st);
    st.phase = PTV_DONE;
    st.pct = 100;
    st.preview = true;
    st.link = true;
    st.length_ms = ms;
    snprintf(st.id, sizeof st.id, "%s", id);
    snprintf(st.ptv, sizeof st.ptv, "%s", ptv);
    snprintf(st.name, sizeof st.name, "%s", name);
    snprintf(st.msg, sizeof st.msg, "made before");
    sys_unlock(lock);
    return true;
}

void ptvconv_moved(const char *ptv)
{
    init_lock();
    sys_lock(lock);
    snprintf(st.ptv, sizeof st.ptv, "%s", ptv);
    sys_unlock(lock);
}

void ptvconv_state(ptv_state *s)
{
    init_lock();
    sys_lock(lock);
    *s = st;
    sys_unlock(lock);
    // ready to play while it is made: 4 s there, and at this speed the rest is
    // made 3 s before the player gets there
    s->ready = s->phase == PTV_DONE;
    if (s->phase == PTV_PICTURES && s->dur_ms)
    {
        uint32_t el = sys_millis() - s->pics_t0, need = s->dur_ms < 4000 ? s->dur_ms : 4000;
        if (s->made_ms >= need && el > 0)
        {
            double speed = (double)s->made_ms / el, rest = (double)(s->dur_ms - s->made_ms) / speed;
            s->ready = rest + 3000 <= s->dur_ms;
        }
    }
}

// ------------------------------------------------------------------ searching
int ptvconv_search(const char *q, int page, int max, char *out, int n, char *err, int en)
{
    init_lock();
    ptv_tools t;
    out[0] = err[0] = 0;
    ptvconv_check(&t);
    if (!t.ytdlp.ok) { snprintf(err, (size_t)en, "YT-DLP IS NOT THERE (PICOAMP: Y)"); return -1; }
    while (*q == ' ') q++;
    char what[600];
    if (page < 1) page = 1;
    if (ptvconv_is_link(q)) snprintf(what, sizeof what, "%s", q);
    else snprintf(what, sizeof what, "ytsearch%d:%s", max * page, q);
    char cnt[24];
    snprintf(cnt, sizeof cnt, "%d:%d", (page - 1) * max + 1, page * max);
    const char *argv[24];
    int a = 0;
    argv[a++] = t.ytdlp.path;
    if (t.ytdlp_module) { argv[a++] = "-m"; argv[a++] = "yt_dlp"; }
    a = cookie_args(argv, a);
    const char *rest[] = { "--flat-playlist", "--no-warnings", "--encoding", "utf-8", "-I", cnt,
                           "--print", "ITEM %(id)s\t%(duration)s\t%(title)s", "--", what, NULL };
    for (int i = 0; rest[i]; i++) argv[a++] = rest[i];
    argv[a] = NULL;
    proc *p = proc_start(argv, true);
    if (!p) { snprintf(err, (size_t)en, "YT-DLP DOES NOT START"); return -1; }
    char line[1200];
    int k = 0, o = 0;
    while (proc_line(p, line, sizeof line))
    {
        if (!strncmp(line, "ERROR", 5) && !err[0] && wants_sign_in(line)) snprintf(err, (size_t)en, cfg.movie_cookies[0] ? "YOUTUBE STILL ASKS FOR A SIGN-IN: FIREFOX'S AGAIN" : "YOUTUBE ASKS FOR A SIGN-IN: PICOAMP, YOUTUBE SIGN-IN");
        if (!strncmp(line, "ERROR", 5) && !err[0])
        {
            char e[80];
            ptvconv_safe_name(line, e, sizeof e);
            for (char *c = e; *c; c++) if (*c >= 'a' && *c <= 'z') *c -= 32;
            snprintf(err, (size_t)en, "%.60s", e);
        }
        if (strncmp(line, "ITEM ", 5) || k >= max) continue;
        char *id = line + 5, *t1 = strchr(id, '\t'), *t2 = t1 ? strchr(t1 + 1, '\t') : NULL;
        if (!t2) continue;
        *t1 = *t2 = 0;
        if (!id[0] || strlen(id) > 20) continue;
        double dur = atof(t1 + 1);
        char title[96];
        ptvconv_safe_name(t2 + 1, title, sizeof title);
        if (!title[0]) snprintf(title, sizeof title, "%s", id);
        int m = snprintf(out + o, (size_t)(n - o), "y %s %lu %s\n", id, (unsigned long)(dur * 1000), title);
        if (m <= 0 || o + m >= n) break;
        o += m;
        k++;
    }
    int code = proc_wait(p);
    if (!k && !err[0]) snprintf(err, (size_t)en, code ? "YT-DLP FAILED" : "NOTHING FOUND");
    return k ? k : -1;
}

void ptvconv_cancel(void)
{
    init_lock();
    sys_lock(lock);
    cancel = true;
    if (running) proc_kill(running);
    sys_unlock(lock);
}

bool ptvconv_busy(void) { return busy; }

// ------------------------------------------------------------------ the outbox
#define OUT_MAX 64
static ptv_out outbox[OUT_MAX];
static int n_out = -1;

static const char *box_file(void)
{
    static char p[1100];
    snprintf(p, sizeof p, "%s" SLASH "picotube_outbox.txt", sys_config_dir());
    return p;
}

static uint64_t file_size(const char *path)
{
    FILE *f = sys_fopen(path, "rb");
    if (!f) return 0;
    uint64_t n = 0;
#ifdef _WIN32
    if (!_fseeki64(f, 0, SEEK_END)) n = (uint64_t)_ftelli64(f);
#else
    if (!fseeko(f, 0, SEEK_END)) n = (uint64_t)ftello(f);
#endif
    fclose(f);
    return n;
}

static void base(const char *path, char *out, size_t n)
{
    const char *b = path, *s1 = strrchr(path, '/'), *s2 = strrchr(path, '\\');
    if (s1 && s1 + 1 > b) b = s1 + 1;
    if (s2 && s2 + 1 > b) b = s2 + 1;
    snprintf(out, n, "%s", b);
}

static void box_load(void)
{
    if (n_out >= 0) return;
    n_out = 0;
    size_t len;
    char *t = sys_read_file(box_file(), &len);
    if (!t) return;
    for (char *l = strtok(t, "\r\n"); l && n_out < OUT_MAX; l = strtok(NULL, "\r\n"))
    {
        if (!sys_file_exists(l)) continue;
        ptv_out *o = &outbox[n_out++];
        memset(o, 0, sizeof *o);
        snprintf(o->path, sizeof o->path, "%s", l);
        base(l, o->name, sizeof o->name);
        o->size = file_size(l);
    }
    free(t);
}

static void box_save(void)
{
    char *b = malloc(OUT_MAX * 1104 + 1);
    if (!b) return;
    size_t k = 0;
    for (int i = 0; i < n_out; i++) k += (size_t)sprintf(b + k, "%s\r\n", outbox[i].path);
    sys_write_file(box_file(), b, k);
    free(b);
}

void ptvconv_outbox_add(const char *path)
{
    init_lock();
    sys_lock(lock);
    box_load();
    char nm[96];
    base(path, nm, sizeof nm);
    int i;
    for (i = 0; i < n_out; i++) if (!u_stricmp(outbox[i].name, nm)) break;   // (the newer one)
    if (i == n_out && n_out < OUT_MAX) n_out++;
    if (i < n_out)
    {
        ptv_out *o = &outbox[i];
        memset(o, 0, sizeof *o);
        snprintf(o->path, sizeof o->path, "%s", path);
        snprintf(o->name, sizeof o->name, "%s", nm);
        o->size = file_size(path);
        box_save();
    }
    sys_unlock(lock);
}

int ptvconv_outbox_list(ptv_out *o, int max)
{
    init_lock();
    sys_lock(lock);
    box_load();
    int n = n_out < max ? n_out : max;
    memcpy(o, outbox, sizeof *o * (size_t)n);
    sys_unlock(lock);
    return n;
}

int ptvconv_outbox_text(char *out, int n)
{
    init_lock();
    sys_lock(lock);
    box_load();
    int k = 0;
    out[0] = 0;
    // the pictures last: a movie shows on the card's list once its .PTV is there
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < n_out; i++)
        {
            const char *dot = strrchr(outbox[i].name, '.');
            bool is_ptv = dot && !u_stricmp(dot, ".PTV");
            if (is_ptv != (pass == 1)) continue;
            int w = snprintf(out + k, (size_t)(n - k), "%llu\t%s\n", (unsigned long long)outbox[i].size, outbox[i].name);
            if (w < 0 || k + w >= n) break;
            k += w;
        }
    sys_unlock(lock);
    return k;
}

bool ptvconv_outbox_path(const char *name, char *path, int n, uint64_t *size)
{
    init_lock();
    sys_lock(lock);
    box_load();
    bool ok = false;
    for (int i = 0; i < n_out; i++)
        if (!u_stricmp(outbox[i].name, name))
        {
            snprintf(path, (size_t)n, "%s", outbox[i].path);
            if (size) *size = outbox[i].size;
            ok = true;
            break;
        }
    sys_unlock(lock);
    return ok;
}

void ptvconv_outbox_sent(const char *name, uint64_t upto, bool fetching)
{
    init_lock();
    sys_lock(lock);
    for (int i = 0; i < n_out; i++)
        if (!u_stricmp(outbox[i].name, name)) { outbox[i].sent = upto; outbox[i].fetching = fetching; }
    sys_unlock(lock);
}

void ptvconv_outbox_done(const char *name)
{
    init_lock();
    sys_lock(lock);
    box_load();
    for (int i = 0; i < n_out; i++)
        if (!u_stricmp(outbox[i].name, name))
        {
            memmove(&outbox[i], &outbox[i + 1], sizeof *outbox * (size_t)(n_out - i - 1));
            n_out--;
            box_save();
            break;
        }
    sys_unlock(lock);
}

void ptvconv_outbox_remove(int i)
{
    init_lock();
    sys_lock(lock);
    box_load();
    if (i >= 0 && i < n_out)
    {
        memmove(&outbox[i], &outbox[i + 1], sizeof *outbox * (size_t)(n_out - i - 1));
        n_out--;
        box_save();
    }
    sys_unlock(lock);
}
