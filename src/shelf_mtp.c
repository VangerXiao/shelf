#include "shelf_mtp.h"
#include "shelf_audio.h"
#include "shelf.h"
#include "shelf_net.h"
#include "shelf_otg.h"
#include "shelf_adb.h"
#include "shelf_mass_storage.h"
#include "shelf_usb_dac.h"
#include "shelf_usb_hid.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/wait.h>

#ifdef HOST_PREVIEW
#include <stdint.h>
#else
#include <sys/mount.h>
#include <sys/stat.h>
#endif

#define MTP_GADGET_DIR "/sys/kernel/config/usb_gadget/mtp_demo"
#define MTP_FFS_DIR "/dev/ffs-mtp"
#define MTP_ROLE_PATH "/sys/devices/platform/tcs1421/tcs1421_cfg"
#define MTP_BIN "/usr/bin/umtprd"
#define MTP_CONF "/etc/umtprd/umtprd.conf"

/* Keep these in sync with third_party/umtprd/conf/umtprd.conf. */
#define MTP_VID "0x32BB"
#define MTP_PID "0x0006"
#define MTP_MANUFACTURER "HiBy"
#define MTP_PRODUCT "HiBy R1"
#define MTP_SERIAL "HiByR1MTP"

const unsigned int shelf_mtp_rates[SHELF_MTP_RATE_COUNT] = {
    44100, 48000, 88200, 96000, 176400, 192000, 352800, 384000
};

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static shelf_mtp_state_t g_state;
static bool g_inited;
static bool g_want_dac;
static bool g_want_mtp;
static unsigned int g_usb_rate = 48000;
#ifndef HOST_PREVIEW
static bool g_worker_active;
static uint64_t g_gen;
static bool g_active_dac;
static bool g_active_mtp;
#endif

static bool mtp_rate_valid(unsigned int rate)
{
    for (int i = 0; i < SHELF_MTP_RATE_COUNT; i++)
        if (shelf_mtp_rates[i] == rate) return true;
    return false;
}

/* Append mode-transition breadcrumbs to a file on the card so a failed or
 * wedged USB switch can be diagnosed after a reboot (shelf.log is truncated
 * at boot). */
static void mtp_trace(const char * fmt, ...)
{
    char path[512], line[300];
    shelf_path(path, sizeof(path), "/data/usb_trace.log");
    int fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0) return;
    int n = snprintf(line, sizeof(line), "[%ld] ", (long) time(NULL));
    if (n < 0) n = 0;
    va_list ap;
    va_start(ap, fmt);
    int m = vsnprintf(line + n, sizeof(line) - (size_t) n - 1, fmt, ap);
    va_end(ap);
    if (m < 0) m = 0;
    size_t len = (size_t) n + (size_t) m;
    if (len > sizeof(line) - 2) len = sizeof(line) - 2;
    line[len++] = '\n';
    line[len] = '\0';
    (void) !write(fd, line, len);
    fsync(fd);
    close(fd);
}

#ifndef HOST_PREVIEW

static void state_set_message(const char * message)
{
    snprintf(g_state.message, sizeof(g_state.message), "%s", message ? message : "");
    g_state.seq++;
}

static bool mtp_pref_load(void)
{
    char path[512], line[64];
    bool enabled = true; /* Default: MTP ON, USB DAC OFF */
    shelf_path(path, sizeof(path), "/mtp.cfg");
    FILE * f = fopen(path, "r");
    if (f) {
        while (fgets(line, sizeof(line), f)) {
            int v = 0;
            if (sscanf(line, "mtp=%d", &v) == 1) enabled = (v != 0);
        }
        fclose(f);
    }
    return enabled;
}

static void mtp_pref_save(bool enabled)
{
    char path[512], tmp[540];
    shelf_path(path, sizeof(path), "/mtp.cfg");
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE * f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "# shelf MTP file transfer\nmtp=%d\n", enabled ? 1 : 0);
    fflush(f);
    int fd = fileno(f);
    if (fd >= 0) fsync(fd);
    fclose(f);
    if (rename(tmp, path) != 0) unlink(tmp);
}

static unsigned int mtp_rate_load(void)
{
    char path[512], line[64];
    unsigned int rate = 48000;
    shelf_path(path, sizeof(path), "/usb_dac.cfg");
    FILE * f = fopen(path, "r");
    if (f) {
        while (fgets(line, sizeof(line), f)) {
            unsigned int v = 0;
            if (sscanf(line, "rate=%u", &v) == 1 && mtp_rate_valid(v)) rate = v;
        }
        fclose(f);
    }
    return rate;
}

