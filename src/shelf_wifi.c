#define _GNU_SOURCE
#include "shelf_wifi.h"
#include "shelf.h"
#include "shelf_net.h"
#include "shelf_ui_config.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#define WPA_CTRL_SOCKET_VAR "/var/run/wpa_supplicant/wlan0"
#define WPA_CTRL_SOCKET_RUN "/run/wpa_supplicant/wlan0"
#define WIFI_DHCP_PIDFILE "/var/run/udhcpc.wlan0.pid"

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_pub_lock = PTHREAD_MUTEX_INITIALIZER;
static shelf_wifi_state_t g_st;
static shelf_wifi_state_t g_pub;
static uint64_t g_scan_at;
static uint64_t g_connect_started;
static bool g_pending_save;
static int g_pending_net_id = -1;
static char g_dhcp_ssid[33];
static char g_target_ssid[33];
#define WIFI_CONNECT_TIMEOUT_MS 20000
static bool g_inited;
#ifndef HOST_PREVIEW
static uint64_t g_last_poll;
static uint64_t g_last_dhcp_kick;
static uint64_t g_assoc_noip_since;
static bool g_dhcp_use_broadcast;
static bool g_poll_thread_started;
static void * wifi_poll_thread(void * arg);
#endif
#ifdef HOST_PREVIEW
static bool g_preview_mode;
#endif

static void wifi_publish(void)
{
    shelf_wifi_state_t copy;
    pthread_mutex_lock(&g_lock);
    copy = g_st;
    pthread_mutex_unlock(&g_lock);
    pthread_mutex_lock(&g_pub_lock);
    g_pub = copy;
    pthread_mutex_unlock(&g_pub_lock);
}

static uint64_t monotonic_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t) ts.tv_sec * 1000ull + (uint64_t) ts.tv_nsec / 1000000ull;
}

static int hex_val(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int decode_wpa_ssid(const char * src, char * dst, size_t cap)
{
    if (!src || !dst || cap == 0) return -1;
    unsigned char out[33];
    size_t n = 0;
    for (size_t i = 0; src[i]; i++) {
        unsigned char c = (unsigned char) src[i];
        if (c == '\\') {
            c = (unsigned char) src[++i];
            if (!c) return -1;
            if (c == 'x') {
                if (!src[i + 1] || !src[i + 2]) return -1;
                int hi = hex_val(src[i + 1]), lo = hex_val(src[i + 2]);
                if (hi < 0 || lo < 0) return -1;
                c = (unsigned char) ((hi << 4) | lo);
                i += 2;
            } else if (c == 'n') c = '\n';
            else if (c == 'r') c = '\r';
            else if (c == 't') c = '\t';
            else if (c == 'e') c = 0x1b;
            else if (c != '\\' && c != '"') return -1;
        }
        if (!c || n >= 32) return -1;
        out[n++] = c;
    }
    if (n + 1 > cap) return -1;
    memcpy(dst, out, n);
    dst[n] = '\0';
    return (int) n;
}

static void bytes_to_hex(const unsigned char * data, size_t len, char * out)
{
    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < len; i++) {
        out[i * 2] = hex[data[i] >> 4];
        out[i * 2 + 1] = hex[data[i] & 15];
    }
    out[len * 2] = '\0';
}

/* ---- SHA1 / HMAC-SHA1 / PBKDF2 for WPA-PSK ---- */

typedef struct {
    uint32_t h[5];
    uint64_t bits;
    unsigned char block[64];
    size_t used;
} sha1_t;

static uint32_t rol32(uint32_t v, int n) { return (v << n) | (v >> (32 - n)); }

static void sha1_transform(sha1_t * s, const unsigned char * block)
{
    uint32_t w[80];
    for (int i = 0; i < 16; i++)
        w[i] = ((uint32_t) block[i * 4] << 24) | ((uint32_t) block[i * 4 + 1] << 16) |
               ((uint32_t) block[i * 4 + 2] << 8) | block[i * 4 + 3];
    for (int i = 16; i < 80; i++)
        w[i] = rol32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    uint32_t a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4];
    for (int i = 0; i < 80; i++) {
        uint32_t f, k;
        if (i < 20) { f = (b & c) | ((~b) & d); k = 0x5A827999u; }
        else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1u; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDCu; }
        else { f = b ^ c ^ d; k = 0xCA62C1D6u; }
        uint32_t t = rol32(a, 5) + f + e + k + w[i];
        e = d; d = c; c = rol32(b, 30); b = a; a = t;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e;
}

static void sha1_init(sha1_t * s)
{
    s->h[0] = 0x67452301u; s->h[1] = 0xEFCDAB89u; s->h[2] = 0x98BADCFEu;
    s->h[3] = 0x10325476u; s->h[4] = 0xC3D2E1F0u;
    s->bits = 0;
    s->used = 0;
}

static void sha1_update(sha1_t * s, const void * data, size_t len)
{
    const unsigned char * p = (const unsigned char *) data;
    s->bits += (uint64_t) len * 8ull;
    while (len > 0) {
        size_t room = 64 - s->used;
        size_t take = len < room ? len : room;
        memcpy(s->block + s->used, p, take);
        s->used += take;
        p += take;
        len -= take;
        if (s->used == 64) {
            sha1_transform(s, s->block);
            s->used = 0;
        }
    }
}

static void sha1_final(sha1_t * s, unsigned char out[20])
{
    unsigned char pad[72];
    size_t padlen = 0;
    pad[padlen++] = 0x80;
    while ((s->used + padlen) % 64 != 56) pad[padlen++] = 0;
    for (int i = 7; i >= 0; i--) pad[padlen++] = (unsigned char) (s->bits >> (i * 8));
    sha1_update(s, pad, padlen);
    for (int i = 0; i < 5; i++) {
        out[i * 4] = (unsigned char) (s->h[i] >> 24);
        out[i * 4 + 1] = (unsigned char) (s->h[i] >> 16);
        out[i * 4 + 2] = (unsigned char) (s->h[i] >> 8);
        out[i * 4 + 3] = (unsigned char) s->h[i];
    }
}

static void hmac_sha1(const unsigned char * key, size_t key_len,
                      const unsigned char * data, size_t data_len, unsigned char out[20])
{
    unsigned char k[64];
    memset(k, 0, sizeof(k));
    if (key_len > 64) {
        sha1_t t;
        sha1_init(&t);
        sha1_update(&t, key, key_len);
        sha1_final(&t, k);
    } else {
        memcpy(k, key, key_len);
    }
    unsigned char ipad[64], opad[64];
    for (int i = 0; i < 64; i++) {
        ipad[i] = k[i] ^ 0x36;
        opad[i] = k[i] ^ 0x5c;
    }
    unsigned char inner[20];
    sha1_t s;
    sha1_init(&s);
    sha1_update(&s, ipad, 64);
    sha1_update(&s, data, data_len);
    sha1_final(&s, inner);
    sha1_init(&s);
    sha1_update(&s, opad, 64);
    sha1_update(&s, inner, 20);
    sha1_final(&s, out);
}

