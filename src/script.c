// script.c - see script.h
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vesp.h"
#include "script.h"
#include "gamelink.h"
#include "console.h"
#include "gfx.h"
#include "ui.h"
#include "audio.h"
#include "png.h"
#include "sys.h"
#include "util.h"
#include "ptvconv.h"
#include "config.h"

static bool movie_wait;   // moviewait: until the movie is made

static char    *text, *cur;
static FILE    *out;
static uint32_t until;

void script_start(const char *t, FILE *o)
{
    free(text);
    text = strdup(t);
    cur = text;
    out = o ? o : stdout;
    until = 0;
}

static int key_code(const char *k)
{
    static const struct { const char *n; int c; } names[] = {
        { "Up", K_UP }, { "Down", K_DOWN }, { "Left", K_LEFT }, { "Right", K_RIGHT }, { "Enter", K_ENTER },
        { "BS", K_BS }, { "Esc", K_ESC }, { "Space", ' ' }, { "Del", K_DEL }, { "Home", K_HOME }, { "End", K_END },
        { "PgUp", K_PGUP }, { "PgDn", K_PGDN }, { "Tab", '\t' }, { "CtrlUp", K_CTRL_UP }, { "CtrlDown", K_CTRL_DOWN },
        { "F1", K_F1 },
        { "F5", K_F5 },
    };
    for (unsigned i = 0; i < sizeof names / sizeof names[0]; i++) if (!u_stricmp(k, names[i].n)) return names[i].c;
    return (unsigned char)k[0];
}

