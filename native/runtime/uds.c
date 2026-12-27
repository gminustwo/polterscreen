/* nwm::UDS: the 3DS's local wireless, carried between copies of the port over the network: Luigi's Mansion's co-op (the
 * second player as Gooigi) between two players with their own copy of the game (from Recomp Force's uds.c, 2026-12-25,
 * the user: "get the co-op to work via private relay on the cloudflare server"). The game's code (nn::uds) runs
 * unchanged: it scans for hosts, hosts a network, joins one and sends packets through this service, whose replies keep
 * the 3DS's own layouts (as documented by 3dbrew and Azahar's HLE, used as a reference for them).
 *
 * Between copies: a protocol of the port's own over UDP (magic "LMU1"), the host in the middle as a 3DS host is:
 *   - SCAN: a scanning copy asks (the local network's broadcast, this computer's ports, the join addresses given);
 *     a host answers with BEACON (its network's information and players), which the scan returns to the game as a
 *     3DS beacon frame (the format its code parses: fixed fields, SSID, Nintendo's tags); a host also broadcasts its
 *     BEACON once a second unasked (a network where one computer's broadcasts never reach the other's);
 *   - JOIN / JOINED / REJECT: a player joins; the host gives it a node id and the players; NODES tells everyone of a
 *     change; LEAVE, BYE (the host closed the network) and silence for 6 s end a link; PING every second keeps it;
 *   - DATA: the game's packets (source and destination node, channel): sent to the host, which keeps them, passes them
 *     on (to a player, or to all for a broadcast) or both.
 * A beacon's player list is encrypted on a 3DS (with a key of the console's); both ends are the port here, so it goes
 * in the clear and DecryptBeaconData reads it back: no keys.
 *
 * Settings: the menu's Join address (settings.ini [General] join_address, "host[:port],...": hosts over the internet; this
 * network's are found without it). Tests: PWR_UDS_PORT (the first port tried, 46130; the next free of 8 is taken, so
 * copies on one computer each get one), PWR_UDS_PEER (more join addresses), PWR_UDS_TRACE=1 (every call),
 * PWR_UDS_DELAY / PWR_UDS_JITTER / PWR_UDS_LOSS (internet distance on a home network: see "a test network" below).
 * Online rooms (uds_online.c, 2026-12-15): the same protocol between copies over the internet, through the room service
 * and WebRTC, without port forwarding; each link is an address of its own (127.255.0.N port 0) that send_to hands to
 * uds_online.c, whose messages come back through on_message as from that address. */
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef int socklen_t;
#define CLOSESOCK closesocket
#else
#include <arpa/inet.h>
#ifndef __SWITCH__
#include <ifaddrs.h>
#include <net/if.h>
#endif
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#define CLOSESOCK close
#define INVALID_SOCKET (-1)
typedef int SOCKET;
#endif
#include <stdatomic.h>
#include "kernel.h"
#include "runtime.h"
#include "lm/lm.h"
#include "dump.h"
#include "uds_online.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <process.h>
#define getpid _getpid
#endif

#define HDR(id, normal, translate) (((uint32_t)(id) << 16) | ((normal) << 6) | (translate))

/* ---- the 3DS's layouts ---- */
enum { NODE_SIZE = 0x28, STATUS_SIZE = 0x30, NETINFO_SIZE = 0x108, APPDATA_MAX = 0xC8, MAX_NODES = 16 };
enum { US_NOT_CONNECTED = 3, US_HOST = 6, US_CONNECTING = 7, US_CLIENT = 9, US_SPECTATOR = 10 };
enum { REASON_NONE = 0, REASON_ESTABLISHED = 1, REASON_LOST = 4 };
/* ConnectionStatus: status 0, reason 4, node id 8, changed nodes 0xA, nodes[16] 0xC, total 0x2C, max 0x2D, bitmask 0x2E.
   NetworkInfo: host MAC 0, channel 6, initialized 8, OUI 0xC, OUI type 0xF, wlan comm id 0x10 (big-endian), id 0x14,
   attributes 0x16, network id 0x18, total nodes 0x1C, max nodes 0x1D, app data size 0x3F, app data 0x40.
   NodeInfo: friend code seed 0, user name (UTF-16) 8, network node id 0x20. */
#define RES_UDS_TIMEOUT    0xC92107FEu   /* (Timeout, UDS, Canceled, Status) */
#define RES_UDS_NOT_FOUND  0xC8A107FAu   /* (NotFound, UDS, WrongArgument, Status) */
#define RES_UDS_BAD_STATE  0xC8E107F9u   /* (NotAuthorized/WrongStatus, UDS, InvalidState, Status) */
#define RES_UDS_TOO_LARGE  0xE0A107FCu   /* (TooLarge, UDS, WrongArgument, Usage) */

/* ---- the port's protocol ---- */
enum { M_SCAN = 1, M_BEACON, M_JOIN, M_JOINED, M_REJECT, M_NODES, M_DATA, M_LEAVE, M_BYE, M_PING, M_PONG, M_DLP };
static const uint8_t kMagic[4] = { 'L', 'M', 'U', '1' };
#define BASE_PORT 46130
#define PORTS 8
#define MAX_PACKET 0x5C6
#define QUEUE 64

typedef struct { struct sockaddr_in addr; uint8_t netinfo[NETINFO_SIZE]; uint8_t nodes[MAX_NODES][NODE_SIZE]; double at; } Beacon;
typedef struct { uint16_t src, size; uint8_t data[MAX_PACKET]; } Packet;
typedef struct { int used; uint32_t bind_id; uint8_t channel; uint16_t node; uint32_t event; Packet q[QUEUE]; int head, count; } Bind;
/* one link's traffic since the last [net] line (the host: one per player, by node id - 1; a player: [0], the host) */
typedef struct { uint32_t tx, rx; uint64_t tx_bytes, rx_bytes; double rtt_sum, rtt_min, rtt_max; uint32_t rtt_n, pings; } NetStat;

static pthread_mutex_t U = PTHREAD_MUTEX_INITIALIZER;
static struct {
    int initialized;
    uint32_t status_event;                  /* the service's own handle to the status event */
    uint8_t self[NODE_SIZE];                /* this player's NodeInfo as the game gave it */
    uint8_t mac[6];
    uint8_t status[STATUS_SIZE];
    uint8_t netinfo[NETINFO_SIZE];
    uint8_t nodes[MAX_NODES][NODE_SIZE];    /* by node id - 1 */
    Bind binds[16];
    SOCKET sock; uint16_t port; pthread_t thread; volatile int running;
    struct sockaddr_in peers[MAX_NODES];    /* host: each player's address by node id - 1 */
    double peer_seen[MAX_NODES];
    struct sockaddr_in host; double host_seen; /* player: the host's address */
    volatile int join_result;               /* 0 waiting, 1 joined, -1 rejected */
    uint8_t join_mac[6];
    Beacon beacons[8]; int nbeacons;
    NetStat ns[MAX_NODES]; double ns_since;
    double last_scan;                       /* the game's last search: the network thread repeats it a while */
    uint8_t peer_caps[MAX_NODES];           /* host: what each player's copy can do (CAP_*, from its join) */
    uint8_t host_caps;                      /* player: what the host's copy can do (from its answer) */
} u;

/* What a copy can do beyond the game, sent at the end of the join and of its answer (copies before 0.0.1y send
   neither, and take a longer message as they always did). CAP_30FPS: co-op at 30 FPS (uds_coop30). CAP_CHEATS: the
   player's copy takes the host's cheats for the session, which the host's answer carries (0.0.1z; below) */
enum { CAP_30FPS = 1, CAP_CHEATS = 2 };
static uint8_t own_caps(void) { static int c = -1; if (c < 0) c = (getenv("PWR_LM_COOP20") ? 0 : CAP_30FPS) | CAP_CHEATS; return (uint8_t)c; }


static double now_s(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec + ts.tv_nsec * 1e-9; }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static int trace(void) { static int t = -1; if (t < 0) t = getenv("PWR_UDS_TRACE") != NULL; return t; }
static void signal_h(uint32_t h) { KObject *o = h ? k_obj(h) : NULL; if (o) k_signal(o); }
static NetStat *ns_link(int node) { return node >= 1 && node <= MAX_NODES ? &u.ns[node - 1] : NULL; }
static void ns_tx(int node, size_t bytes) { NetStat *s = ns_link(node); if (s) { s->tx++; s->tx_bytes += bytes; } }
static void ns_rx(int node, size_t bytes) { NetStat *s = ns_link(node); if (s) { s->rx++; s->rx_bytes += bytes; } }

/* ---- SHA-1 (the network information tag carries one over itself and the app data) ---- */
static uint32_t rol(uint32_t x, int n) { return (x << n) | (x >> (32 - n)); }
static void sha1(const uint8_t *data, size_t len, uint8_t out[20]) {
    uint32_t h[5] = { 0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u };
    const size_t total = ((len + 8) / 64 + 1) * 64;
    uint8_t *m = calloc(total, 1);
    if (!m) { memset(out, 0, 20); return; }
    memcpy(m, data, len); m[len] = 0x80;
    const uint64_t bits = (uint64_t)len * 8;
    for (int i = 0; i < 8; i++) m[total - 1 - i] = (uint8_t)(bits >> (8 * i));
    for (size_t o = 0; o < total; o += 64) {
        uint32_t w[80];
        for (int i = 0; i < 16; i++) w[i] = (uint32_t)m[o + 4 * i] << 24 | (uint32_t)m[o + 4 * i + 1] << 16 | (uint32_t)m[o + 4 * i + 2] << 8 | m[o + 4 * i + 3];
        for (int i = 16; i < 80; i++) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; i++) {
            uint32_t f, k;
            if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999u; }
            else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1u; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDCu; }
            else { f = b ^ c ^ d; k = 0xCA62C1D6u; }
            const uint32_t t = rol(a, 5) + f + e + k + w[i];
            e = d; d = c; c = rol(b, 30); b = a; a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }
    free(m);
    for (int i = 0; i < 5; i++) { out[4 * i] = (uint8_t)(h[i] >> 24); out[4 * i + 1] = (uint8_t)(h[i] >> 16); out[4 * i + 2] = (uint8_t)(h[i] >> 8); out[4 * i + 3] = (uint8_t)h[i]; }
}

/* ---- the beacon frame as a 3DS sends it, from the frame's fixed fields on: the network and its players ---- */
static size_t beacon_frame(const uint8_t *ni, const uint8_t nodes[MAX_NODES][NODE_SIZE], uint8_t *out) {
    size_t o = 0;
    const uint64_t uptime = 900000000ull;   /* (fixed fields: time up, beacon interval 100 TU, capabilities) */
    for (int i = 0; i < 8; i++) out[o++] = (uint8_t)(uptime >> (8 * i));
    put16(out + o, 100); o += 2; put16(out + o, 0x0431); o += 2;
    out[o++] = 0; out[o++] = 8; memset(out + o, 0, 8); o += 8;                                   /* SSID: 8 zeros */
    const uint8_t dummy[] = { 0xDD, 7, 0x00, 0x1F, 0x32, 20, 0x0A, 0x00, 0x00 };                  /* Nintendo's tag 20 */
    memcpy(out + o, dummy, sizeof dummy); o += sizeof dummy;
    const uint8_t appsize = ni[0x3F] <= APPDATA_MAX ? ni[0x3F] : APPDATA_MAX;                     /* tag 21: the network */
    const size_t tag = o;
    out[o++] = 0xDD; out[o++] = (uint8_t)(52 + appsize);
    memcpy(out + o, ni + 0x0C, 0x1F); o += 0x1F;
    const size_t hash = o; memset(out + o, 0, 20); o += 20;
    out[o++] = appsize; memcpy(out + o, ni + 0x40, appsize); o += appsize;
    sha1(out + tag + 2, o - tag - 2, out + hash);
    /* tags 24 (and 25): the player list, BeaconData (an MD5, left zero, and a bitmask) and max nodes entries of
       {friend code seed, user name, node id}, big-endian; in the clear (see the top) */
    uint8_t payload[0x12 + MAX_NODES * 0x1E]; size_t n = 0x12;
    memset(payload, 0, sizeof payload);
    const int max = ni[0x1D] > 0 && ni[0x1D] <= MAX_NODES ? ni[0x1D] : MAX_NODES;
    for (int i = 0; i < max; i++) {
        const uint8_t *nd = nodes[i];
        for (int b = 0; b < 8; b++) payload[n + b] = nd[7 - b];
        for (int c = 0; c < 10; c++) { payload[n + 8 + 2 * c] = nd[8 + 2 * c + 1]; payload[n + 8 + 2 * c + 1] = nd[8 + 2 * c]; }
        payload[n + 28] = nd[0x21]; payload[n + 29] = nd[0x20];
        n += 0x1E;
    }
    const size_t first = n < 0xFA ? n : 0xFA;
    out[o++] = 0xDD; out[o++] = (uint8_t)(4 + first); out[o++] = 0x00; out[o++] = 0x1F; out[o++] = 0x32; out[o++] = 24;
    memcpy(out + o, payload, first); o += first;
    if (n > 0xFA) {
        out[o++] = 0xDD; out[o++] = (uint8_t)(4 + n - 0xFA); out[o++] = 0x00; out[o++] = 0x1F; out[o++] = 0x32; out[o++] = 25;
        memcpy(out + o, payload + 0xFA, n - 0xFA); o += n - 0xFA;
    }
    return o;
}

/* ---- a test network: the internet's distance on a home network (2026-12-15, the user: "test it at internet ping").
   PWR_UDS_DELAY=<ms> holds every packet this copy sends that long (set half the ping wanted on each copy: the round trip
   is both sides' delays), PWR_UDS_JITTER=<ms> adds up to that much more at random (the order kept, as the internet
   mostly keeps it), PWR_UDS_LOSS=<percent> drops that share. The [net] line's ping includes it. ---- */
