/*
 * selection.h -- the selection of samples or variants in a genetics file.
 *
 * Internal to the library. Part of libCoreArray. LGPL-3.
 */
#ifndef COREARRAY_GENETICS_SELECTION_H_
#define COREARRAY_GENETICS_SELECTION_H_

#include <CoreArray/CoreArray.h>

#include <cstdint>
#include <vector>

namespace CoreArrayGenetics {


/* How a new set is combined with the current selection. The values are those
 * of gds_snp_sel_t and gds_seq_sel_t. */
enum SelAction { SEL_SET = 0, SEL_INTERSECT = 1, SEL_UNION = 2 };

/* Throws if `action` is not a SelAction. */
SelAction ToSelAction(int action);

/* A subset of the elements [0, total) of one dimension, kept as a mask (one
 * C_BOOL per element, as CdAbstractArray::ReadDataEx() takes it) and as the
 * sorted indices of the selected elements. */
class Selection
{
public:
    Selection(): fTotal(0), fVersion(0) {}

    /* Select all of `total` elements. */
    void Reset(size_t total);

    size_t Total() const { return fTotal; }
    size_t Count() const { return fIndex.size(); }
    const C_BOOL *Mask() const { return fMask.empty() ? NULL : &fMask[0]; }
    /* The index in the file of the i-th selected element. */
    C_Int32 Index(size_t i) const { return fIndex[i]; }
    /* Changes whenever the selection changes, to invalidate caches. */
    unsigned Version() const { return fVersion; }

    /* Combine a set of elements (a mask of Total() elements) with the
     * selection. */
    void Combine(const std::vector<C_BOOL> &set, SelAction action);

    /* A set from indices in [0, Total()); throws if one is out of range. */
    std::vector<C_BOOL> FromIndex(const int64_t *idx, int64_t n) const;
    /* A set from a mask of n == Total() bytes, nonzero to select. */
    std::vector<C_BOOL> FromMask(const uint8_t *mask, int64_t n) const;

    /* Throws unless [start, start+count) is within the selected elements;
     * `what` names them in the message, e.g. "SNPs". */
    void CheckRange(int64_t start, int64_t count, const char *what) const;

    /* The part of the file holding the selected elements [start,
     * start+count), count > 0: it starts at `file_start`, has `file_len`
     * elements, and `sel` points to their mask. */
    void FileRange(int64_t start, int64_t count, C_Int32 &file_start,
        C_Int32 &file_len, const C_BOOL *&sel) const;

    /* The selection packed in bits, to be restored by Restore(). */
    std::vector<C_UInt8> Save() const;
    /* Restore a selection returned by Save(). */
    void Restore(const std::vector<C_UInt8> &bits);

private:
    size_t fTotal;
    unsigned fVersion;
    std::vector<C_BOOL> fMask;
    std::vector<C_Int32> fIndex;
};

} /* namespace CoreArrayGenetics */

#endif /* COREARRAY_GENETICS_SELECTION_H_ */
