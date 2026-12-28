/* tinyalsa output for the R1: stereo S16_LE. The internal codec is card 0,
 * device 0; external USB Audio class cards are discovered from
 * /proc/asound/cards. period_count 4 is required on this hardware; the period
 * size scales with the sample rate so the ~85 ms ring stays the same at
 * 44.1/48 kHz (1024 frames), 96 kHz (2048), 192 kHz (4096) and 384 kHz (8192).
 * A fixed 1024-frame period at 384 kHz (10.7 ms total) starves the codec and
 * stalls the audio service. */
#include "shelf_aout.h"
#include "shelf.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

#include <tinyalsa/asoundlib.h>

#define AOUT_INTERNAL_CARD 0
#define AOUT_DEVICE 0
#define AOUT_PERIOD_SIZE 1024
#define AOUT_PERIOD_COUNT 4
#define TCS1421_CFG_PATH "/sys/devices/platform/tcs1421/tcs1421_cfg"
#define CS43131_GAIN_REG_PATH "/sys/bus/i2c/devices/3-0030/write_reg_val"

struct shelf_aout {
    struct pcm * pcm;
    unsigned int rate;       /* output device rate */
    unsigned int in_rate;    /* stream rate from audiod */
    unsigned int channels;
    int card;
    int resample;
    double pos;
    int have_prev;
    int16_t prev[2];
    int16_t * rs_buf;
    size_t rs_cap;
};

static char * trim(char * s)
{
    while (*s == ' ' || *s == '\t') s++;
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' ||
                     s[n - 1] == '\r' || s[n - 1] == '\n'))
        s[--n] = '\0';
    return s;
}

static void trim_label(char * s)
{
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' ||
                     s[n - 1] == '\r' || s[n - 1] == '\n'))
        s[--n] = '\0';
    size_t start = 0;
    while (s[start] == ' ' || s[start] == '\t') start++;
    if (start > 0) memmove(s, s + start, strlen(s + start) + 1);
}

static bool read_first_line(const char * path, char * out, size_t size)
{
    FILE * f = fopen(path, "r");
    if (!f) return false;
    bool ok = fgets(out, (int) size, f) != NULL;
    fclose(f);
    if (!ok) return false;
    trim_label(out);
    return out[0] != '\0';
}

/* The early boot mdev pass can miss newly hot-plugged ALSA nodes. Mirror the
 * sysfs "<major>:<minor>" for playback/control nodes we need into /dev/snd
 * without touching nodes that are already present. */
static void sync_sound_node(const char * name)
{
    char syspath[160], devpath[160];
    if (snprintf(syspath, sizeof(syspath), "/sys/class/sound/%s/dev", name) >=
        (int) sizeof(syspath))
        return;
    FILE * f = fopen(syspath, "r");
    if (!f) return;
    unsigned int maj = 0, min = 0;
    bool ok = fscanf(f, "%u:%u", &maj, &min) == 2;
    fclose(f);
    if (!ok) return;
    if (snprintf(devpath, sizeof(devpath), "/dev/snd/%s", name) >= (int) sizeof(devpath))
        return;
    struct stat st;
    if (lstat(devpath, &st) == 0) return;
    if (errno != ENOENT) return;
    if (mknod(devpath, S_IFCHR | 0660, makedev(maj, min)) != 0)
        shelf_log("audio: cannot create %s: %s", devpath, strerror(errno));
}

