#ifdef HOST_PREVIEW

#include "shelf_bt_avrcp.h"
#include <string.h>

void shelf_bt_avrcp_init(void) {}
void shelf_bt_avrcp_set_dac_target(const char * mac) { (void) mac; }
void shelf_bt_avrcp_control_phone(int direction) { (void) direction; }
void shelf_bt_avrcp_get_remote(shelf_bt_remote_t * out)
{
    if (out) memset(out, 0, sizeof(*out));
}
void shelf_bt_avrcp_post_action(int action) { (void) action; }
bool shelf_bt_avrcp_take_action(int * action) { (void) action; return false; }
bool shelf_bt_avrcp_scan(int duration_ms, shelf_bt_scan_cb_t cb, void * user)
{
    (void) duration_ms; (void) cb; (void) user;
    return false;
}
bool shelf_bt_dbus_bus_reachable(void) { return false; }
bool shelf_bt_dbus_adapter_state(bool * present, bool * powered)
{
    if (present) *present = false;
    if (powered) *powered = false;
    return false;
}
bool shelf_bt_dbus_set_adapter_bool(const char * prop, bool value)
{
    (void) prop; (void) value;
    return false;
}
bool shelf_bt_dbus_set_adapter_alias(const char * alias) { (void) alias; return false; }
bool shelf_bt_dbus_list_devices(shelf_bt_scan_cb_t cb, void * user, bool include_le_unpaired)
{
    (void) cb; (void) user; (void) include_le_unpaired;
    return false;
}
bool shelf_bt_dbus_device_known(const char * mac, bool * paired, bool * connected)
{
    (void) mac;
    if (paired) *paired = false;
    if (connected) *connected = false;
    return false;
}
bool shelf_bt_dbus_rediscover_device(const char * mac, int timeout_ms)
{
    (void) mac; (void) timeout_ms;
    return false;
}
bool shelf_bt_dbus_device_pair_and_connect(const char * mac, bool already_paired)
{
    (void) mac; (void) already_paired;
    return false;
}
bool shelf_bt_dbus_device_disconnect(const char * mac) { (void) mac; return false; }
bool shelf_bt_dbus_device_remove(const char * mac) { (void) mac; return false; }
bool shelf_bt_dbus_agent_registered(void) { return false; }

#else

#define _GNU_SOURCE
#include "shelf_bt_avrcp.h"
#include "shelf_audio.h"
#include "shelf_cover.h"
#include "shelf.h"

#include <dbus/dbus.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <jerror.h>
#include <jpeglib.h>
#include <poll.h>
#include <pthread.h>
#include <setjmp.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define AVRCP_BUS_NAME "org.mpris.MediaPlayer2.compas"
#define AVRCP_OBJECT_PATH "/org/mpris/MediaPlayer2"
#define AVRCP_ADAPTER "/org/bluez/hci0"
#define COVER_ART_DIR "/tmp/compas-bt-art"
#define COVER_SIDE 200
#define COVER_MAX_JPEG_BYTES (128u * 1024u)
#define DURATION_UNKNOWN_MS 0xFFFFFFFFu

#ifndef AF_BLUETOOTH
#define AF_BLUETOOTH 31
#endif
#ifndef BTPROTO_L2CAP
#define BTPROTO_L2CAP 0
#endif

typedef struct {
    uint8_t b[6];
} __attribute__((packed)) shelf_bdaddr_t;

struct shelf_sockaddr_l2 {
    sa_family_t l2_family;
    uint16_t l2_psm;
    shelf_bdaddr_t l2_bdaddr;
    uint16_t l2_cid;
    uint8_t l2_bdaddr_type;
};

static uint64_t mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t) ts.tv_sec * 1000ull + (uint64_t) ts.tv_nsec / 1000000ull;
}

/* ------------------------------------------------------- action queue */

static pthread_mutex_t g_act_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_act_q[8];
static int g_act_head;
static int g_act_count;
static int g_act_last = -1;
static uint64_t g_act_last_ms;

void shelf_bt_avrcp_post_action(int action)
{
    if (action < SHELF_BT_ACTION_PLAY_PAUSE || action > SHELF_BT_ACTION_PREV) return;
    uint64_t now = mono_ms();
    pthread_mutex_lock(&g_act_mu);
    if (action == g_act_last && now - g_act_last_ms < 500) {
        pthread_mutex_unlock(&g_act_mu);
        return;
    }
    g_act_last = action;
    g_act_last_ms = now;
    if (g_act_count < 8) {
        g_act_q[(g_act_head + g_act_count) % 8] = action;
        g_act_count++;
    }
    pthread_mutex_unlock(&g_act_mu);
}

bool shelf_bt_avrcp_take_action(int * action)
{
    if (!action) return false;
    pthread_mutex_lock(&g_act_mu);
    if (g_act_count <= 0) {
        pthread_mutex_unlock(&g_act_mu);
        return false;
    }
    *action = g_act_q[g_act_head];
    g_act_head = (g_act_head + 1) % 8;
    g_act_count--;
    pthread_mutex_unlock(&g_act_mu);
    return true;
}

/* ------------------------------------------------------- remote phone */

static pthread_mutex_t g_remote_mu = PTHREAD_MUTEX_INITIALIZER;
static shelf_bt_remote_t g_remote;
static char g_target_mac[18];
static uint32_t g_remote_seq;
static char g_remote_diag_key[512];

static void copy_str(char * dst, size_t cap, const char * src)
{
    if (!dst || cap == 0) return;
    snprintf(dst, cap, "%s", src ? src : "");
}

void shelf_bt_avrcp_set_dac_target(const char * mac)
{
    if (mac && strlen(mac) != 17) mac = "";
    pthread_mutex_lock(&g_remote_mu);
    if (strcasecmp(g_target_mac, mac ? mac : "") != 0) {
        copy_str(g_target_mac, sizeof(g_target_mac), mac ? mac : "");
        memset(&g_remote, 0, sizeof(g_remote));
        g_remote_seq++;
    }
    pthread_mutex_unlock(&g_remote_mu);
}

void shelf_bt_avrcp_get_remote(shelf_bt_remote_t * out)
{
    if (!out) return;
    pthread_mutex_lock(&g_remote_mu);
    *out = g_remote;
    pthread_mutex_unlock(&g_remote_mu);
}

static void set_remote_state(const shelf_bt_remote_t * next)
{
    pthread_mutex_lock(&g_remote_mu);
    bool changed = memcmp(&g_remote, next, sizeof(g_remote)) != 0;
    if (changed) {
        g_remote = *next;
        g_remote_seq++;
    }
    pthread_mutex_unlock(&g_remote_mu);
}

static void get_target_mac(char * out, size_t cap)
{
    pthread_mutex_lock(&g_remote_mu);
    copy_str(out, cap, g_target_mac);
    pthread_mutex_unlock(&g_remote_mu);
}

static void mac_device_segment(const char * mac, char * out, size_t cap)
{
    out[0] = '\0';
    if (!mac || strlen(mac) != 17) return;
    char tmp[24];
    snprintf(tmp, sizeof(tmp), "%s", mac);
    for (char * p = tmp; *p; p++) {
        if (*p == ':') *p = '_';
        else *p = (char) toupper((unsigned char) *p);
    }
    snprintf(out, cap, "dev_%s", tmp);
}

static bool path_has_segment(const char * path, const char * segment)
{
    if (!path || !segment || !segment[0]) return false;
    const char * p = path;
    while (*p) {
        while (*p == '/') p++;
        const char * start = p;
        while (*p && *p != '/') p++;
        size_t len = (size_t) (p - start);
        if (len == strlen(segment) && strncasecmp(start, segment, len) == 0) return true;
    }
    return false;
}

