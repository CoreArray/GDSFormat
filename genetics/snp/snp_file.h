/*
 * snp_file.h -- the reader of SNP GDS files (the format of SNPRelate) behind
 * the C API in corearray_snp.h.
 *
 * Internal to the library. Part of libCoreArray. LGPL-3.
 */
#ifndef COREARRAY_GENETICS_SNP_FILE_H_
#define COREARRAY_GENETICS_SNP_FILE_H_

#include "gds_util.h"

namespace CoreArrayGenetics {

class SNPFile: public GeneticsFile
{
public:
    /* Checks that the file is a SNP GDS file, as snpgdsOpen() does. */
    SNPFile(gds_file_t *file, bool owned);

    /* True if the genotype node holds dosages. */
    bool IsDosage() const { return fDosage; }
    /* True if the genotypes of a SNP are contiguous in the file ("sample.order"). */
    bool SNPMajor() const { return fSNPMajor; }

    Selection &SampleSel() { return fSampSel; }
    Selection &SNPSel() { return fSNPSel; }

    /* A variable with one element per sample (or SNP); throws if it is not a
     * 1-D array of that length. */
    CdAbstractArray *SampleVar(const char *name);
    CdAbstractArray *SNPVar(const char *name);

    /* Select the samples (or SNPs) whose ID is in ids[0..n). */
    void SelectSampleID(const char *const *ids, int64_t n, SelAction action);
    void SelectSNPID(const char *const *ids, int64_t n, SelAction action);
    /* Select the SNPs on `chrom` in [from, to] (no upper bound if to < 0). */
    void SelectChrom(const char *chrom, int64_t from, int64_t to,
        SelAction action);

    /* Read the genotypes (or dosages, as double or float) of a block of the
     * selected SNPs (by_snp) or samples, with all the selected samples (or
     * SNPs), into `out` with the layout snp_major ([snp][sample]) or not. */
    void ReadGeno(bool by_snp, int64_t start, int64_t count, C_Int8 *out,
        bool snp_major);
    void ReadDosage(bool by_snp, int64_t start, int64_t count, double *out,
        bool snp_major);
    void ReadDosage(bool by_snp, int64_t start, int64_t count, float *out,
        bool snp_major);

    /* Allele frequency, minor allele frequency and missing rate per selected
     * SNP; any may be NULL. */
    void SNPStats(double *afreq, double *maf, double *missing);
    /* Missing rate per selected sample. */
    void SampleMissing(double *missing);

private:
    CdAbstractArray *fGeno;
    CdAbstractArray *fChrom;
    CdAbstractArray *fPos;
    bool fDosage;    // the genotype node holds dosages
    bool fNarrow;    // the genotypes are integers of at most 8 bits
    bool fSNPMajor;  // the file dims are [snp, sample] ("sample.order")
    Selection fSampSel, fSNPSel;

    void SelectID(const char *var, Selection &sel, const char *what,
        const char *const *ids, int64_t n, SelAction action);

    /* Read the selected SNPs [start, +count) with all selected samples
     * (by_snp), or the reverse, in the layout of the file into `buf` as
     * `sv`. */
    void ReadFileOrder(bool by_snp, int64_t start, int64_t count, void *buf,
        C_SVType sv);
    void ReadFileOrderDirect(bool by_snp, int64_t start, int64_t count,
        void *buf, C_SVType sv);

    /* Reading a block across the layout of the file (e.g. a few SNPs when
     * the genotypes of a sample are contiguous) visits every row of the
     * file, which is slow when the file is compressed. So such a read loads
     * a window of many SNPs (or samples) into this cache, and the following
     * reads within the window use it. */
    struct AcrossCache
    {
        bool Valid;
        bool BySNP;
        C_SVType SV;
        unsigned SampVer, SNPVer;   // the versions of the selections
        int64_t Start, Count;       // the window along the block dimension
        std::vector<char> Data;     // [other][Count] values of SV
        AcrossCache(): Valid(false) {}
    } fCache;

    /* Read a block, converting each value read as TTMP (`sv`) with `cvt`,
     * and transposing the block if `snp_major` differs from the file. */
    template<typename TOUT, typename TTMP, typename CVT>
    void ReadBlock(bool by_snp, int64_t start, int64_t count, TOUT *out,
        bool snp_major, C_SVType sv, CVT cvt);

    template<typename TOUT>
    void ReadDosageT(bool by_snp, int64_t start, int64_t count, TOUT *out,
        bool snp_major);

    /* Over the selection: the sum and number of the non-missing genotypes
     * (T = C_Int8) or dosages (T = double) of each SNP, and the number of
     * missing values of each sample. */
    void Tally(std::vector<double> &sum, std::vector<C_Int64> &num,
        std::vector<C_Int64> &samp_miss);
    template<typename T>
    void TallyT(std::vector<double> &sum, std::vector<C_Int64> &num,
        std::vector<C_Int64> &samp_miss);
};

} /* namespace CoreArrayGenetics */

#endif /* COREARRAY_GENETICS_SNP_FILE_H_ */
