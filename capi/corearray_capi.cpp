/*
 * corearray_capi.cpp -- implementation of the stable C interface in corearray.h
 *
 * A thin wrapper over the CoreArray C++ classes. Every entry point catches C++
 * exceptions and reports them through a thread-local error string, so that no
 * exception ever crosses the C boundary.
 *
 * Part of libcorearray. LGPL-3.
 */
#include "corearray.h"

#include <CoreArray/CoreArray.h>

#ifdef COREARRAY_WITH_CLOUD
#include "cloud_open.h"
#endif

#include <string>
#include <cstring>
#include <cmath>
#include <vector>
#include <algorithm>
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

/* True if the node is in a file opened read-only. The engine checks this when
 * a node is added or changed, but not when an array is appended to or written. */
bool is_readonly(CdGDSObj *o)
{
    CdGDSFile *f = o->GDSFile();
    return f && f->ReadOnly();
}

/* Run `stmt`, which reads or writes the data of an array, in a function that
 * returns -1 on error. The engine's messages for data that cannot be written
 * or read name the wrong mode ("Write-Only" when they cannot be written), so
 * say why and what to call instead. */
#define GDS_TRY_ALLOC(stmt) \
    try { stmt; } \
    catch (ErrAllocWrite &) { \
        set_error("the array is compressed and cannot be written: " \
            "call gds_set_compression(node, \"\") before writing"); \
        return -1; } \
    catch (ErrAllocRead &) { \
        set_error("the compressed array is being written: " \
            "call gds_finalize(node) before reading"); \
        return -1; }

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

/* ---- reading with multiple threads -------------------------------------- */
namespace {

using namespace CoreArray::Parallel;

/* The callback stream of a file (e.g., a cloud file), or NULL if it is a
 * local file. */
CdCallbackStream *callback_stream(CdGDSFile &file)
{
    CdBlockStream *s = file.Root().GDSStream();
    return s ? dynamic_cast<CdCallbackStream *>(s->Collection().Stream()) : NULL;
}

/* An array open in each thread, as GDS_ParNode_*() in R_CoreArray.cpp of
 * gdsfmt. A node keeps its position and decoder, so it is read by one thread
 * at a time: the calling thread uses the original node, and each of the
 * other threads has its own read-only handle of the file. */
class ParNode
{
public:
    typedef int (*TProc)(gds_node_t *node, int thread, void *param);

    ParNode(CdAbstractArray *obj, int nthread)
    {
        fNodes.push_back(obj);
        if (nthread <= 1 || !CanOpenAgain() || !SaveNode()) return;
        /* not limited by the blocks, since Run() could spend more time on
           processing the data than reading */
        while ((NumThread() < nthread) && AddNode()) { }
        /* list the blocks with a new handle, so the original is not changed */
        if (NumThread() > 1) LoadBlocks(*fNodes.back());
    }

    ~ParNode()
    {
        for (size_t i = 0; i < fFiles.size(); i++) delete fFiles[i];
    }

    CdAbstractArray &Node() const { return *fNodes[0]; }

    /* the number of threads including the calling thread */
    int NumThread() const { return (int)fNodes.size(); }

    /* the number of independent blocks, or 1 if it is not known */
    int NumBlock() const { return fBlockEnd.empty() ? 1 : (int)fBlockEnd.size(); }

    /* call proc in each thread with its own node */
    void Run(TProc proc, void *param)
    {
        TRun v;
        v.Obj = this; v.Proc = proc; v.Param = param;
        CParallelBase threads(NumThread());
        threads.RunThreads(ThreadRun, &v);
    }

