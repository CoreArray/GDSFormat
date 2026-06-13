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
 *   - A gds_file_t owns its nodes; gds_node_t handles stay valid until gds_close().
 *     Do not free a gds_node_t yourself.
 *   - Functions returning a pointer return NULL on error; functions returning
 *     int return 0 on success and -1 on error. On any error, gds_last_error()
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
 * for the `svtype` argument of gds_read_data / gds_append, and read them back
 * from gds_svtype().
 */
typedef enum {
    GDS_SV_CUSTOM      = 0,
    GDS_SV_INT8        = 5,
    GDS_SV_UINT8       = 6,
    GDS_SV_INT16       = 7,
    GDS_SV_UINT16      = 8,
    GDS_SV_INT32       = 9,
    GDS_SV_UINT32      = 10,
    GDS_SV_INT64       = 11,
    GDS_SV_UINT64      = 12,
    GDS_SV_FLOAT32     = 13,
    GDS_SV_FLOAT64     = 14,
    GDS_SV_STR_UTF8    = 15,
    GDS_SV_STR_UTF16   = 16
} gds_svtype_t;

/* ---- file open modes ---------------------------------------------------- */
typedef enum {
    GDS_READ      = 0,  /* open existing, read-only            */
    GDS_READWRITE = 1,  /* open existing, read-write           */
    GDS_CREATE    = 2   /* create new (truncate if exists)     */
} gds_openmode_t;

/* ---- opaque handles ----------------------------------------------------- */
typedef struct gds_file gds_file_t;   /* a GDS file               */
typedef struct gds_node gds_node_t;   /* a node (folder or array) */

/* ---- library ------------------------------------------------------------ */
/* Library version string, e.g. "1.49.1". */
const char *gds_version(void);
/* Last error message on the current thread ("" if none). */
const char *gds_last_error(void);

/* ---- file --------------------------------------------------------------- */
/* Open or create a local GDS file. If `filename` is a cloud URL (http://,
 * https://, s3://, gs://, az://) and `mode` is GDS_READ, this transparently
 * opens it from the cloud (anonymous access, default cache) -- equivalent to
 * gds_open_cloud(filename, NULL). Returns NULL on error. */
gds_file_t *gds_open(const char *filename, gds_openmode_t mode);
/* Flush pending writes to disk. Returns 0 / -1. */
int gds_sync(gds_file_t *file);
/* Close and free the file (and invalidate all its node handles). 0 / -1. */
int gds_close(gds_file_t *file);
/* Root folder of the file. Returns NULL on error. */
gds_node_t *gds_root(gds_file_t *file);

/* ---- cloud access (read-only) ------------------------------------------- */
/* 1 if libcorearray was built with cloud (libcurl) support, else 0. */
int gds_has_cloud(void);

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
} gds_cloud_options_t;

/* Open a read-only GDS file from a cloud URL (http://, https://, s3://, gs://,
 * az://). `opt` may be NULL for anonymous access with default cache. Returns
 * NULL on error (see gds_last_error); also fails if built without cloud support. */
gds_file_t *gds_open_cloud(const char *url, const gds_cloud_options_t *opt);

/* ---- navigation --------------------------------------------------------- */
/* Number of child nodes of a folder (-1 on error / not a folder). */
int gds_num_child(gds_node_t *folder);
/* i-th child (0-based) of a folder, or NULL. */
gds_node_t *gds_child_by_index(gds_node_t *folder, int i);
/* Child named `name`, or NULL. */
gds_node_t *gds_child_by_name(gds_node_t *folder, const char *name);
/* 1 if the node is a folder, 0 if not, -1 on error. */
int gds_is_folder(gds_node_t *node);

/* Copy the node's own name into buf (NUL-terminated, truncated to bufsize).
 * Returns the full length excluding the NUL, or -1 on error. Pass buf=NULL
 * to query the required length. */
int gds_name(gds_node_t *node, char *buf, int bufsize);
/* Same, but the full "/a/b/c" path. */
int gds_full_name(gds_node_t *node, char *buf, int bufsize);

/* ---- array node info ---------------------------------------------------- */
/* Number of dimensions (-1 on error). */
int gds_dim_cnt(gds_node_t *node);
/* Length of dimension i (-1 on error). */
int64_t gds_dim(gds_node_t *node, int i);
/* Total number of elements (-1 on error). */
int64_t gds_total_count(gds_node_t *node);
/* The node's native storage type as a gds_svtype_t (GDS_SV_CUSTOM=0 if unknown). */
int gds_svtype(gds_node_t *node);

/* ---- read --------------------------------------------------------------- */
/* Read the whole array into `buf`, converting to `out_svtype`. `n` is the
 * number of elements buf can hold (must be >= gds_total_count). Returns 0/-1.
 * String types are not supported by this entry point yet. */
int gds_read_data(gds_node_t *node, void *buf, int64_t n, gds_svtype_t out_svtype);

/* ---- write / create ----------------------------------------------------- */
/* Add a sub-folder named `name` under `parent`. Returns the new node or NULL. */
gds_node_t *gds_add_folder(gds_node_t *parent, const char *name);
/* Add an empty 1-D array named `name` with the given storage type
 * ("int8","uint8","int16",...,"int64","uint64","float32","float64","string").
 * Returns the new node or NULL. */
gds_node_t *gds_add_array(gds_node_t *parent, const char *name, const char *storage);
/* Append `n` elements from `buf` (given as `in_svtype`) to a 1-D array. 0/-1. */
int gds_append(gds_node_t *node, const void *buf, int64_t n, gds_svtype_t in_svtype);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* COREARRAY_CAPI_H_ */
