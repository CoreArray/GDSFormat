/* Tests of the SeqArray reader (corearray_seq.h) against reference values
 * computed by the SeqArray R package (tests/genetics/make_seq_golden.R).
 *
 *   ./seq_test <examples/data> <tests/genetics/data>
 */
#include <corearray_seq.h>
#include "golden.h"

/* ---- comparisons -------------------------------------------------------- */

/* The strings `name` of the selected samples (or variants) against `ref`. */
static void check_str(gds_seq_t *g, int sample, const char *name,
                      const char *ref)
{
    int64_t n, n2, total;
    int32_t *len, *len2;
    char *buf = gread_str(ref, &n, &len), *buf2;
    CHECK(n == (sample ? gds_seq_num_sample(g, 1) :
                         gds_seq_num_variant(g, 1)));
    len2 = (int32_t *)malloc(sizeof(int32_t) * (size_t)(n > 0 ? n : 1));
    total = sample ? gds_seq_read_sample_str(g, name, 0, n, NULL, 0, len2) :
                     gds_seq_read_variant_str(g, name, 0, n, NULL, 0, len2);
    CHECK(total >= 0);
    buf2 = (char *)malloc((size_t)(total > 0 ? total : 1));
    n2 = sample ? gds_seq_read_sample_str(g, name, 0, n, buf2, total, len2) :
                  gds_seq_read_variant_str(g, name, 0, n, buf2, total, len2);
    CHECK(n2 == total);
    CHECK(memcmp(len, len2, sizeof(int32_t) * (size_t)n) == 0);
    CHECK(memcmp(buf, buf2, (size_t)total) == 0);
    free(buf); free(len); free(buf2); free(len2);
}

/* What a block read returns. */
enum { K_GENO, K_DOSAGE_REF, K_DOSAGE_ALT, K_PHASE };

/* A block of variants, or of samples if `by_sample`. */
static int read_kind(gds_seq_t *g, int kind, int by_sample, int64_t st,
                     int64_t cnt, void *out, int64_t n, gds_svtype_t sv,
                     gds_seq_layout_t layout)
{
    switch (kind)
    {
    case K_GENO:
        return by_sample ?
            gds_seq_read_geno_by_sample(g, st, cnt, out, n, sv, layout) :
            gds_seq_read_geno_by_variant(g, st, cnt, out, n, sv, layout);
    case K_DOSAGE_REF:
    case K_DOSAGE_ALT:
        {
            gds_seq_dosage_t a = (kind == K_DOSAGE_REF) ?
                GDS_SEQ_DOSAGE_REF : GDS_SEQ_DOSAGE_ALT;
            return by_sample ?
                gds_seq_read_dosage_by_sample(g, st, cnt, out, n, sv, a,
                                              layout) :
                gds_seq_read_dosage_by_variant(g, st, cnt, out, n, sv, a,
                                               layout);
        }
    default:
        return by_sample ?
            gds_seq_read_phase_by_sample(g, st, cnt, (int8_t *)out, n,
                                         layout) :
            gds_seq_read_phase_by_variant(g, st, cnt, (int8_t *)out, n,
                                          layout);
    }
}

/* The position in a block of the value (variant v, sample s, e): a block
 * of `cnt` variants from `st` (or of samples if `by_sample`), of `nv`
 * variants and `ns` samples in all, laid out as `layout`. */
static int64_t block_pos(int by_sample, gds_seq_layout_t layout, int64_t st,
                         int64_t cnt, int64_t nv, int64_t ns, int64_t v,
                         int64_t s, int64_t elem, int64_t e)
{
    /* the variant and sample in the block, and their numbers */
    const int64_t vb = by_sample ? v : v - st, sb = by_sample ? s - st : s;
    const int64_t nvb = by_sample ? nv : cnt, nsb = by_sample ? cnt : ns;
    return (layout == GDS_SEQ_LAYOUT_VARIANT_MAJOR) ?
        (vb * nsb + sb) * elem + e : (sb * nvb + vb) * elem + e;
}

/* Value k of `out` as an integer: -1 for NaN, and -999 for a float that is
 * not an integer. */
static int32_t value_at(const void *out, gds_svtype_t sv, int64_t k)
{
    double d;
    switch (sv)
    {
    case GDS_SV_INT8:  return ((const int8_t *)out)[k];
    case GDS_SV_INT16: return ((const int16_t *)out)[k];
    case GDS_SV_INT32: return ((const int32_t *)out)[k];
    case GDS_SV_FLOAT32: d = ((const float *)out)[k]; break;
    default: d = ((const double *)out)[k]; break;
    }
    if (isnan(d)) return -1;
    return (d == floor(d)) ? (int32_t)d : -999;
}

static size_t sv_size(gds_svtype_t sv)
{
    switch (sv)
    {
    case GDS_SV_INT8:    return 1;
    case GDS_SV_INT16:   return 2;
    case GDS_SV_FLOAT64: return 8;
    default:             return 4;
    }
}

/* Read the values `kind` in blocks of `blk` variants (or samples if
 * `by_sample`) as `sv` in `layout`, from the last block if `reverse`, and
 * compare them with the reference ref[variant][sample][elem]. */
