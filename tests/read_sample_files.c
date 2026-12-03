/* Reads the GDS files in examples/data/, written by gdsfmt (SeqArray and
 * SNPRelate formats), and checks the contents against known values.
 *
 *   ./read_sample_files <CEU_Exon.gds> <hapmap_geno.gds> */
#include <corearray.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failed = 0;

#define CHECK(cond) do { if (!(cond)) { \
    printf("FAIL %s:%d: %s (last error: %s)\n", __FILE__, __LINE__, #cond, \
           gds_last_error()); failed++; } } while (0)

static gds_node_t *node(gds_file_t *f, const char *path)
{
    gds_node_t *n = gds_node_by_path(gds_root(f), path);
    if (!n) { printf("FAIL: node '%s' not found: %s\n", path, gds_last_error()); failed++; }
    return n;
}

/* Sum of a whole numeric array, read as int64. */
static long long sum_all(gds_file_t *f, const char *path)
{
    gds_node_t *n = node(f, path);
    if (!n) return -1;
    int64_t cnt = gds_total_count(n);
    int64_t *v = (int64_t *)malloc(sizeof(int64_t) * (cnt > 0 ? cnt : 1));
    long long s = -1;
    if (gds_read_data(n, v, cnt, GDS_SV_INT64) == 0) {
        s = 0;
        for (int64_t i = 0; i < cnt; i++) s += v[i];
    }
    free(v);
    printf("  sum(%s) = %lld\n", path, s);
    return s;
}

/* Returns 1 if string element `i` of `path` equals `expect`. */
static int str_at(gds_file_t *f, const char *path, int64_t i, const char *expect)
{
    gds_node_t *n = node(f, path);
    if (!n) return 0;
    int32_t len = 0;
    char buf[256];
    if (gds_read_str(n, i, 1, buf, sizeof buf, &len) < 0) return 0;
    printf("  %s[%lld] = \"%.*s\"\n", path, (long long)i, len, buf);
    return len == (int32_t)strlen(expect) && memcmp(buf, expect, len) == 0;
}

/* A hyperslab read must agree with the same elements of a full read. */
static int sub_matches_full(gds_node_t *n, const int32_t *start, const int32_t *length)
{
    int nd = gds_dim_cnt(n);
    int64_t cnt = gds_total_count(n), nsub = 1;
    for (int d = 0; d < nd; d++) nsub *= length[d];
    int32_t *full = (int32_t *)malloc(sizeof(int32_t) * cnt);
    int32_t *sub = (int32_t *)malloc(sizeof(int32_t) * nsub);
    int ok = gds_read_data(n, full, cnt, GDS_SV_INT32) == 0 &&
        gds_read_data_sub(n, start, length, sub, nsub, GDS_SV_INT32) == 0;
    /* full is row-major with the first dimension slowest */
    int32_t idx[8] = {0};
    for (int64_t k = 0; ok && k < nsub; k++) {
        int64_t off = 0;
        for (int d = 0; d < nd; d++) off = off * gds_dim(n, d) + start[d] + idx[d];
        if (full[off] != sub[k]) ok = 0;
        for (int d = nd - 1; d >= 0; d--) {
            if (++idx[d] < length[d]) break;
            idx[d] = 0;
        }
    }
    free(full); free(sub);
    return ok;
}

static void seqarray_file(const char *fn)
{
    printf("%s\n", fn);
    gds_file_t *f = gds_open(fn, GDS_READ);
    CHECK(f != NULL);
    if (!f) return;
    CHECK(gds_num_child(gds_root(f)) == 12);
    CHECK(gds_total_count(node(f, "sample.id")) == 90);
    CHECK(str_at(f, "sample.id", 0, "NA06984"));
    CHECK(str_at(f, "allele", 0, "T,C"));
    CHECK(str_at(f, "annotation/id", 2, "rs1320571"));
    CHECK(sum_all(f, "position") == 99018433607LL);

    gds_node_t *geno = node(f, "genotype/data");   /* 2-bit, 1348 x 90 x 2 */
    if (geno) {
        char st[32];
        gds_storage(geno, st, sizeof st);
        CHECK(strcmp(st, "dBit2") == 0);
        CHECK(gds_dim_cnt(geno) == 3);
        CHECK(gds_dim(geno, 0) == 1348 && gds_dim(geno, 1) == 90 && gds_dim(geno, 2) == 2);
        int32_t start[3] = {500, 10, 0}, length[3] = {7, 20, 2};
        CHECK(sub_matches_full(geno, start, length));
    }
    CHECK(sum_all(f, "genotype/data") == 84331);
    CHECK(sum_all(f, "annotation/format/DP/data") == 9589393);  /* dVL_Int */
    CHECK(gds_close(f) == 0);
}

static void snprelate_file(const char *fn)
{
    printf("%s\n", fn);
    gds_file_t *f = gds_open(fn, GDS_READ);
    CHECK(f != NULL);
    if (!f) return;
    CHECK(gds_num_child(gds_root(f)) == 8);
    CHECK(str_at(f, "snp.rs.id", 0, "rs1695824"));
    CHECK(str_at(f, "sample.annot/pop.group", 0, "YRI"));
    CHECK(sum_all(f, "snp.position") == 709655439044LL);

    gds_node_t *geno = node(f, "genotype");   /* 2-bit, 9088 x 279 */
    if (geno) {
        CHECK(gds_dim(geno, 0) == 9088 && gds_dim(geno, 1) == 279);
        int32_t start[2] = {4000, 100}, length[2] = {33, 17};
        CHECK(sub_matches_full(geno, start, length));
    }
    CHECK(sum_all(f, "genotype") == 2583479);
    CHECK(gds_close(f) == 0);
}

int main(int argc, char **argv)
{
    if (argc != 3) {
        printf("usage: %s <CEU_Exon.gds> <hapmap_geno.gds>\n", argv[0]);
        return 2;
    }
    seqarray_file(argv[1]);
    snprelate_file(argv[2]);
    if (failed) { printf("%d check(s) failed\n", failed); return 1; }
    printf("OK\n");
    return 0;
}