static void sync_sound_nodes(void)
{
    struct stat st;
    if (stat("/dev/snd", &st) != 0) {
        if (errno != ENOENT || mkdir("/dev/snd", 0755) != 0) return;
    } else if (!S_ISDIR(st.st_mode)) {
        return;
    }
    bool have_sysfs = access("/sys/class/sound", R_OK) == 0;
    DIR * d = opendir("/sys/class/sound");
    if (d) {
        struct dirent * ent;
        while ((ent = readdir(d)) != NULL) {
            const char * name = ent->d_name;
            size_t len = strlen(name);
            bool pcm = strncmp(name, "pcmC", 4) == 0 && len > 7 &&
                       isdigit((unsigned char) name[4]) &&
                       strcmp(name + len - 3, "D0p") == 0;
            bool ctl = strncmp(name, "controlC", 8) == 0 && len > 8 &&
                       isdigit((unsigned char) name[8]);
            if (pcm || ctl) sync_sound_node(name);
        }
        closedir(d);
    }
    /* Remove stale hot-plugged USB nodes (card > 0) we created earlier once
     * the kernel drops them from /sys/class/sound; otherwise unplugged USB
     * DACs would remain permanently detected. */
    if (have_sysfs) {
        DIR * devd = opendir("/dev/snd");
        if (devd) {
            struct dirent * ent;
            while ((ent = readdir(devd)) != NULL) {
                const char * name = ent->d_name;
                int card = -1;
                if (strncmp(name, "pcmC", 4) == 0 && isdigit((unsigned char) name[4]))
                    card = atoi(name + 4);
                else if (strncmp(name, "controlC", 8) == 0 && isdigit((unsigned char) name[8]))
                    card = atoi(name + 8);
                if (card <= 0) continue;
                char syspath[300], devpath[300];
                snprintf(syspath, sizeof(syspath), "/sys/class/sound/%s", name);
                if (access(syspath, F_OK) != 0) {
                    snprintf(devpath, sizeof(devpath), "/dev/snd/%s", name);
                    unlink(devpath);
                }
            }
            closedir(devd);
        }
    }
}

/* R1's kernel has no /proc/asound (CONFIG_SND_PROC_FS is off), so device
 * discovery goes through the raw ALSA nodes in /dev/snd -- the same nodes
 * tinyalsa opens. For a card found there, the display name comes from the
 * USB parent's sysfs "product" (e.g. KT USB Audio), then card id. */
static bool usb_dac_from_dev_snd(int * card_out, char * label, size_t label_size)
{
    bool have_sysfs = access("/sys/class/sound", R_OK) == 0;
    DIR * d = opendir("/dev/snd");
    if (!d) return false;
    int best_card = -1;
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL) {
        const char * name = ent->d_name;
        if (strncmp(name, "pcmC", 4) != 0) continue;
        const char * p = name + 4;
        if (!isdigit((unsigned char) *p)) continue;
        int card = 0;
        while (isdigit((unsigned char) *p)) {
            card = card * 10 + (*p - '0');
            p++;
        }
        if (card <= 0) continue;
        if (strcmp(p, "D0p") != 0) continue;
        if (have_sysfs) {
            char sysnode[300];
            snprintf(sysnode, sizeof(sysnode), "/sys/class/sound/%s", name);
            if (access(sysnode, F_OK) != 0) continue;
        }
        if (best_card < 0 || card < best_card) best_card = card;
    }
    closedir(d);
    if (best_card < 0) return false;
    *card_out = best_card;
    label[0] = '\0';
    char path[128];
    snprintf(path, sizeof(path), "/sys/class/sound/card%d/device/../product", best_card);
    if (!read_first_line(path, label, label_size)) {
        snprintf(path, sizeof(path), "/sys/class/sound/card%d/id", best_card);
        if (!read_first_line(path, label, label_size))
            snprintf(label, label_size, "USB DAC");
    }
    return true;
}

/* /proc/asound/cards lines:
 *  1 [KTUSBAudio     ]: USB-Audio - KT USB Audio
 *                       KT USB Audio at usb-...
 */
static int usb_dac_from_cards(int * card_out, char * label, size_t label_size)
{
    FILE * f = fopen("/proc/asound/cards", "r");
    if (!f) return 0;
    char line[256];
    int found = 0;
    while (fgets(line, sizeof(line), f)) {
        char * lb = strchr(line, '[');
        if (!lb) continue;
        int card = -1;
        if (sscanf(line, " %d", &card) != 1 || card < 0) continue;
        if (card == AOUT_INTERNAL_CARD) continue;
        char * rb = strchr(lb, ']');
        if (!rb) continue;
        *rb = '\0';
        char * id = trim(lb + 1);
        int usb = strncasecmp(id, "USB", 3) == 0 ||
                  strstr(line, "USB-Audio") != NULL;
        if (!usb) {
            /* Driver/description follows "]:"; check it too. */
            char * desc = rb + 1;
            if (*desc == ':') desc++;
            if (strstr(desc, "USB-Audio") || strstr(desc, "USB Audio"))
                usb = 1;
        }
        if (!usb) continue;
        char * desc = rb + 1;
        if (*desc == ':') desc++;
        desc = trim(desc);
        char * dash = strstr(desc, " - ");
        if (dash) desc = dash + 3;
        snprintf(label, label_size, "%s", trim(desc));
        if (!label[0]) snprintf(label, label_size, "%s", id);
        *card_out = card;
        found = 1;
        break;
    }
    fclose(f);
    return found;
}