static void wifi_psk(const char * passphrase, const char * ssid, unsigned char psk[32])
{
    unsigned char k[64];
    const unsigned char * key = (const unsigned char *) passphrase;
    size_t key_len = strlen(passphrase);
    if (key_len == 64) {
        bool hex = true;
        for (size_t i = 0; i < 64; i++)
            if (hex_val(passphrase[i]) < 0) { hex = false; break; }
        if (hex) {
            for (int i = 0; i < 32; i++)
                k[i] = (unsigned char) ((hex_val(passphrase[i * 2]) << 4) | hex_val(passphrase[i * 2 + 1]));
            memcpy(psk, k, 32);
            return;
        }
    }
    size_t slen = strlen(ssid);
    unsigned char salt[68];
    memcpy(salt, ssid, slen);
    salt[slen] = 0; salt[slen + 1] = 0; salt[slen + 2] = 0; salt[slen + 3] = 1;
    unsigned char block[20];
    hmac_sha1(key, key_len, salt, slen + 4, block);
    unsigned char u[20];
    memcpy(psk, block, 20);
    for (int iter = 1; iter < 4096; iter++) {
        hmac_sha1(key, key_len, block, 20, u);
        memcpy(block, u, 20);
        for (int j = 0; j < 20; j++) psk[j] ^= u[j];
    }
    salt[slen + 3] = 2;
    hmac_sha1(key, key_len, salt, slen + 4, block);
    unsigned char t[20];
    memcpy(t, block, 20);
    memcpy(psk + 20, t, 12);
    for (int iter = 1; iter < 4096; iter++) {
        hmac_sha1(key, key_len, t, 20, t);
        /* Only the first 12 bytes complete the 32-byte PMK. The HMAC state
         * above still uses all 20 bytes. */
        for (int j = 0; j < 12; j++) psk[20 + j] ^= t[j];
    }
}

/* ---- wpa_supplicant control socket & DHCP helpers ---- */

static const char * wpa_ctrl_socket_path(void)
{
    if (access(WPA_CTRL_SOCKET_VAR, F_OK) == 0) return WPA_CTRL_SOCKET_VAR;
    if (access(WPA_CTRL_SOCKET_RUN, F_OK) == 0) return WPA_CTRL_SOCKET_RUN;
    return NULL;
}

static void wifi_clear_ip(void)
{
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return;
    struct ifreq req;
    memset(&req, 0, sizeof(req));
    snprintf(req.ifr_name, sizeof(req.ifr_name), "wlan0");
    ((struct sockaddr_in *) &req.ifr_addr)->sin_family = AF_INET;
    (void) ioctl(fd, SIOCSIFADDR, &req);
    close(fd);
}

#ifndef HOST_PREVIEW
static bool wifi_read_iface_ip(char * out, size_t cap)
{
    if (!out || cap == 0) return false;
    out[0] = '\0';
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd >= 0) {
        struct ifreq req;
        memset(&req, 0, sizeof(req));
        snprintf(req.ifr_name, sizeof(req.ifr_name), "wlan0");
        bool ok = ioctl(fd, SIOCGIFADDR, &req) == 0;
        close(fd);
        if (ok) {
            struct sockaddr_in * sin = (struct sockaddr_in *) &req.ifr_addr;
            if (sin->sin_addr.s_addr != 0 &&
                sin->sin_addr.s_addr != htonl(INADDR_LOOPBACK) &&
                inet_ntop(AF_INET, &sin->sin_addr, out, (socklen_t) cap) != NULL)
                return true;
        }
    }
    struct ifaddrs * ifas = NULL;
    if (getifaddrs(&ifas) == 0) {
        bool found = false;
        for (struct ifaddrs * ifa = ifas; ifa; ifa = ifa->ifa_next) {
            if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET) continue;
            if (strcmp(ifa->ifa_name, "wlan0") != 0) continue;
            struct sockaddr_in * sin = (struct sockaddr_in *) ifa->ifa_addr;
            if (sin->sin_addr.s_addr == 0 ||
                sin->sin_addr.s_addr == htonl(INADDR_LOOPBACK)) continue;
            if (inet_ntop(AF_INET, &sin->sin_addr, out, (socklen_t) cap) != NULL) {
                found = true;
                break;
            }
        }
        freeifaddrs(ifas);
        if (found) return true;
    }
    return false;
}
#endif

static void wifi_dhcp_stop(bool clear_addr)
{
    shelf_proc_kill_all("udhcpc");
    unlink(WIFI_DHCP_PIDFILE);
    if (clear_addr) wifi_clear_ip();
}

#ifndef HOST_PREVIEW
static void wifi_dhcp_restart(bool broadcast)
{
    wifi_dhcp_stop(false);
    const char * bin = access("/sbin/udhcpc", X_OK) == 0 ? "/sbin/udhcpc" :
                       access("/usr/sbin/udhcpc", X_OK) == 0 ? "/usr/sbin/udhcpc" : "udhcpc";
    /* Default to unicast replies (no -B) matching stock wifi_on.vendor.sh,
     * because many phone hotspots ignore DHCPDISCOVER with the broadcast flag.
     * Caller alternates broadcast=true on retry for legacy APs that require -B. */
    bool have_script = access("/usr/share/udhcpc/default.script", R_OK) == 0;
    char * argv[22];
    int n = 0;
    argv[n++] = (char *) bin;
    argv[n++] = (char *) "-f";
    argv[n++] = (char *) "-i";
    argv[n++] = (char *) "wlan0";
    if (broadcast) argv[n++] = (char *) "-B";
    argv[n++] = (char *) "-t";
    argv[n++] = (char *) "6";
    argv[n++] = (char *) "-T";
    argv[n++] = (char *) "2";
    argv[n++] = (char *) "-A";
    argv[n++] = (char *) "5";
    if (have_script) {
        argv[n++] = (char *) "-s";
        argv[n++] = (char *) "/usr/share/udhcpc/default.script";
    }
    argv[n++] = (char *) "-x";
    argv[n++] = (char *) "hostname:HiBy_Music";
    argv[n++] = (char *) "-p";
    argv[n++] = (char *) WIFI_DHCP_PIDFILE;
    argv[n] = NULL;
    shelf_net_spawn_daemon(argv);
    g_last_dhcp_kick = monotonic_ms();
    shelf_log("wifi: started udhcpc on wlan0 (%s, script=%d)",
              broadcast ? "broadcast" : "unicast", have_script ? 1 : 0);
}
#endif