    /* read data, divided into the blocks along dimension 0 */
    /* The blocks without a selected element are skipped, and the others are
       assigned to the threads evenly. The time on a block depends on how
       many elements are selected, so a thread takes blocks from the others
       when it has finished its own, see NextPart(). Only the calling thread
       is used if there is no independent block. */
    void ReadDataEx(const C_Int32 *start, const C_Int32 *length,
        const C_BOOL *const selection[], void *buf, C_SVType sv)
    {
        CdAbstractArray &obj = Node();
        const size_t elm_size = SizeOfSV(sv);
        if ((NumThread() > 1) && (fBlockEnd.size() > 1) && (elm_size > 0))
        {
            TRead v;
            v.Obj = this; v.Selection = selection; v.SV = sv;
            v.nDim = obj.DimCnt();
            memcpy(v.Start, start, sizeof(C_Int32) * v.nDim);
            memcpy(v.Length, length, sizeof(C_Int32) * v.nDim);
            /* the output size of an index of dimension 0 */
            size_t size = elm_size;
            for (int i = 1; i < v.nDim; i++)
                size *= CountSel(selection ? selection[i] : NULL, v.Length[i]);
            ListParts(v, selection ? selection[0] : NULL, size, (char *)buf);

            const size_t npart = v.Part.size();
            if (npart == 0) return;  /* nothing is selected */
            const int n = (npart < fNodes.size()) ? (int)npart : (int)fNodes.size();
            for (int i = 0; i < n; i++)
            {
                v.Next.push_back(npart * i / n);
                v.End.push_back(npart * (i + 1) / n);
            }
            CParallelBase threads(n);
            threads.RunThreads(ThreadRead, &v);
        } else
            obj.ReadDataEx(start, length, selection, buf, sv);
    }

private:
    std::vector<CdGDSFile *> fFiles;        /* the additional file handles */
    std::vector<CdAbstractArray *> fNodes;  /* the node of each thread */
    /* the end of each block on dimension 0; it is approximate if the elements
       have different sizes */
    std::vector<C_Int32> fBlockEnd;

    /* the parameters of ThreadRun() */
    struct TRun
    {
        ParNode *Obj;
        TProc Proc;
        void *Param;
    };
    /* a part of dimension 0, relative to start[0] */
    struct TPart
    {
        C_Int32 Start, Length;
        char *Out;  /* the output */
    };
    /* the parameters of ThreadRead() */
    struct TRead
    {
        ParNode *Obj;
        int nDim;
        CdAbstractArray::TArrayDim Start, Length;
        const C_BOOL *const *Selection;
        C_SVType SV;
        std::vector<TPart> Part;   /* the blocks to be read */
        std::vector<size_t> Next;  /* the next one in Part for each thread */
        std::vector<size_t> End;   /* the end of the blocks of each thread */
        CdThreadMutex Mutex;       /* for Next and End */
    };

    /* false if the file cannot be opened again, or the node is empty */
    bool CanOpenAgain() const
    {
        CdAbstractArray &obj = Node();
        CdGDSFile *file = obj.GDSFile();
        if (!file) return false;
        if (file->FileName().empty())
        {
            /* no file name if it is opened via a callback stream */
            CdCallbackStream *s = callback_stream(*file);
            if (!s || !s->CanClone() || !file->ReadOnly()) return false;
        }
        return (obj.DimCnt() > 0) && (obj.TotalCount() > 0);
    }

    /* save what is not in a file opened for writing yet, so that the other
       handles get the same node; false if the node is still being written */
    bool SaveNode()
    {
        CdAbstractArray &obj = Node();
        if (obj.GDSFile()->ReadOnly()) return true;
        try {
            CdAllocArray *array = dynamic_cast<CdAllocArray *>(&obj);
            CdBufStream *buf = array ? array->Allocator().BufStream() : NULL;
            if (buf && obj.PipeInfo() && obj.PipeInfo()->WriteMode(*buf))
                return false;
            /* the folders from the root, and the node; not SyncFile(), which
               ends a compressed block of each node still being written */
            std::vector<CdGDSObj *> lst;
            for (CdGDSObj *p = &obj; p; p = p->Folder()) lst.push_back(p);
            for (size_t i = lst.size(); i > 0; i--) lst[i-1]->Synchronize();
            return true;
        }
        catch (...) { }
        return false;
    }

    /* open the file again for another thread, false if it fails */
    bool AddNode()
    {
        CdAbstractArray &obj = Node();
        CdGDSFile *f = NULL;
        try {
            CdGDSFile &file = *obj.GDSFile();
            const std::string fn = RawText(file.FileName());
            fFiles.reserve(fFiles.size() + 1);
            fNodes.reserve(fNodes.size() + 1);
            CdStream *stream;
            if (fn.empty())
                stream = callback_stream(file)->Clone();
            else if (file.IfSupportForking())
                stream = new CdForkFileStream(fn.c_str(), CdFileStream::fmOpenRead);
            else
                stream = new CdFileStream(fn.c_str(), CdFileStream::fmOpenRead);
            TdAutoRef<CdStream> s(stream);
            if (!stream) throw ErrCoreArray("The file cannot be opened again.");
            /* the block information in the memory, without scanning the file */
            f = new CdGDSFile;
            f->LoadStream(stream, file);
            CdAbstractArray *p =
                dynamic_cast<CdAbstractArray *>(f->Root().PathEx(obj.FullName()));
            /* the file might have been replaced since it was opened */
            if (p && (strcmp(p->dName(), obj.dName()) == 0) &&
                (p->TotalCount() == obj.TotalCount()))
            {
                fFiles.push_back(f);
                fNodes.push_back(p);
                return true;
            }
        }
        catch (...) { }  /* e.g., too many open files */
        if (f) delete f;
        return false;
    }