static void check_blocks(gds_seq_t *g, int kind, const int32_t *ref,
                         int64_t elem, int64_t blk, gds_svtype_t sv,
                         gds_seq_layout_t layout, int reverse, int by_sample)
{
    const int64_t ns = gds_seq_num_sample(g, 1), nv = gds_seq_num_variant(g, 1);
    const int64_t n_all = by_sample ? ns : nv, n_other = by_sample ? nv : ns;
    const int64_t n_blk = (n_all + blk - 1) / blk, n = blk * n_other * elem;
    void *out = malloc(sv_size(sv) * (size_t)(n + 1));
    int64_t b, bad = 0;
    for (b = 0; b < n_blk; b++)
    {
        int64_t st = (reverse ? n_blk - 1 - b : b) * blk;
        int64_t cnt = (n_all - st < blk) ? n_all - st : blk, i, j, e;
        CHECK(read_kind(g, kind, by_sample, st, cnt, out, n, sv, layout) == 0);
        for (i = st; i < st + cnt; i++)
            for (j = 0; j < n_other; j++)
            {
                const int64_t v = by_sample ? j : i, s = by_sample ? i : j;
                for (e = 0; e < elem; e++)
                {
                    int64_t k = block_pos(by_sample, layout, st, cnt, nv, ns,
                                          v, s, elem, e);
                    if (value_at(out, sv, k) != ref[(v * ns + s) * elem + e])
                        bad++;
                }
            }
    }
    if (bad)
        printf("  %lld wrong values (kind=%d, blk=%lld, sv=%d, layout=%d, "
               "reverse=%d, by_sample=%d)\n", (long long)bad, kind,
               (long long)blk, (int)sv, (int)layout, reverse, by_sample);
    CHECK(bad == 0);
    free(out);
}

/* All the block sizes, layouts and directions, by variant and also by
 * sample if `by_sample` (but single variants only forward: a read before
 * the last one restarts the decompression of a compressed block, which is
 * slow). */
static void check_all_blocks(gds_seq_t *g, int kind, const int32_t *ref,
                             int64_t elem, gds_svtype_t sv, int by_sample)
{
    static const int64_t blks[] = { 1, 7, 64, 100000 };
    int b, rev, lay, bs;
    for (bs = 0; bs <= by_sample; bs++)
        for (b = 0; b < 4; b++)
            for (rev = 0; rev < (blks[b] > 1 || bs ? 2 : 1); rev++)
                for (lay = 0; lay < 2; lay++)
                    check_blocks(g, kind, ref, elem, blks[b], sv,
                                 (gds_seq_layout_t)lay, rev, bs);
}

static int32_t *gread_i32(const char *name, int64_t *n)
{ return (int32_t *)gread(name, GDS_SV_INT32, sizeof(int32_t), n); }

/* 1 if the file of `g` has the node `path`, e.g. genotype/~data. */
static int has_node(gds_seq_t *g, const char *path)
{
    return gds_node_by_path(gds_root(gds_seq_file(g)), path) != NULL;
}

/* Without the data stored by sample, reading `kind` by sample fails. */
static void check_no_by_sample(gds_seq_t *g, int kind)
{
    const int64_t n = gds_seq_num_variant(g, 1) * gds_seq_ploidy(g) + 1;
    double *buf = (double *)malloc(sizeof(double) * (size_t)n);
    CHECK(read_kind(g, kind, 1, 0, 1, buf, n,
                    kind == K_GENO ? GDS_SV_INT32 :
                    kind == K_PHASE ? GDS_SV_INT8 : GDS_SV_FLOAT64,
                    GDS_SEQ_LAYOUT_SAMPLE_MAJOR) == -1);
    CHECK(strstr(gds_last_error(), "seqOptimize") != NULL);
    free(buf);
}

/* Dosages from DS read in blocks of `blk` variants as `sv` (float or
 * double) in `layout`, against ref[variant][sample]. */
static void check_ds_blocks(gds_seq_t *g, gds_seq_dosage_t allele,
                            const double *ref, int64_t blk, gds_svtype_t sv,
                            gds_seq_layout_t layout, int reverse,
                            int by_sample)
{
    const int64_t ns = gds_seq_num_sample(g, 1), nv = gds_seq_num_variant(g, 1);
    const int64_t n_all = by_sample ? ns : nv, n_other = by_sample ? nv : ns;
    const int64_t n_blk = (n_all + blk - 1) / blk, n = blk * n_other;
    void *out = malloc(sizeof(double) * (size_t)(n + 1));
    int64_t b, bad = 0;
    for (b = 0; b < n_blk; b++)
    {
        int64_t st = (reverse ? n_blk - 1 - b : b) * blk;
        int64_t cnt = (n_all - st < blk) ? n_all - st : blk, i, j;
        CHECK_OK(read_kind(g, allele == GDS_SEQ_DOSAGE_REF ? K_DOSAGE_REF :
                           K_DOSAGE_ALT, by_sample, st, cnt, out, n, sv,
                           layout));
        for (i = st; i < st + cnt; i++)
            for (j = 0; j < n_other; j++)
            {
                const int64_t v = by_sample ? j : i, s = by_sample ? i : j;
                int64_t k = block_pos(by_sample, layout, st, cnt, nv, ns, v,
                                      s, 1, 0);
                double r = ref[v * ns + s];
                if (sv == GDS_SV_FLOAT32)
                {
                    if (!same_double(((float *)out)[k], (double)(float)r)) bad++;
                } else if (!same_double(((double *)out)[k], r)) bad++;
            }
    }
    if (bad)
        printf("  %lld wrong dosages (allele=%d, blk=%lld, sv=%d, layout=%d, "
               "reverse=%d, by_sample=%d)\n", (long long)bad, (int)allele,
               (long long)blk, (int)sv, (int)layout, reverse, by_sample);
    CHECK(bad == 0);
    free(out);
}

