#include "calculator_engine.h"

#include <stdio.h>
#include <string.h>

static int failures;

static void press(calculator_t * c, const char * keys)
{
    for (const char * p = keys; *p; p++) {
        if (*p >= '0' && *p <= '9') calculator_digit(c, *p);
        else if (*p == '.') calculator_dot(c);
        else if (*p == '+') calculator_operator(c, '+');
        else if (*p == '-') calculator_operator(c, '-');
        else if (*p == '*') calculator_operator(c, '*');
        else if (*p == '/') calculator_operator(c, '/');
        else if (*p == '=') calculator_equals(c);
        else if (*p == '!') calculator_toggle_sign(c);
        else if (*p == '<') calculator_backspace(c);
        else if (*p == 'C') calculator_clear(c);
    }
}

static void expect(calculator_t * c, const char * keys, const char * want)
{
    press(c, keys);
    const char * got = calculator_display(c);
    if (strcmp(got, want) != 0) {
        fprintf(stderr, "FAIL keys='%s' got='%s' want='%s'\n", keys, got, want);
        failures++;
    } else {
        printf("ok: '%s' -> %s\n", keys, got);
    }
}

int main(void)
{
    calculator_t c;
    calculator_init(&c);
    expect(&c, "12+3=", "15");
    calculator_clear(&c);
    expect(&c, "5*6=", "30");
    calculator_clear(&c);
    expect(&c, "8/2=", "4");
    calculator_clear(&c);
    expect(&c, "2.5+1.25=", "3.75");
    calculator_clear(&c);
    expect(&c, "1/0=", "Error");
    expect(&c, "7", "7");
    calculator_clear(&c);
    expect(&c, "7+8*2=", "30");
    calculator_clear(&c);
    expect(&c, "123<", "12");
    calculator_clear(&c);
    expect(&c, "5!", "-5");
    calculator_clear(&c);
    expect(&c, "9-5!", "-5");
    calculator_clear(&c);
    expect(&c, "8/2=", "4");
    expect(&c, "+3=", "7");
    return failures ? 1 : 0;
}
