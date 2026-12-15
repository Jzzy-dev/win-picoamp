// vesp.c - PicoTube's USB cable (see vesp.h): this PC answers as the cartridge's
// ESP-01 would (the UNAPI ESP8266 firmware's requests), with its own network.
//
// The cartridge (PicoTube 1.7) is a USB serial port (VID 2E8A, PID 000A). When
// the port is opened it says "PICOTUBE USB 1" (PicoAmp for MSX: "PICOAMP USB 1") twice a second; the answer
// "VESP 1" makes it send its ESP requests here instead of to its ESP:
//   request   [fn] [len MSB] [len LSB] [payload]
//   response  [fn] [rc] [len MSB] [len LSB] [payload]   (payload only if rc = 0)
// TCP: up to 4 connections (1-4), UDP one (SSDP for the media servers).
// TLS (PicoAmp for MSX: lyrics, markets, news ... over https): the ESP would encrypt
// what the cartridge sends; here the cartridge's plain HTTP request on such a
// connection is made by this PC's HTTPS client instead (net.c: WinHTTP), in a thread
// of its own, and its reply (status, headers, body) is what the cartridge receives.
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <setupapi.h>
#include <devguid.h>
typedef SOCKET sock_t;
#define BAD_SOCK INVALID_SOCKET
#define sock_close closesocket
#define SEND_FLAGS 0
#else
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <fcntl.h>
#include <termios.h>
#include <poll.h>
#include <unistd.h>
#include <errno.h>
typedef int sock_t;
#define BAD_SOCK (-1)
#define sock_close close
#define SEND_FLAGS MSG_NOSIGNAL
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vesp.h"
#include "sys.h"
#include "net.h"
#include "gamelink.h"
#include "config.h"

#define FN_NETSTATE 3
#define FN_UDPOPEN  8
#define FN_UDPCLOSE 9
#define FN_UDPSEND  11
#define FN_UDPRCV   12
#define FN_TCPOPEN  13
#define FN_TCPCLOSE 14
#define FN_TCPABORT 15
#define FN_TCPSTATE 16
#define FN_TCPSEND  17
#define FN_TCPRCV   18
#define FN_DNS      206

static volatile bool run, connected;
static sys_thread *th;
static sys_mutex *mx;
static char port_name[64], state[160];
static volatile uint64_t bytes_out;
static volatile uint32_t requests;

// ---------------------------------------------------------------- the serial port
#ifdef _WIN32
typedef HANDLE ser_t;
#define BAD_SER INVALID_HANDLE_VALUE

// PicoTube's USB serial ports: COMn of the devices with VID_2E8A&PID_000A
static int find_ports(char names[][16], int max)
{
    int n = 0;
    HDEVINFO h = SetupDiGetClassDevsW(&GUID_DEVCLASS_PORTS, NULL, NULL, DIGCF_PRESENT);
    if (h == INVALID_HANDLE_VALUE) return 0;
    SP_DEVINFO_DATA d;
    d.cbSize = sizeof d;
    for (DWORD i = 0; n < max && SetupDiEnumDeviceInfo(h, i, &d); i++)
    {
        wchar_t id[512] = L"";
        if (!SetupDiGetDeviceRegistryPropertyW(h, &d, SPDRP_HARDWAREID, NULL, (BYTE *)id, sizeof id - 2, NULL)) continue;
        _wcsupr(id);
        if (!wcsstr(id, L"VID_2E8A&PID_000A")) continue;
        HKEY k = SetupDiOpenDevRegKey(h, &d, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_READ);
        if (k == INVALID_HANDLE_VALUE) continue;
        wchar_t pn[32] = L"";
        DWORD sz = sizeof pn - 2, ty = 0;
        if (RegQueryValueExW(k, L"PortName", NULL, &ty, (BYTE *)pn, &sz) == ERROR_SUCCESS && pn[0])
            WideCharToMultiByte(CP_UTF8, 0, pn, -1, names[n++], 16, NULL, NULL);
        RegCloseKey(k);
    }
    SetupDiDestroyDeviceInfoList(h);
    return n;
}

