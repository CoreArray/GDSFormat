/*
 * snp_capi.cpp -- implementation of the C API in corearray_snp.h.
 *
 * Part of libCoreArray. LGPL-3.
 */
#include "corearray_snp.h"
#include "capi_internal.h"
#include "snp_file.h"

#include <vector>

using namespace CoreArray;
using namespace CoreArrayGenetics;

namespace {

inline SNPFile *as_snp(gds_snp_t *g) { return reinterpret_cast<SNPFile *>(g); }
inline gds_snp_t *as_handle(SNPFile *f) { return reinterpret_cast<gds_snp_t *>(f); }

SNPFile &snp_of(gds_snp_t *g)
{
    if (!g) throw ErrCoreArray("the SNP GDS handle is NULL");
    return *as_snp(g);
}

bool snp_major(int layout)
{
    if (layout == GDS_SNP_LAYOUT_SNP_MAJOR) return true;
    if (layout == GDS_SNP_LAYOUT_SAMPLE_MAJOR) return false;
    throw ErrCoreArray("invalid layout (%d)", layout);
}

/* Throws unless [start, start+count) is within the selected SNPs (or
 * samples) and `n` can hold count x (the selected samples, or SNPs). */
void check_matrix_buffer(SNPFile &f, bool by_snp, int64_t start,
    int64_t count, const void *out, int64_t n)
{
    (by_snp ? f.SNPSel() : f.SampleSel()).CheckRange(start, count,
        by_snp ? "SNPs" : "samples");
    const int64_t other = by_snp ? (int64_t)f.SampleSel().Count() :
        (int64_t)f.SNPSel().Count();
    const int64_t need = count * other;
    if (need > 0 && !out) throw ErrCoreArray("the output buffer is NULL");
    if (n < need)
    {
        throw ErrCoreArray("the output buffer holds %lld values, but %lld "
            "are needed", (long long)n, (long long)need);
    }
}

void check_vector_buffer(const void *out, int64_t n, size_t need)
{
    if (need > 0 && !out) throw ErrCoreArray("the output buffer is NULL");
    if (n < (int64_t)need)
    {
        throw ErrCoreArray("the output buffer holds %lld values, but %lld "
            "are needed", (long long)n, (long long)need);
    }
}

int read_var(SNPFile &f, bool sample, const char *name, int64_t start,
    int64_t count, void *buf, int64_t n, gds_svtype_t out_svtype)
{
    CdAbstractArray *a = sample ? f.SampleVar(name) : f.SNPVar(name);
    Selection &sel = sample ? f.SampleSel() : f.SNPSel();
    sel.CheckRange(start, count, sample ? "samples" : "SNPs");
    check_vector_buffer(buf, n, (size_t)count);
    const C_SVType sv = (C_SVType)out_svtype;
    if (!COREARRAY_SV_NUMERIC(sv) || sv == svCustomInt || sv == svCustomUInt ||
        sv == svCustomFloat)
    {
        throw ErrCoreArray("invalid output type (%d): use a gds_svtype_t "
            "number, or the _str function for strings", (int)out_svtype);
    }
    ReadSelected(a, sel, start, count, buf, sv);
    return 0;
}

int64_t read_str(SNPFile &f, bool sample, const char *name, int64_t start,
    int64_t count, char *buf, int64_t bufsize, int32_t *lengths)
{
    CdAbstractArray *a = sample ? f.SampleVar(name) : f.SNPVar(name);
    Selection &sel = sample ? f.SampleSel() : f.SNPSel();
    sel.CheckRange(start, count, sample ? "samples" : "SNPs");
    std::vector<UTF8String> s((size_t)count);
    if (count > 0) ReadSelected(a, sel, start, count, &s[0], svStrUTF8);
    return PackStrings(s, buf, bufsize, lengths);
}

int read_dosage(gds_snp_t *g, bool by_snp, int64_t start, int64_t count,
    void *out, int64_t n, gds_svtype_t out_svtype, gds_snp_layout_t layout)
{
    SNPFile &f = snp_of(g);
    const bool sm = snp_major(layout);
    check_matrix_buffer(f, by_snp, start, count, out, n);
    if (out_svtype == GDS_SV_FLOAT64)
        f.ReadDosage(by_snp, start, count, (double *)out, sm);
    else if (out_svtype == GDS_SV_FLOAT32)
        f.ReadDosage(by_snp, start, count, (float *)out, sm);
    else
    {
        throw ErrCoreArray("invalid output type (%d): dosages are "
            "GDS_SV_FLOAT32 or GDS_SV_FLOAT64", (int)out_svtype);
    }
    return 0;
}

} /* anonymous namespace */