int shelf_aout_list_devices(shelf_aout_device_t * out, int max)
{
    if (!out || max <= 0) return 0;
    sync_sound_nodes();
    int n = 0;
    memset(&out[n], 0, sizeof(out[n]));
    snprintf(out[n].id, sizeof(out[n].id), "internal");
    snprintf(out[n].label, sizeof(out[n].label), "内置音频");
    out[n].card = AOUT_INTERNAL_CARD;
    out[n].device = AOUT_DEVICE;
    out[n].usb = 0;
    n++;

    int card = -1;
    char label[64] = "";
    bool found = usb_dac_from_dev_snd(&card, label, sizeof(label));
    if (found) {
        /* Prefer the descriptive /proc name when the kernel has it. */
        int proc_card = -1;
        char proc_label[64] = "";
        if (usb_dac_from_cards(&proc_card, proc_label, sizeof(proc_label)) &&
            proc_card == card && proc_label[0])
            snprintf(label, sizeof(label), "%s", proc_label);
    } else {
        found = usb_dac_from_cards(&card, label, sizeof(label));
    }
    if (n < max && found) {
        memset(&out[n], 0, sizeof(out[n]));
        snprintf(out[n].id, sizeof(out[n].id), "usb_dac");
        snprintf(out[n].label, sizeof(out[n].label), "%s",
                 label[0] ? label : "USB DAC");
        out[n].card = card;
        out[n].device = AOUT_DEVICE;
        out[n].usb = 1;
        n++;
    }
    return n;
}

static struct pcm * try_open_pcm(int card, int device, unsigned int rate,
                                 unsigned int channels,
                                 const unsigned int * periods, size_t nperiods,
                                 unsigned int * used_period)
{
    for (size_t i = 0; i < nperiods; i++) {
        struct pcm_config config;
        memset(&config, 0, sizeof(config));
        config.channels = channels;
        config.rate = rate;
        config.format = PCM_FORMAT_S16_LE;
        config.period_size = periods[i];
        config.period_count = AOUT_PERIOD_COUNT;
        config.start_threshold = (unsigned long) config.period_size * config.period_count;
        config.stop_threshold = config.start_threshold;
        struct pcm * pcm = pcm_open((unsigned int) card, (unsigned int) device,
                                    PCM_OUT, &config);
        if (pcm && pcm_is_ready(pcm)) {
            *used_period = config.period_size;
            return pcm;
        }
        if (pcm) pcm_close(pcm);
    }
    return NULL;
}

/* USB audio devices freshly off the bus can start muted or at a low hardware
 * volume, and Shelf controls loudness in software for external DACs. Put any
 * Playback Volume at its top step and switch Playback Switch controls on. */
static void usb_mixer_prepare(int card)
{
    struct mixer * mixer = mixer_open((unsigned int) card);
    if (!mixer) {
        shelf_log("audio: no mixer for USB card %d", card);
        return;
    }
    unsigned int n = mixer_get_num_ctls(mixer);
    for (unsigned int i = 0; i < n; i++) {
        struct mixer_ctl * ctl = mixer_get_ctl(mixer, i);
        if (!ctl) continue;
        const char * name = mixer_ctl_get_name(ctl);
        if (!name || !strstr(name, "Playback")) continue;
        unsigned int values = mixer_ctl_get_num_values(ctl);
        if (values == 0 || values > 16) continue;
        enum mixer_ctl_type type = mixer_ctl_get_type(ctl);
        if (type == MIXER_CTL_TYPE_INT && strstr(name, "Volume")) {
            int max = mixer_ctl_get_range_max(ctl);
            int ok = 0;
            for (unsigned int j = 0; j < values; j++)
                if (mixer_ctl_set_value(ctl, j, max) == 0) ok = 1;
            if (ok) shelf_log("audio: usb mixer '%s' -> %d", name, max);
        } else if (type == MIXER_CTL_TYPE_BOOL && strstr(name, "Switch")) {
            int ok = 0;
            for (unsigned int j = 0; j < values; j++)
                if (mixer_ctl_set_value(ctl, j, 1) == 0) ok = 1;
            if (ok) shelf_log("audio: usb mixer '%s' -> on", name);
        }
    }
    mixer_close(mixer);
}

