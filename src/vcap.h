// vcap.h - what PicoTube can show of the PC: the whole screen or a window,
// taken as it is on the screen (so a player's or a browser's video too).
// Windows: vcap_win32.c (Desktop Duplication, else GDI). The test build: vcap_host.c (a moving test
// picture).
#pragma once
#include <stdint.h>
#include <stdbool.h>

typedef struct
{
    char id[24];        // "screen", "monitor2", or "w" + a window's number
    char name[96];      // UTF-8
} vcap_source;

int  vcap_list(vcap_source *out, int max);       // the screen(s) first, then the windows

typedef struct vcap vcap;
vcap *vcap_open(const char *id);                 // NULL: not there
// its size now (a window can change); false: it is gone
bool  vcap_size(vcap *c, int *w, int *h);
// take the screen as it is now (once a picture); the grabs below scale
// parts of it. false: it is gone
bool  vcap_next(vcap *c);
// how: 'D' Windows' Desktop Duplication, 'G' GDI, 'T' the test picture
char  vcap_kind(vcap *c);
// the picture (as vcap_next took it), scaled to w x h, RGB (3 bytes a
// pixel); false: it is gone
bool  vcap_grab(vcap *c, uint8_t *rgb, int w, int h);
// a part of it (x, y, cw x ch in the source's pixels), scaled to w x h
bool  vcap_grab_part(vcap *c, uint8_t *rgb, int w, int h, int x, int y, int cw, int ch);
void  vcap_close(vcap *c);
