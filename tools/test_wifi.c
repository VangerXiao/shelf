/* Build with -DHOST_PREVIEW for the WPA-PSK vectors, or without it to
 * exercise the background WiFi poll worker's startup/snapshot path. */
#include "shelf_wifi.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

#ifdef HOST_PREVIEW
static int failures;

static void psk_case(const char * pass, const char * ssid, const char * want)
{
    char out[65] = "";
    bool ok = shelf_wifi_preview_psk(pass, ssid, out);
    if (!ok || strcmp(out, want) != 0) {
        fprintf(stderr, "FAIL %s/%s -> %s\n", pass, ssid, out);
        failures++;
    } else {
        printf("ok: %s/%s -> %s\n", pass, ssid, out);
    }
}

int main(void)
{
    psk_case("password", "IEEE",
             "f42c6fc52df0ebef9ebb4b90b38a5f902e83fe1b135a70e23aed762e9710a12e");
    psk_case("ThisIsAPassword", "ThisIsASSID",
             "0dc0d6eb90555ed6419756b9a15ec3e3209b63df707dd508d14581f8982721af");
    return failures ? 1 : 0;
}
#else
int main(void)
{
    shelf_wifi_init();
    sleep(1);
    shelf_wifi_state_t st;
    shelf_wifi_get_state(&st);
    printf("enabled=%d seq=%u aps=%d\n", st.enabled ? 1 : 0, st.seq, st.ap_count);
    return 0;
}
#endif
