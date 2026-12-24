#ifndef SHELF_ONS_PLATFORM_H
#define SHELF_ONS_PLATFORM_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void ons_plat_shutdown(void);
void ons_plat_present(const void *pixels, int w, int h, int pitch);
void ons_plat_pump_input(void);
int ons_plat_exit_requested(void);
void ons_plat_log(const char *fmt, ...);
uint64_t ons_plat_now_ms(void);

#ifdef __cplusplus
}
#endif

#endif