shelf_aout_t * shelf_aout_open(int card, int device, unsigned int rate, unsigned int channels)
{
    unsigned int internal_period = AOUT_PERIOD_SIZE;
    if (card == AOUT_INTERNAL_CARD) {
        if (rate > 192000) internal_period = 8192;
        else if (rate > 96000) internal_period = 4096;
        else if (rate > 48000) internal_period = 2048;
    }
    static const unsigned int external_periods[] = {1024, 2048, 4096, 512};
    static const unsigned int fallback_rates[] = {
        48000, 44100, 96000, 192000, 32000, 88200, 176400, 16000
    };
    const unsigned int * periods = card == AOUT_INTERNAL_CARD ?
                                   &internal_period : external_periods;
    size_t nperiods = card == AOUT_INTERNAL_CARD ? 1 :
                      sizeof(external_periods) / sizeof(external_periods[0]);
    unsigned int used_period = internal_period;
    unsigned int actual_rate = rate;

    struct pcm * pcm = try_open_pcm(card, device, rate, channels,
                                    periods, nperiods, &used_period);
    if (!pcm && card != AOUT_INTERNAL_CARD) {
        /* Raw tinyalsa has no plughw rate conversion; choose a rate the DAC
         * accepts and resample the stream to it. */
        for (size_t i = 0; i < sizeof(fallback_rates) / sizeof(fallback_rates[0]); i++) {
            if (fallback_rates[i] == rate) continue;
            pcm = try_open_pcm(card, device, fallback_rates[i], channels,
                               periods, nperiods, &used_period);
            if (pcm) {
                actual_rate = fallback_rates[i];
                break;
            }
        }
    }
    if (!pcm) {
        shelf_log("audio: pcm_open card %d device %d %uHz %u ch failed",
                  card, device, rate, channels);
        return NULL;
    }

    shelf_aout_t * a = (shelf_aout_t *) calloc(1, sizeof(*a));
    if (!a) {
        pcm_close(pcm);
        return NULL;
    }
    a->pcm = pcm;
    a->rate = actual_rate;
    a->in_rate = rate;
    a->channels = channels;
    a->card = card;
    a->resample = (rate > 0 && actual_rate != rate);
    if (card != AOUT_INTERNAL_CARD) usb_mixer_prepare(card);
    if (a->resample)
        shelf_log("audio: pcm card %d device %d %uHz %u ch -> %uHz %u ch, period %dx%d",
                  card, device, rate, channels, actual_rate, channels,
                  used_period, AOUT_PERIOD_COUNT);
    else
        shelf_log("audio: pcm card %d device %d %uHz %u ch, period %dx%d",
                  card, device, rate, channels, used_period, AOUT_PERIOD_COUNT);
    return a;
}

static int write_pcm_frames(shelf_aout_t * a, const int16_t * frames, unsigned int frame_count)
{
    if (!a || !a->pcm) return -1;
    if (!frames || frame_count == 0) return 0;
    unsigned int done = 0;
    int xrun_retries = 0;
    while (done < frame_count) {
        int r = pcm_writei(a->pcm, frames + (size_t) done * a->channels,
                           frame_count - done);
        if (r == -EPIPE) {
            shelf_log("audio: xrun, preparing PCM again");
            if (xrun_retries++ < 2 && pcm_prepare(a->pcm) == 0) continue;
            shelf_log("audio: pcm_writei failed: %d (%s)", r, pcm_get_error(a->pcm));
            return -1;
        }
        if (r < 0) {
            shelf_log("audio: pcm_writei failed: %d (%s)", r, pcm_get_error(a->pcm));
            return -1;
        }
        if (r == 0) {
            shelf_log("audio: pcm_writei made no progress");
            return -1;
        }
        done += (unsigned int) r;
    }
    return 0;
}

