// retrohost.c - see retrohost.h. A small libretro frontend: the core is loaded at run
// time (LoadLibrary / dlopen); console.c runs it a frame at a time (about 60 frames a
// second for NTSC MSX machines) and shows its picture; its sound goes to a miniaudio
// device of its own.
//
// The keys: blueMSX reads the PC keyboard keys RETROK_xxx, each standing for one key of
// the MSX (its libretro.c, btn_map). matrix_key[][] is that table turned around, from the
// MSX's own key matrix (blueMSX's MsxPPI.c, ROW0 .. ROW10): the MSX's row and bit to the
// RETROK key blueMSX looks for. CODE (row 6 bit 4) has no key in blueMSX's libretro core.
// The joysticks: RetroPad 0 and 1, up/down/left/right, A (button 1), B (button 2).
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "retrohost.h"
#include "libretro.h"
#include "miniaudio.h"
#include "sys.h"
#include "util.h"
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

static const uint16_t matrix_key[11][8] = {
    { RETROK_0, RETROK_1, RETROK_2, RETROK_3, RETROK_4, RETROK_5, RETROK_6, RETROK_7 },
    { RETROK_8, RETROK_9, RETROK_MINUS, RETROK_EQUALS, RETROK_BACKSLASH, RETROK_BACKQUOTE, RETROK_LEFTBRACKET, RETROK_SEMICOLON },
    { RETROK_QUOTE, RETROK_RIGHTBRACKET, RETROK_COMMA, RETROK_PERIOD, RETROK_SLASH, RETROK_UNDERSCORE, RETROK_a, RETROK_b },
    { RETROK_c, RETROK_d, RETROK_e, RETROK_f, RETROK_g, RETROK_h, RETROK_i, RETROK_j },
    { RETROK_k, RETROK_l, RETROK_m, RETROK_n, RETROK_o, RETROK_p, RETROK_q, RETROK_r },
    { RETROK_s, RETROK_t, RETROK_u, RETROK_v, RETROK_w, RETROK_x, RETROK_y, RETROK_z },
    { RETROK_LSHIFT, RETROK_LCTRL, RETROK_LALT, RETROK_CAPSLOCK, RETROK_UNKNOWN, RETROK_F1, RETROK_F2, RETROK_F3 },
    { RETROK_F4, RETROK_F5, RETROK_ESCAPE, RETROK_TAB, RETROK_END, RETROK_BACKSPACE, RETROK_PAGEUP, RETROK_RETURN },
    { RETROK_SPACE, RETROK_HOME, RETROK_INSERT, RETROK_DELETE, RETROK_LEFT, RETROK_UP, RETROK_DOWN, RETROK_RIGHT },
    { RETROK_KP_MULTIPLY, RETROK_KP_PLUS, RETROK_KP_DIVIDE, RETROK_KP0, RETROK_KP1, RETROK_KP2, RETROK_KP3, RETROK_KP4 },
    { RETROK_KP5, RETROK_KP6, RETROK_KP7, RETROK_KP8, RETROK_KP9, RETROK_KP_MINUS, RETROK_KP_PERIOD, RETROK_KP_ENTER },
};
static uint8_t key_row[RETROK_LAST], key_bit[RETROK_LAST];     // (row 0xFF: no MSX key)

// the core's functions
typedef struct
{
    void *lib;
    void (*init)(void);
    void (*deinit)(void);
    void (*set_environment)(retro_environment_t);
    void (*set_video_refresh)(retro_video_refresh_t);
    void (*set_audio_sample)(retro_audio_sample_t);
    void (*set_audio_sample_batch)(retro_audio_sample_batch_t);
    void (*set_input_poll)(retro_input_poll_t);
    void (*set_input_state)(retro_input_state_t);
    void (*set_controller_port_device)(unsigned, unsigned);
    bool (*load_game)(const struct retro_game_info *);
    void (*unload_game)(void);
    void (*get_system_av_info)(struct retro_system_av_info *);
    void (*run)(void);
} core_t;

static core_t C;
static bool is_open;
static sys_mutex *mx;
static char s_system[1024], s_save[1024];
static rh_var_t vars[24];
static char var_store[24][2][1100];
static int n_vars;
static uint8_t in_rows[11] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF }, in_a = 0xFF, in_b = 0xFF;
static uint8_t use_rows[11], use_a, use_b;      // (this frame's, taken at input_poll)
static int in_mdx, in_mdy, in_mbtn, use_mdx, use_mdy, use_mbtn;   // the mouse: moved since the last frame, its buttons
static bool var_changed;
static uint32_t *pic;                           // the newest picture, 0x00RRGGBB
static int pic_w, pic_h;
static volatile unsigned frames;
static double fps = 60.0, rate = 44100.0;