static bool mac_to_bdaddr(const char * mac, shelf_bdaddr_t * out)
{
    unsigned int v[6];
    if (!mac || sscanf(mac, "%x:%x:%x:%x:%x:%x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) != 6)
        return false;
    for (int i = 0; i < 6; i++)
        if (v[i] > 0xFF) return false;
    out->b[5] = (uint8_t) v[0];
    out->b[4] = (uint8_t) v[1];
    out->b[3] = (uint8_t) v[2];
    out->b[2] = (uint8_t) v[3];
    out->b[1] = (uint8_t) v[4];
    out->b[0] = (uint8_t) v[5];
    return true;
}

/* --------------------------------------------------------- OBEX L2CAP */

static const uint8_t k_cover_art_uuid[16] = {
    0x71, 0x63, 0xDD, 0x54, 0x4A, 0x7E, 0x11, 0xE2,
    0xB4, 0x7C, 0x00, 0x50, 0xC2, 0x49, 0x00, 0x48
};
static const char k_type_image[] = "x-bt/img-img";

static uint16_t get_be16(const uint8_t * p)
{
    return (uint16_t) (((uint16_t) p[0] << 8) | p[1]);
}

static void put_be16(uint8_t * p, uint16_t v)
{
    p[0] = (uint8_t) (v >> 8);
    p[1] = (uint8_t) v;
}

static int obex_bytes_header(uint8_t * out, uint8_t id, const void * data, size_t len)
{
    out[0] = id;
    put_be16(out + 1, (uint16_t) (len + 3));
    if (len) memcpy(out + 3, data, len);
    return (int) (len + 3);
}

static int obex_cid_header(uint8_t * out, const uint8_t cid[4])
{
    out[0] = 0xCB;
    memcpy(out + 1, cid, 4);
    return 5;
}

static ssize_t write_full(int fd, const uint8_t * data, size_t len)
{
    size_t off = 0;
    while (off < len) {
        ssize_t n = send(fd, data + off, len - off, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (n == 0) return -1;
        off += (size_t) n;
    }
    return (ssize_t) off;
}

static ssize_t recv_obex_packet(int fd, uint8_t * buf, size_t cap)
{
    ssize_t n = recv(fd, buf, cap, 0);
    if (n <= 0) return -1;
    if (n < 3) return -1;
    size_t total = get_be16(buf + 1);
    if (total < 3 || total > cap) return -1;
    while ((size_t) n < total) {
        ssize_t r = recv(fd, buf + n, total - (size_t) n, 0);
        if (r < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (r == 0) return -1;
        n += r;
    }
    return (ssize_t) total;
}

static int l2cap_connect(const char * mac, uint16_t psm)
{
    shelf_bdaddr_t addr;
    if (!mac_to_bdaddr(mac, &addr) || psm == 0) return -1;
    int type = SOCK_SEQPACKET;
    int fd = socket(AF_BLUETOOTH, type | SOCK_CLOEXEC, BTPROTO_L2CAP);
    if (fd < 0) {
        type = SOCK_STREAM;
        fd = socket(AF_BLUETOOTH, type | SOCK_CLOEXEC, BTPROTO_L2CAP);
        if (fd < 0) return -1;
    }
    struct shelf_sockaddr_l2 sa;
    memset(&sa, 0, sizeof(sa));
    sa.l2_family = AF_BLUETOOTH;
    sa.l2_psm = psm;
    sa.l2_bdaddr = addr;
    sa.l2_bdaddr_type = 0;
    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    int rc = connect(fd, (struct sockaddr *) &sa, sizeof(sa));
    if (rc < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc < 0) {
        struct pollfd pfd = { .fd = fd, .events = POLLOUT };
        rc = poll(&pfd, 1, 2500);
        if (rc <= 0) {
            close(fd);
            return -1;
        }
        int err = 0;
        socklen_t elen = sizeof(err);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) < 0 || err != 0) {
            close(fd);
            return -1;
        }
    }
    fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
    struct timeval tv = { .tv_sec = 3, .tv_usec = 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    return fd;
}

static bool obex_connect(int fd, uint8_t cid_out[4])
{
    uint8_t pkt[128];
    memset(pkt, 0, sizeof(pkt));
    pkt[0] = 0x80;
    pkt[3] = 0x10;
    pkt[4] = 0x00;
    /* Kept below our 8192-byte OBEX receive buffer. */
    put_be16(pkt + 5, 0x1000);
    int pos = 7;
    pos += obex_bytes_header(pkt + pos, 0x46, k_cover_art_uuid, sizeof(k_cover_art_uuid));
    put_be16(pkt + 1, (uint16_t) pos);
    if (write_full(fd, pkt, (size_t) pos) < 0) return false;

    uint8_t buf[2048];
    ssize_t n = recv_obex_packet(fd, buf, sizeof(buf));
    if (n < 7) return false;
    if ((buf[0] & 0x7F) != 0x20) {
        shelf_log("bt avrcp: obex connect rejected opcode=0x%02x", buf[0]);
        return false;
    }
    bool cid_found = false;
    size_t i = 7;
    size_t total = (size_t) n;
    while (i < total) {
        uint8_t id = buf[i];
        size_t hlen = 0;
        const uint8_t * val = NULL;
        size_t vlen = 0;
        if (id == 0xCB) {
            hlen = 5;
            val = buf + i + 1;
            vlen = 4;
        } else {
            uint8_t hi = (uint8_t) (id & 0xC0);
            if (hi == 0x00 || hi == 0x40) {
                if (i + 3 > total) break;
                hlen = get_be16(buf + i + 1);
                if (hlen < 3 || i + hlen > total) break;
                val = buf + i + 3;
                vlen = hlen - 3;
            } else if (hi == 0x80) {
                if (i + 2 > total) break;
                hlen = 2;
                val = buf + i + 1;
                vlen = 1;
            } else {
                if (i + 5 > total) break;
                hlen = 5;
                val = buf + i + 1;
                vlen = 4;
            }
        }
        if (id == 0xCB && vlen == 4) {
            memcpy(cid_out, val, 4);
            cid_found = true;
            break;
        }
        i += hlen;
    }
    if (!cid_found) shelf_log("bt avrcp: obex connect missing connection id");
    return cid_found;
}

static bool obex_build_get(uint8_t * pkt, size_t cap, const uint8_t cid[4],
                           const uint8_t handle[7], bool include_image)
{
    if (cap < 128) return false;
    pkt[0] = 0x83;
    int pos = 3;
    pos += obex_cid_header(pkt + pos, cid);
    if (include_image) {
        pos += obex_bytes_header(pkt + pos, 0x42, k_type_image, sizeof(k_type_image));
        uint8_t h16[16];
        memset(h16, 0, sizeof(h16));
        for (int i = 0; i < 7; i++) h16[i * 2 + 1] = handle[i];
        pos += obex_bytes_header(pkt + pos, 0x30, h16, sizeof(h16));
    }
    put_be16(pkt + 1, (uint16_t) pos);
    return true;
}

static bool fetch_cover_obex(const char * mac, uint16_t psm, const uint8_t handle[7],
                             uint8_t ** out_data, size_t * out_size)
{
    *out_data = NULL;
    *out_size = 0;
    int fd = l2cap_connect(mac, psm);
    if (fd < 0) {
        shelf_log("bt avrcp: cover art l2cap connect failed (psm=0x%04x)", psm);
        return false;
    }
    uint8_t cid[4];
    if (!obex_connect(fd, cid)) {
        close(fd);
        return false;
    }
    uint8_t req[128];
    if (!obex_build_get(req, sizeof(req), cid, handle, true)) {
        close(fd);
        return false;
    }
    if (write_full(fd, req, get_be16(req + 1)) < 0) {
        close(fd);
        return false;
    }
    uint8_t * data = NULL;
    size_t size = 0;
    bool ok = false;
    for (int iter = 0; iter < 64; iter++) {
        uint8_t buf[8192];
        ssize_t n = recv_obex_packet(fd, buf, sizeof(buf));
        if (n < 3) break;
        uint8_t code = (uint8_t) (buf[0] & 0x7F);
        size_t i = 3;
        size_t total = (size_t) n;
        while (i < total) {
            uint8_t id = buf[i];
            uint8_t hi = (uint8_t) (id & 0xC0);
            size_t hlen = 0;
            const uint8_t * val = NULL;
            size_t vlen = 0;
            if (hi == 0x00 || hi == 0x40) {
                if (i + 3 > total) break;
                hlen = get_be16(buf + i + 1);
                if (hlen < 3 || i + hlen > total) break;
                val = buf + i + 3;
                vlen = hlen - 3;
            } else if (hi == 0x80) {
                if (i + 2 > total) break;
                hlen = 2;
                val = buf + i + 1;
                vlen = 1;
            } else {
                if (i + 5 > total) break;
                hlen = 5;
                val = buf + i + 1;
                vlen = 4;
            }
            if (id == 0x48 || id == 0x49) {
                if (size + vlen > 2u * 1024u * 1024u) { i = total; break; }
                uint8_t * grown = (uint8_t *) realloc(data, size + vlen);
                if (!grown) { i = total; break; }
                data = grown;
                if (vlen) memcpy(data + size, val, vlen);
                size += vlen;
            }
            i += hlen;
        }
        if (code == 0x20) {
            ok = true;
            break;
        }
        if (code == 0x10) {
            if (!obex_build_get(req, sizeof(req), cid, handle, false) ||
                write_full(fd, req, get_be16(req + 1)) < 0)
                break;
            continue;
        }
        break;
    }
    close(fd);
    if (!ok || size < 4) {
        free(data);
        return false;
    }
    *out_data = data;
    *out_size = size;
    return true;
}

static void handle_from_bytes(const uint8_t * bytes, size_t len, uint8_t out[7])
{
    memset(out, 0, 7);
    if (len >= 7) memcpy(out, bytes, 7);
    else memcpy(out, bytes, len);
}

static bool handle_from_string(const char * s, size_t len, uint8_t out[7])
{
    if (!s || len == 0) return false;
    if (len == 7) {
        memcpy(out, s, 7);
        return true;
    }
    if (len == 8 && memchr(s, 0, 8)) {
        memcpy(out, s, 7);
        return true;
    }
    if (len == 14 || len == 16) {
        uint8_t buf[8];
        bool hex = true;
        for (size_t i = 0; i < 7; i++) {
            char a = s[i * 2], b = s[i * 2 + 1];
            int va = (a >= '0' && a <= '9') ? a - '0' :
                     (a >= 'a' && a <= 'f') ? a - 'a' + 10 :
                     (a >= 'A' && a <= 'F') ? a - 'A' + 10 : -1;
            int vb = (b >= '0' && b <= '9') ? b - '0' :
                     (b >= 'a' && b <= 'f') ? b - 'a' + 10 :
                     (b >= 'A' && b <= 'F') ? b - 'A' + 10 : -1;
            if (va < 0 || vb < 0) { hex = false; break; }
            buf[i] = (uint8_t) ((va << 4) | vb);
        }
        if (hex) {
            memcpy(out, buf, 7);
            return true;
        }
    }
    return false;
}

/* ------------------------------------------------------ cover art JPEG */

typedef struct {
    struct jpeg_destination_mgr pub;
    JOCTET block[4096];
    JOCTET * output;
    size_t used;
} bounded_dest_t;

typedef struct {
    struct jpeg_error_mgr pub;
    jmp_buf recovery;
} cover_jpeg_err_t;

static void cover_jpeg_error_exit(j_common_ptr cinfo)
{
    cover_jpeg_err_t * error = (cover_jpeg_err_t *) cinfo->err;
    longjmp(error->recovery, 1);
}

static void dest_init(j_compress_ptr cinfo)
{
    bounded_dest_t * d = (bounded_dest_t *) cinfo->dest;
    d->pub.next_output_byte = d->block;
    d->pub.free_in_buffer = sizeof(d->block);
}

static boolean dest_flush(j_compress_ptr cinfo)
{
    bounded_dest_t * d = (bounded_dest_t *) cinfo->dest;
    size_t chunk = sizeof(d->block);
    if (chunk > COVER_MAX_JPEG_BYTES - d->used) ERREXIT(cinfo, JERR_BUFFER_SIZE);
    memcpy(d->output + d->used, d->block, chunk);
    d->used += chunk;
    d->pub.next_output_byte = d->block;
    d->pub.free_in_buffer = sizeof(d->block);
    return TRUE;
}

static void dest_finish(j_compress_ptr cinfo)
{
    bounded_dest_t * d = (bounded_dest_t *) cinfo->dest;
    size_t chunk = sizeof(d->block) - d->pub.free_in_buffer;
    if (chunk > COVER_MAX_JPEG_BYTES - d->used) ERREXIT(cinfo, JERR_BUFFER_SIZE);
    memcpy(d->output + d->used, d->block, chunk);
    d->used += chunk;
}

static void dest_setup(j_compress_ptr cinfo, bounded_dest_t * d, JOCTET * out)
{
    d->output = out;
    d->used = 0;
    d->pub.init_destination = dest_init;
    d->pub.empty_output_buffer = dest_flush;
    d->pub.term_destination = dest_finish;
    cinfo->dest = &d->pub;
}

static bool consolidate_jpeg_tables(uint8_t * jpeg, size_t * size)
{
    uint8_t header[2048], quant[260], huffman[1024];
    size_t pos = 2, used = 2, nq = 0, nh = 0;
    if (*size < 4 || jpeg[0] != 0xff || jpeg[1] != 0xd8) return false;
    memcpy(header, jpeg, 2);
    while (pos + 4 <= *size) {
        if (jpeg[pos] != 0xff) return false;
        uint8_t marker = jpeg[pos + 1];
        size_t length = ((size_t) jpeg[pos + 2] << 8) | jpeg[pos + 3];
        if (length < 2 || length > *size - pos - 2) return false;
        if (marker == 0xda) break;
        size_t payload = length - 2;
        if (marker == 0xdb) {
            if (payload > sizeof(quant) - nq) return false;
            memcpy(quant + nq, jpeg + pos + 4, payload);
            nq += payload;
        } else if (marker == 0xc4) {
            if (payload > sizeof(huffman) - nh) return false;
            memcpy(huffman + nh, jpeg + pos + 4, payload);
            nh += payload;
        } else {
            if (length + 2 > sizeof(header) - used) return false;
            memcpy(header + used, jpeg + pos, length + 2);
            used += length + 2;
        }
        pos += length + 2;
    }
    if (pos + 4 > *size || jpeg[pos + 1] != 0xda || !nq || !nh ||
        nq + nh + 8 > sizeof(header) - used)
        return false;
    header[used++] = 0xff; header[used++] = 0xdb;
    header[used++] = (uint8_t) ((nq + 2) >> 8);
    header[used++] = (uint8_t) (nq + 2);
    memcpy(header + used, quant, nq); used += nq;
    header[used++] = 0xff; header[used++] = 0xc4;
    header[used++] = (uint8_t) ((nh + 2) >> 8);
    header[used++] = (uint8_t) (nh + 2);
    memcpy(header + used, huffman, nh); used += nh;
    if (used > pos) return false;
    memmove(jpeg + used, jpeg + pos, *size - pos);
    memcpy(jpeg, header, used);
    *size -= pos - used;
    return true;
}

static bool encode_rgb565_jpeg(const uint16_t * pixels, int width, int height,
                               uint8_t ** output, size_t * output_size)
{
    *output = NULL;
    *output_size = 0;
    if (!pixels || width <= 0 || height <= 0) return false;
    uint8_t * jpeg = (uint8_t *) malloc(COVER_MAX_JPEG_BYTES);
    struct jpeg_compress_struct * cinfo =
        (struct jpeg_compress_struct *) calloc(1, sizeof(*cinfo));
    cover_jpeg_err_t * error = (cover_jpeg_err_t *) calloc(1, sizeof(*error));
    bounded_dest_t * destination = (bounded_dest_t *) calloc(1, sizeof(*destination));
    if (!jpeg || !cinfo || !error || !destination) {
        free(jpeg); free(cinfo); free(error); free(destination);
        return false;
    }
    cinfo->err = jpeg_std_error(&error->pub);
    error->pub.error_exit = cover_jpeg_error_exit;
    if (setjmp(error->recovery)) {
        jpeg_destroy_compress(cinfo);
        free(jpeg); free(cinfo); free(error); free(destination);
        return false;
    }
    jpeg_create_compress(cinfo);
    dest_setup(cinfo, destination, jpeg);
    cinfo->image_width = COVER_SIDE;
    cinfo->image_height = COVER_SIDE;
    cinfo->input_components = 3;
    cinfo->in_color_space = JCS_RGB;
    jpeg_set_defaults(cinfo);
    jpeg_set_quality(cinfo, 75, TRUE);
    cinfo->comp_info[0].h_samp_factor = 2;
    cinfo->comp_info[0].v_samp_factor = 1;
    cinfo->comp_info[1].h_samp_factor = cinfo->comp_info[2].h_samp_factor = 1;
    cinfo->comp_info[1].v_samp_factor = cinfo->comp_info[2].v_samp_factor = 1;
    cinfo->write_JFIF_header = FALSE;
    static const JOCTET exif[] = {
        0x45, 0x78, 0x69, 0x66, 0x00, 0x00, 0x49, 0x49, 0x2a, 0x00, 0x08, 0x00,
        0x00, 0x00, 0x05, 0x00, 0x1a, 0x01, 0x05, 0x00, 0x01, 0x00, 0x00, 0x00,
        0x98, 0x00, 0x00, 0x00, 0x1b, 0x01, 0x05, 0x00, 0x01, 0x00, 0x00, 0x00,
        0xa0, 0x00, 0x00, 0x00, 0x28, 0x01, 0x03, 0x00, 0x01, 0x00, 0x00, 0x00,
        0x02, 0x00, 0x00, 0x00, 0x13, 0x02, 0x03, 0x00, 0x01, 0x00, 0x00, 0x00,
        0x01, 0x00, 0x00, 0x00, 0x69, 0x87, 0x04, 0x00, 0x01, 0x00, 0x00, 0x00,
        0x4a, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x90,
        0x07, 0x00, 0x04, 0x00, 0x00, 0x00, 0x30, 0x32, 0x33, 0x32, 0x01, 0x91,
        0x07, 0x00, 0x04, 0x00, 0x00, 0x00, 0x01, 0x02, 0x03, 0x00, 0x00, 0xa0,
        0x07, 0x00, 0x04, 0x00, 0x00, 0x00, 0x30, 0x31, 0x30, 0x30, 0x01, 0xa0,
        0x03, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x02, 0xa0,
        0x04, 0x00, 0x01, 0x00, 0x00, 0x00, 0xc8, 0x00, 0x00, 0x00, 0x03, 0xa0,
        0x04, 0x00, 0x01, 0x00, 0x00, 0x00, 0xc8, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x48, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x48, 0x00,
        0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
    };
    jpeg_start_compress(cinfo, TRUE);
    jpeg_write_marker(cinfo, JPEG_APP0 + 1, exif, sizeof(exif));
    uint8_t rgb_row[COVER_SIDE * 3];
    while (cinfo->next_scanline < cinfo->image_height) {
        int y = (int) cinfo->next_scanline;
        int source_y = y * height / COVER_SIDE;
        for (int x = 0; x < COVER_SIDE; x++) {
            int source_x = x * width / COVER_SIDE;
            uint16_t pixel = pixels[(size_t) source_y * (size_t) width + (size_t) source_x];
            size_t off = (size_t) x * 3;
            unsigned r = (pixel >> 11) & 0x1fU;
            unsigned g = (pixel >> 5) & 0x3fU;
            unsigned b = pixel & 0x1fU;
            rgb_row[off] = (uint8_t) ((r << 3) | (r >> 2));
            rgb_row[off + 1] = (uint8_t) ((g << 2) | (g >> 4));
            rgb_row[off + 2] = (uint8_t) ((b << 3) | (b >> 2));
        }
        JSAMPROW row = rgb_row;
        if (jpeg_write_scanlines(cinfo, &row, 1) != 1) {
            jpeg_destroy_compress(cinfo);
            free(jpeg); free(cinfo); free(error); free(destination);
            return false;
        }
    }
    jpeg_finish_compress(cinfo);
    size_t encoded = destination->used;
    jpeg_destroy_compress(cinfo);
    free(cinfo); free(error); free(destination);
    if (encoded == 0 || encoded > COVER_MAX_JPEG_BYTES ||
        !consolidate_jpeg_tables(jpeg, &encoded)) {
        free(jpeg);
        return false;
    }
    *output = jpeg;
    *output_size = encoded;
    return true;
}

static bool parse_cover_id(const char * name, unsigned * id)
{
    unsigned v = 0;
    if (sscanf(name, "cover-%u.jpg", &v) != 1) return false;
    *id = v;
    return true;
}

static bool export_cover_for_path(const char * track_path, char * url_out, size_t cap)
{
    url_out[0] = '\0';
    uint8_t * src = NULL;
    size_t src_size = 0;
    bool is_jpeg = false;
    if (!shelf_cover_load_source(track_path, &src, &src_size, &is_jpeg)) return false;
    if (!is_jpeg) {
        free(src);
        return false;
    }
    uint16_t * pixels = (uint16_t *) malloc((size_t) COVER_SIDE * COVER_SIDE * sizeof(uint16_t));
    if (!pixels) {
        free(src);
        return false;
    }
    bool decoded = shelf_cover_decode_jpeg_mem(src, src_size, COVER_SIDE, pixels);
    free(src);
    if (!decoded) {
        free(pixels);
        return false;
    }
    uint8_t * jpeg = NULL;
    size_t jpeg_size = 0;
    bool enc = encode_rgb565_jpeg(pixels, COVER_SIDE, COVER_SIDE, &jpeg, &jpeg_size);
    free(pixels);
    if (!enc) return false;

    mkdir(COVER_ART_DIR, 0700);
    unsigned max_id = 0, count = 0, min_id = 0xFFFFFFFFu;
    char min_name[64] = "";
    DIR * dir = opendir(COVER_ART_DIR);
    if (dir) {
        struct dirent * ent;
        while ((ent = readdir(dir)) != NULL) {
            unsigned id = 0;
            if (!parse_cover_id(ent->d_name, &id)) continue;
            count++;
            if (id > max_id) max_id = id;
            if (id < min_id) {
                min_id = id;
                snprintf(min_name, sizeof(min_name), "cover-%07u.jpg", id);
            }
        }
        closedir(dir);
    }
    if (count >= 4 && min_name[0]) {
        char old_path[256];
        snprintf(old_path, sizeof(old_path), "%s/%s", COVER_ART_DIR, min_name);
        unlink(old_path);
    }
    unsigned id = max_id + 1;
    if (id == 0 || id > 9999999) id = 1;
    char final_name[64], final_path[256], tmp_path[256];
    snprintf(final_name, sizeof(final_name), "cover-%07u.jpg", id);
    snprintf(final_path, sizeof(final_path), "%s/%s", COVER_ART_DIR, final_name);
    snprintf(tmp_path, sizeof(tmp_path), "%s/.tmp-cover-%ld-%u", COVER_ART_DIR,
             (long) getpid(), id);
    int fd = open(tmp_path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    bool written = false;
    if (fd >= 0) {
        size_t off = 0;
        written = true;
        while (off < jpeg_size) {
            ssize_t w = write(fd, jpeg + off, jpeg_size - off);
            if (w < 0) {
                if (errno == EINTR) continue;
                written = false;
                break;
            }
            if (w == 0) { written = false; break; }
            off += (size_t) w;
        }
        if (written) written = fsync(fd) == 0;
        if (close(fd) != 0) written = false;
    }
    free(jpeg);
    if (!written) {
        if (fd >= 0) unlink(tmp_path);
        return false;
    }
    if (rename(tmp_path, final_path) != 0) {
        unlink(tmp_path);
        return false;
    }
    if (snprintf(url_out, cap, "file://%s/%s", COVER_ART_DIR, final_name) >= (int) cap)
        return false;
    return true;
}

/* ----------------------------------------------------------- MPRIS */

typedef struct {
    bool has_track;
    bool playing;
    char title[256];
    char artist[256];
    char album[256];
    char art_url[256];
    int track_no;
    uint32_t position_ms;
    uint32_t duration_ms;
} local_snapshot_t;

static pthread_mutex_t g_local_mu = PTHREAD_MUTEX_INITIALIZER;
static local_snapshot_t g_local;
static char g_cover_key[SHELF_AUDIO_PATH_LEN];
static char g_cover_url[256];

#define BT_AGENT_PATH "/org/shelf/agent"

static DBusConnection * g_conn;
static bool g_registered;
static bool g_register_dirty;
static uint64_t g_last_register_try;
static volatile int g_agent_registered;
static bool g_agent_dirty;
static uint64_t g_last_agent_try;

bool shelf_bt_dbus_agent_registered(void)
{
    return __atomic_load_n(&g_agent_registered, __ATOMIC_RELAXED) != 0;
}

static void local_copy(local_snapshot_t * out)
{
    pthread_mutex_lock(&g_local_mu);
    *out = g_local;
    pthread_mutex_unlock(&g_local_mu);
}

static void local_update(void)
{
    shelf_audio_state_t st;
    memset(&st, 0, sizeof(st));
    bool ok = shelf_audio_read_state(&st);
    local_snapshot_t next;
    memset(&next, 0, sizeof(next));
    if (ok && st.state != SHELF_AUDIO_STOPPED && st.track >= 0 && st.total > 0) {
        next.has_track = true;
        next.playing = st.state == SHELF_AUDIO_PLAYING;
        if (st.title[0]) copy_str(next.title, sizeof(next.title), st.title);
        else if (st.path[0]) shelf_audio_track_title(st.path, next.title, sizeof(next.title));
        copy_str(next.artist, sizeof(next.artist), st.artist);
        copy_str(next.album, sizeof(next.album), st.album);
        next.track_no = st.track_no;
        next.position_ms = st.position_ms > 0xFFFFFFFFull ? 0xFFFFFFFFu : (uint32_t) st.position_ms;
        next.duration_ms = st.duration_ms > 0xFFFFFFFFull ? 0 : (uint32_t) st.duration_ms;
        if (st.path[0]) {
            if (strcmp(st.path, g_cover_key) != 0) {
                copy_str(g_cover_key, sizeof(g_cover_key), st.path);
                g_cover_url[0] = '\0';
                if (!export_cover_for_path(st.path, g_cover_url, sizeof(g_cover_url)))
                    g_cover_url[0] = '\0';
                shelf_log("bt avrcp: local track %s art=%s", st.path,
                          g_cover_url[0] ? g_cover_url : "(none)");
            }
            copy_str(next.art_url, sizeof(next.art_url), g_cover_url);
        }
    } else {
        g_cover_key[0] = '\0';
        g_cover_url[0] = '\0';
    }
    pthread_mutex_lock(&g_local_mu);
    g_local = next;
    pthread_mutex_unlock(&g_local_mu);
}

static bool append_variant_bool(DBusMessageIter * iter, dbus_bool_t value)
{
    DBusMessageIter v;
    return dbus_message_iter_open_container(iter, DBUS_TYPE_VARIANT, "b", &v) &&
           dbus_message_iter_append_basic(&v, DBUS_TYPE_BOOLEAN, &value) &&
           dbus_message_iter_close_container(iter, &v);
}

static bool append_variant_string(DBusMessageIter * iter, const char * value)
{
    DBusMessageIter v;
    if (!value) value = "";
    return dbus_message_iter_open_container(iter, DBUS_TYPE_VARIANT, "s", &v) &&
           dbus_message_iter_append_basic(&v, DBUS_TYPE_STRING, &value) &&
           dbus_message_iter_close_container(iter, &v);
}

static bool append_variant_int64(DBusMessageIter * iter, int64_t value)
{
    DBusMessageIter v;
    return dbus_message_iter_open_container(iter, DBUS_TYPE_VARIANT, "x", &v) &&
           dbus_message_iter_append_basic(&v, DBUS_TYPE_INT64, &value) &&
           dbus_message_iter_close_container(iter, &v);
}

static int64_t ms_to_us(uint32_t ms)
{
    return (int64_t) ms * 1000;
}

static bool append_dict_string(DBusMessageIter * dict, const char * name, const char * value)
{
    DBusMessageIter e;
    if (!dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, NULL, &e)) return false;
    if (!dbus_message_iter_append_basic(&e, DBUS_TYPE_STRING, &name)) return false;
    if (!append_variant_string(&e, value)) return false;
    return dbus_message_iter_close_container(dict, &e);
}

static bool append_dict_bool(DBusMessageIter * dict, const char * name, dbus_bool_t value)
{
    DBusMessageIter e;
    if (!dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, NULL, &e)) return false;
    if (!dbus_message_iter_append_basic(&e, DBUS_TYPE_STRING, &name)) return false;
    if (!append_variant_bool(&e, value)) return false;
    return dbus_message_iter_close_container(dict, &e);
}

static bool append_dict_string_array(DBusMessageIter * dict, const char * name, const char * value)
{
    DBusMessageIter e, v, arr;
    if (!dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, NULL, &e)) return false;
    if (!dbus_message_iter_append_basic(&e, DBUS_TYPE_STRING, &name)) return false;
    if (!dbus_message_iter_open_container(&e, DBUS_TYPE_VARIANT, "as", &v)) return false;
    if (!dbus_message_iter_open_container(&v, DBUS_TYPE_ARRAY, "s", &arr)) return false;
    if (!dbus_message_iter_append_basic(&arr, DBUS_TYPE_STRING, &value)) return false;
    if (!dbus_message_iter_close_container(&v, &arr)) return false;
    if (!dbus_message_iter_close_container(&e, &v)) return false;
    return dbus_message_iter_close_container(dict, &e);
}

static bool append_dict_int32(DBusMessageIter * dict, const char * name, int32_t value)
{
    DBusMessageIter e, v;
    if (!dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, NULL, &e)) return false;
    if (!dbus_message_iter_append_basic(&e, DBUS_TYPE_STRING, &name)) return false;
    if (!dbus_message_iter_open_container(&e, DBUS_TYPE_VARIANT, "i", &v)) return false;
    if (!dbus_message_iter_append_basic(&v, DBUS_TYPE_INT32, &value)) return false;
    if (!dbus_message_iter_close_container(&e, &v)) return false;
    return dbus_message_iter_close_container(dict, &e);
}

