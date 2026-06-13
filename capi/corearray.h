/*
 * corearray.h -- stable C interface to the CoreArray GDS engine.
 *
 * This is a thin extern "C" wrapper around the CoreArray C++ classes. It exists
 * so that the library has a stable ABI (C++ has no stable ABI across compilers)
 * and so it can be called from any language with a C FFI (Julia ccall, Python
 * ctypes/cffi, etc.).
 *
 * Conventions:
 *   - Objects are referenced through opaque handles.
 *   - A CA_File owns its nodes; CA_Node handles stay valid until CA_close().
 *     Do not free a CA_Node yourself.
 *   - Functions returning a pointer return NULL on error; functions returning
 *     int return 0 on success and -1 on error. On any error, CA_last_error()
 *     holds a human-readable message (thread-local).
 *
 * Part of libcorearray. LGPL-2.1.
 */
#ifndef COREARRAY_CAPI_H_
#define COREARRAY_CAPI_H_

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- storage / in-memory scalar type codes -----------------------------
 * These integer values mirror CoreArray's C_SVType enum exactly. Use them
 * for the `svtype` argument of CA_read_data / CA_append, and read them back
 * from CA_svtype().
 */
typedef enum {
    CA_SV_CUSTOM      = 0,
    CA_SV_INT8        = 5,
    CA_SV_UINT8       = 6,
    CA_SV_INT16       = 7,
    CA_SV_UINT16      = 8,
    CA_SV_INT32       = 9,
    CA_SV_UINT32      = 10,
    CA_SV_INT64       = 11,
    CA_SV_UINT64      = 12,
    CA_SV_FLOAT32     = 13,
    CA_SV_FLOAT64     = 14,
    CA_SV_STR_UTF8    = 15,
    CA_SV_STR_UTF16   = 16
} CA_SVType;

/* ---- file open modes ---------------------------------------------------- */
typedef enum {
    CA_READ      = 0,  /* open existing, read-only            */
    CA_READWRITE = 1,  /* open existing, read-write           */
    CA_CREATE    = 2   /* create new (truncate if exists)     */
} CA_openmode;

/* ---- opaque handles ----------------------------------------------------- */
typedef struct CA_File CA_File;   /* a GDS file               */
typedef struct CA_Node CA_Node;   /* a node (folder or array) */

/* ---- library ------------------------------------------------------------ */
/* Library version string, e.g. "1.49.1". */
const char *CA_version(void);
/* Last error message on the current thread ("" if none). */
const char *CA_last_error(void);

/* ---- file --------------------------------------------------------------- */
/* Open or create a local GDS file. If `filename` is a cloud URL (http://,
 * https://, s3://, gs://, az://) and `mode` is CA_READ, this transparently
 * opens it from the cloud (anonymous access, default cache) -- equivalent to
 * CA_open_cloud(filename, NULL). Returns NULL on error. */
CA_File *CA_open(const char *filename, CA_openmode mode);
/* Flush pending writes to disk. Returns 0 / -1. */
int CA_sync(CA_File *file);
/* Close and free the file (and invalidate all its node handles). 0 / -1. */
int CA_close(CA_File *file);
/* Root folder of the file. Returns NULL on error. */
CA_Node *CA_root(CA_File *file);

/* ---- cloud access (read-only) ------------------------------------------- */
/* 1 if libcorearray was built with cloud (libcurl) support, else 0. */
int CA_has_cloud(void);

/* Credentials / tuning for opening a cloud-hosted GDS file. Every field may be
 * NULL or 0: that selects anonymous access and the default cache size. Only
 * the fields relevant to the URL scheme are used. */
typedef struct {
    const char *http_auth_header;  /* http(s): full "Authorization: ..." value */
    const char *s3_access_key;     /* s3 */
    const char *s3_secret_key;
    const char *s3_region;
    const char *s3_session_token;
    const char *gcs_access_token;  /* gs */
    const char *azure_account;     /* az */
    const char *azure_key;
    const char *azure_sas;
    double cache_size_mb;          /* 0 => library default (64 MB) */
} CA_CloudOptions;

/* Open a read-only GDS file from a cloud URL (http://, https://, s3://, gs://,
 * az://). `opt` may be NULL for anonymous access with default cache. Returns
 * NULL on error (see CA_last_error); also fails if built without cloud support. */
CA_File *CA_open_cloud(const char *url, const CA_CloudOptions *opt);

/* ---- navigation --------------------------------------------------------- */
/* Number of child nodes of a folder (-1 on error / not a folder). */
int CA_num_child(CA_Node *folder);
/* i-th child (0-based) of a folder, or NULL. */
CA_Node *CA_child_by_index(CA_Node *folder, int i);
/* Child named `name`, or NULL. */
CA_Node *CA_child_by_name(CA_Node *folder, const char *name);
/* 1 if the node is a folder, 0 if not, -1 on error. */
int CA_is_folder(CA_Node *node);

/* Copy the node's own name into buf (NUL-terminated, truncated to bufsize).
 * Returns the full length excluding the NUL, or -1 on error. Pass buf=NULL
 * to query the required length. */
int CA_name(CA_Node *node, char *buf, int bufsize);
/* Same, but the full "/a/b/c" path. */
int CA_full_name(CA_Node *node, char *buf, int bufsize);

/* ---- array node info ---------------------------------------------------- */
/* Number of dimensions (-1 on error). */
int CA_dim_cnt(CA_Node *node);
/* Length of dimension i (-1 on error). */
int64_t CA_dim(CA_Node *node, int i);
/* Total number of elements (-1 on error). */
int64_t CA_total_count(CA_Node *node);
/* The node's native storage type as a CA_svtype (CA_SV_CUSTOM=0 if unknown). */
int CA_svtype(CA_Node *node);

/* ---- read --------------------------------------------------------------- */
/* Read the whole array into `buf`, converting to `out_svtype`. `n` is the
 * number of elements buf can hold (must be >= CA_total_count). Returns 0/-1.
 * String types are not supported by this entry point yet. */
int CA_read_data(CA_Node *node, void *buf, int64_t n, CA_SVType out_svtype);

/* ---- write / create ----------------------------------------------------- */
/* Add a sub-folder named `name` under `parent`. Returns the new node or NULL. */
CA_Node *CA_add_folder(CA_Node *parent, const char *name);
/* Add an empty 1-D array named `name` with the given storage type
 * ("int8","uint8","int16",...,"int64","uint64","float32","float64","string").
 * Returns the new node or NULL. */
CA_Node *CA_add_array(CA_Node *parent, const char *name, const char *storage);
/* Append `n` elements from `buf` (given as `in_svtype`) to a 1-D array. 0/-1. */
int CA_append(CA_Node *node, const void *buf, int64_t n, CA_SVType in_svtype);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* COREARRAY_CAPI_H_ */
