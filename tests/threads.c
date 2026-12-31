/*
 * threads.c -- compressing and reading an array with multiple threads:
 * gds_set_compression_nthread() and gds_parnode_*().
 *
 * Part of libcorearray. LGPL-3.
 */
#include "corearray.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <dirent.h>
#endif

static int failures = 0;

#define CHECK(cond, ...) \
    do { if (!(cond)) { failures++; printf("FAIL: "); printf(__VA_ARGS__); \
        printf("\n"); } } while (0)

/* more than 8 MB, so that more than one thread can compress them */
#define N 2200001

static int32_t value(int64_t i)
{
    /* repeated values are compressed fast */
    return (int32_t)(((i % 5003) * 2654435761u) % 1000003u);
}

static int32_t *make_values(int64_t n)
{
    int32_t *v = malloc(sizeof(int32_t) * (size_t)n);
    for (int64_t i = 0; i < n; i++) v[i] = value(i);
    return v;
}

/* values which are not repeated, so the compressed data have many blocks */
static int32_t *make_random_values(int64_t n)
{
    int32_t *v = malloc(sizeof(int32_t) * (size_t)n);
    unsigned seed = 1;
    for (int64_t i = 0; i < n; i++)
    {
        seed = seed * 1103515245u + 12345u;
        v[i] = (int32_t)((seed >> 8) % 1000003u);
    }
    return v;
}

static unsigned long long file_hash(const char *fn)
{
    FILE *f = fopen(fn, "rb");
    unsigned long long h = 1469598103934665603ULL;
    int c;
    if (!f) return 0;
    while ((c = fgetc(f)) != EOF) { h ^= (unsigned char)c; h *= 1099511628211ULL; }
    fclose(f);
    return h;
}

/* the number of files in the current directory, without the test file */
static int num_file(void)
{
#ifndef _WIN32
    int n = 0;
    DIR *d = opendir(".");
    struct dirent *e;
    if (!d) return -1;
    while ((e = readdir(d)) != NULL)
        if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..") &&
            strcmp(e->d_name, "threads.gds")) n++;
    closedir(d);
    return n;
#else
    return 0;
#endif
}

/* all values, and some of them by random access */
static void check_values(gds_node_t *x, const int32_t *v, int64_t n, const char *msg)
{
    int32_t *buf = malloc(sizeof(int32_t) * (size_t)n);
    int64_t i;
    CHECK(gds_total_count(x) == n, "%s: total count", msg);
    CHECK(gds_read_data(x, buf, n, GDS_SV_INT32) == 0, "%s: read: %s", msg,
        gds_last_error());
    CHECK(memcmp(buf, v, sizeof(int32_t) * (size_t)n) == 0, "%s: values", msg);
    for (i = n - 10; i > 0; i -= n / 11)
    {
        int32_t st = (int32_t)i, len = 10;
        CHECK(gds_read_data_sub(x, &st, &len, buf, 10, GDS_SV_INT32) == 0 &&
            memcmp(buf, v + i, sizeof(int32_t) * 10) == 0, "%s: at %d", msg, st);
    }
    free(buf);
}

/* create a file with the array compressed by `from`, compress it again by
 * `to` with `nthread` threads, and return the hash of the file */
static unsigned long long recompress(const char *from, const char *to,
    int nthread, const int32_t *v, int64_t n)
{
    char msg[128];
    gds_file_t *f = gds_open("threads.gds", GDS_CREATE);
    gds_node_t *x = gds_add_array(gds_root(f), "x", "int32");
    snprintf(msg, sizeof(msg), "'%s' -> '%s', nthread=%d, n=%d", from, to,
        nthread, (int)n);
    gds_set_compression(x, from);
    gds_append(x, v, n, GDS_SV_INT32);
    gds_finalize(x);
    CHECK(gds_set_compression_nthread(x, to, nthread) == 0, "%s: %s", msg,
        gds_last_error());
    check_values(x, v, n, msg);
    gds_close(f);

    f = gds_open("threads.gds", GDS_READ);
    check_values(gds_child_by_name(gds_root(f), "x"), v, n, msg);
    gds_close(f);
    return file_hash("threads.gds");
}

