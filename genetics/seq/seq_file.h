/*
 * seq_file.h -- the reader of SeqArray files behind the C API in
 * corearray_seq.h.
 *
 * Internal to the library. Part of libCoreArray. LGPL-3.
 */
#ifndef COREARRAY_GENETICS_SEQ_FILE_H_
#define COREARRAY_GENETICS_SEQ_FILE_H_

#include "gds_util.h"

#include <map>

namespace CoreArrayGenetics {

/* The rows of each variant in a variable of a SeqArray file, from its index:
 * variant i has the rows [offset, offset + value) of the data, where offset
 * is the sum of the values of the variants before it, as in SeqArray
 * (CIndex and CGenoIndex in src/Index.cpp). For genotype/@data, the value
 * of a variant gives its 2-bit layers of genotype/data, (value & 0x0F) of
 * them. Kept run-length encoded; looking up the variants in increasing order
 * is fast. */
class RunIndex
{
public:
    RunIndex(): fLoaded(false) {}
    bool Loaded() const { return fLoaded; }
    /* Load from `index` (whose path is `name`), an index of the variable
     * `data`, which has `nrow` rows: genotype/@data (`geno`, read as
     * unsigned 16-bit integers), or the index of an INFO or FORMAT variable
     * (a negative value counts as 0). Throws unless it has `nvar` elements
     * and the rows are within `nrow`. */
    void Load(CdAbstractArray *index, const std::string &name,
        const std::string &data, int64_t nvar, int64_t nrow, bool geno);
    /* One row per variant. */
    void LoadOnes(int64_t nvar);
    /* The first row of variant `var` and its value in the index. */
    void Get(size_t var, C_Int64 &offset, C_Int64 &value);

private:
    bool fLoaded;
    std::vector<C_Int32> fValues;
    std::vector<C_UInt32> fLengths;
    size_t fTotal;
    // the position of the last lookup, and the sum of the values before it
    size_t fPos, fRun, fRunOff;
    C_Int64 fSum;
};

class SeqFile: public GeneticsFile
{
public:
    /* Checks that the file is a SeqArray file, as seqOpen() does. */
    SeqFile(gds_file_t *file, bool owned);

    int Ploidy() const { return fPloidy; }

    Selection &SampleSel() { return fSampSel; }
    Selection &VariantSel() { return fVarSel; }

    /* A variable with one element per sample (or variant); throws if it is
     * not a 1-D array of that length. */
    CdAbstractArray *SampleVar(const char *name);
    CdAbstractArray *VariantVar(const char *name);

    void SelectSampleID(const char *const *ids, int64_t n, SelAction action);
    void SelectVariantID(const char *const *ids, int64_t n, SelAction action);
    /* Select the variants on `chrom` in [from, to] (no upper bound if
     * to < 0). */
    void SelectChrom(const char *chrom, int64_t from, int64_t to,
        SelAction action);

    /* Save the selection on a stack, and restore the last one saved. */
    void PushSelection();
    void PopSelection();

    /* genotype/data, throwing if there is none; and phase/data, with the
     * number of values per sample `elem` (ploidy - 1). */
    CdAbstractArray *GenoNode();
    CdAbstractArray *PhaseNode(size_t &elem);

    /* Read the selected variants [start, start+count) with all selected
     * samples: allele indices as `sv` (svInt8, svInt16 or svInt32), dosages
     * (counts of the reference allele, or of the other alleles if `alt`) as
     * `sv` (svInt8, svFloat32 or svFloat64), or phases. In `out`, laid out
     * [variant][sample] (variant_major) or [sample][variant], then
     * [ploidy] (or [ploidy - 1] for phases). */
    void ReadGeno(int64_t start, int64_t count, void *out, C_SVType sv,
        bool variant_major);
    void ReadDosage(int64_t start, int64_t count, void *out, C_SVType sv,
        bool alt, bool variant_major);
    void ReadPhase(int64_t start, int64_t count, C_Int8 *out,
        bool variant_major);

