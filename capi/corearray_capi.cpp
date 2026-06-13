/*
 * corearray_capi.cpp -- implementation of the stable C interface in corearray.h
 *
 * A thin wrapper over the CoreArray C++ classes. Every entry point catches C++
 * exceptions and reports them through a thread-local error string, so that no
 * exception ever crosses the C boundary.
 *
 * Part of libcorearray. LGPL-2.1.
 */
#include "corearray.h"

#include <CoreArray/CoreArray.h>

#ifdef COREARRAY_WITH_CLOUD
#include "cloud_open.h"
#endif

#include <string>
#include <cstring>
#include <exception>

using namespace CoreArray;

#ifndef COREARRAY_CAPI_VERSION
#define COREARRAY_CAPI_VERSION "0.0.0"
#endif

/* ---- error handling ----------------------------------------------------- */
namespace {

thread_local std::string g_last_error;

void set_error(const char *msg) { g_last_error = msg ? msg : "unknown error"; }
void clear_error() { g_last_error.clear(); }

/* Register the built-in CoreArray classes with the object manager exactly
 * once. Without this, loading a file fails with "No class '...' in the GDS
 * system." C++11 guarantees this static is initialized once, thread-safely. */
void ensure_registered()
{
    struct Init { Init() { RegisterClass(); } };
    static Init once;
    (void)once;
}

/* Handle <-> object casts. The handles are opaque in the header. */
inline CdGDSFile  *as_file(gds_file_t *f) { return reinterpret_cast<CdGDSFile *>(f); }
inline gds_file_t *as_handle(CdGDSFile *f) { return reinterpret_cast<gds_file_t *>(f); }
inline CdGDSObj   *as_obj(gds_node_t *n) { return reinterpret_cast<CdGDSObj *>(n); }
inline gds_node_t *as_handle(CdGDSObj *o) { return reinterpret_cast<gds_node_t *>(o); }

/* Copy a std::string into a caller buffer following the gds_name() contract. */
int copy_out(const std::string &s, char *buf, int bufsize)
{
    if (buf && bufsize > 0)
    {
        int n = (int)s.size();
        if (n > bufsize - 1) n = bufsize - 1;
        std::memcpy(buf, s.data(), n);
        buf[n] = '\0';
    }
    return (int)s.size();
}

/* True if `s` looks like a cloud URL this library can open. */
bool is_cloud_url(const char *s)
{
    return s && (
        !std::strncmp(s, "http://", 7)  || !std::strncmp(s, "https://", 8) ||
        !std::strncmp(s, "s3://", 5)     || !std::strncmp(s, "gs://", 5)    ||
        !std::strncmp(s, "az://", 5));
}

/* Create an empty array container for a storage-type name, or NULL. */
CdGDSObj *new_array_for(const char *storage)
{
    std::string s = storage ? storage : "";
    if (s == "int8")    return new CdInt8();
    if (s == "uint8")   return new CdUInt8();
    if (s == "int16")   return new CdInt16();
    if (s == "uint16")  return new CdUInt16();
    if (s == "int32")   return new CdInt32();
    if (s == "uint32")  return new CdUInt32();
    if (s == "int64")   return new CdInt64();
    if (s == "uint64")  return new CdUInt64();
    if (s == "float32") return new CdFloat32();
    if (s == "float64") return new CdFloat64();
    if (s == "string")  return new CdStr8();
    return NULL;
}

} /* anonymous namespace */

/* Macros to wrap a body in a uniform try/catch returning a pointer or int. */
#define GDS_TRY_PTR(body) \
    try { clear_error(); body } \
    catch (std::exception &e) { set_error(e.what()); return NULL; } \
    catch (...) { set_error("unknown C++ exception"); return NULL; }

#define GDS_TRY_INT(body) \
    try { clear_error(); body } \
    catch (std::exception &e) { set_error(e.what()); return -1; } \
    catch (...) { set_error("unknown C++ exception"); return -1; }

