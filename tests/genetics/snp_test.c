/* Tests of the SNP GDS reader (corearray_snp.h) against reference values
 * computed by the SNPRelate R package (tests/genetics/make_golden.R).
 *
 *   ./snp_test <examples/data> <tests/genetics/data>
 */
#include <corearray_snp.h>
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
    char p[256];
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

/* ---- comparisons -------------------------------------------------------- */

/* The strings `name` of the selected samples (or SNPs) against `ref`. */
static void check_str(gds_snp_t *g, int sample, const char *name,
                      const char *ref)
{
    int64_t n, n2, total;
    int32_t *len, *len2;
    char *buf = gread_str(ref, &n, &len), *buf2;
    CHECK(n == (sample ? gds_snp_num_sample(g, 1) : gds_snp_num_snp(g, 1)));
    len2 = (int32_t *)malloc(sizeof(int32_t) * (size_t)(n > 0 ? n : 1));
    total = sample ? gds_snp_read_sample_str(g, name, 0, n, NULL, 0, len2) :
                     gds_snp_read_snp_str(g, name, 0, n, NULL, 0, len2);
    CHECK(total >= 0);
    buf2 = (char *)malloc((size_t)(total > 0 ? total : 1));
    n2 = sample ? gds_snp_read_sample_str(g, name, 0, n, buf2, total, len2) :
                  gds_snp_read_snp_str(g, name, 0, n, buf2, total, len2);
    CHECK(n2 == total);
    CHECK(memcmp(len, len2, sizeof(int32_t) * (size_t)n) == 0);
    CHECK(memcmp(buf, buf2, (size_t)total) == 0);
    free(buf); free(len); free(buf2); free(len2);
}

/* Genotypes read in blocks of `blk` along `by_snp`, in `layout`, against the
 * reference matrix ref[snp][sample]; the blocks are read from the last one
 * if `reverse`. */