static int wpa_ctrl_open_socket(void)
{
    const char * sock = wpa_ctrl_socket_path();
    if (!sock) return -1;
    static unsigned serial;
    unsigned seq = __atomic_fetch_add(&serial, 1u, __ATOMIC_RELAXED);
    struct sockaddr_un local, remote;
    memset(&local, 0, sizeof(local));
    memset(&remote, 0, sizeof(remote));
    local.sun_family = AF_UNIX;
    remote.sun_family = AF_UNIX;
    snprintf(local.sun_path, sizeof(local.sun_path), "/tmp/shelf_wpa_%d_%u", (int) getpid(), seq);
    snprintf(remote.sun_path, sizeof(remote.sun_path), "%s", sock);
    int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) return -1;
    unlink(local.sun_path);
    if (bind(fd, (struct sockaddr *) &local, sizeof(local)) != 0 ||
        connect(fd, (struct sockaddr *) &remote, sizeof(remote)) != 0) {
        close(fd);
        unlink(local.sun_path);
        return -1;
    }
    return fd;
}

static void wpa_ctrl_close_socket(int fd)
{
    if (fd < 0) return;
    struct sockaddr_un local;
    socklen_t len = sizeof(local);
    memset(&local, 0, sizeof(local));
    if (getsockname(fd, (struct sockaddr *) &local, &len) == 0 && local.sun_path[0])
        unlink(local.sun_path);
    close(fd);
}

static bool wpa_request(const char * cmd, char * out, size_t cap)
{
    if (out && cap) out[0] = '\0';
    int fd = wpa_ctrl_open_socket();
    if (fd < 0) return false;
    size_t len = strlen(cmd);
    bool sent = send(fd, cmd, len, MSG_DONTWAIT) == (ssize_t) len;
    bool ok = false;
    uint64_t deadline = monotonic_ms() + 900;
    while (sent) {
        int64_t left = (int64_t) (deadline - monotonic_ms());
        if (left <= 0) break;
        struct pollfd p = { .fd = fd, .events = POLLIN };
        int pr = poll(&p, 1, (int) left);
        if (pr <= 0) {
            if (pr < 0 && errno == EINTR) continue;
            break;
        }
        char reply[4096];
        ssize_t n = recv(fd, reply, sizeof(reply) - 1, MSG_DONTWAIT);
        if (n < 0) {
            if (errno == EAGAIN || errno == EINTR) continue;
            break;
        }
        if (n == 0) break;
        reply[n] = '\0';
        if (reply[0] == '<') continue; /* unsolicited event */
        if (out && cap) {
            size_t copy = (size_t) n < cap - 1 ? (size_t) n : cap - 1;
            memcpy(out, reply, copy);
            out[copy] = '\0';
        }
        ok = true;
        break;
    }
    wpa_ctrl_close_socket(fd);
    return ok;
}

static bool wpa_ok(const char * cmd)
{
    char rep[128];
    return wpa_request(cmd, rep, sizeof(rep)) && strncmp(rep, "OK", 2) == 0;
}

static bool wifi_same_file(const char * a, const char * b)
{
    struct stat sa, sb;
    if (stat(a, &sa) != 0 || stat(b, &sb) != 0) return false;
    return sa.st_dev == sb.st_dev && sa.st_ino == sb.st_ino;
}

static bool wifi_copy_file(const char * src, const char * dst)
{
    if (!src || !dst || !src[0] || !dst[0]) return false;
    if (wifi_same_file(src, dst)) return true;
    FILE * in = fopen(src, "rb");
    if (!in) return false;
    char buf[8192];
    size_t n = fread(buf, 1, sizeof(buf) - 1, in);
    fclose(in);
    if (n == 0) return false;
    buf[n] = '\0';

    /* Write directly to dst so bind-mounted targets (which return EBUSY on rename)
     * and regular files on tmpfs/exfat both update reliably. */
    FILE * out = fopen(dst, "wb");
    if (!out) return false;
    bool ok = (fwrite(buf, 1, n, out) == n);
    if (ok) ok = (fflush(out) == 0);
    int fd = fileno(out);
    if (ok && fd >= 0) (void) fsync(fd);
    if (fclose(out) != 0) ok = false;
    return ok;
}

static void wifi_card_conf_path(char * out, size_t cap)
{
    char dir[512];
    shelf_path(dir, sizeof(dir), "/data");
    mkdir(dir, 0755);
    shelf_path(out, cap, "/data/wpa_supplicant.conf");
}

static void wifi_sync_to_card(void)
{
    char card_conf[560], rt_conf[SHELF_NET_DATA_BYTES];
    wifi_card_conf_path(card_conf, sizeof(card_conf));
    shelf_net_data_path("wpa_supplicant.conf", rt_conf, sizeof(rt_conf));
    const char * src = rt_conf;
    if (access("/data/wpa_supplicant.conf", R_OK) == 0) {
        struct stat sd, sr;
        if (stat("/data/wpa_supplicant.conf", &sd) == 0 &&
            (stat(rt_conf, &sr) != 0 || sd.st_size >= sr.st_size)) {
            src = "/data/wpa_supplicant.conf";
        }
    }
    if (wifi_copy_file(src, card_conf)) {
        shelf_log("wifi: synced wpa_supplicant.conf -> %s", card_conf);
    } else {
        shelf_log("wifi: failed to sync %s -> %s", src, card_conf);
    }
}

static void wifi_save_config_and_sync(void)
{
    bool ok = wpa_ok("SAVE_CONFIG");
    shelf_log("wifi: SAVE_CONFIG %s", ok ? "ok" : "failed");
    wifi_sync_to_card();
}

static void ensure_wifi_conf(void)
{
    char conf[SHELF_NET_DATA_BYTES], card_conf[560];
    shelf_net_data_path("wpa_supplicant.conf", conf, sizeof(conf));
    wifi_card_conf_path(card_conf, sizeof(card_conf));

    if (access(card_conf, R_OK) == 0) {
        /* Always restore persisted TF-card Wi-Fi profiles onto volatile /usr/data tmpfs. */
        (void) wifi_copy_file(card_conf, conf);
        if (access("/data", W_OK) == 0)
            (void) wifi_copy_file(card_conf, "/data/wpa_supplicant.conf");
        return;
    }
    if (access(conf, R_OK) == 0) {
        (void) wifi_copy_file(conf, card_conf);
        return;
    }
    const char * ctrl_dir = access("/var/run/wpa_supplicant", W_OK) == 0
                            ? "/var/run/wpa_supplicant" : "/run/wpa_supplicant";
    char content[256];
    snprintf(content, sizeof(content),
             "ctrl_interface=%s\n"
             "update_config=1\n"
             "country=CN\n",
             ctrl_dir);
    shelf_net_write_file(card_conf, content);
    shelf_net_write_file(conf, content);
    if (access("/data", W_OK) == 0 && !wifi_same_file(conf, "/data/wpa_supplicant.conf"))
        shelf_net_write_file("/data/wpa_supplicant.conf", content);
}

