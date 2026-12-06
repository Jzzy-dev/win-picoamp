// ptvconv.h - PicoTube's movies, made on this PC: a video file, or a link
// yt-dlp can fetch (YouTube ...), to NAME.PTV (the pictures, ptvwrite.c) and
// NAME.PTV with its sound inside (and NAME.MP3, the sound alone, if asked), with ffmpeg. And the outbox: movies this PC hands to
// the cartridge, which fetches them to its card's /MOVIES (msxlink.c).
#pragma once
#include <stdbool.h>
#include <stdint.h>

// ---- the programs it needs
typedef struct { char path[1024]; char version[96]; bool ok; } ptv_tool;
typedef struct
{
    ptv_tool ffmpeg, ffprobe;       // needed
    ptv_tool python;                // only for yt-dlp as a Python module
    ptv_tool ytdlp;                 // for links: yt-dlp.exe, or python -m yt_dlp
    bool ytdlp_module;
    ptv_tool deno, node;            // YouTube's JavaScript challenge (yt-dlp 2025.11 on): Deno, else Node 20+
} ptv_tools;
void ptvconv_check(ptv_tools *t);   // runs them (a second or so)
// the command line that installs or updates yt-dlp with Python's pip ("": no Python)
void ptvconv_pip_cmd(const ptv_tools *t, char *out, int n);

// ---- converting
typedef struct
{
    char   src[2048];               // a file, or a link (http:// or https://)
    char   out_dir[1024];
    char   mode[8];                 // s8, s5, s5l
    int    bright, still;
    double fps;                     // 25
    int    kbps;                    // the sound's MP3 bit rate (96)
    bool   keep_mp3;                // also NAME.MP3: the sound on its own (it is inside NAME.PTV too)
    bool   keep_borders;            // false: black borders in the video (4:3 in 16:9 ...) cut away first
    int    max_kbs;                 // at most so many KB a second (0: no limit; 64: the WiFi)
    char   id[32];                  // PicoTube asked (a YouTube video's id): it plays it while it is made
    bool   preview;                 // PicoTube's preview (History\, the last 5): no question to send it
} ptv_job;

enum { PTV_IDLE, PTV_DOWNLOAD, PTV_SOUND, PTV_PICTURES, PTV_DONE, PTV_FAILED, PTV_CANCELLED };
typedef struct
{
    int  phase, pct;                // pct: of this phase
    char msg[300];
    char borders[80];               // "black borders cut: 1440x1080 of 1920x1080", "" (none, or kept)
    char name[96];                  // NAME (of NAME.PTV)
    char ptv[1100], mp3[1100];      // when done (mp3 "": none asked, or the video had no sound)
    bool link, sound;               // it came from a link; the movie has sound
    uint32_t pictures, length_ms;
    // while it is made: the file so far (flushed now and then), how far it is
    char id[32], part[1200];
    uint32_t made_ms, dur_ms, pics_t0;
    bool ready;                     // PicoTube can start it now: it will not catch up
    bool preview;                   // (ptv_job's)
} ptv_state;

bool ptvconv_is_link(const char *s);
const char *ptvconv_default_dir(void);    // Videos\PicoTube
bool ptvconv_start(const ptv_job *j);     // false: one is already busy
void ptvconv_state(ptv_state *s);
void ptvconv_moved(const char *ptv);      // the made movie is elsewhere now (PicoTube's keep)
// a preview made before (PicoTube's history): as if just made, for yt/file (false: one is busy)
bool ptvconv_adopt(const char *id, const char *ptv, const char *name, uint32_t ms);
void ptvconv_cancel(void);
bool ptvconv_busy(void);
// yt-dlp: a search (or a link: the video, or a playlist's) -> "y ID MS TITLE\n" a
// video, page (1, 2, ...) of max each; -1: failed (err says)
int  ptvconv_search(const char *q, int page, int max, char *out, int n, char *err, int en);
void ptvconv_safe_name(const char *utf8, char *out, int n);   // for the card and the MSX's font

// ---- the outbox (kept in the config folder, picotube_outbox.txt)
typedef struct { char name[96]; char path[1100]; uint64_t size, sent; bool fetching; } ptv_out;
void ptvconv_outbox_add(const char *path);
int  ptvconv_outbox_list(ptv_out *o, int max);
int  ptvconv_outbox_text(char *out, int n);   // "<size> TAB <name>" a line, for the cartridge
bool ptvconv_outbox_path(const char *name, char *path, int n, uint64_t *size);
void ptvconv_outbox_sent(const char *name, uint64_t upto, bool fetching);   // (msxlink: how far it got)
void ptvconv_outbox_done(const char *name);   // the cartridge has it
void ptvconv_outbox_remove(int i);
