#ifndef SHELF_CRASH_H
#define SHELF_CRASH_H

#include <stdbool.h>
#include <stdint.h>

/* Install async-signal-safe crash handler (SIGSEGV/SIGABRT/SIGBUS/SIGILL/SIGFPE)
 * with an alternate signal stack. Writes crash dumps with MIPS32 EPC/RA/SP,
 * stack words, memory info, and recent breadcrumbs to <root>/crash.log. */
void shelf_crash_install(const char * proc_name);

/* Record a lightweight breadcrumb into an in-memory 32-entry ring buffer
 * (included automatically in signal crashes and watchdog hang dumps). */
void shelf_crash_note(const char * tag, const char * detail);

/* Main-thread hang detector (used by the shelf UI process). If the main loop
 * fails to kick for timeout_ms while unpaused, writes a hang report + memory
 * snapshot + breadcrumbs to <root>/crash.log. */
void shelf_watchdog_start(uint32_t timeout_ms);
void shelf_watchdog_kick(const char * stage);
void shelf_watchdog_set_paused(bool paused);

/* Unclean-reboot / sudden kernel reset forensics (called once on shelf boot).
 * Detects whether the previous session terminated without clean shutdown/reboot
 * and archives last session state, kernel reset cause / pstore / dmesg clues,
 * and shelf.log tail into <root>/crash.log. */
void shelf_crash_boot_check(void);
void shelf_crash_update_session(const char * event);
void shelf_crash_mark_clean_exit(void);

#endif