static ser_t ser_open(const char *name)
{
    wchar_t w[40];
    swprintf(w, 40, L"\\\\.\\%hs", name);
    HANDLE f = CreateFileW(w, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return BAD_SER;
    SetupComm(f, 65536, 8192);
    DCB dcb;
    memset(&dcb, 0, sizeof dcb);
    dcb.DCBlength = sizeof dcb;
    GetCommState(f, &dcb);
    dcb.BaudRate = 921600;              // (USB: no real baud rate)
    dcb.ByteSize = 8;
    dcb.Parity = NOPARITY;
    dcb.StopBits = ONESTOPBIT;
    dcb.fBinary = TRUE;
    dcb.fDtrControl = DTR_CONTROL_ENABLE;   // (DTR: the cartridge knows the PC is there)
    dcb.fRtsControl = RTS_CONTROL_ENABLE;
    dcb.fOutxCtsFlow = dcb.fOutxDsrFlow = dcb.fOutX = dcb.fInX = FALSE;
    SetCommState(f, &dcb);
    EscapeCommFunction(f, SETDTR);
    PurgeComm(f, PURGE_RXCLEAR | PURGE_TXCLEAR);
    return f;
}
static void ser_close(ser_t f) { EscapeCommFunction(f, CLRDTR); CloseHandle(f); }

// bytes as they come: at least one, waiting up to ms; 0: none came; -1: the port went
static int ser_read(ser_t f, uint8_t *p, int n, unsigned ms)
{
    COMMTIMEOUTS t = { MAXDWORD, MAXDWORD, ms ? ms : 1, 0, 1000 };
    SetCommTimeouts(f, &t);
    DWORD got = 0;
    if (!ReadFile(f, p, (DWORD)n, &got, NULL)) return -1;
    return (int)got;
}
static bool ser_write(ser_t f, const uint8_t *p, int n)
{
    while (n > 0)
    {
        DWORD put = 0;
        if (!WriteFile(f, p, (DWORD)n, &put, NULL) || !put) return false;
        p += put;
        n -= (int)put;
    }
    return true;
}
#else
typedef int ser_t;
#define BAD_SER (-1)
// (elsewhere, the tests: $PICOAMP_USB, a serial device or a pty)
static int find_ports(char names[][16], int max)
{
    (void)max;
    const char *e = getenv("PICOAMP_USB");
    if (!e || !e[0]) return 0;
    snprintf(names[0], 16, "%s", e);
    return 1;
}
static ser_t ser_open(const char *name)
{
    int f = open(name, O_RDWR | O_NOCTTY);
    if (f < 0) return BAD_SER;
    struct termios t;
    if (!tcgetattr(f, &t)) { cfmakeraw(&t); tcsetattr(f, TCSANOW, &t); }
    return f;
}
static void ser_close(ser_t f) { close(f); }
static int ser_read(ser_t f, uint8_t *p, int n, unsigned ms)
{
    struct pollfd q = { f, POLLIN, 0 };
    int r = poll(&q, 1, (int)ms);
    if (r < 0) return errno == EINTR ? 0 : -1;
    if (!r) return 0;
    if (q.revents & (POLLERR | POLLNVAL)) return -1;
    ssize_t k = read(f, p, (size_t)n);
    if (k < 0) return errno == EAGAIN || errno == EINTR ? 0 : -1;
    if (k == 0) { sys_sleep_ms(20); return 0; }       // (a pty with nobody on the other side yet)
    return (int)k;
}
static bool ser_write(ser_t f, const uint8_t *p, int n)
{
    while (n > 0)
    {
        ssize_t k = write(f, p, (size_t)n);
        if (k <= 0) { if (k < 0 && (errno == EAGAIN || errno == EINTR)) { sys_sleep_ms(1); continue; } return false; }
        p += k;
        n -= (int)k;
    }
    return true;
}
#endif

// ---------------------------------------------------------------- the link: a port or the MSX AV Square
// The MSX AV Square (the cartridge in openMSX on this PC) comes as a TCP connection to
// 127.0.0.1:<av_square_port>; it says and hears the same bytes as the cartridge on its cable.
typedef struct { bool sock; ser_t f; sock_t s; } link_t;

static int link_read(link_t *l, uint8_t *p, int n, unsigned ms)
{
    if (!l->sock) return ser_read(l->f, p, n, ms);
    fd_set r;
    FD_ZERO(&r);
    FD_SET(l->s, &r);
    struct timeval tv = { (long)(ms / 1000), (long)(ms % 1000) * 1000 };
    int k = select((int)l->s + 1, &r, NULL, NULL, &tv);
    if (k < 0) return -1;
    if (k == 0) return 0;
    k = (int)recv(l->s, (char *)p, n, 0);
    return k > 0 ? k : -1;              // (0: openMSX went)
}

static bool link_write(link_t *l, const uint8_t *p, int n)
{
    if (!l->sock) return ser_write(l->f, p, n);
    while (n > 0)
    {
        int k = (int)send(l->s, (const char *)p, n, 0);
        if (k <= 0) return false;
        p += k;
        n -= k;
    }
    return true;
}

// the listening socket for the MSX AV Square (BAD when off or the port is taken)
static sock_t emu_listen(int port)
{
    sock_t s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
#ifdef _WIN32
    if (s == INVALID_SOCKET) return s;
#else
    if (s < 0) return s;
    int on = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
#endif
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((unsigned short)port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);     // (this PC only)
    if (bind(s, (struct sockaddr *)&a, sizeof a) || listen(s, 1)) { sock_close(s); return (sock_t)-1; }
    return s;
}

// an MSX AV Square that came (waiting up to ms); BAD: none
static sock_t emu_accept(sock_t ls, unsigned ms)
{
    fd_set r;
    FD_ZERO(&r);
    FD_SET(ls, &r);
    struct timeval tv = { 0, (long)ms * 1000 };
    if (select((int)ls + 1, &r, NULL, NULL, &tv) <= 0) return (sock_t)-1;
    sock_t c = accept(ls, NULL, NULL);
    if (c == (sock_t)-1) return c;
    int one = 1;
    setsockopt(c, IPPROTO_TCP, TCP_NODELAY, (const char *)&one, sizeof one);
    return c;
}

// ---------------------------------------------------------------- the network
// an https connection: the cartridge's request, then the reply from this PC's client
typedef struct
{
    char host[256];
    int port;
    char *req;                      // what the cartridge sent (a request, perhaps a body)
    size_t req_n;
    bool started;
    sys_mutex *mx;
    uint8_t *out;                   // the reply, waiting for TCP_RCV
    size_t out_n, out_cap;
    volatile bool done, stop, gone; // (done: all there; gone: the connection was closed, the thread frees it)
} tls_t;
typedef struct { sock_t s; bool used, closed; tls_t *tls; } tcp_t;
static tcp_t tcp[5];
static sock_t udp = BAD_SOCK;

static void nonblock(sock_t s)
{
#ifdef _WIN32
    u_long one = 1;
    ioctlsocket(s, FIONBIO, &one);
#else
    fcntl(s, F_SETFL, fcntl(s, F_GETFL) | O_NONBLOCK);
#endif
}

static bool would_block(void)
{
#ifdef _WIN32
    return WSAGetLastError() == WSAEWOULDBLOCK;
#else
    return errno == EAGAIN || errno == EWOULDBLOCK;
#endif
}

static size_t avail(sock_t s)
{
#ifdef _WIN32
    u_long n = 0;
    ioctlsocket(s, FIONREAD, &n);
#else
    int n = 0;
    ioctl(s, FIONREAD, &n);
#endif
    return n > 0 ? (size_t)n : 0;
}

// has the other side closed (nothing left to read, and recv says 0)?
static bool peer_closed(tcp_t *c)
{
    if (c->closed) return true;
    char b;
    int k = recv(c->s, &b, 1, MSG_PEEK);
    if (k == 0) c->closed = true;
    else if (k < 0 && !would_block()) c->closed = true;
    return c->closed;
}

// ---- https (see the top)
static bool tls_as_http(void) { return getenv("PICOAMP_VESP_TLS_AS_HTTP") != NULL; }    // (tests: http instead)

static void tls_free(tls_t *t)
{
    if (t->mx) sys_mutex_free(t->mx);
    free(t->req);
    free(t->out);
    free(t);
}

static void tls_put(tls_t *t, const void *p, size_t n)
{
    sys_lock(t->mx);
    if (t->out_n + n > t->out_cap)
    {
        size_t c = t->out_cap ? t->out_cap : 16384;
        while (c < t->out_n + n) c *= 2;
        uint8_t *o = realloc(t->out, c);
        if (o) { t->out = o; t->out_cap = c; }
    }
    if (t->out_n + n <= t->out_cap) { memcpy(t->out + t->out_n, p, n); t->out_n += n; }
    sys_unlock(t->mx);
}

static int tls_main(void *arg)
{
    tls_t *t = arg;
    // the request line, its headers (Host, Connection and the length are the client's)
    char *q = t->req, *eol = strstr(q, "\r\n");
    char method[16] = "GET", path[2048] = "/";
    if (eol) sscanf(q, "%15s %2047s", method, path);
    char *hdr_end = strstr(q, "\r\n\r\n");
    size_t extra_cap = hdr_end ? (size_t)(hdr_end - q) + 4 : 4;
    char *extra = calloc(1, extra_cap + 1);
    for (char *l = eol ? eol + 2 : NULL; l && hdr_end && l < hdr_end + 2;)
    {
        char *e = strstr(l, "\r\n");
        if (!e || e > hdr_end) break;
        size_t n = (size_t)(e - l);
        if (n && strncasecmp(l, "Host:", 5) && strncasecmp(l, "Connection:", 11) && strncasecmp(l, "Content-Length:", 15) &&
            strncasecmp(l, "Accept-Encoding:", 16))
        {
            if (extra[0]) strcat(extra, "\r\n");
            strncat(extra, l, n);
        }
        l = e + 2;
    }
    const char *body = hdr_end ? hdr_end + 4 : NULL;
    size_t body_n = body ? t->req_n - (size_t)(body - q) : 0;
    char url[2400];
    snprintf(url, sizeof url, "%s://%s:%d%s", tls_as_http() ? "http" : "https", t->host, t->port, path);
    int st = 0;
    char err[200];
    net_conn *c = net_request(method, url, extra, body_n ? body : NULL, body_n, NULL, 0, &st, err, sizeof err, &t->stop);
    free(extra);
    if (c && st)
    {
        // the reply as the server would have sent it (the client undid any chunks)
        char line[64];
        int k = snprintf(line, sizeof line, "HTTP/1.0 %d %s\r\n", st, st == 200 ? "OK" : "Reply");
        tls_put(t, line, (size_t)k);
        for (const char *h = net_head(c); *h;)
        {
            const char *e = strstr(h, "\r\n");
            size_t n = e ? (size_t)(e - h) : strlen(h);
            if (n && strncasecmp(h, "Transfer-Encoding:", 18) && strncasecmp(h, "Connection:", 11))
            {
                tls_put(t, h, n);
                tls_put(t, "\r\n", 2);
            }
            h = e ? e + 2 : h + n;
        }
        tls_put(t, "\r\n", 2);
        static char buf[16384];
        long got;
        while (!t->stop && (got = net_read(c, buf, sizeof buf)) > 0)
        {
            tls_put(t, buf, (size_t)got);
            // (a stream: at most 512 KB waiting)
            while (!t->stop)
            {
                sys_lock(t->mx);
                size_t w = t->out_n;
                sys_unlock(t->mx);
                if (w < 512 * 1024) break;
                sys_sleep_ms(20);
            }
        }
    }
    if (c) net_close(c);
    t->done = true;
    // the connection closed meanwhile: its tls is ours to free
    sys_lock(t->mx);
    bool gone = t->gone;
    sys_unlock(t->mx);
    if (gone) tls_free(t);
    return 0;
}

// the cartridge sent bytes on an https connection: the request, once it is all there
static void tls_send(tls_t *t, const uint8_t *p, size_t n)
{
    if (t->started) return;
    char *r = realloc(t->req, t->req_n + n + 1);
    if (!r) return;
    t->req = r;
    memcpy(t->req + t->req_n, p, n);
    t->req_n += n;
    t->req[t->req_n] = 0;
    char *he = strstr(t->req, "\r\n\r\n");
    if (!he) return;
    size_t need = (size_t)(he - t->req) + 4;
    const char *cl = NULL;
    for (char *l = t->req; l && l < he; l = strstr(l, "\r\n") ? strstr(l, "\r\n") + 2 : NULL)
        if (!strncasecmp(l, "Content-Length:", 15)) { cl = l + 15; break; }
    if (cl) need += (size_t)atol(cl);
    if (t->req_n < need) return;
    t->started = true;
    sys_thread *th = sys_thread_start(tls_main, t);
    if (th) sys_thread_detach(th);
    else t->done = true;
}

// take up to n reply bytes; -1: no more (all taken, the reply's end)
static long tls_take(tls_t *t, uint8_t *p, size_t n)
{
    sys_lock(t->mx);
    size_t k = t->out_n < n ? t->out_n : n;
    memcpy(p, t->out, k);
    memmove(t->out, t->out + k, t->out_n - k);
    t->out_n -= k;
    bool end = !k && t->done;
    sys_unlock(t->mx);
    return end ? -1 : (long)k;
}

static size_t tls_avail(tls_t *t)
{
    sys_lock(t->mx);
    size_t n = t->out_n;
    sys_unlock(t->mx);
    return n;
}

static void tls_close(tls_t *t)
{
    if (!t) return;
    t->stop = true;
    sys_lock(t->mx);
    bool free_now = !t->started || t->done;
    t->gone = true;
    sys_unlock(t->mx);
    if (free_now) tls_free(t);
}

static void tcp_close(int cn)
{
    if (tcp[cn].tls) { tls_close(tcp[cn].tls); tcp[cn].tls = NULL; }
    else sock_close(tcp[cn].s);
    tcp[cn].used = false;
}

static void close_all(void)
{
    for (int i = 1; i <= 4; i++) if (tcp[i].used) tcp_close(i);
    if (udp != BAD_SOCK) { sock_close(udp); udp = BAD_SOCK; }
}

// the answer: [fn][rc][len][payload]
static uint8_t *ans;
static size_t ans_cap;
static bool reply(link_t *f, uint8_t fn, uint8_t rc, const uint8_t *p, size_t n)
{
    if (rc) n = 0;
    if (4 + n > ans_cap) { ans_cap = 4 + n + 1024; ans = realloc(ans, ans_cap); if (!ans) return false; }
    ans[0] = fn;
    ans[1] = rc;
    ans[2] = (uint8_t)(n >> 8);
    ans[3] = (uint8_t)n;
    if (n) memcpy(ans + 4, p, n);
    bytes_out += n;
    return link_write(f, ans, (int)(4 + n));
}

// PicoAmp's questions about the cartridge's card (vesp_card): the cartridge asks for
// them ([0xC0]) between its requests and tells the answer ([0xC1])
static char card_q[400];
static bool card_has_q, card_asked, card_done;
static char *card_a;
static size_t card_a_cap, card_a_n;

static bool request(link_t *f, uint8_t fn, const uint8_t *a, size_t len)
{
    requests++;
    switch (fn)
    {
    case 0xC0:
    {
        char q[400];
        size_t n = 0;
        sys_lock(mx);
        if (card_has_q && !card_asked) { n = strlen(card_q); memcpy(q, card_q, n); card_asked = true; }
        sys_unlock(mx);
        return reply(f, fn, 0, (const uint8_t *)q, n);
    }
    case 0xC1:
        sys_lock(mx);
        if (card_has_q && card_asked && card_a)
        {
            card_a_n = len < card_a_cap - 1 ? len : card_a_cap - 1;
            memcpy(card_a, a, card_a_n);
            card_a[card_a_n] = 0;
            card_done = true;
        }
        sys_unlock(mx);
        return reply(f, fn, 0, NULL, 0);
    case 0xF0:          // the game link (PicoAmp for MSX's Game link page): the MSX's keys, the games
    {
        uint8_t g[800];
        size_t k = gamelink_request(a, len, g, sizeof g);
        return reply(f, fn, 0, g, k);
    }
    case FN_NETSTATE: { uint8_t st = 2; return reply(f, fn, 0, &st, 1); }        // (open)
    case FN_DNS:
    {
        char name[256];
        size_t k = len > 1 ? len - 1 : 0;
        if (k >= sizeof name) k = sizeof name - 1;
        memcpy(name, a + 1, k);
        name[k] = 0;
        struct addrinfo hint, *res = NULL;
        memset(&hint, 0, sizeof hint);
        hint.ai_family = AF_INET;
        hint.ai_socktype = SOCK_STREAM;
        if (getaddrinfo(name, NULL, &hint, &res) || !res) return reply(f, fn, 2, NULL, 0);
        uint8_t ip[4];
        memcpy(ip, &((struct sockaddr_in *)res->ai_addr)->sin_addr, 4);
        freeaddrinfo(res);
        return reply(f, fn, 0, ip, 4);
    }
    case FN_TCPOPEN:
    {
        // [ip 4][remote port 2][local port 2][timeout 2][flags] (flags 4: TLS, not here)
        if (len < 11) return reply(f, fn, 1, NULL, 0);
        int cn = 0;
        for (int i = 1; i <= 4; i++) if (!tcp[i].used) { cn = i; break; }
        if (!cn) return reply(f, fn, 9, NULL, 0);
        if (a[10] & 0x04)
        {
            // TLS: [host name] after the 11 bytes; the request is made over https here
            tls_t *t = calloc(1, sizeof *t);
            if (!t || len < 12) { free(t); return reply(f, fn, 3, NULL, 0); }
            size_t hn = len - 11 < sizeof t->host - 1 ? len - 11 : sizeof t->host - 1;
            memcpy(t->host, a + 11, hn);
            t->host[hn] = 0;
            t->port = a[4] | a[5] << 8;
            t->mx = sys_mutex_new();
            tcp[cn].tls = t;
            tcp[cn].used = true;
            tcp[cn].closed = false;
            uint8_t c8 = (uint8_t)cn;
            return reply(f, fn, 0, &c8, 1);
        }
        struct sockaddr_in sa;
        memset(&sa, 0, sizeof sa);
        sa.sin_family = AF_INET;
        memcpy(&sa.sin_addr, a, 4);
        sa.sin_port = htons((uint16_t)(a[4] | a[5] << 8));
        sock_t s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == BAD_SOCK) return reply(f, fn, 3, NULL, 0);
        // (at most 5 s: a blocking connect with a send/receive time-out set before)
#ifdef _WIN32
        DWORD to = 5000;
#else
        struct timeval to = { 5, 0 };
#endif
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char *)&to, sizeof to);
        int one = 1;
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char *)&one, sizeof one);
        if (connect(s, (struct sockaddr *)&sa, sizeof sa)) { sock_close(s); return reply(f, fn, 3, NULL, 0); }
        nonblock(s);
        tcp[cn].s = s;
        tcp[cn].used = true;
        tcp[cn].closed = false;
        uint8_t c8 = (uint8_t)cn;
        return reply(f, fn, 0, &c8, 1);
    }
    case FN_TCPCLOSE: case FN_TCPABORT:
    {
        int cn = len ? a[0] : 0;
        if (cn < 1 || cn > 4 || !tcp[cn].used) return reply(f, fn, 11, NULL, 0);
        tcp_close(cn);
        return reply(f, fn, 0, NULL, 0);
    }
    case FN_TCPSEND:
    {
        int cn = len ? a[0] : 0;
        if (cn < 1 || cn > 4 || !tcp[cn].used || len < 2) return reply(f, fn, 11, NULL, 0);
        const uint8_t *p = a + 2;
        size_t n = len - 2;
        if (tcp[cn].tls) { tls_send(tcp[cn].tls, p, n); return reply(f, fn, 0, NULL, 0); }
        uint32_t t0 = sys_millis();
        while (n)
        {
            int k = send(tcp[cn].s, (const char *)p, (int)n, SEND_FLAGS);
            if (k > 0) { p += k; n -= (size_t)k; continue; }
            if (k < 0 && would_block() && sys_millis() - t0 < 5000) { sys_sleep_ms(1); continue; }
            return reply(f, fn, 11, NULL, 0);
        }
        return reply(f, fn, 0, NULL, 0);
    }
    case FN_TCPRCV:
    {
        // [conn][len LSB][len MSB] -> [urgent 2][data]
        int cn = len ? a[0] : 0;
        if (cn < 1 || cn > 4 || !tcp[cn].used || len < 3) return reply(f, fn, 11, NULL, 0);
        size_t want = (size_t)(a[1] | a[2] << 8);
        if (want > 8192) want = 8192;
        uint8_t b[2 + 8192] = { 0, 0 };
        if (tcp[cn].tls)
        {
            long k = tls_take(tcp[cn].tls, b + 2, want);
            if (k < 0) { tcp[cn].closed = true; return reply(f, fn, 11, NULL, 0); }
            return reply(f, fn, 0, b, 2 + (size_t)k);
        }
        int k = recv(tcp[cn].s, (char *)b + 2, (int)want, 0);
        if (k > 0) return reply(f, fn, 0, b, 2 + (size_t)k);
        if (k == 0 || !would_block()) { tcp[cn].closed = true; return reply(f, fn, 11, NULL, 0); }
        return reply(f, fn, 0, b, 2);                    // (nothing yet)
    }
    case FN_TCPSTATE:
    {
        int cn = len ? a[0] : 0;
        if (cn < 1 || cn > 4 || !tcp[cn].used) return reply(f, fn, 11, NULL, 0);
        uint8_t r[16] = { 0 };
        size_t n = tcp[cn].tls ? tls_avail(tcp[cn].tls) : avail(tcp[cn].s);
        bool shut = tcp[cn].tls ? (!n && tcp[cn].tls->done) : (!n && peer_closed(&tcp[cn]));
        r[1] = shut ? 7 : 4;                               // (7: the other side closed)
        r[2] = (uint8_t)(n > 0xFFFF ? 0xFF : n);
        r[3] = (uint8_t)((n > 0xFFFF ? 0xFFFF : n) >> 8);
        return reply(f, fn, 0, r, 16);
    }
    case FN_UDPOPEN:
    {
        if (udp != BAD_SOCK) sock_close(udp);
        udp = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (udp == BAD_SOCK) return reply(f, fn, 3, NULL, 0);
        struct sockaddr_in sa;
        memset(&sa, 0, sizeof sa);
        sa.sin_family = AF_INET;
        bind(udp, (struct sockaddr *)&sa, sizeof sa);
        int ttl = 4;
        setsockopt(udp, IPPROTO_IP, IP_MULTICAST_TTL, (const char *)&ttl, sizeof ttl);
        nonblock(udp);
        uint8_t c8 = 1;
        return reply(f, fn, 0, &c8, 1);
    }
    case FN_UDPSEND:
    {
        // [conn][ip 4][port 2][data]
        if (udp == BAD_SOCK || len < 7) return reply(f, fn, 11, NULL, 0);
        struct sockaddr_in sa;
        memset(&sa, 0, sizeof sa);
        sa.sin_family = AF_INET;
        memcpy(&sa.sin_addr, a + 1, 4);
        sa.sin_port = htons((uint16_t)(a[5] | a[6] << 8));
        sendto(udp, (const char *)a + 7, (int)(len - 7), 0, (struct sockaddr *)&sa, sizeof sa);
        return reply(f, fn, 0, NULL, 0);
    }
    case FN_UDPRCV:
    {
        if (udp == BAD_SOCK) return reply(f, fn, 11, NULL, 0);
        uint8_t b[6 + 1500];
        struct sockaddr_in sa;
#ifdef _WIN32
        int sl = sizeof sa;
#else
        socklen_t sl = sizeof sa;
#endif
        int k = recvfrom(udp, (char *)b + 6, 1500, 0, (struct sockaddr *)&sa, &sl);
        if (k <= 0) return reply(f, fn, 1, NULL, 0);       // (none)
        memcpy(b, &sa.sin_addr, 4);
        uint16_t pt = ntohs(sa.sin_port);
        b[4] = (uint8_t)pt;
        b[5] = (uint8_t)(pt >> 8);
        return reply(f, fn, 0, b, 6 + (size_t)k);
    }
    case FN_UDPCLOSE:
        if (udp != BAD_SOCK) { sock_close(udp); udp = BAD_SOCK; }
        return reply(f, fn, 0, NULL, 0);
    default:
        return reply(f, fn, 1, NULL, 0);
    }
}

