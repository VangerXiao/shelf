#ifndef SHELF_PYMO_H
#define SHELF_PYMO_H

#include <stdbool.h>

/* A .pymo game directory (contains gameconfig.txt). */
bool shelf_pymo_is_game_dir(const char * dir);
bool shelf_pymo_launch(const char * gamedir);

#endif