extern "C" {

/* ---- open / close ------------------------------------------------------- */
gds_snp_t *gds_snp_open(const char *filename)
{
    GDS_TRY_PTR({
        gds_file_t *file = OpenFileRead(filename);
        SNPFile *f = NULL;
        try {
            f = new SNPFile(file, false);
        } catch (...) {
            gds_close(file);
            throw;
        }
        f->SetOwned(true);
        return as_handle(f);
    })
}

gds_snp_t *gds_snp_from_file(gds_file_t *file)
{
    GDS_TRY_PTR({
        return as_handle(new SNPFile(file, false));
    })
}

int gds_snp_close(gds_snp_t *g)
{
    GDS_TRY_INT({
        delete &snp_of(g);
        return 0;
    })
}

gds_file_t *gds_snp_file(gds_snp_t *g)
{
    GDS_TRY_PTR({
        return snp_of(g).Handle();
    })
}

int gds_snp_is_dosage(gds_snp_t *g)
{
    GDS_TRY_INT({
        return snp_of(g).IsDosage() ? 1 : 0;
    })
}

int gds_snp_storage_layout(gds_snp_t *g)
{
    GDS_TRY_INT({
        return snp_of(g).SNPMajor() ? GDS_SNP_LAYOUT_SNP_MAJOR :
            GDS_SNP_LAYOUT_SAMPLE_MAJOR;
    })
}

/* ---- counts ------------------------------------------------------------- */
int64_t gds_snp_num_sample(gds_snp_t *g, int selected)
{
    GDS_TRY_INT({
        Selection &s = snp_of(g).SampleSel();
        return (int64_t)(selected ? s.Count() : s.Total());
    })
}

int64_t gds_snp_num_snp(gds_snp_t *g, int selected)
{
    GDS_TRY_INT({
        Selection &s = snp_of(g).SNPSel();
        return (int64_t)(selected ? s.Count() : s.Total());
    })
}

/* ---- selection ---------------------------------------------------------- */
int gds_snp_select_sample_index(gds_snp_t *g, const int64_t *idx, int64_t n,
                                gds_snp_sel_t action)
{
    GDS_TRY_INT({
        Selection &s = snp_of(g).SampleSel();
        s.Combine(s.FromIndex(idx, n), ToSelAction(action));
        return 0;
    })
}

int gds_snp_select_snp_index(gds_snp_t *g, const int64_t *idx, int64_t n,
                             gds_snp_sel_t action)
{
    GDS_TRY_INT({
        Selection &s = snp_of(g).SNPSel();
        s.Combine(s.FromIndex(idx, n), ToSelAction(action));
        return 0;
    })
}

int gds_snp_select_sample_mask(gds_snp_t *g, const uint8_t *mask, int64_t n,
                               gds_snp_sel_t action)
{
    GDS_TRY_INT({
        Selection &s = snp_of(g).SampleSel();
        s.Combine(s.FromMask(mask, n), ToSelAction(action));
        return 0;
    })
}

int gds_snp_select_snp_mask(gds_snp_t *g, const uint8_t *mask, int64_t n,
                            gds_snp_sel_t action)
{
    GDS_TRY_INT({
        Selection &s = snp_of(g).SNPSel();
        s.Combine(s.FromMask(mask, n), ToSelAction(action));
        return 0;
    })
}

int gds_snp_select_sample_id(gds_snp_t *g, const char *const *ids, int64_t n,
                             gds_snp_sel_t action)
{
    GDS_TRY_INT({
        snp_of(g).SelectSampleID(ids, n, ToSelAction(action));
        return 0;
    })
}

int gds_snp_select_snp_id(gds_snp_t *g, const char *const *ids, int64_t n,
                          gds_snp_sel_t action)
{
    GDS_TRY_INT({
        snp_of(g).SelectSNPID(ids, n, ToSelAction(action));
        return 0;
    })
}

int gds_snp_select_chrom(gds_snp_t *g, const char *chrom, int64_t from,
                         int64_t to, gds_snp_sel_t action)
{
    GDS_TRY_INT({
        snp_of(g).SelectChrom(chrom, from, to, ToSelAction(action));
        return 0;
    })
}

int gds_snp_select_all(gds_snp_t *g)
{
    GDS_TRY_INT({
        SNPFile &f = snp_of(g);
        f.SampleSel().Reset(f.SampleSel().Total());
        f.SNPSel().Reset(f.SNPSel().Total());
        return 0;
    })
}

int gds_snp_get_sample_mask(gds_snp_t *g, uint8_t *mask, int64_t n)
{
    GDS_TRY_INT({
        Selection &s = snp_of(g).SampleSel();
        check_vector_buffer(mask, n, s.Total());
        for (size_t i = 0; i < s.Total(); i++) mask[i] = s.Mask()[i] ? 1 : 0;
        return 0;
    })
}

int gds_snp_get_snp_mask(gds_snp_t *g, uint8_t *mask, int64_t n)
{
    GDS_TRY_INT({
        Selection &s = snp_of(g).SNPSel();
        check_vector_buffer(mask, n, s.Total());
        for (size_t i = 0; i < s.Total(); i++) mask[i] = s.Mask()[i] ? 1 : 0;
        return 0;
    })
}

/* ---- per-sample and per-SNP variables ----------------------------------- */
int gds_snp_read_sample_var(gds_snp_t *g, const char *name, int64_t start,
                            int64_t count, void *buf, int64_t n,
                            gds_svtype_t out_svtype)
{
    GDS_TRY_INT({
        return read_var(snp_of(g), true, name, start, count, buf, n,
            out_svtype);
    })
}

int gds_snp_read_snp_var(gds_snp_t *g, const char *name, int64_t start,
                         int64_t count, void *buf, int64_t n,
                         gds_svtype_t out_svtype)
{
    GDS_TRY_INT({
        return read_var(snp_of(g), false, name, start, count, buf, n,
            out_svtype);
    })
}

int64_t gds_snp_read_sample_str(gds_snp_t *g, const char *name, int64_t start,
                                int64_t count, char *buf, int64_t bufsize,
                                int32_t *lengths)
{
    GDS_TRY_INT({
        return read_str(snp_of(g), true, name, start, count, buf, bufsize,
            lengths);
    })
}

int64_t gds_snp_read_snp_str(gds_snp_t *g, const char *name, int64_t start,
                             int64_t count, char *buf, int64_t bufsize,
                             int32_t *lengths)
{
    GDS_TRY_INT({
        return read_str(snp_of(g), false, name, start, count, buf, bufsize,
            lengths);
    })
}

/* ---- genotypes ---------------------------------------------------------- */
int gds_snp_read_geno_by_snp(gds_snp_t *g, int64_t start, int64_t count,
                             int8_t *out, int64_t n, gds_snp_layout_t layout)
{
    GDS_TRY_INT({
        SNPFile &f = snp_of(g);
        const bool sm = snp_major(layout);
        check_matrix_buffer(f, true, start, count, out, n);
        f.ReadGeno(true, start, count, out, sm);
        return 0;
    })
}

int gds_snp_read_geno_by_sample(gds_snp_t *g, int64_t start, int64_t count,
                                int8_t *out, int64_t n,
                                gds_snp_layout_t layout)
{
    GDS_TRY_INT({
        SNPFile &f = snp_of(g);
        const bool sm = snp_major(layout);
        check_matrix_buffer(f, false, start, count, out, n);
        f.ReadGeno(false, start, count, out, sm);
        return 0;
    })
}

int gds_snp_read_dosage_by_snp(gds_snp_t *g, int64_t start, int64_t count,
                               void *out, int64_t n, gds_svtype_t out_svtype,
                               gds_snp_layout_t layout)
{
    GDS_TRY_INT({
        return read_dosage(g, true, start, count, out, n, out_svtype, layout);
    })
}

int gds_snp_read_dosage_by_sample(gds_snp_t *g, int64_t start, int64_t count,
                                  void *out, int64_t n,
                                  gds_svtype_t out_svtype,
                                  gds_snp_layout_t layout)
{
    GDS_TRY_INT({
        return read_dosage(g, false, start, count, out, n, out_svtype, layout);
    })
}

/* ---- summary statistics ------------------------------------------------- */
int gds_snp_snp_stats(gds_snp_t *g, double *afreq, double *maf,
                      double *missing, int64_t n)
{
    GDS_TRY_INT({
        SNPFile &f = snp_of(g);
        const size_t need = f.SNPSel().Count();
        if (n < (int64_t)need)
        {
            throw ErrCoreArray("the outputs hold %lld values, but %lld are "
                "needed", (long long)n, (long long)need);
        }
        if (afreq || maf || missing) f.SNPStats(afreq, maf, missing);
        return 0;
    })
}

int gds_snp_sample_missing(gds_snp_t *g, double *missing, int64_t n)
{
    GDS_TRY_INT({
        SNPFile &f = snp_of(g);
        check_vector_buffer(missing, n, f.SampleSel().Count());
        if (missing) f.SampleMissing(missing);
        return 0;
    })
}

} /* extern "C" */