static void check_geno_blocks(gds_snp_t *g, const signed char *ref,
                              int by_snp, int64_t blk, gds_snp_layout_t layout,
                              int reverse)
{
    const int64_t ns = gds_snp_num_sample(g, 1), nv = gds_snp_num_snp(g, 1);
    const int64_t n_all = by_snp ? nv : ns, n_other = by_snp ? ns : nv;
    const int64_t n_blk = (n_all + blk - 1) / blk;
    int8_t *out = (int8_t *)malloc((size_t)(blk * n_other + 1));
    int64_t b, bad = 0;
    for (b = 0; b < n_blk; b++)
    {
        int64_t st = (reverse ? n_blk - 1 - b : b) * blk;
        int64_t cnt = (n_all - st < blk) ? n_all - st : blk, i, j;
        int rc = by_snp ?
            gds_snp_read_geno_by_snp(g, st, cnt, out, blk * n_other, layout) :
            gds_snp_read_geno_by_sample(g, st, cnt, out, blk * n_other, layout);
        CHECK(rc == 0);
        for (i = 0; i < cnt; i++)
            for (j = 0; j < n_other; j++)
            {
                /* (snp, sample) of the element */
                int64_t v = by_snp ? st + i : j, s = by_snp ? j : st + i;
                /* its position in the block, and the block size */
                int64_t vl = v - (by_snp ? st : 0), sl = s - (by_snp ? 0 : st);
                int64_t nvl = by_snp ? cnt : nv, nsl = by_snp ? ns : cnt;
                int64_t k = (layout == GDS_SNP_LAYOUT_SNP_MAJOR) ?
                    vl * nsl + sl : sl * nvl + vl;
                if (out[k] != ref[v * ns + s]) bad++;
            }
    }
    if (bad)
        printf("  %lld wrong genotypes (by_snp=%d, blk=%lld, layout=%d, "
            "reverse=%d)\n", (long long)bad, by_snp, (long long)blk,
            (int)layout, reverse);
    CHECK(bad == 0);
    free(out);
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

/* ---- one test file ------------------------------------------------------ */
static void test_file(const char *fn, const char *name, int dosage,
                      gds_snp_layout_t storage)
{
    gds_snp_t *g;
    int64_t ns_all, nv_all, n_ssel, n_vsel, n, i;
    int64_t *ssel, *vsel;
    signed char *ref;
    uint8_t *mask;

    printf("%s: %s\n", name, fn);
    golden_dir = name;
    g = gds_snp_open(fn);
    CHECK(g != NULL);
    if (!g) return;
    CHECK(gds_snp_is_dosage(g) == dosage);
    CHECK(gds_snp_storage_layout(g) == (int)storage);
    ns_all = gds_snp_num_sample(g, 0);
    nv_all = gds_snp_num_snp(g, 0);
    CHECK(ns_all > 0 && nv_all > 0);
    CHECK(gds_snp_num_sample(g, 1) == ns_all && gds_snp_num_snp(g, 1) == nv_all);

    /* select by index */
    ssel = gread_i64("sample.sel", &n_ssel);
    vsel = gread_i64("snp.sel", &n_vsel);
    CHECK_OK(gds_snp_select_sample_index(g, ssel, n_ssel, GDS_SNP_SEL_SET));
    CHECK_OK(gds_snp_select_snp_index(g, vsel, n_vsel, GDS_SNP_SEL_SET));
    CHECK(gds_snp_num_sample(g, 1) == n_ssel);
    CHECK(gds_snp_num_snp(g, 1) == n_vsel);

    /* variables */
    {
        int64_t *pos = gread_i64("snp.position", &n);
        int32_t *p = (int32_t *)malloc(sizeof(int32_t) * (size_t)n);
        int64_t bad = 0;
        CHECK_OK(gds_snp_read_snp_var(g, "snp.position", 0, n, p, n,
                                      GDS_SV_INT32));
        for (i = 0; i < n; i++) if (p[i] != pos[i]) bad++;
        CHECK(bad == 0);
        /* a part of them */
        CHECK_OK(gds_snp_read_snp_var(g, "snp.position", 5, 10, p, 10,
                                      GDS_SV_INT32));
        for (i = 0; i < 10; i++) CHECK(p[i] == pos[i + 5]);
        free(pos); free(p);
    }
    check_str(g, 1, "sample.id", "sample.id");
    check_str(g, 0, "snp.id", "snp.id");
    check_str(g, 0, "snp.chromosome", "snp.chromosome");

    /* genotypes */
    ref = (signed char *)gread("geno", GDS_SV_INT8, 1, &n);
    CHECK(n == n_ssel * n_vsel);
    {
        static const int64_t blks[] = { 1, 7, 64, 100000 };
        int b;
        for (b = 0; b < 4; b++)
        {
            int rev;
            for (rev = 0; rev < 2; rev++)
            {
                check_geno_blocks(g, ref, 1, blks[b],
                                  GDS_SNP_LAYOUT_SNP_MAJOR, rev);
                check_geno_blocks(g, ref, 1, blks[b],
                                  GDS_SNP_LAYOUT_SAMPLE_MAJOR, rev);
                check_geno_blocks(g, ref, 0, blks[b],
                                  GDS_SNP_LAYOUT_SNP_MAJOR, rev);
                check_geno_blocks(g, ref, 0, blks[b],
                                  GDS_SNP_LAYOUT_SAMPLE_MAJOR, rev);
            }
        }
    }

    /* a change of the selection after a read: the results agree by SNP and
     * by sample (one of which reads across the layout of the file) */
    {
        int8_t *a = (int8_t *)malloc((size_t)(ns_all * nv_all));
        int8_t *b = (int8_t *)malloc((size_t)(ns_all * nv_all));
        int k;
        for (k = 0; k < 2; k++)
        {
            if (k == 0) CHECK_OK(gds_snp_select_all(g));
            else
            {
                CHECK_OK(gds_snp_select_sample_index(g, ssel, n_ssel,
                                                     GDS_SNP_SEL_SET));
                CHECK_OK(gds_snp_select_snp_index(g, vsel, n_vsel,
                                                  GDS_SNP_SEL_SET));
            }
            n = gds_snp_num_sample(g, 1) * gds_snp_num_snp(g, 1);
            CHECK_OK(gds_snp_read_geno_by_snp(g, 0, gds_snp_num_snp(g, 1), a,
                     n, GDS_SNP_LAYOUT_SNP_MAJOR));
            CHECK_OK(gds_snp_read_geno_by_sample(g, 0, gds_snp_num_sample(g, 1),
                     b, n, GDS_SNP_LAYOUT_SNP_MAJOR));
            CHECK(memcmp(a, b, (size_t)n) == 0);
        }
        CHECK(memcmp(a, ref, (size_t)n) == 0);
        free(a); free(b);
    }

    /* dosages: the reference dosages, or the genotypes */
    {
        double *d = (double *)malloc(sizeof(double) * (size_t)n);
        float *f = (float *)malloc(sizeof(float) * (size_t)n);
        double *rd = dosage ? gread_f64("dosage", &i) : NULL;
        int64_t bad = 0, badf = 0;
        CHECK_OK(gds_snp_read_dosage_by_snp(g, 0, n_vsel, d, n, GDS_SV_FLOAT64,
                                            GDS_SNP_LAYOUT_SNP_MAJOR));
        CHECK_OK(gds_snp_read_dosage_by_sample(g, 0, n_ssel, f, n,
                 GDS_SV_FLOAT32, GDS_SNP_LAYOUT_SNP_MAJOR));
        for (i = 0; i < n; i++)
        {
            double r = rd ? rd[i] : (ref[i] >= 0 ? ref[i] : NAN);
            if (!same_double(d[i], r)) bad++;
            if (!same_double((double)f[i], (double)(float)r)) badf++;
        }
        CHECK(bad == 0);
        CHECK(badf == 0);
        free(d); free(f); free(rd);
    }

    /* statistics */
    {
        int64_t m;
        double *af = gread_f64("afreq", &m), *maf = gread_f64("maf", &m);
        double *miss = gread_f64("missing", &m);
        double *smiss = gread_f64("sample.missing", &m);
        double *o1 = (double *)malloc(sizeof(double) * (size_t)n_vsel);
        double *o2 = (double *)malloc(sizeof(double) * (size_t)n_vsel);
        double *o3 = (double *)malloc(sizeof(double) * (size_t)n_vsel);
        double *o4 = (double *)malloc(sizeof(double) * (size_t)n_ssel);
        int64_t bad = 0;
        CHECK_OK(gds_snp_snp_stats(g, o1, o2, o3, n_vsel));
        for (i = 0; i < n_vsel; i++)
            if (!same_double(o1[i], af[i]) || !same_double(o2[i], maf[i]) ||
                !same_double(o3[i], miss[i])) bad++;
        CHECK(bad == 0);
        CHECK_OK(gds_snp_snp_stats(g, NULL, o2, NULL, n_vsel));
        CHECK_OK(gds_snp_sample_missing(g, o4, n_ssel));
        for (i = 0; i < n_ssel; i++) if (!same_double(o4[i], smiss[i])) bad++;
        CHECK(bad == 0);
        free(af); free(maf); free(miss); free(smiss);
        free(o1); free(o2); free(o3); free(o4);
    }

    /* a chromosome region */
    mask = (uint8_t *)malloc((size_t)(nv_all > ns_all ? nv_all : ns_all));
    {
        gds_node_t *r = gnode("region");
        char chrom[64];
        int64_t from = gds_attr_int(r, "from"), to = gds_attr_int(r, "to");
        int64_t *k = gread_i64("region/snp.idx", &n);
        gds_attr_str(r, "chrom", chrom, sizeof chrom);
        CHECK_OK(gds_snp_select_all(g));
        CHECK_OK(gds_snp_select_chrom(g, chrom, from, to, GDS_SNP_SEL_SET));
        CHECK(gds_snp_num_snp(g, 1) == n);
        CHECK_OK(gds_snp_get_snp_mask(g, mask, nv_all));
        check_mask(mask, nv_all, k, n);

        /* intersect and union with the SNP selection by index */
        {
            int64_t a = 0, u = 0, j = 0, q = 0;
            for (i = 0; i < nv_all; i++)
            {
                int in_k = (j < n && k[j] == i), in_v = (q < n_vsel && vsel[q] == i);
                if (in_k) j++;
                if (in_v) q++;
                if (in_k && in_v) a++;
                if (in_k || in_v) u++;
            }
            CHECK_OK(gds_snp_select_snp_index(g, vsel, n_vsel,
                                              GDS_SNP_SEL_INTERSECT));
            CHECK(gds_snp_num_snp(g, 1) == a);
            CHECK_OK(gds_snp_select_chrom(g, chrom, from, to, GDS_SNP_SEL_SET));
            CHECK_OK(gds_snp_select_snp_index(g, vsel, n_vsel,
                                              GDS_SNP_SEL_UNION));
            CHECK(gds_snp_num_snp(g, 1) == u);
        }
        free(k);
    }

    /* selection by ID */
    {
        int64_t m;
        char **ids = gread_cstr("id.sample", &n);
        int64_t *k = gread_i64("id.sample.idx", &m);
        CHECK_OK(gds_snp_select_all(g));
        CHECK_OK(gds_snp_select_sample_id(g, (const char *const *)ids, n,
                                          GDS_SNP_SEL_SET));
        CHECK_OK(gds_snp_get_sample_mask(g, mask, ns_all));
        check_mask(mask, ns_all, k, m);
        free_cstr(ids, n); free(k);

        ids = gread_cstr("id.snp", &n);
        k = gread_i64("id.snp.idx", &m);
        CHECK_OK(gds_snp_select_snp_id(g, (const char *const *)ids, n,
                                       GDS_SNP_SEL_SET));
        CHECK_OK(gds_snp_get_snp_mask(g, mask, nv_all));
        check_mask(mask, nv_all, k, m);

        /* an unknown ID fails and keeps the selection */
        {
            const char *bad[2];
            bad[0] = ids[0];
            bad[1] = "no-such-id";
            CHECK(gds_snp_select_snp_id(g, bad, 2, GDS_SNP_SEL_SET) == -1);
            CHECK(strstr(gds_last_error(), "no-such-id") != NULL);
            CHECK(gds_snp_num_snp(g, 1) == m);
        }
        free_cstr(ids, n); free(k);
    }

    free(mask); free(ref); free(ssel); free(vsel);
    CHECK_OK(gds_snp_close(g));
}

/* ---- specific cases ----------------------------------------------------- */
static void test_errors(const char *hapmap, const char *seqarray)
{
    gds_snp_t *g;
    int64_t idx[2] = { 0, 100000 };
    int8_t buf[16];
    uint8_t mask[3] = { 1, 0, 1 };

    printf("errors\n");
    CHECK(gds_snp_open(seqarray) == NULL);
    CHECK(strstr(gds_last_error(), "SeqArray") != NULL);
    CHECK(gds_snp_open("no-such-file.gds") == NULL);
    CHECK(gds_snp_num_snp(NULL, 1) == -1);

    g = gds_snp_open(hapmap);
    CHECK(g != NULL);
    if (!g) return;
    /* the selection is unchanged after an error */
    CHECK(gds_snp_select_sample_index(g, idx, 2, GDS_SNP_SEL_SET) == -1);
    CHECK(gds_snp_num_sample(g, 1) == 279);
    CHECK(gds_snp_select_sample_mask(g, mask, 3, GDS_SNP_SEL_SET) == -1);
    CHECK(gds_snp_select_sample_index(g, idx, 1, (gds_snp_sel_t)7) == -1);
    CHECK(gds_snp_num_sample(g, 1) == 279);
    /* ranges and buffers */
    CHECK(gds_snp_read_geno_by_snp(g, 9088, 1, buf, 16,
                                   GDS_SNP_LAYOUT_SNP_MAJOR) == -1);
    CHECK(gds_snp_read_geno_by_snp(g, 0, 1, buf, 16,
                                   GDS_SNP_LAYOUT_SNP_MAJOR) == -1);
    CHECK(strstr(gds_last_error(), "buffer") != NULL);
    CHECK(gds_snp_read_geno_by_snp(g, 9088, 0, buf, 0,
                                   GDS_SNP_LAYOUT_SNP_MAJOR) == 0);
    CHECK(gds_snp_read_geno_by_snp(g, 0, 0, buf, 0, (gds_snp_layout_t)5) == -1);
    CHECK(gds_snp_read_snp_var(g, "sample.id", 0, 1, buf, 16, GDS_SV_INT8) == -1);
    CHECK(gds_snp_read_snp_var(g, "no.such.var", 0, 1, buf, 16,
                               GDS_SV_INT8) == -1);
    CHECK(gds_snp_select_chrom(g, "chrZ", 0, -1, GDS_SNP_SEL_SET) == -1);

    /* integer chromosome codes: a name and its code */
    {
        int64_t nx;
        CHECK_OK(gds_snp_select_chrom(g, "X", 0, -1, GDS_SNP_SEL_SET));
        nx = gds_snp_num_snp(g, 1);
        CHECK(nx == 365);
        CHECK_OK(gds_snp_select_chrom(g, "23", 0, -1, GDS_SNP_SEL_SET));
        CHECK(gds_snp_num_snp(g, 1) == nx);
        CHECK_OK(gds_snp_select_chrom(g, "21", 0, -1, GDS_SNP_SEL_UNION));
        CHECK(gds_snp_num_snp(g, 1) == nx + 126);
    }

    /* an empty selection */
    {
        double af[1], miss[300];
        CHECK_OK(gds_snp_select_all(g));
        CHECK_OK(gds_snp_select_snp_index(g, idx, 1, GDS_SNP_SEL_SET));
        CHECK_OK(gds_snp_select_sample_index(g, NULL, 0, GDS_SNP_SEL_SET));
        CHECK(gds_snp_num_sample(g, 1) == 0);
        CHECK_OK(gds_snp_read_geno_by_snp(g, 0, 1, buf, 0,
                                          GDS_SNP_LAYOUT_SNP_MAJOR));
        CHECK_OK(gds_snp_snp_stats(g, af, NULL, miss, 1));
        CHECK(isnan(af[0]) && isnan(miss[0]));
    }
    CHECK_OK(gds_snp_close(g));
}

static void test_dosage_rounding(const char *fn)
{
    gds_snp_t *g = gds_snp_open(fn);
    int8_t geno[50];
    printf("dosage rounding\n");
    CHECK(g != NULL);
    if (!g) return;
    /* the first SNP of samples 1-4 has the dosages 0.5, 1.5, 2, 0 */
    CHECK_OK(gds_snp_read_geno_by_snp(g, 0, 1, geno, 50,
                                      GDS_SNP_LAYOUT_SNP_MAJOR));
    CHECK(geno[0] == 1 && geno[1] == 2 && geno[2] == 2 && geno[3] == 0);
    CHECK_OK(gds_snp_close(g));
}

static void test_from_file(const char *fn)
{
    gds_file_t *f = gds_open(fn, GDS_READ);
    gds_snp_t *g;
    int8_t geno[279];
    printf("from_file\n");
    CHECK(f != NULL);
    if (!f) return;
    g = gds_snp_from_file(f);
    CHECK(g != NULL);
    if (g)
    {
        CHECK(gds_snp_file(g) == f);
        CHECK_OK(gds_snp_read_geno_by_snp(g, 0, 1, geno, 279,
                                          GDS_SNP_LAYOUT_SNP_MAJOR));
        CHECK_OK(gds_snp_close(g));
    }
    /* the file is still open */
    CHECK(gds_node_by_path(gds_root(f), "genotype") != NULL);
    CHECK_OK(gds_close(f));
}

int main(int argc, char *argv[])
{
    char hapmap[4096], seqarray[4096], snporder[4096], dosage[4096];
    if (argc != 3)
    {
        printf("usage: %s <examples/data> <tests/genetics/data>\n", argv[0]);
        return 2;
    }
    strcpy(hapmap, join(argv[1], "hapmap_geno.gds"));
    strcpy(seqarray, join(argv[1], "CEU_Exon.gds"));
    strcpy(snporder, join(argv[2], "snp_snporder.gds"));
    strcpy(dosage, join(argv[2], "snp_dosage.gds"));

    golden = gds_open(join(argv[2], "snp_golden.gds"), GDS_READ);
    if (!golden) { printf("cannot open the reference values: %s\n",
                          gds_last_error()); return 1; }

    test_file(hapmap, "hapmap", 0, GDS_SNP_LAYOUT_SNP_MAJOR);
    test_file(snporder, "snporder", 0, GDS_SNP_LAYOUT_SAMPLE_MAJOR);
    test_file(dosage, "dosage", 1, GDS_SNP_LAYOUT_SNP_MAJOR);
    test_errors(hapmap, seqarray);
    test_dosage_rounding(dosage);
    test_from_file(hapmap);

    gds_close(golden);
    if (failed) { printf("%d check(s) failed\n", failed); return 1; }
    printf("all checks passed\n");
    return 0;
}