typedef struct DelayPkt { struct DelayPkt *next; double due; struct sockaddr_in to; int len; uint8_t buf[]; } DelayPkt;
static pthread_mutex_t DM = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t DC = PTHREAD_COND_INITIALIZER;
static struct { volatile int on; int stop; double delay, jitter, loss, last_due; DelayPkt *head, *tail; pthread_t thread; uint32_t rng; uint32_t dropped; } dn;
static uint32_t dn_rand(void) { dn.rng = dn.rng * 1664525u + 1013904223u; return dn.rng >> 8; }   /* (under DM) 24 bits */
static void *delay_thread(void *arg) {
    (void)arg;
    pthread_mutex_lock(&DM);
    for (;;) {
        DelayPkt *p = dn.head;
        if (!p) { if (dn.stop) break; pthread_cond_wait(&DC, &DM); continue; }
        const double wait = p->due - now_s();
        if (wait > 0 && !dn.stop) {   /* (a stop sends the rest at once: the BYEs) */
            struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
            long long ns = (long long)ts.tv_nsec + (long long)(wait * 1e9);
            ts.tv_sec += (time_t)(ns / 1000000000); ts.tv_nsec = (long)(ns % 1000000000);
            pthread_cond_timedwait(&DC, &DM, &ts);
            continue;
        }
        dn.head = p->next; if (!dn.head) dn.tail = NULL;
        pthread_mutex_unlock(&DM);
        if (u.sock != INVALID_SOCKET) sendto(u.sock, (const char *)p->buf, p->len, 0, (const struct sockaddr *)&p->to, sizeof p->to);
        free(p);
        pthread_mutex_lock(&DM);
    }
    pthread_mutex_unlock(&DM);
    return NULL;
}
static void delay_send(const struct sockaddr_in *a, const uint8_t *buf, size_t len) {
    pthread_mutex_lock(&DM);
    if (dn.loss > 0 && dn_rand() % 100000 < (uint32_t)(dn.loss * 1000)) { dn.dropped++; pthread_mutex_unlock(&DM); return; }
    DelayPkt *p = malloc(sizeof *p + len);
    if (p) {
        double due = now_s() + dn.delay + (dn.jitter > 0 ? dn.jitter * (dn_rand() & 0xFFFF) / 65535.0 : 0);
        if (due < dn.last_due) due = dn.last_due;
        dn.last_due = due;
        p->next = NULL; p->due = due; p->to = *a; p->len = (int)len; memcpy(p->buf, buf, len);
        if (dn.tail) dn.tail->next = p; else { dn.head = p; pthread_cond_signal(&DC); }
        dn.tail = p;
    }
    pthread_mutex_unlock(&DM);
}
static void delay_start(void) {
    const char *d = getenv("PWR_UDS_DELAY"), *j = getenv("PWR_UDS_JITTER"), *l = getenv("PWR_UDS_LOSS");
    dn.delay = d ? atof(d) / 1000 : 0; dn.jitter = j ? atof(j) / 1000 : 0; dn.loss = l ? atof(l) : 0;
    if (dn.delay < 0) dn.delay = 0;
    if (dn.jitter < 0) dn.jitter = 0;
    if (dn.loss < 0) dn.loss = 0;
    if (dn.loss > 100) dn.loss = 100;
    if (dn.delay <= 0 && dn.jitter <= 0 && dn.loss <= 0) return;
    dn.rng = (uint32_t)getpid() * 2654435761u ^ (uint32_t)(now_s() * 1000);
    dn.stop = 0; dn.dropped = 0; dn.last_due = 0;
    if (pthread_create(&dn.thread, NULL, delay_thread, NULL) != 0) return;
    dn.on = 1;
    fprintf(stderr, "uds: test network: each packet sent waits %.0f ms (plus up to %.0f ms), %.1f %% dropped (PWR_UDS_DELAY, PWR_UDS_JITTER, PWR_UDS_LOSS)\n",
            dn.delay * 1000, dn.jitter * 1000, dn.loss);
}
static void delay_stop(void) {
    if (!dn.on) return;
    pthread_mutex_lock(&DM); dn.stop = 1; pthread_cond_signal(&DC); pthread_mutex_unlock(&DM);
    pthread_join(dn.thread, NULL);
    dn.on = 0;
}

/* ---- sending ---- */
static void send_to(const struct sockaddr_in *a, int type, const uint8_t *body, size_t len) {
    if (u.sock == INVALID_SOCKET) return;
    uint8_t buf[2048];
    if (len + 6 > sizeof buf) return;
    memcpy(buf, kMagic, 4); buf[4] = (uint8_t)type; buf[5] = 0; memcpy(buf + 6, body, len);
    if (uo_send(a, buf, len + 6, type == M_DATA || type == M_PING || type == M_PONG)) return;   /* (an online link) */
    if (dn.on) { delay_send(a, buf, len + 6); return; }
    sendto(u.sock, (const char *)buf, (int)(len + 6), 0, (const struct sockaddr *)a, sizeof *a);
}
static size_t net_and_nodes(uint8_t *body) { memcpy(body, u.netinfo, NETINFO_SIZE); memcpy(body + NETINFO_SIZE, u.nodes, sizeof u.nodes); return NETINFO_SIZE + sizeof u.nodes; }
static void host_tell_nodes(int except) {   /* (under U) every player the players */
    uint8_t body[NETINFO_SIZE + sizeof u.nodes]; const size_t n = net_and_nodes(body);
    for (int i = 1; i < MAX_NODES; i++) if (u.peer_seen[i] > 0 && i + 1 != except) send_to(&u.peers[i], M_NODES, body, n);
}

/* ---- the status (under U) ---- */
static void st_set(int status, int reason) { put32(u.status, (uint32_t)status); put32(u.status + 4, (uint32_t)reason); }
static int st_get(void) { return (int)le32(u.status); }
/* Co-op's cheats: the host's, the same on both copies for the whole session. Each copy plays the whole game itself
   from both players' presses (a packet a frame each way), so a cheat on in one copy and off in the other parts them:
   2026-12-26, the user's PC (host) turned instant capture off at 18:18:30, their Mac kept it on, and from 18:18:38 the
   two loaded rooms at different moments ("the mac got out of sync with windows"). The host takes its cheats as they
   are when a player joins and sends them in its answer; the player's copy uses them; a cheat changed on either copy
   during the session waits until it ends (a change can't reach both on the same frame, and fast walk alone would part
   them in a few). -1: no session (each copy's own cheats). lm/cheats.cpp asks lm_coop_cheats each time it looks. */
extern uint32_t lm_cheats_own(void);   /* lm/cheats.cpp: this copy's own, from its settings */
static _Atomic int64_t coop_cheats = -1;
long long lm_coop_cheats(void) { return (long long)atomic_load_explicit(&coop_cheats, memory_order_relaxed); }
static void cheats_lock(uint32_t flags, const char *whose) {
    if (atomic_exchange(&coop_cheats, (int64_t)flags) == (int64_t)flags) return;
    fprintf(stderr, "[state] co-op: cheats %#x for the session (%s); a change on either copy waits until it ends\n", flags, whose);
}
static void cheats_unlock(void) {   /* (under U, or with the network thread stopped) */
    if (atomic_exchange(&coop_cheats, -1) < 0) return;
    fprintf(stderr, "[state] co-op: the session is over: this copy's own cheats again (%#x)\n", lm_cheats_own());
}
static void cheats_check(void) {   /* (under U) each turn of the network thread: no session left, no lock */
    const int st = st_get();
    int any = 0;
    if (st == US_HOST) for (int i = 1; i < MAX_NODES; i++) any |= u.peer_seen[i] > 0;
    if (!(st == US_HOST && any) && st != US_CLIENT && st != US_SPECTATOR && st != US_CONNECTING) cheats_unlock();
}
static void st_node_added(int id) {
    uint16_t bm = le16(u.status + 0x2E), ch = le16(u.status + 0xA);
    bm |= (uint16_t)(1 << (id - 1)); ch |= (uint16_t)(1 << (id - 1));
    put16(u.status + 0x2E, bm); put16(u.status + 0xA, ch); put16(u.status + 0xC + 2 * (id - 1), (uint16_t)id);
    u.status[0x2C]++; u.netinfo[0x1C] = u.status[0x2C];
}
static void st_node_removed(int id) {
    uint16_t bm = le16(u.status + 0x2E), ch = le16(u.status + 0xA);
    if (!(bm & (1 << (id - 1)))) return;
    bm &= (uint16_t)~(1 << (id - 1)); ch |= (uint16_t)(1 << (id - 1));
    put16(u.status + 0x2E, bm); put16(u.status + 0xA, ch); put16(u.status + 0xC + 2 * (id - 1), 0);
    if (u.status[0x2C]) u.status[0x2C]--;
    u.netinfo[0x1C] = u.status[0x2C];
    memset(u.nodes[id - 1], 0, NODE_SIZE);
}
/* a player's view from the host's list of players: who is there */
static void st_from_nodes(void) {
    const uint16_t old = le16(u.status + 0x2E);
    uint16_t bm = 0; int total = 0;
    for (int i = 0; i < MAX_NODES; i++) {
        const uint16_t id = le16(u.nodes[i] + 0x20);
        put16(u.status + 0xC + 2 * i, id ? id : 0);
        if (id) { bm |= (uint16_t)(1 << (id - 1)); total++; }
    }
    put16(u.status + 0x2E, bm); put16(u.status + 0xA, (uint16_t)(le16(u.status + 0xA) | (old ^ bm)));
    u.status[0x2C] = (uint8_t)total; u.status[0x2D] = u.netinfo[0x1D];
}
static void lose_link(const char *why) {   /* (under U) a player: the host is gone */
    if (st_get() != US_CLIENT && st_get() != US_SPECTATOR && st_get() != US_CONNECTING) return;
    const uint16_t id = le16(u.status + 8);
    memset(u.status, 0, STATUS_SIZE); st_set(US_NOT_CONNECTED, REASON_LOST); put16(u.status + 8, id);
    fprintf(stderr, "uds: the host's network is gone (%s)\n", why);
    signal_h(u.status_event);
    for (int i = 0; i < 16; i++) if (u.binds[i].used) signal_h(u.binds[i].event);
}

/* a packet for this player: into the bind of its channel (from that node, or any) */
static void deliver(uint16_t src, uint16_t dst, uint8_t channel, const uint8_t *data, uint16_t size) {
    const uint16_t me = le16(u.status + 8);
    if (src == me || (dst != me && dst != 0xFFFF)) return;
    for (int i = 0; i < 16; i++) {
        Bind *b = &u.binds[i];
        if (!b->used || b->channel != channel || (b->node != 0xFFFF && b->node != src)) continue;
        if (b->count == QUEUE) { b->head = (b->head + 1) % QUEUE; b->count--; }
        Packet *p = &b->q[(b->head + b->count) % QUEUE];
        p->src = src; p->size = size; memcpy(p->data, data, size);
        b->count++;
        signal_h(b->event);
        if (trace()) {
            char hex[3 * 512 + 1]; int o = 0;
            for (int i = 0; i < size && i < 512; i++) o += snprintf(hex + o, sizeof hex - (size_t)o, "%02x ", data[i]);
            fprintf(stderr, "uds: packet from node %u to %04x, channel %u, %u bytes: queued (%d waiting): %s\n", src, dst, channel, size, b->count, hex);
        }
        return;
    }
    if (trace()) fprintf(stderr, "uds: packet from node %u to %04x, channel %u, %u bytes: no bind for it\n", src, dst, channel, size);
}

