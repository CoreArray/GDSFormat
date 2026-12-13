// Read a SeqArray file with the C++ wrapper corearray_seq.hpp: select a
// region and some samples, read their dosages, and compute the allele
// frequencies.
//
//   ./seq_example_cpp [file.gds]   (default: examples/data/CEU_Exon.gds)

#include <corearray_seq.hpp>

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

int main(int argc, char *argv[])
{
    const std::string fn = (argc > 1) ? argv[1] : "examples/data/CEU_Exon.gds";
    try {
        gds::SeqFile f(fn);
        std::printf("%s: %lld samples, %lld variants, ploidy %d\n", fn.c_str(),
            (long long)f.num_sample(false), (long long)f.num_variant(false),
            f.ploidy());

        // the first 50 samples, and the variants on chromosome 1 up to 50 Mb
        std::vector<int64_t> idx(50);
        for (int64_t i = 0; i < 50; i++) idx[(size_t)i] = i;
        f.select_samples(idx);
        f.select_chrom("1", 0, 50000000);
        const int64_t ns = f.num_sample(), nv = f.num_variant();
        std::printf("selected: %lld samples, %lld variants\n", (long long)ns,
            (long long)nv);

        // the dosages of the other alleles of the first 64 variants:
        // [variant][sample], NaN if missing
        const int64_t n = nv < 64 ? nv : 64;
        std::vector<double> d = f.dosage_by_variant(0, n, gds::Dosage::Alt);
        double sum = 0;
        long num = 0;
        for (double v : d) if (!std::isnan(v)) { sum += v; num++; }
        std::printf("mean dosage of the first %lld variants: %.4f\n",
            (long long)n, num > 0 ? sum / num : NAN);

        // the frequencies of the reference allele
        gds::VariantStats st = f.variant_stats();
        std::vector<std::string> id = f.variant_str("$chrom_pos_allele", 0,
            nv < 5 ? nv : 5);
        for (size_t i = 0; i < id.size(); i++)
            std::printf("  %s  freq of the reference allele = %.4f\n",
                id[i].c_str(), st.ref_freq[i]);
    } catch (gds::Error &e) {
        std::printf("error: %s\n", e.what());
        return 1;
    }
    return 0;
}