static void wifi_fallback_enable(void)
{
    shelf_net_prepare_wireless();
    bool aic = shelf_net_variant_is_aic();
    if (aic) {
        if (access("/sys/module/aic8800_fdrv", F_OK) != 0 &&
            access("/module_driver/aic8800_fdrv.load", R_OK) == 0) {
            char * load[] = { (char *) "/bin/sh", (char *) "/module_driver/aic8800_fdrv.load", NULL };
            shelf_net_run(load, NULL, 0, 15000);
        }
    }
    for (int i = 0; i < 80; i++) {
        if (access("/sys/class/net/wlan0", F_OK) == 0) break;
        usleep(100000);
    }
    if (aic && access("/etc/init.d/S52wifi_aic_init_config", R_OK) == 0) {
        char * cfg[] = { (char *) "/bin/sh", (char *) "/etc/init.d/S52wifi_aic_init_config",
                         (char *) "apply", NULL };
        shelf_net_run(cfg, NULL, 0, 5000);
    }
    wifi_dhcp_stop(true);
    shelf_proc_kill_all("wpa_supplicant");
    char * rf[] = { (char *) "/usr/sbin/rfkill", (char *) "unblock", (char *) "wifi", NULL };
    shelf_net_run(rf, NULL, 0, 3000);
    char * up[] = { (char *) "/sbin/ifconfig", (char *) "wlan0", (char *) "up", NULL };
    shelf_net_run(up, NULL, 0, 3000);
    char conf[SHELF_NET_DATA_BYTES];
    shelf_net_data_path("wpa_supplicant.conf", conf, sizeof(conf));
    ensure_wifi_conf();
    char * wpa[] = { (char *) "/usr/sbin/wpa_supplicant", (char *) "-Dnl80211",
                     (char *) "-i", (char *) "wlan0", (char *) "-c", conf, NULL };
    shelf_net_spawn_daemon(wpa);
    for (int i = 0; i < 50; i++) {
        if (wpa_ctrl_socket_path() != NULL) break;
        usleep(100000);
    }
    shelf_log("wifi: fallback bring-up done (%s)", aic ? "aic" : "bcm");
}

static void * wifi_enable_thread(void * arg)
{
    (void) arg;
    shelf_net_radio_lock();
    shelf_net_prepare_wireless();
    ensure_wifi_conf();
    bool aic = shelf_net_variant_is_aic();
    if (!aic && access("/usr/bin/compas-wifi-mac", R_OK) == 0) {
        char mg[256] = "";
        char * mgv[] = { (char *) "/bin/sh", (char *) "/usr/bin/compas-wifi-mac",
                         (char *) "start", NULL };
        shelf_net_run(mgv, mg, sizeof(mg), 12000);
        shelf_log("wifi: compas-wifi-mac start [%s]", mg);
    }
    char rf[256] = "";
    char * rfv[] = { (char *) "/usr/sbin/rfkill", (char *) "unblock", (char *) "wifi", NULL };
    shelf_net_run(rfv, rf, sizeof(rf), 3000);
    char out[512] = "";
    bool ok = wpa_ctrl_socket_path() != NULL;
    if (!ok && access("/usr/bin/wifi_on.sh", R_OK) == 0) {
        char * argv[] = { (char *) "/bin/sh", (char *) "/usr/bin/wifi_on.sh", NULL };
        ok = shelf_net_run(argv, out, sizeof(out), 30000);
        for (int i = 0; i < 30; i++) {
            if (wpa_ctrl_socket_path() != NULL) { ok = true; break; }
            usleep(100000);
        }
    }
    if (!ok || wpa_ctrl_socket_path() == NULL) {
        shelf_log("wifi: primary bring-up failed [%s], using fallback", out);
        wifi_fallback_enable();
        ok = wpa_ctrl_socket_path() != NULL;
    }
    shelf_net_radio_unlock();

    bool scan_started = false;
    if (ok) {
        char rep[128] = "";
        scan_started = wpa_request("SCAN", rep, sizeof(rep)) &&
                       (strncmp(rep, "OK", 2) == 0 || strncmp(rep, "FAIL-BUSY", 9) == 0);
    }

    pthread_mutex_lock(&g_lock);
    g_st.busy = false;
    g_st.enabled = ok;
    g_target_ssid[0] = '\0';
    g_dhcp_ssid[0] = '\0';
    if (ok && scan_started) {
        g_st.scanning = true;
        g_scan_at = monotonic_ms();
    }
    snprintf(g_st.message, sizeof(g_st.message), "%s",
             ok ? "WiFi 已开启" : "WiFi 开启失败（检查驱动/固件）");
    g_st.seq++;
    pthread_mutex_unlock(&g_lock);
    wifi_publish();
    shelf_log("wifi: enable %s variant=%s wlan0=%s sock=%s rfkill=[%s] [%s]",
              ok ? "ok" : "failed", aic ? "aic" : "bcm",
              access("/sys/class/net/wlan0", F_OK) == 0 ? "yes" : "no",
              wpa_ctrl_socket_path() ? wpa_ctrl_socket_path() : "(none)", rf, out);
    return NULL;
}

static void * wifi_disable_thread(void * arg)
{
    (void) arg;
    shelf_net_radio_lock();
    wifi_dhcp_stop(true);
    shelf_proc_kill_all("wpa_supplicant");
    if (access("/usr/bin/wifi_off.sh", R_OK) == 0) {
        char * argv[] = { (char *) "/bin/sh", (char *) "/usr/bin/wifi_off.sh", NULL };
        shelf_net_run(argv, NULL, 0, 12000);
    } else {
        char * down[] = { (char *) "/sbin/ifconfig", (char *) "wlan0", (char *) "down", NULL };
        shelf_net_run(down, NULL, 0, 3000);
    }
    shelf_net_radio_unlock();
    pthread_mutex_lock(&g_lock);
    g_st.busy = false;
    g_st.enabled = false;
    g_st.associated = false;
    g_st.connecting = false;
    g_connect_started = 0;
    g_pending_save = false;
    g_pending_net_id = -1;
    g_target_ssid[0] = '\0';
    g_dhcp_ssid[0] = '\0';
    g_st.scanning = false;
    g_st.ssid[0] = '\0';
    g_st.ip[0] = '\0';
    g_st.message[0] = '\0';
    g_st.seq++;
    pthread_mutex_unlock(&g_lock);
    wifi_publish();
    shelf_log("wifi: disabled");
    return NULL;
}

void shelf_wifi_init(void)
{
    pthread_mutex_lock(&g_lock);
    if (!g_inited) {
        memset(&g_st, 0, sizeof(g_st));
        g_inited = true;
    }
    pthread_mutex_unlock(&g_lock);
    if (access("/usr", F_OK) == 0) ensure_wifi_conf();
    wifi_publish();
#ifndef HOST_PREVIEW
    if (!g_poll_thread_started) {
        pthread_t th;
        if (pthread_create(&th, NULL, wifi_poll_thread, NULL) == 0) {
            pthread_detach(th);
            g_poll_thread_started = true;
        }
    }
    if (shelf_ui_wifi_remember_state() && shelf_ui_wifi_enabled_pref()) {
        shelf_log("wifi: restoring enabled state on boot");
        shelf_wifi_set_enabled(true);
    }
#endif
}