/* ---- the network thread: what comes in ---- */
/* (under U) a host's network, as its beacon body says (NetworkInfo, then its nodes), from that address */
static void beacon_store(const struct sockaddr_in *from, const uint8_t *b) {
    if (!memcmp(b, u.mac, 6)) return;   /* (this copy's own) */
    int k = 0;
    while (k < u.nbeacons && memcmp(u.beacons[k].netinfo, b, 6)) k++;
    /* (a host found on this network and online both: this network's way kept while it answers) */
    if (k < u.nbeacons && uo_is_addr(from) && !uo_is_addr(&u.beacons[k].addr) && now_s() - u.beacons[k].at < 4.0) return;
    if (k == u.nbeacons) { if (u.nbeacons < 8) u.nbeacons++; else k = 7; }
    Beacon *e = &u.beacons[k];
    e->addr = *from; memcpy(e->netinfo, b, NETINFO_SIZE); memcpy(e->nodes, b + NETINFO_SIZE, sizeof u.nodes); e->at = now_s();
}
static void dlp_joined(int id);
static void dlp_left(int id);
static void dlp_message(const uint8_t *b, size_t n);
static void dlp_tick(double t);
static void on_message(const struct sockaddr_in *from, const uint8_t *m, size_t len) {
    if (len < 6 || memcmp(m, kMagic, 4)) return;
    const int type = m[4]; const uint8_t *b = m + 6; const size_t n = len - 6;
    if (trace() && type != M_DATA && type != M_PING && type != M_PONG) {
        static const char *const names[] = { "?", "search", "beacon", "join", "joined", "reject", "nodes", "data", "leave", "bye", "ping", "pong", "dlp" };
        fprintf(stderr, "uds: got a %s message (%zu bytes) from %s:%u\n", type > 0 && type <= M_DLP ? names[type] : "?", len, inet_ntoa(from->sin_addr), ntohs(from->sin_port));
    }
    pthread_mutex_lock(&U);
    const int st = st_get();
    switch (type) {
    case M_SCAN:
        if (st == US_HOST) { uint8_t body[NETINFO_SIZE + sizeof u.nodes]; send_to(from, M_BEACON, body, net_and_nodes(body)); }
        break;
    case M_BEACON:
        if (n >= NETINFO_SIZE + sizeof u.nodes) beacon_store(from, b);
        break;
    case M_JOIN:
        if (st == US_HOST && n >= 7 + NODE_SIZE) {
            {   /* PWR_UDS_DROP_JOINS=<n>: tests: the first n requests lost, as on the user's Wi-Fi (net_join) */
                static int drop = -1; if (drop < 0) drop = getenv("PWR_UDS_DROP_JOINS") ? atoi(getenv("PWR_UDS_DROP_JOINS")) : 0;
                if (drop > 0) { drop--; fprintf(stderr, "uds: (test) a join request dropped, %d more to drop\n", drop); break; }
            }
            int id = 0;
            for (int i = 1; i < MAX_NODES && !id; i++)   /* (the same player again: its slot) */
                if (u.peer_seen[i] > 0 && u.peers[i].sin_addr.s_addr == from->sin_addr.s_addr && u.peers[i].sin_port == from->sin_port) id = i + 1;
            const int max = u.netinfo[0x1D];
            for (int i = 1; i < max && i < MAX_NODES && !id; i++) if (!(le16(u.status + 0x2E) & (1 << i))) id = i + 1;
            if (!id) { send_to(from, M_REJECT, NULL, 0); break; }
            memcpy(u.nodes[id - 1], b + 7, NODE_SIZE); put16(u.nodes[id - 1] + 0x20, (uint16_t)id);
            u.peers[id - 1] = *from; u.peer_seen[id - 1] = now_s();
            u.peer_caps[id - 1] = n > 7 + NODE_SIZE ? b[7 + NODE_SIZE] : 0;
            if (!(le16(u.status + 0x2E) & (1 << (id - 1)))) st_node_added(id);
            if (lm_coop_cheats() < 0) cheats_lock(lm_cheats_own(), "this host's own");
            uint8_t body[7 + NETINFO_SIZE + sizeof u.nodes]; put16(body, (uint16_t)id); net_and_nodes(body + 2);
            body[2 + NETINFO_SIZE + sizeof u.nodes] = own_caps();
            put32(body + 3 + NETINFO_SIZE + sizeof u.nodes, (uint32_t)lm_coop_cheats());
            send_to(from, M_JOINED, body, sizeof body);
            host_tell_nodes(id);
            fprintf(stderr, "uds: a player joined as node %d (%d of %d)%s%s\n", id, u.status[0x2C], max,
                    u.peer_caps[id - 1] & CAP_30FPS ? "" : "; its copy is older than 0.0.1y, or keeps co-op at 20 FPS: co-op runs at the game's 20 FPS",
                    u.peer_caps[id - 1] & CAP_CHEATS ? "" : "; its copy is older than 0.0.1z and keeps its own cheats: have the same on both, or the game parts");
            signal_h(u.status_event);
            dlp_joined(id);
        }
        break;
    case M_JOINED:
        if (st == US_CONNECTING && n >= 2 + NETINFO_SIZE + sizeof u.nodes) {
            const uint16_t id = le16(b);
            memcpy(u.netinfo, b + 2, NETINFO_SIZE); memcpy(u.nodes, b + 2 + NETINFO_SIZE, sizeof u.nodes);
            memset(u.status, 0, STATUS_SIZE); st_set(US_CLIENT, REASON_ESTABLISHED); put16(u.status + 8, id);
            st_from_nodes();
            u.host = *from; u.host_seen = now_s(); u.join_result = 1;
            u.host_caps = n > 2 + NETINFO_SIZE + sizeof u.nodes ? b[2 + NETINFO_SIZE + sizeof u.nodes] : 0;
            if (n >= 7 + NETINFO_SIZE + sizeof u.nodes) cheats_lock(le32(b + 3 + NETINFO_SIZE + sizeof u.nodes), "the host's");
            put16(u.self + 0x20, id);
            fprintf(stderr, "uds: joined the network as node %u (%d players)%s%s\n", id, u.status[0x2C],
                    u.host_caps & CAP_30FPS ? "" : "; the host's copy is older than 0.0.1y, or keeps co-op at 20 FPS: co-op runs at the game's 20 FPS",
                    n >= 7 + NETINFO_SIZE + sizeof u.nodes ? "" : "; the host's copy is older than 0.0.1z and sends no cheats: this copy keeps its own, have the same on both, or the game parts");
            signal_h(u.status_event);
        }
        break;
    case M_REJECT: if (st == US_CONNECTING) u.join_result = -1; break;
    case M_NODES:
        if ((st == US_CLIENT || st == US_SPECTATOR) && n >= NETINFO_SIZE + sizeof u.nodes) {
            memcpy(u.netinfo, b, NETINFO_SIZE); memcpy(u.nodes, b + NETINFO_SIZE, sizeof u.nodes);
            st_from_nodes(); u.host_seen = now_s();
            signal_h(u.status_event);
        }
        break;
    case M_DATA:
        if (n >= 8) {
            const uint16_t src = le16(b), dst = le16(b + 2), size = le16(b + 6); const uint8_t channel = b[4];
            if (size > MAX_PACKET || n < 8u + size) break;
            if (st == US_HOST) {
                if (src >= 2 && src <= MAX_NODES) u.peer_seen[src - 1] = now_s();
                ns_rx(src, size);
                deliver(src, dst, channel, b + 8, size);
                for (int i = 1; i < MAX_NODES; i++)   /* on to the player it is for, or to all but its sender */
                    if (u.peer_seen[i] > 0 && i + 1 != src && (dst == 0xFFFF || dst == i + 1)) { send_to(&u.peers[i], M_DATA, b, 8u + size); ns_tx(i + 1, size); }
            } else if (st == US_CLIENT || st == US_SPECTATOR) { u.host_seen = now_s(); ns_rx(1, size); deliver(src, dst, channel, b + 8, size); }
        }
        break;
    case M_LEAVE:
        if (st == US_HOST && n >= 2) {
            const uint16_t id = le16(b);
            if (id >= 2 && id <= MAX_NODES && u.peer_seen[id - 1] > 0) {
                dlp_left(id);
                u.peer_seen[id - 1] = 0; st_node_removed(id); host_tell_nodes(0);
                fprintf(stderr, "uds: node %u left\n", id);
                signal_h(u.status_event);
            }
        }
        break;
    case M_BYE: if (st == US_CLIENT || st == US_SPECTATOR) lose_link("it closed"); break;
    case M_DLP: if (st == US_HOST || st == US_CLIENT) dlp_message(b, n); break;
    case M_PING:   /* (its body comes back as it is: the sender's round trip) */
        if (st == US_HOST && n >= 2) { const uint16_t id = le16(b); if (id >= 2 && id <= MAX_NODES) u.peer_seen[id - 1] = now_s(); }
        else if (st == US_CLIENT || st == US_SPECTATOR) u.host_seen = now_s();
        if (n >= 10) send_to(from, M_PONG, b, n);
        break;
    case M_PONG:   /* [node: the host's player, a player's own][the time it was sent] */
        if (n >= 10) {
            double t0; memcpy(&t0, b + 2, sizeof t0);
            const double rtt = now_s() - t0;
            NetStat *s = st == US_HOST ? ns_link(le16(b)) : (st == US_CLIENT || st == US_SPECTATOR) ? ns_link(1) : NULL;
            if (s && rtt >= 0 && rtt < 10) {
                if (!s->rtt_n || rtt < s->rtt_min) s->rtt_min = rtt;
                if (!s->rtt_n || rtt > s->rtt_max) s->rtt_max = rtt;
                s->rtt_sum += rtt; s->rtt_n++;
            }
        }
        break;
    }
    pthread_mutex_unlock(&U);
}
static void scan_send(void);
static void host_announce(void);
/* (under U) every 30 s while connected, a line a link: the game's packets and bytes each way, the round trip of the port's
   own pings (one a second; one without an answer is lost) */
static void net_report(double secs, int host) {
    for (int i = 0; i < MAX_NODES; i++) {
        const NetStat *s = &u.ns[i];
        if (host ? (i == 0 || u.peer_seen[i] <= 0) : i != 0) continue;
        const uint8_t *nd = u.nodes[i];
        char name[11]; int k = 0;
        for (; k < 10; k++) { const uint16_t c = le16(nd + 8 + 2 * k); if (!c) break; name[k] = c >= 0x20 && c < 0x7F ? (char)c : '?'; }
        name[k] = 0;
        char ping[96];
        if (s->rtt_n) snprintf(ping, sizeof ping, "ping %.1f ms (%.1f to %.1f), %u of %u answered", 1000 * s->rtt_sum / s->rtt_n, 1000 * s->rtt_min, 1000 * s->rtt_max, s->rtt_n, s->pings);
        else snprintf(ping, sizeof ping, "no pings answered (%u sent)", s->pings);
        char route[16] = "", via[32] = "";   /* (an online link: direct or through the relay) */
        uo_route(host ? &u.peers[i] : &u.host, route, sizeof route);
        if (route[0]) snprintf(via, sizeof via, "; online, %s", route);
        fprintf(stderr, "uds: [net] %s %d (%s), the last %.0f s: sent %u packets (%.1f KB), received %u (%.1f KB); %s%s\n", host ? "player" : "host, node",
                i + 1, name, secs, s->tx, s->tx_bytes / 1024.0, s->rx, s->rx_bytes / 1024.0, ping, via);
    }
    if (dn.on) {
        pthread_mutex_lock(&DM); const uint32_t dropped = dn.dropped; dn.dropped = 0; pthread_mutex_unlock(&DM);
        if (dn.loss > 0) fprintf(stderr, "uds: [net] test network: %u packets dropped\n", dropped);
    }
}
static void *net_thread(void *arg) {
    (void)arg;
    double last_ping = 0;
    const intptr_t wake = uo_wake_socket();   /* (online rooms' events: readable while some wait) */
    while (u.running) {
        fd_set rd; FD_ZERO(&rd); FD_SET(u.sock, &rd);
        if (wake >= 0) FD_SET((SOCKET)wake, &rd);
        struct timeval tv = { 0, 100000 };
        const int top = wake >= 0 && (SOCKET)wake > u.sock ? (int)wake : (int)u.sock;
        if (select(top + 1, &rd, NULL, NULL, &tv) > 0 && FD_ISSET(u.sock, &rd)) {
            uint8_t buf[2048]; struct sockaddr_in from; socklen_t fl = sizeof from;
            const int got = (int)recvfrom(u.sock, (char *)buf, sizeof buf, 0, (struct sockaddr *)&from, &fl);
            if (got > 0) on_message(&from, buf, (size_t)got);
        }
        uo_poll();
        const double t = now_s();
        pthread_mutex_lock(&U); dlp_tick(t); cheats_check(); pthread_mutex_unlock(&U);
        if (t - last_ping < 1.0) continue;
        last_ping = t;
        pthread_mutex_lock(&U);
        const int st = st_get();
        if (st == US_HOST) {
            for (int i = 1; i < MAX_NODES; i++)
                if (u.peer_seen[i] > 0) {
                    if (t - u.peer_seen[i] > 6.0) {
                        u.peer_seen[i] = 0; st_node_removed(i + 1); host_tell_nodes(0);
                        fprintf(stderr, "uds: node %d stopped answering: left\n", i + 1);
                        signal_h(u.status_event);
                    } else { uint8_t ping[10]; put16(ping, (uint16_t)(i + 1)); memcpy(ping + 2, &t, sizeof t); send_to(&u.peers[i], M_PING, ping, sizeof ping); u.ns[i].pings++; }
                }
        } else if (st == US_CLIENT || st == US_SPECTATOR) {
            if (t - u.host_seen > 6.0) lose_link("it stopped answering");
            else { uint8_t ping[10]; put16(ping, le16(u.status + 8)); memcpy(ping + 2, &t, sizeof t); send_to(&u.host, M_PING, ping, sizeof ping); u.ns[0].pings++; }
        }
        if (st == US_HOST) host_announce();
        {   /* the online room kept as the game's network is (uds_online.c) */
            uint8_t body[NETINFO_SIZE + sizeof u.nodes]; const size_t n = st == US_HOST ? net_and_nodes(body) : 0;
            const int joined = st == US_CLIENT || st == US_SPECTATOR || st == US_CONNECTING;
            uo_tick(st == US_HOST, body, (int)n, u.netinfo[0x1C], u.netinfo[0x1D], joined ? &u.host : NULL);
        }
        if (st == US_NOT_CONNECTED && u.last_scan > 0 && t - u.last_scan < 10.0) scan_send();   /* (the game's list kept fresh) */
        if (st != US_HOST && st != US_CLIENT && st != US_SPECTATOR) { memset(u.ns, 0, sizeof u.ns); u.ns_since = t; }
        else if (!u.ns_since) u.ns_since = t;
        else if (t - u.ns_since >= 30.0) { net_report(t - u.ns_since, st == US_HOST); memset(u.ns, 0, sizeof u.ns); u.ns_since = t; }
        pthread_mutex_unlock(&U);
    }
    return NULL;
}

/* Co-op at 30 FPS: the game drops to 20 in co-op (its frame rate mode 3, made for the 3DS's processor), and its camera
   moved in steps of a twentieth of a second, which frame interpolation smoothed less than at 30 (2026-12-26, the user:
   "the online co-op had a lot of jitter"). 1 when this copy is in a network whose other copies all run co-op at 30 too:
   both sides must (lm/game.cpp keeps 20 otherwise). PWR_LM_COOP20=1: this copy keeps the game's 20, and so its partner */
int uds_coop30(void) {
    if (!(own_caps() & CAP_30FPS)) return 0;
    pthread_mutex_lock(&U);
    const int st = st_get(); int ok = 0;
    if (st == US_HOST) {
        int any = 0; ok = 1;
        for (int i = 1; i < MAX_NODES; i++) if (u.peer_seen[i] > 0) { any = 1; if (!(u.peer_caps[i] & CAP_30FPS)) ok = 0; }
        ok = ok && any;
    } else if (st == US_CLIENT) ok = (u.host_caps & CAP_30FPS) != 0;
    pthread_mutex_unlock(&U);
    return ok;
}

/* ---- online rooms (uds_online.c) ---- */
void uds_online_deliver(const struct sockaddr_in *from, const uint8_t *buf, size_t n) { on_message(from, buf, n); }
void uds_online_gone(const struct sockaddr_in *a, const char *why) {   /* a link's connection ended: its player left, or the host */
    pthread_mutex_lock(&U);
    const int st = st_get();
    if (st == US_HOST) {
        for (int i = 1; i < MAX_NODES; i++)
            if (u.peer_seen[i] > 0 && !memcmp(&u.peers[i].sin_addr, &a->sin_addr, 4) && u.peers[i].sin_port == a->sin_port) {
                u.peer_seen[i] = 0; st_node_removed(i + 1); host_tell_nodes(0);
                fprintf(stderr, "uds: node %d left (%s)\n", i + 1, why);
                signal_h(u.status_event);
            }
    } else if ((st == US_CLIENT || st == US_SPECTATOR || st == US_CONNECTING) && !memcmp(&u.host.sin_addr, &a->sin_addr, 4) && u.host.sin_port == a->sin_port) {
        if (st == US_CONNECTING) { u.join_result = -2; fprintf(stderr, "uds: [net] the online room's connection failed (%s)\n", why); }
        else lose_link(why);
    }
    pthread_mutex_unlock(&U);
}