static void say(const char *s)
{
    sys_lock(mx);
    snprintf(state, sizeof state, "%s", s);
    sys_unlock(mx);
}

// one cartridge on one port, until it goes
static void serve(link_t *f, const char *name)
{
    // its hello first (up to 3 s)
    char line[64];
    int ln = 0;
    uint32_t t0 = sys_millis();
    bool hello = false;
    while (run && !hello && sys_millis() - t0 < 3000)
    {
        uint8_t b[64];
        int k = link_read(f, b, sizeof b, 100);
        if (k < 0) return;
        for (int i = 0; i < k && !hello; i++)
        {
            if (b[i] == '\n' || b[i] == '\r') { line[ln] = 0; if (!strcmp(line, "PICOTUBE USB 1") || !strcmp(line, "PICOAMP USB 1")) hello = true; ln = 0; }
            else if (ln < (int)sizeof line - 1) line[ln++] = (char)b[i];
        }
    }
    if (!hello) return;
    // (its other hellos still on their way: let them in, then drop them)
    sys_sleep_ms(30);
    { uint8_t b[256]; while (link_read(f, b, sizeof b, 10) > 0) { } }
    if (!link_write(f, (const uint8_t *)"VESP 1\n", 7)) return;
    snprintf(port_name, sizeof port_name, "%s", name);
    connected = true;
    char m[120];
    snprintf(m, sizeof m, "PicoTube on %s: the USB cable is its network", name);
    say(m);
    // its requests
    uint8_t *q = malloc(65536 + 8);
    size_t have = 0;
    while (run && q)
    {
        int k = link_read(f, q + have, (int)(65536 + 3 - have), 200);
        if (k < 0) break;
        have += (size_t)k;
        size_t at = 0;
        while (have - at >= 3)
        {
            // (a hello again: the cartridge started anew; it is answered again. PicoAmp for MSX's
            // hello too: else, after the MSX's reset, "PICOAMP USB 1" would be taken for a request
            // of 'I'<<8|'C' bytes and the cable would stay stuck until it was pulled)
            if (q[at] == 'P' && (!memcmp(q + at, "PICOTUBE USB 1", have - at < 14 ? have - at : 14)
                                 || !memcmp(q + at, "PICOAMP USB 1", have - at < 13 ? have - at : 13)))
            {
                close_all();
                uint8_t *nl = memchr(q + at, '\n', have - at);
                if (!nl) break;
                at = (size_t)(nl - q) + 1;
                if (!link_write(f, (const uint8_t *)"VESP 1\n", 7)) goto gone;
                continue;
            }
            size_t len = (size_t)q[at + 1] << 8 | q[at + 2];
            if (have - at < 3 + len) break;
            if (!request(f, q[at], q + at + 3, len)) goto gone;
            at += 3 + len;
        }
        memmove(q, q + at, have - at);
        have -= at;
    }
gone:
    free(q);
    close_all();
    connected = false;
    say("PicoTube's USB cable: waiting for the cartridge");
}

