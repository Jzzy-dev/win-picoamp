// console.h - the game link console (Asgard-style): the MSX boots the PicoVerse's link
// firmware (LINK.ROM) and is from then on only a keyboard and two joysticks; PicoAmp shows,
// in a window of its own (full screen on the TV / HDMI if wanted), a menu steered from the MSX
// (the machine, BIOS, RAM mapper, sound cartridges, drives, video, the game) and then the game,
// in the blueMSX core inside PicoAmp (retrohost.c) or, for V9990 (GFX9000) and the network,
// in openMSX. Holding SELECT + STOP on the MSX opens the menu again.
//
// PicoAmp for MSX's Game link page (K) uses the same window without the menu: it chooses and
// starts the game itself (console_play).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { CON_IDLE = 0, CON_MENU = 1, CON_PLAYING = 2, CON_ERROR = 3 };

// the link firmware's hello (once a second): this MSX's ID bytes 002Bh, 002Ch, 002Dh; the console
// window opens with its menu (not again for a while after its window was closed on the PC)
void console_hello(const uint8_t id[3], bool fresh);   // (fresh: the MSX was just started)
void console_open(void);
size_t console_kmenu(uint8_t act, uint8_t id, uint8_t arg, uint8_t *out, size_t cap);    // PicoAmp for MSX's K page
size_t console_kfiles(uint8_t act, uint8_t id, unsigned index, uint8_t *out, size_t cap);                              // the window and its menu (F9 in PicoAmp's window)
// the MSX's keys (11 matrix rows, joystick ports A and B; 0 bits pressed)
void console_input(const uint8_t rows[11], uint8_t port_a, uint8_t port_b, const uint8_t *mouse);   // (mouse: the mice, X, Y; or NULL)
// PicoAmp for MSX's K page: this game now, no menu; false (and why) if it would not start
bool console_play(const char *game, char *why, size_t why_n);
// (the tests) the console with gamelink.ini's settings, its game started at once
bool console_start_now(char *why, size_t why_n);
void console_stop(void);                    // the game and the window go
bool console_playing(void);
// a line for the MSX (what the console does now) -> CON_xxx
int  console_state(char *text, size_t n);
// (the tests) the window's picture now as a PNG; frames the emulator ran
bool console_shot(const char *path);
unsigned console_frames(void);
// where the emulator core and its system files are ("" if no core); the games folder
bool console_core(char *core, size_t n, char *sys, size_t sys_n);
const char *console_games_dir(void);