/* Genotypes, dosages and phases against the reference values. */
static void check_geno(gds_seq_t *g, int64_t ploidy)
{
    const int64_t ns = gds_seq_num_sample(g, 1), nv = gds_seq_num_variant(g, 1);
    const int gt = has_node(g, "genotype/~data"), pt = has_node(g, "phase/~data");
    int64_t n, i;
    int32_t *ref, max_allele = 0;
    int bs;

    /* genotypes: as int32 in all blocks; as int16 and int8 at once */
    ref = gread_i32("geno", &n);
    CHECK(n == nv * ns * ploidy);
    for (i = 0; i < n; i++) if (ref[i] > max_allele) max_allele = ref[i];
    check_all_blocks(g, K_GENO, ref, ploidy, GDS_SV_INT32, gt);
    for (bs = 0; bs <= gt; bs++)
    {
        check_blocks(g, K_GENO, ref, ploidy, 100000, GDS_SV_INT16,
                     GDS_SEQ_LAYOUT_VARIANT_MAJOR, 0, bs);
        check_blocks(g, K_GENO, ref, ploidy, 100000, GDS_SV_INT16,
                     GDS_SEQ_LAYOUT_SAMPLE_MAJOR, 0, bs);
        if (max_allele <= 127)
            check_blocks(g, K_GENO, ref, ploidy, 64, GDS_SV_INT8,
                         GDS_SEQ_LAYOUT_SAMPLE_MAJOR, 0, bs);
    }
    free(ref);

    /* dosages: as int8 in all blocks; as float and double at once */
    {
        static const int kinds[2] = { K_DOSAGE_REF, K_DOSAGE_ALT };
        static const char *const names[2] = { "dosage", "dosage.alt" };
        int k;
        for (k = 0; k < 2; k++)
        {
            ref = gread_i32(names[k], &n);
            CHECK(n == nv * ns);
            check_all_blocks(g, kinds[k], ref, 1, GDS_SV_INT8, gt);
            for (bs = 0; bs <= gt; bs++)
            {
                check_blocks(g, kinds[k], ref, 1, 100000, GDS_SV_FLOAT32,
                             GDS_SEQ_LAYOUT_SAMPLE_MAJOR, 0, bs);
                check_blocks(g, kinds[k], ref, 1, 64, GDS_SV_FLOAT64,
                             GDS_SEQ_LAYOUT_VARIANT_MAJOR, 1, bs);
            }
            free(ref);
        }
    }

    /* phases */
    ref = gread_i32("phase", &n);
    CHECK(n == nv * ns * (ploidy - 1));
    check_all_blocks(g, K_PHASE, ref, ploidy - 1, GDS_SV_INT8, pt);
    free(ref);

    /* without the data stored by sample, reading by sample fails */
    if (!gt)
    {
        check_no_by_sample(g, K_GENO);
        check_no_by_sample(g, K_DOSAGE_REF);
    }
    if (!pt) check_no_by_sample(g, K_PHASE);
}

/* Dosages from DS, in a file without genotypes. */
static void check_ds(gds_seq_t *g)
{
    const int64_t ns = gds_seq_num_sample(g, 1), nv = gds_seq_num_variant(g, 1);
    static const int64_t blks[] = { 1, 7, 100000 };
    const int dt = has_node(g, "annotation/format/DS/~data");
    int64_t n;
    int k, b, lay, bs;
    int8_t buf[64];
    if (!dt) check_no_by_sample(g, K_DOSAGE_ALT);
    for (k = 0; k < 2; k++)
    {
        double *ref = gread_f64(k ? "ds.alt" : "ds.ref", &n);
        CHECK(n == nv * ns);
        for (bs = 0; bs <= dt; bs++)
            for (b = 0; b < 3; b++)
                for (lay = 0; lay < 2; lay++)
                {
                    check_ds_blocks(g, (gds_seq_dosage_t)k, ref, blks[b],
                                    GDS_SV_FLOAT64, (gds_seq_layout_t)lay, 0,
                                    bs);
                    check_ds_blocks(g, (gds_seq_dosage_t)k, ref, blks[b],
                                    GDS_SV_FLOAT32, (gds_seq_layout_t)lay,
                                    blks[b] > 1, bs);
                }
        free(ref);
    }
    /* no genotypes, phases, or dosages as integers */
    CHECK(gds_seq_read_geno_by_variant(g, 0, 1, buf, 64, GDS_SV_INT8,
          GDS_SEQ_LAYOUT_VARIANT_MAJOR) == -1);
    CHECK(strstr(gds_last_error(), "no genotypes") != NULL);
    CHECK(gds_seq_read_phase_by_variant(g, 0, 1, buf, 64,
          GDS_SEQ_LAYOUT_VARIANT_MAJOR) == -1);
    CHECK(gds_seq_read_dosage_by_variant(g, 0, 1, buf, 64, GDS_SV_INT8,
          GDS_SEQ_DOSAGE_REF, GDS_SEQ_LAYOUT_VARIANT_MAJOR) == -1);
    CHECK(gds_seq_read_geno_by_sample(g, 0, 1, buf, 64, GDS_SV_INT8,
          GDS_SEQ_LAYOUT_SAMPLE_MAJOR) == -1);
    CHECK(gds_seq_read_dosage_by_sample(g, 0, 1, buf, 64, GDS_SV_INT8,
          GDS_SEQ_DOSAGE_REF, GDS_SEQ_LAYOUT_SAMPLE_MAJOR) == -1);
}

/* An INFO (or FORMAT) field `name` against the reference values: the
 * number of values (or entries) per variant, and the values, read at once
 * and in blocks of 7 variants. */
