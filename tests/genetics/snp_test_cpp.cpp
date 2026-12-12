// Tests of the C++ wrapper corearray_snp.hpp: the same results as the C API,
// and errors as exceptions.
//
//   ./snp_test_cpp <examples/data>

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
    if (argc != 2)
    {
        std::printf("usage: %s <examples/data>\n", argv[0]);
        return 2;
    }
    const std::string dir = argv[1];
    const std::string hapmap = dir + "/hapmap_geno.gds";

    try {
        gds::SNPFile f(hapmap);
        CHECK(!f.is_dosage());
        CHECK(f.storage_layout() == gds::Layout::SNPMajor);
        CHECK(f.num_sample() == 279 && f.num_snp() == 9088);

        // variables
        std::vector<std::string> ids = f.sample_id();
        CHECK(ids.size() == 279 && ids[0] == "NA19152" && ids[1] == "NA19139");
        CHECK(f.sample_str("sample.annot/sex", 0, 3).size() == 3);
        std::vector<std::string> chr = f.snp_chromosome();
        CHECK(chr.size() == 9088 && chr[0] == "1");

        // a region; the genotypes are those of the C API
        f.select_chrom("X", 10000000, 60000000);
        const int64_t nv = f.num_snp();
        CHECK(nv > 0);
        std::vector<int32_t> pos = f.snp_position();
        CHECK((int64_t)pos.size() == nv);
        for (int32_t p : pos) CHECK(p >= 10000000 && p <= 60000000);

        f.select_samples({ 0, 5, 10, 278 });
        std::vector<int8_t> g = f.geno_by_snp();
        CHECK((int64_t)g.size() == nv * 4);
        std::vector<int8_t> g2((size_t)(nv * 4));
        CHECK(gds_snp_read_geno_by_snp(f.handle(), 0, nv, g2.data(),
            (int64_t)g2.size(), GDS_SNP_LAYOUT_SNP_MAJOR) == 0);
        CHECK(g == g2);

        // the transposed layout, and by sample
        std::vector<int8_t> t = f.geno_by_snp(0, -1, gds::Layout::SampleMajor);
        std::vector<int8_t> s = f.geno_by_sample();
        CHECK(t == s);
        bool same = true;
        for (int64_t i = 0; i < nv; i++)
            for (int64_t j = 0; j < 4; j++)
                if (g[(size_t)(i * 4 + j)] != t[(size_t)(j * nv + i)]) same = false;
        CHECK(same);

        // dosages
        std::vector<float> d = f.dosage_by_snp<float>();
        same = true;
        for (size_t i = 0; i < g.size(); i++)
            if (g[i] >= 0 ? d[i] != g[i] : !std::isnan(d[i])) same = false;
        CHECK(same);

        // statistics
        gds::SNPStats st = f.snp_stats();
        CHECK((int64_t)st.afreq.size() == nv && (int64_t)st.maf.size() == nv);
        CHECK(f.sample_missing().size() == 4);

        // selection by ID and masks
        f.select_all();
        f.select_sample_ids({ "NA19139", "NA19152" });
        std::vector<uint8_t> m = f.sample_mask();
        CHECK(f.num_sample() == 2 && m[0] && m[1] && !m[2]);
        f.select_sample_mask(std::vector<uint8_t>(279, 1), gds::Sel::Intersect);
        CHECK(f.num_sample() == 2);

        // move
        gds::SNPFile f2 = std::move(f);
        CHECK(f2.num_sample() == 2 && f.handle() == NULL);
    } catch (gds::Error &e) {
        std::printf("FAIL: unexpected error: %s\n", e.what());
        failed++;
    }

    // errors are exceptions
    bool thrown = false;
    try {
        gds::SNPFile f(dir + "/CEU_Exon.gds");
    } catch (gds::Error &e) {
        thrown = std::string(e.what()).find("SeqArray") != std::string::npos;
    }
    CHECK(thrown);

    thrown = false;
    try {
        gds::SNPFile f(hapmap);
        f.select_sample_ids({ "no-such-id" });
    } catch (gds::Error &) {
        thrown = true;
    }
    CHECK(thrown);

    if (failed) { std::printf("%d check(s) failed\n", failed); return 1; }
    std::printf("all checks passed\n");
    return 0;
}