static void mtp_rate_save(unsigned int rate)
{
    char path[512], tmp[540];
    shelf_path(path, sizeof(path), "/usb_dac.cfg");
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE * f = fopen(tmp, "w");
    if (!f) {
        shelf_log("mtp: cannot write %s: %s", path, strerror(errno));
        return;
    }
    fprintf(f, "# shelf USB DAC sample rate\nrate=%u\n", rate);
    fflush(f);
    int fd = fileno(f);
    if (fd >= 0) fsync(fd);
    if (fclose(f) != 0) {
        remove(tmp);
        return;
    }
    if (rename(tmp, path) != 0) {
        remove(tmp);
        return;
    }
}

static void mtp_start_worker_locked(void);

static bool mtp_udc_bound(void)
{
    char value[64] = "";
    if (!shelf_net_read_text(MTP_GADGET_DIR "/UDC", value, sizeof(value))) return false;
    char * p = value;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    char * end = p + strlen(p);
    while (end > p && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r' || end[-1] == '\n'))
        end--;
    *end = '\0';
    return p[0] != '\0' && strcmp(p, "none") != 0;
}

static bool mtp_uac_present(void)
{
    return access("/sys/class/uac_sa/uac_sa/dev", F_OK) == 0;
}

static bool mtp_hid_present(void)
{
    return shelf_usb_hid_ready();
}

static void mtp_cleanup_gadget(void)
{
    if (access(MTP_GADGET_DIR, F_OK) == 0) {
        shelf_net_write_file(MTP_GADGET_DIR "/UDC", "\n");
        usleep(100000);
        unlink(MTP_GADGET_DIR "/configs/c.1/ffs.mtp");
        unlink(MTP_GADGET_DIR "/configs/c.1/uac_sa.a");
        unlink(MTP_GADGET_DIR "/configs/c.1/hid.usb0");
        rmdir(MTP_GADGET_DIR "/functions/ffs.mtp");
        rmdir(MTP_GADGET_DIR "/functions/uac_sa.a");
        rmdir(MTP_GADGET_DIR "/functions/hid.usb0");
        rmdir(MTP_GADGET_DIR "/configs/c.1/strings/0x409");
        rmdir(MTP_GADGET_DIR "/configs/c.1");
        rmdir(MTP_GADGET_DIR "/strings/0x409");
        rmdir(MTP_GADGET_DIR);
    }
    if (access(MTP_FFS_DIR, F_OK) == 0) {
        umount2(MTP_FFS_DIR, MNT_DETACH);
        rmdir(MTP_FFS_DIR);
    }
    unlink("/dev/uac_sa");
    shelf_usb_hid_cleanup();
}

static void mtp_file_tail(const char * path, const char * tag)
{
    FILE * f = fopen(path, "r");
    if (!f) return;
    char line[300], last[600] = "";
    while (fgets(line, sizeof(line), f)) {
        size_t n = strlen(line);
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = '\0';
        if (line[0]) snprintf(last, sizeof(last), "%s", line);
    }
    fclose(f);
    if (last[0]) shelf_log("mtp: %s last: %s", tag, last);
}

static void mtp_log_failure(void)
{
    char out[900] = "";
    char * dmesg[] = { (char *) "sh", (char *) "-c",
        (char *) "dmesg | grep -E 'mtp|ffs|uac|gadget|udc|otg|dwc' | tail -n 20", NULL };
    if (shelf_net_run(dmesg, out, sizeof(out), 3000) && out[0])
        shelf_log("mtp: dmesg: %s", out);
    char path[512];
    shelf_path(path, sizeof(path), "/data/mtp.log");
    mtp_file_tail(path, "umtprd log");
}

/* Unbind whatever gadget currently owns the UDC.  The combo gadget is started
 * after ADB and mass storage have stopped, but a stale gadget left by an
 * earlier crash would make the kernel reject mtp_demo with ENODEV. */
static void mtp_unbind_bound_gadgets(void)
{
    DIR * d = opendir("/sys/kernel/config/usb_gadget");
    if (!d) return;
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        char path[360], value[64] = "";
        snprintf(path, sizeof(path), "/sys/kernel/config/usb_gadget/%s/UDC", ent->d_name);
        if (!shelf_net_read_text(path, value, sizeof(value))) continue;
        char * p = value;
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
        if (!p[0] || strcmp(p, "none") == 0) continue;
        shelf_log("mtp: unbinding gadget %s from UDC", ent->d_name);
        shelf_net_write_file(path, "\n");
        usleep(100000);
    }
    closedir(d);
}

/* Create the configfs gadget for the selected functions.  UAC is a kernel
 * function configured like the stock R1 USB DAC script; MTP is uMTP-Responder
 * over FunctionFS, which writes its descriptors before the UDC can be bound. */