static void parse_saved(const char * text, shelf_wifi_state_t * st)
{
    st->saved_count = 0;
    if (!text) return;
    const char * line = strchr(text, '\n');
    if (!line) return;
    line++;
    while (*line && st->saved_count < SHELF_WIFI_MAX_SAVED) {
        const char * end = strchr(line, '\n');
        size_t len = end ? (size_t) (end - line) : strlen(line);
        char buf[256];
        if (len >= sizeof(buf)) len = sizeof(buf) - 1;
        memcpy(buf, line, len);
        buf[len] = '\0';
        const char * flags = strrchr(buf, '\t');
        if (flags) flags++;
        char * p = buf;
        char * tab = strchr(p, '\t');
        if (tab) {
            *tab = '\0';
            int id = atoi(p);
            char * ssid_enc = tab + 1;
            char * tab2 = strchr(ssid_enc, '\t');
            if (tab2) *tab2 = '\0';
            char ssid[33];
            if (id >= 0 && decode_wpa_ssid(ssid_enc, ssid, sizeof(ssid)) > 0 && ssid[0]) {
                shelf_wifi_saved_t * sv = &st->saved[st->saved_count++];
                memset(sv, 0, sizeof(*sv));
                sv->id = id;
                snprintf(sv->ssid, sizeof(sv->ssid), "%s", ssid);
                sv->current = flags && strstr(flags, "[CURRENT]") != NULL;
            }
        }
        line = end ? end + 1 : line + len;
    }
}

#ifndef HOST_PREVIEW
static const char * find_kv_line(const char * text, const char * key)
{
    size_t klen = strlen(key);
    const char * line = text;
    while (line && *line) {
        if (strncmp(line, key, klen) == 0) return line + klen;
        const char * nl = strchr(line, '\n');
        line = nl ? nl + 1 : NULL;
    }
    return NULL;
}

static void wifi_refresh_locked(void)
{
    bool prev_enabled = g_st.enabled;
    bool prev_assoc = g_st.associated;
    char prev_ssid[33], prev_ip[16];
    snprintf(prev_ssid, sizeof(prev_ssid), "%s", g_st.ssid);
    snprintf(prev_ip, sizeof(prev_ip), "%s", g_st.ip);

    if (wpa_ctrl_socket_path() == NULL) {
        if (g_dhcp_ssid[0]) {
            g_dhcp_ssid[0] = '\0';
            wifi_dhcp_stop(true);
        }
        g_st.enabled = false;
        g_st.associated = false;
        g_st.connecting = false;
        g_connect_started = 0;
        g_pending_save = false;
        g_pending_net_id = -1;
        g_target_ssid[0] = '\0';
        g_st.ssid[0] = '\0';
        g_st.ip[0] = '\0';
        g_st.signal = 0;
        if (prev_enabled || prev_assoc || prev_ssid[0] || prev_ip[0]) g_st.seq++;
        return;
    }
    char rep[2048];
    if (!wpa_request("STATUS", rep, sizeof(rep))) return;
    g_st.enabled = true;
    bool assoc = strstr(rep, "wpa_state=COMPLETED") != NULL;
    g_st.associated = assoc;
    if (assoc) {
        const char * p = find_kv_line(rep, "ssid=");
        if (p) {
            const char * e = strchr(p, '\n');
            size_t n = e ? (size_t) (e - p) : strlen(p);
            char enc[128];
            if (n >= sizeof(enc)) n = sizeof(enc) - 1;
            memcpy(enc, p, n);
            enc[n] = '\0';
            decode_wpa_ssid(enc, g_st.ssid, sizeof(g_st.ssid));
        }
        bool target_ok = !g_target_ssid[0] ||
                         strcmp(g_target_ssid, g_st.ssid) == 0;
        if (target_ok) {
            g_st.connecting = false;
            g_connect_started = 0;
            g_target_ssid[0] = '\0';
        }
        g_st.ip[0] = '\0';
        p = find_kv_line(rep, "ip_address=");
        if (p) {
            const char * e = strchr(p, '\n');
            size_t n = e ? (size_t) (e - p) : strlen(p);
            if (n >= sizeof(g_st.ip)) n = sizeof(g_st.ip) - 1;
            memcpy(g_st.ip, p, n);
            g_st.ip[n] = '\0';
        }
        if (!g_st.ip[0]) wifi_read_iface_ip(g_st.ip, sizeof(g_st.ip));
        p = find_kv_line(rep, "address=");
        if (p) {
            const char * e = strchr(p, '\n');
            size_t n = e ? (size_t) (e - p) : strlen(p);
            if (n >= sizeof(g_st.mac)) n = sizeof(g_st.mac) - 1;
            memcpy(g_st.mac, p, n);
            g_st.mac[n] = '\0';
        }
        char sig[512];
        if (wpa_request("SIGNAL_POLL", sig, sizeof(sig))) {
            const char * r = strstr(sig, "RSSI=");
            if (r) {
                int rssi = atoi(r + 5);
                int lvl = rssi >= -55 ? 4 : rssi >= -65 ? 3 : rssi >= -75 ? 2 : rssi >= -85 ? 1 : 0;
                g_st.signal = lvl;
            }
        }
        if (target_ok) {
            if (g_pending_save) {
                g_pending_save = false;
                g_pending_net_id = -1;
                wpa_ok("ENABLE_NETWORK all");
                wifi_save_config_and_sync();
            }
            /* Start/refresh DHCP on new association or SSID switch, and retry if
             * no IPv4 lease arrives. Always start with unicast (no -B) immediately
             * rather than waiting on a pre-association udhcpc that may be sleeping
             * in its 60s retry backoff, then alternate broadcast (-B) / unicast
             * every 6s until a lease is obtained. */
            uint64_t now = monotonic_ms();
            if (!prev_assoc || strcmp(g_dhcp_ssid, g_st.ssid) != 0) {
                snprintf(g_dhcp_ssid, sizeof(g_dhcp_ssid), "%s", g_st.ssid);
                g_dhcp_use_broadcast = false;
                if (!g_st.ip[0]) wifi_dhcp_restart(false);
                g_last_dhcp_kick = now;
                g_assoc_noip_since = g_st.ip[0] ? 0 : now;
            } else if (!g_st.ip[0]) {
                if (g_assoc_noip_since == 0) g_assoc_noip_since = now;
                if (now - g_assoc_noip_since >= 6000) {
                    g_dhcp_use_broadcast = !g_dhcp_use_broadcast;
                    shelf_log("wifi: no IPv4 after 6s (udhcpc=%d); retrying (%s)",
                              shelf_proc_count("udhcpc"),
                              g_dhcp_use_broadcast ? "broadcast" : "unicast");
                    wifi_dhcp_restart(g_dhcp_use_broadcast);
                    g_assoc_noip_since = now;
                } else if (shelf_proc_count("udhcpc") == 0 &&
                           now - g_last_dhcp_kick >= 3000) {
                    wifi_dhcp_restart(g_dhcp_use_broadcast);
                    g_assoc_noip_since = now;
                }
            } else {
                if (!prev_ip[0] || strcmp(prev_ip, g_st.ip) != 0) {
                    shelf_log("wifi: acquired IPv4 %s on %s", g_st.ip, g_st.ssid);
                    /* Ensure multicast route exists on wlan0 so UPnP/SSDP (dmrd)
                     * and mDNS (shairport) can join multicast groups cleanly. */
                    char * mroute[] = { (char *) "route", (char *) "add", (char *) "-net",
                                        (char *) "224.0.0.0", (char *) "netmask",
                                        (char *) "240.0.0.0", (char *) "dev",
                                        (char *) "wlan0", NULL };
                    shelf_net_run(mroute, NULL, 0, 2000);
                }
                g_assoc_noip_since = 0;
            }
            if (g_st.message[0] && (strncmp(g_st.message, "正在连接", 12) == 0 ||
                                    strcmp(g_st.message, "WiFi 已开启") == 0))
                g_st.message[0] = '\0';
        }
    } else {
        if (prev_assoc || g_dhcp_ssid[0]) {
            g_dhcp_ssid[0] = '\0';
            g_dhcp_use_broadcast = false;
            g_assoc_noip_since = 0;
            wifi_dhcp_stop(true);
        }
        g_st.ssid[0] = '\0';
        g_st.ip[0] = '\0';
        g_st.signal = 0;
    }
    char list[2048];
    if (wpa_request("LIST_NETWORKS", list, sizeof(list))) parse_saved(list, &g_st);

    if (prev_enabled != g_st.enabled || prev_assoc != g_st.associated ||
        strcmp(prev_ssid, g_st.ssid) != 0 || strcmp(prev_ip, g_st.ip) != 0)
        g_st.seq++;
}

