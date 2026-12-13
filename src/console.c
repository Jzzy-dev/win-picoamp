// console.c - see console.h. One thread owns the console: its window (Windows; none in the
// test build), the menu, the blueMSX core (a frame at a time) or openMSX (a process of its own,
// its keys over its control connection). The MSX's input comes from the cable (vesp.c's thread)
// and is taken here once a frame.
//
// The menu: 40 x 30 letters of 8 x 8 (320 x 240, the C-BIOS font), steered with the MSX's cursor
// keys or joystick: Up/Down choose, Left/Right change, Enter/space/button A select, ESC/BS/button B
// back. Its settings are kept in gamelink.ini in PicoAmp's settings folder.
//
// blueMSX's machine: the chosen machine (system\bluemsx\Machines\<name>\config.ini) is written
// anew as "PicoAmp Link" with what the menu adds: another video chip, the RAM mapper's size or
// place (slot 3-3), FM-PAC (or C-BIOS's MSX-MUSIC), Sunrise IDE, MSX-Audio, Moonsound; the extra
// slots in the free sub-slots of slot 3 (made expanded). SCC / SCC+ come as blueMSX's extra
// cartridge, the hard disk and the floppy through PicoAmp's own options of the core (the core is
// built with them: bluemsx_picoamp_hd, _diska, _diskb). BASIC's width and the key click: the
// machine's RTC (its CMOS file, block 2; a real MSX2's BIOS reads them, C-BIOS does not).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "console.h"
#include "config.h"
#include "font8.h"
#include "png.h"
#include "proc.h"
#include "retrohost.h"
#include "sys.h"
#include "util.h"
#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
#define CORE_FILE "bluemsx_libretro.dll"
#else
#define CORE_FILE "bluemsx_libretro.so"
#endif

#define MW 320
#define MH 240
#define PIC_W 800
#define PIC_H 640
#define LINK_MACHINE "PicoAmp Link"
#define HOLD_FRAMES 45                  // SELECT + STOP this long: the menu

// ---------------------------------------------------------------- the settings
typedef struct
{
    int  emu;            // 0 blueMSX, 1 openMSX
    char machine[96];    // "" the first one there
    int  vdp;            // 0 the machine's, 1 TMS9918, 2 V9938, 3 V9958
    int  mapper;         // 0 the machine's, 1 128K, 2 256K, 3 512K, 4 1M, 5 2M, 6 4M
    int  slot33;         // the RAM mapper in slot 3-3
    int  scc;            // 0 off, 1 SCC, 2 SCC+
    int  fmpac, msxaudio, moonsound;
    int  v9990, network; // (openMSX)
    int  sprites;        // 0 the MSX's limit, 1 no limit
    int  scanlines;
    int  ratio;          // 0 4:3, 1 the whole screen, 2 pixels 1:1 (as large as fits)
    int  freq;           // 0 the machine's, 1 50 Hz, 2 60 Hz
    int  full;
    int  width;          // 0 the machine's, 1 40, 2 80
    int  click;          // 0 the machine's, 1 on, 2 off
    int  mouse;          // 0 the MSX's (its port), 1 port 1, 2 port 2, 3 none (blueMSX)
    int  winkeys;        // the MSX's keyboard and mouse as the PC's, for every Windows program
    int  screen;         // 0 where Windows puts it, 1.. that screen (Windows' display number), full screen there
    char game[1024], hd[1024], diska[1024], cart2[1024];
} gl_set_t;

static gl_set_t G = { .ratio = 0 };

static const char *const emu_names[] = { "blueMSX", "openMSX", NULL };
static const char *const vdp_names[] = { "the machine's", "TMS9918", "V9938", "V9958", NULL };
static const char *const mapper_names[] = { "the machine's", "128 KB", "256 KB", "512 KB", "1 MB", "2 MB", "4 MB", NULL };
static const int mapper_pages[] = { 0, 16, 32, 64, 128, 256, 512 };
static const char *const offon[] = { "off", "on", NULL };
static const char *const scc_names[] = { "off", "SCC", "SCC+", NULL };
static const char *const sprite_names[] = { "as the MSX", "no limit", NULL };
static const char *const ratio_names[] = { "4:3", "whole screen", "pixels 1:1", NULL };
static const char *const freq_names[] = { "the machine's", "50 Hz", "60 Hz", NULL };
static const char *const width_names[] = { "the machine's", "40", "80", NULL };
static const char *const click_names[] = { "the machine's", "on", "off", NULL };
static const char *const mouse_names[] = { "the MSX's", "port 1", "port 2", "none", NULL };
static const char *const screen_names[] = { "as Windows", "1", "2", "3", "4", NULL };

static void ini_path(char *out, size_t n) { u_join(out, n, sys_config_dir(), "gamelink.ini"); }

static struct { const char *k; int *v; } int_keys[] = {
    { "emulator", &G.emu }, { "vdp", &G.vdp }, { "mapper", &G.mapper }, { "slot33", &G.slot33 }, { "scc", &G.scc },
    { "fmpac", &G.fmpac }, { "msxaudio", &G.msxaudio }, { "moonsound", &G.moonsound }, { "v9990", &G.v9990 },
    { "network", &G.network }, { "sprites", &G.sprites }, { "scanlines", &G.scanlines }, { "ratio", &G.ratio },
    { "freq", &G.freq }, { "fullscreen", &G.full }, { "width", &G.width }, { "click", &G.click }, { "screen", &G.screen }, { "mouse", &G.mouse }, { "winkeys", &G.winkeys },
    { NULL, NULL } };
static struct { const char *k; char *v; size_t n; } str_keys[] = {
    { "machine", G.machine, sizeof G.machine }, { "game", G.game, sizeof G.game }, { "hd", G.hd, sizeof G.hd },
    { "diska", G.diska, sizeof G.diska }, { "cart2", G.cart2, sizeof G.cart2 }, { NULL, NULL, 0 } };

static void settings_load(void)
{
    char p[1100];
    ini_path(p, sizeof p);
    size_t n;
    char *t = sys_read_file(p, &n);
    if (!t) { G.full = cfg.game_full; return; }
    for (char *l = strtok(t, "\r\n"); l; l = strtok(NULL, "\r\n"))
    {
        char *e = strchr(l, '=');
        if (!e) continue;
        *e = 0;
        const char *k = u_trim(l), *v = u_trim(e + 1);
        for (int i = 0; int_keys[i].k; i++) if (!strcmp(k, int_keys[i].k)) *int_keys[i].v = atoi(v);
        for (int i = 0; str_keys[i].k; i++) if (!strcmp(k, str_keys[i].k)) u_copy(str_keys[i].v, str_keys[i].n, v);
    }
    free(t);
}

static void settings_save(void)
{
    char b[8192];
    size_t k = 0;
    k += (size_t)snprintf(b + k, sizeof b - k, "; the game link console's settings (PicoAmp for Windows; the MSX's menu writes them)\r\n");
    for (int i = 0; int_keys[i].k; i++) k += (size_t)snprintf(b + k, sizeof b - k, "%s = %d\r\n", int_keys[i].k, *int_keys[i].v);
    for (int i = 0; str_keys[i].k; i++) k += (size_t)snprintf(b + k, sizeof b - k, "%s = %s\r\n", str_keys[i].k, str_keys[i].v);
    char p[1100];
    ini_path(p, sizeof p);
    sys_write_file(p, b, k);
}

// ---------------------------------------------------------------- where things are
static void exe_dir(char *out, size_t n)
{
    out[0] = 0;
#ifdef _WIN32
    wchar_t w[1024];
    DWORD l = GetModuleFileNameW(NULL, w, 1024);
    if (!l || l >= 1024) return;
    WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)n, NULL, NULL);
    char *s = strrchr(out, '\\');
    if (s) *s = 0;
#else
    (void)n;
#endif
}

static void parent(char *p)
{
    char *s = strrchr(p, '\\'), *t = strrchr(p, '/');
    if (t > s) s = t;
    if (s) *s = 0; else u_copy(p, 2, ".");
}

static const char *base_name(const char *p)
{
    const char *s = strrchr(p, '\\'), *t = strrchr(p, '/');
    if (t > s) s = t;
    return s ? s + 1 : p;
}

bool console_core(char *core, size_t n, char *sysd, size_t sn)
{
    bool ok = false;
    if (cfg.game_core[0]) { u_copy(core, n, cfg.game_core); ok = sys_file_exists(core); }
    else
    {
        char d[1024];
        u_join(d, sizeof d, sys_config_dir(), "Cores");
        u_join(core, n, d, CORE_FILE);
        ok = sys_file_exists(core);
        if (!ok)
        {
            exe_dir(d, sizeof d);
            if (d[0]) { u_join(core, n, d, CORE_FILE); ok = sys_file_exists(core); }
        }
    }
    if (!ok) { core[0] = 0; if (sysd) sysd[0] = 0; return false; }
    if (sysd)
    {
        char dir[1024];
        u_copy(dir, sizeof dir, core);
        parent(dir);
        static const char *const sub[] = { "system/bluemsx", "system", "bluemsx", "" };
        for (int i = 0; i < 4; i++)
        {
            char m[1200];
            if (sub[i][0]) u_join(sysd, sn, dir, sub[i]); else u_copy(sysd, sn, dir);
            u_join(m, sizeof m, sysd, "Machines");
            if (sys_is_dir(m)) break;
        }
    }
    return true;
}

static char games_dir[1024];
const char *console_games_dir(void)
{
    if (cfg.game_dir[0]) return cfg.game_dir;
    char m[1024];
    u_copy(m, sizeof m, sys_music_dir());
    parent(m);
    u_join(games_dir, sizeof games_dir, m, "MSX Games");
    return games_dir;
}

static bool find_openmsx(char *out, size_t n)
{
    if (cfg.openmsx[0]) { u_copy(out, n, cfg.openmsx); return sys_file_exists(out); }
    if (proc_which("openmsx", out, n)) return true;
#ifdef _WIN32
    const char *pf[] = { getenv("ProgramFiles"), getenv("ProgramFiles(x86)"), getenv("LOCALAPPDATA") };
    for (int i = 0; i < 3; i++)
    {
        if (!pf[i]) continue;
        snprintf(out, n, "%s\\%sopenMSX\\openmsx.exe", pf[i], i == 2 ? "Programs\\" : "");
        if (sys_file_exists(out)) return true;
    }
#endif
    return false;
}

// ---------------------------------------------------------------- lists (machines, files)
typedef struct { char **v; int n; } list_t;

static void list_free(list_t *l) { for (int i = 0; i < l->n; i++) free(l->v[i]); free(l->v); l->v = NULL; l->n = 0; }
static void list_add(list_t *l, const char *s)
{
    l->v = realloc(l->v, sizeof *l->v * (size_t)(l->n + 1));
    size_t k = strlen(s) + 1;
    l->v[l->n] = malloc(k);
    memcpy(l->v[l->n++], s, k);
}
static int by_name(const void *a, const void *b) { return u_stricmp(*(char *const *)a, *(char *const *)b); }
static void list_sort(list_t *l) { if (l->n > 1) qsort(l->v, (size_t)l->n, sizeof *l->v, by_name); }

// a blueMSX machine whose ROMs are all there
static bool machine_ok(const char *sysd, const char *name)
{
    char d[1200], ini[1300];
    u_join(d, sizeof d, sysd, "Machines");
    u_join(ini, sizeof ini, d, name);
    u_join(d, sizeof d, ini, "config.ini");
    size_t n;
    char *t = sys_read_file(d, &n);
    if (!t) return false;
    bool ok = true;
    for (char *l = strtok(t, "\r\n"); l && ok; l = strtok(NULL, "\r\n"))
    {
        char *q = strchr(l, '"');
        if (!q || l[0] < '0' || l[0] > '3') continue;
        char *e = strchr(q + 1, '"');
        if (!e || e == q + 1) continue;
        *e = 0;
        char rom[1300];
        u_join(rom, sizeof rom, sysd, q + 1);
        if (!sys_file_exists(rom)) ok = false;
    }
    free(t);
    return ok;
}

static void list_machines(list_t *l)
{
    list_free(l);
    if (G.emu == 1)
    {
        char exe[1024], d[1100];
        if (!find_openmsx(exe, sizeof exe)) return;
        parent(exe);
        u_join(d, sizeof d, exe, "share/machines");
        sys_dirent *e;
        int c;
        if (!sys_list_dir(d, &e, &c)) return;
        for (int i = 0; i < c; i++)
        {
            size_t k = strlen(e[i].name);
            if (e[i].is_dir || k < 5 || u_stricmp(e[i].name + k - 4, ".xml")) continue;
            char nm[256];
            u_copy(nm, sizeof nm, e[i].name);
            nm[k - 4] = 0;
            list_add(l, nm);
        }
        sys_free_dir(e, c);
        list_sort(l);
        return;
    }
    char core[1024], sysd[1100], d[1200];
    if (!console_core(core, sizeof core, sysd, sizeof sysd)) return;
    u_join(d, sizeof d, sysd, "Machines");
    sys_dirent *e;
    int c;
    if (!sys_list_dir(d, &e, &c)) return;
    for (int i = 0; i < c; i++)
        if (e[i].is_dir && strcmp(e[i].name, LINK_MACHINE) && strcmp(e[i].name, "Shared Roms") && machine_ok(sysd, e[i].name))
            list_add(l, e[i].name);
    sys_free_dir(e, c);
    list_sort(l);
}

