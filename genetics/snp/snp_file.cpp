/*
 * snp_file.cpp -- the reader of SNP GDS files (the format of SNPRelate).
 *
 * The checks of a file follow snpgdsOpen(), and reading a block of genotypes
 * with a selection follows CdSNPWorkSpace in SNPRelate (src/dGenGWAS.cpp).
 *
 * Part of libCoreArray. LGPL-3.
 */
#include "snp_file.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>
#include <unordered_set>

using namespace CoreArray;

namespace CoreArrayGenetics {

namespace {

const double NaN = std::numeric_limits<double>::quiet_NaN();

/* The number of values read at a time when the statistics are computed. */
const int64_t STAT_BLOCK = 1 << 23;

/* The size of the cache of a read across the layout of the file. */
const size_t CACHE_BYTES = 1 << 25;

const char *ERR_SNP = "Invalid SNP GDS file: ";

/* A genotype read as a byte: 0, 1 or 2, else missing. */
inline C_Int8 GenoOfByte(C_UInt8 v) { return (v <= 2) ? (C_Int8)v : -1; }

/* A genotype from a number: rounded to the nearest integer (ties up), and
 * missing unless 0, 1 or 2. */
inline C_Int8 GenoOfNumber(double d)
{
    if (!(d == d)) return -1;  // NaN
    double r = std::floor(d + 0.5);
    return (r >= 0 && r <= 2) ? (C_Int8)r : -1;
}

/* Transpose `in`, rows x cols in C order, into `out` (cols x rows),
 * converting each value with `cvt`; in tiles, to use the cache. */
template<typename TOUT, typename TIN, typename CVT>
void TransposeCvt(const TIN *in, size_t rows, size_t cols, TOUT *out, CVT cvt)
{
    const size_t B = 32;
    for (size_t r0 = 0; r0 < rows; r0 += B)
    {
        const size_t r1 = std::min(rows, r0 + B);
        for (size_t c0 = 0; c0 < cols; c0 += B)
        {
            const size_t c1 = std::min(cols, c0 + B);
            for (size_t r = r0; r < r1; r++)
                for (size_t c = c0; c < c1; c++)
                    out[c * rows + r] = cvt(in[r * cols + c]);
        }
    }
}

inline bool IsValid(C_Int8 v) { return v >= 0; }
inline bool IsValid(double v) { return v == v; }

} /* anonymous namespace */


// ---------------------------------------------------------------------------
// Opening

SNPFile::SNPFile(gds_file_t *file, bool owned): GeneticsFile(file, owned)
{
    CdGDSFolder &root = Root();
    // the file name is empty for a cloud file
    const std::string fn = File().FileName().empty() ? "the file" :
        "'" + File().FileName() + "'";

    // FileFormat, if any
    std::string fmt;
    if (GetAttrStr(&root, "FileFormat", fmt))
    {
        if (fmt == "SEQ_ARRAY")
        {
            throw ErrCoreArray(
                "%s is a SeqArray file (FileFormat=SEQ_ARRAY), "
                "not a SNP GDS file.", fn.c_str());
        }
        if (fmt == "SC_ARRAY")
        {
            throw ErrCoreArray(
                "%s is a SCArray file (FileFormat=SC_ARRAY), "
                "not a SNP GDS file.", fn.c_str());
        }
        if (fmt != "SNP_ARRAY" && fmt != "IMPUTED_DOSAGE")
        {
            throw ErrCoreArray("%s'FileFormat' should be 'SNP_ARRAY' or "
                "'IMPUTED_DOSAGE'.", ERR_SNP);
        }
    } else if (HasAttr(&root, "FileFormat"))
    {
        throw ErrCoreArray("%s'FileFormat' should be 'SNP_ARRAY' or "
            "'IMPUTED_DOSAGE'.", ERR_SNP);
    }

    // sample.id and snp.id
    CdAbstractArray *a = FindArray(root, "sample.id");
    if (!a) throw ErrCoreArray("%sno 'sample.id' variable.", ERR_SNP);
    const int64_t n_samp = Length1D(a);
    if (n_samp < 0)
        throw ErrCoreArray("%sinvalid dimension of 'sample.id'.", ERR_SNP);
    a = FindArray(root, "snp.id");
    if (!a) throw ErrCoreArray("%sno 'snp.id' variable.", ERR_SNP);
    const int64_t n_snp = Length1D(a);
    if (n_snp < 0)
        throw ErrCoreArray("%sinvalid dimension of 'snp.id'.", ERR_SNP);

    // the other per-SNP variables
    static const char *const snp_vars[] = { "snp.rs.id", "snp.position",
        "snp.chromosome", "snp.allele" };
    static const bool required[] = { false, true, true, false };
    for (int i = 0; i < 4; i++)
    {
        a = FindArray(root, snp_vars[i]);
        if (!a)
        {
            if (required[i])
                throw ErrCoreArray("%sno '%s' variable.", ERR_SNP, snp_vars[i]);
            continue;
        }
        if (Length1D(a) != n_snp)
        {
            throw ErrCoreArray(
                "%sinconsistent dimension between 'snp.id' and '%s'.",
                ERR_SNP, snp_vars[i]);
        }
    }
    fPos = FindArray(root, "snp.position");
    fChrom = FindArray(root, "snp.chromosome");

    // genotype
    fGeno = FindArray(root, "genotype");
    if (!fGeno) throw ErrCoreArray("%sno 'genotype' variable.", ERR_SNP);
    if (fGeno->DimCnt() != 2)
        throw ErrCoreArray("%s'genotype' should be a matrix.", ERR_SNP);
    const bool samp_order = HasAttr(fGeno, "sample.order");
    if (samp_order && HasAttr(fGeno, "snp.order"))
    {
        throw ErrCoreArray("%sunable to determine the dimension of "
            "'genotype' (both 'snp.order' and 'sample.order').", ERR_SNP);
    }
    // In R, "snp.order" (the default) is a matrix [snp, sample] and
    // "sample.order" is [sample, snp]: the dims here are the reverse.
    fSNPMajor = samp_order;
    const int64_t d0 = fGeno->GetDLen(0), d1 = fGeno->GetDLen(1);
    if (fSNPMajor ? (d0 != n_snp || d1 != n_samp) : (d0 != n_samp || d1 != n_snp))
        throw ErrCoreArray("%sinvalid dimension of 'genotype'.", ERR_SNP);

    const C_SVType sv = fGeno->SVType();
    fDosage = (fmt == "IMPUTED_DOSAGE") || COREARRAY_SV_FLOAT(sv);
    fNarrow = !fDosage && COREARRAY_SV_INTEGER(sv) && fGeno->BitOf() <= 8;

    fSampSel.Reset((size_t)n_samp);
    fSNPSel.Reset((size_t)n_snp);
}


// ---------------------------------------------------------------------------
// Variables and selection

CdAbstractArray *SNPFile::SampleVar(const char *name)
{
    CdAbstractArray *a = FindArray(Root(), name);
    if (!a) throw ErrCoreArray("no variable '%s'", name);
    if (Length1D(a) != (int64_t)fSampSel.Total())
    {
        throw ErrCoreArray(
            "'%s' is not a 1-D array with one element per sample", name);
    }
    return a;
}

CdAbstractArray *SNPFile::SNPVar(const char *name)
{
    CdAbstractArray *a = FindArray(Root(), name);
    if (!a) throw ErrCoreArray("no variable '%s'", name);
    if (Length1D(a) != (int64_t)fSNPSel.Total())
    {
        throw ErrCoreArray(
            "'%s' is not a 1-D array with one element per SNP", name);
    }
    return a;
}

void SNPFile::SelectID(const char *var, Selection &sel, const char *what,
    const char *const *ids, int64_t n, SelAction action)
{
    if (n < 0) throw ErrCoreArray("the number of IDs is negative");
    if (n > 0 && !ids) throw ErrCoreArray("the IDs are NULL");
    std::unordered_set<std::string> want, found;
    for (int64_t i = 0; i < n; i++)
    {
        if (!ids[i]) throw ErrCoreArray("ID %lld is NULL", (long long)i);
        want.insert(ids[i]);
    }

    std::vector<C_BOOL> set(sel.Total(), 0);
    CdAbstractArray *a = FindArray(Root(), var);
    ScanArray<UTF8String>(a, svStrUTF8,
        [&](size_t i, const UTF8String &s) {
            if (want.count(s)) { set[i] = 1; found.insert(s); }
        });
    if (found.size() < want.size())
    {
        for (int64_t i = 0; i < n; i++)
        {
            if (!found.count(ids[i]))
                throw ErrCoreArray("%s '%s' is not in the file", what, ids[i]);
        }
    }
    sel.Combine(set, action);
}

void SNPFile::SelectSampleID(const char *const *ids, int64_t n,
    SelAction action)
{
    SelectID("sample.id", fSampSel, "sample", ids, n, action);
}

void SNPFile::SelectSNPID(const char *const *ids, int64_t n, SelAction action)
{
    SelectID("snp.id", fSNPSel, "SNP", ids, n, action);
}

void SNPFile::SelectChrom(const char *chrom, int64_t from, int64_t to,
    SelAction action)
{
    if (!chrom) throw ErrCoreArray("the chromosome is NULL");
    std::vector<C_BOOL> set(fSNPSel.Total(), 0);

    if (COREARRAY_SV_INTEGER(fChrom->SVType()))
    {
        // integer codes: a number, or a name defined by an attribute
        C_Int64 code = 0;
        char *end = NULL;
        long long v = std::strtoll(chrom, &end, 10);
        if (*chrom && end && *end == 0)
            code = v;
        else if (!GetAttrInt(fChrom, chrom, code))
        {
            throw ErrCoreArray("unknown chromosome '%s': 'snp.chromosome' "
                "holds integer codes, and no attribute gives the code of "
                "this name", chrom);
        }
        ScanArray<C_Int64>(fChrom, svInt64,
            [&](size_t i, C_Int64 c) { set[i] = (c == code) ? 1 : 0; });
    } else {
        const std::string s(chrom);
        ScanArray<UTF8String>(fChrom, svStrUTF8,
            [&](size_t i, const UTF8String &c) { set[i] = (c == s) ? 1 : 0; });
    }

    ScanArray<C_Int64>(fPos, svInt64,
        [&](size_t i, C_Int64 p) {
            if (set[i] && (p < from || (to >= 0 && p > to))) set[i] = 0;
        });
    fSNPSel.Combine(set, action);
}


// ---------------------------------------------------------------------------
// Genotypes

void SNPFile::ReadFileOrderDirect(bool by_snp, int64_t start, int64_t count,
    void *buf, C_SVType sv)
{
    const int64_t snp_st = by_snp ? start : 0;
    const int64_t snp_cnt = by_snp ? count : (int64_t)fSNPSel.Count();
    const int64_t samp_st = by_snp ? 0 : start;
    const int64_t samp_cnt = by_snp ? (int64_t)fSampSel.Count() : count;
    C_Int32 st_snp, len_snp, st_samp, len_samp;
    const C_BOOL *sel_snp, *sel_samp;
    fSNPSel.FileRange(snp_st, snp_cnt, st_snp, len_snp, sel_snp);
    fSampSel.FileRange(samp_st, samp_cnt, st_samp, len_samp, sel_samp);
    if (fSNPMajor)
    {
        C_Int32 st[2] = { st_snp, st_samp }, len[2] = { len_snp, len_samp };
        const C_BOOL *sel[2] = { sel_snp, sel_samp };
        fGeno->ReadDataEx(st, len, sel, buf, sv);
    } else {
        C_Int32 st[2] = { st_samp, st_snp }, len[2] = { len_samp, len_snp };
        const C_BOOL *sel[2] = { sel_samp, sel_snp };
        fGeno->ReadDataEx(st, len, sel, buf, sv);
    }
}

void SNPFile::ReadFileOrder(bool by_snp, int64_t start, int64_t count,
    void *buf, C_SVType sv)
{
    if (by_snp == fSNPMajor)
    {
        // along the layout: the rows of the file
        ReadFileOrderDirect(by_snp, start, count, buf, sv);
        return;
    }

    // across the layout: through the cache
    const int64_t n_all = (int64_t)(by_snp ? fSNPSel : fSampSel).Count();
    const int64_t other = (int64_t)(by_snp ? fSampSel : fSNPSel).Count();
    const size_t elm = (sv == svUInt8) ? 1 : (sv == svFloat32 ? 4 : 8);
    AcrossCache &c = fCache;
    if (!c.Valid || c.BySNP != by_snp || c.SV != sv ||
        c.SampVer != fSampSel.Version() || c.SNPVer != fSNPSel.Version() ||
        start < c.Start || start + count > c.Start + c.Count)
    {
        int64_t w = std::max<int64_t>(count,
            (int64_t)(CACHE_BYTES / elm) / std::max<int64_t>(other, 1));
        w = std::min(w, n_all - start);
        c.Valid = false;
        c.Data.resize((size_t)(w * other) * elm);
        ReadFileOrderDirect(by_snp, start, w, &c.Data[0], sv);
        c.Valid = true;
        c.BySNP = by_snp; c.SV = sv;
        c.SampVer = fSampSel.Version(); c.SNPVer = fSNPSel.Version();
        c.Start = start; c.Count = w;
    }
    // the cache is [other][window], and `buf` is [other][count]
    const size_t row = (size_t)count * elm;
    const char *p = &c.Data[(size_t)(start - c.Start) * elm];
    char *q = (char *)buf;
    for (int64_t i = 0; i < other; i++)
    {
        std::memcpy(q, p, row);
        q += row;
        p += (size_t)c.Count * elm;
    }
}

template<typename TOUT, typename TTMP, typename CVT>
void SNPFile::ReadBlock(bool by_snp, int64_t start, int64_t count, TOUT *out,
    bool snp_major, C_SVType sv, CVT cvt)
{
    (by_snp ? fSNPSel : fSampSel).CheckRange(start, count,
        by_snp ? "SNPs" : "samples");
    const int64_t nsnp = by_snp ? count : (int64_t)fSNPSel.Count();
    const int64_t nsamp = by_snp ? (int64_t)fSampSel.Count() : count;
    if (nsnp <= 0 || nsamp <= 0) return;

    const size_t n = (size_t)nsnp * (size_t)nsamp;
    std::vector<TTMP> tmp(n);
    ReadFileOrder(by_snp, start, count, &tmp[0], sv);
    if (snp_major == fSNPMajor)
    {
        for (size_t i = 0; i < n; i++) out[i] = cvt(tmp[i]);
    } else {
        const size_t rows = (size_t)(fSNPMajor ? nsnp : nsamp);
        TransposeCvt(&tmp[0], rows, n / rows, out, cvt);
    }
}

void SNPFile::ReadGeno(bool by_snp, int64_t start, int64_t count, C_Int8 *out,
    bool snp_major)
{
    if (fNarrow && snp_major == fSNPMajor)
    {
        // read the bytes into `out`, then convert them there
        (by_snp ? fSNPSel : fSampSel).CheckRange(start, count,
            by_snp ? "SNPs" : "samples");
        const int64_t nsnp = by_snp ? count : (int64_t)fSNPSel.Count();
        const int64_t nsamp = by_snp ? (int64_t)fSampSel.Count() : count;
        if (nsnp <= 0 || nsamp <= 0) return;
        ReadFileOrder(by_snp, start, count, out, svUInt8);
        C_UInt8 *p = (C_UInt8 *)out;
        for (size_t n = (size_t)nsnp * (size_t)nsamp; n > 0; n--, p++)
            *p = (C_UInt8)GenoOfByte(*p);
    } else if (fNarrow)
    {
        ReadBlock<C_Int8, C_UInt8>(by_snp, start, count, out, snp_major,
            svUInt8, GenoOfByte);
    } else {
        ReadBlock<C_Int8, double>(by_snp, start, count, out, snp_major,
            svFloat64, GenoOfNumber);
    }
}

template<typename TOUT>
void SNPFile::ReadDosageT(bool by_snp, int64_t start, int64_t count,
    TOUT *out, bool snp_major)
{
    if (fDosage)
    {
        ReadBlock<TOUT, TOUT>(by_snp, start, count, out, snp_major,
            TdTraits<TOUT>::SVType, [](TOUT v) { return v; });
    } else if (fNarrow)
    {
        ReadBlock<TOUT, C_UInt8>(by_snp, start, count, out, snp_major,
            svUInt8, [](C_UInt8 v) { return (v <= 2) ? (TOUT)v : (TOUT)NaN; });
    } else {
        ReadBlock<TOUT, double>(by_snp, start, count, out, snp_major,
            svFloat64, [](double v) {
                C_Int8 g = GenoOfNumber(v);
                return (g >= 0) ? (TOUT)g : (TOUT)NaN;
            });
    }
}

void SNPFile::ReadDosage(bool by_snp, int64_t start, int64_t count,
    double *out, bool snp_major)
{
    ReadDosageT(by_snp, start, count, out, snp_major);
}

void SNPFile::ReadDosage(bool by_snp, int64_t start, int64_t count,
    float *out, bool snp_major)
{
    ReadDosageT(by_snp, start, count, out, snp_major);
}


// ---------------------------------------------------------------------------
// Summary statistics

namespace {
inline void ReadValues(SNPFile &f, bool by_snp, int64_t st, int64_t cnt,
    C_Int8 *out, bool snp_major)
    { f.ReadGeno(by_snp, st, cnt, out, snp_major); }
inline void ReadValues(SNPFile &f, bool by_snp, int64_t st, int64_t cnt,
    double *out, bool snp_major)
    { f.ReadDosage(by_snp, st, cnt, out, snp_major); }
}

template<typename T>
void SNPFile::TallyT(std::vector<double> &sum, std::vector<C_Int64> &num,
    std::vector<C_Int64> &samp_miss)
{
    const int64_t nsnp = (int64_t)fSNPSel.Count();
    const int64_t nsamp = (int64_t)fSampSel.Count();
    sum.assign((size_t)nsnp, 0.0);
    num.assign((size_t)nsnp, 0);
    samp_miss.assign((size_t)nsamp, 0);
    if (nsnp <= 0 || nsamp <= 0) return;

    // read blocks along the layout of the file
    const bool by_snp = fSNPMajor;
    const int64_t n_all = by_snp ? nsnp : nsamp;
    const int64_t n_other = by_snp ? nsamp : nsnp;
    const int64_t blk = std::max<int64_t>(1, STAT_BLOCK / n_other);
    std::vector<T> buf;
    for (int64_t st = 0; st < n_all; st += blk)
    {
        const int64_t cnt = std::min(blk, n_all - st);
        buf.resize((size_t)(cnt * n_other));
        ReadValues(*this, by_snp, st, cnt, &buf[0], by_snp);
        const T *p = &buf[0];
        for (int64_t r = st; r < st + cnt; r++)
        {
            for (int64_t c = 0; c < n_other; c++, p++)
            {
                const int64_t i_snp = by_snp ? r : c;
                if (IsValid(*p))
                {
                    sum[(size_t)i_snp] += *p;
                    num[(size_t)i_snp] ++;
                } else
                    samp_miss[(size_t)(by_snp ? c : r)] ++;
            }
        }
    }
}

void SNPFile::Tally(std::vector<double> &sum, std::vector<C_Int64> &num,
    std::vector<C_Int64> &samp_miss)
{
    if (fDosage)
        TallyT<double>(sum, num, samp_miss);
    else
        TallyT<C_Int8>(sum, num, samp_miss);
}

void SNPFile::SNPStats(double *afreq, double *maf, double *missing)
{
    std::vector<double> sum;
    std::vector<C_Int64> num, samp_miss;
    Tally(sum, num, samp_miss);
    const double nsamp = (double)fSampSel.Count();
    for (size_t i = 0; i < sum.size(); i++)
    {
        const double p = (num[i] > 0) ? sum[i] / (2.0 * num[i]) : NaN;
        if (afreq) afreq[i] = p;
        if (maf) maf[i] = (num[i] > 0) ? std::min(p, 1 - p) : NaN;
        if (missing) missing[i] = (nsamp - num[i]) / nsamp;
    }
}

void SNPFile::SampleMissing(double *missing)
{
    std::vector<double> sum;
    std::vector<C_Int64> num, samp_miss;
    Tally(sum, num, samp_miss);
    const double nsnp = (double)fSNPSel.Count();
    for (size_t i = 0; i < samp_miss.size(); i++)
        missing[i] = samp_miss[i] / nsnp;
}

} /* namespace CoreArrayGenetics */