static bool mtp_setup_gadget(bool with_dac, bool with_mtp, unsigned int rate)
{
    char cmd[3800];
    char class_cmd[160] = "";
    char uac_cmd[480] = "";
    char hid_cmd[560] = "";
    char mtp_cmd[420] = "";
    char conf_name[32] = "MTP";
    if (with_dac) {
        if (!shelf_usb_hid_write_report()) {
            shelf_log("mtp: cannot prepare HID report descriptor");
            return false;
        }
        snprintf(class_cmd, sizeof(class_cmd),
            "echo 0xEF > bDeviceClass; echo 0x02 > bDeviceSubClass; echo 0x01 > bDeviceProtocol; ");
        snprintf(conf_name, sizeof(conf_name), "%s", with_mtp ? "USB Audio + HID + MTP" : "USB Audio + HID");
        snprintf(uac_cmd, sizeof(uac_cmd),
            "[ -d functions/uac_sa.a ] || mkdir functions/uac_sa.a; "
            "echo 0x03 > functions/uac_sa.a/c_chmask; "
            "echo 2 > functions/uac_sa.a/c_ssize; "
            "echo %u > functions/uac_sa.a/c_srate; "
            "[ -e configs/c.1/uac_sa.a ] || ln -s functions/uac_sa.a configs/c.1; ",
            rate);
        snprintf(hid_cmd, sizeof(hid_cmd),
            "[ -d functions/hid.usb0 ] || mkdir functions/hid.usb0; "
            "echo 0 > functions/hid.usb0/protocol; "
            "echo 0 > functions/hid.usb0/subclass; "
            "echo 2 > functions/hid.usb0/report_length; "
            "echo 1 > functions/hid.usb0/no_out_endpoint; "
            "cat " SHELF_USB_HID_REPORT_PATH " > functions/hid.usb0/report_desc; "
            "[ -e configs/c.1/hid.usb0 ] || ln -s functions/hid.usb0 configs/c.1; ");
    }
    if (with_mtp) {
        snprintf(mtp_cmd, sizeof(mtp_cmd),
            "[ -d functions/ffs.mtp ] || mkdir functions/ffs.mtp; "
            "[ -e configs/c.1/ffs.mtp ] || ln -s functions/ffs.mtp configs/c.1; "
            "mkdir -p " MTP_FFS_DIR "; "
            "grep -q ' " MTP_FFS_DIR " ' /proc/mounts || mount -t functionfs mtp " MTP_FFS_DIR "; ");
    }
    snprintf(cmd, sizeof(cmd),
        "[ -d /sys/kernel/config/usb_gadget ] || mount -t configfs none /sys/kernel/config; "
        "if [ ! -d " MTP_GADGET_DIR " ]; then "
        "mkdir " MTP_GADGET_DIR " && cd " MTP_GADGET_DIR " && "
        "%s"
        "echo " MTP_VID " > idVendor; echo " MTP_PID " > idProduct; "
        "echo 0x0200 > bcdUSB; echo 0x0100 > bcdDevice; "
        "mkdir strings/0x409; echo '" MTP_MANUFACTURER "' > strings/0x409/manufacturer; "
        "echo '" MTP_PRODUCT "' > strings/0x409/product; "
        "echo '" MTP_SERIAL "' > strings/0x409/serialnumber; "
        "mkdir configs/c.1; echo 500 > configs/c.1/MaxPower; echo 0xC0 > configs/c.1/bmAttributes; "
        "mkdir configs/c.1/strings/0x409; echo '%s' > configs/c.1/strings/0x409/configuration; "
        "fi; "
        "cd " MTP_GADGET_DIR " && "
        "%s"
        "%s"
        "%s",
        class_cmd, conf_name, uac_cmd, hid_cmd, mtp_cmd);
    char out[240] = "";
    mtp_trace("setup: shell begin dac=%d mtp=%d rate=%u", with_dac ? 1 : 0, with_mtp ? 1 : 0, rate);
    bool ok = shelf_net_run((char * const[]){ (char *) "sh", (char *) "-c", cmd, NULL },
                            out, sizeof(out), 8000);
    mtp_trace("setup: shell done=%d [%s]", ok ? 1 : 0, out);
    shelf_log("mtp: gadget setup=%d dac=%d mtp=%d [%s]", ok ? 1 : 0,
              with_dac ? 1 : 0, with_mtp ? 1 : 0, out);
    if (!ok) return false;
    return with_mtp ? access(MTP_FFS_DIR "/ep0", F_OK) == 0 : true;
}

/* Start uMTP-Responder directly (double fork so init reaps it).  Its stdout /
 * stderr go to the card data directory for diagnosis. */
