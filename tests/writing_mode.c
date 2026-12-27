/* Compressed arrays still in writing mode (the bugs fixed in gdsfmt 1.50.3):
 *
 *   1. gds_set_compression() on such an array finishes the writing first, as
 *      gds_finalize() does, and keeps the data (it crashed before); an invalid
 *      method gives an error;
 *   2. after gds_sync(), the file has the data appended so far, even if the
 *      program stops before the array is finalized (here, a copy of the file
 *      is read), and more data can be appended afterwards.
 *
 *   ./writing_mode */
#include <corearray.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define N 20000

static int failed = 0;

#define CHECK(cond, ...) do { \
    if (!(cond)) { \
        printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); \
        printf(" [last error: %s]\n", gds_last_error()); failed++; \
    } } while (0)

static int32_t data[N], got[N];

static const char *methods[] = {
    "ZIP", "ZIP_RA", "LZ4", "LZ4_RA", "LZMA", "LZMA_RA"
};
#define NMETHOD (int)(sizeof methods / sizeof methods[0])

/* the array holds data[0..n) */
static int check_array(gds_node_t *a, int64_t n)
{
    if (!a || gds_total_count(a) != n) return 0;
    if (gds_read_data(a, got, n, GDS_SV_INT32) != 0) return 0;
    for (int64_t i = 0; i < n; i++)
        if (got[i] != data[i]) return 0;
    return 1;
}

static int copy_file(const char *from, const char *to)
{
    FILE *in = fopen(from, "rb"), *out = fopen(to, "wb");
    char buf[65536];
    size_t n;
    int ok = in && out;
    while (ok && (n = fread(buf, 1, sizeof buf, in)) > 0)
        ok = fwrite(buf, 1, n, out) == n;
    if (in) fclose(in);
    if (out) fclose(out);
    return ok;
}

static void change_method(void)
{
    const char *fn = "writing_mode_change.gds";
    char name[16];

    gds_file_t *f = gds_open(fn, GDS_CREATE);
    CHECK(f, "create %s", fn);
    if (!f) return;
    for (int m = 0; m < NMETHOD; m++) {
        const char *to = methods[(m + 1) % NMETHOD];
        snprintf(name, sizeof name, "a%d", m);
        gds_node_t *a = gds_add_array(gds_root(f), name, "int32");
        CHECK(a && gds_set_compression(a, methods[m]) == 0 &&
            gds_append(a, data, N / 2, GDS_SV_INT32) == 0,
            "write %s with '%s'", name, methods[m]);
        CHECK(a && gds_set_compression(a, "NO_SUCH_METHOD") != 0,
            "an invalid method on %s should fail", name);
        CHECK(a && gds_set_compression(a, to) == 0,
            "'%s' -> '%s' while writing", methods[m], to);
        CHECK(check_array(a, N / 2), "read %s", name);
    }
    CHECK(gds_close(f) == 0, "close %s", fn);

    f = gds_open(fn, GDS_READ);
    CHECK(f, "open %s", fn);
    if (!f) return;
    for (int m = 0; m < NMETHOD; m++) {
        snprintf(name, sizeof name, "a%d", m);
        CHECK(check_array(gds_child_by_name(gds_root(f), name), N / 2),
            "read %s after reopening", name);
    }
    CHECK(gds_close(f) == 0, "close %s", fn);
    remove(fn);
}

static void sync_writing(void)
{
    const char *fn = "writing_mode_sync.gds";
    const char *copy = "writing_mode_sync_copy.gds";

    for (int m = 0; m < NMETHOD; m++) {
        gds_file_t *f = gds_open(fn, GDS_CREATE);
        CHECK(f, "create %s", fn);
        if (!f) return;
        gds_node_t *a = gds_add_array(gds_root(f), "a", "int32");
        CHECK(a && gds_set_compression(a, methods[m]) == 0 &&
            gds_append(a, data, N / 2, GDS_SV_INT32) == 0, "write '%s'",
            methods[m]);
        CHECK(gds_sync(f) == 0, "sync '%s'", methods[m]);
        /* the file as it would be if the program stopped now */
        CHECK(copy_file(fn, copy), "copy %s", fn);
        CHECK(a && gds_append(a, data + N / 2, N - N / 2, GDS_SV_INT32) == 0,
            "append after sync '%s'", methods[m]);
        CHECK(gds_close(f) == 0, "close %s", fn);

        f = gds_open(copy, GDS_READ);
        CHECK(f, "open the copy made after sync '%s'", methods[m]);
        if (f) {
            CHECK(check_array(gds_child_by_name(gds_root(f), "a"), N / 2),
                "'%s': the data before sync, in the copy", methods[m]);
            CHECK(gds_close(f) == 0, "close %s", copy);
        }
        f = gds_open(fn, GDS_READ);
        CHECK(f, "open %s", fn);
        if (f) {
            CHECK(check_array(gds_child_by_name(gds_root(f), "a"), N),
                "'%s': all the data", methods[m]);
            CHECK(gds_close(f) == 0, "close %s", fn);
        }
    }
    remove(fn);
    remove(copy);
}

int main(void)
{
    uint32_t x = 2026;
    for (int i = 0; i < N; i++) {
        x = x * 1103515245u + 12345u;
        data[i] = (int32_t)((x >> 16) % 100) + i / 100;
    }

    printf("changing the compression while writing\n");
    change_method();
    printf("gds_sync() while writing compressed data\n");
    sync_writing();

    if (failed) { printf("%d check(s) failed\n", failed); return 1; }
    printf("OK\n");
    return 0;
}
