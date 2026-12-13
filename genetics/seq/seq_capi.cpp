/*
 * seq_capi.cpp -- implementation of the C API in corearray_seq.h.
 *
 * Part of libCoreArray. LGPL-3.
 */
#include "corearray_seq.h"
#include "capi_internal.h"
#include "seq_file.h"

#include <cstring>
#include <string>
#include <vector>

using namespace CoreArray;
using namespace CoreArrayGenetics;

namespace {

inline SeqFile *as_seq(gds_seq_t *g) { return reinterpret_cast<SeqFile *>(g); }
inline gds_seq_t *as_handle(SeqFile *f) { return reinterpret_cast<gds_seq_t *>(f); }

SeqFile &seq_of(gds_seq_t *g)
{
    if (!g) throw ErrCoreArray("the SeqArray handle is NULL");
    return *as_seq(g);
}

bool variant_major(int layout)
{
    if (layout == GDS_SEQ_LAYOUT_VARIANT_MAJOR) return true;
    if (layout == GDS_SEQ_LAYOUT_SAMPLE_MAJOR) return false;
    throw ErrCoreArray("invalid layout (%d)", layout);
}

/* Throws unless [start, start+count) is within the selected variants (or
 * samples if `by_sample`) and `n` can hold count x (the selected samples, or
 * variants) x `elem` values. */
void check_block(SeqFile &f, int64_t start, int64_t count, size_t elem,
    const void *out, int64_t n, bool by_sample = false)
{
    (by_sample ? f.SampleSel() : f.VariantSel()).CheckRange(start, count,
        by_sample ? "samples" : "variants");
    const int64_t other = by_sample ? (int64_t)f.VariantSel().Count() :
        (int64_t)f.SampleSel().Count();
    CheckBuffer(out, n, count * other * (int64_t)elem);
}

void check_geno_type(gds_svtype_t sv)
{
    if (sv != GDS_SV_INT8 && sv != GDS_SV_INT16 && sv != GDS_SV_INT32)
    {
        throw ErrCoreArray("invalid output type (%d): genotypes are "
            "GDS_SV_INT8, GDS_SV_INT16 or GDS_SV_INT32", (int)sv);
    }
}

void check_dosage_type(gds_svtype_t sv, gds_seq_dosage_t allele)
{
    if (sv != GDS_SV_INT8 && sv != GDS_SV_FLOAT32 && sv != GDS_SV_FLOAT64)
    {
        throw ErrCoreArray("invalid output type (%d): dosages are "
            "GDS_SV_INT8, GDS_SV_FLOAT32 or GDS_SV_FLOAT64", (int)sv);
    }
    if (allele != GDS_SEQ_DOSAGE_REF && allele != GDS_SEQ_DOSAGE_ALT)
        throw ErrCoreArray("invalid dosage allele (%d)", (int)allele);
}

/* -1 if `name` is not a derived variable, 1 if it holds numbers ("$num_allele"),
 * else 0 (strings). */
int derived_kind(const char *name)
{
    if (!name || name[0] != '$') return -1;
    return std::strcmp(name, "$num_allele") == 0 ? 1 : 0;
}

template<typename T>
void store_ints(const std::vector<C_Int64> &v, void *buf)
{
    T *p = (T *)buf;
    for (size_t i = 0; i < v.size(); i++) p[i] = (T)v[i];
}

/* Write `v` to `buf` as the number type `sv`. */
void store_ints(const std::vector<C_Int64> &v, void *buf, C_SVType sv)
{
    switch (sv)
    {
    case svInt8:    store_ints<C_Int8>(v, buf); break;
    case svUInt8:   store_ints<C_UInt8>(v, buf); break;
    case svInt16:   store_ints<C_Int16>(v, buf); break;
    case svUInt16:  store_ints<C_UInt16>(v, buf); break;
    case svInt32:   store_ints<C_Int32>(v, buf); break;
    case svUInt32:  store_ints<C_UInt32>(v, buf); break;
    case svInt64:   store_ints<C_Int64>(v, buf); break;
    case svUInt64:  store_ints<C_UInt64>(v, buf); break;
    case svFloat32: store_ints<C_Float32>(v, buf); break;
    case svFloat64: store_ints<C_Float64>(v, buf); break;
    default:
        throw ErrCoreArray("invalid output type (%d)", (int)sv);
    }
}

/* An INFO or FORMAT field, after checking the range of variants. */
SeqFile::Field field_of(SeqFile &f, bool format, const char *name,
    int64_t start, int64_t count)
{
    SeqFile::Field fd = format ? f.FormatField(name) : f.InfoField(name);
    f.VariantSel().CheckRange(start, count, "variants");
    return fd;
}

/* The number of values of a field in [start, start+count). */
int64_t field_values(SeqFile &f, SeqFile::Field &fd, int64_t start,
    int64_t count)
{
    int64_t n = f.FieldCount(fd, start, count, NULL);
    if (fd.Format) n *= (int64_t)f.SampleSel().Count();
    return n;
}

int64_t field_count(gds_seq_t *g, bool format, const char *name,
    int64_t start, int64_t count, int32_t *per_variant)
{
    SeqFile &f = seq_of(g);
    SeqFile::Field fd = field_of(f, format, name, start, count);
    return f.FieldCount(fd, start, count, per_variant);
}

int read_field(gds_seq_t *g, bool format, const char *name, int64_t start,
    int64_t count, void *buf, int64_t n, gds_svtype_t out_svtype)
{
    SeqFile &f = seq_of(g);
    SeqFile::Field fd = field_of(f, format, name, start, count);
    CheckNumberType(out_svtype);
    CheckBuffer(buf, n, field_values(f, fd, start, count));
    f.ReadField(fd, start, count, buf, (C_SVType)out_svtype);
    return 0;
}

int64_t read_field_str(gds_seq_t *g, bool format, const char *name,
    int64_t start, int64_t count, char *buf, int64_t bufsize,
    int32_t *lengths)
{
    SeqFile &f = seq_of(g);
    SeqFile::Field fd = field_of(f, format, name, start, count);
    std::vector<UTF8String> s((size_t)field_values(f, fd, start, count));
    if (!s.empty()) f.ReadField(fd, start, count, &s[0], svStrUTF8);
    return PackStrings(s, buf, bufsize, lengths);
}

} /* anonymous namespace */