static bool append_dict_int64(DBusMessageIter * dict, const char * name, int64_t value)
{
    DBusMessageIter e;
    if (!dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, NULL, &e)) return false;
    if (!dbus_message_iter_append_basic(&e, DBUS_TYPE_STRING, &name)) return false;
    if (!append_variant_int64(&e, value)) return false;
    return dbus_message_iter_close_container(dict, &e);
}

static bool append_dict_object_path(DBusMessageIter * dict, const char * name, const char * value)
{
    DBusMessageIter e, v;
    if (!dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, NULL, &e)) return false;
    if (!dbus_message_iter_append_basic(&e, DBUS_TYPE_STRING, &name)) return false;
    if (!dbus_message_iter_open_container(&e, DBUS_TYPE_VARIANT, "o", &v)) return false;
    if (!dbus_message_iter_append_basic(&v, DBUS_TYPE_OBJECT_PATH, &value)) return false;
    if (!dbus_message_iter_close_container(&e, &v)) return false;
    return dbus_message_iter_close_container(dict, &e);
}

static bool append_metadata(DBusMessageIter * dict, const local_snapshot_t * s)
{
    const char * track_id = "/org/shelf/track/current";
    if (!append_dict_string(dict, "xesam:title", s->title)) return false;
    if (!append_dict_string_array(dict, "xesam:artist", s->artist)) return false;
    if (!append_dict_string(dict, "xesam:album", s->album)) return false;
    if (s->art_url[0] && !append_dict_string(dict, "mpris:artUrl", s->art_url)) return false;
    if (s->track_no > 0 && !append_dict_int32(dict, "xesam:trackNumber", s->track_no)) return false;
    if (s->duration_ms > 0 && s->duration_ms != DURATION_UNKNOWN_MS &&
        !append_dict_int64(dict, "mpris:length", ms_to_us(s->duration_ms)))
        return false;
    return append_dict_object_path(dict, "mpris:trackid", track_id);
}

static bool append_metadata_variant(DBusMessageIter * variant, const local_snapshot_t * s)
{
    DBusMessageIter metadata;
    if (!dbus_message_iter_open_container(variant, DBUS_TYPE_ARRAY, "{sv}", &metadata))
        return false;
    if (!append_metadata(&metadata, s)) return false;
    return dbus_message_iter_close_container(variant, &metadata);
}

static bool append_metadata_entry(DBusMessageIter * dict, const local_snapshot_t * s)
{
    DBusMessageIter e, v;
    const char * name = "Metadata";
    if (!dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, NULL, &e)) return false;
    if (!dbus_message_iter_append_basic(&e, DBUS_TYPE_STRING, &name)) return false;
    if (!dbus_message_iter_open_container(&e, DBUS_TYPE_VARIANT, "a{sv}", &v)) return false;
    if (!append_metadata_variant(&v, s)) return false;
    if (!dbus_message_iter_close_container(&e, &v)) return false;
    return dbus_message_iter_close_container(dict, &e);
}

static bool append_position_entry(DBusMessageIter * dict, const local_snapshot_t * s)
{
    return append_dict_int64(dict, "Position", ms_to_us(s->position_ms));
}

static const char * playback_status_string(const local_snapshot_t * s)
{
    if (!s->has_track) return "Stopped";
    return s->playing ? "Playing" : "Paused";
}

static bool append_property_value(DBusMessageIter * iter, const char * iface, const char * prop)
{
    if (strcmp(iface, "org.mpris.MediaPlayer2.Player") == 0) {
        if (strcmp(prop, "PlaybackStatus") == 0) {
            local_snapshot_t s;
            local_copy(&s);
            return append_variant_string(iter, playback_status_string(&s));
        }
        if (strcmp(prop, "Metadata") == 0) {
            local_snapshot_t s;
            local_copy(&s);
            DBusMessageIter v;
            if (!dbus_message_iter_open_container(iter, DBUS_TYPE_VARIANT, "a{sv}", &v))
                return false;
            if (!append_metadata_variant(&v, &s)) return false;
            return dbus_message_iter_close_container(iter, &v);
        }
        if (strcmp(prop, "Position") == 0) {
            local_snapshot_t s;
            local_copy(&s);
            return append_variant_int64(iter, ms_to_us(s.position_ms));
        }
        if (strcmp(prop, "CanControl") == 0 || strcmp(prop, "CanPlay") == 0 ||
            strcmp(prop, "CanPause") == 0 || strcmp(prop, "CanGoNext") == 0 ||
            strcmp(prop, "CanGoPrevious") == 0)
            return append_variant_bool(iter, TRUE);
        return false;
    }
    if (strcmp(iface, "org.mpris.MediaPlayer2") == 0) {
        if (strcmp(prop, "Identity") == 0) return append_variant_string(iter, "Shelf");
        if (strcmp(prop, "CanQuit") == 0 || strcmp(prop, "CanRaise") == 0 ||
            strcmp(prop, "HasTrackList") == 0)
            return append_variant_bool(iter, FALSE);
        return false;
    }
    return false;
}

static const char * const k_player_props[] = {
    "PlaybackStatus", "Metadata", "Position", "CanControl", "CanPlay",
    "CanPause", "CanGoNext", "CanGoPrevious", NULL
};
static const char * const k_root_props[] = {
    "Identity", "CanQuit", "CanRaise", "HasTrackList", NULL
};

static const char * const * props_for_iface(const char * iface)
{
    if (strcmp(iface, "org.mpris.MediaPlayer2.Player") == 0) return k_player_props;
    if (strcmp(iface, "org.mpris.MediaPlayer2") == 0) return k_root_props;
    return NULL;
}

static void send_empty_reply(DBusConnection * c, DBusMessage * msg)
{
    DBusMessage * reply = dbus_message_new_method_return(msg);
    if (!reply) return;
    dbus_connection_send(c, reply, NULL);
    dbus_message_unref(reply);
}

static void send_error_reply(DBusConnection * c, DBusMessage * msg, const char * name,
                             const char * text)
{
    DBusMessage * reply = dbus_message_new_error(msg, name, text);
    if (!reply) return;
    dbus_connection_send(c, reply, NULL);
    dbus_message_unref(reply);
}

static DBusHandlerResult handle_properties_get(DBusConnection * c, DBusMessage * msg)
{
    const char * iface = "";
    const char * prop = "";
    DBusError err;
    dbus_error_init(&err);
    if (!dbus_message_get_args(msg, &err, DBUS_TYPE_STRING, &iface,
                               DBUS_TYPE_STRING, &prop, DBUS_TYPE_INVALID)) {
        dbus_error_free(&err);
        send_error_reply(c, msg, DBUS_ERROR_INVALID_ARGS, "Expected (interface, property)");
        return DBUS_HANDLER_RESULT_HANDLED;
    }
    DBusMessage * reply = dbus_message_new_method_return(msg);
    if (!reply) return DBUS_HANDLER_RESULT_HANDLED;
    DBusMessageIter iter;
    dbus_message_iter_init_append(reply, &iter);
    if (!append_property_value(&iter, iface, prop)) {
        dbus_message_unref(reply);
        send_error_reply(c, msg, "org.freedesktop.DBus.Error.UnknownProperty", prop);
        return DBUS_HANDLER_RESULT_HANDLED;
    }
    dbus_connection_send(c, reply, NULL);
    dbus_message_unref(reply);
    return DBUS_HANDLER_RESULT_HANDLED;
}

static DBusHandlerResult handle_properties_get_all(DBusConnection * c, DBusMessage * msg)
{
    const char * iface = "";
    DBusError err;
    dbus_error_init(&err);
    if (!dbus_message_get_args(msg, &err, DBUS_TYPE_STRING, &iface, DBUS_TYPE_INVALID)) {
        dbus_error_free(&err);
        send_error_reply(c, msg, DBUS_ERROR_INVALID_ARGS, "Expected (interface)");
        return DBUS_HANDLER_RESULT_HANDLED;
    }
    const char * const * names = props_for_iface(iface);
    DBusMessage * reply = dbus_message_new_method_return(msg);
    if (!reply) return DBUS_HANDLER_RESULT_HANDLED;
    DBusMessageIter iter, dict;
    dbus_message_iter_init_append(reply, &iter);
    dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "{sv}", &dict);
    for (int i = 0; names && names[i]; i++) {
        DBusMessageIter entry;
        dbus_message_iter_open_container(&dict, DBUS_TYPE_DICT_ENTRY, NULL, &entry);
        dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &names[i]);
        append_property_value(&entry, iface, names[i]);
        dbus_message_iter_close_container(&dict, &entry);
    }
    dbus_message_iter_close_container(&iter, &dict);
    dbus_connection_send(c, reply, NULL);
    dbus_message_unref(reply);
    return DBUS_HANDLER_RESULT_HANDLED;
}