// the machine when none was chosen: an MSX2+ (C-BIOS's, else the generic one, else any), else the first
static void default_machine(char *out, size_t n)
{
    static char cache[96];
    static int cache_emu = -1;
    static uint32_t cache_at;
    if (cache_emu == G.emu && sys_millis() - cache_at < 5000) { u_copy(out, n, cache); return; }
    list_t m = { 0 };
    out[0] = 0;
    list_machines(&m);
    static const char *const pref[] = { "MSX2+ - C-BIOS", "MSX2+", "openmsx: C-BIOS_MSX2+", NULL };
    for (int p = 0; pref[p] && !out[0]; p++)
    {
        const char *want = strncmp(pref[p], "openmsx: ", 9) ? pref[p] : pref[p] + 9;
        for (int i = 0; i < m.n && !out[0]; i++) if (!strcmp(m.v[i], want)) u_copy(out, n, m.v[i]);
    }
    for (int i = 0; i < m.n && !out[0]; i++) if (!strncmp(m.v[i], "MSX2+", 5)) u_copy(out, n, m.v[i]);
    if (!out[0] && m.n) u_copy(out, n, m.v[0]);
    list_free(&m);
    u_copy(cache, sizeof cache, out);
    cache_emu = G.emu;
    cache_at = sys_millis();
}

enum { F_GAME, F_HD, F_DISK };
static bool file_fits(int kind, const char *n)
{
    const char *e = strrchr(n, '.');
    if (!e) return false;
    static const char *const game[] = { ".rom", ".mx1", ".mx2", ".ri", ".dsk", ".cas", ".col", ".sg", ".sc", ".zip", ".m3u", NULL };
    static const char *const hd[] = { ".dsk", ".hdd", ".ide", ".img", ".vhd", NULL };
    static const char *const disk[] = { ".dsk", ".di1", ".di2", ".zip", NULL };
    const char *const *x = kind == F_GAME ? game : kind == F_HD ? hd : disk;
    for (int i = 0; x[i]; i++) if (!u_stricmp(e, x[i])) return true;
    return false;
}

// a chosen file: a whole path, or (older settings) a name in the games folder
static bool is_abs(const char *v) { return v[0] == '/' || v[0] == '\\' || (v[0] && v[1] == ':'); }
static void file_path(char *out, size_t n, const char *v)
{
    if (!v[0]) { out[0] = 0; return; }
    if (is_abs(v)) u_copy(out, n, v); else u_join(out, n, console_games_dir(), v);
}

// the file pages' lists: folders can be gone through (all the PC's drives). An entry's first byte says what it is
#define E_NONE  '\x01'   // none (BASIC for the game)
#define E_UP    '\x02'   // the folder above
#define E_DRIVES '\x03'  // the drives
#define E_DRIVE '\x04'   // a drive (its root)
#define E_DIR   '\x05'   // a folder in this one
#define E_FILE  '\x06'
static bool is_root(const char *d)
{
    size_t k = strlen(d);
    return !strcmp(d, "/") || (k <= 3 && k >= 2 && d[1] == ':');
}
static void add_tag(list_t *l, char tag, const char *name)
{
    char b[1100];
    b[0] = tag;
    u_copy(b + 1, sizeof b - 1, name);
    list_add(l, b);
}
static void list_files(list_t *l, int kind, const char *dir, bool drives)
{
    list_free(l);
    add_tag(l, E_NONE, kind == F_GAME ? "None (BASIC)" : "(none)");
#ifdef _WIN32
    if (drives)
    {
        DWORD m = GetLogicalDrives();
        for (int i = 0; i < 26; i++)
            if (m & (1u << i))
            {
                char d[4] = { (char)('A' + i), ':', '\\', 0 };
                add_tag(l, E_DRIVE, d);
            }
        return;
    }
    add_tag(l, E_DRIVES, "[the drives]");
#else
    (void)drives;
#endif
    if (!is_root(dir)) add_tag(l, E_UP, "[..] the folder above");
    sys_dirent *e;
    int c;
    if (!sys_list_dir(dir, &e, &c)) return;
    int first = l->n;
    for (int i = 0; i < c; i++)
        if (e[i].is_dir && e[i].name[0] != '.' && e[i].name[0] != '$') add_tag(l, E_DIR, e[i].name);
    if (l->n - first > 1) qsort(l->v + first, (size_t)(l->n - first), sizeof *l->v, by_name);
    first = l->n;
    for (int i = 0; i < c; i++) if (!e[i].is_dir && file_fits(kind, e[i].name)) add_tag(l, E_FILE, e[i].name);
    sys_free_dir(e, c);
    if (l->n - first > 1) qsort(l->v + first, (size_t)(l->n - first), sizeof *l->v, by_name);
}

// ---------------------------------------------------------------- the thread's state
static sys_mutex *mx;
static sys_thread *thr;
static volatile bool running, want_stop;
static bool console_mode;                   // (the link firmware: the menu; K page: none)
static uint8_t msx_id[3];
static uint8_t in_rows[11], in_a = 0xFF, in_b = 0xFF;
static uint32_t last_hello, closed_at;
static bool closed_by_user;
// what the thread is asked to do (from the cable's thread)
static char ask_game[1024];
static volatile int ask;                    // 1 play ask_game (K page), 2 stop
static volatile int ask_result;             // 0 waiting, 1 ok, 2 not
static char ask_why[200];

enum { P_MAIN, P_GAMES, P_MACHINES, P_HD, P_DISK, P_CART2, P_N };
static int page, sel[P_N], top[P_N];
static char page_dir[P_N][1024];            // (the file pages: the folder shown)
static bool page_drives;                    // (the file page shows the drives)
// the PC's own keyboard in the window (as the MSX's: its matrix, 0 bits pressed)
static uint8_t pc_rows[11] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
static bool pc_used, pc_menu;               // (pc_menu: F12, the menu)
// the link: heard last; lost (paused); the MSX was started again
static uint32_t last_heard, last_fresh;
// the MSX's mice (bit 0 port A, bit 1 port B) and their movement, the PC's way (right, down positive)
static uint8_t msx_mice, msx_mx, msx_my;
static bool msx_mxy_known;
static int msx_mdx, msx_mdy;
// the PC's mouse in the window (raw, relative), its buttons (bit 0 left, 1 right)
static int pc_mdx, pc_mdy, pc_mbtn;
static bool link_lost, win_keys_on;
// PicoAmp for MSX's K page: the menu is the MSX's own (its labels, its cursor); it asks for the values,
// changes one, starts, pauses, goes back (PVA_GQ_KMENU) and goes through the files (PVA_GQ_KFILES).
// What only the console's thread may do waits here for it
static volatile bool msx_kpage, kreq_leave;
static volatile int kreq_open = -1;     // (1 the menu, 0 the game: the last asked for)
static volatile int kreq_do = -1;
static volatile int kreq_sel = -1;      // (the MSX's cursor: its item, for the window's bar)
static volatile uint8_t k_pcver;        // (one more for each key the window's menu took: the MSX follows)
static list_t KL;                       // (the MSX's file list: its own, the window's page is the PC's)
static char k_dir[1024];
static bool k_drives;
static int k_page;
static volatile bool msx_reset;
static bool menu_open;
static int playing;                         // 0 no, 1 blueMSX, 2 openMSX
static char status[160];                    // the menu's bottom line
static char play_name[256];
static list_t L;                            // the page's list
static uint8_t prev_rows[11], prev_a = 0xFF;
static int hold, rep_key, rep_n;
static bool gate;                           // (the game gets keys once those of the menu are let go)

static uint32_t fb[MW * MH];                // the menu
static uint32_t pic[PIC_W * PIC_H];         // the game's picture
static int pic_w, pic_h;
static unsigned frames;

static void lock(void) { if (!mx) mx = sys_mutex_new(); sys_lock(mx); }
static void unlock(void) { sys_unlock(mx); }

// ---------------------------------------------------------------- drawing the menu
#define C_BG    0x2020A0
#define C_BAR   0x5050E0
#define C_TEXT  0xFFFFFF
#define C_DIM   0xA0A0D0
#define C_SEL   0x20C0C0
#define C_SELTX 0x000040
#define C_HEAD  0xE0E040

static void put_ch(int cx, int cy, unsigned char c, uint32_t fg, uint32_t bg)
{
    if (cx < 0 || cx >= 40 || cy < 0 || cy >= 30) return;
    for (int y = 0; y < 8; y++)
    {
        uint8_t row = font8[c * 8 + y];
        uint32_t *o = fb + (cy * 8 + y) * MW + cx * 8;
        for (int x = 0; x < 8; x++) o[x] = (row & (0x80 >> x)) ? fg : bg;
    }
}

static void put_str(int cx, int cy, const char *s, uint32_t fg, uint32_t bg, int width)
{
    int i = 0;
    for (; s[i] && i < width; i++) put_ch(cx + i, cy, (unsigned char)s[i], fg, bg);
    for (; i < width; i++) put_ch(cx + i, cy, ' ', fg, bg);
}

static void fill_row(int cy, uint32_t c)
{
    for (int y = 0; y < 8; y++) for (int x = 0; x < MW; x++) fb[(cy * 8 + y) * MW + x] = c;
}

// the main page's items
enum { I_START, I_RESET, I_GAME, I_CART2, I_EMU, I_MACHINE, I_VDP, I_V9990, I_MAPPER, I_SLOT33, I_SCC, I_FMPAC, I_MSXAUDIO,
       I_MOON, I_HD, I_DISKA, I_NET, I_SPRITES, I_SCAN, I_RATIO, I_FREQ, I_FULL, I_SCREEN, I_WIDTH, I_CLICK, I_KEYB, I_MOUSE, I_WINKEYS, I_N };
typedef struct { const char *label; int *val; const char *const *names; int emu; } item_t;   // emu: -1 both, 0 blueMSX, 1 openMSX
static const item_t items[I_N] = {
    [I_START] = { "", NULL, NULL, -1 }, [I_RESET] = { "Reset the MSX", NULL, NULL, -1 }, [I_GAME] = { "Game (cartridge 1)", NULL, NULL, -1 }, [I_CART2] = { "Cartridge 2", NULL, NULL, -1 },
    [I_EMU] = { "Emulator", &G.emu, emu_names, -1 }, [I_MACHINE] = { "Machine", NULL, NULL, -1 },
    [I_VDP] = { "Video chip", &G.vdp, vdp_names, 0 }, [I_V9990] = { "V9990 (GFX9000)", &G.v9990, offon, 1 },
    [I_MAPPER] = { "RAM mapper", &G.mapper, mapper_names, -1 }, [I_SLOT33] = { "Mapper in slot 3-3", &G.slot33, offon, 0 },
    [I_SCC] = { "SCC cartridge", &G.scc, scc_names, -1 }, [I_FMPAC] = { "FM-PAC (MSX-MUSIC)", &G.fmpac, offon, -1 },
    [I_MSXAUDIO] = { "MSX-AUDIO", &G.msxaudio, offon, -1 }, [I_MOON] = { "Moonsound", &G.moonsound, offon, -1 },
    [I_HD] = { "Hard disk (IDE)", NULL, NULL, -1 }, [I_DISKA] = { "Floppy A", NULL, NULL, -1 },
    [I_NET] = { "Network (UNAPI)", &G.network, offon, 1 }, [I_SPRITES] = { "Sprites a line", &G.sprites, sprite_names, -1 },
    [I_SCAN] = { "Scanlines", &G.scanlines, offon, -1 }, [I_RATIO] = { "Monitor ratio", &G.ratio, ratio_names, -1 },
    [I_FREQ] = { "Frequency", &G.freq, freq_names, 0 }, [I_FULL] = { "Full screen", &G.full, offon, -1 }, [I_MOUSE] = { "Mouse", &G.mouse, mouse_names, -1 },
    [I_WINKEYS] = { "MSX keys: Windows", &G.winkeys, offon, -1 }, [I_SCREEN] = { "Screen", &G.screen, screen_names, -1 },
    [I_WIDTH] = { "BASIC width", &G.width, width_names, 0 }, [I_CLICK] = { "Key click", &G.click, click_names, 0 },
    [I_KEYB] = { "Keyboard", NULL, NULL, -1 } };

static int visible[I_N], n_visible;
static void make_visible(void)
{
    n_visible = 0;
    for (int i = 0; i < I_N; i++)
    {
        if (i == I_RESET && !playing) continue;
        if (items[i].emu >= 0 && items[i].emu != G.emu) continue;
        visible[n_visible++] = i;
    }
}

static const char *keyboard_text(void)
{
    static const char *const kb[] = { "Japanese", "international", "French", "UK", "German (DIN)" };
    static char t[64];
    unsigned k = msx_id[1] & 15;
    if (!console_mode) return "(the MSX's)";
    snprintf(t, sizeof t, "this MSX: %s", k < 5 ? kb[k] : "other");
    return t;
}

static void value_text(int i, char *t, size_t n)
{
    t[0] = 0;
    if (items[i].val) { u_copy(t, n, items[i].names[*items[i].val]); return; }
    switch (i)
    {
    case I_GAME: u_copy(t, n, G.game[0] ? G.game : "None (BASIC)"); break;
    case I_CART2: u_copy(t, n, G.cart2[0] ? G.cart2 : "(none)"); break;
    case I_MACHINE: if (G.machine[0]) u_copy(t, n, G.machine); else { default_machine(t, n); if (!t[0]) u_copy(t, n, "(none there)"); } break;
    case I_HD: u_copy(t, n, G.hd[0] ? G.hd : "(none)"); break;
    case I_DISKA: u_copy(t, n, G.diska[0] ? G.diska : "(none)"); break;
    case I_KEYB: u_copy(t, n, keyboard_text()); break;
    }
}

