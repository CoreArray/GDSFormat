/*
 * selection.cpp -- the selection of samples or variants in a genetics file.
 *
 * Part of libCoreArray. LGPL-3.
 */
#include "selection.h"

using namespace CoreArray;

namespace CoreArrayGenetics {

SelAction ToSelAction(int action)
{
    switch (action)
    {
        case SEL_SET: case SEL_INTERSECT: case SEL_UNION:
            return (SelAction)action;
        default:
            throw ErrCoreArray("invalid selection action (%d)", action);
    }
}

void Selection::Reset(size_t total)
{
    fTotal = total;
    fVersion++;
    fMask.assign(total, 1);
    fIndex.resize(total);
    for (size_t i = 0; i < total; i++) fIndex[i] = (C_Int32)i;
}

void Selection::Combine(const std::vector<C_BOOL> &set, SelAction action)
{
    if (set.size() != fTotal)
        throw ErrCoreArray("internal error: the set has a wrong length");
    switch (action)
    {
        case SEL_SET:
            for (size_t i = 0; i < fTotal; i++) fMask[i] = set[i] ? 1 : 0;
            break;
        case SEL_INTERSECT:
            for (size_t i = 0; i < fTotal; i++)
                fMask[i] = (fMask[i] && set[i]) ? 1 : 0;
            break;
        case SEL_UNION:
            for (size_t i = 0; i < fTotal; i++)
                fMask[i] = (fMask[i] || set[i]) ? 1 : 0;
            break;
    }
    fVersion++;
    fIndex.clear();
    for (size_t i = 0; i < fTotal; i++)
        if (fMask[i]) fIndex.push_back((C_Int32)i);
}

std::vector<C_BOOL> Selection::FromIndex(const int64_t *idx, int64_t n) const
{
    if (n < 0) throw ErrCoreArray("the number of indices is negative");
    if (n > 0 && !idx) throw ErrCoreArray("the indices are NULL");
    std::vector<C_BOOL> set(fTotal, 0);
    for (int64_t i = 0; i < n; i++)
    {
        int64_t k = idx[i];
        if (k < 0 || k >= (int64_t)fTotal)
        {
            throw ErrCoreArray("index %lld is out of range [0, %lld)",
                (long long)k, (long long)fTotal);
        }
        set[(size_t)k] = 1;
    }
    return set;
}

std::vector<C_BOOL> Selection::FromMask(const uint8_t *mask, int64_t n) const
{
    if (n != (int64_t)fTotal)
    {
        throw ErrCoreArray("the mask has %lld elements, but should have %lld",
            (long long)n, (long long)fTotal);
    }
    if (n > 0 && !mask) throw ErrCoreArray("the mask is NULL");
    std::vector<C_BOOL> set(fTotal);
    for (size_t i = 0; i < fTotal; i++) set[i] = mask[i] ? 1 : 0;
    return set;
}

void Selection::CheckRange(int64_t start, int64_t count, const char *what) const
{
    if (start < 0 || count < 0 || start > (int64_t)Count() ||
        count > (int64_t)Count() - start)
    {
        throw ErrCoreArray(
            "[start, start+count) = [%lld, %lld) is out of the %lld selected %s",
            (long long)start, (long long)(start + count),
            (long long)Count(), what);
    }
}

void Selection::FileRange(int64_t start, int64_t count, C_Int32 &file_start,
    C_Int32 &file_len, const C_BOOL *&sel) const
{
    file_start = fIndex[(size_t)start];
    file_len = fIndex[(size_t)(start + count - 1)] - file_start + 1;
    sel = &fMask[(size_t)file_start];
}

std::vector<C_UInt8> Selection::Save() const
{
    std::vector<C_UInt8> bits((fTotal + 7) / 8, 0);
    for (size_t i = 0; i < fTotal; i++)
        if (fMask[i]) bits[i >> 3] |= (C_UInt8)(1u << (i & 7));
    return bits;
}

void Selection::Restore(const std::vector<C_UInt8> &bits)
{
    if (bits.size() != (fTotal + 7) / 8)
        throw ErrCoreArray("internal error: the saved selection has a wrong length");
    std::vector<C_BOOL> set(fTotal);
    for (size_t i = 0; i < fTotal; i++)
        set[i] = (bits[i >> 3] >> (i & 7)) & 1;
    Combine(set, SEL_SET);
}

} /* namespace CoreArrayGenetics */
