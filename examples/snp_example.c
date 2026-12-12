/* Read a SNP GDS file (the format of SNPRelate) with corearray_snp.h: select
 * a region and some samples, read their genotypes block by block, and compute
 * the allele frequencies.
 *
 *   ./snp_example [file.gds]       (default: examples/data/hapmap_geno.gds)
 */
#include <corearray_snp.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(expr) do { if ((expr) < 0) { \
    printf("error: %s\n", gds_last_error()); return 1; } } while (0)

int main(int argc, char *argv[])
{
    const char *fn = (argc > 1) ? argv[1] : "examples/data/hapmap_geno.gds";
    gds_snp_t *g = gds_snp_open(fn);
    int64_t ns, nv, i, j, st, idx[100];
    int8_t *geno;
    double *af;
    const int64_t block = 64;

    if (!g) { printf("error: %s\n", gds_last_error()); return 1; }
    printf("%s: %lld samples, %lld SNPs%s\n", fn,
        (long long)gds_snp_num_sample(g, 0), (long long)gds_snp_num_snp(g, 0),
        gds_snp_is_dosage(g) ? " (dosages)" : "");

    /* the first 100 samples, and the SNPs on chromosome 1 up to 50 Mb */
    for (i = 0; i < 100; i++) idx[i] = i;
    CHECK(gds_snp_select_sample_index(g, idx, 100, GDS_SNP_SEL_SET));
    CHECK(gds_snp_select_chrom(g, "1", 0, 50000000, GDS_SNP_SEL_SET));
    ns = gds_snp_num_sample(g, 1);
    nv = gds_snp_num_snp(g, 1);
    printf("selected: %lld samples, %lld SNPs\n", (long long)ns, (long long)nv);

    /* genotypes, `block` SNPs at a time: count the heterozygotes */
    geno = (int8_t *)malloc((size_t)(block * ns));
    for (st = 0; st < nv; st += block)
    {
        int64_t cnt = (nv - st < block) ? nv - st : block, het = 0;
        CHECK(gds_snp_read_geno_by_snp(g, st, cnt, geno, block * ns,
                                       GDS_SNP_LAYOUT_SNP_MAJOR));
        for (i = 0; i < cnt * ns; i++) if (geno[i] == 1) het++;
        if (st == 0)
            printf("heterozygotes in the first %lld SNPs: %lld\n",
                (long long)cnt, (long long)het);
    }
    free(geno);

    /* allele frequencies of the first SNPs */
    af = (double *)malloc(sizeof(double) * (size_t)(nv > 0 ? nv : 1));
    CHECK(gds_snp_snp_stats(g, af, NULL, NULL, nv));
    for (j = 0; j < 5 && j < nv; j++)
    {
        int32_t pos;
        CHECK(gds_snp_read_snp_var(g, "snp.position", j, 1, &pos, 1,
                                   GDS_SV_INT32));
        printf("  chr1:%d  freq of allele A = %.4f\n", (int)pos, af[j]);
    }
    free(af);

    CHECK(gds_snp_close(g));
    return 0;
}