static void draw_menu(void)
{
    for (int i = 0; i < MW * MH; i++) fb[i] = C_BG;
    fill_row(0, C_BAR);
    put_str(1, 0, "PICOVERSE GAME LINK", C_HEAD, C_BAR, 22);
    put_str(26, 0, emu_names[G.emu], C_TEXT, C_BAR, 13);
    if (page == P_MAIN)
    {
        make_visible();
        if (sel[P_MAIN] >= n_visible) sel[P_MAIN] = n_visible - 1;
        // (more than fit: the list scrolls with the one chosen)
        const int ROWS = 24;
        if (sel[P_MAIN] < top[P_MAIN]) top[P_MAIN] = sel[P_MAIN];
        if (sel[P_MAIN] >= top[P_MAIN] + ROWS) top[P_MAIN] = sel[P_MAIN] - ROWS + 1;
        if (top[P_MAIN] > n_visible - ROWS) top[P_MAIN] = n_visible > ROWS ? n_visible - ROWS : 0;
        if (top[P_MAIN] < 0) top[P_MAIN] = 0;
        for (int r = top[P_MAIN]; r < n_visible && r < top[P_MAIN] + ROWS; r++)
        {
            int i = visible[r];
            bool s = r == sel[P_MAIN];
            uint32_t bg = s ? C_SEL : C_BG, fg = s ? C_SELTX : C_TEXT;
            int cy = 2 + r - top[P_MAIN];
            for (int x = 0; x < 40; x++) put_ch(x, cy, ' ', fg, bg);
            if (i == I_START)
            {
                put_str(1, cy, playing ? "> Back to the game" : "> Start", s ? C_SELTX : C_HEAD, bg, 38);
                continue;
            }
            put_str(1, cy, items[i].label, fg, bg, 19);
            char v[1100];
            value_text(i, v, sizeof v);
            if (i == I_GAME || i == I_CART2 || i == I_HD || i == I_DISKA || i == I_MACHINE)
            {
                const char *b = base_name(v);
                put_str(20, cy, b, s ? C_SELTX : C_DIM, bg, 19);
            }
            else put_str(20, cy, v, s ? C_SELTX : C_DIM, bg, 19);
        }
        if (top[P_MAIN]) put_str(39, 2, "^", C_HEAD, C_BG, 1);
        if (top[P_MAIN] + ROWS < n_visible) put_str(39, 2 + ROWS - 1, "v", C_HEAD, C_BG, 1);
        put_str(0, 27, " Up/Down choose  Left/Right change", C_DIM, C_BG, 40);
        put_str(0, 28, " Enter select  SELECT+STOP (F12): menu", C_DIM, C_BG, 40);
    }
    else
    {
        static const char *const head[] = { "", "THE GAME (CARTRIDGE 1)", "THE MACHINES", "THE HARD DISK", "FLOPPY A", "CARTRIDGE 2" };
        put_str(1, 1, head[page], C_HEAD, C_BG, 38);
        if (page != P_MACHINES)
        {
            const char *d = page_drives ? "The PC's drives" : page_dir[page];
            size_t dl = strlen(d);
            put_str(1, 2, dl > 38 ? d + dl - 38 : d, C_DIM, C_BG, 38);
        }
        int s = sel[page], t = top[page];
        if (s < t) t = s;
        if (s >= t + 24) t = s - 23;
        top[page] = t;
        if (!L.n) put_str(1, 3, "(none: see the system files)", C_DIM, C_BG, 38);
        for (int r = 0; r < 24 && t + r < L.n; r++)
        {
            bool on = t + r == s;
            uint32_t bg = on ? C_SEL : C_BG;
            for (int x = 0; x < 40; x++) put_ch(x, 3 + r, ' ', C_TEXT, bg);
            const char *v = L.v[t + r];
            char shown_v[1100];
            if (page != P_MACHINES && v[0] == E_DIR) snprintf(shown_v, sizeof shown_v, "[%s]", v + 1);
            else u_copy(shown_v, sizeof shown_v, page != P_MACHINES ? v + 1 : v);
            put_str(1, 3 + r, shown_v, on ? C_SELTX : (page != P_MACHINES && v[0] != E_FILE ? C_HEAD : C_TEXT), bg, 38);
        }
        put_str(0, 28, " Enter select   ESC back", C_DIM, C_BG, 40);
    }
    fill_row(29, C_BAR);
    put_str(1, 29, status, C_TEXT, C_BAR, 38);
}

// ---------------------------------------------------------------- blueMSX's machine
static void write_cmos(const char *save)
{
    if (!G.width && !G.click) return;
    char p[1300];
    snprintf(p, sizeof p, "%s%c%s.cmos", save, '/', LINK_MACHINE);
#ifdef _WIN32
    for (char *c = p; *c; c++) if (*c == '/') *c = '\\';
#endif
    uint8_t r[52];
    memset(r, 0, sizeof r);
    size_t n;
    char *old = sys_read_file(p, &n);
    if (old && n >= sizeof r) memcpy(r, old, sizeof r);
    free(old);
    uint8_t *b2 = r + 2 * 13;                  // block 2: the MSX2's settings
    if (b2[0] != 0x0A)
    {
        // (not set yet: the MSX2 BIOS's defaults; COLOR 15,4,4, the key click and the function keys on)
        static const uint8_t def[13] = { 0x0A, 0, 0, 0, 7, 2, 15, 4, 4, 0x0C, 0, 0, 0 };
        memcpy(b2, def, 13);
    }
    if (G.width) { int w = G.width == 2 ? 80 : 40; b2[4] = (uint8_t)(w & 15); b2[5] = (uint8_t)(w >> 4); }
    if (G.click == 1) b2[9] |= 4;
    if (G.click == 2) b2[9] &= (uint8_t)~4;
    sys_write_file(p, r, sizeof r);
}

static bool has_ci(const char *h, const char *n)
{
    size_t k = strlen(n);
    for (; *h; h++)
    {
        size_t i = 0;
        while (i < k && h[i] && (h[i] | 32) == (n[i] | 32)) i++;
        if (i == k) return true;
    }
    return false;
}

static bool shared_rom(const char *sysd, const char *const *names, char *out, size_t n)
{
    char d[1200];
    u_join(d, sizeof d, sysd, "Machines/Shared Roms");
    sys_dirent *e;
    int c;
    if (!sys_list_dir(d, &e, &c)) return false;
    bool ok = false;
    for (int i = 0; i < c && !ok; i++)
        for (int k = 0; names[k] && !ok; k++)
            if (has_ci(e[i].name, names[k])) { snprintf(out, n, "Machines/Shared Roms/%s", e[i].name); ok = true; }
    sys_free_dir(e, c);
    return ok;
}

typedef struct { int slot, sub, start, pages, type; char file[400]; } sline_t;
static bool scc_in_slot2;                   // (compose: SCC is in slot 2, not blueMSX's extra cartridge)

static bool compose(const char *sysd, char *note, size_t note_n)
{
    note[0] = 0;
    scc_in_slot2 = false;
    char d[1200], md0[1300], src[1400];
    u_join(d, sizeof d, sysd, "Machines");
    u_join(md0, sizeof md0, d, G.machine);
    u_join(src, sizeof src, md0, "config.ini");
    size_t n;
    char *t = sys_read_file(src, &n);
    if (!t) { snprintf(note, note_n, "No machine %s", G.machine); return false; }
    sline_t sl[64];
    int ns = 0;
    char head[8192];
    size_t hk = 0;
    bool in_slots = false, has_music = false, slot2_exp = false;
    char video[32] = "", slotb[64] = "";
    for (char *l = strtok(t, "\r\n"); l; l = strtok(NULL, "\r\n"))
    {
        if (l[0] == '[') in_slots = !strcmp(l, "[Slots]");
        if (in_slots && l[0] >= '0' && l[0] <= '3' && ns < 64)
        {
            sline_t *s = &sl[ns];
            char f[400] = "";
            if (sscanf(l, "%d %d %d %d %d \"%399[^\"]\"", &s->slot, &s->sub, &s->start, &s->pages, &s->type, f) >= 5)
            {
                u_copy(s->file, sizeof s->file, f);
                if (s->type == 78 || s->type == 16) has_music = true;
                ns++;
            }
            continue;
        }
        if (in_slots && l[0] == '[') { }
        if (!strncmp(l, "version=", 8)) { u_copy(video, sizeof video, l + 8); continue; }
        if (!strncmp(l, "vram size=", 10)) continue;
        if (!strncmp(l, "slot 3=", 7)) continue;
        if (!strncmp(l, "slot 2=", 7)) { slot2_exp = l[7] == '1'; continue; }
        if (!strncmp(l, "slot B=", 7)) { u_copy(slotb, sizeof slotb, l); continue; }
        if (!strcmp(l, "[Slots]")) continue;
        if (!strcmp(l, "[Video]"))
        {
            const char *v = G.vdp == 1 ? "TMS9918" : G.vdp == 2 ? "V9938" : G.vdp == 3 ? "V9958" : NULL;
            if (!v) v = video[0] ? video : NULL;
            hk += (size_t)snprintf(head + hk, sizeof head - hk, "[Video]\r\nversion=%s\r\nvram size=%s\r\n",
                                   G.vdp == 1 ? "TMS9918" : G.vdp == 2 ? "V9938" : G.vdp == 3 ? "V9958" : "@V@",
                                   G.vdp == 1 ? "16kB" : G.vdp ? "128kB" : "@R@");
            continue;
        }
        if (!strcmp(l, "[Subslotted Slots]")) { hk += (size_t)snprintf(head + hk, sizeof head - hk, "[Subslotted Slots]\r\nslot 3=1\r\n@S2@"); continue; }
        if (!strcmp(l, "[External Slots]")) { hk += (size_t)snprintf(head + hk, sizeof head - hk, "[External Slots]\r\n@SB@"); continue; }
        hk += (size_t)snprintf(head + hk, sizeof head - hk, "%s\r\n", l);
    }
    free(t);
    // (the machine's own video chip and VRAM, when it is kept)
    char vram[16] = "128kB";
    if (!strncmp(video, "TMS", 3)) u_copy(vram, sizeof vram, "16kB");

    // the RAM: the machine's mapper or RAM (its place), resized and / or moved to 3-3
    int ram = -1;
    for (int i = 0; i < ns; i++) if (sl[i].type == 22 || sl[i].type == 23) { ram = i; if (sl[i].type == 22) break; }
    if (ram >= 0 && (G.mapper || G.slot33))
    {
        if (G.mapper) { sl[ram].type = 22; sl[ram].pages = mapper_pages[G.mapper]; }
        if (G.slot33 && !(sl[ram].slot == 3 && sl[ram].sub == 3))
        {
            // (what was in 3-3 goes elsewhere if there is room, below)
            for (int i = 0; i < ns; i++) if (i != ram && sl[i].slot == 3 && sl[i].sub == 3) sl[i].slot = -3;
            sl[ram].slot = 3;
            sl[ram].sub = 3;
            sl[ram].start = 0;
        }
        // (other RAM in the same pages of other slots: gone, the mapper is the RAM)
        for (int i = 0; i < ns; i++) if (i != ram && (sl[i].type == 22 || sl[i].type == 23)) sl[i].slot = -1;
    }
    bool used[4] = { false, false, false, false };
    for (int i = 0; i < ns; i++) if (sl[i].slot == 3 && sl[i].type != 34 && sl[i].type != 84) used[sl[i].sub & 3] = true;
    // (in a slot 3 that was not expanded, all of it was sub-slot 0)
    for (int i = 0; i < ns; i++)
        if (sl[i].slot == -3)
        {
            int f = -1;
            for (int s = 1; s < 4; s++) if (!used[s]) { f = s; break; }
            if (f < 0) { sl[i].slot = -1; continue; }
            sl[i].slot = 3; sl[i].sub = f; used[f] = true;
        }
    char extra[2048];
    size_t ek = 0;
    char miss[200] = "";
    // the extra cartridges (FM-PAC, Sunrise IDE, SCC) in cartridge slot B made expanded, as in a slot
    // expander there (a real machine's slot 3 is often full); its sub-slots the machine does not use
    char fm_rom[400] = "", ide_rom[400] = "";
    int fm_type = 16;
    if (G.fmpac && !has_music)
    {
        static const char *const fm[] = { "FMPAC", NULL };
        if (!shared_rom(sysd, fm, fm_rom, sizeof fm_rom))
        {
            // C-BIOS's MSX-MUSIC (free), from a C-BIOS machine
            char p[1300];
            snprintf(p, sizeof p, "%s/Machines/MSX2+ - C-BIOS/cbios_music.rom", sysd);
            if (sys_file_exists(p)) { u_copy(fm_rom, sizeof fm_rom, "Machines/MSX2+ - C-BIOS/cbios_music.rom"); fm_type = 78; }
            else snprintf(miss + strlen(miss), sizeof miss - strlen(miss), " FM: no ROM");
        }
    }
    if (G.hd[0])
    {
        static const char *const ide[] = { "SUNRISE", "NEXTOR", NULL };
        if (!shared_rom(sysd, ide, ide_rom, sizeof ide_rom))
            snprintf(miss + strlen(miss), sizeof miss - strlen(miss), " IDE: no SUNRISEIDE.rom (Nextor) in Shared Roms");
    }
    bool use2 = fm_rom[0] || ide_rom[0];
    // (the SCC is blueMSX's extra cartridge, in slot B: with a cartridge 2 there it is left out. As a slot
    // line of its own, without a ROM, it stops blueMSX's machine)
    if (G.scc && G.cart2[0]) snprintf(miss + strlen(miss), sizeof miss - strlen(miss), " SCC: cartridge 2 is in its slot");
    bool used2[4] = { false, false, false, true };     // (2-3: cartridge slot B)
    for (int i = 0; i < ns; i++) if (sl[i].slot == 2 && sl[i].type != 34 && sl[i].type != 84) used2[sl[i].sub & 3] = true;
    if (use2 && !slot2_exp && (used2[0] || used2[1] || used2[2])) use2 = false;   // (slot 2 holds something itself)
    int scc_sub = -1;
#define FREE2(var) int var = -1; for (int s_ = 0; s_ < 4; s_++) if (!used2[s_]) { var = s_; used2[s_] = true; break; }
    if (use2)
    {
        if (fm_rom[0])
        {
            FREE2(s);
            if (s < 0) snprintf(miss + strlen(miss), sizeof miss - strlen(miss), " FM: no slot");
            else ek += (size_t)snprintf(extra + ek, sizeof extra - ek, "2 %d 2 2 %d \"%s\" \"\"\r\n", s, fm_type, fm_rom);
        }
        if (ide_rom[0])
        {
            FREE2(s);
            if (s < 0) snprintf(miss + strlen(miss), sizeof miss - strlen(miss), " IDE: no slot");
            else ek += (size_t)snprintf(extra + ek, sizeof extra - ek, "2 %d 0 8 96 \"%s\" \"\"\r\n", s, ide_rom);
        }
        if (G.scc)
        {
            // (SCC: in cartridge slot B, 2-3, as blueMSX's extra cartridge)
            int s = -1;
            scc_sub = s;
            if (s >= 0) ek += (size_t)snprintf(extra + ek, sizeof extra - ek, "2 %d 2 4 %d \"\" \"\"\r\n", s, G.scc == 2 ? 56 : 55);
        }
    }
    else if (fm_rom[0] || ide_rom[0])
        snprintf(miss + strlen(miss), sizeof miss - strlen(miss), " FM/IDE: slot 2 is the machine's");
    scc_in_slot2 = scc_sub >= 0;
    if (G.msxaudio) ek += (size_t)snprintf(extra + ek, sizeof extra - ek, "0 0 0 0 80 \"\" \"\"\r\n");
    if (G.moonsound)
    {
        char rom[400];
        static const char *const ms[] = { "MOONSOUND", "YRW801", NULL };
        if (shared_rom(sysd, ms, rom, sizeof rom)) ek += (size_t)snprintf(extra + ek, sizeof extra - ek, "0 0 0 0 79 \"%s\" \"\"\r\n", rom);
        else snprintf(miss + strlen(miss), sizeof miss - strlen(miss), " Moonsound: no ROM");
    }
    char head2[8192];
    size_t h2 = 0;
    for (const char *p = head; *p && h2 < sizeof head2 - 32; )
    {
        if (!strncmp(p, "@S2@", 4)) { h2 += (size_t)snprintf(head2 + h2, sizeof head2 - h2, "slot 2=%d\r\n", use2 || slot2_exp ? 1 : 0); p += 4; }
        else if (!strncmp(p, "@SB@", 4))
        {
            // (blueMSX needs a cartridge slot B: with slot 2 expanded, its sub-slot 3, as a slot expander's)
            if (use2) h2 += (size_t)snprintf(head2 + h2, sizeof head2 - h2, "slot B=2 3\r\n");
            else if (slotb[0]) h2 += (size_t)snprintf(head2 + h2, sizeof head2 - h2, "%s\r\n", slotb);
            p += 4;
        }
        else if (!strncmp(p, "@V@", 3)) { h2 += (size_t)snprintf(head2 + h2, sizeof head2 - h2, "%s", video[0] ? video : "V9938"); p += 3; }
        else if (!strncmp(p, "@R@", 3)) { h2 += (size_t)snprintf(head2 + h2, sizeof head2 - h2, "%s", vram); p += 3; }
        else head2[h2++] = *p++;
    }
    head2[h2] = 0;
    // the machine
    char out[16384];
    size_t ok = 0;
    ok += (size_t)snprintf(out + ok, sizeof out - ok, "%s[Slots]\r\n", head2);
    for (int i = 0; i < ns; i++)
        if (sl[i].slot >= 0)
            ok += (size_t)snprintf(out + ok, sizeof out - ok, "%d %d %d %d %d \"%s\" \"\"\r\n", sl[i].slot, sl[i].sub, sl[i].start, sl[i].pages, sl[i].type, sl[i].file);
    ok += (size_t)snprintf(out + ok, sizeof out - ok, "%s", extra);
    char md[1300], mf[1400];
    u_join(md, sizeof md, d, LINK_MACHINE);
    sys_mkdir(md);
    u_join(mf, sizeof mf, md, "config.ini");
    if (!sys_write_file(mf, out, ok)) { snprintf(note, note_n, "Cannot write %s", mf); return false; }
    if (miss[0]) snprintf(note, note_n, "Left out:%s", miss);
    return true;
}