static void compression(void)
{
    static const char *const methods[][2] = {
        { "", "ZIP_RA" }, { "ZIP_RA.fast", "LZ4_RA" },
        { "LZ4_RA.fast", "LZMA_RA.fast" }, { "LZMA_RA.fast", "" }
    };
    int32_t *v = make_values(N);
    const int files = num_file();
    size_t k;

    for (k = 0; k < sizeof(methods) / sizeof(methods[0]); k++)
    {
        const char *from = methods[k][0], *to = methods[k][1];
        unsigned long long h1 = recompress(from, to, 1, v, N);
        unsigned long long h2 = recompress(from, to, 2, v, N);
        unsigned long long h3 = recompress(from, to, 3, v, N);
        /* the parts depend on the data only */
        CHECK(h2 == h3, "'%s' -> '%s': the same with 2 and 3 threads", from, to);
        /* one thread for no compression */
        if (to[0])
            CHECK(h1 != h2, "'%s' -> '%s': more than one thread", from, to);
        else
            CHECK(h1 == h2, "'%s' -> '%s': one thread", from, to);
    }

    /* one thread if there are not enough data, or no random access */
    CHECK(recompress("", "ZIP_RA", 1, v, 20001) ==
        recompress("", "ZIP_RA", 2, v, 20001), "one thread for a small array");
    CHECK(recompress("", "ZIP", 1, v, N) == recompress("", "ZIP", 2, v, N),
        "one thread for ZIP");
    CHECK(recompress("LZ4", "ZIP_RA", 1, v, N) == recompress("LZ4", "ZIP_RA", 2, v, N),
        "one thread from LZ4");

    /* invalid arguments: the node is not changed */
    {
        gds_file_t *f = gds_open("threads.gds", GDS_CREATE);
        gds_node_t *x = gds_add_array(gds_root(f), "x", "int32");
        gds_set_compression(x, "LZMA_RA.fast");
        gds_append(x, v, N, GDS_SV_INT32);
        gds_finalize(x);
        CHECK(gds_set_compression_nthread(x, "LZ4_RA", 0) == -1 &&
            strstr(gds_last_error(), "nthread"), "nthread=0: %s", gds_last_error());
        CHECK(gds_set_compression_nthread(x, "INVALID", 2) == -1,
            "an invalid method");
        CHECK(gds_set_compression_nthread(NULL, "LZ4_RA", 2) == -1, "no node");
        check_values(x, v, N, "invalid arguments");
        gds_close(f);
    }

    /* damaged data: an error, not the end of the program, and the node is
     * not changed; LZMA has a checksum, so any damage is found */
    {
        FILE *fp = fopen("threads.gds", "r+b");
        long size, i;
        gds_file_t *f;
        gds_node_t *x;
        int32_t buf[1000], st = 0, len = 1000;
        fseek(fp, 0, SEEK_END);
        size = ftell(fp);
        fseek(fp, size / 2, SEEK_SET);
        for (i = 0; i < 100; i++) fputc(0xFF, fp);
        fclose(fp);

        f = gds_open("threads.gds", GDS_READWRITE);
        x = gds_child_by_name(gds_root(f), "x");
        CHECK(gds_set_compression_nthread(x, "LZ4_RA", 2) == -1 &&
            gds_last_error()[0], "damaged data: no error");
        CHECK(gds_read_data_sub(x, &st, &len, buf, 1000, GDS_SV_INT32) == 0 &&
            memcmp(buf, v, sizeof(buf)) == 0, "damaged data: the first values");
        gds_close(f);
    }

    /* no temporary file is left */
    CHECK(num_file() == files, "temporary files: %d, not %d", num_file(), files);
    free(v);
}