/* ---- the socket ---- */
static void net_open(void) {
    if (u.sock != INVALID_SOCKET && u.sock != 0) return;
#ifdef _WIN32
    static int wsa; if (!wsa) { WSADATA d; wsa = WSAStartup(MAKEWORD(2, 2), &d) == 0; }
#endif
#ifdef __SWITCH__
    fprintf(stderr, "uds: no local play in the Switch build\n"); return;
#endif
    u.sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (u.sock == INVALID_SOCKET) { fprintf(stderr, "uds: no socket: local play has no network\n"); return; }
    const int on = 1;
    setsockopt(u.sock, SOL_SOCKET, SO_BROADCAST, (const char *)&on, sizeof on);
    const char *e = getenv("PWR_UDS_PORT");
    const int base = e && atoi(e) > 0 ? atoi(e) : BASE_PORT;
    u.port = 0;
    for (int p = base; p < base + PORTS && !u.port; p++) {
        struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_ANY); a.sin_port = htons((uint16_t)p);
        if (bind(u.sock, (struct sockaddr *)&a, sizeof a) == 0) u.port = (uint16_t)p;
    }
    if (!u.port) { fprintf(stderr, "uds: ports %d..%d all taken: local play has no network\n", base, base + PORTS - 1); CLOSESOCK(u.sock); u.sock = INVALID_SOCKET; return; }
    u.running = 1;
    delay_start();
    pthread_create(&u.thread, NULL, net_thread, NULL);
    fprintf(stderr, "uds: local play on UDP port %u (players on this network are found; others join by address)\n", u.port);
}
static void net_close(void) {
    if (u.sock == INVALID_SOCKET || u.sock == 0) return;
    u.running = 0;
    pthread_join(u.thread, NULL);
    cheats_unlock();
    delay_stop();
    CLOSESOCK(u.sock); u.sock = INVALID_SOCKET;
}
/* a scan's question: the local network, this computer, the join addresses */
/* each network's own broadcast address (address | ~mask): 255.255.255.255 leaves by one adapter only, and on a PC with
   more (WSL's, Hyper-V's, a VPN's) that may not be the one the other players are on */
static int local_broadcasts(uint32_t *out, int max) {
    int n = 0;
#ifdef _WIN32
    INTERFACE_INFO ii[32]; DWORD got = 0;
    if (WSAIoctl(u.sock, SIO_GET_INTERFACE_LIST, NULL, 0, ii, sizeof ii, &got, NULL, NULL) != 0) return 0;
    for (DWORD i = 0; i < got / sizeof *ii && n < max; i++) {
        const u_long fl = ii[i].iiFlags;
        if (!(fl & IFF_UP) || (fl & IFF_LOOPBACK) || !(fl & IFF_BROADCAST)) continue;
        out[n++] = ii[i].iiAddress.AddressIn.sin_addr.s_addr | ~ii[i].iiNetmask.AddressIn.sin_addr.s_addr;
    }
#elif defined(__SWITCH__)
    (void)out; (void)max;
#else
    struct ifaddrs *ifs = NULL;
    if (getifaddrs(&ifs) != 0) return 0;
    for (struct ifaddrs *i = ifs; i && n < max; i = i->ifa_next) {
        if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || !(i->ifa_flags & IFF_UP) || (i->ifa_flags & IFF_LOOPBACK) ||
            !(i->ifa_flags & IFF_BROADCAST) || !i->ifa_netmask) continue;
        out[n++] = ((struct sockaddr_in *)i->ifa_addr)->sin_addr.s_addr | ~((struct sockaddr_in *)i->ifa_netmask)->sin_addr.s_addr;
    }
    freeifaddrs(ifs);
#endif
    return n;
}

/* (under U, once a second while hosting) this network told of the game unasked, as a 3DS host beacons: a player whose own
   searches never arrive here still finds it (2026-12-15: a Steam Deck's broadcasts never reached a Windows PC on the same
   Wi-Fi, 0 of 140, while the PC's reached the Deck, 60 of 60; its joins then pressed Create). Each computer's first copy's
   port only (46130): a few packets a second on the air */
static void host_announce(void) {
    uint8_t body[NETINFO_SIZE + sizeof u.nodes]; const size_t n = net_and_nodes(body);
    const int base = getenv("PWR_UDS_PORT") && atoi(getenv("PWR_UDS_PORT")) > 0 ? atoi(getenv("PWR_UDS_PORT")) : BASE_PORT;
    uint32_t bc[16]; const int nbc = local_broadcasts(bc, 16);
    struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_port = htons((uint16_t)base);
    a.sin_addr.s_addr = htonl(INADDR_BROADCAST); send_to(&a, M_BEACON, body, n);   /* (its own copy comes back: ignored, its MAC) */
    for (int i = 0; i < nbc; i++) { a.sin_addr.s_addr = bc[i]; send_to(&a, M_BEACON, body, n); }
}

/* a search: this computer's other copies, this network (each adapter's broadcast too), and the hosts named by the menu's
   Join address (settings.ini join_address) and PWR_UDS_PEER ("host[:port],...": the internet; a name is looked up here) */
static void scan_send(void) {
    uint8_t body[10]; memcpy(body, u.netinfo + 0x10, 4); memcpy(body + 4, u.mac, 6);
    const int base = getenv("PWR_UDS_PORT") && atoi(getenv("PWR_UDS_PORT")) > 0 ? atoi(getenv("PWR_UDS_PORT")) : BASE_PORT;
    uint32_t bc[16]; const int nbc = local_broadcasts(bc, 16);
    for (int p = base; p < base + PORTS; p++) {
        struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_port = htons((uint16_t)p);
        /* (this computer's other copies on the other ports; the network's on every port, this copy's own too: each
           computer's first copy takes 46130, and a search that left that port out found no other computer's game) */
        if (p != u.port) { a.sin_addr.s_addr = htonl(INADDR_LOOPBACK); send_to(&a, M_SCAN, body, sizeof body); }
        a.sin_addr.s_addr = htonl(INADDR_BROADCAST); send_to(&a, M_SCAN, body, sizeof body);
        for (int i = 0; i < nbc; i++) { a.sin_addr.s_addr = bc[i]; send_to(&a, M_SCAN, body, sizeof body); }
    }
    {   /* the online rooms this copy is in: their hosts' network may have changed (Download Play's, then the game's) */
        struct sockaddr_in la[8]; const int nl = uo_links(la, 8);
        for (int i = 0; i < nl; i++) send_to(&la[i], M_SCAN, body, sizeof body);
    }
    char peers[1024] = "";
    lm_settings_join_address(peers, sizeof peers);
    if (getenv("PWR_UDS_PEER")) { const size_t k = strlen(peers); snprintf(peers + k, sizeof peers - k, "%s%s", k ? "," : "", getenv("PWR_UDS_PEER")); }
    { static char told[1024]; if (strcmp(told, peers)) { snprintf(told, sizeof told, "%s", peers);
          int n = peers[0] ? 1 : 0; for (const char *c = peers; *c; c++) n += *c == ',';
          if (n) fprintf(stderr, "uds: a search asks %d more host%s too (Join address; not written here)\n", n, n == 1 ? "" : "s"); } }
    for (const char *p = peers; *p;) {
        while (*p == ' ') p++;
        char host[256]; int port = BASE_PORT; size_t k = 0;
        while (*p && *p != ',' && *p != ':' && k + 1 < sizeof host) host[k++] = *p++;
        host[k] = 0;
        if (*p == ':') { port = atoi(p + 1); while (*p && *p != ',') p++; }
        if (*p == ',') p++;
        struct addrinfo hints, *res = NULL; memset(&hints, 0, sizeof hints); hints.ai_family = AF_INET; hints.ai_socktype = SOCK_DGRAM;
        while (k && host[k - 1] == ' ') host[--k] = 0;
        if (host[0] && getaddrinfo(host, NULL, &hints, &res) == 0 && res) {
            struct sockaddr_in a = *(struct sockaddr_in *)res->ai_addr; freeaddrinfo(res);
            for (int q = port; q < port + PORTS; q++) { a.sin_port = htons((uint16_t)q); send_to(&a, M_SCAN, body, sizeof body); }
        } else if (host[0]) {
            static char bad[256]; if (strcmp(bad, host)) { snprintf(bad, sizeof bad, "%s", host); fprintf(stderr, "uds: a Join address is not found: it is not an address or a known name\n"); }
        }
    }
}

/* cfg's local friend code seed (block 0x00090000, services.c): a 3DS's own, from its console's data. Every copy of the
   port had answered 0, and in local play two players with one seed and one name took each other for one: each side's
   table showed itself alone (2026-12-14). One of this copy's own, for its run (not 0) */
uint64_t uds_friend_code_seed(void) {
    static uint64_t seed;
    if (!seed) {
        struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
        uint64_t x = (uint64_t)ts.tv_nsec * 0x9E3779B97F4A7C15ull ^ (uint64_t)ts.tv_sec * 1000003ull ^ (uint64_t)getpid() * 0xBF58476D1CE4E5B9ull;
        for (int i = 0; i < 3; i++) { x ^= x >> 31; x *= 0x94D049BB133111EBull; x ^= x >> 29; }
        seed = (x & 0x0000FFFFFFFFFFFFull) | 1;   /* (48 bits, as a 3DS's) */
    }
    return seed;
}

/* this copy's wireless address: a locally administered one of its own, from its seed (two copies started in the same
   second had had one, and each took the other's answers for its own). The games read it from the shared page too
   (uds_shared_page) */
void uds_mac(uint8_t out[6]) {
    static uint8_t mac[6];
    if (!mac[0]) {
        uint64_t x = uds_friend_code_seed() * 0x9E3779B97F4A7C15ull; x ^= x >> 29; x *= 0xBF58476D1CE4E5B9ull; x ^= x >> 32;
        for (int i = 1; i < 6; i++) mac[i] = (uint8_t)(x >> (8 * i));
        mac[0] = 0x02;
    }
    memcpy(out, mac, 6);
}

/* the shared page's wireless fields, as a 3DS's: its address at +0x60 and the link level at +0x66 (3, the best). They had
   been zeros, the same in every copy: Recomp Force's lobbies told their players apart by it (each copy's table had
   shown itself alone, 2026-12-14). Kernel start and every VBlank (gsp.c), so a save state made without
   them cannot keep zeros */
void uds_shared_page(void) {
    uint8_t mac[6]; uds_mac(mac);
    memcpy(g_mem + VA_SHARED + 0x60, mac, 6);
    g_mem[VA_SHARED + 0x66] = 3;
}

/* kernel.c (PWR_UDS_TRACE): one of this service's events (1 the status's, 2 a bind's), for the waits' trace */
int uds_event_kind(const KObject *o) {
    if (!o || !trace()) return 0;
    if (u.status_event && o == k_obj(u.status_event)) return 1;
    for (int i = 0; i < 16; i++) if (u.binds[i].event && o == k_obj(u.binds[i].event)) return 2;
    return 0;
}

/* ---- the IPC commands ---- */
static uint32_t new_event(void) { KObject *e = k_alloc(KO_EVENT); e->reset_type = 0; return k_new_handle(e); }
static void reply(uint32_t *cmd, uint32_t normal, uint32_t res) { cmd[0] = HDR(cmd[0] >> 16, normal, 0); cmd[1] = res; }
static void wait_ms(int ms) {   /* (the game's other threads run meanwhile) */
    k_wait_outside_begin("uds: waiting on the network");
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    usleep((useconds_t)ms * 1000);
#endif
    k_wait_outside_end();
}