static void wifi_poll_refresh(void)
{
    if (!g_inited) return;
    uint64_t now = monotonic_ms();
    if (now - g_last_poll < 600) return;
    g_last_poll = now;
    pthread_mutex_lock(&g_lock);
    if (g_st.busy) {
        pthread_mutex_unlock(&g_lock);
        return;
    }
    wifi_refresh_locked();
    if (g_st.connecting && g_connect_started &&
        now - g_connect_started >= WIFI_CONNECT_TIMEOUT_MS) {
        int bad_id = g_pending_net_id;
        g_st.connecting = false;
        g_connect_started = 0;
        g_pending_save = false;
        g_pending_net_id = -1;
        g_target_ssid[0] = '\0';
        if (bad_id >= 0) {
            char cmd[64];
            snprintf(cmd, sizeof(cmd), "REMOVE_NETWORK %d", bad_id);
            wpa_ok(cmd);
        }
        wpa_ok("ENABLE_NETWORK all");
        snprintf(g_st.message, sizeof(g_st.message), "连接超时，请检查密码或信号");
        g_st.seq++;
        shelf_log("wifi: connect timeout waiting for association");
    }
    if (g_st.enabled && g_scan_at && now - g_scan_at > 1200) {
        char rep[4096];
        if (wpa_request("SCAN_RESULTS", rep, sizeof(rep))) {
            shelf_wifi_ap_t list[SHELF_WIFI_MAX_AP];
            int count = 0;
            const char * line = strchr(rep, '\n');
            if (line) line++;
            while (line && *line && count < SHELF_WIFI_MAX_AP) {
                const char * end = strchr(line, '\n');
                size_t len = end ? (size_t) (end - line) : strlen(line);
                char buf[512];
                if (len >= sizeof(buf)) len = sizeof(buf) - 1;
                memcpy(buf, line, len);
                buf[len] = '\0';
                char * f[5] = {0};
                int nf = 0;
                char * p = buf;
                while (nf < 5) {
                    f[nf++] = p;
                    char * tab = strchr(p, '\t');
                    if (!tab) break;
                    *tab = '\0';
                    p = tab + 1;
                }
                if (nf >= 5 && f[4][0]) {
                    char ssid[33];
                    if (decode_wpa_ssid(f[4], ssid, sizeof(ssid)) > 0 && ssid[0]) {
                        int rssi = atoi(f[2]);
                        int lvl = rssi >= -55 ? 4 : rssi >= -65 ? 3 : rssi >= -75 ? 2 : rssi >= -85 ? 1 : 0;
                        bool secured = strstr(f[3], "WPA") != NULL || strstr(f[3], "WEP") != NULL;
                        int existing = -1;
                        for (int i = 0; i < count; i++)
                            if (strcmp(list[i].ssid, ssid) == 0) { existing = i; break; }
                        if (existing >= 0) {
                            if (lvl > list[existing].signal) list[existing].signal = lvl;
                        } else {
                            shelf_wifi_ap_t * ap = &list[count++];
                            memset(ap, 0, sizeof(*ap));
                            snprintf(ap->ssid, sizeof(ap->ssid), "%s", ssid);
                            ap->signal = lvl;
                            ap->secured = secured;
                        }
                    }
                }
                line = end ? end + 1 : line + len;
            }
            /* Mark saved networks, sort by signal desc. */
            for (int i = 0; i < count; i++) {
                for (int j = 0; j < g_st.saved_count; j++) {
                    if (strcmp(list[i].ssid, g_st.saved[j].ssid) == 0) {
                        list[i].saved = true;
                        list[i].saved_id = g_st.saved[j].id;
                    }
                }
            }
            for (int i = 0; i < count; i++) {
                for (int j = i + 1; j < count; j++) {
                    if (list[j].signal > list[i].signal) {
                        shelf_wifi_ap_t tmp = list[i];
                        list[i] = list[j];
                        list[j] = tmp;
                    }
                }
            }
            g_st.ap_count = count;
            memcpy(g_st.aps, list, (size_t) count * sizeof(list[0]));
            g_st.scanning = false;
            g_scan_at = 0;
            g_st.seq++;
            shelf_log("wifi: scan results %d aps", count);
        } else if (g_scan_at && now - g_scan_at > 8000) {
            g_st.scanning = false;
            g_scan_at = 0;
            g_st.seq++;
            shelf_log("wifi: scan timeout waiting for results");
        }
    }
    pthread_mutex_unlock(&g_lock);
}

static void * wifi_poll_thread(void * arg)
{
    (void) arg;
    for (;;) {
        usleep(250000);
        wifi_poll_refresh();
        wifi_publish();
    }
    return NULL;
}
#endif

void shelf_wifi_get_state(shelf_wifi_state_t * out)
{
    if (!out) return;
    pthread_mutex_lock(&g_pub_lock);
    *out = g_pub;
    pthread_mutex_unlock(&g_pub_lock);
}

