// gamelink.h - the game link: a game runs here in the blueMSX emulator core
// (retrohost.c, a window of its own), its picture and sound on this PC, and the MSX on the USB cable is its keyboard and joysticks
// (PicoAmp for MSX's Game link page, engine 0.26: the cartridge's request 0xF0).
//
// The MSX asks (the first byte):
//   1 INPUT   11 keyboard matrix rows, joystick port A, port B (a 0 bit is pressed)
//   2 LIST    u16 first, u8 count: the games in the games folder
//   3 START   u16 game: the emulator starts with it (one that runs closes first)
//   4 STOP    the emulator closes
//   5 STATUS
// and gets: the same byte, u8 state (GL_xxx), the status text (0-terminated);
// LIST then u16 games in all, u8 here, the names (0-terminated each).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { GL_IDLE = 0, GL_RUNNING = 1, GL_NOEMU = 2, GL_NOGAMES = 3 };

// a request from the cartridge: the answer in out (at most cap bytes), its length
size_t gamelink_request(const uint8_t *a, size_t n, uint8_t *out, size_t cap);
void   gamelink_stop(void);                       // (PicoAmp closes: the game too)
bool   gamelink_shot(const char *path);           // the game's picture now as a PNG (the tests)
unsigned gamelink_frames(void);                   // frames the emulator ran
const char *gamelink_games_dir(void);             // the games folder now