/* ---- the steps, shared by the game's commands and Download Play's (dlp:SRVR, dlp:FKCL below) ---- */
/* this copy on the network, as NodeInfo node says it (a friend code seed of 0 made this copy's own) */
/* the menu's player name (settings.ini player_name, UTF-8) as a node info's: UTF-16, 10 characters at most */
static void player_name16(uint8_t out[20]) {
    memset(out, 0, 20);
    const unsigned char *p = (const unsigned char *)lm_settings_player_name();
    for (int k = 0; *p && k < 10; k++) {
        uint32_t c = *p++;
        if (c >= 0xF0) { c = (c & 7) << 18; for (int j = 12; j >= 0 && *p; j -= 6) c |= (uint32_t)(*p++ & 0x3F) << j; }
        else if (c >= 0xE0) { c = (c & 0xF) << 12; for (int j = 6; j >= 0 && *p; j -= 6) c |= (uint32_t)(*p++ & 0x3F) << j; }
        else if (c >= 0xC0) { c = (c & 0x1F) << 6; if (*p) c |= *p++ & 0x3F; }
        if (c > 0xFFFF) c = '?';   /* (one UTF-16 unit each) */
        put16(out + 2 * k, (uint16_t)c);
    }
}
static void uds_start(const uint8_t *node) {
    pthread_mutex_lock(&U);
    if (!u.status_event) u.status_event = new_event();
    memcpy(u.self, node, NODE_SIZE);
    /* the name the others see: the menu's (the game reads the console's as it starts and keeps it: a save state's from
       before a change of name, or of build, would show the old one) */
    if (lm_settings_player_name()[0]) player_name16(u.self + 8);
    memset(u.status, 0, STATUS_SIZE); st_set(US_NOT_CONNECTED, REASON_NONE);
    memset(u.nodes, 0, sizeof u.nodes); memset(u.binds, 0, sizeof u.binds); memset(u.peer_seen, 0, sizeof u.peer_seen);
    u.nbeacons = 0;
    uds_mac(u.mac);
    u.initialized = 1;
    pthread_mutex_unlock(&U);
    net_open();
    /* the friend code seed (a 3DS's own, from its console's data): a game may pass 0 here, the same in every copy, and
       two players then take each other for one. This copy's own, as Azahar does for the games that need it */
    pthread_mutex_lock(&U);
    if (!memcmp(u.self, "\0\0\0\0\0\0\0\0", 8)) { const uint64_t seed = uds_friend_code_seed(); memcpy(u.self, &seed, 8); }
    if (trace()) {
        fprintf(stderr, "uds: this copy: address %02x:%02x:%02x:%02x:%02x:%02x, node info", u.mac[0], u.mac[1], u.mac[2], u.mac[3], u.mac[4], u.mac[5]);
        for (int i = 0; i < NODE_SIZE; i++) fprintf(stderr, " %02x", u.self[i]);
        fprintf(stderr, "\n");
    }
    pthread_mutex_unlock(&U);
}
/* off the network: the players told (the host's BYE, a player's LEAVE) */
static void uds_stop(void) {
    pthread_mutex_lock(&U);
    if (st_get() == US_HOST) { for (int i = 1; i < MAX_NODES; i++) if (u.peer_seen[i] > 0) send_to(&u.peers[i], M_BYE, NULL, 0); }
    else if (st_get() == US_CLIENT) { uint8_t me[2]; put16(me, le16(u.status + 8)); send_to(&u.host, M_LEAVE, me, 2); }
    u.initialized = 0; st_set(US_NOT_CONNECTED, REASON_NONE);
    pthread_mutex_unlock(&U);
    net_close();
}
/* (under U) a network hosted: NetworkInfo ni as the game (or Download Play) gives it */
static void host_begin(const uint8_t *ni) {
    memcpy(u.netinfo, ni, NETINFO_SIZE);
    memcpy(u.netinfo, u.mac, 6);
    if (!u.netinfo[6]) u.netinfo[6] = 11;
    u.netinfo[0x0C] = 0x00; u.netinfo[0x0D] = 0x1F; u.netinfo[0x0E] = 0x32; u.netinfo[0x0F] = 21;
    if (u.netinfo[0x1D] < 2 || u.netinfo[0x1D] > MAX_NODES) u.netinfo[0x1D] = MAX_NODES;
    memset(u.status, 0, STATUS_SIZE); st_set(US_HOST, REASON_ESTABLISHED);
    put16(u.status + 8, 1); u.status[0x2D] = u.netinfo[0x1D]; u.netinfo[0x1C] = 0;
    memset(u.nodes, 0, sizeof u.nodes); memset(u.peer_seen, 0, sizeof u.peer_seen);
    memcpy(u.nodes[0], u.self, NODE_SIZE); put16(u.nodes[0] + 0x20, 1); put16(u.self + 0x20, 1);
    st_node_added(1);
    fprintf(stderr, "uds: hosting a network for up to %d players (port %u)\n", u.netinfo[0x1D], u.port);
    signal_h(u.status_event);
}
/* (under U) the host's network closed: its players told. 0: not hosting */
static int host_end(void) {
    if (st_get() != US_HOST) return 0;
    for (int i = 1; i < MAX_NODES; i++) if (u.peer_seen[i] > 0) send_to(&u.peers[i], M_BYE, NULL, 0);
    memset(u.peer_seen, 0, sizeof u.peer_seen);
    memset(u.status, 0, STATUS_SIZE); st_set(US_NOT_CONNECTED, REASON_NONE); put16(u.status + 8, 1);
    signal_h(u.status_event);
    for (int i = 0; i < 16; i++) if (u.binds[i].used) { u.binds[i].used = 0; signal_h(u.binds[i].event); }
    fprintf(stderr, "uds: the network closed\n");
    return 1;
}
/* (under U) a player leaves the host's network. 0: this copy hosts */
static int net_leave(void) {
    const int st = st_get();
    if (st == US_HOST) return 0;
    uint8_t me[2]; put16(me, le16(u.status + 8));
    if (st == US_CLIENT || st == US_SPECTATOR) send_to(&u.host, M_LEAVE, me, 2);
    const uint16_t nid = le16(u.status + 8);
    memset(u.status, 0, STATUS_SIZE); st_set(US_NOT_CONNECTED, REASON_NONE); put16(u.status + 8, nid);
    signal_h(u.status_event);
    for (int i = 0; i < 16; i++) if (u.binds[i].used) { u.binds[i].used = 0; signal_h(u.binds[i].event); }
    return 1;
}
/* the network NetworkInfo ni names (its host's address from a search) joined as type (1 a player, 2 a spectator):
   waits up to 10 s for the host's answer, asking again every half second (22 s for an online room, whose connection is
   made first, asking every second). 1: joined. (2026-12-26: the user's Steam Deck found their PC's room on their Wi-Fi
   and its 5 requests in 5 s never reached the PC, whose log had nothing; the same join a minute later went at once.
   A timeout now says whether the host's announcements still came meanwhile: heard, the requests were lost on their way
   to it) */
static void send_join(uint8_t type) {   /* (under U) */
    uint8_t body[8 + NODE_SIZE]; memcpy(body, u.mac, 6); body[6] = type; memcpy(body + 7, u.self, NODE_SIZE); body[7 + NODE_SIZE] = own_caps();
    send_to(&u.host, M_JOIN, body, sizeof body);
}
static int net_join(const uint8_t *ni, uint8_t type) {
    pthread_mutex_lock(&U);
    int k = 0;
    while (k < u.nbeacons && memcmp(u.beacons[k].netinfo, ni, 6)) k++;
    const int known = k < u.nbeacons;
    if (known) {
        u.host = u.beacons[k].addr; u.join_result = 0;
        memset(u.status, 0, STATUS_SIZE); st_set(US_CONNECTING, REASON_NONE);
        send_join(type);
    }
    const int online = known && uo_is_addr(&u.host);
    pthread_mutex_unlock(&U);
    int result = known ? 0 : -1;
    const double t0 = now_s(); int sent = known;
    for (int w = 0; known && w < (online ? 220 : 100) && !result; w++) {
        wait_ms(100);
        pthread_mutex_lock(&U); result = u.join_result;
        if (!result && w % (online ? 10 : 5) == (online ? 9 : 4)) {
            sent++; send_join(type); }
        pthread_mutex_unlock(&U);
    }
    if (result != 1) {
        pthread_mutex_lock(&U); if (st_get() == US_CONNECTING) st_set(US_NOT_CONNECTED, REASON_NONE); pthread_mutex_unlock(&U);
        char why[200] = "";
        if (known && result == 0) {
            pthread_mutex_lock(&U);
            int b = 0; while (b < u.nbeacons && memcmp(u.beacons[b].netinfo, ni, 6)) b++;
            const double heard = b < u.nbeacons ? now_s() - u.beacons[b].at : -1.0, took = now_s() - t0;
            pthread_mutex_unlock(&U);
            if (heard >= 0 && heard < 3.0)
                snprintf(why, sizeof why, " after %d requests in %.0f s; its host's announcements still came (%.1f s before): this copy's requests were lost on the way to it (%s)",
                         sent, took, heard, online ? "the room service" : "the local network, or a firewall on the host's computer");
            else
                snprintf(why, sizeof why, " after %d requests in %.0f s; nothing came from its host meanwhile either (its last announcement heard %.0f s before)",
                         sent, took, heard);
        }
        fprintf(stderr, "uds: joining the network %s%s\n", !known ? "failed (its host is not known)" : result == -2 ? "failed (no connection to its host)" :
                result < 0 ? "refused (it is full)" : "timed out", why);
        return 0;
    }
    return 1;
}

/* ---- Download Play (dlp:SRVR, dlp:FKCL): how the game starts co-op (2026-12-25). Its "Create a room" runs Download
   Play's server and its "Search for a room" the "fake client" (a player with the game: nothing to download). Both sides
   then leave that network and play over the game's own (nwm::UDS above), with the passphrase the server handed out.
   On a 3DS the server's network carries Download Play's packets (title broadcasts, a child program, the passphrase);
   here both ends are the port and own the game, so its steps go as the port's DLP messages over the same network,
   reliable where online: ACCEPT (the server takes a player), START (distribution: a fake client needs nothing),
   START_ACK, BEGIN (the passphrase), BEGIN_ACK; the server sends each again every half second until it is answered.
   The layouts (the title and server information the client reads, the states) are Azahar's (its dlp service, GPLv2+,
   used as a reference as 3dbrew is). ---- */
enum { D_NONE, D_SERVER, D_CLIENT };
enum { DM_ACCEPT = 1, DM_START, DM_START_ACK, DM_BEGIN, DM_BEGIN_ACK };
/* a player's steps on the server (by node id - 1) */
enum { DC_NONE, DC_WAITING, DC_ACCEPTED, DC_STARTING, DC_STARTED, DC_BEGINNING, DC_BEGUN };
#define DLP_COMM_ID 0x2810u          /* Download Play's networks' wlan comm id */
#define DLP_TITLE_INFO 0x13A8        /* DLPTitleInfo */
#define DLP_SERVER_INFO 0x298        /* DLPServerInfo */
#define RES_DLP_NO_DATA 0xC880AFEFu  /* (NoData, DLP, NotFound, Status) */
#define RES_DLP_TIMEOUT 0xC920AFFEu  /* (Timeout, DLP, Canceled, Status) */
#define RES_DLP_STATE   0xE0A0AC01u  /* (1, DLP, InvalidState, Usage) */
typedef struct { uint8_t netinfo[NETINFO_SIZE]; uint8_t nodes[MAX_NODES][NODE_SIZE]; } DlpTitle;
static struct {
    int role;
    uint32_t event;                  /* the game's Download Play event (signaled at every change) */
    uint8_t name[20];                /* the user name it gave (UTF-16) */
    /* the server */
    int srvr_state, max_clients, manual;
    uint8_t cl[MAX_NODES]; double cl_sent[MAX_NODES], cl_joined[MAX_NODES];
    uint8_t pass[9]; int begun;
    /* the fake client */
    int clt_state, scanning, max_titles, title_next;
    DlpTitle titles[8]; int ntitles;
    uint8_t host_mac[6];
    double last_scan, joined_at;
} d;
double input_b_pressed_ago(void), input_touched_ago(void);   /* input.c */

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static int is_dlp_net(const uint8_t *ni) { return be32(ni + 0x10) == DLP_COMM_ID; }
static void dlp_signal(void) { signal_h(d.event); }
/* the node info as Download Play gives it (DLPNodeInfo: seed, 4 spare, name, 4 unknown, node id) from a NodeInfo */
static void dlp_node(const uint8_t *nd, uint8_t out[0x28]) {
    memset(out, 0, 0x28);
    memcpy(out, nd, 8); memcpy(out + 0xC, nd + 8, 20); out[0x24] = nd[0x20]; out[0x25] = nd[0x21];
}
/* this copy on the network for Download Play: its node info from the name the game gave */
static void dlp_start(const uint32_t *name_words) {
    uint8_t node[NODE_SIZE]; memset(node, 0, sizeof node);
    if (name_words) memcpy(node + 8, name_words, 20);
    uds_start(node);   /* (the menu's name put in) */
    pthread_mutex_lock(&U); memcpy(d.name, u.self + 8, 20); pthread_mutex_unlock(&U);
}
/* (under U) a DLP message to a player (server) or to the server (client) */
static void dlp_send(int node, int kind, const uint8_t *extra, size_t n) {
    uint8_t body[16]; body[0] = (uint8_t)kind; put16(body + 1, le16(u.status + 8)); if (n) memcpy(body + 3, extra, n);
    if (node >= 2 && node <= MAX_NODES) { if (u.peer_seen[node - 1] > 0) send_to(&u.peers[node - 1], M_DLP, body, 3 + n); }
    else send_to(&u.host, M_DLP, body, 3 + n);
}
static void dlp_server_step(void) {   /* (under U) the server's state from its players' */
    int starting = 0, beginning = 0, any = 0;
    const uint16_t bm = le16(u.status + 0x2E);
    for (int i = 1; i < MAX_NODES; i++) {
        if (d.cl[i] && !(bm & (1 << i))) d.cl[i] = DC_NONE;   /* (left) */
        if (!d.cl[i]) continue;
        any++;
        starting += d.cl[i] == DC_STARTING; beginning += d.cl[i] == DC_BEGINNING;
    }
    (void)any;
    if (d.srvr_state == 6 && !starting) { d.srvr_state = 8; fprintf(stderr, "uds: [dlp] every player is ready: the server can begin the game\n"); dlp_signal(); }
    else if (d.srvr_state == 8 && d.begun && !beginning) { d.srvr_state = 9; fprintf(stderr, "uds: [dlp] every player has the game's passphrase\n"); dlp_signal(); }
}
/* (under U) a player joined the server's network (on_message's JOIN) */
static void dlp_joined(int id) {
    if (d.role != D_SERVER || id < 2 || id > MAX_NODES) return;
    d.cl[id - 1] = d.manual ? DC_WAITING : DC_ACCEPTED; d.cl_joined[id - 1] = now_s();
    if (!d.manual) { dlp_send(id, DM_ACCEPT, NULL, 0); d.cl_sent[id - 1] = now_s(); }
    fprintf(stderr, "uds: [dlp] a player joined the room as node %d%s\n", id, d.manual ? " (to be accepted)" : "");
    dlp_signal();
}
/* (under U) a player's leave message (on_message's LEAVE). Before the host's Start it is their side's cancel (B on their
   "Preparing..." screen) or their game giving up, and the game here says "An error has occurred and the connection was
   lost." (2026-12-26: the user's PC hosting, their Steam Deck joined; the PC's log said only "node 2 left", the Deck's
   nothing; its own line now says whether B was pressed: dlp_client_leaving) */
