#include "calculator_engine.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool is_op(char c)
{
    return c == '+' || c == '-' || c == '*' || c == '/';
}

static bool expr_append(calculator_t * c, const char * s)
{
    size_t n = strlen(c->expr);
    size_t add = strlen(s);
    if (n + add + 1 > sizeof(c->expr)) return false;
    memcpy(c->expr + n, s, add + 1);
    return true;
}

static void reset_result(calculator_t * c)
{
    c->has_result = false;
    c->result[0] = '\0';
    c->error = false;
}

void calculator_init(calculator_t * c)
{
    if (!c) return;
    memset(c, 0, sizeof(*c));
}

void calculator_clear(calculator_t * c)
{
    calculator_init(c);
}

/* Current number token start index (after last operator or parenthesis). */
static size_t number_start(const char * expr, size_t n)
{
    size_t i = n;
    while (i > 0) {
        char ch = expr[i - 1];
        if (ch >= '0' && ch <= '9') { i--; continue; }
        if (ch == '.') { i--; continue; }
        break;
    }
    return i;
}

void calculator_digit(calculator_t * c, char digit)
{
    if (!c || digit < '0' || digit > '9') return;
    if (c->error) calculator_clear(c);
    if (c->has_result) { reset_result(c); c->expr[0] = '\0'; }
    size_t n = strlen(c->expr);
    if (n == 0 || is_op(c->expr[n - 1]) || c->expr[n - 1] == '(') {
        char s[2] = {digit, '\0'};
        expr_append(c, s);
        return;
    }
    if (c->expr[n - 1] == ')' || c->expr[n - 1] == '%') {
        expr_append(c, "*");
        char s[2] = {digit, '\0'};
        expr_append(c, s);
        return;
    }
    size_t start = number_start(c->expr, n);
    const char * token = c->expr + start;
    if (strcmp(token, "0") == 0) {
        if (digit == '0') return;
        c->expr[n - 1] = digit;
        return;
    }
    char s[2] = {digit, '\0'};
    expr_append(c, s);
}

void calculator_dot(calculator_t * c)
{
    if (!c) return;
    if (c->error) calculator_clear(c);
    if (c->has_result) { reset_result(c); c->expr[0] = '\0'; }
    size_t n = strlen(c->expr);
    if (n == 0 || is_op(c->expr[n - 1]) || c->expr[n - 1] == '(') {
        expr_append(c, "0.");
        return;
    }
    if (c->expr[n - 1] == ')' || c->expr[n - 1] == '%') {
        expr_append(c, "*0.");
        return;
    }
    size_t start = number_start(c->expr, n);
    if (memchr(c->expr + start, '.', n - start) != NULL) return;
    expr_append(c, ".");
}

void calculator_operator(calculator_t * c, char op)
{
    if (!c || !is_op(op)) return;
    if (c->error) return;
    if (c->has_result) {
        char old[CALC_RESULT_MAX];
        snprintf(old, sizeof(old), "%s", c->result);
        reset_result(c);
        snprintf(c->expr, sizeof(c->expr), "%s", old);
        size_t n = strlen(c->expr);
        if (n + 1 < sizeof(c->expr)) {
            c->expr[n] = op;
            c->expr[n + 1] = '\0';
        }
        return;
    }
    size_t n = strlen(c->expr);
    if (n == 0) {
        if (op == '-') expr_append(c, "-");
        return;
    }
    char last = c->expr[n - 1];
    if (last == '(') {
        if (op == '-') expr_append(c, "-");
        return;
    }
    if (last == '.') {
        c->expr[n - 1] = op;
        return;
    }
    if (is_op(last)) {
        if (op == '-' && (last == '*' || last == '/')) {
            /* keep a unary minus after a multiplicative operator: 5*-2 */
            if (n + 1 < sizeof(c->expr)) {
                c->expr[n] = op;
                c->expr[n + 1] = '\0';
            }
            return;
        }
        if (last == '-' && (n == 1 || c->expr[n - 2] == '(' ||
                            c->expr[n - 2] == '*' || c->expr[n - 2] == '/'))
            return;
        c->expr[n - 1] = op;
        return;
    }
    char s[2] = {op, '\0'};
    expr_append(c, s);
}

void calculator_open_paren(calculator_t * c)
{
    if (!c) return;
    if (c->error) calculator_clear(c);
    if (c->has_result) { reset_result(c); c->expr[0] = '\0'; }
    size_t n = strlen(c->expr);
    if (n > 0) {
        char last = c->expr[n - 1];
        if ((last >= '0' && last <= '9') || last == ')' || last == '%')
            expr_append(c, "*");
    }
    expr_append(c, "(");
}

void calculator_close_paren(calculator_t * c)
{
    if (!c || c->error || c->has_result) return;
    int open = 0, close = 0;
    for (size_t i = 0; c->expr[i]; i++) {
        if (c->expr[i] == '(') open++;
        else if (c->expr[i] == ')') close++;
    }
    if (open <= close) return;
    size_t n = strlen(c->expr);
    if (n == 0) return;
    char last = c->expr[n - 1];
    if (is_op(last) || last == '(' || last == '.') return;
    expr_append(c, ")");
}

void calculator_percent(calculator_t * c)
{
    if (!c || c->error) return;
    if (c->has_result) {
        char old[CALC_RESULT_MAX];
        snprintf(old, sizeof(old), "%s", c->result);
        reset_result(c);
        snprintf(c->expr, sizeof(c->expr), "%s", old);
    }
    size_t n = strlen(c->expr);
    if (n == 0) return;
    char last = c->expr[n - 1];
    if (last == '.') c->expr[n - 1] = '%';
    else if ((last >= '0' && last <= '9') || last == ')' || last == '%')
        expr_append(c, "%");
}