static bool mtp_spawn_umtprd(void)
{
    char log_path[512];
    shelf_path(log_path, sizeof(log_path), "/data/mtp.log");
    int logfd = open(log_path, O_WRONLY | O_CREAT | O_APPEND, 0644);
    pid_t pid = fork();
    if (pid < 0) {
        if (logfd >= 0) close(logfd);
        return false;
    }
    if (pid == 0) {
        setsid();
        pid_t grand = fork();
        if (grand == 0) {
            int in = open("/dev/null", O_RDONLY);
            if (in >= 0) { dup2(in, STDIN_FILENO); if (in > 2) close(in); }
            if (logfd >= 0) {
                dup2(logfd, STDOUT_FILENO);
                dup2(logfd, STDERR_FILENO);
                if (logfd > 2) close(logfd);
            }
            execl(MTP_BIN, "umtprd", "-conf", MTP_CONF, (char *) NULL);
            execlp("umtprd", "umtprd", "-conf", MTP_CONF, (char *) NULL);
            _exit(127);
        }
        _exit(0);
    }
    if (logfd >= 0) close(logfd);
    while (waitpid(pid, NULL, 0) < 0 && errno == EINTR) { }
    return true;
}

/* Wait until uMTP has written its FunctionFS descriptors; the ep1..ep3 files
 * appear at that point and the UDC can be bound. */
static bool mtp_wait_descriptors(void)
{
    for (int i = 0; i < 80; i++) {
        if (shelf_proc_count("umtprd") == 0) return false;
        if (access(MTP_FFS_DIR "/ep1", F_OK) == 0 &&
            access(MTP_FFS_DIR "/ep2", F_OK) == 0 &&
            access(MTP_FFS_DIR "/ep3", F_OK) == 0)
            return true;
        usleep(50000);
    }
    return false;
}

static bool mtp_bind_udc(void)
{
    for (int attempt = 0; attempt < 15; attempt++) {
        DIR * d = opendir("/sys/class/udc");
        if (!d) {
            shelf_log("mtp: /sys/class/udc missing (%s)", strerror(errno));
            return false;
        }
        struct dirent * ent;
        while ((ent = readdir(d)) != NULL) {
            if (ent->d_name[0] == '.') continue;
            char value[80];
            snprintf(value, sizeof(value), "%s\n", ent->d_name);
            bool wrote = shelf_net_write_file(MTP_GADGET_DIR "/UDC", value);
            for (int i = 0; i < 4 && !mtp_udc_bound(); i++) usleep(50000);
            bool now = mtp_udc_bound();
            if (now) {
                shelf_log("mtp: UDC '%s' write=%d bound=1 (attempt %d)",
                          ent->d_name, wrote ? 1 : 0, attempt + 1);
                closedir(d);
                return true;
            }
            if (attempt == 0)
                shelf_log("mtp: UDC '%s' write=%d bound=0", ent->d_name, wrote ? 1 : 0);
        }
        closedir(d);
        usleep(100000);
    }
    return false;
}

static bool mtp_stop_internal(void)
{
    /* Stop feeding the audio service first, then unbind so nothing is carried
     * over USB, then stop the responder and take FunctionFS / the gadget apart. */
    mtp_trace("stop: begin");
    shelf_usb_dac_stop();
    mtp_trace("stop: dac stopped");
    if (access(MTP_GADGET_DIR, F_OK) == 0) {
        shelf_net_write_file(MTP_GADGET_DIR "/UDC", "\n");
        usleep(100000);
    }
    mtp_trace("stop: udc unbound=%d", mtp_udc_bound() ? 1 : 0);
    shelf_proc_kill_all("umtprd");
    for (int i = 0; i < 40 && shelf_proc_count("umtprd") > 0; i++) usleep(50000);
    mtp_trace("stop: umtprd gone=%d", shelf_proc_count("umtprd") == 0 ? 1 : 0);
    if (access(MTP_FFS_DIR, F_OK) == 0) {
        umount2(MTP_FFS_DIR, MNT_DETACH);
        usleep(50000);
    }
    mtp_cleanup_gadget();
    bool ok = !mtp_udc_bound() && shelf_proc_count("umtprd") == 0;
    mtp_trace("stop: cleanup done ok=%d", ok ? 1 : 0);
    g_active_dac = false;
    g_active_mtp = false;
    return ok;
}

/* Bring up the selected combination.  Changing the selection while active
 * tears the old gadget down and builds the new one (brief re-enumeration). */