/* ---- reading with multiple threads ---------------------------------------- */

#define NROW 1000
#define NCOL 600

/* the array has NCOL columns of NROW values (dimension 0 is the columns) */
static gds_node_t *add_matrix(gds_node_t *root, const char *name,
    const char *storage, const char *method, const int32_t *v)
{
    int32_t dims[2] = { 0, NROW };
    gds_node_t *x = gds_add_array_dim(root, name, storage, dims, 2);
    gds_set_compression(x, method);
    gds_append(x, v, (int64_t)NCOL * NROW, GDS_SV_INT32);
    gds_finalize(x);
    return x;
}

static uint8_t *random_mask(int n, int percent, unsigned *seed)
{
    uint8_t *m = malloc((size_t)n);
    int i;
    for (i = 0; i < n; i++)
    {
        *seed = *seed * 1103515245u + 12345u;
        m[i] = ((*seed >> 16) % 100) < (unsigned)percent;
    }
    return m;
}

/* the expected values of a selection */
static int64_t select_values(const int32_t *v, const int32_t *st,
    const int32_t *len, const uint8_t *const *sel, int32_t *out)
{
    int64_t n = 0;
    int32_t i, j;
    for (i = 0; i < len[0]; i++)
    {
        if (sel && !sel[0][i]) continue;
        for (j = 0; j < len[1]; j++)
        {
            if (sel && !sel[1][j]) continue;
            out[n++] = v[(int64_t)(st[0] + i) * NROW + st[1] + j];
        }
    }
    return n;
}

static void check_read(gds_parnode_t *p, const int32_t *v, const int32_t *st,
    const int32_t *len, const uint8_t *const *sel, const char *msg)
{
    int32_t *want = malloc(sizeof(int32_t) * (size_t)NCOL * NROW);
    int32_t *got = malloc(sizeof(int32_t) * ((size_t)NCOL * NROW + 1));
    int64_t n = select_values(v, st, len, sel, want), i;
    double *d = malloc(sizeof(double) * ((size_t)n + 1));

    got[n] = -1;
    CHECK(gds_parnode_read_data_sel(p, st, len, sel, got, n, GDS_SV_INT32) == 0,
        "%s: %s", msg, gds_last_error());
    CHECK(memcmp(got, want, sizeof(int32_t) * (size_t)n) == 0, "%s: values", msg);
    CHECK(got[n] == -1, "%s: beyond the output", msg);
    /* converted to real numbers */
    CHECK(gds_parnode_read_data_sel(p, st, len, sel, d, n, GDS_SV_FLOAT64) == 0,
        "%s, float64: %s", msg, gds_last_error());
    for (i = 0; i < n; i++)
        if (d[i] != want[i]) break;
    CHECK(i == n, "%s, float64: values", msg);
    free(want); free(got); free(d);
}

/* sum the columns of the thread's part, see parnode_run() */
struct TSum
{
    int nthread;
    int called[8];
    long long sum[8];
    int fail;  /* the thread giving an error, or -1 */
};

static int sum_columns(gds_node_t *node, int thread, void *param)
{
    struct TSum *s = (struct TSum *)param;
    int32_t c0 = NCOL * thread / s->nthread, c1 = NCOL * (thread + 1) / s->nthread;
    int32_t st[2] = { c0, 0 }, len[2] = { c1 - c0, NROW };
    int32_t *buf = malloc(sizeof(int32_t) * (size_t)(c1 - c0) * NROW);
    int64_t i;
    s->called[thread]++;
    if (thread == s->fail)
    {
        /* out of range, so gds_last_error() is set in this thread */
        st[0] = NCOL;
        len[0] = 10;
    }
    if (gds_read_data_sub(node, st, len, buf, (int64_t)(c1 - c0) * NROW,
        GDS_SV_INT32) != 0)
    {
        free(buf);
        return -1;
    }
    for (i = 0; i < (int64_t)(c1 - c0) * NROW; i++) s->sum[thread] += buf[i];
    free(buf);
    return 0;
}