static int resample_and_write(shelf_aout_t * a, const int16_t * in, unsigned int frames)
{
    if (frames == 0) return 0;
    double step = (double) a->in_rate / (double) a->rate;
    size_t need = (size_t) (((double) (frames + 1)) / step) + 8;
    if (need < 16) need = 16;
    if (need > a->rs_cap) {
        int16_t * grown = (int16_t *) realloc(a->rs_buf, need * 2 * sizeof(int16_t));
        if (!grown) return -1;
        a->rs_buf = grown;
        a->rs_cap = need;
    }
    int16_t * out = a->rs_buf;
    unsigned int out_n = 0;
    for (unsigned int j = 0; j < frames; j++) {
        const int16_t * cur = in + (size_t) j * 2;
        if (j == 0 && !a->have_prev) {
            a->prev[0] = cur[0];
            a->prev[1] = cur[1];
            a->have_prev = 1;
            continue;
        }
        const int16_t * pa = (j == 0) ? a->prev : in + (size_t) (j - 1) * 2;
        while (a->pos < (double) j) {
            double t = a->pos - ((double) j - 1.0);
            if (t < 0.0) t = 0.0;
            else if (t > 1.0) t = 1.0;
            if (out_n >= a->rs_cap) {
                size_t ncap = a->rs_cap ? a->rs_cap * 2 : 1024;
                int16_t * grown = (int16_t *) realloc(a->rs_buf,
                                                      ncap * 2 * sizeof(int16_t));
                if (!grown) return -1;
                a->rs_buf = grown;
                a->rs_cap = ncap;
                out = a->rs_buf;
            }
            for (int ch = 0; ch < 2; ch++) {
                double v = (double) pa[ch] + ((double) cur[ch] - (double) pa[ch]) * t;
                int32_t iv = (int32_t) (v >= 0.0 ? v + 0.5 : v - 0.5);
                if (iv > 32767) iv = 32767;
                else if (iv < -32768) iv = -32768;
                out[out_n * 2 + ch] = (int16_t) iv;
            }
            out_n++;
            a->pos += step;
        }
        a->prev[0] = cur[0];
        a->prev[1] = cur[1];
    }
    a->pos -= (double) frames;
    if (out_n == 0) return 0;
    return write_pcm_frames(a, a->rs_buf, out_n);
}

int shelf_aout_write(shelf_aout_t * a, const int16_t * frames, unsigned int frame_count)
{
    if (!a || !a->pcm) return -1;
    if (!a->resample) return write_pcm_frames(a, frames, frame_count);
    return resample_and_write(a, frames, frame_count);
}

void shelf_aout_drain(shelf_aout_t * a)
{
    if (a && a->pcm) pcm_drain(a->pcm);
}

void shelf_aout_close(shelf_aout_t * a)
{
    if (!a) return;
    if (a->pcm) pcm_close(a->pcm);
    free(a->rs_buf);
    free(a);
}

void shelf_aout_prepare_host_mode(void)
{
    char mode[32] = "";
    FILE * f = fopen(TCS1421_CFG_PATH, "r");
    if (!f) return;
    bool ok = fgets(mode, sizeof(mode), f) != NULL;
    fclose(f);
    if (!ok) return;
    trim_label(mode);
    if (strcmp(mode, "NormalDRP") == 0) return;
    f = fopen(TCS1421_CFG_PATH, "w");
    if (!f) {
        static bool warned;
        if (!warned) {
            warned = true;
            shelf_log("audio: cannot change usb role %s: %s", mode, strerror(errno));
        }
        return;
    }
    bool written = fputs("NormalDRP\n", f) >= 0;
    if (fclose(f) != 0) written = false;
    if (written)
        shelf_log("audio: usb role %s -> NormalDRP", mode);
    else
        shelf_log("audio: usb role change to NormalDRP failed");
}

int shelf_aout_set_headphone_level(bool low)
{
    FILE * f = fopen(CS43131_GAIN_REG_PATH, "w");
    if (!f) return 0;
    bool ok = fputs(low ? "080000 11" : "080000 31", f) >= 0;
    if (fflush(f) != 0) ok = false;
    if (fclose(f) != 0) ok = false;
    return ok;
}

int shelf_aout_set_volume_raw(int card, int raw)
{
    if (card != AOUT_INTERNAL_CARD) return 0;
    struct mixer * mixer = mixer_open((unsigned int) card);
    if (!mixer) return 0;
    struct mixer_ctl * left = mixer_get_ctl_by_name(mixer, "Left Playback Volume");
    struct mixer_ctl * right = mixer_get_ctl_by_name(mixer, "Right Playback Volume");
    int ok = 0;
    if (left && right) {
        int a = mixer_ctl_set_value(left, 0, raw);
        int b = mixer_ctl_set_value(right, 0, raw);
        if (a == 0 && b == 0) ok = 1;
    }
    if (mixer) mixer_close(mixer);
    return ok;
}
