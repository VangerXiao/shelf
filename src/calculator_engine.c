#include "calculator_engine.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void set_error(calculator_t * c)
{
    snprintf(c->entry, sizeof(c->entry), "Error");
    c->acc = 0.0;
    c->pending_op = 0;
    c->fresh = true;
    c->error = true;
}

static bool set_value(calculator_t * c, double value)
{
    if (!isfinite(value)) {
        set_error(c);
        return false;
    }
    snprintf(c->entry, sizeof(c->entry), "%.10g", value);
    if (strcmp(c->entry, "-0") == 0)
        snprintf(c->entry, sizeof(c->entry), "0");
    c->error = false;
    return true;
}

static bool apply_pending(calculator_t * c, double rhs)
{
    double r = 0.0;
    switch (c->pending_op) {
    case '+': r = c->acc + rhs; break;
    case '-': r = c->acc - rhs; break;
    case '*': r = c->acc * rhs; break;
    case '/':
        if (rhs == 0.0) {
            set_error(c);
            return false;
        }
        r = c->acc / rhs;
        break;
    default:
        r = rhs;
        break;
    }
    if (!isfinite(r)) {
        set_error(c);
        return false;
    }
    c->acc = r;
    return set_value(c, r);
}

void calculator_init(calculator_t * c)
{
    memset(c, 0, sizeof(*c));
    snprintf(c->entry, sizeof(c->entry), "0");
    c->fresh = true;
}

void calculator_clear(calculator_t * c)
{
    calculator_init(c);
}

void calculator_digit(calculator_t * c, char digit)
{
    if (digit < '0' || digit > '9') return;
    if (c->error)
        calculator_clear(c);
    if (c->fresh) {
        snprintf(c->entry, sizeof(c->entry), "0");
        c->fresh = false;
    }
    size_t n = strlen(c->entry);
    if (n == 0) {
        snprintf(c->entry, sizeof(c->entry), "%c", digit);
    } else if (strcmp(c->entry, "0") == 0) {
        snprintf(c->entry, sizeof(c->entry), "%c", digit);
    } else if (strcmp(c->entry, "-0") == 0) {
        if (digit == '0')
            return;
        snprintf(c->entry, sizeof(c->entry), "-%c", digit);
    } else if (n + 1 < sizeof(c->entry)) {
        c->entry[n] = digit;
        c->entry[n + 1] = '\0';
    }
}

void calculator_dot(calculator_t * c)
{
    if (c->error)
        calculator_clear(c);
    if (c->fresh) {
        snprintf(c->entry, sizeof(c->entry), "0.");
        c->fresh = false;
        return;
    }
    if (strchr(c->entry, '.') == NULL) {
        size_t n = strlen(c->entry);
        if (n + 1 < sizeof(c->entry)) {
            c->entry[n] = '.';
            c->entry[n + 1] = '\0';
        }
    }
}

void calculator_operator(calculator_t * c, char op)
{
    if (c->error) return;
    if (op != '+' && op != '-' && op != '*' && op != '/') return;

    if (c->pending_op) {
        if (c->fresh) {
            c->pending_op = op;
            return;
        }
        double rhs = strtod(c->entry, NULL);
        if (!apply_pending(c, rhs)) return;
    } else {
        c->acc = strtod(c->entry, NULL);
    }
    c->pending_op = op;
    c->fresh = true;
}

void calculator_equals(calculator_t * c)
{
    if (c->error) return;
    if (c->pending_op) {
        double rhs = strtod(c->entry, NULL);
        if (!apply_pending(c, rhs)) return;
        c->pending_op = 0;
    } else {
        set_value(c, strtod(c->entry, NULL));
    }
    c->fresh = true;
}

void calculator_backspace(calculator_t * c)
{
    if (c->error) return;
    size_t n = strlen(c->entry);
    if (n > 1) {
        c->entry[n - 1] = '\0';
        if (strcmp(c->entry, "-") == 0 || c->entry[0] == '\0')
            snprintf(c->entry, sizeof(c->entry), "0");
    } else {
        snprintf(c->entry, sizeof(c->entry), "0");
    }
    c->fresh = false;
}

void calculator_toggle_sign(calculator_t * c)
{
    if (c->error) return;
    if (c->fresh && c->pending_op) {
        snprintf(c->entry, sizeof(c->entry), "-0");
        c->fresh = false;
        return;
    }
    c->fresh = false;

    if (c->entry[0] == '-') {
        memmove(c->entry, c->entry + 1, strlen(c->entry));
    } else if (strlen(c->entry) + 1 < sizeof(c->entry)) {
        size_t n = strlen(c->entry);
        memmove(c->entry + 1, c->entry, n + 1);
        c->entry[0] = '-';
    }
}

const char * calculator_display(const calculator_t * c)
{
    return c->entry;
}