// ---------------------------------------------------------------- openMSX
#ifdef _WIN32
static HANDLE ctl = INVALID_HANDLE_VALUE;
static bool ctl_up;
static char ctl_q[8192];
static size_t ctl_qn;
static unsigned ctl_count;
static bool ctl_make(char *name, size_t n)
{
    snprintf(name, n, "picoamp-game-%lu-%u", (unsigned long)GetCurrentProcessId(), ctl_count++);
    char full[96];
    snprintf(full, sizeof full, "\\\\.\\pipe\\%s", name);
    ctl = CreateNamedPipeA(full, PIPE_ACCESS_OUTBOUND, PIPE_TYPE_BYTE | PIPE_NOWAIT, 1, 8192, 0, 0, NULL);
    ctl_up = false;
    ctl_qn = 0;
    return ctl != INVALID_HANDLE_VALUE;
}
static bool ctl_ready(void)
{
    if (ctl_up) return true;
    if (ctl == INVALID_HANDLE_VALUE) return false;
    if (ConnectNamedPipe(ctl, NULL) || GetLastError() == ERROR_PIPE_CONNECTED)
    {
        DWORD mode = PIPE_READMODE_BYTE | PIPE_WAIT;
        SetNamedPipeHandleState(ctl, &mode, NULL, NULL);
        ctl_up = true;
        DWORD put;
        if (ctl_qn) WriteFile(ctl, ctl_q, (DWORD)ctl_qn, &put, NULL);
        ctl_qn = 0;
    }
    return ctl_up;
}
static bool ctl_write_raw(proc *p, const char *b, size_t n)
{
    (void)p;
    if (ctl_ready()) { DWORD put = 0; return WriteFile(ctl, b, (DWORD)n, &put, NULL) && put == n; }
    if (ctl_qn + n > sizeof ctl_q) return false;
    memcpy(ctl_q + ctl_qn, b, n);
    ctl_qn += n;
    return true;
}
static void ctl_close(void)
{
    if (ctl != INVALID_HANDLE_VALUE) { if (ctl_up) FlushFileBuffers(ctl); CloseHandle(ctl); }
    ctl = INVALID_HANDLE_VALUE;
    ctl_up = false;
}
#else
static bool ctl_write_raw(proc *p, const char *b, size_t n) { return p && proc_write(p, b, n); }
static void ctl_close(void) { }
#endif

static proc *omsx;
#ifdef _WIN32
static bool omsx_full_pending;
#endif
static int front_now, front_try;     // (which window is in front: see win_front)
static sys_thread *omsx_reader;
static uint8_t omsx_sent[11];
static char omsx_err[160], omsx_last[160];

// gamelink.log (PicoAmp's settings folder): openMSX's command and all it says, for when it will not start
static void omsx_log(const char *what, const char *line)
{
    char p[1100];
    u_join(p, sizeof p, sys_config_dir(), "gamelink.log");
    FILE *f = (FILE *)sys_fopen(p, "ab");
    if (!f) return;
    fprintf(f, "%s%s\r\n", what, line);
    fclose(f);
}

static int omsx_read(void *arg)
{
    proc *p = arg;
    char line[512];
    while (proc_line(p, line, sizeof line))
    {
        omsx_log("openMSX: ", line);
        if (line[0] && line[0] != '<')
        {
            lock();
            u_copy(omsx_last, sizeof omsx_last, line);
            unlock();
        }
        char *e = strstr(line, "result=\"nok\">");
        if (!e) continue;
        e += 13;
        char *end = strstr(e, "</reply>");
        if (end) *end = 0;
        lock();
        u_copy(omsx_err, sizeof omsx_err, e);
        unlock();
    }
    return 0;
}

static void omsx_cmd(const char *c)
{
    char b[300];
    int n = snprintf(b, sizeof b, "<command>%s</command>\n", c);
    omsx_log("sent: ", c);      // (the keys too: for when one comes out wrong)
    ctl_write_raw(omsx, b, (size_t)n);
}

static void omsx_stop(void)
{
    if (!omsx) return;
    omsx_cmd("exit");
    for (int i = 0; i < 40 && proc_running(omsx); i++) sys_sleep_ms(50);
    if (proc_running(omsx)) proc_kill(omsx);
    ctl_close();
    if (omsx_reader) { sys_thread_join(omsx_reader); omsx_reader = NULL; }
    proc_wait(omsx);
    omsx = NULL;
}

// an openMSX extension is there: share/extensions/NAME.xml in its own folder or the user's (Documents/openMSX)
static bool omsx_has_ext(const char *exe, const char *name)
{
    char d[1100], f[1300], x[128];
    snprintf(x, sizeof x, "extensions/%s.xml", name);
    u_copy(d, sizeof d, exe);
    parent(d);
    u_join(f, sizeof f, d, "share");
    u_join(d, sizeof d, f, x);
    if (sys_file_exists(d)) return true;
#ifdef _WIN32
    char docs[MAX_PATH];
    if (SUCCEEDED(SHGetFolderPathA(NULL, CSIDL_PERSONAL, NULL, 0, docs)))
    {
        u_join(f, sizeof f, docs, "openMSX/share");
        u_join(d, sizeof d, f, x);
        if (sys_file_exists(d)) return true;
    }
#else
    const char *h = getenv("HOME");
    if (h)
    {
        u_join(f, sizeof f, h, ".openMSX/share");
        u_join(d, sizeof d, f, x);
        if (sys_file_exists(d)) return true;
    }
#endif
    return false;
}

static bool omsx_start(const char *game, char *why, size_t wn)
{
    char miss[200] = "";
    char exe[1024];
    if (!find_openmsx(exe, sizeof exe)) { u_copy(why, wn, "No openMSX found (openmsx in picoamp.ini)"); return false; }
    const char *argv[48];
    int k = 0;
    argv[k++] = exe;
    argv[k++] = "-control";
#ifdef _WIN32
    char pipe_arg[80], pipe_name[64];
    if (!ctl_make(pipe_name, sizeof pipe_name)) { u_copy(why, wn, "No pipe for openMSX"); return false; }
    snprintf(pipe_arg, sizeof pipe_arg, "pipe:%s", pipe_name);
    argv[k++] = pipe_arg;
#else
    argv[k++] = "stdio";
#endif
    if (G.machine[0]) { argv[k++] = "-machine"; argv[k++] = G.machine; }
    static const char *const ram_ext[] = { NULL, "ram512k", "ram512k", "ram512k", "ram1mb", "ram2mb", "ram4mb" };
    const char *want[10];
    int w = 0;
    if (G.mapper) want[w++] = ram_ext[G.mapper];
    if (G.scc) want[w++] = G.scc == 2 ? "scc+" : "scc";
    if (G.fmpac) want[w++] = "fmpac";
    if (G.msxaudio) want[w++] = "audio";
    if (G.moonsound) want[w++] = "moonsound";
    if (G.v9990) want[w++] = "gfx9000";
    if (G.network) want[w++] = "unapinet";
    if (G.hd[0]) want[w++] = "ide";
    // (an extension openMSX does not have would stop it at once: those are left out, and said)
    bool ide = false;
    for (int i = 0; i < w; i++)
    {
        if (!omsx_has_ext(exe, want[i]))
        {
            snprintf(miss + strlen(miss), sizeof miss - strlen(miss), " %s", want[i]);
            continue;
        }
        argv[k++] = "-ext";
        argv[k++] = want[i];
        if (!strcmp(want[i], "ide")) ide = true;
    }
    char hd[1300], da[1300];
    if (ide) { file_path(hd, sizeof hd, G.hd); argv[k++] = "-hda"; argv[k++] = hd; }
    if (G.diska[0]) { file_path(da, sizeof da, G.diska); argv[k++] = "-diska"; argv[k++] = da; }
    char c2[1300];
    if (G.cart2[0]) { file_path(c2, sizeof c2, G.cart2); argv[k++] = "-cartb"; argv[k++] = c2; }
    if (game && game[0]) argv[k++] = game;      // (openMSX knows a ROM, a disk or a tape by itself)
    argv[k] = NULL;
    omsx_err[0] = omsx_last[0] = 0;
    {
        char cl[4096] = "";
        size_t ck = 0;
        for (int i = 0; argv[i] && ck < sizeof cl - 8; i++) ck += (size_t)snprintf(cl + ck, sizeof cl - ck, "%s\"%s\"", i ? " " : "", argv[i]);
        omsx_log("start: ", cl);
    }
    omsx = proc_start_in(argv, true);
    if (!omsx) { ctl_close(); u_copy(why, wn, "openMSX would not start"); return false; }
    omsx_reader = sys_thread_start(omsx_read, omsx);
    ctl_write_raw(omsx, "<openmsx-control>\n", 18);
    // (under -control openMSX opens no window and leaves the MSX off, as for Catapult: both are ours to do)
    omsx_cmd("set renderer SDLGL-PP");               // (its window; the answer goes in gamelink.log)
    omsx_cmd("if {[set renderer] eq {none}} {set renderer SDL}");
    omsx_cmd("set renderer");
#ifdef _WIN32
    omsx_full_pending = G.full && G.screen;     // (then once its window is on that screen: win_front)
    if (G.full && !G.screen) omsx_cmd("set fullscreen on");
#else
    if (G.full) omsx_cmd("set fullscreen on");
#endif
    if (G.sprites) omsx_cmd("set limitsprites off");
    if (G.scanlines) omsx_cmd("set scanline 30");
    // (a mouse: openMSX's own, the PC's mouse in its window; the MSX's mouse cannot reach it)
    {
        lock();
        uint8_t mice = msx_mice;
        unlock();
        int port = G.mouse == 1 ? 1 : G.mouse == 2 ? 2 : G.mouse == 3 ? 0 : (mice & 1) ? 1 : (mice & 2) ? 2 : 0;
        if (port) omsx_cmd(port == 1 ? "plug joyporta mouse" : "plug joyportb mouse");
    }
    omsx_cmd("set power on");
    memset(omsx_sent, 0xFF, sizeof omsx_sent);
    if (miss[0]) snprintf(why, wn, "openMSX has no:%s (left out)", miss);
    return true;
}