static void dlp_left(int id) {
    if (d.role != D_SERVER || id < 2 || id > MAX_NODES) return;
    const int c = d.cl[id - 1];
    if (c != DC_WAITING && c != DC_ACCEPTED) return;
    fprintf(stderr, "uds: [dlp] node %d left the room %.0f s after joining, before this host's Start: its game closed Download Play "
                    "(its player canceled, or it gave up), and the game here says the connection was lost\n", id, now_s() - d.cl_joined[id - 1]);
}
/* (under U) this copy's game closing Download Play while in a room that has not started: why, as far as this side knows */
static void dlp_client_leaving(const char *how) {
    if (st_get() != US_CLIENT || (d.clt_state != 64 && d.clt_state != 5)) return;
    const double b = input_b_pressed_ago(), t = input_touched_ago();
    char pressed[96], touched[48] = "";
    if (b >= 0 && b < 60) snprintf(pressed, sizeof pressed, "B pressed %.1f s before", b);
    else snprintf(pressed, sizeof pressed, "B not pressed in the last minute");
    if (t >= 0 && t < 60) snprintf(touched, sizeof touched, ", the touch screen touched %.1f s before", t);
    strncat(pressed, touched, sizeof pressed - strlen(pressed) - 1);
    fprintf(stderr, "uds: [dlp] this copy left the room %.0f s after joining, before the host's Start (its game's %s; %s; the host "
                    "had %s it)\n", now_s() - d.joined_at, how, pressed, d.clt_state == 64 ? "not yet taken" : "taken");
}
/* (under U) a DLP message from a link */
static void dlp_message(const uint8_t *b, size_t n) {
    if (n < 3) return;
    const int kind = b[0], from = le16(b + 1);
    if (d.role == D_SERVER && from >= 2 && from <= MAX_NODES) {
        uint8_t *c = &d.cl[from - 1];
        if (kind == DM_START_ACK && *c == DC_STARTING) *c = DC_STARTED;
        else if (kind == DM_BEGIN_ACK && *c == DC_BEGINNING) *c = DC_BEGUN;
        dlp_server_step();
    } else if (d.role == D_CLIENT) {
        if (kind == DM_ACCEPT && d.clt_state == 64) { d.clt_state = 5; dlp_signal(); }
        else if (kind == DM_START) { if (d.clt_state < 7) { d.clt_state = 7; fprintf(stderr, "uds: [dlp] the room's server starts: nothing to download\n"); dlp_signal(); } dlp_send(1, DM_START_ACK, NULL, 0); }
        else if (kind == DM_BEGIN && n >= 12) {
            if (d.clt_state != 9) { memcpy(d.pass, b + 3, 9); d.clt_state = 9; fprintf(stderr, "uds: [dlp] the server began the game: its passphrase came\n"); dlp_signal(); }
            dlp_send(1, DM_BEGIN_ACK, NULL, 0);
        }
    }
}
static void scan_now(void);
/* (under U, the network thread, every tenth of a second) messages not answered sent again; a client's search kept
   going, the rooms found kept as Download Play's titles */
static void dlp_tick(double t) {
    if (d.role == D_SERVER) {
        for (int i = 1; i < MAX_NODES; i++) {
            const int c = d.cl[i];
            if ((c != DC_ACCEPTED || d.srvr_state > 2) && c != DC_STARTING && c != DC_BEGINNING) continue;
            if (t - d.cl_sent[i] < 0.5) continue;
            d.cl_sent[i] = t;
            if (c == DC_ACCEPTED) dlp_send(i + 1, DM_ACCEPT, NULL, 0);
            else if (c == DC_STARTING) dlp_send(i + 1, DM_START, NULL, 0);
            else dlp_send(i + 1, DM_BEGIN, d.pass, 9);
        }
        dlp_server_step();
    } else if (d.role == D_CLIENT && d.scanning) {
        if (t - d.last_scan >= 1.0) { d.last_scan = t; scan_now(); }
        for (int k = 0; k < u.nbeacons && d.ntitles < d.max_titles && d.ntitles < 8; k++) {
            const Beacon *e = &u.beacons[k];
            if (t - e->at > 8.0 || !is_dlp_net(e->netinfo)) continue;
            int have = 0;
            for (int j = 0; j < d.ntitles; j++) if (!memcmp(d.titles[j].netinfo, e->netinfo, 6)) { have = 1; memcpy(d.titles[j].netinfo, e->netinfo, NETINFO_SIZE); memcpy(d.titles[j].nodes, e->nodes, sizeof e->nodes); }
            if (have) continue;
            memcpy(d.titles[d.ntitles].netinfo, e->netinfo, NETINFO_SIZE); memcpy(d.titles[d.ntitles].nodes, e->nodes, sizeof e->nodes);
            d.ntitles++;
            fprintf(stderr, "uds: [dlp] a room found (%d of %d players)\n", e->netinfo[0x1C], e->netinfo[0x1D]);
            dlp_signal();
        }
    }
}
static int dlp_title_index(const uint8_t *mac) { for (int j = 0; j < d.ntitles; j++) if (!memcmp(d.titles[j].netinfo, mac, 6)) return j; return -1; }
/* DLPTitleInfo for a room: the game checks the unique id (its own program's, the child's id low word >> 8) */
static void dlp_title_info(const DlpTitle *ti, uint8_t *out) {
    memset(out, 0, DLP_TITLE_INFO);
    put32(out, (uint32_t)(dump_release_program(g_release) & 0xFFFFFFFFu) >> 8);
    memcpy(out + 8, ti->netinfo, 6);
    static const char name[] = "Luigi's Mansion";
    for (int i = 0; name[i]; i++) { out[0x20 + 2 * i] = (uint8_t)name[i]; out[0xA0 + 2 * i] = (uint8_t)name[i]; }
}
/* DLPServerInfo for a room: its address, players and their names */
static void dlp_server_info(const DlpTitle *ti, uint8_t *out) {
    memset(out, 0, DLP_SERVER_INFO);
    memcpy(out, ti->netinfo, 6); out[7] = 3; out[8] = ti->netinfo[0x1D]; out[9] = ti->netinfo[0x1C];
    uint16_t bm = 0;
    for (int i = 0; i < MAX_NODES; i++) {
        const uint16_t id = le16(ti->nodes[i] + 0x20);
        if (!id) continue;
        bm |= (uint16_t)(1 << (id - 1));
        dlp_node(ti->nodes[i], out + 0x10 + 0x28 * i);
    }
    put16(out + 0xA, bm); put32(out + 0x294, 6);
}

/* the game's co-op screen now, for the menu's notice over it (src/lm/overlay.cpp DrawCoopNotice): 1 a room open for a
   player (Create a room), 2 searching (Search for a room), 0 neither */
int uds_dlp_phase(void) {
    pthread_mutex_lock(&U);
    const int ph = d.role == D_SERVER && d.srvr_state == 2 ? 1 : d.role == D_CLIENT && d.scanning ? 2 : 0;
    pthread_mutex_unlock(&U);
    return ph;
}

/* dlp:SRVR: the room's host */
void dlp_srvr_handle(KThread *t, uint32_t *cmd, KObject *s) {
    (void)t; (void)s;
    const uint32_t id = cmd[0] >> 16;
    if (trace()) { fprintf(stderr, "uds: [dlp] server command %08x:", cmd[0]); for (uint32_t i = 1; i <= (((cmd[0] >> 6) & 0x3F) + (cmd[0] & 0x3F)) && i < 20; i++) fprintf(stderr, " %08x", cmd[i]); fprintf(stderr, "\n"); }
    switch (id) {
    case 0x01: case 0x0F: {   /* Initialize / InitializeWithName(shared memory size, max clients, process id, .., [name, ..], shared memory, event) */
        const uint32_t ev = id == 0x0F ? cmd[15] : cmd[9];
        dlp_start(id == 0x0F ? &cmd[7] : NULL);
        pthread_mutex_lock(&U);
        d.role = D_SERVER; d.event = ev; d.max_clients = (int)(uint8_t)cmd[2]; d.srvr_state = 1; d.manual = 0;
        memset(d.cl, 0, sizeof d.cl); memset(d.pass, 0, sizeof d.pass); d.begun = 0;
        pthread_mutex_unlock(&U);
        fprintf(stderr, "uds: [dlp] a room for up to %d more players\n", d.max_clients);
        reply(cmd, 1, RES_OK); return;
    }
    case 0x02:   /* Finalize */
        pthread_mutex_lock(&U);
        if (d.srvr_state == 9) uo_hold(30);   /* (the game's own network comes next, with the same players) */
        host_end(); d.role = D_NONE; d.srvr_state = 0;
        pthread_mutex_unlock(&U);
        uds_stop();
        reply(cmd, 1, RES_OK); return;
    case 0x03: pthread_mutex_lock(&U); cmd[2] = (uint32_t)d.srvr_state; pthread_mutex_unlock(&U); cmd[0] = HDR(3, 2, 0); cmd[1] = RES_OK; return;   /* GetServerState */
    case 0x04: cmd[0] = HDR(4, 7, 0); cmd[1] = RES_OK; memset(&cmd[2], 0, 0x18); return;   /* GetEventDescription */
    case 0x05: {   /* StartHosting(manual accept, channel): Download Play's network */
        uint8_t ni[NETINFO_SIZE]; memset(ni, 0, sizeof ni);
        ni[6] = (uint8_t)cmd[2]; ni[0x12] = (uint8_t)(DLP_COMM_ID >> 8); ni[0x13] = (uint8_t)DLP_COMM_ID; ni[0x1D] = (uint8_t)(d.max_clients + 1);
        pthread_mutex_lock(&U);
        d.manual = (int)(cmd[1] & 1);
        host_begin(ni);
        d.srvr_state = 2;
        pthread_mutex_unlock(&U);
        fprintf(stderr, "uds: [dlp] the room is open (players %s)\n", d.manual ? "accepted by the host" : "taken as they come");
        reply(cmd, 1, RES_OK); return;
    }
    case 0x06: pthread_mutex_lock(&U); if (d.srvr_state == 2) d.srvr_state = 1; pthread_mutex_unlock(&U); reply(cmd, 1, RES_OK); return;   /* EndHosting */
    case 0x07: {   /* StartDistribution: a fake client has nothing to download */
        pthread_mutex_lock(&U);
        d.srvr_state = 6;
        for (int i = 1; i < MAX_NODES; i++) if (d.cl[i] == DC_ACCEPTED) { d.cl[i] = DC_STARTING; d.cl_sent[i] = now_s(); dlp_send(i + 1, DM_START, NULL, 0); }
        dlp_server_step();
        pthread_mutex_unlock(&U);
        reply(cmd, 1, RES_OK); return;
    }
    case 0x08: {   /* BeginGame(passphrase: 9 bytes) */
        pthread_mutex_lock(&U);
        memcpy(d.pass, &cmd[1], 9); d.begun = 1;
        for (int i = 1; i < MAX_NODES; i++) if (d.cl[i] == DC_STARTED) { d.cl[i] = DC_BEGINNING; d.cl_sent[i] = now_s(); dlp_send(i + 1, DM_BEGIN, d.pass, 9); }
        if (d.srvr_state < 8) d.srvr_state = 8;
        dlp_server_step();
        pthread_mutex_unlock(&U);
        fprintf(stderr, "uds: [dlp] the host begins the game\n");
        reply(cmd, 1, RES_OK); return;
    }
    case 0x09: {   /* AcceptClient(node) */
        const int n = (int)(uint16_t)cmd[1];
        pthread_mutex_lock(&U);
        const int ok = n >= 2 && n <= MAX_NODES && d.cl[n - 1];
        if (ok && d.cl[n - 1] == DC_WAITING) { d.cl[n - 1] = DC_ACCEPTED; d.cl_sent[n - 1] = now_s(); dlp_send(n, DM_ACCEPT, NULL, 0); }
        pthread_mutex_unlock(&U);
        reply(cmd, 1, ok ? RES_OK : RES_DLP_NO_DATA); return;
    }
    case 0x0A: {   /* DisconnectClient(node) */
        const int n = (int)(uint16_t)cmd[1];
        pthread_mutex_lock(&U);
        if (n >= 2 && n <= MAX_NODES && u.peer_seen[n - 1] > 0) { send_to(&u.peers[n - 1], M_BYE, NULL, 0); u.peer_seen[n - 1] = 0; st_node_removed(n); host_tell_nodes(0); d.cl[n - 1] = DC_NONE; }
        pthread_mutex_unlock(&U);
        reply(cmd, 1, RES_OK); return;
    }
    case 0x0B: {   /* GetConnectingClients(count, buffer) -> how many, their node ids */
        const uint32_t len = cmd[1], desc = cmd[2], out = cmd[3];
        uint32_t k = 0;
        pthread_mutex_lock(&U);
        dlp_server_step();
        for (int i = 1; i < MAX_NODES; i++) if (d.cl[i]) { if (out && k < len) put16(g_mem + out + 2 * k, (uint16_t)(i + 1)); k++; }
        pthread_mutex_unlock(&U);
        cmd[0] = HDR(0xB, 2, 2); cmd[1] = RES_OK; cmd[2] = k; cmd[3] = desc; cmd[4] = out;
        return;
    }
    case 0x0C: {   /* GetClientInfo(node) -> DLPNodeInfo */
        const uint16_t want = (uint16_t)cmd[1];
        uint8_t ni[0x28]; int found = 0;
        pthread_mutex_lock(&U);
        for (int i = 0; i < MAX_NODES && !found; i++) if (le16(u.nodes[i] + 0x20) == want) { dlp_node(u.nodes[i], ni); found = 1; }
        pthread_mutex_unlock(&U);
        if (!found) { reply(cmd, 1, RES_DLP_NO_DATA); return; }
        cmd[0] = HDR(0xC, 11, 0); cmd[1] = want == 1 ? RES_DLP_NO_DATA : RES_OK; memcpy(&cmd[2], ni, 0x28);
        return;
    }
    case 0x0D: {   /* GetClientState(node) -> state, units total, units received, 0, 0 */
        const int n = (int)(uint16_t)cmd[1];
        pthread_mutex_lock(&U);
        dlp_server_step();
        const int c = n >= 2 && n <= MAX_NODES ? d.cl[n - 1] : DC_NONE;
        pthread_mutex_unlock(&U);
        if (!c) { reply(cmd, 1, RES_DLP_NO_DATA); return; }
        static const uint8_t lle[] = { 1, 64, 5, 6, 7, 9, 9 };
        cmd[0] = HDR(0xD, 6, 0); cmd[1] = RES_OK; cmd[2] = (uint32_t)lle[c] << 24 | (uint32_t)(c >= DC_ACCEPTED) << 16 | (uint32_t)n;
        cmd[3] = cmd[4] = cmd[5] = cmd[6] = 0;
        return;
    }
    case 0x0E: cmd[0] = HDR(0xE, 2, 0); cmd[1] = RES_OK; cmd[2] = 0; return;   /* IsChild: no, this is the game */
    case 0x10: cmd[0] = HDR(0x10, 2, 0); cmd[1] = RES_OK; cmd[2] = 0; return;  /* GetDupNoticeNeed: no system update to tell of */
    default: {
        static uint32_t seen[32]; static int nseen;
        int first = 1; for (int i = 0; i < nseen; i++) if (seen[i] == cmd[0]) first = 0;
        if (first && nseen < 32) { seen[nseen++] = cmd[0]; fprintf(stderr, "uds: [dlp] server command %08x not known (replying success)\n", cmd[0]); }
        reply(cmd, 1, RES_OK);
    }
    }
}

