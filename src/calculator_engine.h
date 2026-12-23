#ifndef CALCULATOR_ENGINE_H
#define CALCULATOR_ENGINE_H

#include <stdbool.h>

#define CALC_EXPR_MAX 128
#define CALC_RESULT_MAX 64

typedef struct {
    char expr[CALC_EXPR_MAX];
    char result[CALC_RESULT_MAX];
    bool has_result;
    bool error;
} calculator_t;

void calculator_init(calculator_t * c);
void calculator_clear(calculator_t * c);
void calculator_digit(calculator_t * c, char digit);
void calculator_dot(calculator_t * c);
void calculator_operator(calculator_t * c, char op);
void calculator_open_paren(calculator_t * c);
void calculator_close_paren(calculator_t * c);
void calculator_percent(calculator_t * c);
void calculator_equals(calculator_t * c);
void calculator_backspace(calculator_t * c);

const char * calculator_expression(const calculator_t * c);
const char * calculator_result_text(const calculator_t * c);
bool calculator_has_result(const calculator_t * c);
bool calculator_is_error(const calculator_t * c);
const char * calculator_display(const calculator_t * c);

#endif