static void check_field(gds_seq_t *g, int format, const char *name)
{
    const int64_t ns = gds_seq_num_sample(g, 1), nv = gds_seq_num_variant(g, 1);
    const int64_t per = format ? ns : 1;  /* values per entry */
    const char *kind = format ? "format" : "info";
    char p[256];
    int32_t *len, *cnt = (int32_t *)malloc(sizeof(int32_t) * (size_t)(nv + 1));
    int64_t n, total, i, bad = 0;
    int sv;

    snprintf(p, sizeof p, "%s/%s/len", kind, name);
    len = gread_i32(p, &n);
    total = format ? gds_seq_format_count(g, name, 0, nv, cnt) :
                     gds_seq_info_count(g, name, 0, nv, cnt);
    CHECK(n == nv && total >= 0);
    for (i = 0; i < nv && i < n; i++) if (cnt[i] != len[i]) bad++;
    CHECK(bad == 0);

    snprintf(p, sizeof p, "%s/%s/data", kind, name);
    sv = gds_svtype(gnode(p));
    if (sv == GDS_SV_STR_UTF8)
    {
        int32_t *rlen, *olen;
        char *ref = gread_str(p, &n, &rlen), *out;
        int64_t bytes;
        CHECK(n == total * per);
        olen = (int32_t *)malloc(sizeof(int32_t) * (size_t)(n + 1));
        bytes = format ?
            gds_seq_read_format_str(g, name, 0, nv, NULL, 0, olen) :
            gds_seq_read_info_str(g, name, 0, nv, NULL, 0, olen);
        CHECK(bytes >= 0);
        out = (char *)malloc((size_t)(bytes > 0 ? bytes : 1));
        CHECK(bytes == (format ?
            gds_seq_read_format_str(g, name, 0, nv, out, bytes, olen) :
            gds_seq_read_info_str(g, name, 0, nv, out, bytes, olen)));
        CHECK(memcmp(rlen, olen, sizeof(int32_t) * (size_t)n) == 0);
        CHECK(bytes <= 0 || memcmp(ref, out, (size_t)bytes) == 0);
        free(ref); free(rlen); free(out); free(olen);
    } else {
        /* numbers as double: integers are exact, and NA is INT32_MIN */
        const int is_int = (sv != GDS_SV_FLOAT32 && sv != GDS_SV_FLOAT64);
        double *ref = gread_f64(p, &n);
        double *out = (double *)malloc(sizeof(double) * (size_t)(n + 1));
        double *blk = (double *)malloc(sizeof(double) * (size_t)(n + 1));
        int64_t st, off = 0;
        CHECK(n == total * per);
        CHECK_OK(format ?
            gds_seq_read_format(g, name, 0, nv, out, n, GDS_SV_FLOAT64) :
            gds_seq_read_info(g, name, 0, nv, out, n, GDS_SV_FLOAT64));
        for (st = 0; st < nv; st += 7)
        {
            int64_t c = (nv - st < 7) ? nv - st : 7;
            int64_t m = format ? gds_seq_format_count(g, name, st, c, NULL) :
                                 gds_seq_info_count(g, name, st, c, NULL);
            CHECK_OK(format ?
                gds_seq_read_format(g, name, st, c, blk + off, m * per,
                                    GDS_SV_FLOAT64) :
                gds_seq_read_info(g, name, st, c, blk + off, m * per,
                                  GDS_SV_FLOAT64));
            off += m * per;
        }
        CHECK(off == n);
        bad = 0;
        for (i = 0; i < n; i++)
            if (!same_double(out[i], ref[i]) || !same_double(blk[i], ref[i]))
                bad++;
        if (is_int)
        {
            /* and as int32 */
            int32_t *o32 = (int32_t *)out;
            CHECK_OK(format ?
                gds_seq_read_format(g, name, 0, nv, o32, n, GDS_SV_INT32) :
                gds_seq_read_info(g, name, 0, nv, o32, n, GDS_SV_INT32));
            for (i = 0; i < n; i++) if ((double)o32[i] != ref[i]) bad++;
        }
        if (bad) printf("  %s %s: %lld wrong values\n", kind, name,
                        (long long)bad);
        CHECK(bad == 0);
        free(ref); free(out); free(blk);
    }
    free(len); free(cnt);
}

/* All the INFO and FORMAT fields listed in the reference values of the
 * file `name`. */
static void check_fields(gds_seq_t *g, const char *name)
{
    int k;
    for (k = 0; k < 2; k++)
    {
        const char *dir = golden_dir;
        char **nm;
        int64_t n, i;
        golden_dir = name;
        nm = gread_cstr(k ? "format.names" : "info.names", &n);
        golden_dir = dir;
        for (i = 0; i < n; i++) check_field(g, k, nm[i]);
        free_cstr(nm, n);
    }
}

/* The statistics against seqAlleleFreq() and seqMissing() of SeqArray. */
static void check_stats(gds_seq_t *g)
{
    const int64_t ns = gds_seq_num_sample(g, 1), nv = gds_seq_num_variant(g, 1);
    int64_t n, i, bad = 0;
    double *rf = gread_f64("ref.freq", &n), *maf = gread_f64("maf", &n);
    double *miss = gread_f64("missing", &n);
    double *smiss = gread_f64("sample.missing", &n);
    double *o1 = (double *)malloc(sizeof(double) * (size_t)(nv + 1));
    double *o2 = (double *)malloc(sizeof(double) * (size_t)(nv + 1));
    double *o3 = (double *)malloc(sizeof(double) * (size_t)(nv + 1));
    double *o4 = (double *)malloc(sizeof(double) * (size_t)(ns + 1));
    CHECK_OK(gds_seq_variant_stats(g, o1, o2, o3, nv));
    for (i = 0; i < nv; i++)
        if (!same_double(o1[i], rf[i]) || !same_double(o2[i], maf[i]) ||
            !same_double(o3[i], miss[i])) bad++;
    CHECK(bad == 0);
    CHECK_OK(gds_seq_variant_stats(g, NULL, o2, NULL, nv));
    for (i = 0; i < nv; i++) if (!same_double(o2[i], maf[i])) bad++;
    CHECK_OK(gds_seq_sample_missing(g, o4, ns));
    for (i = 0; i < ns; i++) if (!same_double(o4[i], smiss[i])) bad++;
    if (bad) printf("  %lld wrong statistics\n", (long long)bad);
    CHECK(bad == 0);
    CHECK(gds_seq_variant_stats(g, o1, NULL, NULL, nv - 1) == -1 || nv == 0);
    CHECK(gds_seq_sample_missing(g, o4, ns - 1) == -1 || ns == 0);
    free(rf); free(maf); free(miss); free(smiss);
    free(o1); free(o2); free(o3); free(o4);
}

