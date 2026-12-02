// vcap_win32.c - the screen or a window, for PicoTube (see vcap.h)
//
// Taken from the screen as Windows shows it (the desktop's own picture), so a
// browser's or a player's video comes along; a window must be visible for it
// (a part covered by another window shows that one).
//
// Once a picture (vcap_next) the screen is taken whole:
//  - Desktop Duplication (DXGI): Windows hands the desktop over as the
//    graphics card has it, only when it changed; copied to a texture the CPU
//    can read. Cheap, and without the mouse pointer.
//  - else GDI: a BitBlt of the window's or monitor's rectangle (slower: the
//    desktop is read back from the graphics card for it).
// The grabs then scale a part of that frame themselves (an average of up to
// 6 x 6 pixels for each one out), so the part that moves and the picture
// come from the same frame.
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <dwmapi.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vcap.h"
#include "vscale.h"

struct vcap
{
    HWND hwnd;                  // NULL: a monitor
    RECT mon;                   // the monitor's rectangle (screen coordinates)

    // the frame: BGRA, fw x fh, its top left at (fx, fy) on the screen
    const uint8_t *frame;
    int pitch, fw, fh, fx, fy;
    char kind;

    // DXGI
    ID3D11Device *dev;
    ID3D11DeviceContext *ctx;
    IDXGIOutputDuplication *dup;
    ID3D11Texture2D *stage;
    bool mapped, have_frame;
    RECT out_rect;              // the duplicated output's rectangle
    DWORD dxgi_retry;           // after a failure: GDI until then

    // GDI
    HDC mem;
    HBITMAP dib;
    void *bits;
    int dw, dh;
};

// ---------------------------------------------------------------- the list
typedef struct { vcap_source *out; int max, n, mon; } enum_ctx;

static BOOL CALLBACK mon_cb(HMONITOR m, HDC dc, LPRECT r, LPARAM lp)
{
    (void)dc;
    enum_ctx *e = (enum_ctx *)lp;
    e->mon++;
    if (e->n >= e->max) return FALSE;
    MONITORINFO mi = { sizeof mi };
    GetMonitorInfoW(m, &mi);
    vcap_source *s = &e->out[e->n++];
    bool prim = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
    if (prim) snprintf(s->id, sizeof s->id, "screen");
    else snprintf(s->id, sizeof s->id, "monitor%d", e->mon);
    snprintf(s->name, sizeof s->name, "%s screen %ldx%ld", prim ? "The whole" : "Another", r->right - r->left, r->bottom - r->top);
    return TRUE;
}

static bool cloaked(HWND h)
{
    int c = 0;
    return SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &c, sizeof c)) && c;
}

static BOOL CALLBACK win_cb(HWND h, LPARAM lp)
{
    enum_ctx *e = (enum_ctx *)lp;
    if (e->n >= e->max) return FALSE;
    if (!IsWindowVisible(h) || IsIconic(h) || cloaked(h)) return TRUE;
    if (GetWindow(h, GW_OWNER)) return TRUE;
    LONG ex = GetWindowLongW(h, GWL_EXSTYLE);
    if (ex & WS_EX_TOOLWINDOW) return TRUE;
    RECT r;
    GetClientRect(h, &r);
    if (r.right - r.left < 160 || r.bottom - r.top < 120) return TRUE;
    wchar_t t[200];
    if (GetWindowTextW(h, t, 200) <= 0) return TRUE;
    vcap_source *s = &e->out[e->n++];
    snprintf(s->id, sizeof s->id, "w%llu", (unsigned long long)(uintptr_t)h);
    WideCharToMultiByte(CP_UTF8, 0, t, -1, s->name, (int)sizeof s->name, NULL, NULL);
    s->name[sizeof s->name - 1] = 0;
    return TRUE;
}

int vcap_list(vcap_source *out, int max)
{
    enum_ctx e = { out, max, 0, 0 };
    EnumDisplayMonitors(NULL, NULL, mon_cb, (LPARAM)&e);
    for (int i = 1; i < e.n; i++)       // the primary first
        if (!strcmp(out[i].id, "screen")) { vcap_source t = out[0]; out[0] = out[i]; out[i] = t; break; }
    EnumWindows(win_cb, (LPARAM)&e);
    return e.n;
}

