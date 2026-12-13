/*
 * seq_file.cpp -- the reader of SeqArray files.
 *
 * The checks of a file follow seqOpen() in SeqArray, and the genotypes are
 * decoded as in SeqArray's src/ReadByVariant.cpp: the alleles of a variant
 * are stored in one or more 2-bit layers of genotype/data (the number is in
 * genotype/@data), layer j holding bits 2j and 2j+1 of each allele index,
 * and an allele whose bits are all 1 is missing.
 *
 * Part of libCoreArray. LGPL-3.
 */
#include "seq_file.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <string>

using namespace CoreArray;

namespace CoreArrayGenetics {

namespace {

const char *ERR_SEQ = "Invalid SeqArray file: ";

/* The bytes of 2-bit layers (or phases) read at a time. */
const size_t CHUNK_BYTES = 1 << 24;

/* Decode the allele indices of `cells` alleles stored in `k` layers of
 * `cells` values each at `raw`: -1 if missing (all bits 1, or no layer). */
void DecodeAlleles(const C_UInt8 *raw, int k, size_t cells, C_Int32 *out)
{
    if (k <= 0)
    {
        for (size_t c = 0; c < cells; c++) out[c] = -1;
        return;
    }
    for (size_t c = 0; c < cells; c++) out[c] = raw[c];
    for (int j = 1; j < k; j++)
    {
        const C_UInt8 *p = raw + (size_t)j * cells;
        const int shift = 2 * j;
        for (size_t c = 0; c < cells; c++) out[c] |= (C_Int32)p[c] << shift;
    }
    const C_Int32 missing = (C_Int32)((1u << (2 * k)) - 1);
    for (size_t c = 0; c < cells; c++)
        if (out[c] == missing) out[c] = -1;
}

/* An emitter writes the genotypes a[n][ploidy] of n samples of a variant
 * (or of n variants of a sample) to dst[n][elem]; `var` is the index of the
 * variant in the file, or -1 if there are several. */

/* Writes the allele indices as T; throws if one does not fit. */
template<typename T>
struct GenoEmit
{
    size_t Ploidy;
    C_Int32 Max;
    const char *Type;
    void operator()(const C_Int32 *a, T *dst, size_t n, C_Int32 var) const
    {
        const size_t cells = n * Ploidy;
        for (size_t c = 0; c < cells; c++)
        {
            if (a[c] > Max)
            {
                if (var >= 0)
                    throw ErrCoreArray("the variant at index %d has the "
                        "allele index %d, which does not fit in %s: read the "
                        "genotypes as a wider type", (int)var, (int)a[c], Type);
                throw ErrCoreArray("the allele index %d does not fit in %s: "
                    "read the genotypes as a wider type", (int)a[c], Type);
            }
            dst[c] = (T)a[c];
        }
    }
};

/* Writes the dosages: the number of reference alleles (or of the other
 * alleles if Alt), `Missing` if an allele is missing. */
template<typename T>
struct DosageEmit
{
    size_t Ploidy;
    bool Alt;
    T Missing;
    void operator()(const C_Int32 *a, T *dst, size_t n, C_Int32) const
    {
        for (size_t s = 0; s < n; s++, a += Ploidy)
        {
            int cnt = 0;
            bool miss = false;
            for (size_t j = 0; j < Ploidy; j++)
            {
                if (a[j] < 0) { miss = true; break; }
                if ((a[j] == 0) != Alt) cnt++;
            }
            dst[s] = miss ? Missing : (T)cnt;
        }
    }
};

/* The size of a value of type `sv` in memory. */
size_t SVSize(C_SVType sv)
{
    switch (sv)
    {
    case svInt8:  case svUInt8:  return 1;
    case svInt16: case svUInt16: return 2;
    case svInt32: case svUInt32: case svFloat32: return 4;
    case svInt64: case svUInt64: case svFloat64: return 8;
    case svStrUTF8: return sizeof(UTF8String);
    default:
        throw ErrCoreArray("internal error: no size of the type %d", (int)sv);
    }
}

/* The array at `path`, or NULL if there is none or it is not an array. */
CdAbstractArray *ArrayOrNull(CdGDSFolder &root, const char *path)
{
    return dynamic_cast<CdAbstractArray *>(root.PathEx(UTF8String(path)));
}

} /* anonymous namespace */


// ---------------------------------------------------------------------------
// RunIndex

void RunIndex::Load(CdAbstractArray *index, const std::string &name,
    const std::string &data, int64_t nvar, int64_t nrow, bool geno)
{
    if (Length1D(index) != nvar)
    {
        throw ErrCoreArray("%sinvalid dimension of '%s'.", ERR_SEQ,
            name.c_str());
    }
    fValues.clear();
    fLengths.clear();
    C_Int64 total = 0;
    auto add = [&](C_Int32 v) {
        total += v;
        if (!fValues.empty() && fValues.back() == v &&
            fLengths.back() < 0xFFFFFFFFu)
        {
            fLengths.back()++;
        } else {
            fValues.push_back(v);
            fLengths.push_back(1);
        }
    };
    if (geno)
        ScanArray<C_UInt16>(index, svUInt16, [&](size_t, C_UInt16 v) { add(v); });
    else
        ScanArray<C_Int32>(index, svInt32, [&](size_t, C_Int32 v) {
            add(v < 0 ? 0 : v); });
    if (total > nrow)
    {
        throw ErrCoreArray("%s'%s' needs %lld rows, but '%s' has %lld.",
            ERR_SEQ, name.c_str(), (long long)total, data.c_str(),
            (long long)nrow);
    }
    fTotal = (size_t)nvar;
    fPos = fRun = fRunOff = 0;
    fSum = 0;
    fLoaded = true;
}

void RunIndex::LoadOnes(int64_t nvar)
{
    fValues.clear();
    fLengths.clear();
    for (int64_t n = nvar; n > 0; )
    {
        const C_UInt32 len = (C_UInt32)std::min<int64_t>(n, 0xFFFFFFFFu);
        fValues.push_back(1);
        fLengths.push_back(len);
        n -= len;
    }
    fTotal = (size_t)nvar;
    fPos = fRun = fRunOff = 0;
    fSum = 0;
    fLoaded = true;
}

void RunIndex::Get(size_t var, C_Int64 &offset, C_Int64 &value)
{
    if (var >= fTotal)
        throw ErrCoreArray("internal error: no variant %lld in the index",
            (long long)var);
    if (var < fPos)
    {
        fPos = fRun = fRunOff = 0;
        fSum = 0;
    }
    while (fPos < var)
    {
        const size_t left = fLengths[fRun] - fRunOff;
        if (fPos + left <= var)
        {
            fSum += (C_Int64)fValues[fRun] * (C_Int64)left;
            fPos += left;
            fRun++;
            fRunOff = 0;
        } else {
            const size_t n = var - fPos;
            fSum += (C_Int64)fValues[fRun] * (C_Int64)n;
            fRunOff += n;
            fPos = var;
        }
    }
    offset = fSum;
    value = fValues[fRun];
}


// ---------------------------------------------------------------------------
// Opening

SeqFile::SeqFile(gds_file_t *file, bool owned): GeneticsFile(file, owned),
    fPloidy(2), fChromLoaded(false), fCellVer(0), fCellElem(0)
{
    CdGDSFolder &root = Root();
    const std::string fn = FileLabel(File());

    // FileFormat and FileVersion, if any
    std::string fmt;
    if (GetAttrStr(&root, "FileFormat", fmt))
    {
        if (fmt == "SNP_ARRAY" || fmt == "IMPUTED_DOSAGE")
        {
            throw ErrCoreArray("%s is a SNP GDS file (FileFormat=%s), not a "
                "SeqArray file: open it with gds_snp_open().", fn.c_str(),
                fmt.c_str());
        }
        if (fmt == "SC_ARRAY")
        {
            throw ErrCoreArray("%s is a SCArray file (FileFormat=SC_ARRAY), "
                "not a SeqArray file.", fn.c_str());
        }
        if (fmt != "SEQ_ARRAY")
            throw ErrCoreArray("%s'FileFormat' should be 'SEQ_ARRAY'.", ERR_SEQ);
    } else if (HasAttr(&root, "FileFormat"))
        throw ErrCoreArray("%s'FileFormat' should be 'SEQ_ARRAY'.", ERR_SEQ);

    std::string ver;
    if (HasAttr(&root, "FileVersion") &&
        (!GetAttrStr(&root, "FileVersion", ver) || ver != "v1.0"))
    {
        throw ErrCoreArray("%sinvalid FileVersion '%s' (should be v1.0).",
            ERR_SEQ, ver.c_str());
    }

    if (!FindNode(root, "description"))
    {
        if (FindNode(root, "snp.id") && FindNode(root, "genotype"))
        {
            throw ErrCoreArray("%s is not a SeqArray file (no 'description' "
                "variable); it looks like a SNP GDS file: open it with "
                "gds_snp_open().", fn.c_str());
        }
        throw ErrCoreArray("%s is not a SeqArray file (no 'description' "
            "variable).", fn.c_str());
    }

    // sample.id and variant.id
    static const char *const ids[] = { "sample.id", "variant.id" };
    int64_t num[2];
    for (int i = 0; i < 2; i++)
    {
        CdAbstractArray *a = FindArray(root, ids[i]);
        if (!a) throw ErrCoreArray("%sno '%s' variable.", ERR_SEQ, ids[i]);
        num[i] = Length1D(a);
        if (num[i] < 0 || num[i] > 2147483647)
            throw ErrCoreArray("%sinvalid dimension of '%s'.", ERR_SEQ, ids[i]);
    }
    const int64_t n_samp = num[0], n_var = num[1];

    // the other per-variant variables, if any
    static const char *const var_vars[] = { "position", "chromosome",
        "allele" };
    for (int i = 0; i < 3; i++)
    {
        CdAbstractArray *a = FindArray(root, var_vars[i]);
        if (a && Length1D(a) != n_var)
        {
            throw ErrCoreArray("%sinvalid dimension of '%s'.", ERR_SEQ,
                var_vars[i]);
        }
    }

    // genotypes, if any: [layer][sample][ploidy]
    CdAbstractArray *g = FindArray(root, "genotype/data");
    if (g)
    {
        if (g->DimCnt() != 3 || g->GetDLen(1) != n_samp || g->GetDLen(2) < 1)
        {
            throw ErrCoreArray("%sinvalid dimension of 'genotype/data'.",
                ERR_SEQ);
        }
        fPloidy = g->GetDLen(2);
    }

    fSampSel.Reset((size_t)n_samp);
    fVarSel.Reset((size_t)n_var);
}


// ---------------------------------------------------------------------------
// Variables and selection

CdAbstractArray *SeqFile::SampleVar(const char *name)
{
    return Var1D(Root(), name, fSampSel.Total(), "sample");
}

CdAbstractArray *SeqFile::VariantVar(const char *name)
{
    return Var1D(Root(), name, fVarSel.Total(), "variant");
}

void SeqFile::SelectSampleID(const char *const *ids, int64_t n,
    SelAction action)
{
    SelectByID(SampleVar("sample.id"), fSampSel, "sample", ids, n, action);
}

void SeqFile::SelectVariantID(const char *const *ids, int64_t n,
    SelAction action)
{
    SelectByID(VariantVar("variant.id"), fVarSel, "variant", ids, n, action);
}

void SeqFile::LoadChrom()
{
    if (fChromLoaded) return;
    CdAbstractArray *chr = VariantVar("chromosome");
    fChromVal.clear();
    fChromStart.clear();
    fChromLen.clear();

    // the run-length encoding stored by SeqArray, if it is consistent
    CdAbstractArray *rv = ArrayOrNull(Root(), "@chrom_rle_val");
    CdAbstractArray *rl = ArrayOrNull(Root(), "@chrom_rle_len");
    const int64_t n = rv ? Length1D(rv) : -1;
    if (rl && n > 0 && Length1D(rl) == n && n <= 2147483647)
    {
        std::vector<UTF8String> val((size_t)n);
        std::vector<C_Int64> len((size_t)n);
        C_Int32 st = 0, cnt = (C_Int32)n;
        rv->ReadData(&st, &cnt, &val[0], svStrUTF8);
        rl->ReadData(&st, &cnt, &len[0], svInt64);
        C_Int64 sum = 0;
        bool ok = true;
        for (size_t i = 0; i < len.size() && ok; i++)
        {
            ok = len[i] >= 0;
            sum += len[i];
        }
        if (ok && sum == (C_Int64)fVarSel.Total())
        {
            C_Int64 start = 0;
            for (size_t i = 0; i < len.size(); i++)
            {
                fChromVal.push_back(val[i]);
                fChromStart.push_back(start);
                fChromLen.push_back(len[i]);
                start += len[i];
            }
            fChromLoaded = true;
            return;
        }
    }

    // otherwise run-length encode the chromosomes
    ScanArray<UTF8String>(chr, svStrUTF8, [&](size_t i, const UTF8String &s) {
        if (!fChromVal.empty() && fChromVal.back() == s)
            fChromLen.back()++;
        else {
            fChromVal.push_back(s);
            fChromStart.push_back((C_Int64)i);
            fChromLen.push_back(1);
        }
    });
    fChromLoaded = true;
}

void SeqFile::SelectChrom(const char *chrom, int64_t from, int64_t to,
    SelAction action)
{
    if (!chrom) throw ErrCoreArray("the chromosome is NULL");
    LoadChrom();
    CdAbstractArray *pos = VariantVar("position");
    const std::string want(chrom);
    std::vector<C_BOOL> set(fVarSel.Total(), 0);
    std::vector<C_Int64> buf;
    for (size_t r = 0; r < fChromVal.size(); r++)
    {
        if (fChromVal[r] != want) continue;
        const C_Int64 end = fChromStart[r] + fChromLen[r];
        for (C_Int64 st = fChromStart[r]; st < end; st += (C_Int64)SCAN_CHUNK)
        {
            C_Int32 s = (C_Int32)st;
            C_Int32 len = (C_Int32)std::min<C_Int64>(end - st,
                (C_Int64)SCAN_CHUNK);
            buf.resize((size_t)len);
            pos->ReadData(&s, &len, &buf[0], svInt64);
            for (C_Int32 i = 0; i < len; i++)
            {
                const C_Int64 p = buf[(size_t)i];
                if (p >= from && (to < 0 || p <= to))
                    set[(size_t)(st + i)] = 1;
            }
        }
    }
    fVarSel.Combine(set, action);
}

void SeqFile::PushSelection()
{
    fSampStack.push_back(fSampSel.Save());
    try {
        fVarStack.push_back(fVarSel.Save());
    } catch (...) {
        fSampStack.pop_back();
        throw;
    }
}

void SeqFile::PopSelection()
{
    if (fVarStack.empty())
        throw ErrCoreArray("no saved selection to restore");
    fSampSel.Restore(fSampStack.back());
    fVarSel.Restore(fVarStack.back());
    fSampStack.pop_back();
    fVarStack.pop_back();
}


// ---------------------------------------------------------------------------
// Reading

CdAbstractArray *SeqFile::GenoNode()
{
    CdAbstractArray *a = FindArray(Root(), "genotype/data");
    if (!a) throw ErrCoreArray("the file has no genotypes ('genotype/data')");
    return a;
}

CdAbstractArray *SeqFile::PhaseNode(size_t &elem)
{
    CdAbstractArray *a = FindArray(Root(), "phase/data");
    if (!a) throw ErrCoreArray("the file has no phases ('phase/data')");
    const int nd = a->DimCnt();
    if ((nd != 2 && nd != 3) ||
        a->GetDLen(0) != (C_Int32)fVarSel.Total() ||
        a->GetDLen(1) != (C_Int32)fSampSel.Total())
    {
        throw ErrCoreArray("%sinvalid dimension of 'phase/data'.", ERR_SEQ);
    }
    elem = (nd == 2) ? 1 : (size_t)a->GetDLen(2);
    if ((int64_t)elem != fPloidy - 1)
    {
        throw ErrCoreArray("%s'phase/data' has %d values per sample, but the "
            "ploidy is %d.", ERR_SEQ, (int)elem, fPloidy);
    }
    return a;
}

void SeqFile::ReadRows(CdAbstractArray *a, C_Int64 row, C_Int64 nrow,
    size_t elem, void *out, C_SVType sv)
{
    const size_t S = fSampSel.Total(), ns = fSampSel.Count();
    if (nrow <= 0 || ns == 0 || elem == 0) return;
    C_Int32 st, len;
    const C_BOOL *sel;
    fSampSel.FileRange(0, (int64_t)ns, st, len, sel);
    char *p = (char *)out;  // `sv` is one byte
    const size_t row_out = ns * elem;

    if ((size_t)len == ns)
    {
        // a range of samples
        if (ns == S)
        {
            CdIterator it = a->IterBegin();
            it += (SIZE64)(row * (C_Int64)(S * elem));
            it.ReadData(p, (ssize_t)(nrow * (C_Int64)row_out), sv);
        } else {
            for (C_Int64 r = 0; r < nrow; r++, p += row_out)
            {
                CdIterator it = a->IterBegin();
                it += (SIZE64)(((row + r) * (C_Int64)S + st) * (C_Int64)elem);
                it.ReadData(p, (ssize_t)row_out, sv);
            }
        }
        return;
    }

    // the selection of the cells of the samples [st, st+len)
    const size_t cells = (size_t)len * elem;
    if (fCellVer != fSampSel.Version() || fCellElem != elem ||
        fCellSel.size() != cells)
    {
        fCellSel.resize(cells);
        for (size_t i = 0; i < (size_t)len; i++)
            for (size_t e = 0; e < elem; e++) fCellSel[i * elem + e] = sel[i];
        fCellVer = fSampSel.Version();
        fCellElem = elem;
    }
    for (C_Int64 r = 0; r < nrow; r++, p += row_out)
    {
        CdIterator it = a->IterBegin();
        it += (SIZE64)(((row + r) * (C_Int64)S + st) * (C_Int64)elem);
        it.ReadDataEx(p, (ssize_t)cells, sv, &fCellSel[0]);
    }
}

void SeqFile::LoadGenoIndex()
{
    if (fGenoIdx.Loaded()) return;
    CdAbstractArray *geno = GenoNode();
    CdAbstractArray *idx = FindArray(Root(), "genotype/@data");
    if (!idx) throw ErrCoreArray("%sno 'genotype/@data' variable.", ERR_SEQ);
    fGenoIdx.Load(idx, "genotype/@data", "genotype/data",
        (int64_t)fVarSel.Total(), geno->GetDLen(0), true);
}

template<typename TOUT, typename EMIT>
void SeqFile::ScanGeno(int64_t start, int64_t count, TOUT *out, size_t elem,
    bool variant_major, EMIT emit)
{
    CdAbstractArray *geno = GenoNode();
    const size_t ns = fSampSel.Count(), P = (size_t)fPloidy;
    if (count <= 0 || ns == 0) return;
    LoadGenoIndex();

    const size_t cells = ns * P;   // the alleles of a variant
    const C_Int64 budget = std::max<C_Int64>(1, (C_Int64)(CHUNK_BYTES / cells));
    std::vector<C_UInt8> raw;      // [layer][sample][ploidy]
    std::vector<C_Int32> alleles(cells);
    std::vector<TOUT> tmp;         // [variant][sample][elem] of a chunk
    std::vector<C_Int64> row;      // per variant of a chunk: its first layer
    std::vector<int> nlayer;       //   and the number of its layers

    int64_t b = 0;
    while (b < count)
    {
        // a chunk [b, b1): variants consecutive in the file, whose layers
        // [off0, off0+span) fit in the budget (but at least one variant)
        const C_Int32 v0 = fVarSel.Index((size_t)(start + b));
        C_Int64 off0, val;
        fGenoIdx.Get((size_t)v0, off0, val);
        row.assign(1, 0);
        nlayer.assign(1, (int)(val & 0x0F));
        C_Int64 span = nlayer[0];
        int64_t b1 = b + 1;
        for (; b1 < count; b1++)
        {
            const C_Int32 v = fVarSel.Index((size_t)(start + b1));
            if (v != v0 + (C_Int32)(b1 - b)) break;
            C_Int64 off;
            fGenoIdx.Get((size_t)v, off, val);
            const int k = (int)(val & 0x0F);
            if (off + k - off0 > budget) break;
            row.push_back(off - off0);
            nlayer.push_back(k);
            span = off + k - off0;
        }

        raw.resize((size_t)span * cells);
        if (span > 0) ReadRows(geno, off0, span, P, &raw[0], svUInt8);
        TOUT *dst = out + (size_t)b * ns * elem;
        if (!variant_major)
        {
            tmp.resize((size_t)(b1 - b) * ns * elem);
            dst = &tmp[0];
        }
        for (int64_t i = 0; i < b1 - b; i++)
        {
            DecodeAlleles(raw.data() + (size_t)row[i] * cells, nlayer[i],
                cells, &alleles[0]);
            emit(&alleles[0], dst + (size_t)i * ns * elem, ns,
                v0 + (C_Int32)i);
        }
        if (!variant_major)
        {
            TransposeTo(&tmp[0], (size_t)(b1 - b), ns, elem,
                out + (size_t)b * elem, (size_t)count);
        }
        b = b1;
    }
}

void SeqFile::ReadGeno(int64_t start, int64_t count, void *out, C_SVType sv,
    bool variant_major)
{
    const size_t P = (size_t)fPloidy;
    switch (sv)
    {
    case svInt8:
        ScanGeno(start, count, (C_Int8 *)out, P, variant_major,
            GenoEmit<C_Int8>{ P, 127, "GDS_SV_INT8" });
        break;
    case svInt16:
        ScanGeno(start, count, (C_Int16 *)out, P, variant_major,
            GenoEmit<C_Int16>{ P, 32767, "GDS_SV_INT16" });
        break;
    case svInt32:
        ScanGeno(start, count, (C_Int32 *)out, P, variant_major,
            GenoEmit<C_Int32>{ P, std::numeric_limits<C_Int32>::max(),
            "GDS_SV_INT32" });
        break;
    default:
        throw ErrCoreArray("invalid output type (%d): genotypes are "
            "GDS_SV_INT8, GDS_SV_INT16 or GDS_SV_INT32", (int)sv);
    }
}

void SeqFile::ReadDosage(int64_t start, int64_t count, void *out, C_SVType sv,
    bool alt, bool variant_major)
{
    const size_t P = (size_t)fPloidy;
    if (!FindArray(Root(), "genotype/data"))
    {
        // no genotypes: the dosages in annotation/format/DS
        if (sv == svFloat32)
            ReadDosageDS(start, count, (C_Float32 *)out, alt, variant_major);
        else if (sv == svFloat64)
            ReadDosageDS(start, count, (C_Float64 *)out, alt, variant_major);
        else
        {
            throw ErrCoreArray("invalid output type (%d): the file has no "
                "genotypes, and the dosages in 'annotation/format/DS' are "
                "GDS_SV_FLOAT32 or GDS_SV_FLOAT64", (int)sv);
        }
        return;
    }
    switch (sv)
    {
    case svInt8:
        ScanGeno(start, count, (C_Int8 *)out, 1, variant_major,
            DosageEmit<C_Int8>{ P, alt, -1 });
        break;
    case svFloat32:
        ScanGeno(start, count, (C_Float32 *)out, 1, variant_major,
            DosageEmit<C_Float32>{ P, alt,
            std::numeric_limits<C_Float32>::quiet_NaN() });
        break;
    case svFloat64:
        ScanGeno(start, count, (C_Float64 *)out, 1, variant_major,
            DosageEmit<C_Float64>{ P, alt,
            std::numeric_limits<C_Float64>::quiet_NaN() });
        break;
    default:
        throw ErrCoreArray("invalid output type (%d): dosages are "
            "GDS_SV_INT8, GDS_SV_FLOAT32 or GDS_SV_FLOAT64", (int)sv);
    }
}

void SeqFile::ReadPhase(int64_t start, int64_t count, C_Int8 *out,
    bool variant_major)
{
    size_t elem;
    CdAbstractArray *a = PhaseNode(elem);
    const size_t ns = fSampSel.Count(), row_out = ns * elem;
    if (count <= 0 || row_out == 0) return;
    const int64_t budget = std::max<int64_t>(1,
        (int64_t)(CHUNK_BYTES / row_out));
    std::vector<C_Int8> tmp;
    int64_t b = 0;
    while (b < count)
    {
        // a chunk of variants consecutive in the file
        const C_Int32 v0 = fVarSel.Index((size_t)(start + b));
        int64_t b1 = b + 1;
        while (b1 < count && b1 - b < budget &&
            fVarSel.Index((size_t)(start + b1)) == v0 + (C_Int32)(b1 - b))
        {
            b1++;
        }
        C_Int8 *dst = out + (size_t)b * row_out;
        if (!variant_major)
        {
            tmp.resize((size_t)(b1 - b) * row_out);
            dst = &tmp[0];
        }
        ReadRows(a, v0, b1 - b, elem, dst, svInt8);
        if (!variant_major)
        {
            TransposeTo(&tmp[0], (size_t)(b1 - b), ns, elem,
                out + (size_t)b * elem, (size_t)count);
        }
        b = b1;
    }
}



// ---------------------------------------------------------------------------
// Annotation: INFO and FORMAT fields, derived variables, DS

template<typename F>
void SeqFile::ForRuns(RunIndex &idx, int64_t start, int64_t count,
    C_Int64 max_rows, F f)
{
    int64_t b = 0;
    while (b < count)
    {
        const C_Int32 v0 = fVarSel.Index((size_t)(start + b));
        C_Int64 off0, val;
        idx.Get((size_t)v0, off0, val);
        C_Int64 nrow = val;
        int64_t b1 = b + 1;
        for (; b1 < count; b1++)
        {
            const C_Int32 v = fVarSel.Index((size_t)(start + b1));
            if (v != v0 + (C_Int32)(b1 - b)) break;
            C_Int64 off;
            idx.Get((size_t)v, off, val);
            if (off + val - off0 > max_rows) break;
            nrow = off + val - off0;
        }
        f(b, b1 - b, off0, nrow);
        b = b1;
    }
}

SeqFile::Field SeqFile::InfoField(const char *name)
{
    if (!name || !*name) throw ErrCoreArray("the field name is empty");
    std::string path(name);
    if (path.compare(0, 11, "annotation/") != 0)
        path = "annotation/info/" + path;
    Field f;
    f.Data = FindArray(Root(), path.c_str());
    if (!f.Data) throw ErrCoreArray("no INFO field '%s'", path.c_str());
    const int nd = f.Data->DimCnt();
    if (nd != 1 && nd != 2)
        throw ErrCoreArray("%sinvalid dimension of '%s'.", ERR_SEQ, path.c_str());
    f.Width = (nd == 2) ? (size_t)f.Data->GetDLen(1) : 1;
    f.Format = false;

    RunIndex &idx = fFieldIdx[path];
    if (!idx.Loaded())
    {
        // the index, annotation/info/@NAME, if any
        const size_t k = path.rfind('/');
        const std::string ip = path.substr(0, k + 1) + "@" + path.substr(k + 1);
        CdAbstractArray *a = FindArray(Root(), ip.c_str());
        if (a)
        {
            idx.Load(a, ip, path, (int64_t)fVarSel.Total(),
                f.Data->GetDLen(0), false);
        } else {
            if (f.Data->GetDLen(0) != (C_Int32)fVarSel.Total())
            {
                throw ErrCoreArray("%sinvalid dimension of '%s'.", ERR_SEQ,
                    path.c_str());
            }
            idx.LoadOnes((int64_t)fVarSel.Total());
        }
    }
    f.Index = &idx;
    return f;
}

SeqFile::Field SeqFile::FormatField(const char *name)
{
    if (!name || !*name) throw ErrCoreArray("the field name is empty");
    std::string path(name);
    if (path.compare(0, 11, "annotation/") != 0)
        path = "annotation/format/" + path;
    const std::string dp = path + "/data";
    Field f;
    f.Data = FindArray(Root(), dp.c_str());
    if (!f.Data) throw ErrCoreArray("no FORMAT field '%s'", path.c_str());
    if (f.Data->DimCnt() != 2 ||
        f.Data->GetDLen(1) != (C_Int32)fSampSel.Total())
    {
        throw ErrCoreArray("%sinvalid dimension of '%s'.", ERR_SEQ, dp.c_str());
    }
    f.Width = 1;
    f.Format = true;

    RunIndex &idx = fFieldIdx[dp];
    if (!idx.Loaded())
    {
        const std::string ip = path + "/@data";
        CdAbstractArray *a = FindArray(Root(), ip.c_str());
        if (a)
        {
            idx.Load(a, ip, dp, (int64_t)fVarSel.Total(),
                f.Data->GetDLen(0), false);
        } else {
            if (f.Data->GetDLen(0) != (C_Int32)fVarSel.Total())
            {
                throw ErrCoreArray("%sinvalid dimension of '%s'.", ERR_SEQ,
                    dp.c_str());
            }
            idx.LoadOnes((int64_t)fVarSel.Total());
        }
    }
    f.Index = &idx;
    return f;
}

int64_t SeqFile::FieldCount(Field &f, int64_t start, int64_t count,
    int32_t *per_variant)
{
    int64_t total = 0;
    for (int64_t i = 0; i < count; i++)
    {
        C_Int64 off, val;
        f.Index->Get((size_t)fVarSel.Index((size_t)(start + i)), off, val);
        const int64_t n = val * (int64_t)f.Width;
        if (per_variant) per_variant[i] = (int32_t)n;
        total += n;
    }
    return total;
}

void SeqFile::ReadFormatRows(CdAbstractArray *a, C_Int64 row, C_Int64 nrow,
    void *out, C_SVType sv)
{
    const size_t S = fSampSel.Total(), ns = fSampSel.Count();
    if (nrow <= 0 || ns == 0) return;
    C_Int32 st[2] = { (C_Int32)row, 0 }, cnt[2] = { (C_Int32)nrow, (C_Int32)S };
    if (ns == S)
    {
        a->ReadData(st, cnt, out, sv);
        return;
    }
    const C_BOOL *ssel;
    fSampSel.FileRange(0, (int64_t)ns, st[1], cnt[1], ssel);
    if ((size_t)cnt[1] == ns)
    {
        a->ReadData(st, cnt, out, sv);  // a range of samples
        return;
    }
    if (fOnes.size() < (size_t)nrow) fOnes.resize((size_t)nrow, 1);
    const C_BOOL *sel[2] = { &fOnes[0], ssel };
    a->ReadDataEx(st, cnt, sel, out, sv);
}

void SeqFile::ReadField(Field &f, int64_t start, int64_t count, void *out,
    C_SVType sv)
{
    const size_t esize = SVSize(sv);
    const size_t per_row = f.Format ? fSampSel.Count() : f.Width;
    char *p = (char *)out;
    ForRuns(*f.Index, start, count, std::numeric_limits<C_Int64>::max(),
        [&](int64_t, int64_t, C_Int64 row, C_Int64 nrow) {
            if (nrow <= 0) return;
            if (f.Format)
                ReadFormatRows(f.Data, row, nrow, p, sv);
            else if (f.Data->DimCnt() == 1)
            {
                C_Int32 st = (C_Int32)row, cnt = (C_Int32)nrow;
                f.Data->ReadData(&st, &cnt, p, sv);
            } else {
                C_Int32 st[2] = { (C_Int32)row, 0 };
                C_Int32 cnt[2] = { (C_Int32)nrow, (C_Int32)f.Width };
                f.Data->ReadData(st, cnt, p, sv);
            }
            p += (size_t)nrow * per_row * esize;
        });
}

bool SeqFile::ReadDerived(const char *name, int64_t start, int64_t count,
    std::vector<UTF8String> &out)
{
    static const char *const names[] = { "$ref", "$alt", "$num_allele",
        "$chrom_pos", "$chrom_pos_allele" };
    int k = -1;
    for (int i = 0; i < 5; i++)
        if (name && std::strcmp(name, names[i]) == 0) k = i;
    if (k < 0) return false;

    fVarSel.CheckRange(start, count, "variants");
    out.assign((size_t)count, UTF8String());
    if (count <= 0) return true;
    std::vector<UTF8String> allele((size_t)count), chrom;
    std::vector<C_Int64> pos;
    if (k != 3)
    {
        ReadSelected(VariantVar("allele"), fVarSel, start, count, &allele[0],
            svStrUTF8);
    }
    if (k >= 3)
    {
        chrom.resize((size_t)count);
        pos.resize((size_t)count);
        ReadSelected(VariantVar("chromosome"), fVarSel, start, count,
            &chrom[0], svStrUTF8);
        ReadSelected(VariantVar("position"), fVarSel, start, count, &pos[0],
            svInt64);
    }
    for (size_t i = 0; i < (size_t)count; i++)
    {
        const UTF8String &a = allele[i];
        const size_t comma = a.find(',');
        switch (k)
        {
        case 0:  // the reference allele: before the first comma
            out[i] = a.substr(0, comma);
            break;
        case 1:  // the other alleles: after the first comma
            out[i] = (comma == UTF8String::npos) ? UTF8String() :
                a.substr(comma + 1);
            break;
        case 2:  // the number of alleles
            {
                size_t n = a.empty() ? 0 : 1;
                for (size_t j = 0; j < a.size(); j++) if (a[j] == ',') n++;
                out[i] = std::to_string(n);
                break;
            }
        default:  // chromosome:position, then _alleles
            out[i] = chrom[i] + ":" + std::to_string(pos[i]);
            if (k == 4)
            {
                UTF8String s = a;
                std::replace(s.begin(), s.end(), ',', '_');
                out[i] += "_" + s;
            }
        }
    }
    return true;
}

template<typename TOUT>
void SeqFile::ReadDosageDS(int64_t start, int64_t count, TOUT *out, bool alt,
    bool variant_major)
{
    if (!FindArray(Root(), "annotation/format/DS/data"))
    {
        throw ErrCoreArray("the file has no genotypes ('genotype/data') and "
            "no dosages ('annotation/format/DS')");
    }
    Field f = FormatField("DS");
    const size_t ns = fSampSel.Count();
    if (count <= 0 || ns == 0) return;
    const TOUT NaN = std::numeric_limits<TOUT>::quiet_NaN();
    const C_Int64 max_rows = std::max<C_Int64>(1,
        (C_Int64)(CHUNK_BYTES / (ns * sizeof(double))));
    std::vector<double> rows;   // [row][sample]
    std::vector<TOUT> tmp;      // [variant][sample] of a run
    ForRuns(*f.Index, start, count, max_rows,
        [&](int64_t b, int64_t n, C_Int64 row, C_Int64 nrow) {
            rows.resize((size_t)nrow * ns);
            if (nrow > 0) ReadFormatRows(f.Data, row, nrow, &rows[0], svFloat64);
            TOUT *dst = out + (size_t)b * ns;
            if (!variant_major)
            {
                tmp.resize((size_t)n * ns);
                dst = &tmp[0];
            }
            size_t r = 0;   // the first row of the variant
            for (int64_t i = 0; i < n; i++)
            {
                C_Int64 off, m;
                f.Index->Get((size_t)fVarSel.Index((size_t)(start + b + i)),
                    off, m);
                r = (size_t)(off - row);
                for (size_t s = 0; s < ns; s++)
                {
                    // the dosage of the other alleles: the sum of the DS
                    // values (one per alternative allele)
                    double sum = (m > 0) ? 0 : NAN;
                    for (C_Int64 j = 0; j < m; j++)
                        sum += rows[(r + (size_t)j) * ns + s];
                    dst[(size_t)i * ns + s] = (sum == sum) ?
                        (TOUT)(alt ? sum : fPloidy - sum) : NaN;
                }
            }
            if (!variant_major)
            {
                TransposeTo(&tmp[0], (size_t)n, ns, 1, out + (size_t)b,
                    (size_t)count);
            }
        });
}



// ---------------------------------------------------------------------------
// Summary statistics

template<typename F>
void SeqFile::ScanDS(int64_t start, int64_t count, F f)
{
    if (!FindArray(Root(), "annotation/format/DS/data"))
    {
        throw ErrCoreArray("the file has no genotypes ('genotype/data') and "
            "no dosages ('annotation/format/DS')");
    }
    Field fd = FormatField("DS");
    const size_t ns = fSampSel.Count();
    const C_Int64 max_rows = std::max<C_Int64>(1,
        (C_Int64)(CHUNK_BYTES / (std::max<size_t>(ns, 1) * sizeof(double))));
    std::vector<double> rows;   // [row][sample]
    ForRuns(*fd.Index, start, count, max_rows,
        [&](int64_t b, int64_t n, C_Int64 row, C_Int64 nrow) {
            rows.resize((size_t)nrow * ns);
            if (nrow > 0) ReadFormatRows(fd.Data, row, nrow, rows.data(),
                svFloat64);
            for (int64_t i = 0; i < n; i++)
            {
                C_Int64 off, m;
                fd.Index->Get((size_t)fVarSel.Index((size_t)(start + b + i)),
                    off, m);
                f(b + i, rows.data() + (size_t)(off - row) * ns, m);
            }
        });
}

void SeqFile::VariantStats(double *ref_freq, double *maf, double *missing)
{
    const int64_t nv = (int64_t)fVarSel.Count();
    const size_t ns = fSampSel.Count();
    const double NaN = std::numeric_limits<double>::quiet_NaN();
    // (with no sample, the values stay NaN)
    for (int64_t i = 0; i < nv; i++)
    {
        if (ref_freq) ref_freq[i] = NaN;
        if (maf) maf[i] = NaN;
        if (missing) missing[i] = NaN;
    }
    if (nv <= 0) return;

    // store a frequency and a missing rate
    auto put = [&](int64_t i, double p, double miss) {
        if (ref_freq) ref_freq[i] = p;
        if (maf) maf[i] = (p > 0.5) ? 1 - p : p;
        if (missing) missing[i] = miss;
    };
    if (FindArray(Root(), "genotype/data"))
    {
        // the alleles that are the reference allele, among those not missing
        const size_t cells = ns * (size_t)fPloidy;
        int64_t i = 0;
        C_Int8 none;
        ScanGeno(0, nv, &none, 0, true,
            [&](const C_Int32 *a, C_Int8 *, size_t, C_Int32) {
                size_t n0 = 0, nmiss = 0;
                for (size_t c = 0; c < cells; c++)
                {
                    if (a[c] < 0) nmiss++;
                    else if (a[c] == 0) n0++;
                }
                const size_t n = cells - nmiss;
                put(i++, (n > 0) ? (double)n0 / n : NaN,
                    (cells > 0) ? (double)nmiss / cells : NaN);
            });
    } else {
        // from DS: 1 - (mean of the DS values not missing) x m / ploidy
        ScanDS(0, nv, [&](int64_t i, const double *ds, C_Int64 m) {
            const size_t n = (size_t)m * ns;
            size_t num = 0;
            double sum = 0;
            for (size_t k = 0; k < n; k++)
                if (std::isfinite(ds[k])) { sum += ds[k]; num++; }
            put(i, (num > 0) ? 1 - sum * (double)m / ((double)num * fPloidy) :
                NaN, (n > 0) ? (double)(n - num) / n : NaN);
        });
    }
}

void SeqFile::SampleMissing(double *missing)
{
    const int64_t nv = (int64_t)fVarSel.Count();
    const size_t ns = fSampSel.Count();
    std::vector<C_Int64> cnt(ns, 0);
    double denom = (double)nv;
    if (ns > 0 && nv > 0)
    {
        if (FindArray(Root(), "genotype/data"))
        {
            // the missing alleles of the sample
            const size_t P = (size_t)fPloidy;
            C_Int8 none;
            ScanGeno(0, nv, &none, 0, true,
                [&](const C_Int32 *a, C_Int8 *, size_t, C_Int32) {
                    for (size_t s = 0; s < ns; s++, a += P)
                        for (size_t j = 0; j < P; j++)
                            if (a[j] < 0) cnt[s]++;
                });
            denom *= (double)P;
        } else {
            // the variants where a DS value of the sample is missing
            ScanDS(0, nv, [&](int64_t, const double *ds, C_Int64 m) {
                for (size_t s = 0; s < ns; s++)
                {
                    bool miss = false;
                    for (C_Int64 j = 0; j < m && !miss; j++)
                        miss = !std::isfinite(ds[(size_t)j * ns + s]);
                    if (miss) cnt[s]++;
                }
            });
        }
    }
    for (size_t s = 0; s < ns; s++)
        missing[s] = (nv > 0) ? (double)cnt[s] / denom :
            std::numeric_limits<double>::quiet_NaN();
}


// ---------------------------------------------------------------------------
// Reading by sample, from the data stored by sample (~data)

CdAbstractArray *SeqFile::BySampleNode(const char *path, C_Int64 nrow,
    size_t elem)
{
    CdAbstractArray *t = ArrayOrNull(Root(), path);
    if (!t)
    {
        throw ErrCoreArray("reading by sample needs '%s', the data stored "
            "by sample, which the file does not have: it is written by "
            "seqOptimize(..., target=\"by.sample\") in SeqArray", path);
    }
    const int nd = t->DimCnt();
    if (!((nd == 2 && elem == 1) ||
          (nd == 3 && (size_t)t->GetDLen(2) == elem)) ||
        t->GetDLen(0) != (C_Int32)fSampSel.Total() || t->GetDLen(1) != nrow)
    {
        throw ErrCoreArray("%sinvalid dimension of '%s'.", ERR_SEQ, path);
    }
    return t;
}

void SeqFile::LoadRowSel(RowSel &r, RunIndex &idx, size_t elem, bool geno)
{
    if (r.Valid && r.VarVer == fVarSel.Version()) return;
    const size_t nv = fVarSel.Count();
    r.Valid = false;
    r.K.resize(nv);
    r.R0 = r.Span = r.NSel = 0;
    C_Int64 off, val;
    if (nv > 0)
    {
        idx.Get((size_t)fVarSel.Index(nv - 1), off, val);
        const C_Int64 end = off + (geno ? (val & 0x0F) : val);
        idx.Get((size_t)fVarSel.Index(0), off, val);
        r.R0 = off;
        r.Span = end - off;
    }
    r.Cell.assign((size_t)r.Span * elem, 0);
    for (size_t i = 0; i < nv; i++)
    {
        idx.Get((size_t)fVarSel.Index(i), off, val);
        const C_Int64 k = geno ? (val & 0x0F) : val;
        r.K[i] = (C_Int32)k;
        r.NSel += k;
        std::memset(&r.Cell[(size_t)(off - r.R0) * elem], 1, (size_t)k * elem);
    }
    r.VarVer = fVarSel.Version();
    r.Valid = true;
}

void SeqFile::ReadSampleRows(CdAbstractArray *t, const RowSel &r, size_t elem,
    C_Int64 s, void *buf, C_SVType sv)
{
    if (r.NSel <= 0) return;
    const bool all = (r.NSel == r.Span);   // no row to skip
    if (t->DimCnt() == 3)
    {
        // [sample][row][elem]: the rows of a sample are contiguous
        CdIterator it = t->IterBegin();
        it += (SIZE64)((s * t->GetDLen(1) + r.R0) * (C_Int64)elem);
        if (all)
            it.ReadData(buf, (ssize_t)(r.Span * (C_Int64)elem), sv);
        else
            it.ReadDataEx(buf, (ssize_t)(r.Span * (C_Int64)elem), sv,
                r.Cell.data());
    } else {
        C_Int32 st[2] = { (C_Int32)s, (C_Int32)r.R0 };
        C_Int32 cnt[2] = { 1, (C_Int32)r.Span };
        if (all)
            t->ReadData(st, cnt, buf, sv);
        else {
            const C_BOOL one = 1;
            const C_BOOL *sel[2] = { &one, r.Cell.data() };
            t->ReadDataEx(st, cnt, sel, buf, sv);
        }
    }
}

template<typename TOUT, typename ROW>
void SeqFile::BySample(int64_t start, int64_t count, TOUT *out, size_t elem,
    bool sample_major, ROW row)
{
    const size_t nv = fVarSel.Count(), len = nv * elem;  // per sample
    if (count <= 0 || len == 0) return;
    std::vector<TOUT> tmp;   // [sample][variant][elem] of a chunk
    const int64_t budget = sample_major ? count :
        std::max<int64_t>(1, (int64_t)(CHUNK_BYTES / (len * sizeof(TOUT))));
    for (int64_t b = 0; b < count; )
    {
        const int64_t b1 = std::min(count, b + budget);
        TOUT *base = out + (size_t)b * len;
        if (!sample_major)
        {
            tmp.resize((size_t)(b1 - b) * len);
            base = tmp.data();
        }
        for (int64_t i = b; i < b1; i++)
        {
            row((C_Int64)fSampSel.Index((size_t)(start + i)),
                base + (size_t)(i - b) * len);
        }
        if (!sample_major)
        {
            TransposeTo(tmp.data(), (size_t)(b1 - b), nv, elem,
                out + (size_t)b * elem, (size_t)count);
        }
        b = b1;
    }
}

template<typename TOUT, typename EMIT>
void SeqFile::GenoBySample(CdAbstractArray *t, int64_t start, int64_t count,
    TOUT *out, size_t elem, bool sample_major, EMIT emit)
{
    const size_t nv = fVarSel.Count(), P = (size_t)fPloidy;
    LoadRowSel(fGenoRows, fGenoIdx, P, true);
    const RowSel &r = fGenoRows;
    const size_t VB = 4096;   // the variants decoded at a time
    std::vector<C_UInt8> raw((size_t)r.NSel * P);   // the layers of a sample
    std::vector<C_Int32> alleles(std::min(nv, VB) * P);
    BySample(start, count, out, elem, sample_major,
        [&](C_Int64 s, TOUT *dst) {
            ReadSampleRows(t, r, P, s, raw.data(), svUInt8);
            const C_UInt8 *p = raw.data();
            for (size_t v0 = 0; v0 < nv; v0 += VB)
            {
                const size_t v1 = std::min(nv, v0 + VB);
                for (size_t v = v0; v < v1; v++)
                {
                    DecodeAlleles(p, r.K[v], P, &alleles[(v - v0) * P]);
                    p += (size_t)r.K[v] * P;
                }
                emit(alleles.data(), dst + v0 * elem, v1 - v0, -1);
            }
        });
}

void SeqFile::ReadGenoBySample(int64_t start, int64_t count, void *out,
    C_SVType sv, bool sample_major)
{
    CdAbstractArray *g = GenoNode();
    LoadGenoIndex();
    const size_t P = (size_t)fPloidy;
    CdAbstractArray *t = BySampleNode("genotype/~data", g->GetDLen(0), P);
    switch (sv)
    {
    case svInt8:
        GenoBySample(t, start, count, (C_Int8 *)out, P, sample_major,
            GenoEmit<C_Int8>{ P, 127, "GDS_SV_INT8" });
        break;
    case svInt16:
        GenoBySample(t, start, count, (C_Int16 *)out, P, sample_major,
            GenoEmit<C_Int16>{ P, 32767, "GDS_SV_INT16" });
        break;
    case svInt32:
        GenoBySample(t, start, count, (C_Int32 *)out, P, sample_major,
            GenoEmit<C_Int32>{ P, std::numeric_limits<C_Int32>::max(),
            "GDS_SV_INT32" });
        break;
    default:
        throw ErrCoreArray("invalid output type (%d): genotypes are "
            "GDS_SV_INT8, GDS_SV_INT16 or GDS_SV_INT32", (int)sv);
    }
}

template<typename TOUT>
void SeqFile::DosageDSBySample(int64_t start, int64_t count, TOUT *out,
    bool alt, bool sample_major)
{
    if (!FindArray(Root(), "annotation/format/DS/data"))
    {
        throw ErrCoreArray("the file has no genotypes ('genotype/data') and "
            "no dosages ('annotation/format/DS')");
    }
    Field fd = FormatField("DS");
    CdAbstractArray *t = BySampleNode("annotation/format/DS/~data",
        fd.Data->GetDLen(0), 1);
    LoadRowSel(fDSRows, *fd.Index, 1, false);
    const RowSel &r = fDSRows;
    const size_t nv = fVarSel.Count();
    const TOUT NaN = std::numeric_limits<TOUT>::quiet_NaN();
    std::vector<double> ds((size_t)r.NSel);   // the DS values of a sample
    BySample(start, count, out, 1, sample_major,
        [&](C_Int64 s, TOUT *dst) {
            ReadSampleRows(t, r, 1, s, ds.data(), svFloat64);
            const double *p = ds.data();
            for (size_t i = 0; i < nv; i++)
            {
                // the dosage of the other alleles: the sum of the DS values
                const C_Int32 m = r.K[i];
                double sum = (m > 0) ? 0 : NAN;
                for (C_Int32 j = 0; j < m; j++) sum += p[j];
                p += m;
                dst[i] = (sum == sum) ? (TOUT)(alt ? sum : fPloidy - sum) : NaN;
            }
        });
}

void SeqFile::ReadDosageBySample(int64_t start, int64_t count, void *out,
    C_SVType sv, bool alt, bool sample_major)
{
    const size_t P = (size_t)fPloidy;
    CdAbstractArray *g = FindArray(Root(), "genotype/data");
    if (!g)
    {
        // no genotypes: the dosages in annotation/format/DS
        if (sv == svFloat32)
            DosageDSBySample(start, count, (C_Float32 *)out, alt, sample_major);
        else if (sv == svFloat64)
            DosageDSBySample(start, count, (C_Float64 *)out, alt, sample_major);
        else
        {
            throw ErrCoreArray("invalid output type (%d): the file has no "
                "genotypes, and the dosages in 'annotation/format/DS' are "
                "GDS_SV_FLOAT32 or GDS_SV_FLOAT64", (int)sv);
        }
        return;
    }
    LoadGenoIndex();
    CdAbstractArray *t = BySampleNode("genotype/~data", g->GetDLen(0), P);
    switch (sv)
    {
    case svInt8:
        GenoBySample(t, start, count, (C_Int8 *)out, 1, sample_major,
            DosageEmit<C_Int8>{ P, alt, -1 });
        break;
    case svFloat32:
        GenoBySample(t, start, count, (C_Float32 *)out, 1, sample_major,
            DosageEmit<C_Float32>{ P, alt,
            std::numeric_limits<C_Float32>::quiet_NaN() });
        break;
    case svFloat64:
        GenoBySample(t, start, count, (C_Float64 *)out, 1, sample_major,
            DosageEmit<C_Float64>{ P, alt,
            std::numeric_limits<C_Float64>::quiet_NaN() });
        break;
    default:
        throw ErrCoreArray("invalid output type (%d): dosages are "
            "GDS_SV_INT8, GDS_SV_FLOAT32 or GDS_SV_FLOAT64", (int)sv);
    }
}

void SeqFile::ReadPhaseBySample(int64_t start, int64_t count, C_Int8 *out,
    bool sample_major)
{
    size_t elem;
    PhaseNode(elem);
    CdAbstractArray *t = BySampleNode("phase/~data",
        (C_Int64)fVarSel.Total(), elem);
    if (!fPhaseIdx.Loaded()) fPhaseIdx.LoadOnes((int64_t)fVarSel.Total());
    LoadRowSel(fPhaseRows, fPhaseIdx, elem, false);
    BySample(start, count, out, elem, sample_major,
        [&](C_Int64 s, C_Int8 *dst) {
            ReadSampleRows(t, fPhaseRows, elem, s, dst, svInt8);
        });
}

} /* namespace CoreArrayGenetics */