// the sound: a ring of stereo frames
#define RING (1u << 15)
static int16_t ring[RING * 2];
static volatile uint32_t r_in, r_out;
static ma_device dev;
static bool dev_on;

static void lock(void) { sys_lock(mx); }
static void unlock(void) { sys_unlock(mx); }

static void *sym(const char *n)
{
#ifdef _WIN32
    return (void *)GetProcAddress((HMODULE)C.lib, n);
#else
    return dlsym(C.lib, n);
#endif
}

static bool load_core(const char *path, char *why, size_t n)
{
#ifdef _WIN32
    int wl = MultiByteToWideChar(CP_UTF8, 0, path, -1, NULL, 0);
    wchar_t *w = malloc(sizeof *w * (size_t)wl);
    MultiByteToWideChar(CP_UTF8, 0, path, -1, w, wl);
    C.lib = LoadLibraryW(w);
    free(w);
#else
    C.lib = dlopen(path, RTLD_NOW | RTLD_LOCAL);
#endif
    if (!C.lib) { snprintf(why, n, "The emulator core would not load: %s", path); return false; }
#define S_(f, name) *(void **)&C.f = sym(name); if (!C.f) { snprintf(why, n, "Not a libretro core: %s", path); return false; }
    S_(init, "retro_init") S_(deinit, "retro_deinit") S_(set_environment, "retro_set_environment")
    S_(set_video_refresh, "retro_set_video_refresh") S_(set_audio_sample, "retro_set_audio_sample")
    S_(set_audio_sample_batch, "retro_set_audio_sample_batch") S_(set_input_poll, "retro_set_input_poll")
    S_(set_input_state, "retro_set_input_state") S_(set_controller_port_device, "retro_set_controller_port_device")
    S_(load_game, "retro_load_game") S_(unload_game, "retro_unload_game")
    S_(get_system_av_info, "retro_get_system_av_info") S_(run, "retro_run")
#undef S_
    return true;
}

static void unload_core(void)
{
    if (!C.lib) return;
#ifdef _WIN32
    FreeLibrary((HMODULE)C.lib);
#else
    dlclose(C.lib);
#endif
    memset(&C, 0, sizeof C);
}

// ---- the core's callbacks ----
static void core_log(enum retro_log_level level, const char *fmt, ...)
{
    if (level < RETRO_LOG_WARN && !getenv("PICOAMP_GAME_LOG")) return;
    va_list ap;
    va_start(ap, fmt);
    char b[512];
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    fprintf(stderr, "[game core] %s", b);
}

static int pix_fmt = RETRO_PIXEL_FORMAT_RGB565;

static bool environment(unsigned cmd, void *data)
{
    switch (cmd)
    {
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY: *(const char **)data = s_system; return true;
    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY: *(const char **)data = s_save; return true;
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
    {
        enum retro_pixel_format f = *(const enum retro_pixel_format *)data;
        if (f != RETRO_PIXEL_FORMAT_RGB565 && f != RETRO_PIXEL_FORMAT_XRGB8888) return false;
        pix_fmt = f;
        return true;
    }
    case RETRO_ENVIRONMENT_GET_LOG_INTERFACE: ((struct retro_log_callback *)data)->log = core_log; return true;
    case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS: return true;
    case RETRO_ENVIRONMENT_GET_VARIABLE:
    {
        struct retro_variable *v = data;
        for (int i = 0; v->key && i < n_vars; i++)
            if (!strcmp(v->key, vars[i].key)) { v->value = vars[i].value; return true; }
        return false;
    }
    case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE: *(bool *)data = var_changed; var_changed = false; return true;
    case RETRO_ENVIRONMENT_SET_GEOMETRY: return true;
    case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO:
    {
        const struct retro_system_av_info *a = data;
        if (a->timing.fps > 1) fps = a->timing.fps;
        return true;
    }
    default: return false;
    }
}


static void video(const void *data, unsigned w, unsigned h, size_t pitch)
{
    if (!data || !w || !h) return;      // (a duplicated frame)
    lock();
    if ((int)w != pic_w || (int)h != pic_h)
    {
        free(pic);
        pic = malloc(sizeof *pic * w * h);
        pic_w = (int)w; pic_h = (int)h;
    }
    for (unsigned y = 0; y < h; y++)
    {
        const uint8_t *row = (const uint8_t *)data + y * pitch;
        uint32_t *o = pic + y * w;
        if (pix_fmt == RETRO_PIXEL_FORMAT_XRGB8888) memcpy(o, row, w * 4);
        else
            for (unsigned x = 0; x < w; x++)
            {
                uint16_t p = ((const uint16_t *)row)[x];
                uint32_t r = (p >> 11) & 31, g = (p >> 5) & 63, b = p & 31;
                o[x] = (r << 19 | (r >> 2) << 16) | (g << 10 | (g >> 4) << 8) | (b << 3 | b >> 2);
            }
    }
    unlock();
    frames++;
}

