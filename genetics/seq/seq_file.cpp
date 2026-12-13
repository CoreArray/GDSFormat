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

/* Writes the allele indices of a variant as T; throws if one does not fit. */
template<typename T>
struct GenoEmit
{
    size_t Cells;
    C_Int32 Max;
    const char *Type;
    void operator()(const C_Int32 *a, T *dst, C_Int32 var) const
    {
        for (size_t c = 0; c < Cells; c++)
        {
            if (a[c] > Max)
            {
                throw ErrCoreArray("the variant at index %d has the allele "
                    "index %d, which does not fit in %s: read the genotypes "
                    "as a wider type", (int)var, (int)a[c], Type);
            }
            dst[c] = (T)a[c];
        }
    }
};

/* Writes the dosages of a variant: the number of reference alleles (or of
 * the other alleles if Alt) per sample, `Missing` if an allele is missing. */
template<typename T>
struct DosageEmit
{
    size_t NSamp, Ploidy;
    bool Alt;
    T Missing;
    void operator()(const C_Int32 *a, T *dst, C_Int32) const
    {
        for (size_t s = 0; s < NSamp; s++, a += Ploidy)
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

/* The array at `path`, or NULL if there is none or it is not an array. */
CdAbstractArray *ArrayOrNull(CdGDSFolder &root, const char *path)
{
    return dynamic_cast<CdAbstractArray *>(root.PathEx(UTF8String(path)));
}

} /* anonymous namespace */


// ---------------------------------------------------------------------------
// GenoIndex

void GenoIndex::Load(CdAbstractArray *index, int64_t nvar, int64_t nlayer)
{
    if (Length1D(index) != nvar)
    {
        throw ErrCoreArray("%sinvalid dimension of 'genotype/@data'.",
            ERR_SEQ);
    }
    fValues.clear();
    fLengths.clear();
    C_Int64 total = 0;
    ScanArray<C_UInt16>(index, svUInt16, [&](size_t, C_UInt16 v) {
        total += v;
        if (!fValues.empty() && fValues.back() == v &&
            fLengths.back() < 0xFFFFFFFFu)
        {
            fLengths.back()++;
        } else {
            fValues.push_back(v);
            fLengths.push_back(1);
        }
    });
    if (total > nlayer)
    {
        throw ErrCoreArray("%s'genotype/@data' needs %lld layers, but "
            "'genotype/data' has %lld.", ERR_SEQ, (long long)total,
            (long long)nlayer);
    }
    fTotal = (size_t)nvar;
    fPos = fRun = fRunOff = 0;
    fSum = 0;
    fLoaded = true;
}

void GenoIndex::Get(size_t var, C_Int64 &offset, C_Int64 &value)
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

template<typename TOUT, typename EMIT>
void SeqFile::ScanGeno(int64_t start, int64_t count, TOUT *out, size_t elem,
    bool variant_major, EMIT emit)
{
    CdAbstractArray *geno = GenoNode();
    const size_t ns = fSampSel.Count(), P = (size_t)fPloidy;
    if (count <= 0 || ns == 0) return;
    if (!fGenoIdx.Loaded())
    {
        CdAbstractArray *idx = FindArray(Root(), "genotype/@data");
        if (!idx) throw ErrCoreArray("%sno 'genotype/@data' variable.", ERR_SEQ);
        fGenoIdx.Load(idx, (int64_t)fVarSel.Total(), geno->GetDLen(0));
    }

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
            emit(&alleles[0], dst + (size_t)i * ns * elem,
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
    const size_t P = (size_t)fPloidy, cells = fSampSel.Count() * P;
    switch (sv)
    {
    case svInt8:
        ScanGeno(start, count, (C_Int8 *)out, P, variant_major,
            GenoEmit<C_Int8>{ cells, 127, "GDS_SV_INT8" });
        break;
    case svInt16:
        ScanGeno(start, count, (C_Int16 *)out, P, variant_major,
            GenoEmit<C_Int16>{ cells, 32767, "GDS_SV_INT16" });
        break;
    case svInt32:
        ScanGeno(start, count, (C_Int32 *)out, P, variant_major,
            GenoEmit<C_Int32>{ cells, std::numeric_limits<C_Int32>::max(),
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
    const size_t ns = fSampSel.Count(), P = (size_t)fPloidy;
    switch (sv)
    {
    case svInt8:
        ScanGeno(start, count, (C_Int8 *)out, 1, variant_major,
            DosageEmit<C_Int8>{ ns, P, alt, -1 });
        break;
    case svFloat32:
        ScanGeno(start, count, (C_Float32 *)out, 1, variant_major,
            DosageEmit<C_Float32>{ ns, P, alt,
            std::numeric_limits<C_Float32>::quiet_NaN() });
        break;
    case svFloat64:
        ScanGeno(start, count, (C_Float64 *)out, 1, variant_major,
            DosageEmit<C_Float64>{ ns, P, alt,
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

} /* namespace CoreArrayGenetics */
