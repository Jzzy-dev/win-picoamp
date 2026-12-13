// gamelink.c - see gamelink.h. The requests of the PicoVerse's game link (the cartridge's own,
// F0h): PicoAmp for MSX's Game link page (K: the list, start, stop, the keys) and the link
// firmware's console (LINK.ROM: its hello and the keys; the menu is on the PC, console.c).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gamelink.h"
#include "config.h"
#include "console.h"
#include "sys.h"
#include "util.h"

#define MAX_GAMES   2000
#define NAME_MAX_MSX 38         // (the MSX's list: 40 columns)

static sys_mutex *mx;
static char last_error[200];
static char **games;
static int n_games;
static uint32_t listed_at;

static void lock(void) { if (!mx) mx = sys_mutex_new(); sys_lock(mx); }
static void unlock(void) { sys_unlock(mx); }

const char *gamelink_games_dir(void) { return console_games_dir(); }

static bool game_file(const char *n)
{
    const char *e = strrchr(n, '.');
    if (!e) return false;
    static const char *const ext[] = { ".rom", ".mx1", ".mx2", ".ri", ".dsk", ".cas", ".col", ".sg", ".sc", ".sf", ".m3u", ".zip", NULL };
    for (int i = 0; ext[i]; i++) if (!u_stricmp(e, ext[i])) return true;
    return false;
}

static char *dup(const char *s) { size_t l = strlen(s) + 1; char *d = malloc(l); if (d) memcpy(d, s, l); return d; }
static int by_name(const void *a, const void *b) { return u_stricmp(*(char *const *)a, *(char *const *)b); }

static void list_games(void)
{
    for (int i = 0; i < n_games; i++) free(games[i]);
    free(games);
    games = NULL;
    n_games = 0;
    sys_dirent *d;
    int c;
    if (!sys_list_dir(gamelink_games_dir(), &d, &c)) return;
    games = calloc((size_t)(c ? c : 1), sizeof *games);
    for (int i = 0; i < c && n_games < MAX_GAMES; i++)
        if (!d[i].is_dir && game_file(d[i].name)) games[n_games++] = dup(d[i].name);
    sys_free_dir(d, c);
    qsort(games, (size_t)n_games, sizeof *games, by_name);
    listed_at = sys_millis();
}

static int state_now(char *text, size_t n)
{
    char t[160];
    int c = console_state(t, sizeof t);
    if (c == CON_PLAYING) { snprintf(text, n, "%s", t); return GL_RUNNING; }
    if (c == CON_MENU || c == CON_ERROR) { snprintf(text, n, "%s", t); return GL_IDLE; }
    char core[1024];
    if (!console_core(core, sizeof core, NULL, 0)) { snprintf(text, n, "No emulator core: bluemsx_libretro in PicoAmp's Cores folder"); return GL_NOEMU; }
    if (last_error[0]) { snprintf(text, n, "%s", last_error); return GL_NOEMU; }
    if (!n_games || sys_millis() - listed_at > 10000u) list_games();
    if (!n_games) { snprintf(text, n, "No games in %s", gamelink_games_dir()); return GL_NOGAMES; }
    snprintf(text, n, "%d games", n_games);
    return GL_IDLE;
}

size_t gamelink_request(const uint8_t *a, size_t n, uint8_t *out, size_t cap)
{
    if (!n || cap < 64) return 0;
    lock();
    uint8_t op = a[0];
    char text[200];
    if (op == 1 && n >= 12) console_input(a + 1, n > 12 ? a[12] : 0xFF, n > 13 ? a[13] : 0xFF, n >= 17 ? a + 14 : NULL);
    else if (op == 2)
    {
        unsigned first = n >= 3 ? (unsigned)(a[1] | a[2] << 8) : 0;
        if (first == 0 || !n_games) list_games();
        if (!console_playing()) last_error[0] = 0;
    }
    else if (op == 3 && n >= 3)
    {
        if (!n_games) list_games();
        int g = a[1] | a[2] << 8;
        last_error[0] = 0;
        if (g >= n_games) u_copy(last_error, sizeof last_error, "No such game");
        else
        {
            char file[2048];
            u_join(file, sizeof file, gamelink_games_dir(), games[g]);
            unlock();
            char why[200];
            bool ok = console_play(file, why, sizeof why);
            lock();
            if (!ok) u_copy(last_error, sizeof last_error, why);
        }
    }
    else if (op == 4) { console_stop(); last_error[0] = 0; }
    else if (op == 6 && n >= 4) console_hello(a + 1, n >= 5 && a[4]);   // the link firmware's console: its ID bytes (then 1: just started)
    // 8 KMENU, PicoAmp for MSX's K page (its own menu): the MSX's ID bytes, act, item, arg; the console as
    // for the hello, then the values (console_kmenu). 9 KFILES: act, item, u16 index (console_kfiles)
    else if (op == 8 && n >= 7 && a[4] != 3) console_hello(a + 1, false);
    int st = state_now(text, sizeof text);
    size_t k = 0;
    out[k++] = op;
    out[k++] = (uint8_t)st;
    size_t tl = strlen(text);
    if (tl > 79) tl = 79;
    for (size_t j = 0; j < tl; j++) out[k++] = (uint8_t)text[j] >= 32 && (uint8_t)text[j] < 127 ? (uint8_t)text[j] : '?';
    out[k++] = 0;
    if ((op == 8 && n >= 7) || (op == 9 && n >= 5))
    {
        size_t room = cap - k > 700 - k ? 700 - k : cap - k;        // (the engine keeps 720)
        unlock();
        if (op == 8) k += console_kmenu(a[4], a[5], a[6], out + k, room);
        else k += console_kfiles(a[1], a[2], (unsigned)(a[3] | a[4] << 8), out + k, room);
        lock();
    }
    if (op == 2)
    {
        unsigned first = n >= 3 ? (unsigned)(a[1] | a[2] << 8) : 0;
        unsigned count = n >= 4 ? a[3] : 16;
        if (count > 16) count = 16;
        out[k++] = (uint8_t)n_games;
        out[k++] = (uint8_t)(n_games >> 8);
        size_t here_at = k++;
        uint8_t here = 0;
        for (unsigned i = first; i < (unsigned)n_games && here < count; i++)
        {
            const char *g = games[i];
            size_t l = strlen(g);
            if (l > NAME_MAX_MSX) l = NAME_MAX_MSX;
            if (k + l + 1 > cap) break;
            for (size_t j = 0; j < l; j++) out[k++] = (uint8_t)g[j] >= 32 && (uint8_t)g[j] < 127 ? (uint8_t)g[j] : '?';
            out[k++] = 0;
            here++;
        }
        out[here_at] = here;
    }
    unlock();
    return k;
}

void gamelink_stop(void) { console_stop(); }
bool gamelink_shot(const char *path) { return console_shot(path); }
unsigned gamelink_frames(void) { return console_frames(); }