static int main_loop(void *arg)
{
    (void)arg;
#ifdef _WIN32
    WSADATA wd;
    WSAStartup(MAKEWORD(2, 2), &wd);
#endif
    say("PicoTube's USB cable: waiting for the cartridge");
    sock_t ls = cfg.avsq_port > 0 ? emu_listen(cfg.avsq_port) : (sock_t)-1;
    while (run)
    {
        char names[4][16];
        int n = find_ports(names, 4);
        for (int i = 0; i < n && run; i++)
        {
            link_t l = { false, ser_open(names[i]), (sock_t)-1 };
            if (l.f == BAD_SER) continue;
            serve(&l, names[i]);
            ser_close(l.f);
        }
        // (2 s until the ports are looked at again; the MSX AV Square meanwhile)
        for (int i = 0; i < 20 && run; i++)
        {
            if (ls == (sock_t)-1) { sys_sleep_ms(100); continue; }
            link_t l = { true, BAD_SER, emu_accept(ls, 100) };
            if (l.s == (sock_t)-1) continue;
            serve(&l, "MSX AV Square");
            sock_close(l.s);
        }
    }
    if (ls != (sock_t)-1) sock_close(ls);
    return 0;
}

void vesp_start(void)
{
    if (run) return;
    if (!mx) mx = sys_mutex_new();
    run = true;
    th = sys_thread_start(main_loop, NULL);
    if (!th) run = false;
}

