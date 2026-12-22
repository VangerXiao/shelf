#ifndef CALCULATOR_ENGINE_H
#define CALCULATOR_ENGINE_H

#include <stdbool.h>

#define CALC_ENTRY_MAX 32

typedef struct {
    char entry[CALC_ENTRY_MAX];
    double acc;
    char pending_op;
    bool fresh;
    bool error;
} calculator_t;

void calculator_init(calculator_t * c);
void calculator_clear(calculator_t * c);
void calculator_digit(calculator_t * c, char digit);
void calculator_dot(calculator_t * c);
void calculator_operator(calculator_t * c, char op);
void calculator_equals(calculator_t * c);
void calculator_backspace(calculator_t * c);
void calculator_toggle_sign(calculator_t * c);
const char * calculator_display(const calculator_t * c);

#endif
