/*
 * gds_util.cpp -- helpers shared by the readers of genetics files.
 *
 * Part of libCoreArray. LGPL-3.
 */
#include "gds_util.h"
#include "capi_internal.h"

#include <cstring>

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

} /* namespace CoreArrayGenetics */