    /* set fBlockEnd, which is empty if there is no independent block */
    void LoadBlocks(CdAbstractArray &obj)
    {
        try {
            std::vector<SIZE64> raw;  /* the uncompressed size of each block */
            CdAllocArray *array = dynamic_cast<CdAllocArray *>(&obj);
            if (!array) return;
            if (obj.PipeInfo())
            {
                CdBufStream *buf = array->Allocator().BufStream();
                CdRA_Read *ra = buf ? dynamic_cast<CdRA_Read *>(buf->Stream()) : NULL;
                std::vector<SIZE64> cmp;
                if (ra) ra->GetBlockInfo(raw, cmp);
            } else {
                /* not compressed, there is no block but a thread needs
                   enough data to be worth starting */
                std::vector<const CdBlockStream *> lst;
                obj.GetOwnBlockStream(lst);
                SIZE64 size = 0;
                for (size_t i = 0; i < lst.size(); i++)
                    if (lst[i]) size += lst[i]->Size();
                raw.assign(size / (256*1024), 1);
            }

            double total = 0, sum = 0;
            for (size_t i = 0; i < raw.size(); i++) total += raw[i];
            if (total <= 0) return;
            const C_Int32 n = obj.GetDLen(0);
            for (size_t i = 0; i < raw.size(); i++)
            {
                sum += raw[i];
                fBlockEnd.push_back((i + 1 < raw.size()) ?
                    (C_Int32)ceil(sum / total * n) : n);
            }
        }
        catch (...) { fBlockEnd.clear(); }
    }

    /* list the blocks with selected elements */
    void ListParts(TRead &v, const C_BOOL *sel, size_t size, char *out) const
    {
        const C_Int64 st = v.Start[0], ed = st + v.Length[0];
        size_t i = std::upper_bound(fBlockEnd.begin(), fBlockEnd.end(), st) -
            fBlockEnd.begin();
        for (C_Int64 p = st; p < ed; i++)
        {
            C_Int64 e = ed;
            if ((i < fBlockEnd.size()) && (fBlockEnd[i] < ed)) e = fBlockEnd[i];
            const size_t n = CountSel(sel ? sel + (p - st) : NULL, (C_Int32)(e - p));
            if (n > 0)
            {
                TPart a;
                a.Start = (C_Int32)(p - st); a.Length = (C_Int32)(e - p); a.Out = out;
                v.Part.push_back(a);
                out += size * n;
            }
            p = e;
        }
    }

    /* get the next block of thread i, false if there is no more */
    static bool NextPart(TRead &v, int i, TPart &out)
    {
        TdAutoMutex lock(&v.Mutex);
        if (v.Next[i] >= v.End[i])
        {
            /* take the last half of the remaining blocks of the busiest thread */
            size_t n = 0, k = 0;
            for (size_t j = 0; j < v.End.size(); j++)
            {
                if (v.End[j] - v.Next[j] > n)
                    { n = v.End[j] - v.Next[j]; k = j; }
            }
            if (n == 0) return false;
            v.End[i] = v.End[k];
            v.Next[i] = v.End[k] = v.End[k] - (n + 1) / 2;
        }
        out = v.Part[v.Next[i]++];
        return true;
    }

    /* the number of selected elements, or n if sel is NULL */
    static size_t CountSel(const C_BOOL *sel, C_Int32 n)
    {
        if (!sel) return (n > 0) ? n : 0;
        size_t cnt = 0;
        for (; n > 0; n--)
            if (*sel++) cnt++;
        return cnt;
    }