static bool mtp_apply_mode(bool with_dac, bool with_mtp)
{
    mtp_trace("apply: enter dac=%d mtp=%d active_dac=%d active_mtp=%d",
              with_dac ? 1 : 0, with_mtp ? 1 : 0,
              g_active_dac ? 1 : 0, g_active_mtp ? 1 : 0);
    /* One USB controller: the other device modes must let go first.
     * In MTP-only mode, cooperate with USB OTG via TCS1421 NormalDRP so PC
     * attachment serves MTP while USB flash drives mount via OTG automatically. */
    shelf_adb_stop_for_other_mode();
    shelf_mass_storage_stop_for_other_mode();
    if (with_dac) {
        shelf_otg_set_mtp_drp(false);
        const char * reason = with_mtp ? "USB 声卡 + 文件传输占用 USB 端口" : "USB 声卡占用 USB 端口";
        shelf_otg_set_usb_claim(true, reason);
    } else {
        shelf_otg_set_usb_claim(false, NULL);
        shelf_otg_set_mtp_drp(true);
    }
    unsigned int rate = shelf_mtp_get_rate();
    if (mtp_udc_bound() && g_active_dac == with_dac && g_active_mtp == with_mtp) {
        mtp_trace("apply: already active");
        if (with_dac) (void) shelf_usb_dac_start(rate);
        return true;
    }

    if (with_mtp && (access(MTP_BIN, X_OK) != 0 || access(MTP_CONF, R_OK) != 0)) {
        shelf_log("mtp: missing %s or %s", MTP_BIN, MTP_CONF);
        mtp_trace("apply: missing MTP binaries");
        if (!mtp_udc_bound()) shelf_otg_set_usb_claim(false, NULL);
        return false;
    }

    mtp_trace("apply: stop old mode");
    (void) mtp_stop_internal();
    mtp_unbind_bound_gadgets();
    if (access(MTP_ROLE_PATH, F_OK) == 0) shelf_net_write_file(MTP_ROLE_PATH, "NormalDRP\n");
    mtp_trace("apply: old mode torn down");

    bool setup = mtp_setup_gadget(with_dac, with_mtp, rate);
    mtp_trace("apply: setup=%d", setup ? 1 : 0);
    bool spawned = with_mtp ? (setup && mtp_spawn_umtprd()) : setup;
    mtp_trace("apply: spawned=%d", spawned ? 1 : 0);
    int procs = 0;
    if (with_mtp) {
        for (int i = 0; i < 60; i++) {
            procs = shelf_proc_count("umtprd");
            if (procs > 0) break;
            usleep(50000);
        }
    }
    bool ready = with_mtp ? (spawned && procs > 0 && mtp_wait_descriptors()) : setup;
    mtp_trace("apply: ready=%d procs=%d", ready ? 1 : 0, procs);
    bool bound = ready && mtp_bind_udc();
    mtp_trace("apply: bound=%d", bound ? 1 : 0);
    for (int i = 0; i < 40; i++) {
        bool active_now = bound && mtp_udc_bound();
        if (with_mtp)
            active_now = active_now && access(MTP_FFS_DIR "/ep0", F_OK) == 0 &&
                         shelf_proc_count("umtprd") > 0;
        if (with_dac) active_now = active_now && mtp_uac_present() && mtp_hid_present();
        if (active_now) {
            g_active_dac = with_dac;
            g_active_mtp = with_mtp;
            if (with_dac) (void) shelf_usb_hid_ensure_node();
            bool bridge = with_dac ? shelf_usb_dac_start(rate) : true;
            mtp_trace("apply: active bridge=%d", bridge ? 1 : 0);
            shelf_log("mtp: enabled dac=%d mtp=%d rate=%u (setup=%d umtprd=%d ready=%d bound=%d bridge=%d)",
                      with_dac ? 1 : 0, with_mtp ? 1 : 0, rate,
                      setup ? 1 : 0, procs, ready ? 1 : 0, bound ? 1 : 0,
                      bridge ? 1 : 0);
            return true;
        }
        usleep(50000);
    }

    mtp_trace("apply: FAILED dac=%d mtp=%d setup=%d spawned=%d procs=%d ready=%d bound=%d uac=%d hid=%d ffs=%d",
              with_dac ? 1 : 0, with_mtp ? 1 : 0, setup ? 1 : 0, spawned ? 1 : 0,
              procs, ready ? 1 : 0, bound ? 1 : 0,
              mtp_uac_present() ? 1 : 0, mtp_hid_present() ? 1 : 0,
              access(MTP_FFS_DIR "/ep0", F_OK) == 0 ? 1 : 0);
    shelf_log("mtp: enable failed dac=%d mtp=%d (setup=%d spawned=%d umtprd=%d ready=%d bound=%d uac=%d hid=%d ffs=%d)",
              with_dac ? 1 : 0, with_mtp ? 1 : 0, setup ? 1 : 0, spawned ? 1 : 0,
              procs, ready ? 1 : 0, bound ? 1 : 0,
              mtp_uac_present() ? 1 : 0, mtp_hid_present() ? 1 : 0,
              access(MTP_FFS_DIR "/ep0", F_OK) == 0 ? 1 : 0);
    mtp_log_failure();
    (void) mtp_stop_internal();
    shelf_otg_set_mtp_drp(false);
    shelf_otg_set_usb_claim(false, NULL);
    return false;
}

