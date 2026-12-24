#ifndef SHELF_ONS_H
#define SHELF_ONS_H

#include <stdbool.h>

/* An ONScripter game directory (contains nscript.dat / 0.txt / etc.). */
bool shelf_ons_is_game_dir(const char * dir);
bool shelf_ons_launch(const char * gamedir);

#endif