/* The derived variables. */
static void check_derived(gds_seq_t *g)
{
    const int64_t nv = gds_seq_num_variant(g, 1);
    int64_t n, i, bad = 0;
    int32_t *ref = gread_i32("$num_allele", &n);
    int32_t *out = (int32_t *)malloc(sizeof(int32_t) * (size_t)(nv + 1));
    int32_t len[4];
    char buf[64];
    check_str(g, 0, "$ref", "$ref");
    check_str(g, 0, "$alt", "$alt");
    check_str(g, 0, "$chrom_pos", "$chrom_pos");
    check_str(g, 0, "$chrom_pos_allele", "$chrom_pos_allele");
    CHECK(n == nv);
    CHECK_OK(gds_seq_read_variant_var(g, "$num_allele", 0, nv, out, nv,
                                      GDS_SV_INT32));
    for (i = 0; i < nv; i++) if (out[i] != ref[i]) bad++;
    CHECK(bad == 0);
    /* as text, and the others are not numbers */
    if (nv >= 2)
    {
        CHECK(gds_seq_read_variant_str(g, "$num_allele", 0, 2, buf, sizeof buf,
                                       len) == len[0] + len[1]);
        buf[len[0]] = '\0';  /* the first one */
        CHECK(atoi(buf) == ref[0]);
    }
    CHECK(gds_seq_read_variant_var(g, "$ref", 0, 1, out, 1, GDS_SV_INT32) == -1);
    free(ref); free(out);
}

/* ---- one test file ------------------------------------------------------ */

/* The reads with all samples and variants ("all"), or with the selection in
 * the reference values ("sub"). */
static void test_selection(const char *fn, const char *name, int sub)
{
    char dir[256];
    gds_seq_t *g;
    int64_t nv, n, i, ploidy;

    snprintf(dir, sizeof dir, "%s/%s", name, sub ? "sub" : "all");
    golden_dir = dir;
    printf("%s (%s): %s\n", name, sub ? "a selection" : "all", fn);
    g = gds_seq_open(fn);
    CHECK(g != NULL);
    if (!g) return;
    ploidy = gds_attr_int(gds_node_by_path(gds_root(golden), name), "ploidy");
    CHECK(gds_seq_ploidy(g) == ploidy);

    if (sub)
    {
        int64_t *ssel = gread_i64("sample.sel", &n);
        CHECK_OK(gds_seq_select_sample_index(g, ssel, n, GDS_SEQ_SEL_SET));
        CHECK(gds_seq_num_sample(g, 1) == n);
        free(ssel);
        ssel = gread_i64("variant.sel", &n);
        CHECK_OK(gds_seq_select_variant_index(g, ssel, n, GDS_SEQ_SEL_SET));
        CHECK(gds_seq_num_variant(g, 1) == n);
        free(ssel);
    }
    nv = gds_seq_num_variant(g, 1);

    /* variables */
    {
        int64_t *pos = gread_i64("position", &n);
        double *qual = gread_f64("qual", &i);
        int32_t *p = (int32_t *)malloc(sizeof(int32_t) * (size_t)n);
        double *q = (double *)malloc(sizeof(double) * (size_t)n);
        int64_t bad = 0;
        CHECK(n == nv && i == nv);
        CHECK_OK(gds_seq_read_variant_var(g, "position", 0, n, p, n,
                                          GDS_SV_INT32));
        CHECK_OK(gds_seq_read_variant_var(g, "annotation/qual", 0, n, q, n,
                                          GDS_SV_FLOAT64));
        for (i = 0; i < n; i++)
            if (p[i] != pos[i] || !same_double(q[i], qual[i])) bad++;
        CHECK(bad == 0);
        /* a part of them */
        CHECK_OK(gds_seq_read_variant_var(g, "position", 5, 10, p, 10,
                                          GDS_SV_INT32));
        for (i = 0; i < 10; i++) CHECK(p[i] == pos[i + 5]);
        free(pos); free(qual); free(p); free(q);
    }
    check_str(g, 1, "sample.id", "sample.id");
    check_str(g, 0, "variant.id", "variant.id");
    check_str(g, 0, "chromosome", "chromosome");
    check_str(g, 0, "allele", "allele");
    check_str(g, 0, "annotation/id", "annotation.id");

    /* genotypes, or dosages from DS */
    if (gds_node_by_path(gds_root(golden), join(dir, "geno")))
        check_geno(g, ploidy);
    else
        check_ds(g);

    /* sample annotation, INFO and FORMAT fields, derived variables */
    if (gds_node_by_path(gds_root(golden), join(dir, "sample.family")))
        check_str(g, 1, "sample.annotation/family", "sample.family");
    check_fields(g, name);
    check_derived(g);
    check_stats(g);

    CHECK_OK(gds_seq_close(g));
}

/* With the current selection, the values read by sample are those read by
 * variant: genotypes, phases and dosages, or dosages from DS (those that the
 * file stores by sample). */
static void check_by_sample_agrees(gds_seq_t *g)
{
    const int64_t ns = gds_seq_num_sample(g, 1), nv = gds_seq_num_variant(g, 1);
    const int64_t P = gds_seq_ploidy(g), n = ns * nv * P;
    gds_node_t *root = gds_root(gds_seq_file(g));
    const int geno = gds_node_by_path(root, "genotype/~data") != NULL;
    const int phase = gds_node_by_path(root, "phase/~data") != NULL;
    const int ds = geno ||
        gds_node_by_path(root, "annotation/format/DS/~data") != NULL;
    int32_t *a = (int32_t *)malloc(sizeof(int32_t) * (size_t)(n + 1));
    int32_t *b = (int32_t *)malloc(sizeof(int32_t) * (size_t)(n + 1));
    double *da = (double *)malloc(sizeof(double) * (size_t)(n + 1));
    double *db = (double *)malloc(sizeof(double) * (size_t)(n + 1));
    int64_t i, bad = 0;
    if (geno)
    {
        CHECK_OK(read_kind(g, K_GENO, 0, 0, nv, a, n, GDS_SV_INT32,
                           GDS_SEQ_LAYOUT_VARIANT_MAJOR));
        CHECK_OK(read_kind(g, K_GENO, 1, 0, ns, b, n, GDS_SV_INT32,
                           GDS_SEQ_LAYOUT_VARIANT_MAJOR));
        for (i = 0; i < n; i++) if (a[i] != b[i]) bad++;
    }
    if (phase)
    {
        int8_t *pa = (int8_t *)a, *pb = (int8_t *)b;
        const int64_t m = ns * nv * (P - 1);
        CHECK_OK(read_kind(g, K_PHASE, 0, 0, nv, pa, m, GDS_SV_INT8,
                           GDS_SEQ_LAYOUT_SAMPLE_MAJOR));
        CHECK_OK(read_kind(g, K_PHASE, 1, 0, ns, pb, m, GDS_SV_INT8,
                           GDS_SEQ_LAYOUT_SAMPLE_MAJOR));
        for (i = 0; i < m; i++) if (pa[i] != pb[i]) bad++;
    }
    if (ds)
    {
        CHECK_OK(read_kind(g, K_DOSAGE_ALT, 0, 0, nv, da, ns * nv,
                           GDS_SV_FLOAT64, GDS_SEQ_LAYOUT_VARIANT_MAJOR));
        CHECK_OK(read_kind(g, K_DOSAGE_ALT, 1, 0, ns, db, ns * nv,
                           GDS_SV_FLOAT64, GDS_SEQ_LAYOUT_VARIANT_MAJOR));
        for (i = 0; i < ns * nv; i++) if (!same_double(da[i], db[i])) bad++;
    }
    if (bad) printf("  %lld values differ by sample\n", (long long)bad);
    CHECK(bad == 0);
    free(a); free(b); free(da); free(db);
}