static bool mtp_disable_internal(void)
{
    bool ok = mtp_stop_internal();
    if (ok || !mtp_udc_bound()) {
        shelf_otg_set_mtp_drp(false);
        shelf_otg_set_usb_claim(false, NULL);
    }
    shelf_log("mtp: disabled stopped=%d bound=%d", ok ? 1 : 0, mtp_udc_bound() ? 1 : 0);
    if (ok) shelf_audio_command("rescan");
    return ok;
}

static void mtp_set_desired_locked(bool dac, bool mtp, const char * message)
{
    g_want_dac = dac;
    g_want_mtp = mtp;
    ++g_gen;
    g_state.enabled = dac || mtp;
    g_state.dac = dac;
    g_state.mtp = mtp;
    g_state.busy = true;
    snprintf(g_state.message, sizeof(g_state.message), "%s", message ? message : "");
    g_state.seq++;
    mtp_start_worker_locked();
}

void shelf_mtp_stop_for_other_mode(void)
{
    if (!g_inited) shelf_mtp_init();
    pthread_mutex_lock(&g_lock);
    bool need = g_want_dac || g_want_mtp || g_state.enabled || g_state.active || g_worker_active;
    if (need) {
        g_want_dac = false;
        g_want_mtp = false;
        ++g_gen;
        g_state.enabled = false;
        g_state.dac = false;
        g_state.mtp = false;
        g_state.busy = true;
        snprintf(g_state.message, sizeof(g_state.message), "正在关闭 USB 模式…");
        g_state.seq++;
        mtp_start_worker_locked();
    }
    pthread_mutex_unlock(&g_lock);
    if (!need) return;

    for (int i = 0; i < 100; i++) {
        shelf_mtp_state_t st;
        shelf_mtp_get_state(&st);
        if (!st.busy && !st.active) return;
        usleep(100000);
    }
    if (mtp_udc_bound() || shelf_proc_count("umtprd") > 0) {
        (void) mtp_disable_internal();
        pthread_mutex_lock(&g_lock);
        g_want_dac = false;
        g_want_mtp = false;
        g_state.enabled = false;
        g_state.dac = false;
        g_state.mtp = false;
        g_state.active = false;
        g_state.busy = false;
        snprintf(g_state.message, sizeof(g_state.message), "未开启");
        g_state.seq++;
        pthread_mutex_unlock(&g_lock);
    }
}

static void * mtp_worker(void * arg)
{
    (void) arg;
    for (;;) {
        pthread_mutex_lock(&g_lock);
        bool want_dac = g_want_dac;
        bool want_mtp = g_want_mtp;
        bool want = want_dac || want_mtp;
        uint64_t gen = g_gen;
        pthread_mutex_unlock(&g_lock);

        mtp_trace("worker: want dac=%d mtp=%d", want_dac ? 1 : 0, want_mtp ? 1 : 0);
        bool ok = want ? mtp_apply_mode(want_dac, want_mtp) : mtp_disable_internal();
        mtp_trace("worker: apply done ok=%d", ok ? 1 : 0);

        pthread_mutex_lock(&g_lock);
        if (gen != g_gen) {
            /* A newer toggle arrived while the slow transition ran. */
            pthread_mutex_unlock(&g_lock);
            continue;
        }
        if (want) {
            if (ok) {
                g_state.enabled = true;
                g_state.dac = want_dac;
                g_state.mtp = want_mtp;
                g_state.active = true;
                g_state.message[0] = '\0';
                if (want_dac && want_mtp)
                    snprintf(g_state.message, sizeof(g_state.message),
                             "已开启：USB 声卡 + 文件传输");
                else if (want_dac)
                    snprintf(g_state.message, sizeof(g_state.message), "已开启：仅 USB 声卡");
                else
                    snprintf(g_state.message, sizeof(g_state.message),
                             "已开启：仅 MTP 文件传输");
            } else {
                g_state.enabled = false;
                g_state.dac = false;
                g_state.mtp = false;
                g_state.active = false;
                g_want_dac = false;
                g_want_mtp = false;
                snprintf(g_state.message, sizeof(g_state.message),
                         "开启失败，请检查 USB 连接后重试");
            }
        } else {
            if (ok) {
                g_state.enabled = false;
                g_state.dac = false;
                g_state.mtp = false;
                g_state.active = false;
                snprintf(g_state.message, sizeof(g_state.message), "未开启");
            } else {
                g_state.enabled = true;
                g_state.dac = g_want_dac;
                g_state.mtp = g_want_mtp;
                g_state.active = mtp_udc_bound();
                snprintf(g_state.message, sizeof(g_state.message), "关闭失败，请重试");
            }
        }
        g_state.busy = false;
        g_state.seq++;
        g_worker_active = false;
        pthread_mutex_unlock(&g_lock);
        return NULL;
    }
}