    /* The same for the selected samples [start, start+count) with all
     * selected variants, laid out [sample][variant] (sample_major) or
     * [variant][sample]. As seqApply(margin="by.sample") in SeqArray, it
     * needs the data stored by sample: genotype/~data, phase/~data, or
     * annotation/format/DS/~data for the dosages of a file without
     * genotypes, as seqOptimize(target="by.sample") writes them; throws if
     * the file does not have it. */
    void ReadGenoBySample(int64_t start, int64_t count, void *out,
        C_SVType sv, bool sample_major);
    void ReadDosageBySample(int64_t start, int64_t count, void *out,
        C_SVType sv, bool alt, bool sample_major);
    void ReadPhaseBySample(int64_t start, int64_t count, C_Int8 *out,
        bool sample_major);

    /* A variable derived from others, as seqGetData() in SeqArray gives it:
     * "$ref", "$alt", "$num_allele", "$chrom_pos" or "$chrom_pos_allele".
     * Returns false if `name` is not one of them; else the strings of the
     * selected variants [start, start+count) in `out`. */
    bool ReadDerived(const char *name, int64_t start, int64_t count,
        std::vector<UTF8String> &out);

    /* An INFO field (annotation/info/NAME) or a FORMAT field
     * (annotation/format/NAME/data), `name` being NAME or a path that starts
     * with "annotation/". */
    struct Field
    {
        CdAbstractArray *Data;
        RunIndex *Index;
        size_t Width;   // INFO: values per row; FORMAT: 1
        bool Format;    // FORMAT: the rows are [row][sample]
    };
    Field InfoField(const char *name);
    Field FormatField(const char *name);

    /* The number of values (INFO) or entries (FORMAT, each with a value per
     * selected sample) of each of the selected variants [start,
     * start+count) in `per_variant` (if not NULL); returns their sum. */
    int64_t FieldCount(Field &f, int64_t start, int64_t count,
        int32_t *per_variant);
    /* Read the values of the selected variants [start, start+count), with
     * the selected samples for FORMAT, as `sv` into `out` (which holds
     * UTF8String objects if sv is svStrUTF8). */
    void ReadField(Field &f, int64_t start, int64_t count, void *out,
        C_SVType sv);

    /* For each selected variant, over the selected samples: the frequency
     * of the reference allele, the minor allele frequency and the missing
     * rate (any may be NULL), as seqAlleleFreq(ref.allele=0) and
     * seqMissing() in SeqArray; from DS if the file has no genotypes. */
    void VariantStats(double *ref_freq, double *maf, double *missing);
    /* For each selected sample, the missing rate over the selected
     * variants, as seqMissing(per.variant=FALSE). */
    void SampleMissing(double *missing);

private:
    int fPloidy;
    Selection fSampSel, fVarSel;
    std::vector< std::vector<C_UInt8> > fSampStack, fVarStack;
    RunIndex fGenoIdx;
    std::map<std::string, RunIndex> fFieldIdx;  // by the path of the data

    // the chromosomes run-length encoded, loaded on first use
    bool fChromLoaded;
    std::vector<UTF8String> fChromVal;
    std::vector<C_Int64> fChromStart, fChromLen;
    void LoadChrom();

    // the selection of the cells [sample][elem] of the selected samples
    std::vector<C_BOOL> fCellSel;
    unsigned fCellVer;
    size_t fCellElem;

    /* Read the rows [row, row+nrow) of `a`, an array [row][sample][elem]
     * (or [row][sample] if elem is 1), with the selected samples only, as
     * `sv` (one byte) into out[nrow][selected samples][elem]. */
    void ReadRows(CdAbstractArray *a, C_Int64 row, C_Int64 nrow, size_t elem,
        void *out, C_SVType sv);

    /* Load the index of the genotypes, genotype/@data. */
    void LoadGenoIndex();