static DBusHandlerResult mpris_message_handler(DBusConnection * c, DBusMessage * msg,
                                               void * user_data)
{
    (void) user_data;
    const char * iface = dbus_message_get_interface(msg);
    const char * member = dbus_message_get_member(msg);
    if (!iface || !member) return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;

    if (strcmp(iface, "org.freedesktop.DBus.Properties") == 0) {
        if (strcmp(member, "Get") == 0) return handle_properties_get(c, msg);
        if (strcmp(member, "GetAll") == 0) return handle_properties_get_all(c, msg);
        if (strcmp(member, "Set") == 0) {
            send_empty_reply(c, msg);
            return DBUS_HANDLER_RESULT_HANDLED;
        }
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    }

    if (strcmp(iface, "org.freedesktop.DBus.Introspectable") == 0 &&
        strcmp(member, "Introspect") == 0) {
        static const char xml[] =
            "<!DOCTYPE node PUBLIC \"-//freedesktop//DTD D-BUS Object Introspection 1.0//EN\"\n"
            "\"http://www.freedesktop.org/standards/dbus/1.0/introspect.dtd\">\n"
            "<node>\n"
            "  <interface name=\"org.mpris.MediaPlayer2\">\n"
            "    <property name=\"Identity\" type=\"s\" access=\"read\"/>\n"
            "    <property name=\"CanQuit\" type=\"b\" access=\"read\"/>\n"
            "    <property name=\"CanRaise\" type=\"b\" access=\"read\"/>\n"
            "    <property name=\"HasTrackList\" type=\"b\" access=\"read\"/>\n"
            "  </interface>\n"
            "  <interface name=\"org.mpris.MediaPlayer2.Player\">\n"
            "    <method name=\"Play\"/><method name=\"Pause\"/>\n"
            "    <method name=\"PlayPause\"/><method name=\"Stop\"/>\n"
            "    <method name=\"Next\"/><method name=\"Previous\"/>\n"
            "    <property name=\"PlaybackStatus\" type=\"s\" access=\"read\"/>\n"
            "    <property name=\"Metadata\" type=\"a{sv}\" access=\"read\"/>\n"
            "    <property name=\"Position\" type=\"x\" access=\"read\"/>\n"
            "    <property name=\"CanControl\" type=\"b\" access=\"read\"/>\n"
            "    <property name=\"CanPlay\" type=\"b\" access=\"read\"/>\n"
            "    <property name=\"CanPause\" type=\"b\" access=\"read\"/>\n"
            "    <property name=\"CanGoNext\" type=\"b\" access=\"read\"/>\n"
            "    <property name=\"CanGoPrevious\" type=\"b\" access=\"read\"/>\n"
            "  </interface>\n"
            "</node>\n";
        DBusMessage * reply = dbus_message_new_method_return(msg);
        if (reply) {
            const char * p = xml;
            dbus_message_append_args(reply, DBUS_TYPE_STRING, &p, DBUS_TYPE_INVALID);
            dbus_connection_send(c, reply, NULL);
            dbus_message_unref(reply);
        }
        return DBUS_HANDLER_RESULT_HANDLED;
    }

    if (strcmp(iface, "org.mpris.MediaPlayer2") == 0 &&
        (strcmp(member, "Raise") == 0 || strcmp(member, "Quit") == 0 || strcmp(member, "Next") == 0 ||
         strcmp(member, "Previous") == 0 || strcmp(member, "PlayPause") == 0 || strcmp(member, "Play") == 0 ||
         strcmp(member, "Pause") == 0 || strcmp(member, "Stop") == 0)) {
        send_empty_reply(c, msg);
        return DBUS_HANDLER_RESULT_HANDLED;
    }

    if (strcmp(iface, "org.mpris.MediaPlayer2.Player") == 0) {
        local_snapshot_t s;
        local_copy(&s);
        if (strcmp(member, "PlayPause") == 0) {
            shelf_bt_avrcp_post_action(SHELF_BT_ACTION_PLAY_PAUSE);
        } else if (strcmp(member, "Play") == 0) {
            if (!s.playing) shelf_bt_avrcp_post_action(SHELF_BT_ACTION_PLAY_PAUSE);
        } else if (strcmp(member, "Pause") == 0 || strcmp(member, "Stop") == 0) {
            if (s.playing) shelf_bt_avrcp_post_action(SHELF_BT_ACTION_PLAY_PAUSE);
        } else if (strcmp(member, "Next") == 0) {
            shelf_bt_avrcp_post_action(SHELF_BT_ACTION_NEXT);
        } else if (strcmp(member, "Previous") == 0) {
            shelf_bt_avrcp_post_action(SHELF_BT_ACTION_PREV);
        } else {
            return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
        }
        send_empty_reply(c, msg);
        return DBUS_HANDLER_RESULT_HANDLED;
    }
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

static DBusObjectPathVTable g_mpris_vtable = {
    NULL, mpris_message_handler, NULL, NULL, NULL, NULL
};

/* Built-in org.bluez.Agent1 (NoInputNoOutput) so pairing and incoming A2DP
 * service authorizations succeed even without an external bt-agent process. */
static DBusHandlerResult agent_message_handler(DBusConnection * c, DBusMessage * msg,
                                               void * user_data)
{
    (void) user_data;
    const char * iface = dbus_message_get_interface(msg);
    const char * member = dbus_message_get_member(msg);
    if (!iface || !member || dbus_message_get_type(msg) != DBUS_MESSAGE_TYPE_METHOD_CALL)
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;

    if (strcmp(iface, "org.freedesktop.DBus.Introspectable") == 0 &&
        strcmp(member, "Introspect") == 0) {
        static const char xml[] =
            "<!DOCTYPE node PUBLIC \"-//freedesktop//DTD D-BUS Object Introspection 1.0//EN\"\n"
            " \"http://www.freedesktop.org/standards/dbus/1.0/introspect.dtd\">\n"
            "<node><interface name=\"org.bluez.Agent1\">\n"
            "  <method name=\"Release\"/><method name=\"Cancel\"/>\n"
            "  <method name=\"RequestPinCode\"><arg type=\"o\" direction=\"in\"/><arg type=\"s\" direction=\"out\"/></method>\n"
            "  <method name=\"DisplayPinCode\"><arg type=\"o\" direction=\"in\"/><arg type=\"s\" direction=\"in\"/></method>\n"
            "  <method name=\"RequestPasskey\"><arg type=\"o\" direction=\"in\"/><arg type=\"u\" direction=\"out\"/></method>\n"
            "  <method name=\"DisplayPasskey\"><arg type=\"o\" direction=\"in\"/><arg type=\"u\" direction=\"in\"/><arg type=\"q\" direction=\"in\"/></method>\n"
            "  <method name=\"RequestConfirmation\"><arg type=\"o\" direction=\"in\"/><arg type=\"u\" direction=\"in\"/></method>\n"
            "  <method name=\"RequestAuthorization\"><arg type=\"o\" direction=\"in\"/></method>\n"
            "  <method name=\"AuthorizeService\"><arg type=\"o\" direction=\"in\"/><arg type=\"s\" direction=\"in\"/></method>\n"
            "</interface></node>\n";
        DBusMessage * reply = dbus_message_new_method_return(msg);
        if (reply) {
            const char * p = xml;
            dbus_message_append_args(reply, DBUS_TYPE_STRING, &p, DBUS_TYPE_INVALID);
            dbus_connection_send(c, reply, NULL);
            dbus_message_unref(reply);
        }
        return DBUS_HANDLER_RESULT_HANDLED;
    }

    if (strcmp(iface, "org.bluez.Agent1") != 0) return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;

    if (strcmp(member, "Release") == 0) {
        __atomic_store_n(&g_agent_registered, 0, __ATOMIC_RELAXED);
        g_agent_dirty = true;
        send_empty_reply(c, msg);
        return DBUS_HANDLER_RESULT_HANDLED;
    }
    if (strcmp(member, "RequestPinCode") == 0) {
        DBusMessage * reply = dbus_message_new_method_return(msg);
        if (reply) {
            const char * pin = "0000";
            dbus_message_append_args(reply, DBUS_TYPE_STRING, &pin, DBUS_TYPE_INVALID);
            dbus_connection_send(c, reply, NULL);
            dbus_message_unref(reply);
        }
        return DBUS_HANDLER_RESULT_HANDLED;
    }
    if (strcmp(member, "RequestPasskey") == 0) {
        DBusMessage * reply = dbus_message_new_method_return(msg);
        if (reply) {
            dbus_uint32_t zero = 0;
            dbus_message_append_args(reply, DBUS_TYPE_UINT32, &zero, DBUS_TYPE_INVALID);
            dbus_connection_send(c, reply, NULL);
            dbus_message_unref(reply);
        }
        return DBUS_HANDLER_RESULT_HANDLED;
    }
    if (strcmp(member, "DisplayPinCode") == 0 || strcmp(member, "DisplayPasskey") == 0 ||
        strcmp(member, "RequestConfirmation") == 0 || strcmp(member, "RequestAuthorization") == 0 ||
        strcmp(member, "AuthorizeService") == 0 || strcmp(member, "Cancel") == 0) {
        send_empty_reply(c, msg);
        return DBUS_HANDLER_RESULT_HANDLED;
    }
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

static DBusObjectPathVTable g_agent_vtable = {
    NULL, agent_message_handler, NULL, NULL, NULL, NULL
};

static bool register_bt_agent(void)
{
    if (!g_conn) return false;
    DBusMessage * msg = dbus_message_new_method_call("org.bluez", "/org/bluez",
                                                      "org.bluez.AgentManager1",
                                                      "RegisterAgent");
    if (!msg) return false;
    const char * path = BT_AGENT_PATH;
    const char * cap = "NoInputNoOutput";
    dbus_message_append_args(msg, DBUS_TYPE_OBJECT_PATH, &path,
                             DBUS_TYPE_STRING, &cap, DBUS_TYPE_INVALID);
    DBusError err;
    dbus_error_init(&err);
    DBusMessage * reply = dbus_connection_send_with_reply_and_block(g_conn, msg, 1000, &err);
    dbus_message_unref(msg);
    bool reg_ok = false;
    if (reply) {
        reg_ok = true;
        dbus_message_unref(reply);
    } else if (err.name && strcmp(err.name, "org.bluez.Error.AlreadyExists") == 0) {
        reg_ok = true;
    }
    dbus_error_free(&err);
    if (!reg_ok) return false;

    bool default_ok = false;
    DBusMessage * def = dbus_message_new_method_call("org.bluez", "/org/bluez",
                                                      "org.bluez.AgentManager1",
                                                      "RequestDefaultAgent");
    if (def) {
        dbus_message_append_args(def, DBUS_TYPE_OBJECT_PATH, &path, DBUS_TYPE_INVALID);
        dbus_error_init(&err);
        reply = dbus_connection_send_with_reply_and_block(g_conn, def, 1000, &err);
        dbus_message_unref(def);
        if (reply) {
            default_ok = true;
            dbus_message_unref(reply);
        } else {
            shelf_log("bt agent: RequestDefaultAgent failed: %s",
                      err.message ? err.message : "unknown");
        }
        dbus_error_free(&err);
    }
    __atomic_store_n(&g_agent_registered, default_ok ? 1 : 0, __ATOMIC_RELAXED);
    g_agent_dirty = false;
    shelf_log("bt agent: built-in Agent1 registered at %s default=%d",
              BT_AGENT_PATH, default_ok ? 1 : 0);
    return true;
}

static DBusHandlerResult bus_filter(DBusConnection * c, DBusMessage * msg, void * data)
{
    (void) c;
    (void) data;
    if (dbus_message_is_signal(msg, "org.freedesktop.DBus.ObjectManager", "InterfacesAdded")) {
        DBusMessageIter it, ifaces, entry;
        const char * path = NULL;
        if (!dbus_message_iter_init(msg, &it) ||
            dbus_message_iter_get_arg_type(&it) != DBUS_TYPE_OBJECT_PATH)
            return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
        dbus_message_iter_get_basic(&it, &path);
        if (!path || strcmp(path, AVRCP_ADAPTER) != 0 ||
            !dbus_message_iter_next(&it) ||
            dbus_message_iter_get_arg_type(&it) != DBUS_TYPE_ARRAY)
            return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
        dbus_message_iter_recurse(&it, &ifaces);
        while (dbus_message_iter_get_arg_type(&ifaces) == DBUS_TYPE_DICT_ENTRY) {
            dbus_message_iter_recurse(&ifaces, &entry);
            if (dbus_message_iter_get_arg_type(&entry) == DBUS_TYPE_STRING) {
                const char * name = NULL;
                dbus_message_iter_get_basic(&entry, &name);
                if (name && strcmp(name, "org.bluez.Media1") == 0) {
                    g_register_dirty = true;
                    break;
                }
            }
            if (!dbus_message_iter_next(&ifaces)) break;
        }
    } else if (dbus_message_is_signal(msg, "org.freedesktop.DBus", "NameOwnerChanged")) {
        DBusError err;
        dbus_error_init(&err);
        const char * name = NULL, * old_owner = NULL, * new_owner = NULL;
        if (dbus_message_get_args(msg, &err, DBUS_TYPE_STRING, &name,
                                  DBUS_TYPE_STRING, &old_owner, DBUS_TYPE_STRING, &new_owner,
                                  DBUS_TYPE_INVALID)) {
            if (name && strcmp(name, "org.bluez") == 0) {
                g_registered = false;
                g_register_dirty = true;
                __atomic_store_n(&g_agent_registered, 0, __ATOMIC_RELAXED);
                g_agent_dirty = true;
            }
        }
        dbus_error_free(&err);
    }
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

static bool send_register_player(bool reg)
{
    if (!g_conn) return false;
    DBusMessage * msg = dbus_message_new_method_call("org.bluez", AVRCP_ADAPTER,
                                                      "org.bluez.Media1",
                                                      reg ? "RegisterPlayer" : "UnregisterPlayer");
    if (!msg) return false;
    const char * path = AVRCP_OBJECT_PATH;
    DBusMessageIter iter;
    dbus_message_iter_init_append(msg, &iter);
    if (!dbus_message_iter_append_basic(&iter, DBUS_TYPE_OBJECT_PATH, &path)) {
        dbus_message_unref(msg);
        return false;
    }
    if (reg) {
        DBusMessageIter dict;
        if (!dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "{sv}", &dict)) {
            dbus_message_unref(msg);
            return false;
        }
        static const char * const caps[] = {
            "CanPlay", "CanPause", "CanControl", "CanGoNext", "CanGoPrevious"
        };
        for (size_t i = 0; i < sizeof(caps) / sizeof(caps[0]); i++)
            append_dict_bool(&dict, caps[i], TRUE);
        local_snapshot_t s;
        local_copy(&s);
        append_dict_string(&dict, "Identity", "Shelf");
        append_dict_string(&dict, "PlaybackStatus", playback_status_string(&s));
        append_metadata_entry(&dict, &s);
        append_position_entry(&dict, &s);
        if (!dbus_message_iter_close_container(&iter, &dict)) {
            dbus_message_unref(msg);
            return false;
        }
    }
    DBusError err;
    dbus_error_init(&err);
    DBusMessage * reply = dbus_connection_send_with_reply_and_block(g_conn, msg,
                                                                     reg ? 1200 : 500, &err);
    dbus_message_unref(msg);
    bool ok = reply != NULL;
    if (!reply) {
        shelf_log("bt avrcp: %s failed: %s", reg ? "RegisterPlayer" : "UnregisterPlayer",
                  err.message ? err.message : "timeout");
    } else {
        dbus_message_unref(reply);
    }
    dbus_error_free(&err);
    return ok;
}

static bool bus_setup(void)
{
    static bool s_fail_logged = false;
    DBusError err;
    dbus_error_init(&err);
    g_conn = dbus_bus_get_private(DBUS_BUS_SYSTEM, &err);
    if (!g_conn) {
        if (!s_fail_logged) {
            shelf_log("bt avrcp: cannot connect system bus: %s",
                      err.message ? err.message : "unknown");
            s_fail_logged = true;
        }
        dbus_error_free(&err);
        return false;
    }
    s_fail_logged = false;
    dbus_error_free(&err);
    dbus_connection_set_exit_on_disconnect(g_conn, FALSE);
    dbus_bus_request_name(g_conn, AVRCP_BUS_NAME, DBUS_NAME_FLAG_DO_NOT_QUEUE, &err);
    if (dbus_error_is_set(&err)) {
        shelf_log("bt avrcp: request name %s: %s", AVRCP_BUS_NAME, err.message);
        dbus_error_free(&err);
    }
    if (!dbus_connection_register_object_path(g_conn, AVRCP_OBJECT_PATH,
                                              &g_mpris_vtable, NULL)) {
        shelf_log("bt avrcp: register object path failed");
        dbus_connection_close(g_conn);
        dbus_connection_unref(g_conn);
        g_conn = NULL;
        return false;
    }
    if (!dbus_connection_register_object_path(g_conn, BT_AGENT_PATH,
                                              &g_agent_vtable, NULL)) {
        shelf_log("bt agent: register object path failed");
    }
    dbus_bus_add_match(g_conn, "type='signal',sender='org.bluez',"
                               "interface='org.freedesktop.DBus.ObjectManager',member='InterfacesAdded'",
                       &err);
    if (dbus_error_is_set(&err)) dbus_error_free(&err);
    dbus_bus_add_match(g_conn, "type='signal',sender='org.freedesktop.DBus',"
                               "interface='org.freedesktop.DBus',member='NameOwnerChanged',arg0='org.bluez'",
                       &err);
    if (dbus_error_is_set(&err)) dbus_error_free(&err);
    dbus_connection_add_filter(g_conn, bus_filter, NULL, NULL);
    g_registered = false;
    g_register_dirty = true;
    g_last_register_try = 0;
    __atomic_store_n(&g_agent_registered, 0, __ATOMIC_RELAXED);
    g_agent_dirty = true;
    g_last_agent_try = 0;
    shelf_log("bt avrcp: system bus connected");
    return true;
}

static void bus_teardown(bool was_connected)
{
    if (g_conn) {
        if (was_connected) dbus_connection_close(g_conn);
        dbus_connection_unref(g_conn);
        g_conn = NULL;
    }
    g_registered = false;
    g_register_dirty = true;
    __atomic_store_n(&g_agent_registered, 0, __ATOMIC_RELAXED);
    g_agent_dirty = true;
}

static bool send_local_properties_changed(const local_snapshot_t * s, bool status_changed,
                                          bool meta_changed, bool pos_changed)
{
    if (!g_conn || (!status_changed && !meta_changed && !pos_changed)) return true;
    DBusMessage * sig = dbus_message_new_signal(AVRCP_OBJECT_PATH,
                                                 "org.freedesktop.DBus.Properties",
                                                 "PropertiesChanged");
    if (!sig) return false;
    DBusMessageIter iter, dict, invalid;
    dbus_message_iter_init_append(sig, &iter);
    const char * iface = "org.mpris.MediaPlayer2.Player";
    dbus_message_iter_append_basic(&iter, DBUS_TYPE_STRING, &iface);
    dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "{sv}", &dict);
    if (status_changed) append_dict_string(&dict, "PlaybackStatus", playback_status_string(s));
    if (meta_changed) append_metadata_entry(&dict, s);
    if (pos_changed) append_position_entry(&dict, s);
    dbus_message_iter_close_container(&iter, &dict);
    dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "s", &invalid);
    dbus_message_iter_close_container(&iter, &invalid);
    bool ok = dbus_connection_send(g_conn, sig, NULL);
    dbus_message_unref(sig);
    return ok;
}