// ---------------------------------------------------------------- open
typedef struct { int want, at; RECT r; bool found; } mon_find;
static BOOL CALLBACK find_cb(HMONITOR m, HDC dc, LPRECT r, LPARAM lp)
{
    (void)dc;
    mon_find *f = (mon_find *)lp;
    f->at++;
    MONITORINFO mi = { sizeof mi };
    GetMonitorInfoW(m, &mi);
    bool prim = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
    if ((f->want == 0 && prim) || f->at == f->want) { f->r = *r; f->found = true; return FALSE; }
    return TRUE;
}

vcap *vcap_open(const char *id)
{
    vcap *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    if (id[0] == 'w')
    {
        c->hwnd = (HWND)(uintptr_t)strtoull(id + 1, NULL, 10);
        if (!IsWindow(c->hwnd)) { free(c); return NULL; }
    }
    else
    {
        mon_find f = { 0, 0, { 0, 0, 0, 0 }, false };
        if (!strncmp(id, "monitor", 7)) f.want = atoi(id + 7);
        EnumDisplayMonitors(NULL, NULL, find_cb, (LPARAM)&f);
        if (!f.found) { free(c); return NULL; }
        c->mon = f.r;
    }
    c->kind = 'G';
    return c;
}

// the source's rectangle on the screen now
static bool rect_of(vcap *c, RECT *r)
{
    if (!c->hwnd) { *r = c->mon; return true; }
    if (!IsWindow(c->hwnd)) return false;
    RECT cr;
    if (!GetClientRect(c->hwnd, &cr)) return false;
    POINT p = { 0, 0 };
    ClientToScreen(c->hwnd, &p);
    r->left = p.x; r->top = p.y;
    r->right = p.x + cr.right; r->bottom = p.y + cr.bottom;
    return true;
}

bool vcap_size(vcap *c, int *w, int *h)
{
    RECT r;
    if (!rect_of(c, &r)) return false;
    *w = r.right - r.left;
    *h = r.bottom - r.top;
    return true;
}

char vcap_kind(vcap *c) { return c->kind; }

// ---------------------------------------------------------------- DXGI
static void dxgi_free(vcap *c)
{
    if (c->mapped) { ID3D11DeviceContext_Unmap(c->ctx, (ID3D11Resource *)c->stage, 0); c->mapped = false; }
    if (c->stage) { ID3D11Texture2D_Release(c->stage); c->stage = NULL; }
    if (c->dup) { IDXGIOutputDuplication_Release(c->dup); c->dup = NULL; }
    if (c->ctx) { ID3D11DeviceContext_Release(c->ctx); c->ctx = NULL; }
    if (c->dev) { ID3D11Device_Release(c->dev); c->dev = NULL; }
    c->have_frame = false;
}

// the duplication of the output (monitor) with the source's middle on it
static bool dxgi_start(vcap *c, const RECT *src)
{
    dxgi_free(c);
    POINT mid = { (src->left + src->right) / 2, (src->top + src->bottom) / 2 };
    D3D_FEATURE_LEVEL fl;
    if (FAILED(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &c->dev, &fl, &c->ctx)))
        return false;
    IDXGIDevice *dd = NULL;
    IDXGIAdapter *ad = NULL;
    bool ok = false;
    if (SUCCEEDED(ID3D11Device_QueryInterface(c->dev, &IID_IDXGIDevice, (void **)&dd)) &&
        SUCCEEDED(IDXGIDevice_GetAdapter(dd, &ad)))
    {
        IDXGIOutput *o = NULL;
        for (UINT i = 0; !ok && IDXGIAdapter_EnumOutputs(ad, i, &o) == S_OK; i++)
        {
            DXGI_OUTPUT_DESC od;
            IDXGIOutput_GetDesc(o, &od);
            if (PtInRect(&od.DesktopCoordinates, mid) && od.Rotation <= DXGI_MODE_ROTATION_IDENTITY)
            {
                IDXGIOutput1 *o1 = NULL;
                if (SUCCEEDED(IDXGIOutput_QueryInterface(o, &IID_IDXGIOutput1, (void **)&o1)))
                {
                    if (SUCCEEDED(IDXGIOutput1_DuplicateOutput(o1, (IUnknown *)c->dev, &c->dup)))
                    {
                        c->out_rect = od.DesktopCoordinates;
                        ok = true;
                    }
                    IDXGIOutput1_Release(o1);
                }
            }
            IDXGIOutput_Release(o);
        }
    }
    if (ad) IDXGIAdapter_Release(ad);
    if (dd) IDXGIDevice_Release(dd);
    if (!ok) dxgi_free(c);
    return ok;
}

