// vesp.h - PicoTube's USB cable: this PC as the cartridge's ESP (vesp.c). The
// PicoVerse 2350 with PicoTube 1.7 on a USB cable: its network goes through this
// PC (TCP, DNS, UDP), at USB's speed instead of its ESP-01's 75 KB/s.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void vesp_start(void);                    // looks for the cartridge's USB serial port, all the time
void vesp_stop(void);
bool vesp_connected(void);
void vesp_state(char *out, size_t n);     // a line for the screen
void vesp_counts(uint64_t *bytes, uint32_t *requests);
// a question about the cartridge's card (PicoTube 1.9 or later, on the cable):
//   "V" its partitions, "L 0:/MOVIES\tFROM" a folder, "D 0:/MOVIES/X.PTV" deletes one
bool vesp_card(const char *q, char *out, size_t cap, unsigned timeout_ms);
