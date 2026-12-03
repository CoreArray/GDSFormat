/* Round-trips an array through every compression method, which exercises the
 * system zlib, lz4 and liblzma, and reads a block from the middle of each
 * compressed array.
 *
 *   ./compression */
#include <corearray.h>
#include <stdio.h>
#include <stdlib.h>

#define N 300000   /* > 1 MiB of int32, so the *_RA methods use several blocks */

static const char *methods[] = {
    "", "ZIP", "ZIP.max", "ZIP_RA", "LZ4", "LZ4_RA", "LZMA", "LZMA_RA"
};
#define NMETHOD (int)(sizeof methods / sizeof methods[0])

int main(void)
{
    const char *fn = "compression.gds";
    int32_t *data = (int32_t *)malloc(sizeof(int32_t) * N);
    int32_t *got = (int32_t *)malloc(sizeof(int32_t) * N);
    uint32_t x = 12345;
    for (int i = 0; i < N; i++) {   /* compressible, but not trivially */
        x = x * 1103515245u + 12345u;
        data[i] = (int32_t)((x >> 16) % 1000) + i / 1000;
    }

    gds_file_t *f = gds_open(fn, GDS_CREATE);
    if (!f) { printf("create: %s\n", gds_last_error()); return 1; }
    for (int m = 0; m < NMETHOD; m++) {
        char name[16];
        snprintf(name, sizeof name, "m%d", m);
        gds_node_t *a = gds_add_array(gds_root(f), name, "int32");
        if (!a || gds_append(a, data, N, GDS_SV_INT32) != 0 ||
            gds_set_compression(a, methods[m]) != 0 || gds_finalize(a) != 0)
        {
            printf("write '%s': %s\n", methods[m], gds_last_error());
            return 1;
        }
    }
    gds_close(f);

    f = gds_open(fn, GDS_READ);
    if (!f) { printf("open: %s\n", gds_last_error()); return 1; }
    int failed = 0;
    for (int m = 0; m < NMETHOD; m++) {
        char name[16];
        snprintf(name, sizeof name, "m%d", m);
        gds_node_t *a = gds_child_by_name(gds_root(f), name);
        int ok = a && gds_total_count(a) == N &&
            gds_read_data(a, got, N, GDS_SV_INT32) == 0;
        for (int i = 0; ok && i < N; i++)
            if (got[i] != data[i]) ok = 0;
        int32_t start[1] = {N / 2 + 7}, length[1] = {1000};
        ok = ok && gds_read_data_sub(a, start, length, got, 1000, GDS_SV_INT32) == 0;
        for (int i = 0; ok && i < 1000; i++)
            if (got[i] != data[start[0] + i]) ok = 0;
        printf("  %-8s %s\n", methods[m][0] ? methods[m] : "(none)", ok ? "ok" : "FAIL");
        if (!ok) { printf("    last error: %s\n", gds_last_error()); failed++; }
    }
    gds_close(f);
    free(data); free(got);
    remove(fn);
    if (failed) return 1;
    printf("OK\n");
    return 0;
}
