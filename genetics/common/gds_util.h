/*
 * gds_util.h -- helpers shared by the readers of genetics files: the opened
 * file, nodes, attributes, and reading 1-D variables.
 *
 * Internal to the library. Part of libCoreArray. LGPL-3.
 */
#ifndef COREARRAY_GENETICS_GDS_UTIL_H_
#define COREARRAY_GENETICS_GDS_UTIL_H_

#include "selection.h"
#include "corearray.h"

#include <CoreArray/CoreArray.h>

#include <cstdint>
#include <string>
#include <vector>

namespace CoreArrayGenetics {

using CoreArray::CdAbstractArray;
using CoreArray::CdGDSFile;
using CoreArray::CdGDSFolder;
using CoreArray::CdGDSObj;
using CoreArray::UTF8String;

/* A GDS file opened for reading genetic data, the base of the reader of each
 * format. It closes the file when it owns it. */
class GeneticsFile
{
public:
    /* `owned`: close the file when the object is deleted. */
    GeneticsFile(gds_file_t *file, bool owned);
    virtual ~GeneticsFile();

    gds_file_t *Handle() const { return fHandle; }
    void SetOwned(bool owned) { fOwned = owned; }
    CdGDSFile &File() const;
    CdGDSFolder &Root() const;

protected:
    gds_file_t *fHandle;
    bool fOwned;
};

/* Open a file read-only with gds_open(); throws on error. */
gds_file_t *OpenFileRead(const char *filename);

/* The node at `path` from the root, or NULL if there is none. */
CdGDSObj *FindNode(CdGDSFolder &root, const char *path);
/* The array at `path`, or NULL if there is none; throws if the node is not an
 * array. */
CdAbstractArray *FindArray(CdGDSFolder &root, const char *path);

/* True and the value in `out` if `obj` has a string attribute `name`. */
bool GetAttrStr(CdGDSObj *obj, const char *name, std::string &out);
/* True and the value in `out` if `obj` has an attribute `name` holding an
 * integer (or a float with an integer value). */
bool GetAttrInt(CdGDSObj *obj, const char *name, C_Int64 &out);
/* True if `obj` has an attribute `name`. */
bool HasAttr(CdGDSObj *obj, const char *name);

/* The length of a 1-D array, or -1 if it is not 1-D. */
int64_t Length1D(CdAbstractArray *a);

/* Read the selected elements [start, start+count) of a 1-D array whose
 * elements correspond to those of `sel`, converted to `sv`. */
void ReadSelected(CdAbstractArray *a, const Selection &sel, int64_t start,
    int64_t count, void *buf, C_SVType sv);

/* Copy strings to `buf` and `lengths` as gds_read_str() does, and return the
 * total number of bytes. */
int64_t PackStrings(const std::vector<UTF8String> &s, char *buf,
    int64_t bufsize, int32_t *lengths);

/* The number of elements read at a time when a whole variable is scanned. */
const size_t SCAN_CHUNK = 65536;

/* Call f(i, value) for every element i of a 1-D array, read in chunks as
 * TYPE (converted to `sv`). */
template<typename TYPE, typename F>
void ScanArray(CdAbstractArray *a, C_SVType sv, F f)
{
    const int64_t n = Length1D(a);
    std::vector<TYPE> buf;
    for (int64_t st = 0; st < n; st += (int64_t)SCAN_CHUNK)
    {
        C_Int32 s = (C_Int32)st;
        C_Int32 len = (C_Int32)
            ((n - st < (int64_t)SCAN_CHUNK) ? (n - st) : (int64_t)SCAN_CHUNK);
        buf.resize((size_t)len);
        a->ReadData(&s, &len, &buf[0], sv);
        for (C_Int32 i = 0; i < len; i++)
            f((size_t)(st + i), buf[(size_t)i]);
    }
}

} /* namespace CoreArrayGenetics */

#endif /* COREARRAY_GENETICS_GDS_UTIL_H_ */