// openMSX's keys: the rows that changed; its joystick has no command: the cursor keys, space, M
static void omsx_input(const uint8_t *r, uint8_t ja)
{
    uint8_t want[11];
    memcpy(want, r, 11);
    if (!(ja & 0x01)) want[8] &= (uint8_t)~0x20;
    if (!(ja & 0x02)) want[8] &= (uint8_t)~0x40;
    if (!(ja & 0x04)) want[8] &= (uint8_t)~0x10;
    if (!(ja & 0x08)) want[8] &= (uint8_t)~0x80;
    if (!(ja & 0x10)) want[8] &= (uint8_t)~0x01;
    if (!(ja & 0x20)) want[4] &= (uint8_t)~0x04;
    char c[64];
    for (int i = 0; i < 11; i++)
    {
        uint8_t down = (uint8_t)(omsx_sent[i] & ~want[i]), up = (uint8_t)(~omsx_sent[i] & want[i]);
        if (down) { snprintf(c, sizeof c, "keymatrixdown %d 0x%02X", i, down); omsx_cmd(c); }
        if (up) { snprintf(c, sizeof c, "keymatrixup %d 0x%02X", i, up); omsx_cmd(c); }
        omsx_sent[i] = want[i];
    }
}

// ---------------------------------------------------------------- starting and stopping
static void stop_game(void)
{
    rh_close();
    omsx_stop();
    playing = 0;
}

static char empty_rom[1300];
static const char *no_game(void)
{
    // (no game: an empty cartridge, the MSX starts BASIC, or boots from its disks)
    u_join(empty_rom, sizeof empty_rom, sys_config_dir(), "nothing.rom");
    if (!sys_file_exists(empty_rom))
    {
        static uint8_t ff[16384];
        memset(ff, 0xFF, sizeof ff);
        sys_write_file(empty_rom, ff, sizeof ff);
    }
    return empty_rom;
}

static bool start_game(const char *game_path, bool use_settings, char *why, size_t wn)
{
    stop_game();
    why[0] = 0;
    if (use_settings && G.emu == 1)
    {
        if (!omsx_start(game_path, why, wn)) return false;
        playing = 2;
        u_copy(play_name, sizeof play_name, game_path && game_path[0] ? base_name(game_path) : "openMSX");
        return true;
    }
    char core[1024], sysd[1100];
    if (!console_core(core, sizeof core, sysd, sizeof sysd)) { snprintf(why, wn, "No emulator core: %s", CORE_FILE); return false; }
    char save[1100], note[200] = "";
    u_join(save, sizeof save, sys_config_dir(), "Game saves");
    sys_mkdir(save);
    rh_var_t v[16];
    int k = 0;
    char hd[1300], da[1300];
    const char *machine = "Auto";
    if (use_settings)
    {
        list_t m = { 0 };
        if (!G.machine[0]) default_machine(G.machine, sizeof G.machine);
        if (!compose(sysd, note, sizeof note)) { u_copy(why, wn, note); return false; }
        machine = LINK_MACHINE;
        write_cmos(save);
        char c2[1300];
        if (G.cart2[0]) { file_path(c2, sizeof c2, G.cart2); v[k].key = "bluemsx_additional_cart"; v[k++].value = c2; }
        else if (G.scc && !scc_in_slot2) { v[k].key = "bluemsx_additional_cart"; v[k++].value = G.scc == 2 ? "sccplus" : "scc"; }
        v[k].key = "bluemsx_nospritelimits"; v[k++].value = G.sprites ? "ON" : "OFF";
        v[k].key = "bluemsx_vdp_synctype"; v[k++].value = G.freq == 1 ? "50Hz" : G.freq == 2 ? "60Hz" : "Auto";
        if (G.hd[0]) { file_path(hd, sizeof hd, G.hd); v[k].key = "bluemsx_picoamp_hd"; v[k++].value = hd; }
        if (G.diska[0]) { file_path(da, sizeof da, G.diska); v[k].key = "bluemsx_picoamp_diska"; v[k++].value = da; }
    }
    else
    {
        // (the K page: game_machine, else MSX2+ with C-BIOS if there)
        char m[1300];
        u_join(m, sizeof m, sysd, "Machines/MSX2+ - C-BIOS");
        machine = cfg.game_machine[0] ? cfg.game_machine : sys_is_dir(m) ? "MSX2+ - C-BIOS" : "Auto";
    }
    v[k].key = "bluemsx_msxtype"; v[k++].value = machine;
    v[k].key = NULL;
    retro_start_t s = { core, sysd, save, game_path && game_path[0] ? game_path : no_game(), v, getenv("PICOAMP_GAME_NOAUDIO") != NULL };
    if (!rh_open(&s, why, wn)) return false;
    playing = 1;
    u_copy(play_name, sizeof play_name, game_path && game_path[0] ? base_name(game_path) : "BASIC");
    if (note[0]) u_copy(why, wn, note);
    return true;
}

// ---------------------------------------------------------------- the menu's keys
static char *page_value(int p)
{
    return p == P_GAMES ? G.game : p == P_HD ? G.hd : p == P_DISK ? G.diska : p == P_CART2 ? G.cart2 : p == P_MACHINES ? G.machine : NULL;
}
static int page_kind(int p) { return p == P_HD ? F_HD : p == P_DISK ? F_DISK : F_GAME; }

// the page's list again (a file page: its folder), on what is chosen now
static void relist(int p)
{
    list_free(&L);
    const char *now = page_value(p);
    char cur[1100] = "";
    if (p == P_MACHINES) list_machines(&L);
    else
    {
        list_files(&L, page_kind(p), page_dir[p], page_drives);
        if (now && now[0]) { file_path(cur, sizeof cur, now); now = base_name(cur); }
    }
    sel[p] = 0;
    for (int i = 0; i < L.n; i++)
    {
        const char *v = p == P_MACHINES ? L.v[i] : L.v[i] + 1;
        if (now && now[0] && !strcmp(v, now) && (p == P_MACHINES || L.v[i][0] == E_FILE)) sel[p] = i;
    }
}

// the MSX's file list, as relist (its own folder and list)
static void k_relist(void)
{
    list_free(&KL);
    if (k_page == P_MACHINES) list_machines(&KL); else list_files(&KL, page_kind(k_page), k_dir, k_drives);
}
static int k_page_of(int id)
{
    return id == I_GAME ? P_GAMES : id == I_CART2 ? P_CART2 : id == I_HD ? P_HD : id == I_DISKA ? P_DISK : id == I_MACHINE ? P_MACHINES : -1;
}

static void open_page(int p)
{
    page = p;
    page_drives = false;
    if (p != P_MACHINES)
    {
        // (the folder of what is chosen now, else the one shown last, else the games folder)
        const char *now = page_value(p);
        char f[1100];
        if (now[0]) { file_path(f, sizeof f, now); parent(f); if (sys_is_dir(f)) u_copy(page_dir[p], sizeof page_dir[p], f); }
        if (!page_dir[p][0] || !sys_is_dir(page_dir[p])) u_copy(page_dir[p], sizeof page_dir[p], console_games_dir());
    }
    relist(p);
}

// PVA_GQ_KMENU's answer: u8 the act asked (so the MSX knows its answer), u8 flags (bit 0: a game runs,
// bit 1: the menu is open), u8 the item of the window's bar, u8 its count of the window's keys, u8 count,
// then each item the menu shows now
// (u8 its number, I_xxx; its value, 0-terminated, a file's name only). The MSX has the labels.
static size_t k_items(uint8_t *out, size_t cap)
{
    size_t k = 0;
    out[k++] = (uint8_t)((playing ? 1 : 0) | (menu_open || !playing ? 2 : 0));
    {
        // the window's bar: its item
        int vis[I_N], nv = 0;
        for (int i = 0; i < I_N; i++)
        {
            if (i == I_RESET && !playing) continue;
            if (items[i].emu >= 0 && items[i].emu != G.emu) continue;
            vis[nv++] = i;
        }
        int s = sel[P_MAIN];
        out[k++] = (uint8_t)(s >= 0 && s < nv ? vis[s] : 0);
        out[k++] = k_pcver;
    }
    size_t nat = k++;
    uint8_t n = 0;
    for (int i = 0; i < I_N; i++)
    {
        if (i == I_RESET && !playing) continue;
        if (items[i].emu >= 0 && items[i].emu != G.emu) continue;
        char t[1100];
        value_text(i, t, sizeof t);
        if (i == I_GAME || i == I_CART2 || i == I_HD || i == I_DISKA)
        {
            const char *b = base_name(t);
            memmove(t, b, strlen(b) + 1);
        }
        t[24] = 0;
        size_t l = strlen(t);
        if (k + l + 2 > cap) break;
        out[k++] = (uint8_t)i;
        memcpy(out + k, t, l + 1);
        k += l + 1;
        n++;
    }
    out[nat] = n;
    return k;
}

// PVA_GQ_KMENU: act 0 the menu (the game waits), 1 change item id (arg 1 the next value, 255 the one
// before), 2 Enter on item id (Start / Back to the game / Reset), 3 back to PicoAmp (the game goes on),
// 4 the MSX's cursor is on item id (the window's bar follows), 5 only the values (now and then: what the
// window changed, the MSX shows too)
size_t console_kmenu(uint8_t act, uint8_t id, uint8_t arg, uint8_t *out, size_t cap)
{
    lock();
    msx_kpage = act != 3;
    if (act == 0) { kreq_open = 1; kreq_sel = 0; }
    if (act == 2 && id == I_START && playing) kreq_open = 0;
    if (act == 1 && id < I_N && items[id].val)
    {
        int n = 0;
        while (items[id].names[n]) n++;
        int v = *items[id].val + (arg == 1 ? 1 : -1);
        if (v < 0) v = n - 1;
        if (v >= n) v = 0;
        *items[id].val = v;
        if (id == I_EMU) G.machine[0] = 0;
        settings_save();
    }
    if (act == 2) kreq_do = id;
    if (act == 3) kreq_leave = true;
    if (act == 4) kreq_sel = id;
    out[0] = act;
    size_t k = 1 + k_items(out + 1, cap - 1);
    unlock();
    return k;
}

// PVA_GQ_KFILES: act 0 open item id's list (at the one chosen), 1 its entries from index, 2 choose entry
// index (a folder: its list; a file, none, a machine: chosen). Answer: u8 1 chosen (then nothing more),
// else 0, u16 entries, u16 the one chosen, u16 the first sent, u8 count, the folder (0-terminated, its
// end), the entries as shown (0-terminated each: [a folder]), at most 16
size_t console_kfiles(uint8_t act, uint8_t id, unsigned index, uint8_t *out, size_t cap)
{
    lock();
    size_t k = 0;
    int selected = 0;
    if (act == 0)
    {
        k_page = k_page_of(id);
        if (k_page < 0) { unlock(); out[0] = 1; return 1; }
        k_drives = false;
        if (k_page != P_MACHINES)
        {
            const char *now = page_value(k_page);
            char f[1100];
            k_dir[0] = 0;
            if (now[0]) { file_path(f, sizeof f, now); parent(f); if (sys_is_dir(f)) u_copy(k_dir, sizeof k_dir, f); }
            if (!k_dir[0] || !sys_is_dir(k_dir)) u_copy(k_dir, sizeof k_dir, console_games_dir());
        }
        k_relist();
        const char *now = page_value(k_page);
        char cur[1100] = "";
        if (now && now[0] && k_page != P_MACHINES) { file_path(cur, sizeof cur, now); now = base_name(cur); }
        for (int i = 0; i < KL.n; i++)
        {
            const char *v = k_page == P_MACHINES ? KL.v[i] : KL.v[i] + 1;
            if (now && now[0] && !strcmp(v, now) && (k_page == P_MACHINES || KL.v[i][0] == E_FILE)) selected = i;
        }
        index = (unsigned)(selected / 16 * 16);
    }
    if (act == 2)
    {
        if (index >= (unsigned)KL.n) { unlock(); out[0] = 1; return 1; }
        const char *v = KL.v[index];
        bool chosen = true;
        char t[1100];
        if (k_page == P_MACHINES) u_copy(G.machine, sizeof G.machine, v);
        else switch (v[0])
        {
        case E_DRIVES: k_drives = true; chosen = false; break;
        case E_DRIVE: k_drives = false; u_copy(k_dir, sizeof k_dir, v + 1); chosen = false; break;
        case E_UP:
            parent(k_dir);
            if (strlen(k_dir) == 2 && k_dir[1] == ':') u_copy(k_dir + 2, 2, "\\");
            if (!k_dir[0]) u_copy(k_dir, sizeof k_dir, "/");
            chosen = false;
            break;
        case E_DIR: u_join(t, sizeof t, k_dir, v + 1); u_copy(k_dir, sizeof k_dir, t); chosen = false; break;
        case E_NONE: page_value(k_page)[0] = 0; break;
        default: u_join(t, sizeof t, k_dir, v + 1); u_copy(page_value(k_page), sizeof G.game, t); break;
        }
        if (chosen) { settings_save(); unlock(); out[0] = 1; return 1; }
        k_relist();
        index = 0;
    }
    out[k++] = 0;
    out[k++] = (uint8_t)KL.n; out[k++] = (uint8_t)(KL.n >> 8);
    out[k++] = (uint8_t)selected; out[k++] = (uint8_t)(selected >> 8);
    out[k++] = (uint8_t)index; out[k++] = (uint8_t)(index >> 8);
    size_t nat = k++;
    const char *d = k_page == P_MACHINES ? "The machines" : k_drives ? "The PC's drives" : k_dir;
    size_t dl = strlen(d);
    if (dl > 39) d += dl - 39;
    out[k++] = ' ';
    memcpy(out + k, d, strlen(d) + 1);
    k += strlen(d) + 1;
    uint8_t n = 0;
    for (unsigned i = index; i < (unsigned)KL.n && n < 16; i++)
    {
        const char *v = KL.v[i];
        char t[64];
        if (k_page == P_MACHINES) snprintf(t, sizeof t, " %s", v);          // (as the menu's: a letter in)
        else if (v[0] == E_DIR) snprintf(t, sizeof t, " [%s]", v + 1);
        else snprintf(t, sizeof t, " %s", v + 1);
        t[40] = 0;
        size_t l = strlen(t);
        if (k + l + 1 > cap) break;
        memcpy(out + k, t, l + 1);
        k += l + 1;
        n++;
    }
    out[nat] = n;
    unlock();
    return k;
}

