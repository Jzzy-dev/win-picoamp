// vscale.c - a part of a BGRA frame, scaled down to RGB (see vscale.h)
#include <stddef.h>
#include "vscale.h"

bool vscale_bgra(const uint8_t *frame, int pitch, int fw, int fh, int x0, int y0, int cw, int ch,
                 uint8_t *rgb, int w, int h)
{
    if (!frame || w <= 0 || h <= 0 || w > 400 || cw <= 0 || ch <= 0 || fw <= 0 || fh <= 0) return false;
    int xs[400][6], nxs[400];
    for (int i = 0; i < w; i++)
    {
        int a = x0 + (int)((long)i * cw / w), b = x0 + (int)((long)(i + 1) * cw / w);
        if (b <= a) b = a + 1;
        int n = b - a < 6 ? b - a : 6;
        nxs[i] = n;
        for (int k = 0; k < n; k++)
        {
            int x = a + (b - a) * k / n + (b - a) / (2 * n);
            xs[i][k] = x < 0 ? 0 : x >= fw ? fw - 1 : x;
        }
    }
    for (int j = 0; j < h; j++)
    {
        int a = y0 + (int)((long)j * ch / h), b = y0 + (int)((long)(j + 1) * ch / h);
        if (b <= a) b = a + 1;
        int ny = b - a < 6 ? b - a : 6;
        int ys[6];
        for (int k = 0; k < ny; k++)
        {
            int y = a + (b - a) * k / ny + (b - a) / (2 * ny);
            ys[k] = y < 0 ? 0 : y >= fh ? fh - 1 : y;
        }
        for (int i = 0; i < w; i++)
        {
            unsigned sr = 0, sg = 0, sb = 0, n = 0;
            for (int ky = 0; ky < ny; ky++)
            {
                const uint8_t *row = frame + (size_t)ys[ky] * (size_t)pitch;
                for (int kx = 0; kx < nxs[i]; kx++)
                {
                    const uint8_t *p = row + xs[i][kx] * 4;
                    sb += p[0]; sg += p[1]; sr += p[2];
                    n++;
                }
            }
            uint8_t *o = rgb + ((size_t)j * w + i) * 3;
            o[0] = (uint8_t)(sr / n);
            o[1] = (uint8_t)(sg / n);
            o[2] = (uint8_t)(sb / n);
        }
    }
    return true;
}
