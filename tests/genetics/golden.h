/* Helpers of the tests of the genetics readers: checks, and reading the
 * reference values in a GDS file made by an R script (make_golden.R,
 * make_seq_golden.R). Included by one test program each.
 */
#ifndef COREARRAY_TESTS_GOLDEN_H_
#define COREARRAY_TESTS_GOLDEN_H_

#include <corearray.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failed = 0;

#define CHECK(cond) do { if (!(cond)) { \
    printf("FAIL %s:%d: %s (last error: %s)\n", __FILE__, __LINE__, #cond, \
           gds_last_error()); failed++; } } while (0)
#define CHECK_OK(expr) CHECK((expr) == 0)

static char path_buf[4096];
static const char *join(const char *dir, const char *fn)
{
    snprintf(path_buf, sizeof path_buf, "%s/%s", dir, fn);
    return path_buf;
}

/* ---- reference values --------------------------------------------------- */
static gds_file_t *golden = NULL;
static const char *golden_dir = "";  /* the folder of the current test file */

static gds_node_t *gnode(const char *name)
{
    char p[512];
    gds_node_t *n;
    snprintf(p, sizeof p, "%s/%s", golden_dir, name);
    n = gds_node_by_path(gds_root(golden), p);
    if (!n) { printf("FAIL: no reference '%s'\n", p); failed++; exit(1); }
    return n;
}

/* A whole reference array as `t`; free() it. */
static void *gread(const char *name, gds_svtype_t t, size_t size, int64_t *n)
{
    gds_node_t *nd = gnode(name);
    int64_t cnt = gds_total_count(nd);
    void *buf = malloc(size * (size_t)(cnt > 0 ? cnt : 1));
    if (gds_read_data(nd, buf, cnt, t) != 0)
    { printf("FAIL: read '%s'\n", name); failed++; exit(1); }
    *n = cnt;
    return buf;
}

static int64_t *gread_i64(const char *name, int64_t *n)
{ return (int64_t *)gread(name, GDS_SV_INT64, sizeof(int64_t), n); }
static double *gread_f64(const char *name, int64_t *n)
{ return (double *)gread(name, GDS_SV_FLOAT64, sizeof(double), n); }

/* A reference string array as packed bytes + lengths; free() both. */
static char *gread_str(const char *name, int64_t *n, int32_t **len)
{
    gds_node_t *nd = gnode(name);
    int64_t cnt = gds_total_count(nd), total;
    char *buf;
    *len = (int32_t *)malloc(sizeof(int32_t) * (size_t)(cnt > 0 ? cnt : 1));
    total = gds_read_str(nd, 0, cnt, NULL, 0, *len);
    buf = (char *)malloc((size_t)(total > 0 ? total : 1));
    gds_read_str(nd, 0, cnt, buf, total, *len);
    *n = cnt;
    return buf;
}

/* NULL-terminated copies of the reference strings, for the _id functions. */
static char **gread_cstr(const char *name, int64_t *n)
{
    int32_t *len;
    char *buf = gread_str(name, n, &len);
    char **s = (char **)malloc(sizeof(char *) * (size_t)(*n > 0 ? *n : 1));
    int64_t i, off = 0;
    for (i = 0; i < *n; i++)
    {
        s[i] = (char *)malloc((size_t)len[i] + 1);
        memcpy(s[i], buf + off, (size_t)len[i]);
        s[i][len[i]] = '\0';
        off += len[i];
    }
    free(buf); free(len);
    return s;
}

static void free_cstr(char **s, int64_t n)
{
    int64_t i;
    for (i = 0; i < n; i++) free(s[i]);
    free(s);
}

static int same_double(double a, double b)
{
    if (isnan(a) || isnan(b)) return isnan(a) && isnan(b);
    return fabs(a - b) <= 1e-12 * (fabs(b) > 1 ? fabs(b) : 1);
}

static void check_mask(const uint8_t *mask, int64_t total, const int64_t *idx,
                       int64_t n)
{
    int64_t i, k = 0, bad = 0;
    for (i = 0; i < total; i++)
        if (mask[i])
        {
            if (k >= n || idx[k] != i) bad++;
            k++;
        }
    CHECK(bad == 0 && k == n);
}

#endif /* COREARRAY_TESTS_GOLDEN_H_ */