    /* the size of an output element, or 0 if it is not a number */
    static size_t SizeOfSV(C_SVType sv)
    {
        switch (sv)
        {
            case svInt8:  case svUInt8:
                return 1;
            case svInt16: case svUInt16:
                return 2;
            case svInt32: case svUInt32: case svFloat32:
                return 4;
            case svInt64: case svUInt64: case svFloat64:
                return 8;
            default:
                return 0;
        }
    }

    /* called by each thread in Run() */
    static void ThreadRun(CdThread *, int i, void *ptr)
    {
        TRun &v = *(TRun *)ptr;
        if ((*v.Proc)(as_handle(v.Obj->fNodes[i]), i, v.Param) != 0)
        {
            /* the error of the procedure in this thread */
            if (g_last_error.empty())
                throw ErrCoreArray("the procedure failed in thread %d", i);
            throw ErrCoreArray(g_last_error);
        }
    }

    /* called by each thread in ReadDataEx() */
    static void ThreadRead(CdThread *, int i, void *ptr)
    {
        TRead &v = *(TRead *)ptr;
        CdAbstractArray::TArrayDim start, length;
        const C_BOOL *sel[CdAbstractArray::MAX_ARRAY_DIM];
        memcpy(start, v.Start, sizeof(C_Int32) * v.nDim);
        memcpy(length, v.Length, sizeof(C_Int32) * v.nDim);
        if (v.Selection)
            for (int k = 0; k < v.nDim; k++) sel[k] = v.Selection[k];
        TPart a;
        while (NextPart(v, i, a))
        {
            start[0] = v.Start[0] + a.Start;
            length[0] = a.Length;
            if (v.Selection && v.Selection[0])
                sel[0] = v.Selection[0] + a.Start;
            v.Obj->fNodes[i]->ReadDataEx(start, length,
                v.Selection ? sel : NULL, a.Out, v.SV);
        }
    }

    /* not copyable */
    ParNode(const ParNode &);
    ParNode &operator= (const ParNode &);
};

inline ParNode *as_par(gds_parnode_t *p) { return reinterpret_cast<ParNode *>(p); }
inline gds_parnode_t *as_handle(ParNode *p) { return reinterpret_cast<gds_parnode_t *>(p); }

} /* anonymous namespace */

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
        /* the file is freed even if it cannot be saved (e.g., the disk is
           full), since the handle cannot be used again */
        try {
            f->CloseFile();
        } catch (...) {
            delete f;
            throw;
        }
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

int gds_filename(gds_file_t *file, char *buf, int bufsize)
{
    GDS_TRY_INT({
        if (!file) { set_error("file is NULL"); return -1; }
        return copy_out(as_file(file)->FileName(), buf, bufsize);
    })
}

