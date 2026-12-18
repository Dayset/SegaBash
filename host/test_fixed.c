/* Compare solver arithmetic to a wide reference, including its two
 * different tie rules and the quantized divisor used by DIVS. */
#include <stdio.h>
#include <stdlib.h>
#include "physics.h"

static void check(const char *name, fx a, fx b, fx got, int64_t expected)
{
    if (got != expected) {
        fprintf(stderr, "%s(%ld,%ld) got %ld expected %ld\n",
                name, (long)a, (long)b, (long)got, (long)expected);
        exit(1);
    }
}

static void pair(fx a, fx b)
{
    int64_t x = a, y = b;
    int64_t ax = llabs(x), ay = llabs(y);
    int64_t p = x * y, q;
    int fast = ax <= 16 * 65536 && ay <= 16 * 65536;
    int64_t rounded = (llabs(p) + ((p < 0 && fast) ? 32767 : 32768)) / 65536;
    if (p < 0) rounded = -rounded;
    if (rounded >= INT32_MIN && rounded <= INT32_MAX)
        check("mul", a, b, fx_mul(a, b), rounded);

    if (!b) q = 0;
    else if (ax <= 262144 && ay >= 1310 && ay <= 262144 && ax <= 8 * ay) {
        int64_t divisor = y >= 0 ? y / 256 : -((ay + 255) / 256);
        q = (x / divisor) * 256;
    } else q = x * 65536 / y;
    if (q >= INT32_MIN && q <= INT32_MAX)
        check("div", a, b, fx_div(a, b), q);
}

static fx sample(int span)
{
    static uint32_t state = 0x5e9a1234u;
    state = 1664525u * state + 1013904223u;
    return (fx)((state >> 1) % (2u * span + 1u)) - span;
}

int main(void)
{
    static const fx edge[] = {
        INT32_MIN, -1048577, -1048576, -262145, -262144, -65536,
        -32768, -10481, -10480, -1311, -1310, -1309, -257, -256,
        -255, -1, 0, 1, 255, 256, 257, 1309, 1310, 1311, 10480,
        10481, 32768, 65536, 262144, 262145, 1048576, 1048577, INT32_MAX
    };
    unsigned i, j;
    check("from_int", -32768, 0, FX_FROM_INT(-32768), INT32_MIN);
    check("from_int", 32767, 0, FX_FROM_INT(32767), 2147418112);
    for (i = 0; i < sizeof edge / sizeof *edge; ++i)
        for (j = 0; j < sizeof edge / sizeof *edge; ++j)
            pair(edge[i], edge[j]);
    for (i = 0; i < 100000; ++i) {
        int span = i % 2 ? 262144 : 2097152;
        fx a = sample(span);
        fx b = sample(span);
        pair(a, b);
    }
    puts("Fixed-point reference checks passed");
    return 0;
}