void vesp_stop(void)
{
    if (!run) return;
    run = false;
    sys_thread_join(th);
    th = NULL;
}

bool vesp_connected(void) { return connected; }

// one question to the cartridge about its card, its answer (text) into out; false:
// no cartridge on the cable, or no answer (a PicoTube before 1.9) in time
bool vesp_card(const char *q, char *out, size_t cap, unsigned timeout_ms)
{
    static sys_mutex *one;                          // (one question at a time)
    if (!one) one = sys_mutex_new();
    out[0] = 0;
    if (!connected || !mx || cap < 2) return false;
    sys_lock(one);
    sys_lock(mx);
    snprintf(card_q, sizeof card_q, "%s", q);
    card_a = out;
    card_a_cap = cap;
    card_a_n = 0;
    card_asked = card_done = false;
    card_has_q = true;
    sys_unlock(mx);
    uint32_t t0 = sys_millis();
    bool ok = false;
    while (sys_millis() - t0 < timeout_ms && connected)
    {
        sys_lock(mx);
        ok = card_done;
        sys_unlock(mx);
        if (ok) break;
        sys_sleep_ms(10);
    }
    sys_lock(mx);
    card_has_q = false;
    card_a = NULL;
    sys_unlock(mx);
    sys_unlock(one);
    return ok;
}

void vesp_state(char *out, size_t n)
{
    if (!mx) { snprintf(out, n, "PicoTube's USB cable: off"); return; }
    sys_lock(mx);
    snprintf(out, n, "%s", state);
    sys_unlock(mx);
}

void vesp_counts(uint64_t *bytes, uint32_t *reqs) { *bytes = bytes_out; *reqs = requests; }
