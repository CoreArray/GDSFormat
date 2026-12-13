/*
 * seq_capi.cpp -- implementation of the C API in corearray_seq.h.
 *
 * Part of libCoreArray. LGPL-3.
 */
#include "corearray_seq.h"
#include "capi_internal.h"
#include "seq_file.h"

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

/* Throws unless [start, start+count) is within the selected variants and
 * `n` can hold count x (the selected samples) x `elem` values. */
void check_block(SeqFile &f, int64_t start, int64_t count, size_t elem,
    const void *out, int64_t n)
{
    f.VariantSel().CheckRange(start, count, "variants");
    CheckBuffer(out, n,
        count * (int64_t)f.SampleSel().Count() * (int64_t)elem);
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
        ReadVarNumber(f.VariantVar(name), f.VariantSel(), "variants", start,
            count, buf, n, out_svtype);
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
        if (out_svtype != GDS_SV_INT8 && out_svtype != GDS_SV_INT16 &&
            out_svtype != GDS_SV_INT32)
        {
            throw ErrCoreArray("invalid output type (%d): genotypes are "
                "GDS_SV_INT8, GDS_SV_INT16 or GDS_SV_INT32", (int)out_svtype);
        }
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
        if (out_svtype != GDS_SV_INT8 && out_svtype != GDS_SV_FLOAT32 &&
            out_svtype != GDS_SV_FLOAT64)
        {
            throw ErrCoreArray("invalid output type (%d): dosages are "
                "GDS_SV_INT8, GDS_SV_FLOAT32 or GDS_SV_FLOAT64",
                (int)out_svtype);
        }
        if (allele != GDS_SEQ_DOSAGE_REF && allele != GDS_SEQ_DOSAGE_ALT)
            throw ErrCoreArray("invalid dosage allele (%d)", (int)allele);
        f.GenoNode();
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

} /* extern "C" */
