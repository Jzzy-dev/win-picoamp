// retrohost.h - the game link's emulator: a libretro core (blueMSX: bluemsx_libretro.dll) that
// PicoAmp loads itself. console.c runs it, a frame at a time, in its own thread and window;
// the MSX on the USB cable gives the keys and joysticks: the key matrix goes straight into the
// emulated keyboard, the joystick ports into the emulated joysticks.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct { const char *key, *value; } rh_var_t;

typedef struct
{
    const char *core;           // the core (a .dll / .so)
    const char *system;         // its system folder (blueMSX: the one with Machines in it)
    const char *save;           // where it keeps its saves (blueMSX: the machines' CMOS too)
    const char *game;           // the ROM, disk or tape
    const rh_var_t *vars;       // the core's options (bluemsx_msxtype ...), NULL key at the end
    bool no_audio;              // (the tests)
} retro_start_t;

// in the calling thread: the core with the game; false (and why) if it would not
bool rh_open(const retro_start_t *s, char *why, size_t why_n);
bool rh_is_open(void);
void rh_frame(void);                        // one frame
void rh_close(void);
double rh_fps(void);
uint32_t rh_audio_buffered(void);           // stereo frames waiting for the sound card (0: none)
double rh_rate(void);
// the MSX's keys: 11 matrix rows, joystick ports A and B (0 bits pressed)
void rh_input(const uint8_t rows[11], uint8_t port_a, uint8_t port_b);
unsigned rh_frames(void);
void rh_mouse(int dx, int dy, int buttons);         // the PC's way: right and down positive; buttons bit 0 left, 1 right
void rh_set_var(const char *key, const char *value); // a core option, while it runs
// the newest picture (0x00RRGGBB) into out (w x h at most); its size, 0 if none
bool rh_picture(uint32_t *out, int max_w, int max_h, int *w, int *h);