// the newest desktop into the staging texture (when it changed); false: no
// frame from DXGI
static bool dxgi_next(vcap *c, const RECT *src, bool first)
{
    if (c->dup)
    {
        POINT mid = { (src->left + src->right) / 2, (src->top + src->bottom) / 2 };
        if (!PtInRect(&c->out_rect, mid)) dxgi_free(c);          // moved to another monitor
    }
    if (!c->dup)
    {
        if (GetTickCount() - c->dxgi_retry < 2000 && c->dxgi_retry) return false;
        if (!dxgi_start(c, src)) { c->dxgi_retry = GetTickCount() | 1; return false; }
        first = true;
    }
    DXGI_OUTDUPL_FRAME_INFO fi;
    IDXGIResource *res = NULL;
    HRESULT hr = IDXGIOutputDuplication_AcquireNextFrame(c->dup, first || !c->have_frame ? 200 : 0, &fi, &res);
    if (hr == DXGI_ERROR_WAIT_TIMEOUT) return c->have_frame;      // nothing changed: the last one
    if (FAILED(hr))
    {
        // (access lost: a mode change, the lock screen, a full-screen game ...)
        dxgi_free(c);
        c->dxgi_retry = GetTickCount() | 1;
        return false;
    }
    bool ok = false;
    ID3D11Texture2D *tex = NULL;
    if (fi.LastPresentTime.QuadPart == 0 && c->have_frame)
        ok = true;                                                  // only the pointer moved
    else if (SUCCEEDED(IDXGIResource_QueryInterface(res, &IID_ID3D11Texture2D, (void **)&tex)))
    {
        D3D11_TEXTURE2D_DESC d;
        ID3D11Texture2D_GetDesc(tex, &d);
        if (d.Format == DXGI_FORMAT_B8G8R8A8_UNORM)
        {
            if (c->mapped) { ID3D11DeviceContext_Unmap(c->ctx, (ID3D11Resource *)c->stage, 0); c->mapped = false; }
            D3D11_TEXTURE2D_DESC sd;
            if (c->stage) ID3D11Texture2D_GetDesc(c->stage, &sd);
            if (!c->stage || sd.Width != d.Width || sd.Height != d.Height)
            {
                if (c->stage) { ID3D11Texture2D_Release(c->stage); c->stage = NULL; }
                sd = d;
                sd.MipLevels = 1;
                sd.ArraySize = 1;
                sd.SampleDesc.Count = 1;
                sd.SampleDesc.Quality = 0;
                sd.Usage = D3D11_USAGE_STAGING;
                sd.BindFlags = 0;
                sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                sd.MiscFlags = 0;
                ID3D11Device_CreateTexture2D(c->dev, &sd, NULL, &c->stage);
            }
            if (c->stage)
            {
                ID3D11DeviceContext_CopyResource(c->ctx, (ID3D11Resource *)c->stage, (ID3D11Resource *)tex);
                c->have_frame = true;
                ok = true;
            }
        }
        ID3D11Texture2D_Release(tex);
    }
    IDXGIResource_Release(res);
    IDXGIOutputDuplication_ReleaseFrame(c->dup);
    if (!ok) { dxgi_free(c); c->dxgi_retry = GetTickCount() | 1; }
    return ok;
}