    /* Decode the genotypes of the selected variants [start, start+count) and
     * call emit(alleles, dst, n, variant) for each, where alleles[n][ploidy]
     * are the allele indices of its n selected samples (-1 if missing),
     * `variant` is its index in the file, and `dst` is where its `elem`
     * values per sample go. */
    template<typename TOUT, typename EMIT>
    void ScanGeno(int64_t start, int64_t count, TOUT *out, size_t elem,
        bool variant_major, EMIT emit);

    /* The data stored by sample, [sample][row]..., at `path`; throws if
     * there is none, or if it does not fit `nrow` rows of `elem` values. */
    CdAbstractArray *BySampleNode(const char *path, C_Int64 nrow, size_t elem);

    /* The rows of the selected variants in data stored by sample,
     * [sample][row][Elem]: those in [R0, R0+Span) are selected by Cell
     * ([row][Elem]), NSel in all, and the i-th selected variant has K[i] of
     * them. Depends on the variant selection. */
    struct RowSel
    {
        bool Valid;
        unsigned VarVer;
        C_Int64 R0, Span, NSel;
        std::vector<C_BOOL> Cell;
        std::vector<C_Int32> K;
        RowSel(): Valid(false) {}
    };
    RowSel fGenoRows, fDSRows, fPhaseRows;
    /* Load `r` from the index `idx` (of the genotypes if `geno`, whose
     * values give 2-bit layers), for rows of `elem` values. */
    void LoadRowSel(RowSel &r, RunIndex &idx, size_t elem, bool geno);
    RunIndex fPhaseIdx;   // one row per variant

    /* Read the selected rows (by `r`) of sample `s` (its index in the file)
     * in `t`, data stored by sample with rows of `elem` values, as `sv` into
     * buf[r.NSel][elem]. */
    void ReadSampleRows(CdAbstractArray *t, const RowSel &r, size_t elem,
        C_Int64 s, void *buf, C_SVType sv);
    /* Fill `out` for the selected samples [start, start+count), calling
     * row(s, dst) for each, which writes the values of sample `s` (its
     * index in the file) to dst[variant][elem]. */
    template<typename TOUT, typename ROW>
    void BySample(int64_t start, int64_t count, TOUT *out, size_t elem,
        bool sample_major, ROW row);
    /* Decode the genotypes in `t` (genotype/~data) of the selected samples
     * [start, start+count), calling emit(alleles, dst, n, -1) for n
     * variants of a sample at a time. */
    template<typename TOUT, typename EMIT>
    void GenoBySample(CdAbstractArray *t, int64_t start, int64_t count,
        TOUT *out, size_t elem, bool sample_major, EMIT emit);
    /* The dosages from annotation/format/DS/~data. */
    template<typename TOUT>
    void DosageDSBySample(int64_t start, int64_t count, TOUT *out, bool alt,
        bool sample_major);

    /* Call f(b, n, row, nrow) for each run of the selected variants
     * [start, start+count) that are consecutive in the file: the selected
     * variants [start+b, start+b+n), which have the rows [row, row+nrow) by
     * `idx`. A run has at most `max_rows` rows, unless it is one variant. */
    template<typename F>
    void ForRuns(RunIndex &idx, int64_t start, int64_t count,
        C_Int64 max_rows, F f);

    /* Read the rows [row, row+nrow) of `a`, a FORMAT variable [row][sample],
     * with the selected samples only, as `sv` into out[nrow][samples]. */
    void ReadFormatRows(CdAbstractArray *a, C_Int64 row, C_Int64 nrow,
        void *out, C_SVType sv);
    std::vector<C_BOOL> fOnes;

    /* Call f(i, ds, m) for each selected variant [start, start+count),
     * i from 0, where ds[m][samples] are its m DS values of the selected
     * samples. */
    template<typename F>
    void ScanDS(int64_t start, int64_t count, F f);

    /* The dosages from annotation/format/DS, in a file without genotypes. */
    template<typename TOUT>
    void ReadDosageDS(int64_t start, int64_t count, TOUT *out, bool alt,
        bool variant_major);
};

} /* namespace CoreArrayGenetics */

#endif /* COREARRAY_GENETICS_SEQ_FILE_H_ */