/* ------------------------------------------------- remote poll helpers */

static bool call_method(DBusConnection * c, const char * path, const char * iface,
                        const char * method, DBusMessage ** reply, DBusError * err)
{
    *reply = NULL;
    DBusMessage * call = dbus_message_new_method_call("org.bluez", path, iface, method);
    if (!call) return false;
    *reply = dbus_connection_send_with_reply_and_block(c, call, 1000, err);
    dbus_message_unref(call);
    return *reply != NULL;
}

static void parse_player_props(DBusMessage * reply, shelf_bt_remote_t * out,
                               uint16_t * obex_port, uint8_t handle[7], bool * has_handle)
{
    memset(out, 0, sizeof(*out));
    out->available = true;
    *obex_port = 0;
    *has_handle = false;
    memset(handle, 0, 7);
    DBusMessageIter it, dict;
    if (!dbus_message_iter_init(reply, &it) ||
        dbus_message_iter_get_arg_type(&it) != DBUS_TYPE_ARRAY)
        return;
    dbus_message_iter_recurse(&it, &dict);
    while (dbus_message_iter_get_arg_type(&dict) == DBUS_TYPE_DICT_ENTRY) {
        DBusMessageIter entry, val;
        const char * key = NULL;
        dbus_message_iter_recurse(&dict, &entry);
        if (dbus_message_iter_get_arg_type(&entry) != DBUS_TYPE_STRING) {
            dbus_message_iter_next(&dict);
            continue;
        }
        dbus_message_iter_get_basic(&entry, &key);
        if (!dbus_message_iter_next(&entry) ||
            dbus_message_iter_get_arg_type(&entry) != DBUS_TYPE_VARIANT) {
            dbus_message_iter_next(&dict);
            continue;
        }
        dbus_message_iter_recurse(&entry, &val);
        int vtype = dbus_message_iter_get_arg_type(&val);
        if (key && strcmp(key, "Status") == 0 && vtype == DBUS_TYPE_STRING) {
            const char * st = "";
            dbus_message_iter_get_basic(&val, &st);
            copy_str(out->status, sizeof(out->status), st);
            for (char * p = out->status; *p; p++)
                *p = (char) tolower((unsigned char) *p);
        } else if (key && strcmp(key, "Position") == 0) {
            if (vtype == DBUS_TYPE_UINT32) {
                dbus_uint32_t v = 0;
                dbus_message_iter_get_basic(&val, &v);
                out->position_ms = v;
            } else if (vtype == DBUS_TYPE_INT32) {
                dbus_int32_t v = 0;
                dbus_message_iter_get_basic(&val, &v);
                out->position_ms = v > 0 ? (uint32_t) v : 0;
            }
        } else if (key && strcmp(key, "ObexPort") == 0) {
            if (vtype == DBUS_TYPE_UINT16) {
                dbus_uint16_t v = 0;
                dbus_message_iter_get_basic(&val, &v);
                *obex_port = v;
            } else if (vtype == DBUS_TYPE_UINT32 || vtype == DBUS_TYPE_INT32) {
                dbus_uint32_t v = 0;
                dbus_message_iter_get_basic(&val, &v);
                *obex_port = (uint16_t) v;
            }
        } else if (key && strcmp(key, "Track") == 0 && vtype == DBUS_TYPE_ARRAY) {
            DBusMessageIter track;
            dbus_message_iter_recurse(&val, &track);
            while (dbus_message_iter_get_arg_type(&track) == DBUS_TYPE_DICT_ENTRY) {
                DBusMessageIter te, tv;
                const char * tkey = NULL;
                dbus_message_iter_recurse(&track, &te);
                if (dbus_message_iter_get_arg_type(&te) == DBUS_TYPE_STRING) {
                    dbus_message_iter_get_basic(&te, &tkey);
                    if (dbus_message_iter_next(&te) &&
                        dbus_message_iter_get_arg_type(&te) == DBUS_TYPE_VARIANT) {
                        dbus_message_iter_recurse(&te, &tv);
                        int ttype = dbus_message_iter_get_arg_type(&tv);
                        if (tkey && strcmp(tkey, "Title") == 0 &&
                            (ttype == DBUS_TYPE_STRING || ttype == DBUS_TYPE_OBJECT_PATH)) {
                            const char * v = "";
                            dbus_message_iter_get_basic(&tv, &v);
                            copy_str(out->title, sizeof(out->title), v);
                        } else if (tkey && strcmp(tkey, "Artist") == 0) {
                            if (ttype == DBUS_TYPE_STRING) {
                                const char * v = "";
                                dbus_message_iter_get_basic(&tv, &v);
                                copy_str(out->artist, sizeof(out->artist), v);
                            } else if (ttype == DBUS_TYPE_ARRAY) {
                                DBusMessageIter arr;
                                dbus_message_iter_recurse(&tv, &arr);
                                size_t pos = 0;
                                while (dbus_message_iter_get_arg_type(&arr) == DBUS_TYPE_STRING) {
                                    const char * v = "";
                                    dbus_message_iter_get_basic(&arr, &v);
                                    if (pos > 0 && pos + 2 < sizeof(out->artist)) {
                                        out->artist[pos++] = ',';
                                        out->artist[pos++] = ' ';
                                    }
                                    size_t vl = strlen(v);
                                    if (pos + vl >= sizeof(out->artist)) vl = sizeof(out->artist) - 1 - pos;
                                    memcpy(out->artist + pos, v, vl);
                                    pos += vl;
                                    out->artist[pos] = '\0';
                                    dbus_message_iter_next(&arr);
                                }
                            }
                        } else if (tkey && strcmp(tkey, "Album") == 0 &&
                                   (ttype == DBUS_TYPE_STRING || ttype == DBUS_TYPE_OBJECT_PATH)) {
                            const char * v = "";
                            dbus_message_iter_get_basic(&tv, &v);
                            copy_str(out->album, sizeof(out->album), v);
                        } else if (tkey && strcmp(tkey, "Duration") == 0) {
                            if (ttype == DBUS_TYPE_UINT32 || ttype == DBUS_TYPE_INT32) {
                                dbus_uint32_t v = 0;
                                dbus_message_iter_get_basic(&tv, &v);
                                out->duration_ms = v;
                            } else if (ttype == DBUS_TYPE_STRING) {
                                const char * v = "";
                                dbus_message_iter_get_basic(&tv, &v);
                                out->duration_ms = (uint32_t) strtoul(v, NULL, 10);
                            }
                        } else if (tkey && strcmp(tkey, "TrackNumber") == 0) {
                            if (ttype == DBUS_TYPE_UINT32 || ttype == DBUS_TYPE_INT32) {
                                dbus_uint32_t v = 0;
                                dbus_message_iter_get_basic(&tv, &v);
                                out->track_number = v;
                            }
                        } else if (tkey && strcmp(tkey, "ImgHandle") == 0) {
                            if (ttype == DBUS_TYPE_STRING) {
                                const char * v = "";
                                dbus_message_iter_get_basic(&tv, &v);
                                if (handle_from_string(v, strlen(v), handle)) *has_handle = true;
                            } else if (ttype == DBUS_TYPE_ARRAY) {
                                DBusMessageIter arr;
                                uint8_t raw[16];
                                size_t rn = 0;
                                dbus_message_iter_recurse(&tv, &arr);
                                while (dbus_message_iter_get_arg_type(&arr) == DBUS_TYPE_BYTE && rn < sizeof(raw)) {
                                    uint8_t b = 0;
                                    dbus_message_iter_get_basic(&arr, &b);
                                    raw[rn++] = b;
                                    dbus_message_iter_next(&arr);
                                }
                                if (rn >= 7) {
                                    handle_from_bytes(raw, rn, handle);
                                    *has_handle = true;
                                }
                            }
                        }
                    }
                }
                dbus_message_iter_next(&track);
            }
        }
        dbus_message_iter_next(&dict);
    }
    if (strcmp(out->status, "playing") != 0 && strcmp(out->status, "paused") != 0 &&
        strcmp(out->status, "stopped") != 0)
        copy_str(out->status, sizeof(out->status), "stopped");
}

static void parse_managed_objects(DBusMessage * reply, const char * segment,
                                  char * player_path, size_t player_cap)
{
    player_path[0] = '\0';
    char fallback[256] = "";
    DBusMessageIter it, arr, ifaces;
    if (!dbus_message_iter_init(reply, &it) ||
        dbus_message_iter_get_arg_type(&it) != DBUS_TYPE_ARRAY)
        return;
    dbus_message_iter_recurse(&it, &arr);
    while (dbus_message_iter_get_arg_type(&arr) == DBUS_TYPE_DICT_ENTRY) {
        DBusMessageIter entry, props;
        const char * path = NULL;
        dbus_message_iter_recurse(&arr, &entry);
        if (dbus_message_iter_get_arg_type(&entry) == DBUS_TYPE_OBJECT_PATH) {
            dbus_message_iter_get_basic(&entry, &path);
            if (dbus_message_iter_next(&entry) &&
                dbus_message_iter_get_arg_type(&entry) == DBUS_TYPE_ARRAY) {
                dbus_message_iter_recurse(&entry, &ifaces);
                bool in_device = path && path_has_segment(path, segment);
                while (dbus_message_iter_get_arg_type(&ifaces) == DBUS_TYPE_DICT_ENTRY) {
                    DBusMessageIter ientry;
                    const char * iname = NULL;
                    dbus_message_iter_recurse(&ifaces, &ientry);
                    if (dbus_message_iter_get_arg_type(&ientry) == DBUS_TYPE_STRING) {
                        dbus_message_iter_get_basic(&ientry, &iname);
                        if (dbus_message_iter_next(&ientry) &&
                            dbus_message_iter_get_arg_type(&ientry) == DBUS_TYPE_ARRAY) {
                            dbus_message_iter_recurse(&ientry, &props);
                            if (in_device && iname &&
                                strcmp(iname, "org.bluez.MediaPlayer1") == 0 && path &&
                                !fallback[0]) {
                                snprintf(fallback, sizeof(fallback), "%s", path);
                            }
                            if (in_device && iname &&
                                strcmp(iname, "org.bluez.MediaControl1") == 0) {
                                bool connected = false, saw_connected = false;
                                char ppath[256] = "";
                                while (dbus_message_iter_get_arg_type(&props) == DBUS_TYPE_DICT_ENTRY) {
                                    DBusMessageIter pe, pv;
                                    const char * pkey = NULL;
                                    dbus_message_iter_recurse(&props, &pe);
                                    if (dbus_message_iter_get_arg_type(&pe) == DBUS_TYPE_STRING) {
                                        dbus_message_iter_get_basic(&pe, &pkey);
                                        if (dbus_message_iter_next(&pe) &&
                                            dbus_message_iter_get_arg_type(&pe) == DBUS_TYPE_VARIANT) {
                                            dbus_message_iter_recurse(&pe, &pv);
                                            int ptype = dbus_message_iter_get_arg_type(&pv);
                                            if (pkey && strcmp(pkey, "Connected") == 0 &&
                                                ptype == DBUS_TYPE_BOOLEAN) {
                                                dbus_bool_t b = FALSE;
                                                dbus_message_iter_get_basic(&pv, &b);
                                                connected = b != FALSE;
                                                saw_connected = true;
                                            } else if (pkey && strcmp(pkey, "Player") == 0 &&
                                                       ptype == DBUS_TYPE_OBJECT_PATH) {
                                                const char * v = NULL;
                                                dbus_message_iter_get_basic(&pv, &v);
                                                if (v) copy_str(ppath, sizeof(ppath), v);
                                            }
                                        }
                                    }
                                    dbus_message_iter_next(&props);
                                }
                                if (ppath[0] && strcmp(ppath, "/") != 0 &&
                                    (!saw_connected || connected) && !player_path[0])
                                    copy_str(player_path, player_cap, ppath);
                            }
                        }
                    }
                    dbus_message_iter_next(&ifaces);
                }
            }
        }
        dbus_message_iter_next(&arr);
    }
    if (!player_path[0] && fallback[0]) copy_str(player_path, player_cap, fallback);
}

