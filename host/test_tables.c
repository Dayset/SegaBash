/* ROM lookup tables must hold exactly what the code computed before. */
#include <stdio.h>
#include <stdint.h>
#include "../src/rom_tables.h"
typedef int16_t I;
I sb_sin16_interp(I a);
I sb_sin16_table(I a);

int main(void)
{
    int a, x, y, bad = 0;
    for (a = 0; a <= 90 * 64; a++)
        if (sb_sin16_interp((I)a) != sb_sin16_table((I)a)) bad++;
    for (x = 0; x < CAPSULE_TABLE; x++)
        for (y = 0; y < CAPSULE_TABLE; y++) {
            int major = x > y ? x : y, minor = x > y ? y : x;
            int angle = minor*100 < major*13 ? 0 : minor*100 < major*41 ? 1 :
                        minor*100 < major*77 ? 2 : 3;
            int len = major + ((3*minor) >> 3);
            int group = len < 8 ? 0 : len < 11 ? 1 : len < 15 ? 2 :
                        len < 20 ? 3 : len < 27 ? 4 : 5;
            int k = group * 7 + (x > y ? angle : 6-angle);
            if (capsule_k[(x << 6) | y] != k || capsule_len[(x << 6) | y] != len) bad++;
        }
    printf("test_tables: %s (%d mismatches)\n", bad ? "FAIL" : "PASS", bad);
    return bad != 0;
}
