// Read a SNP GDS file (the format of SNPRelate) with the C++ wrapper
// corearray_snp.hpp: select a region and some samples, read their genotypes,
// and compute the allele frequencies.
//
//   ./snp_example_cpp [file.gds]   (default: examples/data/hapmap_geno.gds)

#include <corearray_snp.hpp>

#include <cstdio>
#include <string>
#include <vector>

int main(int argc, char *argv[])
{
    const std::string fn = (argc > 1) ? argv[1] : "examples/data/hapmap_geno.gds";
    try {
        gds::SNPFile f(fn);
        std::printf("%s: %lld samples, %lld SNPs\n", fn.c_str(),
            (long long)f.num_sample(false), (long long)f.num_snp(false));

        // the first 100 samples, and the SNPs on chromosome 1 up to 50 Mb
        std::vector<int64_t> idx(100);
        for (int64_t i = 0; i < 100; i++) idx[(size_t)i] = i;
        f.select_samples(idx);
        f.select_chrom("1", 0, 50000000);
        std::printf("selected: %lld samples, %lld SNPs\n",
            (long long)f.num_sample(), (long long)f.num_snp());

        // the genotypes of the first 64 SNPs: [snp][sample]
        std::vector<int8_t> g = f.geno_by_snp(0, 64);
        long het = 0;
        for (int8_t v : g) if (v == 1) het++;
        std::printf("heterozygotes in the first 64 SNPs: %ld\n", het);

        // allele frequencies
        gds::SNPStats st = f.snp_stats();
        std::vector<int32_t> pos = f.snp_position();
        for (size_t i = 0; i < 5 && i < pos.size(); i++)
            std::printf("  chr1:%d  freq of allele A = %.4f\n", pos[i],
                st.afreq[i]);
    } catch (gds::Error &e) {
        std::printf("error: %s\n", e.what());
        return 1;
    }
    return 0;
}