static void menu_start(void)
{
    char why[200], path[1300] = "";
    file_path(path, sizeof path, G.game);
    status[0] = 0;
    if (start_game(path, true, why, sizeof why))
    {
        menu_open = false;
        gate = true;
        u_copy(status, sizeof status, why);
    }
    else snprintf(status, sizeof status, "%s", why[0] ? why : "It would not start");
}

enum { K_UP = 1, K_DOWN, K_LEFT, K_RIGHT, K_OK, K_BACK };

static void menu_key(int key)
{
    if (msx_kpage) k_pcver++;           // (the window's own keys: the K page follows them)
    if (page != P_MAIN)
    {
        if (key == K_UP && sel[page] > 0) sel[page]--;
        if (key == K_DOWN && sel[page] < L.n - 1) sel[page]++;
        if (key == K_LEFT) sel[page] = sel[page] > 23 ? sel[page] - 24 : 0;
        if (key == K_RIGHT) sel[page] = sel[page] + 24 < L.n ? sel[page] + 24 : (L.n ? L.n - 1 : 0);
        if (key == K_OK && L.n)
        {
            const char *v = L.v[sel[page]];
            if (page == P_MACHINES) { u_copy(G.machine, sizeof G.machine, v); settings_save(); page = P_MAIN; return; }
            char *dir = page_dir[page], t[1100];
            switch (v[0])
            {
            case E_DRIVES: page_drives = true; relist(page); return;
            case E_DRIVE: page_drives = false; u_copy(dir, sizeof page_dir[0], v + 1); relist(page); return;
            case E_UP:
                parent(dir);
                if (strlen(dir) == 2 && dir[1] == ':') u_copy(dir + 2, 2, "\\");     // (C: -> its root)
                if (!dir[0]) u_copy(dir, sizeof page_dir[0], "/");
                relist(page);
                return;
            case E_DIR: u_join(t, sizeof t, dir, v + 1); u_copy(dir, sizeof page_dir[0], t); relist(page); return;
            case E_NONE: page_value(page)[0] = 0; break;
            default: u_join(t, sizeof t, dir, v + 1); u_copy(page_value(page), sizeof G.game, t); break;
            }
            settings_save();
            page = P_MAIN;
        }
        if (key == K_BACK) page = P_MAIN;
        return;
    }
    make_visible();
    int *s = &sel[P_MAIN];
    if (key == K_UP && *s > 0) (*s)--;
    if (key == K_DOWN && *s < n_visible - 1) (*s)++;
    int i = visible[*s];
    if (key == K_BACK && playing) { menu_open = false; gate = true; return; }
    if ((key == K_LEFT || key == K_RIGHT) && items[i].val)
    {
        int n = 0;
        while (items[i].names[n]) n++;
        int v = *items[i].val + (key == K_RIGHT ? 1 : -1);
        if (v < 0) v = n - 1;
        if (v >= n) v = 0;
        *items[i].val = v;
        if (i == I_EMU) G.machine[0] = 0;          // (the other emulator's machines)
        settings_save();
        return;
    }
    if (key != K_OK) return;
    switch (i)
    {
    case I_START: if (playing) { menu_open = false; gate = true; } else menu_start(); break;
    case I_RESET: menu_start(); break;
    case I_GAME: open_page(P_GAMES); break;
    case I_MACHINE: open_page(P_MACHINES); break;
    case I_HD: open_page(P_HD); break;
    case I_DISKA: open_page(P_DISK); break;
    case I_CART2: open_page(P_CART2); break;
    default:
        if (items[i].val)
        {
            int n = 0;
            while (items[i].names[n]) n++;
            *items[i].val = (*items[i].val + 1) % n;
            settings_save();
        }
    }
}

// the MSX's keys as menu keys: what was pressed now (cursor keys, Enter, space, ESC, BS, the joystick)
static int menu_edge(const uint8_t *r, uint8_t ja)
{
    int k = 0;
#define DOWN_NOW(row, bit) (!(r[row] & (bit)) && (prev_rows[row] & (bit)))
#define HELD(row, bit) (!(r[row] & (bit)))
#define J_NOW(bit) (!(ja & (bit)) && (prev_a & (bit)))
    if (DOWN_NOW(8, 0x20) || J_NOW(0x01)) k = K_UP;
    else if (DOWN_NOW(8, 0x40) || J_NOW(0x02)) k = K_DOWN;
    else if (DOWN_NOW(8, 0x10) || J_NOW(0x04)) k = K_LEFT;
    else if (DOWN_NOW(8, 0x80) || J_NOW(0x08)) k = K_RIGHT;
    else if (DOWN_NOW(7, 0x80) || DOWN_NOW(8, 0x01) || J_NOW(0x10)) k = K_OK;
    else if (DOWN_NOW(7, 0x04) || DOWN_NOW(7, 0x20) || J_NOW(0x20)) k = K_BACK;
    // up and down repeat when held
    int held = HELD(8, 0x20) || !(ja & 1) ? K_UP : HELD(8, 0x40) || !(ja & 2) ? K_DOWN : 0;
    if (k) { rep_key = k; rep_n = 0; }
    else if (held && held == rep_key) { if (++rep_n > 18 && (rep_n & 3) == 0) k = held; }
    else rep_key = 0;
    return k;
}