static void clear_remote_file(char * art_file, size_t cap)
{
    if (art_file && art_file[0]) {
        unlink(art_file);
        art_file[0] = '\0';
    }
    (void) cap;
}

typedef struct {
    bool valid;
    bool title_tentative;
    char title[128];
    char artist[96];
    char album[96];
    uint32_t duration_ms;
    uint32_t track_number;
    bool has_handle;
    uint8_t handle[7];
    uint32_t last_pos_ms;
    char lyric[192];
    bool lyrics_active;
} bt_track_latch_t;

static bt_track_latch_t g_track_latch;

static bool bt_starts_with_ci(const char * s, const char * prefix)
{
    size_t n = strlen(prefix);
    return strncasecmp(s, prefix, n) == 0;
}

static bool bt_is_credit_line(const char * s)
{
    if (!s) return false;
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
    if (!*s) return false;
    /* Strip leading bracketed tag if any, e.g. "[作词：xxx]" */
    if (*s == '[' || *s == '(') s++;
    while (*s == ' ' || *s == '\t') s++;

    static const char * const zh_credits[] = {
        "作词", "作詞", "作曲", "编曲", "編曲", "词曲", "詞曲",
        "制作人", "製作人", "混音", "母带", "母帶", "录音", "錄音",
        "出品", "发行", "發行", "监制", "監製", "统筹", "統籌",
        "策划", "策劃", "企划", "企劃", "和声", "和聲", "演唱",
        "原唱", "翻唱", "吉他", "贝斯", "貝斯", "弦乐", "弦樂",
        "音乐总监", "音樂總監", "词：", "词:", "詞：", "詞:",
        "曲：", "曲:", "OP：", "OP:", "SP：", "SP:",
        NULL
    };
    for (int i = 0; zh_credits[i]; i++) {
        size_t len = strlen(zh_credits[i]);
        if (strncmp(s, zh_credits[i], len) == 0) {
            const char * rest = s + len;
            /* Already ended with colon, or followed by colon / space / slash / dash */
            if (zh_credits[i][len - 1] == ':' ||
                (len >= 3 && memcmp(zh_credits[i] + len - 3, "：", 3) == 0))
                return true;
            while (*rest == ' ' || *rest == '\t') rest++;
            if (*rest == ':' || *rest == '/' || *rest == '-' || *rest == '\0' ||
                (strncmp(rest, "：", 3) == 0) || (strncmp(rest, "—", 3) == 0))
                return true;
            /* Also catch "作词 赵辰龙" with a space immediately after the keyword */
            if (s[len] == ' ' || s[len] == '\t') return true;
        }
    }

    static const char * const en_credits[] = {
        "lyricist:", "composer:", "arranger:", "producer:",
        "written by", "music by", "lyrics by", "vocal:", "mix:",
        "arranged by", "produced by", NULL
    };
    for (int i = 0; en_credits[i]; i++) {
        if (bt_starts_with_ci(s, en_credits[i])) return true;
    }
    return false;
}

static bool bt_try_split_artist_title(const char * raw_artist,
                                      char * out_title, size_t tcap,
                                      char * out_artist, size_t acap)
{
    if (!raw_artist || !raw_artist[0]) return false;
    const char * sep = strstr(raw_artist, " - ");
    if (!sep || sep == raw_artist) return false;
    const char * right = sep + 3;
    while (*right == ' ') right++;
    if (!*right) return false;

    size_t llen = (size_t) (sep - raw_artist);
    while (llen > 0 && raw_artist[llen - 1] == ' ') llen--;
    if (llen == 0) return false;
    if (llen >= tcap) llen = tcap - 1;
    memcpy(out_title, raw_artist, llen);
    out_title[llen] = '\0';
    if (bt_is_credit_line(out_title)) return false;

    copy_str(out_artist, acap, right);
    return true;
}

static void bt_latch_apply(shelf_bt_remote_t * next, bool has_handle, const uint8_t handle[7])
{
    if (!next || !next->available || !next->title[0]) return;

    bool same_track = false;
    if (g_track_latch.valid) {
        bool same_artist = strcmp(next->artist, g_track_latch.artist) == 0 ||
                           (g_track_latch.artist[0] && strstr(next->artist, g_track_latch.artist) != NULL) ||
                           (next->artist[0] && strstr(g_track_latch.artist, next->artist) != NULL);
        bool same_album = strcmp(next->album, g_track_latch.album) == 0;
        bool same_dur = next->duration_ms > 0 && next->duration_ms == g_track_latch.duration_ms;
        bool same_tno = next->track_number == 0 || g_track_latch.track_number == 0 ||
                        next->track_number == g_track_latch.track_number;
        bool same_img = !has_handle || !g_track_latch.has_handle ||
                        memcmp(handle, g_track_latch.handle, 7) == 0;
        bool restarted = g_track_latch.last_pos_ms >= 5000 && next->position_ms <= 3000;
        if (same_artist && same_album && same_dur && same_tno && same_img && !restarted)
            same_track = true;
    }

    bool title_is_credit = bt_is_credit_line(next->title);

    if (same_track) {
        g_track_latch.last_pos_ms = next->position_ms;
        /* If we started with a tentative title (because first packet was a credit
         * line or mid-song lyric), promote a clean title as soon as we see one. */
        if (g_track_latch.title_tentative) {
            char sp_t[128], sp_a[96];
            if (bt_try_split_artist_title(next->artist, sp_t, sizeof(sp_t), sp_a, sizeof(sp_a))) {
                copy_str(g_track_latch.title, sizeof(g_track_latch.title), sp_t);
                copy_str(g_track_latch.artist, sizeof(g_track_latch.artist), sp_a);
                g_track_latch.title_tentative = false;
            } else if (!title_is_credit && next->position_ms < 2500 &&
                       strcmp(next->title, g_track_latch.title) != 0) {
                copy_str(g_track_latch.title, sizeof(g_track_latch.title), next->title);
                g_track_latch.title_tentative = false;
            }
        }
        if (strcmp(next->title, g_track_latch.title) != 0) {
            /* Phone pushed a Bluetooth lyric line via AVRCP Track.Title:
             * keep the real song title latched and expose non-credit lines as lyric. */
            if (!title_is_credit) {
                g_track_latch.lyrics_active = true;
                copy_str(g_track_latch.lyric, sizeof(g_track_latch.lyric), next->title);
            }
            copy_str(next->title, sizeof(next->title), g_track_latch.title);
        }
        if (g_track_latch.lyrics_active && g_track_latch.lyric[0])
            copy_str(next->lyric, sizeof(next->lyric), g_track_latch.lyric);
        /* Keep latched clean artist if phone appended "Title - Artist" during lyric push */
        if (g_track_latch.artist[0] && strlen(next->artist) > strlen(g_track_latch.artist) &&
            strstr(next->artist, g_track_latch.artist) != NULL)
            copy_str(next->artist, sizeof(next->artist), g_track_latch.artist);
    } else {
        memset(&g_track_latch, 0, sizeof(g_track_latch));
        g_track_latch.valid = true;
        copy_str(g_track_latch.artist, sizeof(g_track_latch.artist), next->artist);
        copy_str(g_track_latch.album, sizeof(g_track_latch.album), next->album);
        g_track_latch.duration_ms = next->duration_ms;
        g_track_latch.track_number = next->track_number;
        g_track_latch.has_handle = has_handle;
        if (has_handle) memcpy(g_track_latch.handle, handle, 7);
        g_track_latch.last_pos_ms = next->position_ms;

        bool mid_song = next->position_ms >= 3500;
        if (title_is_credit || mid_song) {
            char sp_t[128], sp_a[96];
            if (bt_try_split_artist_title(next->artist, sp_t, sizeof(sp_t), sp_a, sizeof(sp_a))) {
                copy_str(g_track_latch.title, sizeof(g_track_latch.title), sp_t);
                copy_str(g_track_latch.artist, sizeof(g_track_latch.artist), sp_a);
                copy_str(next->artist, sizeof(next->artist), sp_a);
                g_track_latch.title_tentative = false;
            } else if (next->album[0] && !bt_is_credit_line(next->album)) {
                copy_str(g_track_latch.title, sizeof(g_track_latch.title), next->album);
                g_track_latch.title_tentative = true;
            } else {
                copy_str(g_track_latch.title, sizeof(g_track_latch.title), "蓝牙音频");
                g_track_latch.title_tentative = true;
            }
            /* Only expose non-credit mid-song text as lyric; never push "作词：..." */
            if (!title_is_credit && strcmp(next->title, g_track_latch.title) != 0) {
                g_track_latch.lyrics_active = true;
                copy_str(g_track_latch.lyric, sizeof(g_track_latch.lyric), next->title);
                copy_str(next->lyric, sizeof(next->lyric), g_track_latch.lyric);
            }
            copy_str(next->title, sizeof(next->title), g_track_latch.title);
        } else {
            copy_str(g_track_latch.title, sizeof(g_track_latch.title), next->title);
            g_track_latch.title_tentative = false;
        }
    }
}

static void poll_remote(DBusConnection * c, uint64_t now, char * th_target,
                        char * th_path, uint64_t * last_poll, uint16_t * th_psm,
                        uint8_t th_handle[7], bool * th_attempted,
                        char * th_art_file, unsigned * art_seq, unsigned * poll_count)
{
    char target[18];
    get_target_mac(target, sizeof(target));
    if (target[0] == '\0') {
        if (th_target[0]) {
            th_target[0] = '\0';
            th_path[0] = '\0';
            *th_attempted = false;
            memset(&g_track_latch, 0, sizeof(g_track_latch));
            clear_remote_file(th_art_file, 256);
            shelf_bt_remote_t empty;
            memset(&empty, 0, sizeof(empty));
            set_remote_state(&empty);
        }
        return;
    }
    if (strcasecmp(target, th_target) != 0) {
        copy_str(th_target, 18, target);
        th_path[0] = '\0';
        *th_attempted = false;
        memset(&g_track_latch, 0, sizeof(g_track_latch));
        clear_remote_file(th_art_file, 256);
        shelf_bt_remote_t empty;
        memset(&empty, 0, sizeof(empty));
        set_remote_state(&empty);
    }

    (*poll_count)++;
    if (th_path[0] == '\0' || (*poll_count % 8) == 0) {
        DBusMessage * reply = NULL;
        DBusError err;
        dbus_error_init(&err);
        if (call_method(c, "/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects",
                        &reply, &err)) {
            char segment[32];
            mac_device_segment(target, segment, sizeof(segment));
            parse_managed_objects(reply, segment, th_path, 256);
            dbus_message_unref(reply);
        }
        dbus_error_free(&err);
        if (!th_path[0]) {
            char guess[128];
            char seg[32];
            snprintf(guess, sizeof(guess), "/org/bluez/hci0/%s/player0",
                     (mac_device_segment(target, seg, sizeof(seg)), seg));
            copy_str(th_path, 256, guess);
        }
    }

    shelf_bt_remote_t next;
    memset(&next, 0, sizeof(next));
    next.available = false;
    uint16_t obex_port = 0;
    uint8_t handle[7];
    bool has_handle = false;
    if (th_path[0]) {
        DBusMessage * reply = NULL;
        DBusError err;
        dbus_error_init(&err);
        DBusMessage * call = dbus_message_new_method_call("org.bluez", th_path,
                                                           "org.freedesktop.DBus.Properties",
                                                           "GetAll");
        const char * iface = "org.bluez.MediaPlayer1";
        if (call) {
            dbus_message_append_args(call, DBUS_TYPE_STRING, &iface, DBUS_TYPE_INVALID);
            reply = dbus_connection_send_with_reply_and_block(c, call, 800, &err);
            dbus_message_unref(call);
        }
        if (reply) {
            parse_player_props(reply, &next, &obex_port, handle, &has_handle);
            dbus_message_unref(reply);
        } else {
            th_path[0] = '\0'; /* rediscover next poll */
            dbus_error_free(&err);
        }
    }
    if (!next.available) {
        if (*th_attempted) {
            *th_attempted = false;
            clear_remote_file(th_art_file, 256);
        }
        memset(&g_track_latch, 0, sizeof(g_track_latch));
        set_remote_state(&next);
        return;
    }

    bt_latch_apply(&next, has_handle, handle);

    *th_psm = obex_port;
    {
        char diag[512];
        snprintf(diag, sizeof(diag), "%s|%s|%d|%u|%s|%d",
                 target, th_path, has_handle ? 1 : 0, obex_port,
                 next.title, next.available ? 1 : 0);
        if (strcmp(diag, g_remote_diag_key) != 0) {
            snprintf(g_remote_diag_key, sizeof(g_remote_diag_key), "%s", diag);
            shelf_log("bt avrcp: remote target=%s player=%s available=%d "
                      "handle=%d obex=%u title=%s",
                      target, th_path, next.available ? 1 : 0,
                      has_handle ? 1 : 0, obex_port,
                      next.title[0] ? next.title : "(none)");
        }
    }
    if (has_handle && obex_port != 0) {
        if (!*th_attempted || memcmp(handle, th_handle, 7) != 0) {
            memcpy(th_handle, handle, 7);
            *th_attempted = true;
            uint8_t * img = NULL;
            size_t img_len = 0;
            if (fetch_cover_obex(target, obex_port, handle, &img, &img_len)) {
                bool jpeg = img_len >= 3 && img[0] == 0xFF && img[1] == 0xD8;
                bool png = img_len >= 4 && img[0] == 0x89 && img[1] == 'P' &&
                           img[2] == 'N' && img[3] == 'G';
                if (jpeg || png) {
                    clear_remote_file(th_art_file, 256);
                    unsigned id = ++(*art_seq);
                    char path[128], tmp[132];
                    snprintf(path, sizeof(path), "/tmp/shelf-bt-dac-art-%u.%s", id,
                             jpeg ? "jpg" : "png");
                    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
                    FILE * f = fopen(tmp, "wb");
                    if (f) {
                        bool ok = fwrite(img, 1, img_len, f) == img_len;
                        if (fclose(f) != 0) ok = false;
                        if (ok && rename(tmp, path) == 0) {
                            copy_str(th_art_file, 256, path);
                            copy_str(next.art_path, sizeof(next.art_path), path);
                            shelf_log("bt avrcp: received phone cover (%zu bytes)", img_len);
                        } else {
                            unlink(tmp);
                        }
                    }
                }
                free(img);
            } else {
                shelf_log("bt avrcp: phone cover download failed");
            }
        } else if (th_art_file[0]) {
            copy_str(next.art_path, sizeof(next.art_path), th_art_file);
        }
    } else {
        if (*th_attempted) {
            *th_attempted = false;
            clear_remote_file(th_art_file, 256);
        }
    }
    set_remote_state(&next);
    (void) now;
    (void) last_poll;
}