static void wifi_set_enabled_sync(bool enabled)
{
    if (!g_inited) shelf_wifi_init();
    pthread_mutex_lock(&g_lock);
    if (g_st.busy) {
        pthread_mutex_unlock(&g_lock);
        return;
    }
    g_st.busy = true;
    snprintf(g_st.message, sizeof(g_st.message), "%s", enabled ? "正在开启 WiFi…" : "正在关闭 WiFi…");
    g_st.seq++;
    pthread_mutex_unlock(&g_lock);
    wifi_publish();
    pthread_t th;
    if (pthread_create(&th, NULL, enabled ? wifi_enable_thread : wifi_disable_thread, NULL) == 0)
        pthread_detach(th);
    else {
        pthread_mutex_lock(&g_lock);
        g_st.busy = false;
        pthread_mutex_unlock(&g_lock);
    }
}

static void wifi_scan_sync(void)
{
    pthread_mutex_lock(&g_lock);
    if (!g_st.enabled || g_st.busy) {
        pthread_mutex_unlock(&g_lock);
        return;
    }
    g_st.scanning = true;
    g_st.seq++;
    pthread_mutex_unlock(&g_lock);
    wifi_publish();
    char rep[128] = "";
    bool ok = wpa_request("SCAN", rep, sizeof(rep));
    if (!ok || (strncmp(rep, "OK", 2) != 0 && strncmp(rep, "FAIL-BUSY", 9) != 0)) {
        shelf_log("wifi: SCAN failed reply=[%s] ok=%d", rep, ok ? 1 : 0);
        pthread_mutex_lock(&g_lock);
        g_st.scanning = false;
        pthread_mutex_unlock(&g_lock);
        wifi_publish();
        return;
    }
    pthread_mutex_lock(&g_lock);
    g_scan_at = monotonic_ms();
    pthread_mutex_unlock(&g_lock);
    wifi_publish();
}

static int wifi_find_saved_id_locked(const char * ssid)
{
    for (int i = 0; i < g_st.saved_count; i++)
        if (strcmp(g_st.saved[i].ssid, ssid) == 0) return g_st.saved[i].id;
    return -1;
}

static void wifi_connect_abort(const char * message)
{
    pthread_mutex_lock(&g_lock);
    g_st.connecting = false;
    g_connect_started = 0;
    g_pending_save = false;
    g_pending_net_id = -1;
    g_target_ssid[0] = '\0';
    snprintf(g_st.message, sizeof(g_st.message), "%s", message);
    g_st.seq++;
    pthread_mutex_unlock(&g_lock);
    wifi_publish();
}

static bool wifi_passphrase_valid(const char * pass)
{
    size_t len = strlen(pass);
    if (len >= 8 && len <= 63) return true;
    if (len == 64) {
        for (size_t i = 0; i < 64; i++)
            if (hex_val(pass[i]) < 0) return false;
        return true;
    }
    return false;
}

static bool wifi_connect_sync(const char * ssid, const char * password)
{
    if (!ssid || !ssid[0] || strlen(ssid) > 32) return false;
    if (password && password[0] && !wifi_passphrase_valid(password)) {
        wifi_connect_abort("密码长度需为 8~63 位字符");
        return false;
    }
    pthread_mutex_lock(&g_lock);
    if (!g_st.enabled || g_st.busy) {
        pthread_mutex_unlock(&g_lock);
        return false;
    }
    g_st.connecting = true;
    g_connect_started = monotonic_ms();
    snprintf(g_target_ssid, sizeof(g_target_ssid), "%s", ssid);
    snprintf(g_st.message, sizeof(g_st.message), "正在连接 %s…", ssid);
    g_st.seq++;
    pthread_mutex_unlock(&g_lock);
    wifi_publish();

    /* Replace an existing profile for the same SSID. */
    char list[2048];
    if (wpa_request("LIST_NETWORKS", list, sizeof(list))) {
        shelf_wifi_state_t tmp;
        memset(&tmp, 0, sizeof(tmp));
        parse_saved(list, &tmp);
        for (int i = 0; i < tmp.saved_count; i++) {
            if (strcmp(tmp.saved[i].ssid, ssid) == 0) {
                char cmd[64];
                snprintf(cmd, sizeof(cmd), "REMOVE_NETWORK %d", tmp.saved[i].id);
                wpa_ok(cmd);
            }
        }
    }
    char rep[64];
    if (!wpa_request("ADD_NETWORK", rep, sizeof(rep)) || strncmp(rep, "FAIL", 4) == 0) {
        wifi_connect_abort("连接失败");
        return false;
    }
    char * endp = NULL;
    long parsed_id = strtol(rep, &endp, 10);
    if (endp == rep || parsed_id < 0 || parsed_id > 10000) {
        wifi_connect_abort("连接失败");
        return false;
    }
    int id = (int) parsed_id;
    char cmd[256];
    char ssid_hex[68];
    bytes_to_hex((const unsigned char *) ssid, strlen(ssid), ssid_hex);
    snprintf(cmd, sizeof(cmd), "SET_NETWORK %d ssid %s", id, ssid_hex);
    if (!wpa_ok(cmd)) {
        snprintf(cmd, sizeof(cmd), "REMOVE_NETWORK %d", id);
        wpa_ok(cmd);
        wifi_connect_abort("连接失败");
        return false;
    }
    if (password && password[0]) {
        unsigned char psk[32];
        char psk_hex[65];
        wifi_psk(password, ssid, psk);
        bytes_to_hex(psk, 32, psk_hex);
        snprintf(cmd, sizeof(cmd), "SET_NETWORK %d psk %s", id, psk_hex);
        if (!wpa_ok(cmd)) {
            snprintf(cmd, sizeof(cmd), "REMOVE_NETWORK %d", id);
            wpa_ok(cmd);
            wifi_connect_abort("连接失败");
            return false;
        }
    } else {
        snprintf(cmd, sizeof(cmd), "SET_NETWORK %d key_mgmt NONE", id);
        if (!wpa_ok(cmd)) {
            snprintf(cmd, sizeof(cmd), "REMOVE_NETWORK %d", id);
            wpa_ok(cmd);
            wifi_connect_abort("连接失败");
            return false;
        }
    }
    snprintf(cmd, sizeof(cmd), "SET_NETWORK %d scan_ssid 1", id);
    wpa_ok(cmd);
    snprintf(cmd, sizeof(cmd), "ENABLE_NETWORK %d", id);
    wpa_ok(cmd);
    snprintf(cmd, sizeof(cmd), "SELECT_NETWORK %d", id);
    if (!wpa_ok(cmd)) {
        snprintf(cmd, sizeof(cmd), "REMOVE_NETWORK %d", id);
        wpa_ok(cmd);
        wpa_ok("ENABLE_NETWORK all");
        wifi_connect_abort("连接失败");
        return false;
    }
    wpa_ok("REASSOCIATE");
    pthread_mutex_lock(&g_lock);
    g_st.connecting = true;
    g_connect_started = monotonic_ms();
    g_pending_save = true;
    g_pending_net_id = id;
    g_st.seq++;
    pthread_mutex_unlock(&g_lock);
    wifi_publish();
    return true;
}