int gds_is_readonly(gds_file_t *file)
{
    GDS_TRY_INT({
        if (!file) { set_error("file is NULL"); return -1; }
        return as_file(file)->ReadOnly() ? 1 : 0;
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

int gds_cloud_set_timeouts(int connect_timeout, int low_speed_time)
{
#ifdef COREARRAY_WITH_CLOUD
    GDS_TRY_INT({
        SetCloudTimeouts(connect_timeout, low_speed_time);
        return 0;
    })
#else
    (void)connect_timeout; (void)low_speed_time;
    set_error("libcorearray was built without cloud support");
    return -1;
#endif
}

int gds_cloud_set_max_retries(int max_retries)
{
#ifdef COREARRAY_WITH_CLOUD
    GDS_TRY_INT({
        SetCloudMaxRetries(max_retries);
        return 0;
    })
#else
    (void)max_retries;
    set_error("libcorearray was built without cloud support");
    return -1;
#endif
}

int gds_cloud_set_ca_bundle(const char *path)
{
#ifdef COREARRAY_WITH_CLOUD
    GDS_TRY_INT({
        if (!SetCloudCABundle(path)) { set_error("out of memory"); return -1; }
        return 0;
    })
#else
    (void)path;
    set_error("libcorearray was built without cloud support");
    return -1;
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

int gds_node_exists(gds_node_t *folder, const char *name)
{
    GDS_TRY_INT({
        CdGDSAbsFolder *fd = dynamic_cast<CdGDSAbsFolder *>(as_obj(folder));
        if (!fd) { set_error("node is not a folder"); return -1; }
        if (!name) { set_error("name is NULL"); return -1; }
        return fd->ObjItemEx(UTF8String(name)) ? 1 : 0;
    })
}

gds_node_t *gds_node_by_path(gds_node_t *folder, const char *path)
{
    GDS_TRY_PTR({
        CdGDSAbsFolder *fd = dynamic_cast<CdGDSAbsFolder *>(as_obj(folder));
        if (!fd) { set_error("node is not a folder"); return NULL; }
        if (!path) { set_error("path is NULL"); return NULL; }
        return as_handle(fd->PathEx(UTF8String(path)));  /* NULL if missing */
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

int gds_storage(gds_node_t *node, char *buf, int bufsize)
{
    GDS_TRY_INT({
        if (!node) { set_error("node is NULL"); return -1; }
        CdAbstractArray *a = dynamic_cast<CdAbstractArray *>(as_obj(node));
        if (a) return copy_out(a->dName(), buf, bufsize);
        if (dynamic_cast<CdGDSAbsFolder *>(as_obj(node)))
            return copy_out("folder", buf, bufsize);
        return copy_out("", buf, bufsize);
    })
}

/* ---- read (numeric) ----------------------------------------------------- */
int gds_read_data(gds_node_t *node, void *buf, int64_t n, gds_svtype_t out_svtype)
{
    GDS_TRY_INT({
        CdAbstractArray *a = dynamic_cast<CdAbstractArray *>(as_obj(node));
        if (!a) { set_error("node is not an array"); return -1; }
        if (!buf) { set_error("buf is NULL"); return -1; }
        if (n < a->TotalCount()) { set_error("buffer too small"); return -1; }
        /* Start=NULL, Length=NULL => read the whole array. */
        GDS_TRY_ALLOC(a->ReadData(NULL, NULL, buf, (C_SVType)out_svtype));
        return 0;
    })
}

int gds_read_data_sub(gds_node_t *node, const int32_t *start, const int32_t *length,
                      void *buf, int64_t n, gds_svtype_t out_svtype)
{
    GDS_TRY_INT({
        CdAbstractArray *a = dynamic_cast<CdAbstractArray *>(as_obj(node));
        if (!a) { set_error("node is not an array"); return -1; }
        if (!buf || !start || !length)
        { set_error("buf/start/length is NULL"); return -1; }
        int nd = a->DimCnt();
        int64_t want = 1;
        for (int i = 0; i < nd; i++) want *= length[i];
        if (n < want) { set_error("buffer too small"); return -1; }
        GDS_TRY_ALLOC(a->ReadData((const C_Int32 *)start, (const C_Int32 *)length,
                                  buf, (C_SVType)out_svtype));
        return 0;
    })
}

int gds_read_data_sel(gds_node_t *node, const int32_t *start, const int32_t *length,
                      const uint8_t *const *selection, void *buf, int64_t n,
                      gds_svtype_t out_svtype)
{
    GDS_TRY_INT({
        CdAbstractArray *a = dynamic_cast<CdAbstractArray *>(as_obj(node));
        if (!a) { set_error("node is not an array"); return -1; }
        if (!buf || !start || !length || !selection)
        { set_error("buf/start/length/selection is NULL"); return -1; }
        int nd = a->DimCnt();
        /* selected count = product over dims of the number of 1s in each mask */
        int64_t want = 1;
        for (int d = 0; d < nd; d++)
        {
            const uint8_t *m = selection[d];
            int64_t kept = 0;
            for (int32_t i = 0; i < length[d]; i++) if (m[i]) kept++;
            want *= kept;
        }
        if (n < want) { set_error("buffer too small"); return -1; }
        GDS_TRY_ALLOC(a->ReadDataEx((const C_Int32 *)start, (const C_Int32 *)length,
            (const C_BOOL *const *)selection, buf, (C_SVType)out_svtype));
        return 0;
    })
}

/* ---- read (string) ------------------------------------------------------ */
int64_t gds_read_str(gds_node_t *node, int64_t start, int64_t count,
                     char *buf, int64_t bufsize, int32_t *lengths)
{
    GDS_TRY_INT({
        CdAbstractArray *a = dynamic_cast<CdAbstractArray *>(as_obj(node));
        if (!a) { set_error("node is not an array"); return -1; }
        if (a->DimCnt() != 1) { set_error("string read needs a 1-D array"); return -1; }
        if (count < 0) { set_error("count is negative"); return -1; }

        std::vector<UTF8String> tmp((size_t)count);
        if (count > 0)
        {
            C_Int32 st = (C_Int32)start;
            C_Int32 len = (C_Int32)count;
            GDS_TRY_ALLOC(a->ReadData(&st, &len, &tmp[0], svStrUTF8));
        }
        int64_t total = 0;
        int64_t off = 0;
        bool full = false;  /* stop copying once one element doesn't fit, so the
                               bytes written stay a contiguous in-order prefix */
        for (int64_t i = 0; i < count; i++)
        {
            int32_t L = (int32_t)tmp[(size_t)i].size();
            if (lengths) lengths[i] = L;
            total += L;
            if (buf && !full)
            {
                if (off + L <= bufsize)
                {
                    std::memcpy(buf + off, tmp[(size_t)i].data(), L);
                    off += L;
                }
                else full = true;
            }
        }
        return total;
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

gds_node_t *gds_add_array_dim(gds_node_t *parent, const char *name, const char *storage,
                              const int32_t *dims, int ndim)
{
    GDS_TRY_PTR({
        CdGDSAbsFolder *fd = dynamic_cast<CdGDSAbsFolder *>(as_obj(parent));
        if (!fd) { set_error("parent is not a folder"); return NULL; }
        if (!name) { set_error("name is NULL"); return NULL; }
        if (ndim < 1 || !dims) { set_error("invalid dims"); return NULL; }
        CdGDSObj *obj = new_array_for(storage);
        if (!obj) { set_error("unsupported storage type"); return NULL; }
        CdGDSObj *added = fd->AddObj(UTF8String(name), obj);
        CdAbstractArray *a = dynamic_cast<CdAbstractArray *>(added);
        if (a) a->ResetDim((const C_Int32 *)dims, ndim);
        return as_handle(added);
    })
}

int gds_append(gds_node_t *node, const void *buf, int64_t n, gds_svtype_t in_svtype)
{
    GDS_TRY_INT({
        CdAbstractArray *a = dynamic_cast<CdAbstractArray *>(as_obj(node));
        if (!a) { set_error("node is not an array"); return -1; }
        if (!buf) { set_error("buf is NULL"); return -1; }
        if (is_readonly(a)) { set_error("the GDS file is read-only"); return -1; }
        GDS_TRY_ALLOC(a->Append(buf, (ssize_t)n, (C_SVType)in_svtype));
        return 0;
    })
}

int gds_write_data_sub(gds_node_t *node, const int32_t *start, const int32_t *length,
                       const void *buf, int64_t n, gds_svtype_t in_svtype)
{
    GDS_TRY_INT({
        CdAbstractArray *a = dynamic_cast<CdAbstractArray *>(as_obj(node));
        if (!a) { set_error("node is not an array"); return -1; }
        if (!buf || !start || !length)
        { set_error("buf/start/length is NULL"); return -1; }
        int nd = a->DimCnt();
        int64_t want = 1;
        for (int i = 0; i < nd; i++) want *= length[i];
        if (n < want) { set_error("buffer too small"); return -1; }
        if (is_readonly(a)) { set_error("the GDS file is read-only"); return -1; }
        GDS_TRY_ALLOC(a->WriteData((const C_Int32 *)start, (const C_Int32 *)length,
                                   buf, (C_SVType)in_svtype));
        return 0;
    })
}

int gds_delete_node(gds_node_t *node)
{
    GDS_TRY_INT({
        CdGDSObj *o = as_obj(node);
        if (!o) { set_error("node is NULL"); return -1; }
        CdGDSFolder *parent = o->Folder();
        if (!parent) { set_error("node has no parent (cannot delete root)"); return -1; }
        parent->DeleteObj(o, true);
        return 0;
    })
}

int gds_set_compression(gds_node_t *node, const char *mode)
{
    GDS_TRY_INT({
        CdAllocArray *a = dynamic_cast<CdAllocArray *>(as_obj(node));
        if (!a) { set_error("node is not an array"); return -1; }
        a->SetPackedMode(mode ? mode : "");
        return 0;
    })
}

int gds_set_compression_nthread(gds_node_t *node, const char *mode, int nthread)
{
    GDS_TRY_INT({
        CdAllocArray *a = dynamic_cast<CdAllocArray *>(as_obj(node));
        if (!a) { set_error("node is not an array"); return -1; }
        if (nthread < 1) { set_error("nthread should be at least 1"); return -1; }
        a->SetPackedMode(mode ? mode : "", nthread);
        return 0;
    })
}

int gds_finalize(gds_node_t *node)
{
    GDS_TRY_INT({
        CdAllocArray *a = dynamic_cast<CdAllocArray *>(as_obj(node));
        if (!a) { set_error("node is not an array"); return -1; }
        a->CloseWriter();
        return 0;
    })
}

int gds_rename_node(gds_node_t *node, const char *new_name)
{
    GDS_TRY_INT({
        if (!node || !new_name) { set_error("node/new_name is NULL"); return -1; }
        as_obj(node)->SetName(UTF8String(new_name));
        return 0;
    })
}

/* ---- attributes --------------------------------------------------------- */
int gds_attr_count(gds_node_t *node)
{
    GDS_TRY_INT({
        if (!node) { set_error("node is NULL"); return -1; }
        return (int)as_obj(node)->Attribute().Count();
    })
}

int gds_attr_name(gds_node_t *node, int i, char *buf, int bufsize)
{
    GDS_TRY_INT({
        if (!node) { set_error("node is NULL"); return -1; }
        CdObjAttr &at = as_obj(node)->Attribute();
        if (i < 0 || (size_t)i >= at.Count())
        { set_error("attribute index out of range"); return -1; }
        return copy_out(at.Names(i), buf, bufsize);
    })
}

int gds_has_attr(gds_node_t *node, const char *name)
{
    GDS_TRY_INT({
        if (!node || !name) { set_error("node/name is NULL"); return -1; }
        return as_obj(node)->Attribute().HasName(UTF8String(name)) ? 1 : 0;
    })
}

int gds_attr_type(gds_node_t *node, const char *name)
{
    GDS_TRY_INT({
        if (!node || !name) { set_error("node/name is NULL"); return -1; }
        CdObjAttr &at = as_obj(node)->Attribute();
        if (!at.HasName(UTF8String(name))) return GDS_ATTR_NONE;
        CdAny &v = at[UTF8String(name)];
        if (v.IsInt())    return GDS_ATTR_INT;
        if (v.IsFloat())  return GDS_ATTR_FLOAT;
        if (v.IsString()) return GDS_ATTR_STR;
        return GDS_ATTR_NONE;
    })
}

int64_t gds_attr_int(gds_node_t *node, const char *name)
{
    GDS_TRY_INT({
        if (!node || !name) { set_error("node/name is NULL"); return 0; }
        return (int64_t)as_obj(node)->Attribute()[UTF8String(name)].GetInt64();
    })
}

double gds_attr_float(gds_node_t *node, const char *name)
{
    try { clear_error();
        if (!node || !name) { set_error("node/name is NULL"); return 0; }
        return (double)as_obj(node)->Attribute()[UTF8String(name)].GetFloat64();
    }
    catch (std::exception &e) { set_error(e.what()); return 0; }
    catch (...) { set_error("unknown C++ exception"); return 0; }
}

int gds_attr_str(gds_node_t *node, const char *name, char *buf, int bufsize)
{
    GDS_TRY_INT({
        if (!node || !name) { set_error("node/name is NULL"); return -1; }
        return copy_out(as_obj(node)->Attribute()[UTF8String(name)].GetStr8(),
                        buf, bufsize);
    })
}

/* False, with the error, if the node could not be loaded from the file (e.g.,
 * its description is damaged): its attributes cannot be saved, and closing
 * the file would fail. */
static bool attr_writable(CdGDSObj *o)
{
    if (dynamic_cast<CdGDSUnknown *>(o))
    {
        set_error("the GDS node could not be loaded from the file");
        return false;
    }
    return true;
}

/* Get (or create) the attribute slot for writing. */
static CdAny &attr_slot(CdGDSObj *o, const char *name)
{
    CdObjAttr &at = o->Attribute();
    UTF8String nm(name);
    return at.HasName(nm) ? at[nm] : at.Add(nm);
}

int gds_attr_set_int(gds_node_t *node, const char *name, int64_t value)
{
    GDS_TRY_INT({
        if (!node || !name) { set_error("node/name is NULL"); return -1; }
        CdGDSObj *o = as_obj(node);
        if (!attr_writable(o)) return -1;
        attr_slot(o, name).SetInt64((C_Int64)value);
        o->Attribute().Changed();
        return 0;
    })
}

int gds_attr_set_float(gds_node_t *node, const char *name, double value)
{
    GDS_TRY_INT({
        if (!node || !name) { set_error("node/name is NULL"); return -1; }
        CdGDSObj *o = as_obj(node);
        if (!attr_writable(o)) return -1;
        attr_slot(o, name).SetFloat64((C_Float64)value);
        o->Attribute().Changed();
        return 0;
    })
}

int gds_attr_set_str(gds_node_t *node, const char *name, const char *value)
{
    GDS_TRY_INT({
        if (!node || !name || !value) { set_error("node/name/value is NULL"); return -1; }
        CdGDSObj *o = as_obj(node);
        if (!attr_writable(o)) return -1;
        attr_slot(o, name).SetStr8(UTF8String(value));
        o->Attribute().Changed();
        return 0;
    })
}


/* ---- reading with multiple threads -------------------------------------- */
gds_parnode_t *gds_parnode_open(gds_node_t *node, int nthread)
{
    GDS_TRY_PTR({
        CdAbstractArray *a = dynamic_cast<CdAbstractArray *>(as_obj(node));
        if (!a) { set_error("node is not an array"); return NULL; }
        if (nthread < 1) { set_error("nthread should be at least 1"); return NULL; }
        return as_handle(new ParNode(a, nthread));
    })
}

int gds_parnode_close(gds_parnode_t *par)
{
    GDS_TRY_INT({
        if (!par) { set_error("par is NULL"); return -1; }
        delete as_par(par);
        return 0;
    })
}

int gds_parnode_nthread(gds_parnode_t *par)
{
    GDS_TRY_INT({
        if (!par) { set_error("par is NULL"); return -1; }
        return as_par(par)->NumThread();
    })
}

int gds_parnode_nblock(gds_parnode_t *par)
{
    GDS_TRY_INT({
        if (!par) { set_error("par is NULL"); return -1; }
        return as_par(par)->NumBlock();
    })
}

int gds_parnode_read_data_sel(gds_parnode_t *par, const int32_t *start,
                              const int32_t *length,
                              const uint8_t *const *selection, void *buf,
                              int64_t n, gds_svtype_t out_svtype)
{
    GDS_TRY_INT({
        if (!par) { set_error("par is NULL"); return -1; }
        if (!buf || !start || !length)
        { set_error("buf/start/length is NULL"); return -1; }
        switch (out_svtype)
        {
            case GDS_SV_INT8:  case GDS_SV_UINT8:  case GDS_SV_INT16:
            case GDS_SV_UINT16: case GDS_SV_INT32: case GDS_SV_UINT32:
            case GDS_SV_INT64: case GDS_SV_UINT64: case GDS_SV_FLOAT32:
            case GDS_SV_FLOAT64:
                break;
            default:
                set_error("out_svtype is not a numeric type");
                return -1;
        }
        CdAbstractArray &a = as_par(par)->Node();
        const int nd = a.DimCnt();
        /* the parts are listed before reading, so check the hyperslab first */
        int64_t want = 1;
        for (int d = 0; d < nd; d++)
        {
            const C_Int32 dlen = a.GetDLen(d);
            if (start[d] < 0 || length[d] < 0 || start[d] > dlen ||
                length[d] > dlen - start[d])
            { set_error("start/length is out of range"); return -1; }
            int64_t kept = length[d];
            if (selection)
            {
                const uint8_t *m = selection[d];
                if (!m) { set_error("a mask of selection is NULL"); return -1; }
                kept = 0;
                for (int32_t i = 0; i < length[d]; i++) if (m[i]) kept++;
            }
            want *= kept;
        }
        if (n < want) { set_error("buffer too small"); return -1; }
        GDS_TRY_ALLOC(as_par(par)->ReadDataEx((const C_Int32 *)start,
            (const C_Int32 *)length, (const C_BOOL *const *)selection, buf,
            (C_SVType)out_svtype));
        return 0;
    })
}

int gds_parnode_run(gds_parnode_t *par,
                    int (*proc)(gds_node_t *node, int thread, void *param),
                    void *param)
{
    GDS_TRY_INT({
        if (!par || !proc) { set_error("par/proc is NULL"); return -1; }
        as_par(par)->Run(proc, param);
        return 0;
    })
}

} /* extern "C" */