/* Selection by region and by ID, among all samples and variants. */
static void test_select(const char *fn, const char *name)
{
    gds_seq_t *g = gds_seq_open(fn);
    int64_t ns_all, nv_all, n, m;
    uint8_t *mask;

    golden_dir = name;
    printf("%s (selection)\n", name);
    CHECK(g != NULL);
    if (!g) return;
    ns_all = gds_seq_num_sample(g, 0);
    nv_all = gds_seq_num_variant(g, 0);
    mask = (uint8_t *)malloc((size_t)(nv_all > ns_all ? nv_all : ns_all));

    /* a chromosome region */
    {
        gds_node_t *r = gnode("region");
        char chrom[64];
        int64_t from = gds_attr_int(r, "from"), to = gds_attr_int(r, "to");
        int64_t *k = gread_i64("region/variant.idx", &n);
        int64_t idx[3];
        gds_attr_str(r, "chrom", chrom, sizeof chrom);
        CHECK_OK(gds_seq_select_chrom(g, chrom, from, to, GDS_SEQ_SEL_SET));
        CHECK(gds_seq_num_variant(g, 1) == n);
        CHECK_OK(gds_seq_get_variant_mask(g, mask, nv_all));
        check_mask(mask, nv_all, k, n);

        /* reading by sample in the region (whose first variant is not the
         * first one in the file), and every other sample from the second */
        {
            int64_t *idx = (int64_t *)malloc(sizeof(int64_t) * (size_t)ns_all);
            int64_t i, m2 = 0;
            for (i = 1; i < ns_all; i += 2) idx[m2++] = i;
            CHECK_OK(gds_seq_select_sample_index(g, idx, m2, GDS_SEQ_SEL_SET));
            check_by_sample_agrees(g);
            free(idx);
        }
        CHECK_OK(gds_seq_select_all(g));
        CHECK_OK(gds_seq_select_chrom(g, chrom, from, to, GDS_SEQ_SEL_SET));

        /* intersect and union with a selection by index: the first and the
         * last variants of the region, and variant 0 if it is not in it */
        idx[0] = k[0]; idx[1] = k[n - 1]; idx[2] = 0;
        m = (k[0] == 0) ? 2 : 3;
        CHECK_OK(gds_seq_select_variant_index(g, idx, m,
                                              GDS_SEQ_SEL_INTERSECT));
        CHECK(gds_seq_num_variant(g, 1) == (n > 1 ? 2 : 1));
        CHECK_OK(gds_seq_select_chrom(g, chrom, from, to, GDS_SEQ_SEL_SET));
        CHECK_OK(gds_seq_select_variant_index(g, idx, m, GDS_SEQ_SEL_UNION));
        CHECK(gds_seq_num_variant(g, 1) == n + (m == 3 ? 1 : 0));
        free(k);

        /* no upper bound: all the variants on the chromosome */
        {
            int32_t *len;
            int64_t j, off = 0, cnt = 0;
            char *s = gread_str("all/chromosome", &n, &len);
            for (j = 0; j < n; j++)
            {
                if ((size_t)len[j] == strlen(chrom) &&
                    memcmp(s + off, chrom, (size_t)len[j]) == 0) cnt++;
                off += len[j];
            }
            CHECK_OK(gds_seq_select_chrom(g, chrom, 0, -1, GDS_SEQ_SEL_SET));
            CHECK(gds_seq_num_variant(g, 1) == cnt);
            free(s); free(len);
        }
    }

    /* selection by ID */
    {
        char **ids = gread_cstr("id.sample", &n);
        int64_t *k = gread_i64("id.sample.idx", &m);
        CHECK_OK(gds_seq_select_all(g));
        CHECK_OK(gds_seq_select_sample_id(g, (const char *const *)ids, n,
                                          GDS_SEQ_SEL_SET));
        CHECK_OK(gds_seq_get_sample_mask(g, mask, ns_all));
        check_mask(mask, ns_all, k, m);
        free_cstr(ids, n); free(k);

        ids = gread_cstr("id.variant", &n);
        k = gread_i64("id.variant.idx", &m);
        CHECK_OK(gds_seq_select_variant_id(g, (const char *const *)ids, n,
                                           GDS_SEQ_SEL_SET));
        CHECK_OK(gds_seq_get_variant_mask(g, mask, nv_all));
        check_mask(mask, nv_all, k, m);

        /* an unknown ID fails and keeps the selection */
        {
            const char *bad[2];
            bad[0] = ids[0];
            bad[1] = "no-such-id";
            CHECK(gds_seq_select_variant_id(g, bad, 2, GDS_SEQ_SEL_SET) == -1);
            CHECK(strstr(gds_last_error(), "no-such-id") != NULL);
            CHECK(gds_seq_num_variant(g, 1) == m);
        }
        free_cstr(ids, n); free(k);
    }

    /* push and pop */
    {
        int64_t one = 1, two[2] = { 0, 2 }, ms = gds_seq_num_sample(g, 1);
        uint8_t *mask2 = (uint8_t *)malloc((size_t)nv_all);
        CHECK_OK(gds_seq_get_variant_mask(g, mask, nv_all));
        m = gds_seq_num_variant(g, 1);
        CHECK_OK(gds_seq_push_selection(g));
        CHECK_OK(gds_seq_select_variant_index(g, &one, 1, GDS_SEQ_SEL_SET));
        CHECK_OK(gds_seq_push_selection(g));
        CHECK_OK(gds_seq_select_sample_index(g, two, 2, GDS_SEQ_SEL_SET));
        CHECK(gds_seq_num_sample(g, 1) == 2);
        CHECK_OK(gds_seq_pop_selection(g));
        CHECK(gds_seq_num_sample(g, 1) == ms);
        CHECK(gds_seq_num_variant(g, 1) == 1);
        CHECK_OK(gds_seq_pop_selection(g));
        CHECK(gds_seq_num_variant(g, 1) == m);
        CHECK_OK(gds_seq_get_variant_mask(g, mask2, nv_all));
        CHECK(memcmp(mask, mask2, (size_t)nv_all) == 0);
        CHECK(gds_seq_pop_selection(g) == -1);
        CHECK(gds_seq_num_variant(g, 1) == m);
        free(mask2);
    }

    free(mask);
    CHECK_OK(gds_seq_close(g));
}