/* ------------------------------------------------- phone commands */

static pthread_mutex_t g_cmd_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_cmd_q[8];
static int g_cmd_head, g_cmd_count;

void shelf_bt_avrcp_control_phone(int direction)
{
    if (direction < -1) direction = -1;
    if (direction > 3) direction = 3;
    pthread_mutex_lock(&g_cmd_mu);
    if (g_cmd_count < 8) {
        g_cmd_q[(g_cmd_head + g_cmd_count) % 8] = direction;
        g_cmd_count++;
    }
    pthread_mutex_unlock(&g_cmd_mu);
}

static bool take_phone_cmd(int * dir)
{
    pthread_mutex_lock(&g_cmd_mu);
    if (g_cmd_count <= 0) {
        pthread_mutex_unlock(&g_cmd_mu);
        return false;
    }
    *dir = g_cmd_q[g_cmd_head];
    g_cmd_head = (g_cmd_head + 1) % 8;
    g_cmd_count--;
    pthread_mutex_unlock(&g_cmd_mu);
    return true;
}

static void process_phone_command(DBusConnection * c, const char * target, int dir,
                                  char * th_path, size_t th_path_cap)
{
    if (!target[0]) return;
    if (!th_path[0]) {
        DBusMessage * reply = NULL;
        DBusError err;
        dbus_error_init(&err);
        if (call_method(c, "/", "org.freedesktop.DBus.ObjectManager",
                        "GetManagedObjects", &reply, &err)) {
            char seg[32];
            mac_device_segment(target, seg, sizeof(seg));
            parse_managed_objects(reply, seg, th_path, th_path_cap);
            dbus_message_unref(reply);
        }
        dbus_error_free(&err);
    }
    if (!th_path[0]) return;
    shelf_bt_remote_t rem;
    shelf_bt_avrcp_get_remote(&rem);
    const char * method;
    if (dir == 2) method = "Pause";
    else if (dir == 3) method = "Play";
    else if (dir > 0) method = "Next";
    else if (dir < 0) method = "Previous";
    else method = strcmp(rem.status, "playing") == 0 ? "Pause" : "Play";
    DBusMessage * call = dbus_message_new_method_call("org.bluez", th_path,
                                                       "org.bluez.MediaPlayer1", method);
    if (!call) return;
    DBusError err;
    dbus_error_init(&err);
    DBusMessage * reply = dbus_connection_send_with_reply_and_block(c, call, 1200, &err);
    dbus_message_unref(call);
    if (!reply) {
        shelf_log("bt avrcp: phone %s failed: %s", method,
                  err.message ? err.message : "timeout");
        th_path[0] = '\0';
    } else {
        dbus_message_unref(reply);
    }
    dbus_error_free(&err);
}

/* ------------------------------------------------------ worker loop */

enum {
    TASK_LOCAL_MS = 300,
    TASK_REMOTE_MS = 700,
    TASK_REGISTER_MS = 900,
    TASK_DISPATCH_MS = 80,
};

static void * avrcp_thread_main(void * arg)
{
    (void) arg;
    char th_target[18] = "";
    char th_path[256] = "";
    uint16_t th_psm = 0;
    uint8_t th_handle[7] = {0};
    bool th_attempted = false;
    char th_art_file[256] = "";
    unsigned art_seq = 0;
    unsigned poll_count = 0;
    uint64_t last_local = 0, last_remote = 0, last_reg = 0;
    local_snapshot_t last_emit;
    memset(&last_emit, 0, sizeof(last_emit));
    bool have_emit = false;
    uint64_t last_emit_ms = 0;
    bool last_emit_playing = false;

    for (;;) {
        if (!g_conn) {
            if (!bus_setup()) {
                usleep(2000000);
                continue;
            }
            have_emit = false;
        }
        uint64_t now = mono_ms();

        /* Phone transport commands are rare; poll the queue each loop. */
        int dir = 0;
        while (take_phone_cmd(&dir)) {
            char tgt[18];
            get_target_mac(tgt, sizeof(tgt));
            if (tgt[0]) process_phone_command(g_conn, tgt, dir, th_path, sizeof(th_path));
            if (g_conn == NULL) break;
        }
        if (!g_conn) continue;

        if (now - last_local >= TASK_LOCAL_MS) {
            last_local = now;
            local_update();
            local_snapshot_t cur;
            local_copy(&cur);
            bool status_changed = !have_emit ||
                (last_emit.playing != cur.playing) ||
                (last_emit.has_track != cur.has_track);
            bool meta_changed = !have_emit ||
                strcmp(last_emit.title, cur.title) != 0 ||
                strcmp(last_emit.artist, cur.artist) != 0 ||
                strcmp(last_emit.album, cur.album) != 0 ||
                strcmp(last_emit.art_url, cur.art_url) != 0 ||
                last_emit.track_no != cur.track_no ||
                last_emit.duration_ms != cur.duration_ms;
            uint32_t expected = last_emit.position_ms;
            if (last_emit_playing && now > last_emit_ms) {
                uint64_t delta = now - last_emit_ms;
                if (delta > 3600000ull) delta = 3600000ull;
                uint64_t exp64 = (uint64_t) expected + delta;
                expected = exp64 > 0xFFFFFFFFull ? 0xFFFFFFFFu : (uint32_t) exp64;
            }
            int64_t diff = (int64_t) cur.position_ms - (int64_t) expected;
            if (diff < 0) diff = -diff;
            bool seek = have_emit && diff > 2000;
            bool pos_changed = seek || ((status_changed || meta_changed) && have_emit);
            if (have_emit && (status_changed || meta_changed || pos_changed) && g_registered) {
                send_local_properties_changed(&cur, status_changed, meta_changed, pos_changed);
            }
            last_emit = cur;
            last_emit_ms = now;
            last_emit_playing = cur.playing;
            have_emit = true;
        }

        if ((g_agent_dirty || !shelf_bt_dbus_agent_registered()) &&
            now - g_last_agent_try >= TASK_REGISTER_MS) {
            g_last_agent_try = now;
            (void) register_bt_agent();
        }
        bool hci = access("/sys/class/bluetooth/hci0", F_OK) == 0;
        if (!hci) {
            if (g_registered || g_register_dirty) {
                g_registered = false;
                g_register_dirty = true;
            }
        } else if (!g_registered && now - last_reg >= TASK_REGISTER_MS) {
            last_reg = now;
            if (send_register_player(true)) {
                g_registered = true;
                g_register_dirty = false;
                shelf_log("bt avrcp: MPRIS player registered");
            } else {
                g_registered = false;
            }
        } else if (g_registered && g_register_dirty) {
            g_register_dirty = false;
            if (!send_register_player(true)) g_registered = false;
        }
        if (!g_conn) continue;

        if (now - last_remote >= TASK_REMOTE_MS) {
            last_remote = now;
            poll_remote(g_conn, now, th_target, th_path, &last_remote, &th_psm,
                        th_handle, &th_attempted, th_art_file, &art_seq, &poll_count);
        }
        if (!dbus_connection_read_write_dispatch(g_conn, TASK_DISPATCH_MS)) {
            shelf_log("bt avrcp: system bus disconnected, reconnecting");
            bus_teardown(true);
            usleep(300000);
        }
    }
    return NULL;
}

void shelf_bt_avrcp_init(void)
{
    static bool started;
    if (started) return;
    started = true;
    dbus_threads_init_default();
    pthread_t th;
    if (pthread_create(&th, NULL, avrcp_thread_main, NULL) == 0) pthread_detach(th);
}

static bool vmac_valid(const char * s)
{
    if (!s || strlen(s) != 17) return false;
    for (int i = 0; i < 17; i++) {
        if (i % 3 == 2) {
            if (s[i] != ':') return false;
        } else if (!isxdigit((unsigned char) s[i])) {
            return false;
        }
    }
    return true;
}

static void scan_parse_device_props(DBusMessageIter * props, const char * path,
                                    bool include_le_unpaired,
                                    shelf_bt_scan_cb_t cb, void * user)
{
    char mac[18] = "";
    char name[96] = "";
    char alias[96] = "";
    bool paired = false;
    bool connected = false;
    bool has_class = false;
    int rssi = -127;
    while (dbus_message_iter_get_arg_type(props) == DBUS_TYPE_DICT_ENTRY) {
        DBusMessageIter pe, pv;
        const char * key = NULL;
        dbus_message_iter_recurse(props, &pe);
        if (dbus_message_iter_get_arg_type(&pe) == DBUS_TYPE_STRING) {
            dbus_message_iter_get_basic(&pe, &key);
            if (dbus_message_iter_next(&pe) &&
                dbus_message_iter_get_arg_type(&pe) == DBUS_TYPE_VARIANT) {
                dbus_message_iter_recurse(&pe, &pv);
                int type = dbus_message_iter_get_arg_type(&pv);
                if (key && strcmp(key, "Address") == 0 && type == DBUS_TYPE_STRING) {
                    const char * v = "";
                    dbus_message_iter_get_basic(&pv, &v);
                    copy_str(mac, sizeof(mac), v);
                } else if (key && strcmp(key, "Name") == 0 && type == DBUS_TYPE_STRING) {
                    const char * v = "";
                    dbus_message_iter_get_basic(&pv, &v);
                    copy_str(name, sizeof(name), v);
                } else if (key && strcmp(key, "Alias") == 0 && type == DBUS_TYPE_STRING) {
                    const char * v = "";
                    dbus_message_iter_get_basic(&pv, &v);
                    copy_str(alias, sizeof(alias), v);
                } else if (key && strcmp(key, "Paired") == 0 && type == DBUS_TYPE_BOOLEAN) {
                    dbus_bool_t b = FALSE;
                    dbus_message_iter_get_basic(&pv, &b);
                    paired = b != FALSE;
                } else if (key && strcmp(key, "Connected") == 0 && type == DBUS_TYPE_BOOLEAN) {
                    dbus_bool_t b = FALSE;
                    dbus_message_iter_get_basic(&pv, &b);
                    connected = b != FALSE;
                } else if (key && strcmp(key, "Class") == 0 && type == DBUS_TYPE_UINT32) {
                    dbus_uint32_t cls = 0;
                    dbus_message_iter_get_basic(&pv, &cls);
                    if (cls != 0) has_class = true;
                } else if (key && strcmp(key, "RSSI") == 0 && type == DBUS_TYPE_INT16) {
                    dbus_int16_t v = 0;
                    dbus_message_iter_get_basic(&pv, &v);
                    rssi = v;
                }
            }
        }
        dbus_message_iter_next(props);
    }
    if (!vmac_valid(mac) && path) {
        const char * seg = strstr(path, "/dev_");
        if (seg && strlen(seg) >= 22) {
            char tmp[18];
            for (int i = 0; i < 12; i++) {
                if (!isxdigit((unsigned char) seg[5 + i + i / 2])) return;
            }
            snprintf(tmp, sizeof(tmp), "%.2s:%.2s:%.2s:%.2s:%.2s:%.2s",
                     seg + 5, seg + 8, seg + 11, seg + 14, seg + 17, seg + 20);
            for (char * p = tmp; *p; p++)
                *p = (char) toupper((unsigned char) *p);
            copy_str(mac, sizeof(mac), tmp);
        }
    }
    if (!vmac_valid(mac)) return;
    /* LE-only advertisements of dual-mode headsets carry no Classic CoD Class
     * and cannot carry A2DP; hide them unless already paired or connected. */
    if (!include_le_unpaired && !paired && !connected && !has_class) return;
    const char * shown = alias[0] ? alias : name;
    if (shown[0] && strcasecmp(shown, mac) == 0) shown = "";
    cb(mac, shown, paired, connected, rssi, user);
}

static void scan_parse_managed(DBusMessage * reply, bool include_le_unpaired,
                               shelf_bt_scan_cb_t cb, void * user)
{
    DBusMessageIter it, arr;
    if (!dbus_message_iter_init(reply, &it) ||
        dbus_message_iter_get_arg_type(&it) != DBUS_TYPE_ARRAY)
        return;
    dbus_message_iter_recurse(&it, &arr);
    while (dbus_message_iter_get_arg_type(&arr) == DBUS_TYPE_DICT_ENTRY) {
        DBusMessageIter entry, ifaces;
        const char * path = NULL;
        dbus_message_iter_recurse(&arr, &entry);
        if (dbus_message_iter_get_arg_type(&entry) == DBUS_TYPE_OBJECT_PATH) {
            dbus_message_iter_get_basic(&entry, &path);
            if (dbus_message_iter_next(&entry) &&
                dbus_message_iter_get_arg_type(&entry) == DBUS_TYPE_ARRAY) {
                dbus_message_iter_recurse(&entry, &ifaces);
                while (dbus_message_iter_get_arg_type(&ifaces) == DBUS_TYPE_DICT_ENTRY) {
                    DBusMessageIter ientry, props;
                    const char * iname = NULL;
                    dbus_message_iter_recurse(&ifaces, &ientry);
                    if (dbus_message_iter_get_arg_type(&ientry) == DBUS_TYPE_STRING) {
                        dbus_message_iter_get_basic(&ientry, &iname);
                        if (iname && strcmp(iname, "org.bluez.Device1") == 0 &&
                            dbus_message_iter_next(&ientry) &&
                            dbus_message_iter_get_arg_type(&ientry) == DBUS_TYPE_ARRAY) {
                            dbus_message_iter_recurse(&ientry, &props);
                            scan_parse_device_props(&props, path, include_le_unpaired, cb, user);
                        }
                    }
                    dbus_message_iter_next(&ifaces);
                }
            }
        }
        dbus_message_iter_next(&arr);
    }
}

static DBusConnection * open_private_system_bus(void)
{
    dbus_threads_init_default();
    DBusError err;
    dbus_error_init(&err);
    DBusConnection * c = dbus_bus_get_private(DBUS_BUS_SYSTEM, &err);
    if (!c) {
        dbus_error_free(&err);
        return NULL;
    }
    dbus_connection_set_exit_on_disconnect(c, FALSE);
    return c;
}

static void close_private_system_bus(DBusConnection * c)
{
    if (!c) return;
    dbus_connection_close(c);
    dbus_connection_unref(c);
}

static void set_discovery_filter_bredr(DBusConnection * c, bool bredr_only)
{
    DBusMessage * call = dbus_message_new_method_call("org.bluez", AVRCP_ADAPTER,
                                                       "org.bluez.Adapter1",
                                                       "SetDiscoveryFilter");
    if (!call) return;
    DBusMessageIter iter, dict;
    dbus_message_iter_init_append(call, &iter);
    if (dbus_message_iter_open_container(&iter, DBUS_TYPE_ARRAY, "{sv}", &dict)) {
        if (bredr_only) append_dict_string(&dict, "Transport", "bredr");
        dbus_message_iter_close_container(&iter, &dict);
        DBusError err;
        dbus_error_init(&err);
        DBusMessage * rep = dbus_connection_send_with_reply_and_block(c, call, 1500, &err);
        if (rep) dbus_message_unref(rep);
        dbus_error_free(&err);
    }
    dbus_message_unref(call);
}

