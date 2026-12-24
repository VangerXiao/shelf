#ifndef SHELF_PYMO_EMU_H
#define SHELF_PYMO_EMU_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

extern int g_emu_logical_w;
extern int g_emu_logical_h;
extern int g_emu_target_w;
extern int g_emu_target_h;
extern uint16_t * g_emu_target;

void emu_log(const char * fmt, ...);

bool emu_backend_init(int logical_w, int logical_h, int target_w, int target_h,
                      const char * gamedir);
void emu_backend_shutdown(void);
void emu_target_clear(void);

void emu_input_init(void);
void emu_input_poll(void);
void emu_input_shutdown(void);
void emu_request_exit(void);
bool emu_exit_requested(void);
uint64_t emu_now_ms(void);

#endif