bool script_step(void)
{
    if (!cur) return false;
    if (until && (int32_t)(sys_millis() - until) < 0) return true;
    until = 0;
    if (movie_wait)
    {
        if (ptvconv_busy()) { until = sys_millis() + 100; return true; }
        movie_wait = false;
        ptv_state s;
        ptvconv_state(&s);
        fprintf(out, "movie phase=%d name='%s' ptv='%s' mp3='%s' pictures=%u length=%u msg='%s'\n",
                s.phase, s.name, s.ptv, s.mp3, (unsigned)s.pictures, (unsigned)s.length_ms, s.msg);
        fflush(out);
    }
    char *cmd;
    while ((cmd = u_token(&cur, ";\n")))
    {
        char a[1024] = "", c[64] = "";
        cmd = u_trim(cmd);
        if (!*cmd) continue;
        char *sp = strchr(cmd, ' ');
        if (sp) { *sp = 0; u_copy(a, sizeof a, u_trim(sp + 1)); }
        if (!strcmp(cmd, "wait")) { until = sys_millis() + (uint32_t)atoi(a); if (!until) until = 1; return true; }
        else if (!strcmp(cmd, "key")) { ui_key(key_code(a)); until = sys_millis() + 20; return true; }
        else if (!strcmp(cmd, "type")) { for (char *p = a; *p; p++) ui_key((unsigned char)*p); }
        else if (!strcmp(cmd, "click"))
        {
            int mx = 0, my = 0;
            sscanf(a, "%d %d %63s", &mx, &my, c);
            if (!strcmp(c, "wheelup") || !strcmp(c, "wheeldown"))
                ui_mouse(mx, my, c[5] == 'u' ? MOUSE_WHEEL_UP : MOUSE_WHEEL_DOWN);
            else
            {
                ui_mouse(mx, my, !strcmp(c, "right") ? MOUSE_RIGHT : MOUSE_LEFT);
                ui_mouse(mx, my, MOUSE_UP);
            }
            until = sys_millis() + 20;
            return true;
        }
        else if (!strcmp(cmd, "play")) audio_play_url(a, "Script");
        else if (!strcmp(cmd, "drop")) { const char *p[1] = { a }; ui_drop(p, 1); }
        else if (!strcmp(cmd, "shot"))
        {
            int scale = 1;
            char *s2 = strchr(a, ' ');
            if (s2) { *s2 = 0; scale = atoi(s2 + 1); }
            ui_frame();
            static uint32_t rgb[GFX_MAXW * GFX_MAXH];
            gfx_to_rgb(rgb);
            // shown 4:3 as on the screen: 512 x 212 half as wide and 2.26 times as high
            int sx = scale, sy = scale;
            if (gfx_w == 512) { sx = scale > 1 ? scale / 2 : 1; sy = (scale * 192 * 2 + 211) / 212 / 2; if (sy < 1) sy = 1; }
            fprintf(out, "shot %s: %s\n", a, png_write(a, rgb, gfx_w, gfx_h, sx, sy) ? "ok" : "FAILED");
        }
        else if (!strcmp(cmd, "status"))
        {
            audio_status s;
            audio_status_get(&s);
            fprintf(out, "state=%d elapsed=%d/%d rate=%d ch=%d br=%d stream=%d buf=%d(%d%%) pl=%d/%d vol=%d title='%s' artist='%s' album='%s' err='%s' system=%d source='%s' mode=%d muted=%d\n",
                    s.state, s.elapsed, s.total, s.rate, s.channels, s.bitrate, s.stream, s.buffering, s.buf_pct,
                    s.pl_pos + 1, s.pl_count, s.volume, s.title, s.artist, s.album, s.error, s.system, s.source, s.mode, s.muted);
        }
        else if (!strcmp(cmd, "list") || !strcmp(cmd, "page"))
        {
            char *d = ui_describe(!strcmp(cmd, "list"));
            fprintf(out, "%s\n", d);
            free(d);
        }
        else if (!strcmp(cmd, "follow")) audio_follow_system();
        else if (!strcmp(cmd, "msxlink")) ui_msx_link(strcmp(a, "off") != 0);
        else if (!strcmp(cmd, "outboxadd")) ptvconv_outbox_add(a);          // outboxadd PATH: into the card's list
        else if (!strcmp(cmd, "consolestart"))                             // consolestart: the console, gamelink.ini's game at once
        {
            char why[200];
            bool ok = console_start_now(why, sizeof why);
            printf("consolestart %s %s\n", ok ? "ok" : "failed", why);
        }
        else if (!strcmp(cmd, "gameshot"))                                 // gameshot PATH: the game link's picture as a PNG
            printf("gameshot %s frames %u\n", gamelink_shot(a) ? "ok" : "none", gamelink_frames());
        else if (!strcmp(cmd, "usb")) { if (strcmp(a, "off")) vesp_start(); else vesp_stop(); }     // usb on / off: PicoTube's cable
        else if (!strcmp(cmd, "usbcard"))                                  // usbcard V | L 0:/MOVIES | D path
        {
            char *o = malloc(8192);
            if (o)
            {
                bool ok = vesp_card(a, o, 8192, 5000);
                for (char *c = o; *c; c++) if (*c == '\n') *c = '|'; else if (*c == '\t') *c = '~';
                fprintf(out, "usbcard %s: %s\n", ok ? "ok" : "none", o);
                free(o);
            }
        }
        else if (!strcmp(cmd, "usbstate"))
        {
            char m[160];
            uint64_t b;
            uint32_t r;
            vesp_state(m, sizeof m);
            vesp_counts(&b, &r);
            fprintf(out, "usb connected=%d requests=%u bytes=%llu (%s)\n", vesp_connected(), r, (unsigned long long)b, m);
        }     // msxlink on / off      // another program's music (Spotify ...)
        // PicoTube's movies: movietools | movie <file or link> | moviewait | moviesend | moviestop
        else if (!strcmp(cmd, "movietools"))
        {
            ptv_tools t;
            ptvconv_check(&t);
            fprintf(out, "tools ffmpeg=%d ffprobe=%d python=%d ytdlp=%d module=%d ('%s')\n", t.ffmpeg.ok, t.ffprobe.ok, t.python.ok, t.ytdlp.ok, t.ytdlp_module, t.ytdlp.version);
        }
        else if (!strcmp(cmd, "movie"))
        {
            ptv_job j;
            memset(&j, 0, sizeof j);
            u_copy(j.src, sizeof j.src, a);
            u_copy(j.mode, sizeof j.mode, cfg.movie_mode);
            j.bright = cfg.movie_bright;
            j.fps = 25;
            j.kbps = cfg.movie_kbps;
            j.keep_mp3 = cfg.movie_mp3;
            j.keep_borders = cfg.movie_keep_borders;
            j.max_kbs = cfg.movie_wifi > 0 ? cfg.movie_wifi : 0;
            fprintf(out, "movie start=%d\n", ptvconv_start(&j));
        }
        else if (!strcmp(cmd, "moviewait")) { movie_wait = true; until = sys_millis() + 100; return true; }
        else if (!strcmp(cmd, "moviestop")) ptvconv_cancel();
        else if (!strcmp(cmd, "moviemp3")) cfg.movie_mp3 = strcmp(a, "off") != 0;
        else if (!strcmp(cmd, "movieborders")) cfg.movie_keep_borders = !strcmp(a, "keep");     // movieborders cut | keep
        else if (!strcmp(cmd, "moviewifi")) cfg.movie_wifi = !strcmp(a, "off") ? -1 : atoi(a);   // moviewifi 64 | 48 | off
        else if (!strcmp(cmd, "moviesend"))
        {
            ptv_state s;
            ptvconv_state(&s);
            if (s.mp3[0]) ptvconv_outbox_add(s.mp3);
            if (s.ptv[0]) ptvconv_outbox_add(s.ptv);
        }
        else if (!strcmp(cmd, "where")) fprintf(out, "settings %s\n", sys_config_dir());
        else if (!strcmp(cmd, "quit")) { cur = NULL; fflush(out); return false; }
        else fprintf(out, "unknown command %s\n", cmd);
        fflush(out);
    }
    cur = NULL;
    return false;
}