void calculator_backspace(calculator_t * c)
{
    if (!c) return;
    if (c->error) {
        calculator_clear(c);
        return;
    }
    if (c->has_result) {
        reset_result(c);
    }
    size_t n = strlen(c->expr);
    if (n > 0) c->expr[n - 1] = '\0';
}

/* ------------------------------------------------------------- evaluator */

typedef struct {
    const char * p;
    bool error;
} parser_t;

static void skip_ws(parser_t * ps)
{
    while (*ps->p == ' ' || *ps->p == '\t') ps->p++;
}

static double parse_expression(parser_t * ps);

static double parse_primary(parser_t * ps)
{
    skip_ws(ps);
    if (*ps->p == '(') {
        ps->p++;
        double v = parse_expression(ps);
        skip_ws(ps);
        if (*ps->p == ')') ps->p++;
        else ps->error = true;
        return v;
    }
    const char * start = ps->p;
    bool has_digit = false;
    bool has_dot = false;
    while (*ps->p) {
        char ch = *ps->p;
        if (ch >= '0' && ch <= '9') { has_digit = true; ps->p++; continue; }
        if (ch == '.' && !has_dot) { has_dot = true; ps->p++; continue; }
        break;
    }
    if (!has_digit) {
        ps->error = true;
        return 0.0;
    }
    char buf[64];
    size_t len = (size_t) (ps->p - start);
    if (len >= sizeof(buf)) {
        ps->error = true;
        return 0.0;
    }
    memcpy(buf, start, len);
    buf[len] = '\0';
    return strtod(buf, NULL);
}

static double parse_unary(parser_t * ps)
{
    skip_ws(ps);
    if (*ps->p == '+') {
        ps->p++;
        return parse_unary(ps);
    }
    if (*ps->p == '-') {
        ps->p++;
        return -parse_unary(ps);
    }
    double v = parse_primary(ps);
    for (;;) {
        skip_ws(ps);
        if (*ps->p == '%') {
            ps->p++;
            v /= 100.0;
        } else {
            break;
        }
    }
    return v;
}

static double parse_term(parser_t * ps)
{
    double v = parse_unary(ps);
    for (;;) {
        skip_ws(ps);
        char op = *ps->p;
        if (op != '*' && op != '/') break;
        ps->p++;
        double rhs = parse_unary(ps);
        if (ps->error) return 0.0;
        if (op == '*') {
            v *= rhs;
        } else {
            if (rhs == 0.0) {
                ps->error = true;
                return 0.0;
            }
            v /= rhs;
        }
        if (!isfinite(v)) {
            ps->error = true;
            return 0.0;
        }
    }
    return v;
}

static double parse_expression(parser_t * ps)
{
    double v = parse_term(ps);
    for (;;) {
        skip_ws(ps);
        char op = *ps->p;
        if (op != '+' && op != '-') break;
        ps->p++;
        double rhs = parse_term(ps);
        if (ps->error) return 0.0;
        v = (op == '+') ? v + rhs : v - rhs;
        if (!isfinite(v)) {
            ps->error = true;
            return 0.0;
        }
    }
    return v;
}

static bool evaluate(const char * expr, char * out, size_t out_size)
{
    char padded[CALC_EXPR_MAX + 24];
    size_t n = strlen(expr);
    if (n == 0 || n + 2 >= sizeof(padded)) return false;
    memcpy(padded, expr, n);
    padded[n] = '\0';
    int open = 0, close = 0;
    for (size_t i = 0; i < n; i++) {
        if (padded[i] == '(') open++;
        else if (padded[i] == ')') close++;
    }
    if (close > open) return false;
    int missing = open - close;
    if (missing > 16) return false;
    for (int i = 0; i < missing; i++) padded[n++] = ')';
    padded[n] = '\0';

    parser_t ps = { padded, false };
    double v = parse_expression(&ps);
    skip_ws(&ps);
    if (ps.error || *ps.p != '\0' || !isfinite(v)) return false;
    if (fabs(v) < 1e-15) v = 0.0;
    char buf[64];
    snprintf(buf, sizeof(buf), "%.10g", v);
    if (strcmp(buf, "-0") == 0) snprintf(buf, sizeof(buf), "0");
    if (strlen(buf) >= out_size) return false;
    snprintf(out, out_size, "%s", buf);
    return true;
}

void calculator_equals(calculator_t * c)
{
    if (!c) return;
    if (c->error || c->has_result) return;
    if (!c->expr[0]) return;
    char res[CALC_RESULT_MAX];
    if (evaluate(c->expr, res, sizeof(res))) {
        snprintf(c->result, sizeof(c->result), "%s", res);
        c->has_result = true;
        c->error = false;
    } else {
        snprintf(c->result, sizeof(c->result), "Error");
        c->has_result = false;
        c->error = true;
    }
}

const char * calculator_expression(const calculator_t * c)
{
    if (!c) return "";
    return c->expr;
}

const char * calculator_result_text(const calculator_t * c)
{
    if (!c) return "";
    return c->result;
}

bool calculator_has_result(const calculator_t * c)
{
    return c && c->has_result;
}

bool calculator_is_error(const calculator_t * c)
{
    return c && c->error;
}

const char * calculator_display(const calculator_t * c)
{
    if (!c) return "0";
    if (c->error) return "Error";
    if (c->has_result) return c->result;
    return c->expr[0] ? c->expr : "0";
}
