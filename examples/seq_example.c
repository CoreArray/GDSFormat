/* Read a SeqArray file with corearray_seq.h: select a region and some
 * samples, read their genotypes block by block, and compute the allele
 * frequencies.
 *
 *   ./seq_example [file.gds]       (default: examples/data/CEU_Exon.gds)
 */
#include <corearray_seq.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(expr) do { if ((expr) < 0) { \
    printf("error: %s\n", gds_last_error()); return 1; } } while (0)

int main(int argc, char *argv[])
{
    const char *fn = (argc > 1) ? argv[1] : "examples/data/CEU_Exon.gds";
    gds_seq_t *g = gds_seq_open(fn);
    int64_t ns, nv, i, j, st, het = 0, miss = 0, idx[50];
    int ploidy;
    int8_t *geno;
    double *freq;
    const int64_t block = 256;

    if (!g) { printf("error: %s\n", gds_last_error()); return 1; }
    ploidy = gds_seq_ploidy(g);
    printf("%s: %lld samples, %lld variants, ploidy %d\n", fn,
        (long long)gds_seq_num_sample(g, 0),
        (long long)gds_seq_num_variant(g, 0), ploidy);

    /* the first 50 samples, and the variants on chromosome 1 up to 50 Mb */
    for (i = 0; i < 50; i++) idx[i] = i;
    CHECK(gds_seq_select_sample_index(g, idx, 50, GDS_SEQ_SEL_SET));
    CHECK(gds_seq_select_chrom(g, "1", 0, 50000000, GDS_SEQ_SEL_SET));
    ns = gds_seq_num_sample(g, 1);
    nv = gds_seq_num_variant(g, 1);
    printf("selected: %lld samples, %lld variants\n", (long long)ns,
        (long long)nv);

    /* the alleles, `block` variants at a time ([variant][sample][ploidy]):
     * count the heterozygous and the missing genotypes */
    geno = (int8_t *)malloc((size_t)(block * ns * ploidy));
    for (st = 0; st < nv; st += block)
    {
        int64_t cnt = (nv - st < block) ? nv - st : block;
        CHECK(gds_seq_read_geno_by_variant(g, st, cnt, geno,
            block * ns * ploidy, GDS_SV_INT8, GDS_SEQ_LAYOUT_VARIANT_MAJOR));
        for (i = 0; i < cnt * ns; i++)
        {
            const int8_t *a = geno + i * ploidy;
            int k, m = 0, diff = 0;
            for (k = 0; k < ploidy; k++)
            {
                if (a[k] < 0) m = 1;
                else if (a[k] != a[0]) diff = 1;
            }
            if (m) miss++; else if (diff) het++;
        }
    }
    free(geno);
    printf("genotypes: %lld heterozygous, %lld missing\n", (long long)het,
        (long long)miss);

    /* the frequencies of the reference allele of the first variants */
    freq = (double *)malloc(sizeof(double) * (size_t)(nv > 0 ? nv : 1));
    CHECK(gds_seq_variant_stats(g, freq, NULL, NULL, nv));
    for (j = 0; j < 5 && j < nv; j++)
    {
        char buf[256];
        int32_t len[1];
        int64_t n = gds_seq_read_variant_str(g, "$chrom_pos_allele", j, 1, buf,
                                             sizeof buf - 1, len);
        CHECK(n);
        buf[n < (int64_t)sizeof buf ? n : 0] = '\0';
        printf("  %s  freq of the reference allele = %.4f\n", buf, freq[j]);
    }
    free(freq);

    CHECK(gds_seq_close(g));
    return 0;
}
