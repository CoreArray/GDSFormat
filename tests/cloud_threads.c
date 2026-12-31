/*
 * cloud_threads.c -- reading a cloud file with multiple threads: each thread
 * has its own connection, and all of them use the block cache of the file.
 *
 *   ./cloud_threads <gds-url>   -- a SeqArray file with "position" (int32)
 *
 * Part of libcorearray. LGPL-3.
 */
#include "corearray.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NTHREAD 4

static int failures = 0;

#define CHECK(cond, ...) \
    do { if (!(cond)) { failures++; printf("FAIL: "); printf(__VA_ARGS__); \
        printf(" [last error: %s]\n", gds_last_error()); } } while (0)

/* the sum of the thread's part of the array */
struct TSum
{
    int nthread;
    int32_t n;
    long long sum[NTHREAD];
};

static int sum_part(gds_node_t *node, int thread, void *param)
{
    struct TSum *s = (struct TSum *)param;
    int32_t st = (int32_t)((int64_t)s->n * thread / s->nthread);
    int32_t len = (int32_t)((int64_t)s->n * (thread + 1) / s->nthread) - st;
    int32_t *buf = malloc(sizeof(int32_t) * ((size_t)len + 1));
    int32_t i;
    if (gds_read_data_sub(node, &st, &len, buf, len, GDS_SV_INT32) != 0)
    {
        free(buf);
        return -1;
    }
    for (i = 0; i < len; i++) s->sum[thread] += buf[i];
    free(buf);
    return 0;
}

int main(int argc, char **argv)
{
    gds_file_t *f;
    gds_node_t *x;
    gds_parnode_t *p;
    int32_t n, st = 0, i;
    int32_t *a, *b;
    uint8_t *m;
    const uint8_t *sel[1];
    int64_t nsel = 0;
    long long want = 0, sum = 0;
    struct TSum s;
    int k;

    if (argc < 2) { printf("usage: %s <gds-url>\n", argv[0]); return 2; }
    f = gds_open(argv[1], GDS_READ);
    if (!f) { printf("open %s: %s\n", argv[1], gds_last_error()); return 1; }
    x = gds_child_by_name(gds_root(f), "position");
    CHECK(x && gds_dim_cnt(x) == 1, "position");
    if (!x) return 1;
    n = (int32_t)gds_dim(x, 0);

    /* every 7th element and a run of them */
    m = malloc((size_t)n);
    for (i = 0; i < n; i++)
    {
        m[i] = (i % 7 == 0) || (i >= n / 2 && i < n / 2 + 100000);
        nsel += m[i];
    }
    sel[0] = m;
    a = malloc(sizeof(int32_t) * (size_t)n);
    b = malloc(sizeof(int32_t) * (size_t)n);

    p = gds_parnode_open(x, NTHREAD);
    CHECK(p && gds_parnode_nthread(p) == NTHREAD, "%d threads",
        p ? gds_parnode_nthread(p) : -1);
    CHECK(p && gds_parnode_nblock(p) > 1, "%d blocks", p ? gds_parnode_nblock(p) : -1);
    CHECK(gds_parnode_read_data_sel(p, &st, &n, NULL, a, n, GDS_SV_INT32) == 0,
        "read with threads");
    CHECK(gds_parnode_read_data_sel(p, &st, &n, sel, b, nsel, GDS_SV_INT32) == 0,
        "read a selection with threads");

    memset(&s, 0, sizeof(s));
    s.nthread = gds_parnode_nthread(p);
    s.n = n;
    CHECK(gds_parnode_run(p, sum_part, &s) == 0, "run");
    CHECK(gds_parnode_close(p) == 0, "close");

    /* the same with the calling thread only, mostly from the cache */
    {
        int32_t *c = malloc(sizeof(int32_t) * (size_t)n);
        int64_t j = 0;
        CHECK(gds_read_data(x, c, n, GDS_SV_INT32) == 0, "read");
        CHECK(memcmp(a, c, sizeof(int32_t) * (size_t)n) == 0, "the values with threads");
        for (i = 0; i < n; i++)
        {
            want += c[i];
            if (m[i] && b[j++] != c[i]) break;
        }
        CHECK(i == n && j == nsel, "the selection with threads");
        for (k = 0; k < s.nthread; k++) sum += s.sum[k];
        CHECK(sum == want, "the sum by the threads");
        free(c);
    }

    CHECK(gds_close(f) == 0, "close the file");
    free(a); free(b); free(m);
    if (failures)
    {
        printf("%d failure(s)\n", failures);
        return 1;
    }
    printf("cloud_threads: ok (%d elements, %d threads)\n", (int)n, s.nthread);
    return 0;
}