// ---------------------------------------------------------------- the window
#ifdef _WIN32
static HWND win;
static bool full_now;
static WINDOWPLACEMENT placed = { sizeof placed };
static uint32_t *shown;                     // (what is painted: the menu or the game, scanlines made)
static int shown_w, shown_h, shown_ratio_h; // (shown_ratio_h: the picture's own height, before scanlines)
static void set_full(bool on)
{
    if (on == full_now || !win) return;
    DWORD st = (DWORD)GetWindowLongW(win, GWL_STYLE);
    if (on)
    {
        MONITORINFO mi = { sizeof mi };
        GetWindowPlacement(win, &placed);
        GetMonitorInfoW(MonitorFromWindow(win, MONITOR_DEFAULTTOPRIMARY), &mi);
        SetWindowLongW(win, GWL_STYLE, (LONG)(st & ~WS_OVERLAPPEDWINDOW));
        SetWindowPos(win, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left,
                     mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        ShowCursor(FALSE);
    }
    else
    {
        SetWindowLongW(win, GWL_STYLE, (LONG)(st | WS_OVERLAPPEDWINDOW));
        SetWindowPlacement(win, &placed);
        SetWindowPos(win, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        ShowCursor(TRUE);
    }
    full_now = on;
}

static void paint(HDC dc)
{
    RECT rc;
    GetClientRect(win, &rc);
    int cw = rc.right, ch = rc.bottom;
    HBRUSH black = (HBRUSH)GetStockObject(BLACK_BRUSH);
    if (!shown) { FillRect(dc, &rc, black); return; }
    int w, h;
    int ratio = menu_open || !playing ? 0 : G.ratio;
    if (ratio == 1) { w = cw; h = ch; }
    else if (ratio == 2)
    {
        int m = cw / shown_w < ch / shown_ratio_h ? cw / shown_w : ch / shown_ratio_h;
        if (m < 1) m = 1;
        w = shown_w * m; h = shown_ratio_h * m;
    }
    else { w = cw; h = cw * 3 / 4; if (h > ch) { h = ch; w = ch * 4 / 3; } }
    int x = (cw - w) / 2, y = (ch - h) / 2;
    RECT b;
    SetRect(&b, 0, 0, cw, y); FillRect(dc, &b, black);
    SetRect(&b, 0, y + h, cw, ch); FillRect(dc, &b, black);
    SetRect(&b, 0, y, x, y + h); FillRect(dc, &b, black);
    SetRect(&b, x + w, y, cw, y + h); FillRect(dc, &b, black);
    BITMAPINFO bi = { 0 };
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = shown_w;
    bi.bmiHeader.biHeight = -shown_h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    SetStretchBltMode(dc, G.scanlines && playing && !menu_open ? HALFTONE : COLORONCOLOR);
    SetBrushOrgEx(dc, 0, 0, NULL);
    StretchDIBits(dc, x, y, w, h, 0, 0, shown_w, shown_h, shown, &bi, DIB_RGB_COLORS, SRCCOPY);
}

// the PC's keys as the MSX's (its matrix: row, bit); F7 SELECT, F8 / Pause STOP, left Alt GRAPH, right Alt CODE
static const struct { unsigned short vk; unsigned char row, bit; } key_map[] = {
        { '0', 0, 0 }, { '1', 0, 1 }, { '2', 0, 2 }, { '3', 0, 3 }, { '4', 0, 4 }, { '5', 0, 5 }, { '6', 0, 6 }, { '7', 0, 7 },
        { '8', 1, 0 }, { '9', 1, 1 }, { VK_OEM_MINUS, 1, 2 }, { VK_OEM_PLUS, 1, 3 }, { VK_OEM_5, 1, 4 }, { VK_OEM_4, 1, 5 },
        { VK_OEM_6, 1, 6 }, { VK_OEM_1, 1, 7 }, { VK_OEM_7, 2, 0 }, { VK_OEM_3, 2, 1 }, { VK_OEM_COMMA, 2, 2 },
        { VK_OEM_PERIOD, 2, 3 }, { VK_OEM_2, 2, 4 }, { VK_OEM_102, 2, 5 }, { 'A', 2, 6 }, { 'B', 2, 7 },
        { 'C', 3, 0 }, { 'D', 3, 1 }, { 'E', 3, 2 }, { 'F', 3, 3 }, { 'G', 3, 4 }, { 'H', 3, 5 }, { 'I', 3, 6 }, { 'J', 3, 7 },
        { 'K', 4, 0 }, { 'L', 4, 1 }, { 'M', 4, 2 }, { 'N', 4, 3 }, { 'O', 4, 4 }, { 'P', 4, 5 }, { 'Q', 4, 6 }, { 'R', 4, 7 },
        { 'S', 5, 0 }, { 'T', 5, 1 }, { 'U', 5, 2 }, { 'V', 5, 3 }, { 'W', 5, 4 }, { 'X', 5, 5 }, { 'Y', 5, 6 }, { 'Z', 5, 7 },
        { VK_SHIFT, 6, 0 }, { VK_CONTROL, 6, 1 }, { VK_CAPITAL, 6, 3 }, { VK_F1, 6, 5 }, { VK_F2, 6, 6 }, { VK_F3, 6, 7 },
        { VK_F4, 7, 0 }, { VK_F5, 7, 1 }, { VK_ESCAPE, 7, 2 }, { VK_TAB, 7, 3 }, { VK_F8, 7, 4 }, { VK_PAUSE, 7, 4 },
        { VK_BACK, 7, 5 }, { VK_F7, 7, 6 }, { VK_RETURN, 7, 7 },
        { VK_SPACE, 8, 0 }, { VK_HOME, 8, 1 }, { VK_INSERT, 8, 2 }, { VK_DELETE, 8, 3 }, { VK_LEFT, 8, 4 }, { VK_UP, 8, 5 },
        { VK_DOWN, 8, 6 }, { VK_RIGHT, 8, 7 },
        { VK_MULTIPLY, 9, 0 }, { VK_ADD, 9, 1 }, { VK_DIVIDE, 9, 2 }, { VK_NUMPAD0, 9, 3 }, { VK_NUMPAD1, 9, 4 },
        { VK_NUMPAD2, 9, 5 }, { VK_NUMPAD3, 9, 6 }, { VK_NUMPAD4, 9, 7 },
        { VK_NUMPAD5, 10, 0 }, { VK_NUMPAD6, 10, 1 }, { VK_NUMPAD7, 10, 2 }, { VK_NUMPAD8, 10, 3 }, { VK_NUMPAD9, 10, 4 },
        { VK_SUBTRACT, 10, 5 }, { VK_SEPARATOR, 10, 6 }, { VK_DECIMAL, 10, 7 } };

static bool pc_key(WPARAM vk, LPARAM lp, int *row, int *bit)
{
    if (vk == VK_MENU) { *row = 6; *bit = (lp & (1 << 24)) ? 4 : 2; return true; }     // (right Alt CODE, left GRAPH)
    for (size_t i = 0; i < sizeof key_map / sizeof key_map[0]; i++)
        if (key_map[i].vk == vk) { *row = key_map[i].row; *bit = key_map[i].bit; return true; }
    return false;
}

// the MSX's keyboard and mouse as the PC's (MSX keys: Windows): its key changes and mouse movement go to
// whichever program has the keys. Marked, so this window does not take them as the PC's own
#define INJECTED 0x50414D50u      // ('PAMP')
static uint8_t win_sent[11] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
static int win_btn;
static WORD row_vk(int row, int bit)
{
    if (row == 6 && bit == 2) return VK_LMENU;      // (GRAPH)
    if (row == 6 && bit == 4) return VK_RMENU;      // (CODE)
    for (size_t i = 0; i < sizeof key_map / sizeof key_map[0]; i++)
        if (key_map[i].row == row && key_map[i].bit == bit) return key_map[i].vk;
    return 0;
}
static void win_inject(const uint8_t r[11], int dx, int dy, int btn)
{
    INPUT in[96];
    int k = 0;
    for (int row = 0; row < 11; row++)
    {
        uint8_t ch = (uint8_t)(r[row] ^ win_sent[row]);
        for (int bit = 0; bit < 8 && k < 88; bit++)
            if (ch & (1 << bit))
            {
                WORD vk = row_vk(row, bit);
                if (!vk) continue;
                bool ext = vk == VK_LEFT || vk == VK_RIGHT || vk == VK_UP || vk == VK_DOWN || vk == VK_HOME || vk == VK_INSERT ||
                           vk == VK_DELETE || vk == VK_RMENU || vk == VK_DIVIDE;
                memset(&in[k], 0, sizeof in[k]);
                in[k].type = INPUT_KEYBOARD;
                in[k].ki.wVk = vk;
                in[k].ki.wScan = (WORD)MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
                in[k].ki.dwFlags = (ext ? KEYEVENTF_EXTENDEDKEY : 0) | ((r[row] & (1 << bit)) ? KEYEVENTF_KEYUP : 0);
                in[k].ki.dwExtraInfo = INJECTED;
                {
                    char t[64];         // (gamelink.log: each key given to Windows, for when it goes wrong)
                    snprintf(t, sizeof t, "row %d bit %d -> key 0x%02X %s", row, bit, (unsigned)vk, (r[row] & (1 << bit)) ? "up" : "down");
                    omsx_log("windows: ", t);
                }
                k++;
            }
        win_sent[row] = r[row];
    }
    if (dx || dy || btn != win_btn)
    {
        memset(&in[k], 0, sizeof in[k]);
        in[k].type = INPUT_MOUSE;
        in[k].mi.dx = dx;
        in[k].mi.dy = dy;
        in[k].mi.dwFlags = (dx || dy ? MOUSEEVENTF_MOVE : 0) |
                           ((btn & 1) != (win_btn & 1) ? ((btn & 1) ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP) : 0) |
                           ((btn & 2) != (win_btn & 2) ? ((btn & 2) ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP) : 0);
        in[k].mi.dwExtraInfo = INJECTED;
        k++;
        win_btn = btn;
    }
    if (k) SendInput((UINT)k, in, sizeof in[0]);
}
static void win_inject_off(void)        // (every key and button let go)
{
    uint8_t up[11];
    memset(up, 0xFF, sizeof up);
    win_inject(up, 0, 0, 0);
}

static LRESULT CALLBACK wproc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if ((m == WM_KEYDOWN || m == WM_KEYUP || m == WM_SYSKEYDOWN || m == WM_SYSKEYUP) && GetMessageExtraInfo() == (LPARAM)INJECTED)
        return DefWindowProcW(h, m, wp, lp);       // (the MSX's own keys, sent to Windows: not the PC's)
    switch (m)
    {
    case WM_KILLFOCUS: memset(pc_rows, 0xFF, sizeof pc_rows); pc_mbtn = 0; break;     // (every key let go)
    case WM_INPUT:      // the PC's mouse, its movement as it is (not the pointer's)
    {
        RAWINPUT ri;
        UINT sz = sizeof ri;
        if (GetRawInputData((HRAWINPUT)lp, RID_INPUT, &ri, &sz, sizeof(RAWINPUTHEADER)) != (UINT)-1 && ri.header.dwType == RIM_TYPEMOUSE &&
            ri.data.mouse.ulExtraInformation != INJECTED)
        {
            if (!(ri.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE)) { pc_mdx += ri.data.mouse.lLastX; pc_mdy += ri.data.mouse.lLastY; }
            USHORT f = ri.data.mouse.usButtonFlags;
            if (f & RI_MOUSE_LEFT_BUTTON_DOWN) pc_mbtn |= 1;
            if (f & RI_MOUSE_LEFT_BUTTON_UP) pc_mbtn &= ~1;
            if (f & RI_MOUSE_RIGHT_BUTTON_DOWN) pc_mbtn |= 2;
            if (f & RI_MOUSE_RIGHT_BUTTON_UP) pc_mbtn &= ~2;
        }
        break;
    }
    case WM_CLOSE: want_stop = true; closed_by_user = true; return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); paint(dc); EndPaint(h, &ps); return 0; }
    case WM_SYSKEYDOWN:
        if (wp == VK_RETURN) { G.full = !full_now; set_full(G.full); settings_save(); return 0; }
        // fall through
    case WM_KEYDOWN:
        if (wp == VK_F11) { G.full = !full_now; set_full(G.full); settings_save(); return 0; }
        if (wp == VK_F12) { if (!(lp & (1 << 30))) pc_menu = true; return 0; }
        {
            int row, bit;
            if (pc_key(wp, lp, &row, &bit)) { pc_rows[row] &= (uint8_t)~(1 << bit); pc_used = true; return 0; }
        }
        break;
    case WM_SYSKEYUP:
    case WM_KEYUP:
        {
            int row, bit;
            if (wp == VK_MENU) { pc_rows[6] |= 0x14; return 0; }
            if (pc_key(wp, lp, &row, &bit)) { pc_rows[row] |= (uint8_t)(1 << bit); return 0; }
        }
        break;
    case WM_LBUTTONDBLCLK: G.full = !full_now; set_full(G.full); settings_save(); return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

// the screen chosen (Windows' display number, as in its settings: \\.\DISPLAY2 is 2)
typedef struct { int want; HMONITOR found; RECT rc; } scr_find_t;
static BOOL CALLBACK scr_one(HMONITOR m, HDC dc, LPRECT r, LPARAM lp)
{
    (void)dc; (void)r;
    scr_find_t *f = (scr_find_t *)lp;
    MONITORINFOEXW mi;
    mi.cbSize = sizeof mi;
    if (!GetMonitorInfoW(m, (MONITORINFO *)&mi)) return TRUE;
    const wchar_t *d = wcsstr(mi.szDevice, L"DISPLAY");
    if (d && _wtoi(d + 7) == f->want) { f->found = m; f->rc = mi.rcMonitor; return FALSE; }
    return TRUE;
}
static bool screen_find(int n, HMONITOR *m, RECT *rc)
{
    scr_find_t f = { n, NULL, { 0, 0, 0, 0 } };
    EnumDisplayMonitors(NULL, NULL, scr_one, (LPARAM)&f);
    if (!f.found) return false;
    if (m) *m = f.found;
    if (rc) *rc = f.rc;
    return true;
}
static int placed_screen = -1;
static bool extend_tried;
// our window on the chosen screen; that screen not on: Windows asked to extend the desktop to it (once)
static void place_window(void)
{
    if (!win || placed_screen == G.screen) return;
    placed_screen = G.screen;
    if (!G.screen) return;
    RECT rc;
    if (!screen_find(G.screen, NULL, &rc) && !extend_tried)
    {
        extend_tried = true;
        SetDisplayConfig(0, NULL, 0, NULL, SDC_TOPOLOGY_EXTEND | SDC_APPLY);
        for (int i = 0; i < 30 && !screen_find(G.screen, NULL, &rc); i++) Sleep(100);
    }
    if (!screen_find(G.screen, NULL, &rc)) { snprintf(status, sizeof status, "No screen %d (Windows)", G.screen); return; }
    bool was_full = full_now;
    if (was_full) set_full(false);
    RECT w;
    GetWindowRect(win, &w);
    int ww = w.right - w.left, wh = w.bottom - w.top;
    SetWindowPos(win, NULL, rc.left + ((rc.right - rc.left) - ww) / 2, rc.top + ((rc.bottom - rc.top) - wh) / 2, 0, 0,
                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    if (was_full) set_full(true);
}

static void win_open(void)
{
    WNDCLASSW wc = { 0 };
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = wproc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(1));
    wc.lpszClassName = L"PicoAmpGameLink";
    RegisterClassW(&wc);
    RECT r = { 0, 0, 960, 720 };
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    win = CreateWindowExW(0, wc.lpszClassName, L"PicoVerse game link  (Alt+Enter: full screen)", WS_OVERLAPPEDWINDOW,
                          CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, NULL, NULL, wc.hInstance, NULL);
    RAWINPUTDEVICE rid = { 0x01, 0x02, 0, win };      // (the mouse, while this window has the keys)
    RegisterRawInputDevices(&rid, 1, sizeof rid);
    ShowWindow(win, SW_SHOW);
    full_now = false;
    placed_screen = -1;
    extend_tried = false;
    place_window();
    set_full(G.full);
    SetForegroundWindow(win);
}

// openMSX draws in a window of its own: while its game runs ours steps aside, the menu comes over it
static HWND omsx_win;
static BOOL CALLBACK omsx_find(HWND h, LPARAM pid)
{
    DWORD p = 0;
    GetWindowThreadProcessId(h, &p);
    if (p != (DWORD)pid || !IsWindowVisible(h) || GetWindow(h, GW_OWNER)) return TRUE;
    omsx_win = h;
    return FALSE;
}
static bool front_found(void) { return omsx_win != NULL; }
static void win_front(int mode)     // 0 ours as always, 1 openMSX's game in front, 2 our menu over it
{
    if (!win) return;
    if (mode == 2)
    {
        ShowWindow(win, SW_SHOWNOACTIVATE);     // (no focus taken: a full-screen openMSX would hide itself)
        SetWindowPos(win, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        return;
    }
    SetWindowPos(win, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    if (mode == 0) { ShowWindow(win, SW_RESTORE); SetForegroundWindow(win); return; }
    ShowWindow(win, SW_SHOWMINNOACTIVE);
    omsx_win = NULL;
    unsigned long pid = proc_id(omsx);
    if (pid) EnumWindows(omsx_find, (LPARAM)pid);
    if (omsx_win)
    {
        if (IsIconic(omsx_win)) ShowWindow(omsx_win, SW_RESTORE);
        HMONITOR m;
        RECT rc;
        if (G.screen && screen_find(G.screen, &m, &rc) && MonitorFromWindow(omsx_win, MONITOR_DEFAULTTONEAREST) != m)
        {
            RECT w;
            GetWindowRect(omsx_win, &w);
            int ww = w.right - w.left, wh = w.bottom - w.top;
            SetWindowPos(omsx_win, NULL, rc.left + ((rc.right - rc.left) - ww) / 2, rc.top + ((rc.bottom - rc.top) - wh) / 2, 0, 0,
                         SWP_NOSIZE | SWP_NOZORDER);
        }
        // (its full screen once it is on the screen chosen: openMSX goes full screen where its window is)
        if (omsx_full_pending) { omsx_full_pending = false; omsx_cmd("set fullscreen on"); }
        SetForegroundWindow(omsx_win);
    }
}

static void win_show(const uint32_t *img, int w, int h, bool scan)
{
    MSG msg;
    while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    if (!win) return;
    int sh = scan ? h * 2 : h;
    if (shown_w != w || shown_h != sh) { free(shown); shown = malloc(sizeof *shown * (size_t)w * (size_t)sh); shown_w = w; shown_h = sh; }
    shown_ratio_h = h;
    if (!scan) memcpy(shown, img, sizeof *shown * (size_t)w * (size_t)h);
    else
        for (int y = 0; y < h; y++)
        {
            memcpy(shown + (size_t)(y * 2) * (size_t)w, img + (size_t)y * (size_t)w, sizeof *shown * (size_t)w);
            uint32_t *d = shown + (size_t)(y * 2 + 1) * (size_t)w;
            const uint32_t *s = img + (size_t)y * (size_t)w;
            for (int x = 0; x < w; x++) d[x] = (s[x] >> 2) & 0x3F3F3F;    // (a dark line between)
        }
    if (placed_screen != G.screen) place_window();
    if (full_now != (bool)G.full) set_full(G.full);
    HDC dc = GetDC(win);
    paint(dc);
    ReleaseDC(win, dc);
}

static void win_close(void)
{
    if (full_now) ShowCursor(TRUE);
    full_now = false;
    if (win) DestroyWindow(win);
    win = NULL;
    MSG msg;
    while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
    free(shown); shown = NULL; shown_w = shown_h = 0;
}
#else
static void win_front(int mode) { (void)mode; }
static void win_inject(const uint8_t r[11], int dx, int dy, int btn) { (void)r; (void)dx; (void)dy; (void)btn; }
static void win_inject_off(void) { }
static bool front_found(void) { return true; }
static void win_open(void) { }
static void win_show(const uint32_t *img, int w, int h, bool scan) { (void)img; (void)w; (void)h; (void)scan; }
static void win_close(void) { }
#endif

// ---------------------------------------------------------------- the thread
static void take_input(uint8_t *r, uint8_t *a, uint8_t *b)
{
    lock();
    memcpy(r, in_rows, 11);
    *a = in_a;
    *b = in_b;
    unlock();
}

static int run(void *arg)
{
    (void)arg;
    settings_load();
    win_open();
    double t0 = (double)sys_millis();
    uint64_t n = 0;
    double step = 1000.0 / 30, last_step = step;
    page = P_MAIN;
    while (!want_stop)
    {
        if (playing != 2 && front_now) { front_now = 0; win_front(0); }
        // what the cable's thread asks
        if (ask == 1)
        {
            char why[200];
            bool ok = start_game(ask_game, false, why, sizeof why);
            menu_open = false;
            u_copy(ask_why, sizeof ask_why, why);
            ask = 0;
            ask_result = ok ? 1 : 2;
        }
        else if (ask == 2) { stop_game(); ask = 0; ask_result = 1; }
        else if (ask == 3) { menu_start(); ask_result = playing ? 1 : 2; u_copy(ask_why, sizeof ask_why, status); ask = 0; }

        // the MSX was started again (its reset button): the game stops, the menu (as a console's reset)
        if (msx_reset)
        {
            msx_reset = false;
            if (playing) { stop_game(); u_copy(status, sizeof status, "The MSX was reset: the menu"); }
            menu_open = true;
            page = P_MAIN;
        }
        uint8_t r[11], ja, jb;
        take_input(r, &ja, &jb);
        // the MSX's mouse: its movement since the last pass (the PC's way), its buttons (its port's triggers)
        int mdx, mdy, mbtn = 0;
        uint8_t mice;
        lock();
        mdx = msx_mdx; mdy = msx_mdy; msx_mdx = msx_mdy = 0; mice = msx_mice;
        unlock();
        {
            uint8_t mp = (mice & 1) ? ja : (mice & 2) ? jb : 0xFF;
            mbtn = (~mp >> 4) & 3;
        }
        // MSX keys: Windows: the MSX's keys and mouse to every program; the game has the PC's own then
        bool winkeys = G.winkeys && !menu_open && console_mode && !link_lost;
        if (playing || winkeys)
        {
            // gamelink.log: the MSX's rows and joysticks as they came (and the PC's own keys in the window),
            // for when a key comes out wrong
            static uint8_t logged[13], logged_pc[11];
            if (memcmp(logged, r, 11) || logged[11] != ja || logged[12] != jb || memcmp(logged_pc, pc_rows, 11))
            {
                char t[160];
                snprintf(t, sizeof t, "%02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X  joy %02X %02X  pc %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X",
                         r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7], r[8], r[9], r[10], ja, jb, pc_rows[0], pc_rows[1], pc_rows[2],
                         pc_rows[3], pc_rows[4], pc_rows[5], pc_rows[6], pc_rows[7], pc_rows[8], pc_rows[9], pc_rows[10]);
                omsx_log("msx rows: ", t);
                memcpy(logged, r, 11);
                logged[11] = ja; logged[12] = jb;
                memcpy(logged_pc, pc_rows, 11);
            }
        }
        if (winkeys) win_inject(r, mdx * 2, mdy * 2, mbtn);
        else if (win_keys_on) win_inject_off();
        win_keys_on = winkeys;
        uint8_t rg[11];                                         // (the game's keys)
        for (int i = 0; i < 11; i++) { rg[i] = (uint8_t)((winkeys ? 0xFF : r[i]) & pc_rows[i]); r[i] &= pc_rows[i]; }
        // the MSX not heard for 3 s (its cable, PicoAmp's link): the game waits until it is back
        {
            lock();
            uint32_t heard = last_heard;
            unlock();
            bool lost = console_mode && playing && heard && sys_millis() - heard > 3000;
            if (lost != link_lost)
            {
                link_lost = lost;
                if (playing == 2 && !menu_open) omsx_cmd(lost ? "set pause on" : "set pause off");
                if (lost && playing == 1) { uint8_t up[11]; memset(up, 0xFF, sizeof up); rh_input(up, 0xFF, 0xFF); }
                if (!lost) gate = true;
            }
        }
        bool flip = pc_menu;                // (F12 on the PC: the menu)
        pc_menu = false;
        // the K page's asks: its menu (the game waits), Start / Back to the game / Reset, back to PicoAmp
        if (kreq_open >= 0)
        {
            int o = kreq_open;
            kreq_open = -1;
            if (playing && menu_open != (bool)o) flip = true;
            else if (!playing && o) menu_open = true;
            page = P_MAIN;
        }
        if (kreq_do >= 0)
        {
            int i = kreq_do;
            kreq_do = -1;
            if ((i == I_START && !playing) || i == I_RESET) { menu_start(); gate = true; }
        }
        if (kreq_sel >= 0)
        {
            int id = kreq_sel;
            kreq_sel = -1;
            make_visible();
            for (int i = 0; i < n_visible; i++) if (visible[i] == id) sel[P_MAIN] = i;
            page = P_MAIN;
        }
        if (kreq_leave)
        {
            kreq_leave = false;
            console_mode = false;
            if (playing && menu_open) flip = true;
        }
        if (flip && link_lost) { console_mode = false; link_lost = false; flip = false; if (playing == 2) omsx_cmd("set pause off"); }   // (the PC alone)
        if (gate)
        {
            bool all_up = ja == 0xFF;
            for (int i = 0; i < 11; i++) if (r[i] != 0xFF) all_up = false;
            if (all_up) gate = false;
        }
        // SELECT + STOP held (the link firmware's console): the menu
        if (console_mode && !msx_kpage)     // (the K page holds its own: it asks for its menu)
        {
            if (!(r[7] & 0x40) && !(r[7] & 0x10)) hold++; else hold = 0;
            if (hold == HOLD_FRAMES) flip = true;
        }
        {
            if (flip)
            {
                menu_open = !menu_open || !playing;
                page = P_MAIN;
                if (!menu_open) gate = true;
                if (playing == 2) omsx_cmd(menu_open ? "set pause on" : "set pause off");
                if (playing == 1)
                {
                    uint8_t up[11];
                    memset(up, 0xFF, sizeof up);
                    rh_input(up, 0xFF, 0xFF);      // (the game: every key let go)
                }
            }
        }
        if (menu_open || !playing || (link_lost && playing == 1))
        {
            int k = menu_edge(r, ja);
            if (k && (console_mode || pc_used) && (menu_open || !playing)) menu_key(k);
            draw_menu();
            if (link_lost && !menu_open && playing)
            {
                put_str(1, 14, "The MSX link is lost: the game waits", C_HEAD, C_BG, 38);
                put_str(1, 15, "(the MSX back, or F12: the PC alone)", C_DIM, C_BG, 38);
            }
            win_show(fb, MW, MH, false);
            step = 1000.0 / 30;
        }
        else if (playing == 1)
        {
            if (hold == 0 && !gate) rh_input(rg, winkeys ? 0xFF : ja, winkeys ? 0xFF : jb);
            // the mouse: in the MSX's port (or the one chosen), the MSX's and the PC's movement
            {
                int port = G.mouse == 1 ? 1 : G.mouse == 2 ? 2 : G.mouse == 3 ? 0 : (mice & 1) ? 1 : (mice & 2) ? 2 : 0;
                rh_set_var("bluemsx_picoamp_mouse", port == 1 ? "1" : port == 2 ? "2" : "none");
                static int rx, ry;                  // (the PC's: a third, its counts are finer than an MSX mouse's)
                rx += pc_mdx; ry += pc_mdy;
                pc_mdx = pc_mdy = 0;
                int px = rx / 3, py = ry / 3;
                rx -= px * 3; ry -= py * 3;
                if (winkeys) { mdx = mdy = 0; mbtn = 0; }
                rh_mouse(mdx + px, mdy + py, mbtn | pc_mbtn);
            }
            rh_frame();
            frames = rh_frames();
            int w, h;
            if (rh_picture(pic, PIC_W, PIC_H, &w, &h)) { pic_w = w; pic_h = h; }
            if (pic_w) win_show(pic, pic_w, pic_h, G.scanlines);
            step = 1000.0 / rh_fps();
        }
        else if (playing == 2)
        {
#ifdef _WIN32
            ctl_ready();        // (the commands waiting go as soon as openMSX opens its pipe)
#endif
            if (!proc_running(omsx))
            {
                omsx_stop();
                playing = 0;
                menu_open = true;
                snprintf(status, sizeof status, "openMSX stopped%s%s", omsx_last[0] ? ": " : " (see gamelink.log)", omsx_last);
                omsx_log("stopped", "");
            }
            else if (hold == 0 && !gate) omsx_input(rg, winkeys ? 0xFF : ja);    // (MSX keys: Windows: not the game's)
            draw_menu();
            if (link_lost && !menu_open)
            {
                put_str(1, 14, "The MSX link is lost: the game waits", C_HEAD, C_BG, 38);
                put_str(1, 15, "(the MSX back, or F12: the PC alone)", C_DIM, C_BG, 38);
            }
            else put_str(1, 14, "The game runs in openMSX's window.", C_TEXT, C_BG, 38);
            win_show(fb, MW, MH, false);
            int want_front = menu_open || link_lost ? 2 : 1;
            if (playing == 2 && front_now != want_front) { front_now = want_front; win_front(front_now); front_try = 0; }
            else if (playing == 2 && front_now == 1 && !front_found() && ++front_try % 30 == 0) win_front(1);   // (its window comes a little later)
            step = 1000.0 / 60;
        }
        memcpy(prev_rows, r, 11);
        prev_a = ja;
        n++;
        // (the pace changed, the menu or the game: counted again from now, or the old count waits for ages)
        if (step != last_step) { last_step = step; t0 = (double)sys_millis(); n = 1; }
        double due = t0 + (double)n * step, now = (double)sys_millis();
        if (playing == 1)
        {
            uint32_t buf = rh_audio_buffered();
            double rate = rh_rate();
            if (buf > (uint32_t)(rate / 8)) due += 2;
            if (buf && buf < (uint32_t)(rate / 40)) due -= 2;
        }
        if (due > now) sys_sleep_ms((unsigned)(due - now));
        else if (now - due > 250) { t0 = now; n = 0; }
    }
    stop_game();
    win_close();
    list_free(&L);
    running = false;
    return 0;
}

static void ensure_thread(void)
{
    if (running) return;
    if (thr) { sys_thread_join(thr); thr = NULL; }
    want_stop = false;
    running = true;
    memset(in_rows, 0xFF, sizeof in_rows);
    memset(prev_rows, 0xFF, sizeof prev_rows);
    in_a = in_b = prev_a = 0xFF;
    hold = 0;
    thr = sys_thread_start(run, NULL);
}

void console_hello(const uint8_t id[3], bool fresh)
{
    lock();
    uint32_t now = sys_millis();
    last_heard = now;
    // (the MSX just started: its first hellos say so; once for them)
    if (fresh)
    {
        if (now - last_fresh > 8000 || !last_fresh)
        {
            closed_by_user = false;             // (its window closed on the PC: open again)
            if (running) msx_reset = true;
        }
        last_fresh = now;
    }
    if (running) console_mode = true;
    // (its window closed on the PC: not again until the MSX was away a while, e.g. switched off)
    if (closed_by_user && now - last_hello < 5000) { last_hello = now; unlock(); return; }
    closed_by_user = false;
    last_hello = now;
    memcpy(msx_id, id, 3);
    bool start = !running;
    if (start) { console_mode = true; menu_open = true; }
    unlock();
    if (start) ensure_thread();
}

// a joystick port's directions as a joystick can give them: up with down, or left with right, is no
// joystick (a mouse at rest reads all four, and a mouse not known as one would hold them): let go
static uint8_t joy_sane(uint8_t j)
{
    if (!(j & 0x01) && !(j & 0x02)) j |= 0x03;
    if (!(j & 0x04) && !(j & 0x08)) j |= 0x0C;
    return j;
}

void console_input(const uint8_t rows[11], uint8_t a, uint8_t b, const uint8_t *mouse)
{
    a = joy_sane(a);
    b = joy_sane(b);
    lock();
    memcpy(in_rows, rows, 11);
    in_a = a;
    in_b = b;
    if (mouse)
    {
        // (its X and Y added up on the MSX: the difference is the movement, the MSX's way: left, up positive)
        msx_mice = mouse[0];
        if (msx_mxy_known) { msx_mdx -= (int8_t)(mouse[1] - msx_mx); msx_mdy -= (int8_t)(mouse[2] - msx_my); }
        msx_mx = mouse[1];
        msx_my = mouse[2];
        msx_mxy_known = true;
    }
    last_heard = sys_millis();
    // (SELECT + STOP with the window closed: the link firmware's menu again)
    bool open = !running && last_hello && !(rows[7] & 0x40) && !(rows[7] & 0x10) && sys_millis() - last_hello < 5000;
    if (open) { closed_by_user = false; console_mode = true; menu_open = true; }
    unlock();
    if (open) ensure_thread();
}

void console_open(void)
{
    lock();
    bool start = !running;
    closed_by_user = false;
    if (start) { console_mode = last_hello && sys_millis() - last_hello < 5000; menu_open = true; }
    unlock();
    if (start) ensure_thread();
}

bool console_play(const char *game, char *why, size_t wn)
{
    lock();
    bool was = running;
    if (!was) { console_mode = false; menu_open = false; }
    u_copy(ask_game, sizeof ask_game, game);
    ask_result = 0;
    ask = 1;
    unlock();
    if (!was) ensure_thread();
    for (int i = 0; i < 800 && !ask_result; i++) sys_sleep_ms(10);
    u_copy(why, wn, ask_result == 1 ? "" : ask_why[0] ? ask_why : "The emulator would not start");
    return ask_result == 1;
}

bool console_start_now(char *why, size_t wn)
{
    lock();
    bool was = running;
    if (!was) { console_mode = true; menu_open = true; }
    ask_result = 0;
    ask = 3;
    unlock();
    if (!was) ensure_thread();
    for (int i = 0; i < 800 && !ask_result; i++) sys_sleep_ms(10);
    u_copy(why, wn, ask_why);
    return ask_result == 1;
}

void console_stop(void)
{
    if (!running && !thr) return;
    want_stop = true;
    if (thr) { sys_thread_join(thr); thr = NULL; }
    running = false;
}

bool console_playing(void) { return running && playing; }

int console_state(char *text, size_t n)
{
    if (!running) { u_copy(text, n, closed_by_user ? "The PC's window was closed" : "The console is not open"); return CON_IDLE; }
    if (playing)
    {
        if (link_lost && !menu_open) snprintf(text, n, "Link lost (%s waits)", play_name);
        else if (menu_open) snprintf(text, n, "Menu (%s paused)", play_name);
        else if (playing == 2 && omsx_err[0]) snprintf(text, n, "%s: %s", play_name, omsx_err);
        else snprintf(text, n, "%s", play_name);
        return menu_open ? CON_MENU : CON_PLAYING;
    }
    snprintf(text, n, "%s", status[0] ? status : "The menu on the PC");
    return status[0] ? CON_ERROR : CON_MENU;
}

bool console_shot(const char *path)
{
    if (!running) return false;
    if (menu_open || !playing || playing == 2) return png_write(path, fb, MW, MH, 1, 1);
    return pic_w && png_write(path, pic, pic_w, pic_h, 1, 1);
}

unsigned console_frames(void) { return frames; }