bool shelf_bt_avrcp_scan(int duration_ms, shelf_bt_scan_cb_t cb, void * user)
{
    if (!cb) return false;
    DBusConnection * c = open_private_system_bus();
    if (!c) {
        shelf_log("bt scan: system bus unavailable");
        return false;
    }
    DBusError err;
    dbus_error_init(&err);

    /* Restrict discovery to Classic BR/EDR so dual-mode headphones advertise
     * their A2DP identity immediately instead of spending 5s on BLE-only ads. */
    set_discovery_filter_bredr(c, true);

    bool started = false;
    DBusMessage * call = dbus_message_new_method_call("org.bluez", AVRCP_ADAPTER,
                                                       "org.bluez.Adapter1", "StartDiscovery");
    if (call) {
        DBusMessage * rep = dbus_connection_send_with_reply_and_block(c, call, 3000, &err);
        if (rep) {
            started = true;
            dbus_message_unref(rep);
        } else if (err.name && strcmp(err.name, "org.bluez.Error.InProgress") == 0) {
            started = true;
            dbus_error_free(&err);
        } else {
            shelf_log("bt scan: StartDiscovery failed: %s: %s",
                      err.name ? err.name : "?", err.message ? err.message : "?");
            dbus_error_free(&err);
        }
        dbus_message_unref(call);
    }
    if (started && duration_ms > 0) {
        for (int waited = 0; waited < duration_ms; waited += 200) usleep(200000);
    }
    if (started) {
        DBusMessage * stop = dbus_message_new_method_call("org.bluez", AVRCP_ADAPTER,
                                                          "org.bluez.Adapter1", "StopDiscovery");
        if (stop) {
            DBusMessage * rep = dbus_connection_send_with_reply_and_block(c, stop, 1200, &err);
            if (rep) dbus_message_unref(rep);
            dbus_error_free(&err);
            dbus_message_unref(stop);
        }
    }
    set_discovery_filter_bredr(c, false);

    dbus_error_init(&err);
    bool ok = false;
    DBusMessage * call2 = dbus_message_new_method_call("org.bluez", "/",
                                                        "org.freedesktop.DBus.ObjectManager",
                                                        "GetManagedObjects");
    if (call2) {
        DBusMessage * reply = dbus_connection_send_with_reply_and_block(c, call2, 2500, &err);
        dbus_message_unref(call2);
        if (reply) {
            scan_parse_managed(reply, false, cb, user);
            dbus_message_unref(reply);
            ok = true;
        } else {
            shelf_log("bt scan: GetManagedObjects failed: %s",
                      err.message ? err.message : "timeout");
            dbus_error_free(&err);
        }
    }
    close_private_system_bus(c);
    return ok;
}

bool shelf_bt_dbus_bus_reachable(void)
{
    DBusConnection * c = open_private_system_bus();
    if (!c) return false;
    close_private_system_bus(c);
    return true;
}

bool shelf_bt_dbus_adapter_state(bool * present, bool * powered)
{
    if (present) *present = false;
    if (powered) *powered = false;
    DBusConnection * c = open_private_system_bus();
    if (!c) return false;
    DBusMessage * call = dbus_message_new_method_call("org.bluez", AVRCP_ADAPTER,
                                                       "org.freedesktop.DBus.Properties", "Get");
    if (!call) {
        close_private_system_bus(c);
        return false;
    }
    const char * iface = "org.bluez.Adapter1";
    const char * prop = "Powered";
    dbus_message_append_args(call, DBUS_TYPE_STRING, &iface,
                             DBUS_TYPE_STRING, &prop, DBUS_TYPE_INVALID);
    DBusError err;
    dbus_error_init(&err);
    DBusMessage * reply = dbus_connection_send_with_reply_and_block(c, call, 1200, &err);
    dbus_message_unref(call);
    bool ok = false;
    if (reply) {
        DBusMessageIter it, val;
        if (dbus_message_iter_init(reply, &it) &&
            dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_VARIANT) {
            dbus_message_iter_recurse(&it, &val);
            if (dbus_message_iter_get_arg_type(&val) == DBUS_TYPE_BOOLEAN) {
                dbus_bool_t b = FALSE;
                dbus_message_iter_get_basic(&val, &b);
                if (present) *present = true;
                if (powered) *powered = b != FALSE;
                ok = true;
            }
        }
        dbus_message_unref(reply);
    } else {
        dbus_error_free(&err);
    }
    close_private_system_bus(c);
    return ok;
}

static bool dbus_set_prop_bool(DBusConnection * c, const char * path,
                               const char * iface, const char * prop, bool value)
{
    DBusMessage * call = dbus_message_new_method_call("org.bluez", path,
                                                       "org.freedesktop.DBus.Properties", "Set");
    if (!call) return false;
    DBusMessageIter iter;
    dbus_message_iter_init_append(call, &iter);
    dbus_bool_t b = value ? TRUE : FALSE;
    if (!dbus_message_iter_append_basic(&iter, DBUS_TYPE_STRING, &iface) ||
        !dbus_message_iter_append_basic(&iter, DBUS_TYPE_STRING, &prop) ||
        !append_variant_bool(&iter, b)) {
        dbus_message_unref(call);
        return false;
    }
    DBusError err;
    dbus_error_init(&err);
    DBusMessage * reply = dbus_connection_send_with_reply_and_block(c, call, 2500, &err);
    dbus_message_unref(call);
    if (reply) {
        dbus_message_unref(reply);
        return true;
    }
    dbus_error_free(&err);
    return false;
}

bool shelf_bt_dbus_set_adapter_bool(const char * prop, bool value)
{
    if (!prop || !prop[0]) return false;
    DBusConnection * c = open_private_system_bus();
    if (!c) return false;
    bool ok = dbus_set_prop_bool(c, AVRCP_ADAPTER, "org.bluez.Adapter1", prop, value);
    close_private_system_bus(c);
    return ok;
}

bool shelf_bt_dbus_set_adapter_alias(const char * alias)
{
    if (!alias) return false;
    DBusConnection * c = open_private_system_bus();
    if (!c) return false;
    DBusMessage * call = dbus_message_new_method_call("org.bluez", AVRCP_ADAPTER,
                                                       "org.freedesktop.DBus.Properties", "Set");
    bool ok = false;
    if (call) {
        const char * iface = "org.bluez.Adapter1";
        const char * prop = "Alias";
        DBusMessageIter iter;
        dbus_message_iter_init_append(call, &iter);
        if (dbus_message_iter_append_basic(&iter, DBUS_TYPE_STRING, &iface) &&
            dbus_message_iter_append_basic(&iter, DBUS_TYPE_STRING, &prop) &&
            append_variant_string(&iter, alias)) {
            DBusError err;
            dbus_error_init(&err);
            DBusMessage * reply = dbus_connection_send_with_reply_and_block(c, call, 2000, &err);
            if (reply) {
                ok = true;
                dbus_message_unref(reply);
            } else {
                dbus_error_free(&err);
            }
        }
        dbus_message_unref(call);
    }
    close_private_system_bus(c);
    return ok;
}

bool shelf_bt_dbus_list_devices(shelf_bt_scan_cb_t cb, void * user, bool include_le_unpaired)
{
    if (!cb) return false;
    DBusConnection * c = open_private_system_bus();
    if (!c) return false;
    DBusError err;
    dbus_error_init(&err);
    DBusMessage * call = dbus_message_new_method_call("org.bluez", "/",
                                                       "org.freedesktop.DBus.ObjectManager",
                                                       "GetManagedObjects");
    bool ok = false;
    if (call) {
        DBusMessage * reply = dbus_connection_send_with_reply_and_block(c, call, 2000, &err);
        dbus_message_unref(call);
        if (reply) {
            scan_parse_managed(reply, include_le_unpaired, cb, user);
            dbus_message_unref(reply);
            ok = true;
        } else {
            dbus_error_free(&err);
        }
    }
    close_private_system_bus(c);
    return ok;
}

static bool mac_to_device_path(const char * mac, char * out, size_t cap)
{
    char seg[32];
    mac_device_segment(mac, seg, sizeof(seg));
    if (!seg[0]) return false;
    snprintf(out, cap, "%s/%s", AVRCP_ADAPTER, seg);
    return true;
}

static bool dbus_device_get_bool(DBusConnection * c, const char * path,
                                 const char * prop, bool * out)
{
    if (out) *out = false;
    DBusMessage * call = dbus_message_new_method_call("org.bluez", path,
                                                       "org.freedesktop.DBus.Properties", "Get");
    if (!call) return false;
    const char * iface = "org.bluez.Device1";
    dbus_message_append_args(call, DBUS_TYPE_STRING, &iface,
                             DBUS_TYPE_STRING, &prop, DBUS_TYPE_INVALID);
    DBusError err;
    dbus_error_init(&err);
    DBusMessage * reply = dbus_connection_send_with_reply_and_block(c, call, 1200, &err);
    dbus_message_unref(call);
    bool ok = false;
    if (reply) {
        DBusMessageIter it, val;
        if (dbus_message_iter_init(reply, &it) &&
            dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_VARIANT) {
            dbus_message_iter_recurse(&it, &val);
            if (dbus_message_iter_get_arg_type(&val) == DBUS_TYPE_BOOLEAN) {
                dbus_bool_t b = FALSE;
                dbus_message_iter_get_basic(&val, &b);
                if (out) *out = b != FALSE;
                ok = true;
            }
        }
        dbus_message_unref(reply);
    } else {
        dbus_error_free(&err);
    }
    return ok;
}

bool shelf_bt_dbus_device_known(const char * mac, bool * paired, bool * connected)
{
    if (paired) *paired = false;
    if (connected) *connected = false;
    char path[96];
    if (!mac_to_device_path(mac, path, sizeof(path))) return false;
    DBusConnection * c = open_private_system_bus();
    if (!c) return false;
    bool p = false, conn = false;
    bool ok = dbus_device_get_bool(c, path, "Paired", &p);
    if (ok) {
        (void) dbus_device_get_bool(c, path, "Connected", &conn);
        if (paired) *paired = p;
        if (connected) *connected = conn;
    }
    close_private_system_bus(c);
    return ok;
}

bool shelf_bt_dbus_rediscover_device(const char * mac, int timeout_ms)
{
    char path[96];
    if (!mac_to_device_path(mac, path, sizeof(path))) return false;
    DBusConnection * c = open_private_system_bus();
    if (!c) return false;
    bool dummy = false;
    if (dbus_device_get_bool(c, path, "Paired", &dummy)) {
        close_private_system_bus(c);
        return true;
    }
    set_discovery_filter_bredr(c, true);
    DBusError err;
    dbus_error_init(&err);
    bool started = false;
    DBusMessage * call = dbus_message_new_method_call("org.bluez", AVRCP_ADAPTER,
                                                       "org.bluez.Adapter1", "StartDiscovery");
    if (call) {
        DBusMessage * rep = dbus_connection_send_with_reply_and_block(c, call, 2500, &err);
        if (rep) { started = true; dbus_message_unref(rep); }
        else if (err.name && strcmp(err.name, "org.bluez.Error.InProgress") == 0) {
            started = true;
            dbus_error_free(&err);
        } else {
            dbus_error_free(&err);
        }
        dbus_message_unref(call);
    }
    bool found = false;
    if (started) {
        if (timeout_ms <= 0) timeout_ms = 8000;
        for (int waited = 0; waited < timeout_ms; waited += 400) {
            usleep(400000);
            if (dbus_device_get_bool(c, path, "Paired", &dummy)) {
                found = true;
                break;
            }
        }
        DBusMessage * stop = dbus_message_new_method_call("org.bluez", AVRCP_ADAPTER,
                                                          "org.bluez.Adapter1", "StopDiscovery");
        if (stop) {
            dbus_error_init(&err);
            DBusMessage * rep = dbus_connection_send_with_reply_and_block(c, stop, 1200, &err);
            if (rep) dbus_message_unref(rep);
            dbus_error_free(&err);
            dbus_message_unref(stop);
        }
    }
    set_discovery_filter_bredr(c, false);
    close_private_system_bus(c);
    return found;
}

static bool dbus_device_call(DBusConnection * c, const char * path, const char * method,
                             int timeout_ms, char * err_name_out, size_t err_cap)
{
    if (err_name_out && err_cap) err_name_out[0] = '\0';
    DBusMessage * call = dbus_message_new_method_call("org.bluez", path,
                                                       "org.bluez.Device1", method);
    if (!call) return false;
    DBusError err;
    dbus_error_init(&err);
    DBusMessage * reply = dbus_connection_send_with_reply_and_block(c, call, timeout_ms, &err);
    dbus_message_unref(call);
    if (reply) {
        dbus_message_unref(reply);
        return true;
    }
    if (err_name_out && err_cap && err.name)
        snprintf(err_name_out, err_cap, "%s", err.name);
    shelf_log("bt dbus: %s on %s failed: %s: %s", method, path,
              err.name ? err.name : "?", err.message ? err.message : "timeout");
    dbus_error_free(&err);
    return false;
}

bool shelf_bt_dbus_device_pair_and_connect(const char * mac, bool already_paired)
{
    char path[96];
    if (!mac_to_device_path(mac, path, sizeof(path))) return false;
    DBusConnection * c = open_private_system_bus();
    if (!c) return false;
    bool paired = already_paired;
    (void) dbus_device_get_bool(c, path, "Paired", &paired);
    if (!paired) {
        char ename[96] = "";
        bool pok = dbus_device_call(c, path, "Pair", 25000, ename, sizeof(ename));
        if (!pok && strcmp(ename, "org.bluez.Error.AlreadyExists") != 0) {
            /* Continue to trust/connect only if BlueZ reports it became paired. */
            (void) dbus_device_get_bool(c, path, "Paired", &paired);
            if (!paired) {
                close_private_system_bus(c);
                return false;
            }
        }
    }
    (void) dbus_set_prop_bool(c, path, "org.bluez.Device1", "Trusted", true);
    char ename[96] = "";
    bool cok = dbus_device_call(c, path, "Connect", 20000, ename, sizeof(ename));
    if (!cok) {
        bool now_conn = false;
        if (dbus_device_get_bool(c, path, "Connected", &now_conn) && now_conn) cok = true;
    }
    close_private_system_bus(c);
    return cok;
}

bool shelf_bt_dbus_device_disconnect(const char * mac)
{
    char path[96];
    if (!mac_to_device_path(mac, path, sizeof(path))) return false;
    DBusConnection * c = open_private_system_bus();
    if (!c) return false;
    bool ok = dbus_device_call(c, path, "Disconnect", 6000, NULL, 0);
    close_private_system_bus(c);
    return ok;
}

bool shelf_bt_dbus_device_remove(const char * mac)
{
    char path[96];
    if (!mac_to_device_path(mac, path, sizeof(path))) return false;
    DBusConnection * c = open_private_system_bus();
    if (!c) return false;
    DBusMessage * call = dbus_message_new_method_call("org.bluez", AVRCP_ADAPTER,
                                                       "org.bluez.Adapter1", "RemoveDevice");
    bool ok = false;
    if (call) {
        const char * dev_path = path;
        dbus_message_append_args(call, DBUS_TYPE_OBJECT_PATH, &dev_path, DBUS_TYPE_INVALID);
        DBusError err;
        dbus_error_init(&err);
        DBusMessage * reply = dbus_connection_send_with_reply_and_block(c, call, 4000, &err);
        if (reply) {
            ok = true;
            dbus_message_unref(reply);
        } else {
            dbus_error_free(&err);
        }
        dbus_message_unref(call);
    }
    close_private_system_bus(c);
    return ok;
}

#endif
