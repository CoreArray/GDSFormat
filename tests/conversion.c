/*
 * conversion.c -- real numbers read as integers are rounded, also the last
 * one to three values and with a selection: before gdsfmt 1.50.3, the last
 * values were truncated, and the values after a selected one were skipped.
 *
 * Part of libcorearray. LGPL-3.
 */
#include "corearray.h"

#include <stdio.h>
#include <string.h>

#define N 11  /* not a multiple of 4 */

static int failures = 0;

#define CHECK(cond, ...) \
    do { if (!(cond)) { failures++; printf("FAIL: "); printf(__VA_ARGS__); \
        printf("\n"); } } while (0)

/* rounded half away from zero, as round() (without libm) */
static long rnd(double x)
{
    return (long)((x < 0) ? (x - 0.5) : (x + 0.5));
}

int main(void)
{
    static const char *const storage[] = { "float32", "float64" };
    gds_file_t *f = gds_open("conversion.gds", GDS_CREATE);
    double v[N];
    int i, k;

    for (i = 0; i < N; i++) v[i] = (i % 2) ? i + 0.6 : -(i + 0.6);
    for (k = 0; k < 2; k++)
    {
        gds_node_t *x = gds_add_array(gds_root(f), storage[k], storage[k]);
        int32_t got[N], st = 0, len = N;
        int16_t got16[N];
        uint8_t m[N];
        const uint8_t *sel[1];
        int n;

        gds_append(x, v, N, GDS_SV_FLOAT64);
        memset(got, 0, sizeof(got));
        CHECK(gds_read_data(x, got, N, GDS_SV_INT32) == 0, "%s: read", storage[k]);
        for (i = 0; i < N; i++)
            CHECK(got[i] == (int32_t)rnd(v[i]), "%s: element %d is %d, not %ld",
                storage[k], i, got[i], rnd(v[i]));
        CHECK(gds_read_data(x, got16, N, GDS_SV_INT16) == 0, "%s: read int16", storage[k]);
        for (i = 0; i < N; i++)
            CHECK(got16[i] == (int16_t)rnd(v[i]), "%s: int16 element %d", storage[k], i);

        /* every other element, and the last three */
        for (i = 0; i < N; i++) m[i] = (i % 2 == 0) || (i >= N - 3);
        sel[0] = m;
        memset(got, 0, sizeof(got));
        CHECK(gds_read_data_sel(x, &st, &len, sel, got, N, GDS_SV_INT32) == 0,
            "%s: selection", storage[k]);
        for (i = 0, n = 0; i < N; i++)
        {
            if (!m[i]) continue;
            CHECK(got[n] == (int32_t)rnd(v[i]), "%s: selected element %d is %d, not %ld",
                storage[k], i, got[n], rnd(v[i]));
            n++;
        }
    }
    gds_close(f);
    remove("conversion.gds");
    if (failures)
    {
        printf("%d failure(s)\n", failures);
        return 1;
    }
    printf("conversion: ok\n");
    return 0;
}
