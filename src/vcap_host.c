// vcap_host.c - the test build's screen for PicoTube (see vcap.h): a moving
// test picture (colour bars, a ball, a sweeping bar) as the whole screen,
// 1280 x 720, and a "player window" of 640 x 480 with still parts around a
// moving 16:9 video (for the part that moves).
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "vcap.h"
#include "sys.h"

struct vcap { int w, h, win; };

int vcap_list(vcap_source *out, int max)
{
    int n = 0;
    if (n < max) { snprintf(out[n].id, sizeof out[n].id, "screen"); snprintf(out[n].name, sizeof out[n].name, "The whole screen 1280x720"); n++; }
    if (n < max) { snprintf(out[n].id, sizeof out[n].id, "w42"); snprintf(out[n].name, sizeof out[n].name, "Test player - film.mp4"); n++; }
    return n;
}

vcap *vcap_open(const char *id)
{
    vcap *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    if (!strcmp(id, "screen")) { c->w = 1280; c->h = 720; }
    else if (!strcmp(id, "w42")) { c->w = 640; c->h = 480; c->win = 1; }
    else { free(c); return NULL; }
    return c;
}

bool vcap_size(vcap *c, int *w, int *h) { *w = c->w; *h = c->h; return true; }
bool vcap_next(vcap *c) { (void)c; return true; }
char vcap_kind(vcap *c) { (void)c; return 'T'; }

// the video: (u, v) in 0..1023 over its width and height
static void video(int u, int v, uint32_t t, uint8_t *p)
{
    static const uint8_t bars[8][3] = { { 255, 255, 255 }, { 255, 255, 0 }, { 0, 255, 255 }, { 0, 255, 0 },
                                        { 255, 0, 255 }, { 255, 0, 0 }, { 0, 0, 255 }, { 0, 0, 0 } };
    if (v < 682) memcpy(p, bars[(u + (int)(t / 4 % 1024u)) % 1024 * 8 / 1024], 3);    // (scrolling, as video moves)
    else { uint8_t g = (uint8_t)((u + (int)(t / 4 % 1024u)) % 1024 / 4); p[0] = g; p[1] = g; p[2] = (uint8_t)(255 - g); }
    int bu = (int)(t / 2 % 1024u), bv = (int)(t / 3 % 2048u);
    if (bv >= 1024) bv = 2047 - bv;
    int du = u - bu, dv = (v - bv) * 9 / 16;
    if (du * du + dv * dv < 90 * 90) { p[0] = 255; p[1] = 128; p[2] = 0; }
    if (abs(u - (int)(t % 1024u)) < 6) p[0] = p[1] = p[2] = 255;
}

static void pixel(const vcap *c, int sx, int sy, uint32_t t, uint8_t *p)
{
    if (!c->win) { video(sx * 1024 / c->w, sy * 1024 / c->h, t, p); return; }
    // the window: a title bar and buttons (still) around a 16:9 video at
    // (40, 60) 560 x 315
    if (sx >= 40 && sx < 600 && sy >= 60 && sy < 375) { video((sx - 40) * 1024 / 560, (sy - 60) * 1024 / 315, t, p); return; }
    uint8_t g = sy < 40 ? 60 : 200;
    if (sy > 400 && sy < 440 && (sx / 40) % 2) g = 120;
    p[0] = p[1] = p[2] = g;
}

bool vcap_grab_part(vcap *c, uint8_t *rgb, int w, int h, int x, int y, int cw, int ch)
{
    uint32_t t = sys_millis();
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            pixel(c, x + (i * cw + cw / 2) / w, y + (j * ch + ch / 2) / h, t, rgb + ((size_t)j * w + i) * 3);
    return true;
}

bool vcap_grab(vcap *c, uint8_t *rgb, int w, int h) { return vcap_grab_part(c, rgb, w, h, 0, 0, c->w, c->h); }

void vcap_close(vcap *c) { free(c); }
