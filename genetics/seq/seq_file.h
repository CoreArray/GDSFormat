/*
 * seq_file.h -- the reader of SeqArray files behind the C API in
 * corearray_seq.h.
 *
 * Internal to the library. Part of libCoreArray. LGPL-3.
 */
#ifndef COREARRAY_GENETICS_SEQ_FILE_H_
#define COREARRAY_GENETICS_SEQ_FILE_H_

#include "gds_util.h"

namespace CoreArrayGenetics {

/* The index of the genotypes, from genotype/@data: variant i has the 2-bit
 * layers [offset, offset + (value & 0x0F)) of genotype/data, where offset
 * is the sum of the values of the variants before it, as in SeqArray
 * (CGenoIndex in src/Index.cpp). Kept run-length encoded; looking up the
 * variants in increasing order is fast. */
class GenoIndex
{
public:
    GenoIndex(): fLoaded(false) {}
    bool Loaded() const { return fLoaded; }
    /* Load from `index` (genotype/@data); throws unless it has `nvar`
     * elements and the layers are within the `nlayer` of genotype/data. */
    void Load(CdAbstractArray *index, int64_t nvar, int64_t nlayer);
    /* The first layer of variant `var` and its value in @data. */
    void Get(size_t var, C_Int64 &offset, C_Int64 &value);

private:
    bool fLoaded;
    std::vector<C_UInt16> fValues;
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

private:
    int fPloidy;
    Selection fSampSel, fVarSel;
    std::vector< std::vector<C_UInt8> > fSampStack, fVarStack;
    GenoIndex fGenoIdx;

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

    /* Decode the genotypes of the selected variants [start, start+count) and
     * call emit(alleles, dst, variant) for each, where alleles[sample]
     * [ploidy] are its allele indices (-1 if missing), `variant` is its index
     * in the file, and `dst` is where its `elem` values per sample go. */
    template<typename TOUT, typename EMIT>
    void ScanGeno(int64_t start, int64_t count, TOUT *out, size_t elem,
        bool variant_major, EMIT emit);
};

} /* namespace CoreArrayGenetics */

#endif /* COREARRAY_GENETICS_SEQ_FILE_H_ */