extern "C" {

/* ---- open / close ------------------------------------------------------- */
gds_seq_t *gds_seq_open(const char *filename)
{
    GDS_TRY_PTR({
        gds_file_t *file = OpenFileRead(filename);
        SeqFile *f = NULL;
        try {
            f = new SeqFile(file, false);
        } catch (...) {
            gds_close(file);
            throw;
        }
        f->SetOwned(true);
        return as_handle(f);
    })
}

gds_seq_t *gds_seq_from_file(gds_file_t *file)
{
    GDS_TRY_PTR({
        return as_handle(new SeqFile(file, false));
    })
}

int gds_seq_close(gds_seq_t *g)
{
    GDS_TRY_INT({
        delete &seq_of(g);
        return 0;
    })
}

gds_file_t *gds_seq_file(gds_seq_t *g)
{
    GDS_TRY_PTR({
        return seq_of(g).Handle();
    })
}

int gds_seq_ploidy(gds_seq_t *g)
{
    GDS_TRY_INT({
        return seq_of(g).Ploidy();
    })
}

/* ---- counts ------------------------------------------------------------- */
int64_t gds_seq_num_sample(gds_seq_t *g, int selected)
{
    GDS_TRY_INT({
        Selection &s = seq_of(g).SampleSel();
        return (int64_t)(selected ? s.Count() : s.Total());
    })
}

int64_t gds_seq_num_variant(gds_seq_t *g, int selected)
{
    GDS_TRY_INT({
        Selection &s = seq_of(g).VariantSel();
        return (int64_t)(selected ? s.Count() : s.Total());
    })
}

/* ---- selection ---------------------------------------------------------- */
int gds_seq_select_sample_index(gds_seq_t *g, const int64_t *idx, int64_t n,
                                gds_seq_sel_t action)
{
    GDS_TRY_INT({
        Selection &s = seq_of(g).SampleSel();
        s.Combine(s.FromIndex(idx, n), ToSelAction(action));
        return 0;
    })
}

int gds_seq_select_variant_index(gds_seq_t *g, const int64_t *idx, int64_t n,
                                 gds_seq_sel_t action)
{
    GDS_TRY_INT({
        Selection &s = seq_of(g).VariantSel();
        s.Combine(s.FromIndex(idx, n), ToSelAction(action));
        return 0;
    })
}

int gds_seq_select_sample_mask(gds_seq_t *g, const uint8_t *mask, int64_t n,
                               gds_seq_sel_t action)
{
    GDS_TRY_INT({
        Selection &s = seq_of(g).SampleSel();
        s.Combine(s.FromMask(mask, n), ToSelAction(action));
        return 0;
    })
}

int gds_seq_select_variant_mask(gds_seq_t *g, const uint8_t *mask, int64_t n,
                                gds_seq_sel_t action)
{
    GDS_TRY_INT({
        Selection &s = seq_of(g).VariantSel();
        s.Combine(s.FromMask(mask, n), ToSelAction(action));
        return 0;
    })
}

int gds_seq_select_sample_id(gds_seq_t *g, const char *const *ids, int64_t n,
                             gds_seq_sel_t action)
{
    GDS_TRY_INT({
        seq_of(g).SelectSampleID(ids, n, ToSelAction(action));
        return 0;
    })
}

int gds_seq_select_variant_id(gds_seq_t *g, const char *const *ids,
                              int64_t n, gds_seq_sel_t action)
{
    GDS_TRY_INT({
        seq_of(g).SelectVariantID(ids, n, ToSelAction(action));
        return 0;
    })
}

int gds_seq_select_chrom(gds_seq_t *g, const char *chrom, int64_t from,
                         int64_t to, gds_seq_sel_t action)
{
    GDS_TRY_INT({
        seq_of(g).SelectChrom(chrom, from, to, ToSelAction(action));
        return 0;
    })
}

int gds_seq_select_all(gds_seq_t *g)
{
    GDS_TRY_INT({
        SeqFile &f = seq_of(g);
        f.SampleSel().Reset(f.SampleSel().Total());
        f.VariantSel().Reset(f.VariantSel().Total());
        return 0;
    })
}

int gds_seq_get_sample_mask(gds_seq_t *g, uint8_t *mask, int64_t n)
{
    GDS_TRY_INT({
        Selection &s = seq_of(g).SampleSel();
        CheckBuffer(mask, n, (int64_t)s.Total());
        for (size_t i = 0; i < s.Total(); i++) mask[i] = s.Mask()[i] ? 1 : 0;
        return 0;
    })
}

int gds_seq_get_variant_mask(gds_seq_t *g, uint8_t *mask, int64_t n)
{
    GDS_TRY_INT({
        Selection &s = seq_of(g).VariantSel();
        CheckBuffer(mask, n, (int64_t)s.Total());
        for (size_t i = 0; i < s.Total(); i++) mask[i] = s.Mask()[i] ? 1 : 0;
        return 0;
    })
}

int gds_seq_push_selection(gds_seq_t *g)
{
    GDS_TRY_INT({
        seq_of(g).PushSelection();
        return 0;
    })
}

int gds_seq_pop_selection(gds_seq_t *g)
{
    GDS_TRY_INT({
        seq_of(g).PopSelection();
        return 0;
    })
}

/* ---- per-sample and per-variant variables ------------------------------- */
int gds_seq_read_sample_var(gds_seq_t *g, const char *name, int64_t start,
                            int64_t count, void *buf, int64_t n,
                            gds_svtype_t out_svtype)
{
    GDS_TRY_INT({
        SeqFile &f = seq_of(g);
        ReadVarNumber(f.SampleVar(name), f.SampleSel(), "samples", start,
            count, buf, n, out_svtype);
        return 0;
    })
}

int gds_seq_read_variant_var(gds_seq_t *g, const char *name, int64_t start,
                             int64_t count, void *buf, int64_t n,
                             gds_svtype_t out_svtype)
{
    GDS_TRY_INT({
        SeqFile &f = seq_of(g);
        const int dk = derived_kind(name);
        if (dk < 0)
        {
            ReadVarNumber(f.VariantVar(name), f.VariantSel(), "variants",
                start, count, buf, n, out_svtype);
            return 0;
        }
        if (dk == 0)
        {
            throw ErrCoreArray("'%s' holds strings: read it with "
                "gds_seq_read_variant_str()", name);
        }
        f.VariantSel().CheckRange(start, count, "variants");
        CheckBuffer(buf, n, count);
        CheckNumberType(out_svtype);
        std::vector<UTF8String> s;
        f.ReadDerived(name, start, count, s);
        std::vector<C_Int64> v(s.size());
        for (size_t i = 0; i < s.size(); i++) v[i] = std::stoll(s[i]);
        store_ints(v, buf, (C_SVType)out_svtype);
        return 0;
    })
}

int64_t gds_seq_read_sample_str(gds_seq_t *g, const char *name, int64_t start,
                                int64_t count, char *buf, int64_t bufsize,
                                int32_t *lengths)
{
    GDS_TRY_INT({
        SeqFile &f = seq_of(g);
        return ReadVarString(f.SampleVar(name), f.SampleSel(), "samples",
            start, count, buf, bufsize, lengths);
    })
}

int64_t gds_seq_read_variant_str(gds_seq_t *g, const char *name,
                                 int64_t start, int64_t count, char *buf,
                                 int64_t bufsize, int32_t *lengths)
{
    GDS_TRY_INT({
        SeqFile &f = seq_of(g);
        std::vector<UTF8String> s;
        if (derived_kind(name) >= 0)
        {
            if (!f.ReadDerived(name, start, count, s))
                throw ErrCoreArray("no derived variable '%s'", name);
            return PackStrings(s, buf, bufsize, lengths);
        }
        return ReadVarString(f.VariantVar(name), f.VariantSel(), "variants",
            start, count, buf, bufsize, lengths);
    })
}

/* ---- genotypes ---------------------------------------------------------- */
int gds_seq_read_geno_by_variant(gds_seq_t *g, int64_t start, int64_t count,
                                 void *out, int64_t n,
                                 gds_svtype_t out_svtype,
                                 gds_seq_layout_t layout)
{
    GDS_TRY_INT({
        SeqFile &f = seq_of(g);
        const bool vm = variant_major(layout);
        check_geno_type(out_svtype);
        f.GenoNode();
        check_block(f, start, count, (size_t)f.Ploidy(), out, n);
        f.ReadGeno(start, count, out, (C_SVType)out_svtype, vm);
        return 0;
    })
}

int gds_seq_read_dosage_by_variant(gds_seq_t *g, int64_t start,
                                   int64_t count, void *out, int64_t n,
                                   gds_svtype_t out_svtype,
                                   gds_seq_dosage_t allele,
                                   gds_seq_layout_t layout)
{
    GDS_TRY_INT({
        SeqFile &f = seq_of(g);
        const bool vm = variant_major(layout);
        check_dosage_type(out_svtype, allele);
        check_block(f, start, count, 1, out, n);
        f.ReadDosage(start, count, out, (C_SVType)out_svtype,
            allele == GDS_SEQ_DOSAGE_ALT, vm);
        return 0;
    })
}

int gds_seq_read_phase_by_variant(gds_seq_t *g, int64_t start, int64_t count,
                                  int8_t *out, int64_t n,
                                  gds_seq_layout_t layout)
{
    GDS_TRY_INT({
        SeqFile &f = seq_of(g);
        const bool vm = variant_major(layout);
        size_t elem;
        f.PhaseNode(elem);
        check_block(f, start, count, elem, out, n);
        f.ReadPhase(start, count, out, vm);
        return 0;
    })
}

/* ---- genotypes by sample ------------------------------------------------ */
int gds_seq_read_geno_by_sample(gds_seq_t *g, int64_t start, int64_t count,
                                void *out, int64_t n, gds_svtype_t out_svtype,
                                gds_seq_layout_t layout)
{
    GDS_TRY_INT({
        SeqFile &f = seq_of(g);
        const bool sm = !variant_major(layout);
        check_geno_type(out_svtype);
        f.GenoNode();
        check_block(f, start, count, (size_t)f.Ploidy(), out, n, true);
        f.ReadGenoBySample(start, count, out, (C_SVType)out_svtype, sm);
        return 0;
    })
}

int gds_seq_read_dosage_by_sample(gds_seq_t *g, int64_t start, int64_t count,
                                  void *out, int64_t n,
                                  gds_svtype_t out_svtype,
                                  gds_seq_dosage_t allele,
                                  gds_seq_layout_t layout)
{
    GDS_TRY_INT({
        SeqFile &f = seq_of(g);
        const bool sm = !variant_major(layout);
        check_dosage_type(out_svtype, allele);
        check_block(f, start, count, 1, out, n, true);
        f.ReadDosageBySample(start, count, out, (C_SVType)out_svtype,
            allele == GDS_SEQ_DOSAGE_ALT, sm);
        return 0;
    })
}

int gds_seq_read_phase_by_sample(gds_seq_t *g, int64_t start, int64_t count,
                                 int8_t *out, int64_t n,
                                 gds_seq_layout_t layout)
{
    GDS_TRY_INT({
        SeqFile &f = seq_of(g);
        const bool sm = !variant_major(layout);
        size_t elem;
        f.PhaseNode(elem);
        check_block(f, start, count, elem, out, n, true);
        f.ReadPhaseBySample(start, count, out, sm);
        return 0;
    })
}

/* ---- INFO and FORMAT fields -------------------------------------------- */
int64_t gds_seq_info_count(gds_seq_t *g, const char *name, int64_t start,
                           int64_t count, int32_t *per_variant)
{
    GDS_TRY_INT({
        return field_count(g, false, name, start, count, per_variant);
    })
}

int64_t gds_seq_format_count(gds_seq_t *g, const char *name, int64_t start,
                             int64_t count, int32_t *per_variant)
{
    GDS_TRY_INT({
        return field_count(g, true, name, start, count, per_variant);
    })
}

int gds_seq_read_info(gds_seq_t *g, const char *name, int64_t start,
                      int64_t count, void *buf, int64_t n,
                      gds_svtype_t out_svtype)
{
    GDS_TRY_INT({
        return read_field(g, false, name, start, count, buf, n, out_svtype);
    })
}

int gds_seq_read_format(gds_seq_t *g, const char *name, int64_t start,
                        int64_t count, void *buf, int64_t n,
                        gds_svtype_t out_svtype)
{
    GDS_TRY_INT({
        return read_field(g, true, name, start, count, buf, n, out_svtype);
    })
}

int64_t gds_seq_read_info_str(gds_seq_t *g, const char *name, int64_t start,
                              int64_t count, char *buf, int64_t bufsize,
                              int32_t *lengths)
{
    GDS_TRY_INT({
        return read_field_str(g, false, name, start, count, buf, bufsize,
            lengths);
    })
}

int64_t gds_seq_read_format_str(gds_seq_t *g, const char *name,
                                int64_t start, int64_t count, char *buf,
                                int64_t bufsize, int32_t *lengths)
{
    GDS_TRY_INT({
        return read_field_str(g, true, name, start, count, buf, bufsize,
            lengths);
    })
}

/* ---- summary statistics ------------------------------------------------- */
int gds_seq_variant_stats(gds_seq_t *g, double *ref_freq, double *maf,
                          double *missing, int64_t n)
{
    GDS_TRY_INT({
        SeqFile &f = seq_of(g);
        const int64_t need = (int64_t)f.VariantSel().Count();
        if (n < need)
        {
            throw ErrCoreArray("the outputs hold %lld values, but %lld are "
                "needed", (long long)n, (long long)need);
        }
        if (ref_freq || maf || missing) f.VariantStats(ref_freq, maf, missing);
        return 0;
    })
}

int gds_seq_sample_missing(gds_seq_t *g, double *missing, int64_t n)
{
    GDS_TRY_INT({
        SeqFile &f = seq_of(g);
        CheckBuffer(missing, n, (int64_t)f.SampleSel().Count());
        if (missing) f.SampleMissing(missing);
        return 0;
    })
}

} /* extern "C" */
