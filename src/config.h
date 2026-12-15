// config.h - the settings, kept in picoamp.ini in the settings folder
// (%APPDATA%\PicoAmp), as key = value lines a person can edit too.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "eq.h"

enum { SCALE_FIT = 0, SCALE_INTEGER = 1, SCALE_STRETCH = 2 };

typedef struct
{
    int    volume;           // 0..100
    bool   muted;            // (not kept: PicoAmp starts with the sound on)
    int    mode;             // MODE_REPEAT | MODE_SHUFFLE
    int8_t eq[EQ_BANDS];
    int    balance;          // 0 left .. 50 centre .. 100 right
    int    view;             // 0 spectrum, 1 scope
    char   music_dir[1024];  // the [Music] entry of the list
    char   sing_dir[1024];   // PicoSing's songs on this PC ("": the music folder)
    char   movie_dir[1024];  // PicoTube's converted movies ("": Videos\PicoTube)
    char   movie_mode[8];    // s8, s5, s5l
    char   movie_cookies[1100];  // YouTube's sign-in for yt-dlp: "" none, "firefox" (its cookies), or a cookies.txt
    int    movie_bright;     // -2 .. 3
    int    movie_kbps;       // the sound inside the movie: 128, 96, 64
    bool   movie_mp3;        // also NAME.MP3, the sound alone
    bool   movie_send;       // each new movie into the card's list without asking
    bool   movie_keep_borders;   // keep black borders (default: cut, a 4:3 film in a 16:9 video fills more)
    int    movie_wifi;       // the data rate's limit, KB/s: 64, 48, -1 none (0: not set, 64)
    char   start_path[2048]; // the list's folder when it was closed
    // the window
    int    win_x, win_y, win_w, win_h;   // client size; x = y = -1: let Windows choose
    bool   maximized, fullscreen;
    int    scale;            // SCALE_*
    bool   scanlines;
    bool   on_top;
    bool   first_run;        // there was no picoamp.ini yet
    // [clock]
    bool   clock_analog;
    bool   clock_pc_time;    // the PC's zone (else the place's, from the internet)
    int    clock_colours;    // 0 music, 1 cyan, 2 green, 3 amber, 4 red, 5 purple, 6 white
    bool   clock_spectrum;
    // [location]
    bool   loc_ip;           // the internet connection's place (ip-api.com)
    char   loc_name[160];
    double loc_lat, loc_lon;
    // [alarm]
    bool   alarm_on, alarm_weekdays;
    int    alarm_h, alarm_m;
    char   alarm_play[2048]; // a station's URL or a file
    char   alarm_name[256];
    // [news]
    bool   news_by_feed;     // the feed's order (else newest first)
    // [markets]
    int    mk_region;        // 0 Europe, 1 Americas, 2 Asia-Pacific
    int    mk_sort;          // 0 the list's order, 1 the risers first, 2 the fallers first
    int    mk_range;         // the chart's range: 0 1D .. 7 all
    int    mk_refresh;       // seconds between the prices
    char   mk_list[1024];    // My list: Yahoo Finance symbols, a comma between them
    // [cover]
    bool   cover_rows;       // five colours of its own for every row of the cover's cells (else for all)
    bool   cover_sharp;      // the cover's own picture, sharp, over the MSX's (F5); else as the MSX (8-bit)
    int    keep_logos, keep_covers;   // how many are kept (0: all)
    // [pictures]
    int    pic_saver;        // the screensaver after this many minutes without a key (0: off)
    int    pic_interval;     // seconds a picture shows in a slideshow
    bool   pic_shuffle;
    char   pic_folder[1024]; // the screensaver's folder ("": the Pictures folder)
    // [msx]
    bool   usb_off;          // PicoTube's USB cable not looked for (usb_cable = off)
    int    avsq_port;        // the MSX AV Square (openMSX) as a cartridge on the cable: 127.0.0.1:port (0: off)
    bool   msx_link;         // the MSX link: PicoAmp on the MSX plays what this PC plays (msxlink.c)
    int    msx_port;
    int    msx_kbps;         // the stream's MP3 bitrate
    // [sonos]
    char   sonos_ip[256];    // speakers to ask besides the ones that answer the search (addresses, a comma between them)
    bool   sonos_bars;       // bars that move while a Sonos room plays (its sound does not come here)
    // [games] the game link (gamelink.c): the blueMSX core plays (retrohost.c), the MSX is its keyboard and joysticks
    char   game_dir[1024];   // the games ("": MSX Games in the user's folder)
    char   game_core[1024];  // the emulator core ("": bluemsx_libretro.dll in PicoAmp's Cores folder, or next to PicoAmp)
    char   game_machine[64]; // blueMSX's machine type ("": Auto; MSX, MSX2, MSX2+, MSXturboR, or a machine's folder)
    bool   game_full;        // the game's window full screen at the start
    char   openmsx[1024];    // openmsx.exe for the console's openMSX choice ("": looked for)
    // [usdb] (PicoSing on the MSX: this PC logs in to usdb.animux.de for it when its WiFi cannot)
    char   usdb_user[128], usdb_pass[128];
} config;

extern config cfg;

void config_load(void);
void config_save(void);
const char *config_radio_dir(void);     // <settings>\Radio: the station lists