static void mtp_start_worker_locked(void)
{
    if (g_worker_active) return;
    g_worker_active = true;
    pthread_t th;
    if (pthread_create(&th, NULL, mtp_worker, NULL) == 0) {
        pthread_detach(th);
    } else {
        g_worker_active = false;
        g_state.busy = false;
        state_set_message("无法启动 USB 任务");
    }
}

void shelf_mtp_init(void)
{
    pthread_mutex_lock(&g_lock);
    if (g_inited) {
        pthread_mutex_unlock(&g_lock);
        return;
    }
    g_inited = true;
    g_want_dac = false;
    g_want_mtp = false;
    g_active_dac = false;
    g_active_mtp = false;
    g_usb_rate = mtp_rate_load();
    memset(&g_state, 0, sizeof(g_state));
    snprintf(g_state.message, sizeof(g_state.message), "未开启");
    g_state.seq++;
    bool want_mtp = mtp_pref_load();
    shelf_adb_state_t ast;
    shelf_adb_get_state(&ast);
    if (want_mtp && !ast.enabled && !ast.busy) {
        mtp_set_desired_locked(false, true, "正在开启 MTP 文件传输…");
    }
    pthread_mutex_unlock(&g_lock);
}

void shelf_mtp_set_enabled(bool enabled)
{
    if (!g_inited) shelf_mtp_init();
    pthread_mutex_lock(&g_lock);
    bool switching = g_state.active || g_state.busy;
    const char * msg = enabled
        ? (switching ? "正在切换 USB 模式…" : "正在开启 USB 声卡 + 文件传输…")
        : (switching ? "正在切换 USB 模式…" : "正在关闭 USB 模式…");
    if (!enabled) msg = "正在关闭 USB 模式…";
    mtp_set_desired_locked(enabled, enabled, msg);
    pthread_mutex_unlock(&g_lock);
}

void shelf_mtp_set_dac(bool enabled)
{
    if (!g_inited) shelf_mtp_init();
    pthread_mutex_lock(&g_lock);
    mtp_trace("toggle: dac=%d (want dac=%d mtp=%d active=%d busy=%d)",
              enabled ? 1 : 0, g_want_dac ? 1 : 0, g_want_mtp ? 1 : 0,
              g_state.active ? 1 : 0, g_state.busy ? 1 : 0);
    bool mtp = g_want_mtp;
    bool switching = g_state.active || g_state.busy;
    const char * msg;
    if (switching) msg = "正在切换 USB 模式…";
    else if (!enabled && !mtp) msg = "正在关闭 USB 模式…";
    else if (!enabled) msg = "正在切换 USB 模式…";
    else msg = mtp ? "正在开启 USB 声卡 + 文件传输…" : "正在开启 USB 声卡…";
    mtp_set_desired_locked(enabled, mtp, msg);
    pthread_mutex_unlock(&g_lock);
}

void shelf_mtp_set_mtp(bool enabled)
{
    if (!g_inited) shelf_mtp_init();
    pthread_mutex_lock(&g_lock);
    mtp_trace("toggle: mtp=%d (want dac=%d mtp=%d active=%d busy=%d)",
              enabled ? 1 : 0, g_want_dac ? 1 : 0, g_want_mtp ? 1 : 0,
              g_state.active ? 1 : 0, g_state.busy ? 1 : 0);
    bool dac = g_want_dac;
    bool switching = g_state.active || g_state.busy;
    const char * msg;
    if (switching) msg = "正在切换 USB 模式…";
    else if (!enabled && !dac) msg = "正在关闭 USB 模式…";
    else if (!enabled) msg = "正在切换 USB 模式…";
    else msg = dac ? "正在开启 USB 声卡 + 文件传输…" : "正在开启 MTP 文件传输…";
    mtp_pref_save(enabled);
    mtp_set_desired_locked(dac, enabled, msg);
    pthread_mutex_unlock(&g_lock);
}

#else /* HOST_PREVIEW */

static bool mtp_pref_load(void)
{
    char path[512], line[64];
    bool enabled = true; /* Default: MTP ON, USB DAC OFF */
    shelf_path(path, sizeof(path), "/mtp.cfg");
    FILE * f = fopen(path, "r");
    if (f) {
        while (fgets(line, sizeof(line), f)) {
            int v = 0;
            if (sscanf(line, "mtp=%d", &v) == 1) enabled = (v != 0);
        }
        fclose(f);
    }
    return enabled;
}