extern "C" {

/* ---- library ------------------------------------------------------------ */
const char *gds_version(void) { return COREARRAY_CAPI_VERSION; }
const char *gds_last_error(void) { return g_last_error.c_str(); }

/* ---- file --------------------------------------------------------------- */
gds_file_t *gds_open(const char *filename, gds_openmode_t mode)
{
    GDS_TRY_PTR({
        if (!filename) { set_error("filename is NULL"); return NULL; }
        /* Transparently route cloud URLs to the read-only cloud opener. */
        if (is_cloud_url(filename))
        {
            if (mode != GDS_READ)
            { set_error("cloud URLs can only be opened read-only"); return NULL; }
            return gds_open_cloud(filename, NULL);
        }
        ensure_registered();
        CdGDSFile::TdOpenMode m;
        switch (mode)
        {
            case GDS_READ:      m = CdGDSFile::dmOpenRead;      break;
            case GDS_READWRITE: m = CdGDSFile::dmOpenReadWrite; break;
            case GDS_CREATE:    m = CdGDSFile::dmCreate;        break;
            default: set_error("invalid open mode"); return NULL;
        }
        return as_handle(new CdGDSFile(filename, m));
    })
}

int gds_sync(gds_file_t *file)
{
    GDS_TRY_INT({
        if (!file) { set_error("file is NULL"); return -1; }
        as_file(file)->SyncFile();
        return 0;
    })
}

int gds_close(gds_file_t *file)
{
    GDS_TRY_INT({
        if (!file) { set_error("file is NULL"); return -1; }
        CdGDSFile *f = as_file(file);
        f->CloseFile();
        delete f;
        return 0;
    })
}

gds_node_t *gds_root(gds_file_t *file)
{
    GDS_TRY_PTR({
        if (!file) { set_error("file is NULL"); return NULL; }
        return as_handle(&as_file(file)->Root());
    })
}

/* ---- cloud -------------------------------------------------------------- */
int gds_has_cloud(void)
{
#ifdef COREARRAY_WITH_CLOUD
    return 1;
#else
    return 0;
#endif
}

gds_file_t *gds_open_cloud(const char *url, const gds_cloud_options_t *opt)
{
#ifdef COREARRAY_WITH_CLOUD
    GDS_TRY_PTR({
        if (!url) { set_error("url is NULL"); return NULL; }
        std::string err;
        CdGDSFile *f = OpenCloudGDS(url, opt, err);
        if (!f) { set_error(err.c_str()); return NULL; }
        return as_handle(f);
    })
#else
    (void)url; (void)opt;
    set_error("libcorearray was built without cloud support");
    return NULL;
#endif
}

/* ---- navigation --------------------------------------------------------- */
int gds_num_child(gds_node_t *folder)
{
    GDS_TRY_INT({
        CdGDSAbsFolder *fd = dynamic_cast<CdGDSAbsFolder *>(as_obj(folder));
        if (!fd) { set_error("node is not a folder"); return -1; }
        return fd->NodeCount();
    })
}

gds_node_t *gds_child_by_index(gds_node_t *folder, int i)
{
    GDS_TRY_PTR({
        CdGDSAbsFolder *fd = dynamic_cast<CdGDSAbsFolder *>(as_obj(folder));
        if (!fd) { set_error("node is not a folder"); return NULL; }
        return as_handle(fd->ObjItem(i));
    })
}

gds_node_t *gds_child_by_name(gds_node_t *folder, const char *name)
{
    GDS_TRY_PTR({
        CdGDSAbsFolder *fd = dynamic_cast<CdGDSAbsFolder *>(as_obj(folder));
        if (!fd) { set_error("node is not a folder"); return NULL; }
        if (!name) { set_error("name is NULL"); return NULL; }
        return as_handle(fd->ObjItem(UTF8String(name)));
    })
}

int gds_is_folder(gds_node_t *node)
{
    GDS_TRY_INT({
        if (!node) { set_error("node is NULL"); return -1; }
        return dynamic_cast<CdGDSAbsFolder *>(as_obj(node)) ? 1 : 0;
    })
}

int gds_name(gds_node_t *node, char *buf, int bufsize)
{
    GDS_TRY_INT({
        if (!node) { set_error("node is NULL"); return -1; }
        return copy_out(as_obj(node)->Name(), buf, bufsize);
    })
}

int gds_full_name(gds_node_t *node, char *buf, int bufsize)
{
    GDS_TRY_INT({
        if (!node) { set_error("node is NULL"); return -1; }
        return copy_out(as_obj(node)->FullName(), buf, bufsize);
    })
}

/* ---- array node info ---------------------------------------------------- */
int gds_dim_cnt(gds_node_t *node)
{
    GDS_TRY_INT({
        CdAbstractArray *a = dynamic_cast<CdAbstractArray *>(as_obj(node));
        if (!a) { set_error("node is not an array"); return -1; }
        return a->DimCnt();
    })
}

int64_t gds_dim(gds_node_t *node, int i)
{
    GDS_TRY_INT({
        CdAbstractArray *a = dynamic_cast<CdAbstractArray *>(as_obj(node));
        if (!a) { set_error("node is not an array"); return -1; }
        return (int64_t)a->GetDLen(i);
    })
}

int64_t gds_total_count(gds_node_t *node)
{
    GDS_TRY_INT({
        CdAbstractArray *a = dynamic_cast<CdAbstractArray *>(as_obj(node));
        if (!a) { set_error("node is not an array"); return -1; }
        return (int64_t)a->TotalCount();
    })
}

int gds_svtype(gds_node_t *node)
{
    GDS_TRY_INT({
        CdAbstractArray *a = dynamic_cast<CdAbstractArray *>(as_obj(node));
        if (!a) { set_error("node is not an array"); return -1; }
        return (int)a->SVType();
    })
}

/* ---- read --------------------------------------------------------------- */
int gds_read_data(gds_node_t *node, void *buf, int64_t n, gds_svtype_t out_svtype)
{
    GDS_TRY_INT({
        CdAbstractArray *a = dynamic_cast<CdAbstractArray *>(as_obj(node));
        if (!a) { set_error("node is not an array"); return -1; }
        if (!buf) { set_error("buf is NULL"); return -1; }
        if (n < a->TotalCount()) { set_error("buffer too small"); return -1; }
        /* Start=NULL, Length=NULL => read the whole array. */
        a->ReadData(NULL, NULL, buf, (C_SVType)out_svtype);
        return 0;
    })
}

/* ---- write / create ----------------------------------------------------- */
gds_node_t *gds_add_folder(gds_node_t *parent, const char *name)
{
    GDS_TRY_PTR({
        CdGDSAbsFolder *fd = dynamic_cast<CdGDSAbsFolder *>(as_obj(parent));
        if (!fd) { set_error("parent is not a folder"); return NULL; }
        if (!name) { set_error("name is NULL"); return NULL; }
        return as_handle(fd->AddFolder(UTF8String(name)));
    })
}

gds_node_t *gds_add_array(gds_node_t *parent, const char *name, const char *storage)
{
    GDS_TRY_PTR({
        CdGDSAbsFolder *fd = dynamic_cast<CdGDSAbsFolder *>(as_obj(parent));
        if (!fd) { set_error("parent is not a folder"); return NULL; }
        if (!name) { set_error("name is NULL"); return NULL; }
        CdGDSObj *obj = new_array_for(storage);
        if (!obj) { set_error("unsupported storage type"); return NULL; }
        return as_handle(fd->AddObj(UTF8String(name), obj));
    })
}

int gds_append(gds_node_t *node, const void *buf, int64_t n, gds_svtype_t in_svtype)
{
    GDS_TRY_INT({
        CdAbstractArray *a = dynamic_cast<CdAbstractArray *>(as_obj(node));
        if (!a) { set_error("node is not an array"); return -1; }
        if (!buf) { set_error("buf is NULL"); return -1; }
        a->Append(buf, (ssize_t)n, (C_SVType)in_svtype);
        return 0;
    })
}

} /* extern "C" */