static void check_run(gds_parnode_t *p, const int32_t *v, const char *msg)
{
    struct TSum s;
    long long want = 0, sum = 0;
    int64_t i;
    int k;
    memset(&s, 0, sizeof(s));
    s.nthread = gds_parnode_nthread(p);
    s.fail = -1;
    CHECK(gds_parnode_run(p, sum_columns, &s) == 0, "%s, run: %s", msg,
        gds_last_error());
    for (i = 0; i < (int64_t)NCOL * NROW; i++) want += v[i];
    for (k = 0; k < s.nthread; k++)
    {
        CHECK(s.called[k] == 1, "%s, run: thread %d", msg, k);
        sum += s.sum[k];
    }
    CHECK(sum == want, "%s, run: sum", msg);

    /* the error in a thread, which is the last one */
    memset(&s, 0, sizeof(s));
    s.nthread = gds_parnode_nthread(p);
    s.fail = s.nthread - 1;
    CHECK(gds_parnode_run(p, sum_columns, &s) == -1 && gds_last_error()[0],
        "%s, run with an error", msg);
    for (k = 0; k < s.nthread; k++)
        CHECK(s.called[k] == 1, "%s, run with an error: thread %d", msg, k);
}

static void parnode(void)
{
    static const char *const methods[] = { "", "ZIP_RA", "LZ4_RA", "LZMA_RA.fast", "ZIP" };
    const int nm = (int)(sizeof(methods) / sizeof(methods[0]));
    int32_t *v = make_random_values((int64_t)NCOL * NROW);
    gds_file_t *f = gds_open("threads.gds", GDS_CREATE);
    gds_node_t *root = gds_root(f);
    unsigned seed = 1000;
    int k;

    for (k = 0; k < nm; k++)
    {
        char name[16];
        snprintf(name, sizeof(name), "x%d", k);
        add_matrix(root, name, "int32", methods[k], v);
    }
    gds_close(f);

    f = gds_open("threads.gds", GDS_READ);
    root = gds_root(f);
    for (k = 0; k < nm; k++)
    {
        char name[16], msg[64];
        gds_node_t *x;
        gds_parnode_t *p;
        int32_t st[2] = { 0, 0 }, len[2] = { NCOL, NROW };
        uint8_t *m0, *m1, *z0;
        const uint8_t *sel[2];
        snprintf(name, sizeof(name), "x%d", k);
        x = gds_child_by_name(root, name);
        snprintf(msg, sizeof(msg), "'%s'", methods[k]);

        p = gds_parnode_open(x, 3);
        CHECK(p != NULL, "%s: open: %s", msg, gds_last_error());
        CHECK(gds_parnode_nthread(p) == 3, "%s: %d threads", msg,
            gds_parnode_nthread(p));
        if (strcmp(methods[k], "ZIP") == 0)
            CHECK(gds_parnode_nblock(p) == 1, "%s: one block", msg);
        else
            CHECK(gds_parnode_nblock(p) > 3, "%s: %d blocks", msg,
                gds_parnode_nblock(p));

        check_read(p, v, st, len, NULL, msg);
        /* a hyperslab */
        st[0] = 101; st[1] = 7; len[0] = NCOL - 300; len[1] = NROW - 20;
        check_read(p, v, st, len, NULL, msg);
        /* selected rows and columns */
        m0 = random_mask(len[0], 30, &seed);
        m1 = random_mask(len[1], 50, &seed);
        sel[0] = m0; sel[1] = m1;
        check_read(p, v, st, len, sel, msg);
        /* only a few columns, so most blocks are skipped */
        z0 = calloc((size_t)len[0], 1);
        z0[5] = z0[len[0] / 2] = z0[len[0] - 1] = 1;
        sel[0] = z0;
        check_read(p, v, st, len, sel, msg);
        /* nothing */
        z0[5] = z0[len[0] / 2] = z0[len[0] - 1] = 0;
        check_read(p, v, st, len, sel, msg);

        if (k == 1)
        {
            int32_t buf[10];
            int32_t bad[2] = { NCOL - 5, 0 }, blen[2] = { 10, 1 };
            sel[0] = m0; sel[1] = NULL;
            CHECK(gds_parnode_read_data_sel(p, st, len, sel, buf, 10, GDS_SV_INT32) == -1,
                "a NULL mask");
            sel[1] = m1;
            CHECK(gds_parnode_read_data_sel(p, st, len, sel, buf, 10, GDS_SV_INT32) == -1 &&
                strstr(gds_last_error(), "buffer"), "buffer too small");
            CHECK(gds_parnode_read_data_sel(p, bad, blen, NULL, buf, 10, GDS_SV_INT32) == -1,
                "out of range");
            CHECK(gds_parnode_read_data_sel(p, st, len, NULL, buf, 10, GDS_SV_STR_UTF8) == -1,
                "strings");
            CHECK(gds_parnode_run(p, NULL, NULL) == -1, "no procedure");
        }

        check_run(p, v, msg);
        CHECK(gds_parnode_close(p) == 0, "%s: close", msg);
        free(m0); free(m1); free(z0);
    }

    /* one thread */
    {
        gds_parnode_t *p = gds_parnode_open(gds_child_by_name(root, "x1"), 1);
        int32_t st[2] = { 0, 0 }, len[2] = { NCOL, NROW };
        CHECK(gds_parnode_nthread(p) == 1 && gds_parnode_nblock(p) == 1, "one thread");
        check_read(p, v, st, len, NULL, "one thread");
        check_run(p, v, "one thread");
        gds_parnode_close(p);
    }

    /* invalid arguments */
    CHECK(gds_parnode_open(root, 2) == NULL, "a folder");
    CHECK(gds_parnode_open(gds_child_by_name(root, "x1"), 0) == NULL, "nthread=0");
    CHECK(gds_parnode_close(NULL) == -1 && gds_parnode_nthread(NULL) == -1 &&
        gds_parnode_nblock(NULL) == -1, "no handle");
    gds_close(f);

    /* a file opened for writing */
    {
        int32_t st[2] = { 0, 0 }, len[2] = { NCOL, NROW };
        gds_parnode_t *p;
        gds_node_t *x, *y;
        int32_t dims[2] = { 0, NROW };
        f = gds_open("threads.gds", GDS_CREATE);
        root = gds_root(f);
        x = add_matrix(root, "x", "int32", "ZIP_RA", v);
        /* not finalized: the compressed data are still being written */
        y = gds_add_array_dim(root, "y", "int32", dims, 2);
        gds_set_compression(y, "LZ4_RA");
        gds_append(y, v, (int64_t)NCOL * NROW, GDS_SV_INT32);

        p = gds_parnode_open(x, 2);
#ifndef _WIN32
        CHECK(gds_parnode_nthread(p) == 2, "writing: %d threads", gds_parnode_nthread(p));
#endif
        check_read(p, v, st, len, NULL, "writing");
        check_run(p, v, "writing");
        gds_parnode_close(p);

        p = gds_parnode_open(y, 2);
        CHECK(gds_parnode_nthread(p) == 1, "still being written: one thread");
        gds_parnode_close(p);
        gds_finalize(y);
        p = gds_parnode_open(y, 2);
        check_read(p, v, st, len, NULL, "finalized");
        gds_parnode_close(p);
        gds_close(f);
    }
    free(v);
}

int main(void)
{
    compression();
    parnode();
    remove("threads.gds");
    if (failures)
    {
        printf("%d failure(s)\n", failures);
        return 1;
    }
    printf("threads: ok\n");
    return 0;
}
