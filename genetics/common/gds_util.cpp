/*
 * gds_util.cpp -- helpers shared by the readers of genetics files.
 *
 * Part of libCoreArray. LGPL-3.
 */
#include "gds_util.h"
#include "capi_internal.h"

#include <cstring>
#include <unordered_set>

using namespace CoreArray;

namespace CoreArrayGenetics {

// ---------------------------------------------------------------------------
// GeneticsFile

GeneticsFile::GeneticsFile(gds_file_t *file, bool owned):
    fHandle(file), fOwned(owned)
{
    if (!file) throw ErrCoreArray("the file is NULL");
}

GeneticsFile::~GeneticsFile()
{
    if (fOwned && fHandle) gds_close(fHandle);
}

CdGDSFile &GeneticsFile::File() const
{
    return *CoreArrayCAPI::as_file(fHandle);
}

CdGDSFolder &GeneticsFile::Root() const
{
    return File().Root();
}

gds_file_t *OpenFileRead(const char *filename)
{
    if (!filename) throw ErrCoreArray("the file name is NULL");
    gds_file_t *f = gds_open(filename, GDS_READ);
    if (!f) throw ErrCoreArray(std::string(gds_last_error()));
    return f;
}

std::string FileLabel(CdGDSFile &file)
{
    return file.FileName().empty() ? std::string("the file") :
        "'" + file.FileName() + "'";
}

// ---------------------------------------------------------------------------
// Nodes and attributes

CdGDSObj *FindNode(CdGDSFolder &root, const char *path)
{
    if (!path || !*path) throw ErrCoreArray("the variable name is empty");
    return root.PathEx(UTF8String(path));
}

CdAbstractArray *FindArray(CdGDSFolder &root, const char *path)
{
    CdGDSObj *obj = FindNode(root, path);
    if (!obj) return NULL;
    CdAbstractArray *a = dynamic_cast<CdAbstractArray *>(obj);
    if (!a) throw ErrCoreArray("'%s' is not an array", path);
    return a;
}

CdAbstractArray *Var1D(CdGDSFolder &root, const char *name, size_t n,
    const char *per)
{
    CdAbstractArray *a = FindArray(root, name);
    if (!a) throw ErrCoreArray("no variable '%s'", name);
    if (Length1D(a) != (int64_t)n)
    {
        throw ErrCoreArray("'%s' is not a 1-D array with one element per %s",
            name, per);
    }
    return a;
}

bool HasAttr(CdGDSObj *obj, const char *name)
{
    return obj->Attribute().HasName(UTF8String(name));
}

bool GetAttrStr(CdGDSObj *obj, const char *name, std::string &out)
{
    CdObjAttr &at = obj->Attribute();
    UTF8String nm(name);
    if (!at.HasName(nm)) return false;
    CdAny &v = at[nm];
    if (!v.IsString()) return false;
    out = v.GetStr8();
    return true;
}

bool GetAttrInt(CdGDSObj *obj, const char *name, C_Int64 &out)
{
    CdObjAttr &at = obj->Attribute();
    UTF8String nm(name);
    if (!at.HasName(nm)) return false;
    CdAny &v = at[nm];
    if (v.IsInt())
    {
        out = v.GetInt64();
        return true;
    }
    if (v.IsFloat())
    {
        double d = v.GetFloat64();
        if (d >= -9e18 && d <= 9e18 && d == (double)(C_Int64)d)
        {
            out = (C_Int64)d;
            return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// Reading

int64_t Length1D(CdAbstractArray *a)
{
    if (a->DimCnt() != 1) return -1;
    return a->GetDLen(0);
}

void ReadSelected(CdAbstractArray *a, const Selection &sel, int64_t start,
    int64_t count, void *buf, C_SVType sv)
{
    if (count <= 0) return;
    C_Int32 st, len;
    const C_BOOL *s;
    sel.FileRange(start, count, st, len, s);
    const C_BOOL *ss[1] = { s };
    a->ReadDataEx(&st, &len, ss, buf, sv);
}

int64_t PackStrings(const std::vector<UTF8String> &s, char *buf,
    int64_t bufsize, int32_t *lengths)
{
    int64_t total = 0, off = 0;
    bool full = false;  // stop copying once an element does not fit, so that
                        // the bytes written are a prefix of the elements
    for (size_t i = 0; i < s.size(); i++)
    {
        int32_t L = (int32_t)s[i].size();
        if (lengths) lengths[i] = L;
        total += L;
        if (buf && !full)
        {
            if (off + L <= bufsize)
            {
                std::memcpy(buf + off, s[i].data(), (size_t)L);
                off += L;
            } else
                full = true;
        }
    }
    return total;
}

void CheckBuffer(const void *out, int64_t n, int64_t need)
{
    if (need > 0 && !out) throw ErrCoreArray("the output buffer is NULL");
    if (n < need)
    {
        throw ErrCoreArray("the output buffer holds %lld values, but %lld "
            "are needed", (long long)n, (long long)need);
    }
}

void CheckNumberType(int out_svtype)
{
    const C_SVType sv = (C_SVType)out_svtype;
    if (!COREARRAY_SV_NUMERIC(sv) || sv == svCustomInt || sv == svCustomUInt ||
        sv == svCustomFloat)
    {
        throw ErrCoreArray("invalid output type (%d): use a gds_svtype_t "
            "number, or the _str function for strings", out_svtype);
    }
}

void ReadVarNumber(CdAbstractArray *a, const Selection &sel, const char *what,
    int64_t start, int64_t count, void *buf, int64_t n, int out_svtype)
{
    sel.CheckRange(start, count, what);
    CheckBuffer(buf, n, count);
    CheckNumberType(out_svtype);
    ReadSelected(a, sel, start, count, buf, (C_SVType)out_svtype);
}

int64_t ReadVarString(CdAbstractArray *a, const Selection &sel,
    const char *what, int64_t start, int64_t count, char *buf,
    int64_t bufsize, int32_t *lengths)
{
    sel.CheckRange(start, count, what);
    std::vector<UTF8String> s((size_t)count);
    if (count > 0) ReadSelected(a, sel, start, count, &s[0], svStrUTF8);
    return PackStrings(s, buf, bufsize, lengths);
}

// ---------------------------------------------------------------------------
// Selection

void SelectByID(CdAbstractArray *a, Selection &sel, const char *what,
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

} /* namespace CoreArrayGenetics */