/* ---- specific cases ----------------------------------------------------- */
static void test_errors(const char *ceu, const char *small,
                        const char *hapmap, const char *snporder)
{
    gds_seq_t *g;
    int64_t idx[2] = { 0, 100000 };
    int8_t buf[64];
    uint8_t mask[3] = { 1, 0, 1 };

    printf("errors\n");
    CHECK(gds_seq_open(hapmap) == NULL);
    CHECK(strstr(gds_last_error(), "gds_snp_open") != NULL);
    CHECK(gds_seq_open(snporder) == NULL);
    CHECK(strstr(gds_last_error(), "gds_snp_open") != NULL);
    CHECK(gds_seq_open("no-such-file.gds") == NULL);
    CHECK(gds_seq_num_variant(NULL, 1) == -1);

    g = gds_seq_open(ceu);
    CHECK(g != NULL);
    if (!g) return;
    /* the selection is unchanged after an error */
    CHECK(gds_seq_select_sample_index(g, idx, 2, GDS_SEQ_SEL_SET) == -1);
    CHECK(gds_seq_num_sample(g, 1) == 90);
    CHECK(gds_seq_select_sample_mask(g, mask, 3, GDS_SEQ_SEL_SET) == -1);
    CHECK(gds_seq_select_sample_index(g, idx, 1, (gds_seq_sel_t)7) == -1);
    CHECK(gds_seq_num_sample(g, 1) == 90);
    /* ranges, buffers and types */
    CHECK(gds_seq_read_geno_by_variant(g, 1348, 1, buf, 64, GDS_SV_INT8,
                                       GDS_SEQ_LAYOUT_VARIANT_MAJOR) == -1);
    CHECK(gds_seq_read_geno_by_variant(g, 0, 1, buf, 64, GDS_SV_INT8,
                                       GDS_SEQ_LAYOUT_VARIANT_MAJOR) == -1);
    CHECK(strstr(gds_last_error(), "buffer") != NULL);
    CHECK(gds_seq_read_geno_by_variant(g, 1348, 0, buf, 0, GDS_SV_INT8,
                                       GDS_SEQ_LAYOUT_VARIANT_MAJOR) == 0);
    CHECK(gds_seq_read_geno_by_variant(g, 0, 0, buf, 0, GDS_SV_INT8,
                                       (gds_seq_layout_t)5) == -1);
    CHECK(gds_seq_read_geno_by_variant(g, 0, 0, buf, 0, GDS_SV_FLOAT32,
                                       GDS_SEQ_LAYOUT_VARIANT_MAJOR) == -1);
    CHECK(gds_seq_read_dosage_by_variant(g, 0, 0, buf, 0, GDS_SV_INT16,
          GDS_SEQ_DOSAGE_REF, GDS_SEQ_LAYOUT_VARIANT_MAJOR) == -1);
    CHECK(gds_seq_read_dosage_by_variant(g, 0, 0, buf, 0, GDS_SV_INT8,
          (gds_seq_dosage_t)2, GDS_SEQ_LAYOUT_VARIANT_MAJOR) == -1);
    CHECK(gds_seq_read_phase_by_variant(g, 0, 1, buf, 64,
                                        GDS_SEQ_LAYOUT_VARIANT_MAJOR) == -1);
    CHECK(gds_seq_read_variant_var(g, "sample.id", 0, 1, buf, 64,
                                   GDS_SV_INT8) == -1);
    CHECK(gds_seq_read_variant_var(g, "no.such.var", 0, 1, buf, 64,
                                   GDS_SV_INT8) == -1);
    /* INFO and FORMAT fields, and derived variables */
    {
        int32_t cnt[4];
        double v[4];
        CHECK(gds_seq_info_count(g, "NOPE", 0, 1, cnt) == -1);
        CHECK(gds_seq_format_count(g, "NOPE", 0, 1, cnt) == -1);
        CHECK(gds_seq_info_count(g, "AC", 1348, 1, cnt) == -1);
        CHECK(gds_seq_info_count(g, "AC", 0, 4, cnt) == 4);
        CHECK(gds_seq_read_info(g, "AC", 0, 4, v, 3, GDS_SV_FLOAT64) == -1);
        CHECK(strstr(gds_last_error(), "buffer") != NULL);
        CHECK(gds_seq_read_info(g, "AC", 0, 4, v, 4, GDS_SV_STR_UTF8) == -1);
        CHECK_OK(gds_seq_read_info(g, "annotation/info/AC", 0, 4, v, 4,
                                   GDS_SV_FLOAT64));
        CHECK(gds_seq_read_variant_str(g, "$nope", 0, 1, NULL, 0, cnt) == -1);
        CHECK(gds_seq_read_sample_str(g, "$ref", 0, 1, NULL, 0, cnt) == -1);
        CHECK(gds_seq_read_variant_str(g, "$ref", 1348, 1, NULL, 0, cnt) == -1);
    }
    /* an unknown chromosome selects nothing */
    CHECK_OK(gds_seq_select_chrom(g, "chrZ", 0, -1, GDS_SEQ_SEL_SET));
    CHECK(gds_seq_num_variant(g, 1) == 0);

    /* an empty selection of samples */
    CHECK_OK(gds_seq_select_all(g));
    CHECK_OK(gds_seq_select_sample_index(g, NULL, 0, GDS_SEQ_SEL_SET));
    CHECK(gds_seq_num_sample(g, 1) == 0);
    CHECK_OK(gds_seq_read_geno_by_variant(g, 0, 5, buf, 0, GDS_SV_INT8,
                                          GDS_SEQ_LAYOUT_SAMPLE_MAJOR));
    CHECK_OK(gds_seq_read_phase_by_variant(g, 0, 5, buf, 0,
                                           GDS_SEQ_LAYOUT_VARIANT_MAJOR));
    {
        double rf[1], miss[1];
        CHECK_OK(gds_seq_select_variant_index(g, idx, 1, GDS_SEQ_SEL_SET));
        CHECK_OK(gds_seq_variant_stats(g, rf, NULL, miss, 1));
        CHECK(isnan(rf[0]) && isnan(miss[0]));
        CHECK_OK(gds_seq_sample_missing(g, NULL, 0));
    }
    CHECK_OK(gds_seq_close(g));

    /* an allele index above 127 does not fit in int8_t: the variant at index
     * 39 of seq_small.gds has 131 alleles */
    g = gds_seq_open(small);
    CHECK(g != NULL);
    if (!g) return;
    {
        int16_t geno[48];
        int k, mx = 0;
        CHECK(gds_seq_read_geno_by_variant(g, 39, 1, buf, 48, GDS_SV_INT8,
              GDS_SEQ_LAYOUT_VARIANT_MAJOR) == -1);
        CHECK(strstr(gds_last_error(), "GDS_SV_INT8") != NULL);
        CHECK_OK(gds_seq_read_geno_by_variant(g, 39, 1, geno, 48,
                 GDS_SV_INT16, GDS_SEQ_LAYOUT_VARIANT_MAJOR));
        for (k = 0; k < 48; k++) if (geno[k] > mx) mx = geno[k];
        CHECK(mx == 130);
        /* the samples without the large indices can be read as int8_t */
        idx[0] = 5;
        CHECK_OK(gds_seq_select_sample_index(g, idx, 1, GDS_SEQ_SEL_SET));
        CHECK_OK(gds_seq_read_geno_by_variant(g, 39, 1, buf, 2, GDS_SV_INT8,
                 GDS_SEQ_LAYOUT_VARIANT_MAJOR));
    }
    CHECK_OK(gds_seq_close(g));
}

