// vscale.h - a part of a BGRA frame, scaled down to RGB (PicoTube's capture)
#pragma once
#include <stdint.h>
#include <stdbool.h>

// (x0, y0, cw x ch) of a fw x fh BGRA frame (pitch bytes a row; the part may
// reach outside it: clipped) -> w x h RGB, each pixel out the average of up
// to 6 x 6 pixels of its part. w at most 400.
bool vscale_bgra(const uint8_t *frame, int pitch, int fw, int fh, int x0, int y0, int cw, int ch,
                 uint8_t *rgb, int w, int h);