static void mtp_pref_save(bool enabled)
{
    char path[512], tmp[540];
    shelf_path(path, sizeof(path), "/mtp.cfg");
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE * f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "# shelf MTP file transfer\nmtp=%d\n", enabled ? 1 : 0);
    fflush(f);
    int fd = fileno(f);
    if (fd >= 0) fsync(fd);
    fclose(f);
    if (rename(tmp, path) != 0) unlink(tmp);
}

static unsigned int mtp_rate_load(void)
{
    return 48000;
}

static void mtp_rate_save(unsigned int rate)
{
    (void) rate;
}

static void mtp_preview_apply_locked(bool dac, bool mtp)
{
    g_want_dac = dac;
    g_want_mtp = mtp;
    g_state.enabled = dac || mtp;
    g_state.dac = dac;
    g_state.mtp = mtp;
    g_state.active = dac || mtp;
    g_state.busy = false;
    if (dac && mtp)
        snprintf(g_state.message, sizeof(g_state.message), "已开启：USB 声卡 + 文件传输");
    else if (dac)
        snprintf(g_state.message, sizeof(g_state.message), "已开启：仅 USB 声卡");
    else if (mtp)
        snprintf(g_state.message, sizeof(g_state.message), "已开启：仅 MTP 文件传输");
    else
        snprintf(g_state.message, sizeof(g_state.message), "未开启");
    g_state.seq++;
}

void shelf_mtp_init(void)
{
    pthread_mutex_lock(&g_lock);
    if (g_inited) {
        pthread_mutex_unlock(&g_lock);
        return;
    }
    g_inited = true;
    g_want_dac = false;
    g_want_mtp = false;
    g_usb_rate = mtp_rate_load();
    memset(&g_state, 0, sizeof(g_state));
    snprintf(g_state.message, sizeof(g_state.message), "未开启");
    g_state.seq++;
    pthread_mutex_unlock(&g_lock);
}

void shelf_mtp_set_enabled(bool enabled)
{
    if (!g_inited) shelf_mtp_init();
    pthread_mutex_lock(&g_lock);
    mtp_preview_apply_locked(enabled, enabled);
    pthread_mutex_unlock(&g_lock);
}

void shelf_mtp_set_dac(bool enabled)
{
    if (!g_inited) shelf_mtp_init();
    pthread_mutex_lock(&g_lock);
    mtp_preview_apply_locked(enabled, g_want_mtp);
    pthread_mutex_unlock(&g_lock);
}

void shelf_mtp_set_mtp(bool enabled)
{
    if (!g_inited) shelf_mtp_init();
    pthread_mutex_lock(&g_lock);
    mtp_preview_apply_locked(g_want_dac, enabled);
    pthread_mutex_unlock(&g_lock);
}

void shelf_mtp_stop_for_other_mode(void)
{
    if (!g_inited) shelf_mtp_init();
    pthread_mutex_lock(&g_lock);
    mtp_preview_apply_locked(false, false);
    pthread_mutex_unlock(&g_lock);
}

void shelf_mtp_preview_set(bool enabled, bool active, bool busy, const char * message)
{
    pthread_mutex_lock(&g_lock);
    g_inited = true;
    g_want_dac = enabled;
    g_want_mtp = enabled;
    g_state.enabled = enabled;
    g_state.dac = enabled;
    g_state.mtp = enabled;
    g_state.active = active;
    g_state.busy = busy;
    snprintf(g_state.message, sizeof(g_state.message), "%s", message ? message : "");
    g_state.seq++;
    pthread_mutex_unlock(&g_lock);
}

#endif

void shelf_mtp_get_state(shelf_mtp_state_t * out)
{
    if (!out) return;
    pthread_mutex_lock(&g_lock);
    *out = g_state;
    pthread_mutex_unlock(&g_lock);
}

bool shelf_mtp_usb_dac_active(void)
{
    pthread_mutex_lock(&g_lock);
    bool active = g_state.active && g_state.dac;
    pthread_mutex_unlock(&g_lock);
    return active;
}

unsigned int shelf_mtp_get_rate(void)
{
    pthread_mutex_lock(&g_lock);
    unsigned int rate = g_usb_rate;
    pthread_mutex_unlock(&g_lock);
    return rate;
}

bool shelf_mtp_set_rate(unsigned int rate)
{
    if (!mtp_rate_valid(rate)) return false;
    if (!g_inited) shelf_mtp_init();
    pthread_mutex_lock(&g_lock);
    g_usb_rate = rate;
    if (g_state.active || g_state.busy) {
        snprintf(g_state.message, sizeof(g_state.message),
                 "采样率已保存，关闭后重新开启生效");
        g_state.seq++;
    }
    pthread_mutex_unlock(&g_lock);
    mtp_rate_save(rate);
    return true;
}