static void test_from_file(const char *fn, const char *hapmap)
{
    gds_file_t *f = gds_open(fn, GDS_READ);
    gds_seq_t *g;
    int8_t geno[180];
    printf("from_file\n");
    CHECK(f != NULL);
    if (!f) return;
    g = gds_seq_from_file(f);
    CHECK(g != NULL);
    if (g)
    {
        CHECK(gds_seq_file(g) == f);
        CHECK_OK(gds_seq_read_geno_by_variant(g, 0, 1, geno, 180, GDS_SV_INT8,
                 GDS_SEQ_LAYOUT_VARIANT_MAJOR));
        CHECK_OK(gds_seq_close(g));
    }
    /* the file is still open */
    CHECK(gds_node_by_path(gds_root(f), "genotype/data") != NULL);
    CHECK_OK(gds_close(f));

    /* a SNP GDS file */
    f = gds_open(hapmap, GDS_READ);
    CHECK(f != NULL);
    if (!f) return;
    CHECK(gds_seq_from_file(f) == NULL);
    CHECK_OK(gds_close(f));
}

int main(int argc, char *argv[])
{
    char ceu[4096], hapmap[4096], small[4096], small_t[4096], dosage[4096];
    char dosage_t[4096], snporder[4096];
    int sub;
    if (argc != 3)
    {
        printf("usage: %s <examples/data> <tests/genetics/data>\n", argv[0]);
        return 2;
    }
    strcpy(ceu, join(argv[1], "CEU_Exon.gds"));
    strcpy(hapmap, join(argv[1], "hapmap_geno.gds"));
    strcpy(small, join(argv[2], "seq_small.gds"));
    strcpy(small_t, join(argv[2], "seq_small_bysample.gds"));
    strcpy(dosage, join(argv[2], "seq_dosage.gds"));
    strcpy(dosage_t, join(argv[2], "seq_dosage_bysample.gds"));
    strcpy(snporder, join(argv[2], "snp_snporder.gds"));

    golden = gds_open(join(argv[2], "seq_golden.gds"), GDS_READ);
    if (!golden) { printf("cannot open the reference values: %s\n",
                          gds_last_error()); return 1; }

    for (sub = 0; sub < 2; sub++)
    {
        test_selection(ceu, "ceu", sub);
        test_selection(small, "small", sub);
        test_selection(small_t, "small", sub);   /* with genotype/~data */
        test_selection(dosage, "dosage", sub);
        test_selection(dosage_t, "dosage", sub);   /* with DS/~data */
    }
    test_select(ceu, "ceu");
    test_select(small, "small");
    test_select(small_t, "small");
    test_select(dosage, "dosage");
    test_select(dosage_t, "dosage");
    test_errors(ceu, small, hapmap, snporder);
    test_from_file(ceu, hapmap);

    gds_close(golden);
    if (failed) { printf("%d check(s) failed\n", failed); return 1; }
    printf("all checks passed\n");
    return 0;
}