/* dlp:FKCL: a player who owns the game, finding and joining a room */
void dlp_fkcl_handle(KThread *t, uint32_t *cmd, KObject *s) {
    (void)t; (void)s;
    const uint32_t id = cmd[0] >> 16;
    if (trace()) { fprintf(stderr, "uds: [dlp] client command %08x:", cmd[0]); for (uint32_t i = 1; i <= (((cmd[0] >> 6) & 0x3F) + (cmd[0] & 0x3F)) && i < 20; i++) fprintf(stderr, " %08x", cmd[i]); fprintf(stderr, "\n"); }
    switch (id) {
    case 0x01: case 0x11: {   /* Initialize / InitializeWithName(shared memory size, max titles, [name, ..], shared memory, event) */
        const uint32_t ev = id == 0x11 ? cmd[11] : cmd[5];
        dlp_start(id == 0x11 ? &cmd[3] : NULL);
        pthread_mutex_lock(&U);
        d.role = D_CLIENT; d.event = ev; d.clt_state = 1; d.scanning = 0; d.ntitles = 0; d.title_next = 0;
        d.max_titles = cmd[2] > 0 && cmd[2] < 8 ? (int)cmd[2] : 8;
        memset(d.pass, 0, sizeof d.pass);
        pthread_mutex_unlock(&U);
        reply(cmd, 1, RES_OK); return;
    }
    case 0x02:   /* Finalize */
        pthread_mutex_lock(&U);
        if (d.clt_state == 9) uo_hold(30);   /* (the host's game network comes next) */
        dlp_client_leaving("Finalize");
        net_leave(); d.role = D_NONE; d.scanning = 0; d.clt_state = 0;
        pthread_mutex_unlock(&U);
        uds_stop();
        reply(cmd, 1, RES_OK); return;
    case 0x03: cmd[0] = HDR(3, 7, 0); cmd[1] = RES_OK; memset(&cmd[2], 0, 0x18); return;   /* GetEventDescription */
    case 0x04: cmd[0] = HDR(4, 2, 0); cmd[1] = RES_OK; cmd[2] = 0x0421; return;            /* GetChannels */
    case 0x05: {   /* StartScan(channel handle, title id, address, ..) */
        pthread_mutex_lock(&U);
        if (d.scanning || st_get() == US_CLIENT) { pthread_mutex_unlock(&U); reply(cmd, 1, RES_DLP_STATE); return; }
        d.scanning = 1; d.clt_state = 2; d.ntitles = 0; d.title_next = 0; d.last_scan = 0;
        pthread_mutex_unlock(&U);
        fprintf(stderr, "uds: [dlp] searching for rooms\n");
        reply(cmd, 1, RES_OK); return;
    }
    case 0x06: pthread_mutex_lock(&U); d.scanning = 0; if (d.clt_state == 2) d.clt_state = 1; pthread_mutex_unlock(&U); reply(cmd, 1, RES_OK); return;   /* StopScan */
    case 0x07: case 0x08: case 0x09: {   /* GetServerInfo(address) / GetTitleInfo(address, title id) / GetTitleInfoInOrder(reset) */
        const uint32_t out = cmd[0x41];
        pthread_mutex_lock(&U);
        int k;
        if (id == 0x09) { if (cmd[1] & 0xFF) d.title_next = 0; k = d.title_next < d.ntitles ? d.title_next++ : -1; }
        else k = dlp_title_index((const uint8_t *)&cmd[1]);
        static uint8_t buf[DLP_TITLE_INFO];
        const uint32_t size = id == 0x07 ? DLP_SERVER_INFO : DLP_TITLE_INFO;
        if (k >= 0) { if (id == 0x07) dlp_server_info(&d.titles[k], buf); else dlp_title_info(&d.titles[k], buf); }
        pthread_mutex_unlock(&U);
        if (k < 0) { reply(cmd, 1, RES_DLP_NO_DATA); return; }
        if (out) memcpy(g_mem + out, buf, size);
        cmd[0] = HDR(id, 1, 2); cmd[1] = RES_OK; cmd[2] = (size << 14) | 2; cmd[3] = out;
        return;
    }
    case 0x0A: {   /* DeleteScanInfo(address) */
        pthread_mutex_lock(&U);
        const int k = dlp_title_index((const uint8_t *)&cmd[1]);
        if (k >= 0) { memmove(&d.titles[k], &d.titles[k + 1], sizeof d.titles[0] * (size_t)(d.ntitles - k - 1)); d.ntitles--; }
        pthread_mutex_unlock(&U);
        reply(cmd, 1, k >= 0 ? RES_OK : RES_DLP_NO_DATA); return;
    }
    case 0x0B: {   /* StartSession(address, child title id): the room joined */
        pthread_mutex_lock(&U);
        const int k = dlp_title_index((const uint8_t *)&cmd[1]);
        uint8_t ni[NETINFO_SIZE];
        if (k >= 0) { memcpy(ni, d.titles[k].netinfo, NETINFO_SIZE); memcpy(d.host_mac, ni, 6); d.scanning = 0; }
        pthread_mutex_unlock(&U);
        if (k < 0) { reply(cmd, 1, RES_DLP_NO_DATA); return; }
        fprintf(stderr, "uds: [dlp] joining a room\n");
        const int ok = net_join(ni, 1);
        pthread_mutex_lock(&U); d.clt_state = ok ? (d.clt_state >= 5 ? d.clt_state : 64) : 1; d.joined_at = now_s(); pthread_mutex_unlock(&U);
        reply(cmd, 1, ok ? RES_OK : RES_DLP_TIMEOUT); return;
    }
    case 0x0C: {   /* GetMyStatus -> state, units total, units received, 0, 0 */
        pthread_mutex_lock(&U);
        const int st = st_get(), in = st == US_CLIENT;
        const uint32_t w = (uint32_t)(d.clt_state == 64 ? 5 : d.clt_state) << 24 | (uint32_t)in << 16 | (in ? le16(u.status + 8) : 0);
        pthread_mutex_unlock(&U);
        cmd[0] = HDR(0xC, 6, 0); cmd[1] = RES_OK; cmd[2] = w; cmd[3] = cmd[4] = cmd[5] = cmd[6] = 0;
        return;
    }
    case 0x0D: {   /* GetConnectingNodes(count) -> how many, their node ids */
        const uint32_t len = cmd[1] & 0xFFFF, out = cmd[0x41];
        uint32_t k = 0;
        pthread_mutex_lock(&U);
        for (int i = 0; i < MAX_NODES; i++) { const uint16_t n = le16(u.status + 0xC + 2 * i); if (!n) continue; if (out && k < len) put16(g_mem + out + 2 * k, n); k++; }
        const uint32_t total = u.status[0x2C];
        pthread_mutex_unlock(&U);
        cmd[0] = HDR(0xD, 2, 2); cmd[1] = RES_OK; cmd[2] = total; cmd[3] = ((len * 2) << 14) | 2; cmd[4] = out;
        (void)k;
        return;
    }
    case 0x0E: {   /* GetNodeInfo(node) -> DLPNodeInfo */
        const uint16_t want = (uint16_t)cmd[1];
        uint8_t ni[0x28]; int found = 0;
        pthread_mutex_lock(&U);
        for (int i = 0; i < MAX_NODES && !found; i++) if (le16(u.nodes[i] + 0x20) == want) { dlp_node(u.nodes[i], ni); found = 1; }
        pthread_mutex_unlock(&U);
        if (!found) { reply(cmd, 1, RES_DLP_NO_DATA); return; }
        cmd[0] = HDR(0xE, 11, 0); cmd[1] = RES_OK; memcpy(&cmd[2], ni, 0x28);
        return;
    }
    case 0x0F: {   /* GetWirelessRebootPassphrase -> 9 bytes */
        pthread_mutex_lock(&U); uint8_t p[12] = {0}; memcpy(p, d.pass, 9); pthread_mutex_unlock(&U);
        cmd[0] = HDR(0xF, 4, 0); cmd[1] = RES_OK; memcpy(&cmd[2], p, 12);
        return;
    }
    case 0x10:   /* StopSession */
        pthread_mutex_lock(&U); dlp_client_leaving("StopSession"); net_leave(); if (d.clt_state != 9) d.clt_state = 1; pthread_mutex_unlock(&U);
        reply(cmd, 1, RES_OK); return;
    default: {
        static uint32_t seen[32]; static int nseen;
        int first = 1; for (int i = 0; i < nseen; i++) if (seen[i] == cmd[0]) first = 0;
        if (first && nseen < 32) { seen[nseen++] = cmd[0]; fprintf(stderr, "uds: [dlp] client command %08x not known (replying success)\n", cmd[0]); }
        reply(cmd, 1, RES_OK);
    }
    }
}

/* (under U) a search: this network and the online rooms known (uds_online.c: beacons from their links' addresses) */
static void scan_now(void) {
    scan_send(); u.last_scan = now_s();
    static struct sockaddr_in ra[8]; static uint8_t ri[8][UO_INFO_MAX];
    const int nr = uo_scan(ra, ri, 8);
    for (int r = 0; r < nr; r++) beacon_store(&ra[r], ri[r]);
}