static size_t audio_batch(const int16_t *d, size_t n)
{
    for (size_t i = 0; i < n; i++)
    {
        if (r_in - r_out >= RING) break;            // (full: the rest goes)
        uint32_t k = r_in % RING;
        ring[k * 2] = d[i * 2];
        ring[k * 2 + 1] = d[i * 2 + 1];
        r_in++;
    }
    return n;
}
static void audio_one(int16_t l, int16_t r) { int16_t s[2] = { l, r }; audio_batch(s, 1); }

static void audio_cb(ma_device *d, void *out, const void *in, ma_uint32 n)
{
    (void)d; (void)in;
    int16_t *o = out;
    for (ma_uint32 i = 0; i < n; i++)
    {
        if (r_out != r_in)
        {
            uint32_t k = r_out % RING;
            o[i * 2] = ring[k * 2];
            o[i * 2 + 1] = ring[k * 2 + 1];
            r_out++;
        }
        else o[i * 2] = o[i * 2 + 1] = 0;
    }
}

static void input_poll(void)
{
    lock();
    memcpy(use_rows, in_rows, sizeof use_rows);
    use_a = in_a;
    use_b = in_b;
    use_mdx = in_mdx; use_mdy = in_mdy; use_mbtn = in_mbtn;
    in_mdx = in_mdy = 0;
    unlock();
}

static int16_t input_state(unsigned port, unsigned device, unsigned index, unsigned id)
{
    (void)index;
    if (device == RETRO_DEVICE_KEYBOARD)
    {
        if (port || id >= RETROK_LAST || key_row[id] == 0xFF) return 0;
        return !(use_rows[key_row[id]] & (1u << key_bit[id]));
    }
    if (device == RETRO_DEVICE_JOYPAD && port < 2)
    {
        uint8_t j = port ? use_b : use_a;           // (0 bits pressed: up, down, left, right, A, B)
        int16_t m = 0;
        if (!(j & 0x01)) m |= 1 << RETRO_DEVICE_ID_JOYPAD_UP;
        if (!(j & 0x02)) m |= 1 << RETRO_DEVICE_ID_JOYPAD_DOWN;
        if (!(j & 0x04)) m |= 1 << RETRO_DEVICE_ID_JOYPAD_LEFT;
        if (!(j & 0x08)) m |= 1 << RETRO_DEVICE_ID_JOYPAD_RIGHT;
        if (!(j & 0x10)) m |= 1 << RETRO_DEVICE_ID_JOYPAD_A;
        if (!(j & 0x20)) m |= 1 << RETRO_DEVICE_ID_JOYPAD_B;
        if (id == RETRO_DEVICE_ID_JOYPAD_MASK) return m;
        return id < 16 ? (m >> id) & 1 : 0;
    }
    if (device == RETRO_DEVICE_MOUSE)       // (the core asks at the port its mouse is in)
    {
        switch (id)
        {
        case RETRO_DEVICE_ID_MOUSE_X: return (int16_t)use_mdx;
        case RETRO_DEVICE_ID_MOUSE_Y: return (int16_t)use_mdy;
        case RETRO_DEVICE_ID_MOUSE_LEFT: return use_mbtn & 1;
        case RETRO_DEVICE_ID_MOUSE_RIGHT: return (use_mbtn >> 1) & 1;
        }
    }
    return 0;
}


// ---- open, run, close (console.c's thread) ----
static void tables(void)
{
    if (mx) return;
    mx = sys_mutex_new();
    memset(key_row, 0xFF, sizeof key_row);
    for (int r = 0; r < 11; r++)
        for (int b = 0; b < 8; b++)
            if (matrix_key[r][b] != RETROK_UNKNOWN) { key_row[matrix_key[r][b]] = (uint8_t)r; key_bit[matrix_key[r][b]] = (uint8_t)b; }
}