// ---------------------------------------------------------------- vcap_next
bool vcap_next(vcap *c)
{
    RECT r;
    if (!rect_of(c, &r)) return false;
    c->frame = NULL;

    if (dxgi_next(c, &r, false))
    {
        if (!c->mapped)
        {
            D3D11_MAPPED_SUBRESOURCE m;
            if (FAILED(ID3D11DeviceContext_Map(c->ctx, (ID3D11Resource *)c->stage, 0, D3D11_MAP_READ, 0, &m)))
            {
                dxgi_free(c);
                c->dxgi_retry = GetTickCount() | 1;
                goto gdi;
            }
            c->mapped = true;
            c->frame = m.pData;
            c->pitch = (int)m.RowPitch;
        }
        else
        {
            // (still mapped from the last picture: the same frame)
            D3D11_MAPPED_SUBRESOURCE m;
            ID3D11DeviceContext_Unmap(c->ctx, (ID3D11Resource *)c->stage, 0);
            c->mapped = false;
            if (FAILED(ID3D11DeviceContext_Map(c->ctx, (ID3D11Resource *)c->stage, 0, D3D11_MAP_READ, 0, &m))) goto gdi;
            c->mapped = true;
            c->frame = m.pData;
            c->pitch = (int)m.RowPitch;
        }
        c->fw = c->out_rect.right - c->out_rect.left;
        c->fh = c->out_rect.bottom - c->out_rect.top;
        c->fx = c->out_rect.left;
        c->fy = c->out_rect.top;
        c->kind = 'D';
        return true;
    }

gdi:
    {
        int w = r.right - r.left, h = r.bottom - r.top;
        if (w <= 0 || h <= 0) return false;
        HDC scr = GetDC(NULL);
        if (!scr) return false;
        if (!c->mem || c->dw != w || c->dh != h)
        {
            if (c->dib) DeleteObject(c->dib);
            if (c->mem) DeleteDC(c->mem);
            c->dib = NULL;
            BITMAPINFO bi;
            memset(&bi, 0, sizeof bi);
            bi.bmiHeader.biSize = sizeof bi.bmiHeader;
            bi.bmiHeader.biWidth = w;
            bi.bmiHeader.biHeight = -h;
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            bi.bmiHeader.biCompression = BI_RGB;
            c->mem = CreateCompatibleDC(scr);
            c->dib = c->mem ? CreateDIBSection(scr, &bi, DIB_RGB_COLORS, &c->bits, NULL, 0) : NULL;
            if (!c->dib) { ReleaseDC(NULL, scr); if (c->mem) DeleteDC(c->mem); c->mem = NULL; return false; }
            SelectObject(c->mem, c->dib);
            c->dw = w;
            c->dh = h;
        }
        BOOL ok = BitBlt(c->mem, 0, 0, w, h, scr, r.left, r.top, SRCCOPY);
        ReleaseDC(NULL, scr);
        if (!ok) return false;
        GdiFlush();
        c->frame = c->bits;
        c->pitch = w * 4;
        c->fw = w;
        c->fh = h;
        c->fx = r.left;
        c->fy = r.top;
        c->kind = 'G';
        return true;
    }
}

// ---------------------------------------------------------------- the grabs
// (px, py, cw x ch) of the source -> w x h RGB, from the frame (vscale.c)
bool vcap_grab_part(vcap *c, uint8_t *rgb, int w, int h, int px, int py, int cw, int ch)
{
    RECT r;
    if (!c->frame || !rect_of(c, &r)) return false;
    return vscale_bgra(c->frame, c->pitch, c->fw, c->fh, r.left + px - c->fx, r.top + py - c->fy, cw, ch, rgb, w, h);
}

bool vcap_grab(vcap *c, uint8_t *rgb, int w, int h)
{
    int sw, sh;
    if (!vcap_size(c, &sw, &sh)) return false;
    return vcap_grab_part(c, rgb, w, h, 0, 0, sw, sh);
}

void vcap_close(vcap *c)
{
    if (!c) return;
    dxgi_free(c);
    if (c->dib) DeleteObject(c->dib);
    if (c->mem) DeleteDC(c->mem);
    free(c);
}