static bool wifi_connect_saved_sync(int id)
{
    if (id < 0) return false;
    pthread_mutex_lock(&g_lock);
    if (!g_st.enabled || g_st.busy) {
        pthread_mutex_unlock(&g_lock);
        return false;
    }
    g_st.connecting = true;
    g_connect_started = monotonic_ms();
    g_target_ssid[0] = '\0';
    for (int i = 0; i < g_st.saved_count; i++) {
        if (g_st.saved[i].id == id) {
            snprintf(g_target_ssid, sizeof(g_target_ssid), "%s", g_st.saved[i].ssid);
            break;
        }
    }
    g_pending_save = true;
    g_pending_net_id = -1;
    snprintf(g_st.message, sizeof(g_st.message), "正在连接已保存网络…");
    g_st.seq++;
    pthread_mutex_unlock(&g_lock);
    wifi_publish();

    char cmd[64];
    snprintf(cmd, sizeof(cmd), "SET_NETWORK %d scan_ssid 1", id);
    wpa_ok(cmd);
    snprintf(cmd, sizeof(cmd), "ENABLE_NETWORK %d", id);
    wpa_ok(cmd);
    snprintf(cmd, sizeof(cmd), "SELECT_NETWORK %d", id);
    if (!wpa_ok(cmd)) {
        wpa_ok("ENABLE_NETWORK all");
        wifi_connect_abort("连接失败");
        return false;
    }
    wpa_ok("REASSOCIATE");
    return true;
}

static void wifi_disconnect_sync(void)
{
    wpa_ok("DISCONNECT");
    wifi_dhcp_stop(true);
    pthread_mutex_lock(&g_lock);
    g_st.connecting = false;
    g_connect_started = 0;
    g_pending_save = false;
    g_pending_net_id = -1;
    g_target_ssid[0] = '\0';
    g_dhcp_ssid[0] = '\0';
    g_st.associated = false;
    g_st.ssid[0] = '\0';
    g_st.ip[0] = '\0';
    g_st.seq++;
    pthread_mutex_unlock(&g_lock);
    wifi_publish();
}

static bool wifi_forget_current_sync(void)
{
    pthread_mutex_lock(&g_lock);
    int id = -1;
    for (int i = 0; i < g_st.saved_count; i++)
        if (g_st.saved[i].current) { id = g_st.saved[i].id; break; }
    if (id < 0) id = wifi_find_saved_id_locked(g_st.ssid);
    pthread_mutex_unlock(&g_lock);
    if (id < 0) return false;
    char cmd[64];
    snprintf(cmd, sizeof(cmd), "REMOVE_NETWORK %d", id);
    if (!wpa_ok(cmd)) return false;
    wifi_save_config_and_sync();
    wifi_dhcp_stop(true);
    pthread_mutex_lock(&g_lock);
    g_st.associated = false;
    g_st.connecting = false;
    g_connect_started = 0;
    g_pending_save = false;
    g_pending_net_id = -1;
    g_target_ssid[0] = '\0';
    g_dhcp_ssid[0] = '\0';
    g_st.ssid[0] = '\0';
    g_st.ip[0] = '\0';
    g_st.seq++;
    pthread_mutex_unlock(&g_lock);
    wifi_publish();
    return true;
}

/* wpa_supplicant/udhcpc traffic is intentionally generated off the UI thread.
 * The public API keeps its old return shape for callers; true means the request
 * was accepted and handed to a worker. */
static bool wifi_spawn_action(void * (*fn)(void *), void * arg, const char * name)
{
    pthread_t th;
    if (pthread_create(&th, NULL, fn, arg) == 0) {
        pthread_detach(th);
        return true;
    }
    shelf_log("wifi: cannot start %s: %s", name, strerror(errno));
    return false;
}

static void * wifi_set_enabled_thread(void * arg)
{
    wifi_set_enabled_sync(arg != NULL);
    return NULL;
}

static void * wifi_scan_thread(void * arg)
{
    (void) arg;
    wifi_scan_sync();
    return NULL;
}

typedef struct {
    char * ssid;
    char * password;
} wifi_connect_job_t;

static void * wifi_connect_thread(void * arg)
{
    wifi_connect_job_t * job = (wifi_connect_job_t *) arg;
    (void) wifi_connect_sync(job->ssid, job->password);
    free(job->ssid);
    free(job->password);
    free(job);
    return NULL;
}

static void * wifi_connect_saved_thread(void * arg)
{
    (void) wifi_connect_saved_sync((int) (intptr_t) arg);
    return NULL;
}

static void * wifi_disconnect_thread(void * arg)
{
    (void) arg;
    wifi_disconnect_sync();
    return NULL;
}

static void * wifi_forget_thread(void * arg)
{
    (void) arg;
    (void) wifi_forget_current_sync();
    return NULL;
}

void shelf_wifi_set_enabled(bool enabled)
{
    shelf_ui_set_wifi_enabled_pref(enabled);
    wifi_spawn_action(wifi_set_enabled_thread, enabled ? (void *) 1 : NULL,
                      "wifi toggle");
}

void shelf_wifi_scan(void)
{
    wifi_spawn_action(wifi_scan_thread, NULL, "wifi scan");
}

bool shelf_wifi_connect(const char * ssid, const char * password)
{
    if (!ssid || !ssid[0]) return false;
    wifi_connect_job_t * job = (wifi_connect_job_t *) calloc(1, sizeof(*job));
    if (!job) return false;
    job->ssid = strdup(ssid);
    if (password && password[0]) job->password = strdup(password);
    if (!job->ssid || (password && password[0] && !job->password)) {
        free(job->ssid);
        free(job->password);
        free(job);
        return false;
    }
    if (!wifi_spawn_action(wifi_connect_thread, job, "wifi connect")) {
        free(job->ssid);
        free(job->password);
        free(job);
        return false;
    }
    return true;
}

bool shelf_wifi_connect_saved(int id)
{
    return wifi_spawn_action(wifi_connect_saved_thread,
                             (void *) (intptr_t) id, "wifi connect saved");
}

void shelf_wifi_disconnect(void)
{
    wifi_spawn_action(wifi_disconnect_thread, NULL, "wifi disconnect");
}

bool shelf_wifi_forget_current(void)
{
    return wifi_spawn_action(wifi_forget_thread, NULL, "wifi forget");
}

#ifdef HOST_PREVIEW
void shelf_wifi_preview_set(const shelf_wifi_state_t * st)
{
    if (!st) return;
    pthread_mutex_lock(&g_lock);
    g_st = *st;
    g_inited = true;
    g_preview_mode = true;
    g_st.seq++;
    pthread_mutex_unlock(&g_lock);
    wifi_publish();
}

bool shelf_wifi_preview_psk(const char * passphrase, const char * ssid, char out[65])
{
    if (!passphrase || !ssid || !out) return false;
    unsigned char psk[32];
    wifi_psk(passphrase, ssid, psk);
    bytes_to_hex(psk, 32, out);
    return true;
}
#endif