void uds_handle(KThread *t, uint32_t *cmd, KObject *s) {
    (void)t; (void)s;
    const uint32_t id = cmd[0] >> 16;
    if (trace()) {
        const uint32_t n = ((cmd[0] >> 6) & 0x3F) + (cmd[0] & 0x3F);
        fprintf(stderr, "uds: command %08x:", cmd[0]);
        for (uint32_t i = 1; i <= n && i < 24; i++) fprintf(stderr, " %08x", cmd[i]);
        fprintf(stderr, "\n");
    }
    switch (id) {
    case 0x1B: case 0x01: {   /* InitializeWithVersion / Initialize: (shared memory size, NodeInfo[, version], shared memory) */
        uds_start((const uint8_t *)&cmd[2]);
        cmd[0] = HDR(id, 1, 2); cmd[1] = RES_OK; cmd[2] = 0; cmd[3] = k_new_handle(k_obj(u.status_event));
        return;
    }
    case 0x03:   /* Shutdown */
        uds_stop();
        reply(cmd, 1, RES_OK); return;
    case 0x15: reply(cmd, 1, RES_OK); return;   /* SetMaxSendDelay */
    case 0x0B: {   /* GetConnectionStatus: and the changed nodes cleared */
        pthread_mutex_lock(&U);
        uint8_t st[STATUS_SIZE]; memcpy(st, u.status, STATUS_SIZE); put16(u.status + 0xA, 0);
        pthread_mutex_unlock(&U);
        cmd[0] = HDR(0xB, 13, 0); cmd[1] = RES_OK; memcpy(&cmd[2], st, STATUS_SIZE);
        return;
    }
    case 0x0D: {   /* GetNodeInformation(node id) */
        const uint16_t want = (uint16_t)cmd[1];
        pthread_mutex_lock(&U);
        const uint8_t *found = NULL;
        for (int i = 0; i < MAX_NODES && !found; i++) if (le16(u.nodes[i] + 0x20) == want) found = u.nodes[i];
        if (found) { cmd[0] = HDR(0xD, 11, 0); cmd[1] = RES_OK; memcpy(&cmd[2], found, NODE_SIZE); }
        pthread_mutex_unlock(&U);
        if (!found) reply(cmd, 1, RES_UDS_NOT_FOUND);
        return;
    }
    case 0x12: {   /* Bind(bind id, receive buffer size, channel, node) -> event */
        pthread_mutex_lock(&U);
        int k = -1;
        for (int i = 0; i < 16; i++) if (u.binds[i].used && u.binds[i].channel == (uint8_t)cmd[3]) k = i;   /* (the channel again) */
        for (int i = 0; i < 16 && k < 0; i++) if (!u.binds[i].used) k = i;
        if (k >= 0) {
            Bind *b = &u.binds[k];
            if (!b->event) b->event = new_event();
            b->used = 1; b->bind_id = cmd[1]; b->channel = (uint8_t)cmd[3]; b->node = (uint16_t)cmd[4]; b->head = b->count = 0;
            cmd[0] = HDR(0x12, 1, 2); cmd[1] = RES_OK; cmd[2] = 0; cmd[3] = k_new_handle(k_obj(b->event));
        }
        pthread_mutex_unlock(&U);
        if (k < 0) reply(cmd, 1, 0xC86107F8u);
        return;
    }
    case 0x13: {   /* Unbind(bind id) */
        const uint32_t bid = cmd[1];
        pthread_mutex_lock(&U);
        for (int i = 0; i < 16; i++) if (u.binds[i].used && u.binds[i].bind_id == bid) { u.binds[i].used = 0; signal_h(u.binds[i].event); }
        pthread_mutex_unlock(&U);
        cmd[0] = HDR(0x13, 5, 0); cmd[1] = RES_OK; cmd[2] = bid; cmd[3] = cmd[4] = cmd[5] = 0;
        return;
    }
    case 0x1D: case 0x04: {   /* BeginHostingNetwork(passphrase size, NetworkInfo, passphrase) */
        const uint32_t ni_ptr = id == 0x1D ? cmd[3] : 0;
        uint8_t ni[NETINFO_SIZE]; memset(ni, 0, sizeof ni);
        if (ni_ptr) memcpy(ni, g_mem + ni_ptr, NETINFO_SIZE); else memcpy(ni, &cmd[1], 0x3C);
        if (trace()) { fprintf(stderr, "uds: the game's network to host:"); for (int i = 0; i < 0x48; i++) fprintf(stderr, " %02x", ni[i]);
                       fprintf(stderr, "; passphrase"); for (uint32_t i = 0; id == 0x1D && cmd[5] && i < cmd[1] && i < 64; i++) fprintf(stderr, " %02x", g_mem[cmd[5] + i]); fprintf(stderr, "\n"); }
        pthread_mutex_lock(&U); host_begin(ni); pthread_mutex_unlock(&U);
        reply(cmd, 1, RES_OK); return;
    }
    case 0x10: {   /* SetApplicationData(size, data) */
        const uint32_t size = cmd[1], ptr = cmd[3];
        if (size > APPDATA_MAX) { reply(cmd, 1, RES_UDS_TOO_LARGE); return; }
        pthread_mutex_lock(&U);
        u.netinfo[0x3F] = (uint8_t)size; if (ptr) memcpy(u.netinfo + 0x40, g_mem + ptr, size);
        pthread_mutex_unlock(&U);
        reply(cmd, 1, RES_OK); return;
    }
    case 0x11: {   /* GetApplicationData(size) -> size, data */
        pthread_mutex_lock(&U);
        const uint32_t have = u.netinfo[0x3F], out = cmd[0x41];
        const uint32_t give = cmd[1] >= have ? have : 0;
        if (give && out) memcpy(g_mem + out, u.netinfo + 0x40, give);
        pthread_mutex_unlock(&U);
        cmd[0] = HDR(0x11, 2, 2); cmd[1] = RES_OK; cmd[2] = give; cmd[3] = (give << 14) | 2; cmd[4] = out;
        return;
    }
    case 0x1A: {   /* GetChannel */
        pthread_mutex_lock(&U); const int st = st_get(); const uint8_t ch = u.netinfo[6]; pthread_mutex_unlock(&U);
        cmd[0] = HDR(0x1A, 2, 0); cmd[1] = RES_OK; cmd[2] = st == US_NOT_CONNECTED ? 0 : (ch ? ch : 11); return;
    }
    case 0x0F: {   /* RecvBeaconBroadcastData(out size, .., MAC, .., wlan comm id, id, event, out buffer) */
        const uint32_t size = cmd[1], out = cmd[20], comm = cmd[15];
        pthread_mutex_lock(&U); scan_now(); pthread_mutex_unlock(&U);
        wait_ms(150);   /* (time for the hosts' answers; a 3DS scan takes about that) */
        uint8_t mac[6]; memcpy(mac, &cmd[4], 6);
        const int any = !memcmp(mac, "\0\0\0\0\0\0", 6) || !memcmp(mac, "\xff\xff\xff\xff\xff\xff", 6);
        uint32_t o = 12, entries = 0;
        static uint8_t frame[1024];
        pthread_mutex_lock(&U);
        const double t = now_s();
        for (int k = 0; k < u.nbeacons; k++) {
            const Beacon *e = &u.beacons[k];
            /* (kept 8 s, and searched for every second meanwhile (net_thread): one answer late over Wi-Fi had emptied a
               Steam Deck's list between two of the game's searches, 5 s apart, and its Join pressed Create) */
            if (t - e->at > 8.0 || (!any && memcmp(e->netinfo, mac, 6))) continue;
            if (comm && be32(e->netinfo + 0x10) != comm) continue;   /* (another wlan comm id: Download Play's rooms) */
            const size_t fl = beacon_frame(e->netinfo, e->nodes, frame);
            if (o + 0x1C + fl > size) break;
            uint8_t h[0x1C]; memset(h, 0, sizeof h);
            put32(h, (uint32_t)(0x1C + fl)); h[5] = e->netinfo[6] ? e->netinfo[6] : 11; memcpy(h + 8, e->netinfo, 6);
            put32(h + 0x14, (uint32_t)(0x1C + fl)); put32(h + 0x18, 0x1C);
            if (out) { memcpy(g_mem + out + o, h, sizeof h); memcpy(g_mem + out + o + 0x1C, frame, fl); }
            o += (uint32_t)(0x1C + fl); entries++;
        }
        pthread_mutex_unlock(&U);
        if (out && size >= 12) { put32(g_mem + out, size); put32(g_mem + out + 4, o); put32(g_mem + out + 8, entries); }
        { static int told = -1; if ((int)entries != told) { told = (int)entries; fprintf(stderr, "uds: a scan finds %u network%s\n", entries, entries == 1 ? "" : "s"); } }
        cmd[0] = HDR(0xF, 1, 2); cmd[1] = RES_OK; cmd[2] = (size << 4) | 0xC; cmd[3] = out;
        return;
    }
    case 0x1F: case 0x0E: {   /* DecryptBeaconData(NetworkInfo, tag 24, tag 25) -> NodeInfo[16] */
        const uint32_t ni = cmd[2], d0 = cmd[4], d0s = cmd[3] >> 14, d1 = cmd[6], d1s = cmd[5] >> 14, out = cmd[0x41];
        uint8_t payload[0x12 + MAX_NODES * 0x1E]; size_t n = 0;
        memset(payload, 0, sizeof payload);
        if (d0 && d0s > 4) { const size_t k = d0s - 4 < sizeof payload ? d0s - 4 : sizeof payload; memcpy(payload, g_mem + d0 + 4, k); n = k; }
        if (d1 && d1s > 4 && n < sizeof payload) { const size_t k = d1s - 4 < sizeof payload - n ? d1s - 4 : sizeof payload - n; memcpy(payload + n, g_mem + d1 + 4, k); n += k; }
        const int max = ni && rd8(ni + 0x1D) > 0 && rd8(ni + 0x1D) <= MAX_NODES ? (int)rd8(ni + 0x1D) : MAX_NODES;
        uint8_t nodes[MAX_NODES][NODE_SIZE]; memset(nodes, 0, sizeof nodes);
        for (int i = 0; i < max && 0x12 + (size_t)(i + 1) * 0x1E <= n; i++) {
            const uint8_t *p = payload + 0x12 + (size_t)i * 0x1E;
            for (int b = 0; b < 8; b++) nodes[i][b] = p[7 - b];
            for (int c = 0; c < 10; c++) { nodes[i][8 + 2 * c] = p[8 + 2 * c + 1]; nodes[i][8 + 2 * c + 1] = p[8 + 2 * c]; }
            nodes[i][0x20] = p[29]; nodes[i][0x21] = p[28];
        }
        if (out) memcpy(g_mem + out, nodes, sizeof nodes);
        cmd[0] = HDR(id, 1, 2); cmd[1] = RES_OK; cmd[2] = ((uint32_t)sizeof nodes << 14) | 2; cmd[3] = out;
        return;
    }
    case 0x1E: case 0x09: {   /* ConnectToNetwork(type, passphrase size, NetworkInfo, passphrase): waits up to 5 s */
        const uint32_t ni_ptr = id == 0x1E ? cmd[4] : 0;
        uint8_t ni[NETINFO_SIZE]; memset(ni, 0, sizeof ni);
        if (ni_ptr) memcpy(ni, g_mem + ni_ptr, NETINFO_SIZE); else memcpy(ni, &cmd[1], 0x3C);
        const uint8_t type = (uint8_t)(id == 0x1E ? cmd[1] : cmd[16]);
        if (trace()) { fprintf(stderr, "uds: the game's network to join:"); for (int i = 0; i < 0x48; i++) fprintf(stderr, " %02x", ni[i]);
                       fprintf(stderr, "; passphrase"); for (uint32_t i = 0; id == 0x1E && cmd[6] && i < cmd[2] && i < 64; i++) fprintf(stderr, " %02x", g_mem[cmd[6] + i]); fprintf(stderr, "\n"); }
        reply(cmd, 1, net_join(ni, type) ? RES_OK : RES_UDS_TIMEOUT); return;
    }
    case 0x0A: {   /* DisconnectNetwork (a player) */
        pthread_mutex_lock(&U); const int ok = net_leave(); pthread_mutex_unlock(&U);
        reply(cmd, 1, ok ? RES_OK : RES_UDS_BAD_STATE); return;
    }
    case 0x08: {   /* DestroyNetwork (the host) */
        pthread_mutex_lock(&U); const int ok = host_end(); pthread_mutex_unlock(&U);
        reply(cmd, 1, ok ? RES_OK : RES_UDS_BAD_STATE); return;
    }
    case 0x05: {   /* EjectClient(node id) */
        const uint16_t nid = (uint16_t)cmd[1];
        pthread_mutex_lock(&U);
        if (st_get() == US_HOST)
            for (int i = 1; i < MAX_NODES; i++)
                if (u.peer_seen[i] > 0 && (nid == 0xFFFF || nid == i + 1)) { send_to(&u.peers[i], M_BYE, NULL, 0); u.peer_seen[i] = 0; st_node_removed(i + 1); }
        host_tell_nodes(0); signal_h(u.status_event);
        pthread_mutex_unlock(&U);
        reply(cmd, 1, RES_OK); return;
    }
    case 0x06: case 0x07: reply(cmd, 1, RES_OK); return;   /* EjectSpectators, UpdateNetworkAttribute */
    case 0x17: {   /* SendTo(.., dest node, channel, .., size, flags, data) */
        const uint16_t dst = (uint16_t)cmd[2]; const uint8_t channel = (uint8_t)cmd[3]; const uint32_t size = cmd[5], ptr = cmd[8];
        if (size > MAX_PACKET) { reply(cmd, 1, RES_UDS_TOO_LARGE); return; }
        pthread_mutex_lock(&U);
        const int st = st_get(); const uint16_t me = le16(u.status + 8);
        if (st != US_HOST && st != US_CLIENT) { pthread_mutex_unlock(&U); reply(cmd, 1, RES_UDS_BAD_STATE); return; }
        if (!dst || dst == me) { pthread_mutex_unlock(&U); reply(cmd, 1, RES_UDS_NOT_FOUND); return; }
        uint8_t body[8 + MAX_PACKET];
        put16(body, me); put16(body + 2, dst); body[4] = channel; body[5] = (uint8_t)cmd[6]; put16(body + 6, (uint16_t)size);
        if (ptr) memcpy(body + 8, g_mem + ptr, size); else memset(body + 8, 0, size);
        if (trace()) {
            char hex[3 * 512 + 1]; int o = 0;
            for (uint32_t i = 0; i < size && i < 512; i++) o += snprintf(hex + o, sizeof hex - (size_t)o, "%02x ", body[8 + i]);
            fprintf(stderr, "uds: send to %04x, channel %u, flags %02x, %u bytes: %s\n", dst, channel, (unsigned)(uint8_t)cmd[6], size, hex);
        }
        if (st == US_HOST) { for (int i = 1; i < MAX_NODES; i++) if (u.peer_seen[i] > 0 && (dst == 0xFFFF || dst == i + 1)) { send_to(&u.peers[i], M_DATA, body, 8 + size); ns_tx(i + 1, size); } }
        else { send_to(&u.host, M_DATA, body, 8 + size); ns_tx(1, size); }
        pthread_mutex_unlock(&U);
        reply(cmd, 1, RES_OK); return;
    }
    case 0x14: {   /* PullPacket(bind id, aligned size in words, size) -> size, source node, data */
        const uint32_t bid = cmd[1], aligned = cmd[2], max = cmd[3], out = cmd[0x41];
        const uint32_t buf = (aligned < 0x172 ? aligned : 0x172) << 2;
        pthread_mutex_lock(&U);
        const int st = st_get();
        if (st != US_HOST && st != US_CLIENT && st != US_SPECTATOR) { pthread_mutex_unlock(&U); reply(cmd, 1, RES_UDS_BAD_STATE); return; }
        Bind *b = NULL;
        for (int i = 0; i < 16 && !b; i++) if (u.binds[i].used && u.binds[i].bind_id == bid) b = &u.binds[i];
        if (!b) { pthread_mutex_unlock(&U); reply(cmd, 1, RES_UDS_BAD_STATE); return; }
        uint32_t size = 0; uint16_t src = 0;
        if (b->count) {
            const Packet *p = &b->q[b->head];
            if (p->size > max) { pthread_mutex_unlock(&U); reply(cmd, 1, RES_UDS_TOO_LARGE); return; }
            size = p->size; src = p->src;
            if (out) memcpy(g_mem + out, p->data, size);
            if (trace()) fprintf(stderr, "uds: pulled %u bytes from node %u (buffer %u, max %u)\n", size, src, buf, max);
            b->head = (b->head + 1) % QUEUE; b->count--;
        }
        pthread_mutex_unlock(&U);
        cmd[0] = HDR(0x14, 3, 2); cmd[1] = RES_OK; cmd[2] = size; cmd[3] = src; cmd[4] = (buf << 14) | 2; cmd[5] = out;
        return;
    }
    default: {
        static uint32_t seen[32]; static int nseen;
        int first = 1; for (int i = 0; i < nseen; i++) if (seen[i] == cmd[0]) first = 0;
        if (first && nseen < 32) { seen[nseen++] = cmd[0]; fprintf(stderr, "uds: command %08x not known (replying success)\n", cmd[0]); }
        reply(cmd, 1, RES_OK);
    }
    }
}

/* Discord Rich Presence (lm/discord.cpp): the players on this copy's Local Play network (0: none), and in *online
   whether it runs over the internet (a room hosted online, or a host reached through one) */
int uds_players(int *online) {
    pthread_mutex_lock(&U);
    const int st = st_get();
    const int in = st == US_HOST || st == US_CLIENT || st == US_SPECTATOR;
    const int n = in ? u.status[0x2C] : 0;
    int on = in && st != US_HOST && uo_is_addr(&u.host);
    for (int i = 1; in && st == US_HOST && i < MAX_NODES && !on; i++) on = u.peer_seen[i] > 0 && uo_is_addr(&u.peers[i]);
    pthread_mutex_unlock(&U);
    if (in && st == US_HOST && !on) { char code[16]; on = uds_online_room(code, sizeof code, NULL, NULL); }
    if (online) *online = on;
    return n;
}