bool rh_open(const retro_start_t *s, char *why, size_t why_n)
{
    tables();
    rh_close();
    u_copy(s_system, sizeof s_system, s->system);
    u_copy(s_save, sizeof s_save, s->save);
    n_vars = 0;
    for (int i = 0; s->vars && s->vars[i].key && n_vars < 24; i++)
    {
        u_copy(var_store[n_vars][0], sizeof var_store[0][0], s->vars[i].key);
        u_copy(var_store[n_vars][1], sizeof var_store[0][1], s->vars[i].value);
        vars[n_vars].key = var_store[n_vars][0];
        vars[n_vars].value = var_store[n_vars][1];
        n_vars++;
    }
    memset(in_rows, 0xFF, sizeof in_rows);
    in_a = in_b = 0xFF;
    in_mdx = in_mdy = in_mbtn = 0;
    var_changed = false;
    frames = 0;
    fps = 60.0;
    rate = 44100.0;
    pix_fmt = RETRO_PIXEL_FORMAT_RGB565;
    if (!load_core(s->core, why, why_n)) { unload_core(); return false; }
    C.set_environment(environment);
    C.init();
    C.set_video_refresh(video);
    C.set_audio_sample(audio_one);
    C.set_audio_sample_batch(audio_batch);
    C.set_input_poll(input_poll);
    C.set_input_state(input_state);
    struct retro_game_info gi = { s->game, NULL, 0, NULL };
    if (!C.load_game(&gi))
    {
        snprintf(why, why_n, "The emulator would not start it (its system files: %s)", s_system);
        C.deinit();
        unload_core();
        return false;
    }
    C.set_controller_port_device(0, RETRO_DEVICE_JOYPAD);
    C.set_controller_port_device(1, RETRO_DEVICE_JOYPAD);
    struct retro_system_av_info av;
    memset(&av, 0, sizeof av);
    C.get_system_av_info(&av);
    if (av.timing.fps > 1) fps = av.timing.fps;
    if (av.timing.sample_rate > 1000) rate = av.timing.sample_rate;
    r_in = r_out = 0;
    if (!s->no_audio)
    {
        ma_device_config dc = ma_device_config_init(ma_device_type_playback);
        dc.playback.format = ma_format_s16;
        dc.playback.channels = 2;
        dc.sampleRate = (ma_uint32)(rate + 0.5);
        dc.dataCallback = audio_cb;
        dc.periodSizeInMilliseconds = 20;
        dev_on = ma_device_init(NULL, &dc, &dev) == MA_SUCCESS && ma_device_start(&dev) == MA_SUCCESS;
    }
    is_open = true;
    return true;
}

bool rh_is_open(void) { return is_open; }

void rh_frame(void) { if (is_open) C.run(); }

void rh_close(void)
{
    if (!is_open) return;
    if (dev_on) { ma_device_uninit(&dev); dev_on = false; }
    C.unload_game();
    C.deinit();
    unload_core();
    is_open = false;
    lock();
    free(pic); pic = NULL; pic_w = pic_h = 0;
    unlock();
}

double rh_fps(void) { return fps; }
double rh_rate(void) { return rate; }
uint32_t rh_audio_buffered(void) { return dev_on ? r_in - r_out : 0; }

void rh_input(const uint8_t rows[11], uint8_t a, uint8_t b)
{
    tables();
    lock();
    memcpy(in_rows, rows, sizeof in_rows);
    in_a = a;
    in_b = b;
    unlock();
}

void rh_mouse(int dx, int dy, int buttons)
{
    tables();
    lock();
    in_mdx += dx;
    in_mdy += dy;
    in_mbtn = buttons;
    unlock();
}

// a core option changed while it runs (its thread: console.c's)
void rh_set_var(const char *key, const char *value)
{
    int i = 0;
    while (i < n_vars && strcmp(vars[i].key, key)) i++;
    if (i == n_vars)
    {
        if (n_vars == 24) return;
        u_copy(var_store[i][0], sizeof var_store[0][0], key);
        var_store[i][1][0] = 0;
        vars[i].key = var_store[i][0];
        vars[i].value = var_store[i][1];
        n_vars++;
    }
    else if (!strcmp(var_store[i][1], value)) return;     // (as it was)
    u_copy(var_store[i][1], sizeof var_store[0][1], value);
    vars[i].value = var_store[i][1];
    var_changed = true;
}

unsigned rh_frames(void) { return frames; }

bool rh_picture(uint32_t *out, int max_w, int max_h, int *w, int *h)
{
    tables();
    lock();
    bool ok = pic && pic_w <= max_w && pic_h <= max_h;
    if (ok)
    {
        memcpy(out, pic, sizeof *pic * (size_t)pic_w * (size_t)pic_h);
        *w = pic_w;
        *h = pic_h;
    }
    unlock();
    return ok;
}
