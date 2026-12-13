// Tests of the C++ wrapper corearray_seq.hpp: the same results as the C API,
// and errors as exceptions. It includes corearray_snp.hpp too, to check that
// the two wrappers can be used together.
//
//   ./seq_test_cpp <examples/data> <tests/genetics/data>

#include <corearray_seq.hpp>
#include <corearray_snp.hpp>

#include <cmath>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

static int failed = 0;

#define CHECK(cond) do { if (!(cond)) { \
    std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failed++; } \
    } while (0)

int main(int argc, char *argv[])
{
    if (argc != 3)
    {
        std::printf("usage: %s <examples/data> <tests/genetics/data>\n",
            argv[0]);
        return 2;
    }
    const std::string dir = argv[1], data = argv[2];
    const std::string ceu = dir + "/CEU_Exon.gds";

    try {
        gds::SeqFile f(ceu);
        CHECK(f.ploidy() == 2);
        CHECK(f.num_sample() == 90 && f.num_variant() == 1348);

        // variables
        std::vector<std::string> ids = f.sample_id();
        CHECK(ids.size() == 90);
        std::vector<std::string> allele = f.allele(), ref = f.ref(),
            alt = f.alt();
        bool same = allele.size() == 1348;
        for (size_t i = 0; i < allele.size() && same; i++)
            same = allele[i] == (alt[i].empty() ? ref[i] : ref[i] + "," + alt[i]);
        CHECK(same);
        std::vector<int32_t> na = f.variant_var<int32_t>("$num_allele");
        CHECK(na.size() == 1348 && na[0] == 2);

        // a region; the genotypes are those of the C API
        f.select_chrom("1", 0, 50000000);
        const int64_t nv = f.num_variant();
        CHECK(nv > 0);
        for (int32_t p : f.position()) CHECK(p >= 0 && p <= 50000000);
        for (const std::string &c : f.chromosome()) CHECK(c == "1");

        f.select_samples({ 0, 5, 10, 89 });
        std::vector<int8_t> g = f.geno_by_variant();
        CHECK((int64_t)g.size() == nv * 4 * 2);
        std::vector<int8_t> g2(g.size());
        CHECK(gds_seq_read_geno_by_variant(f.handle(), 0, nv, g2.data(),
            (int64_t)g2.size(), GDS_SV_INT8, GDS_SEQ_LAYOUT_VARIANT_MAJOR) == 0);
        CHECK(g == g2);
        std::vector<int32_t> g32 = f.geno_by_variant<int32_t>();
        same = g32.size() == g.size();
        for (size_t i = 0; i < g.size() && same; i++) same = g32[i] == g[i];
        CHECK(same);

        // the transposed layout
        std::vector<int8_t> t = f.geno_by_variant(0, -1,
            gds::Layout::SampleMajor);
        same = t.size() == g.size();
        for (int64_t i = 0; i < nv && same; i++)
            for (int64_t s = 0; s < 4; s++)
                for (int64_t j = 0; j < 2; j++)
                    if (g[(size_t)((i * 4 + s) * 2 + j)] !=
                        t[(size_t)((s * nv + i) * 2 + j)]) same = false;
        CHECK(same);

        // dosages: from the genotypes, as int8_t and double
        std::vector<int8_t> d8 = f.dosage_by_variant<int8_t>();
        std::vector<double> dr = f.dosage_by_variant();
        std::vector<double> da = f.dosage_by_variant(0, -1, gds::Dosage::Alt);
        same = (int64_t)d8.size() == nv * 4;
        for (size_t i = 0; i < d8.size() && same; i++)
        {
            const int8_t a = g[2 * i], b = g[2 * i + 1];
            if (a < 0 || b < 0)
                same = d8[i] == -1 && std::isnan(dr[i]) && std::isnan(da[i]);
            else
                same = d8[i] == (a == 0) + (b == 0) && dr[i] == d8[i] &&
                    da[i] == 2 - d8[i];
        }
        CHECK(same);
        CHECK((int64_t)f.phase_by_variant().size() == nv * 4);

        // by sample: the same values
        std::vector<int8_t> gs = f.geno_by_sample();   // [sample][variant][ploidy]
        CHECK(gs == t);
        CHECK(f.geno_by_sample(1, 2, gds::Layout::VariantMajor).size() ==
            (size_t)(nv * 2 * 2));
        std::vector<double> ds2 = f.dosage_by_sample(0, -1, gds::Dosage::Ref,
            gds::Layout::VariantMajor);
        same = ds2.size() == dr.size();
        for (size_t i = 0; i < dr.size() && same; i++)
            same = (std::isnan(dr[i]) && std::isnan(ds2[i])) || dr[i] == ds2[i];
        CHECK(same);
        std::vector<int8_t> ph = f.phase_by_variant(0, -1,
            gds::Layout::SampleMajor);
        CHECK(f.phase_by_sample() == ph);

        // INFO and FORMAT fields
        gds::FieldValues<int32_t> ac = f.info<int32_t>("AC");
        CHECK((int64_t)ac.count.size() == nv && (int64_t)ac.values.size() == nv);
        std::vector<int32_t> ac2((size_t)nv);
        CHECK(gds_seq_read_info(f.handle(), "AC", 0, nv, ac2.data(), nv,
            GDS_SV_INT32) == 0);
        CHECK(ac.values == ac2);
        gds::FieldValues<std::string> aa = f.info_str("AA");
        int64_t n = 0;
        for (int32_t c : aa.count) { CHECK(c == 0 || c == 1); n += c; }
        CHECK((int64_t)aa.values.size() == n);
        gds::FieldValues<int32_t> dp = f.format<int32_t>("DP", 0, 3);
        CHECK(dp.count.size() == 3 &&
            dp.values.size() == (size_t)(dp.count[0] + dp.count[1] +
            dp.count[2]) * 4);

        // statistics
        gds::VariantStats st = f.variant_stats();
        CHECK((int64_t)st.ref_freq.size() == nv && (int64_t)st.maf.size() == nv);
        for (size_t i = 0; i < st.maf.size(); i++)
            CHECK(std::isnan(st.maf[i]) || st.maf[i] <= 0.5);
        CHECK(f.sample_missing().size() == 4);

        // selection by ID, masks, push and pop
        f.push_selection();
        f.select_all();
        f.select_sample_ids({ ids[1], ids[0] });
        std::vector<uint8_t> m = f.sample_mask();
        CHECK(f.num_sample() == 2 && m[0] && m[1] && !m[2]);
        f.select_sample_mask(std::vector<uint8_t>(90, 1), gds::Sel::Intersect);
        CHECK(f.num_sample() == 2);
        f.pop_selection();
        CHECK(f.num_sample() == 4 && f.num_variant() == nv);

        // move
        gds::SeqFile f2 = std::move(f);
        CHECK(f2.num_sample() == 4 && f.handle() == NULL);

        // a file of dosages: double, not int8_t
        gds::SeqFile fd(data + "/seq_dosage.gds");
        CHECK(fd.ploidy() == 2);
        std::vector<double> ds = fd.dosage_by_variant(0, 2, gds::Dosage::Alt);
        CHECK((int64_t)ds.size() == 2 * fd.num_sample());
        bool thrown = false;
        try { fd.dosage_by_variant<int8_t>(0, 2); }
        catch (gds::Error &) { thrown = true; }
        CHECK(thrown);
    } catch (gds::Error &e) {
        std::printf("FAIL: unexpected error: %s\n", e.what());
        failed++;
    }

    // errors are exceptions, also of the SNP GDS wrapper
    bool thrown = false;
    try {
        gds::SeqFile f(dir + "/hapmap_geno.gds");
    } catch (gds::Error &e) {
        thrown = std::string(e.what()).find("gds_snp_open") != std::string::npos;
    }
    CHECK(thrown);

    thrown = false;
    try {
        gds::SNPFile f(ceu);
    } catch (gds::Error &e) {
        thrown = std::string(e.what()).find("gds_seq_open") != std::string::npos;
    }
    CHECK(thrown);

    thrown = false;
    try {
        gds::SeqFile f(ceu);
        f.pop_selection();
    } catch (gds::Error &) {
        thrown = true;
    }
    CHECK(thrown);

    // reading by sample needs genotype/~data
    thrown = false;
    try {
        gds::SeqFile f(data + "/seq_small.gds");
        f.geno_by_sample(0, 1);
    } catch (gds::Error &e) {
        thrown = std::string(e.what()).find("seqOptimize") != std::string::npos;
    }
    CHECK(thrown);

    if (failed) { std::printf("%d check(s) failed\n", failed); return 1; }
    std::printf("all checks passed\n");
    return 0;
}
