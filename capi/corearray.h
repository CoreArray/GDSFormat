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
 * Part of libcorearray. LGPL-3.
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
/* Library version string, e.g. "1.2.0". */
const char *gds_version(void);
/* Last error message on the current thread ("" if none). */
const char *gds_last_error(void);

/* ---- file --------------------------------------------------------------- */
/* Open or create a local GDS file. If `filename` is a cloud URL (http://,
 * https://, s3://, gs://, az://) and `mode` is GDS_READ, this transparently
 * opens it from the cloud (anonymous access, default cache) -- equivalent to
 * gds_open_cloud(filename, NULL). Returns NULL on error. */
gds_file_t *gds_open(const char *filename, gds_openmode_t mode);
/* Flush pending writes to disk. Compressed arrays still being written are
 * saved too: if the program stops before they are finalized, they keep the
 * data appended before the last gds_sync(), and more data can still be
 * appended after it. Calling it often makes compressed data larger, since
 * the data cannot be compressed together. Returns 0 / -1. */
int gds_sync(gds_file_t *file);
/* Close and free the file (and invalidate all its node handles). 0 / -1.
 * On error (e.g., the file cannot be saved), the file is still freed. */
int gds_close(gds_file_t *file);
/* Root folder of the file. Returns NULL on error. */
gds_node_t *gds_root(gds_file_t *file);
/* The file's path/URL, copied into buf like gds_name; -1 on error. */
int gds_filename(gds_file_t *file, char *buf, int bufsize);
/* 1 if the file is open read-only, 0 if read-write, -1 on error. */
int gds_is_readonly(gds_file_t *file);

/* ---- cloud access (read-only) ------------------------------------------- */
/* 1 if libcorearray was built with cloud (libcurl) support, else 0. */
int gds_has_cloud(void);

/* How an s3:// URL is mapped to a request URL (gds_cloud_options_t field
 * `s3_path_style`). */
typedef enum {
    GDS_S3_STYLE_AUTO           = 0,  /* path-style for a custom s3_endpoint,
                                         virtual-hosted for AWS             */
    GDS_S3_STYLE_PATH           = 1,  /* https://host/bucket/key            */
    GDS_S3_STYLE_VIRTUAL_HOSTED = 2   /* https://bucket.host/key            */
} gds_s3_style_t;

/* Credentials / tuning for opening a cloud-hosted GDS file. Every field may be
 * NULL or 0: that selects anonymous access, the default endpoints and the
 * default cache size. Only the fields relevant to the URL scheme are used. */
typedef struct {
    /* http(s):// */
    const char *http_auth_header;  /* full "Authorization: ..." value */
    /* s3:// */
    const char *s3_access_key;
    const char *s3_secret_key;
    const char *s3_region;         /* NULL => "us-east-1" */
    const char *s3_session_token;
    const char *s3_endpoint;       /* "https://host[:port][/prefix]" of an
                                      S3-compatible service (MinIO, Ceph RGW,
                                      Cloudflare R2, ...); NULL => AWS */
    int s3_path_style;             /* a gds_s3_style_t */
    /* gs:// */
    const char *gcs_access_token;  /* OAuth2 access token */
    /* az:// */
    const char *azure_account;     /* storage account name */
    const char *azure_key;         /* account key (Shared Key signing) */
    const char *azure_sas;         /* SAS token */
    const char *azure_access_token;     /* OAuth2 / Microsoft Entra ID token */
    const char *azure_endpoint_suffix;  /* DNS suffix of the blob service for
                                           sovereign clouds, e.g.
                                           "blob.core.chinacloudapi.cn";
                                           NULL => "blob.core.windows.net" */
    const char *azure_endpoint;         /* full base URL, e.g. the Azurite
                                           emulator "http://127.0.0.1:10000/
                                           devstoreaccount1"; overrides
                                           azure_endpoint_suffix */
    /* all schemes */
    double cache_size_mb;          /* 0 => library default (64 MB); with
                                      gds_parnode_open(), all threads use
                                      the same cache, which holds at least
                                      two blocks for each thread */
} gds_cloud_options_t;

/* Open a read-only GDS file from a cloud URL (http://, https://, s3://, gs://,
 * az://). `opt` may be NULL for anonymous access with default cache. Returns
 * NULL on error (see gds_last_error); also fails if built without cloud support. */
gds_file_t *gds_open_cloud(const char *url, const gds_cloud_options_t *opt);

/* Process-wide settings for cloud transfers, used by every request made
 * after the call. Set them before opening files, not while another thread is
 * reading a cloud file. Each returns 0, or -1 on error (see gds_last_error),
 * e.g. if built without cloud support. */
/* Timeouts in seconds: `connect_timeout` (default 30) for establishing a
 * connection, `low_speed_time` (default 60) to abort a transfer that stays
 * below 1 byte/s for that long. A value <= 0 keeps the current setting. */
int gds_cloud_set_timeouts(int connect_timeout, int low_speed_time);
/* How many times a transient failure (connection reset, timeout, HTTP 408,
 * 429 or 5xx) is retried, with exponential back-off (default 3; 0 disables
 * retrying). A negative value keeps the current setting. */
int gds_cloud_set_max_retries(int max_retries);
/* A PEM file of CA certificates used to verify TLS peers, e.g. for a libcurl
 * whose built-in CA path does not exist on this system. NULL or "" restores
 * the libcurl default. */
int gds_cloud_set_ca_bundle(const char *path);

/* ---- navigation --------------------------------------------------------- */
/* Number of child nodes of a folder (-1 on error / not a folder). */
int gds_num_child(gds_node_t *folder);
/* i-th child (0-based) of a folder, or NULL. */
gds_node_t *gds_child_by_index(gds_node_t *folder, int i);
/* Child named `name`, or NULL. */
gds_node_t *gds_child_by_name(gds_node_t *folder, const char *name);
/* 1 if `folder` has a direct child named `name`, 0 if not, -1 on error. */
int gds_node_exists(gds_node_t *folder, const char *name);
/* Resolve a "/"-separated path relative to `folder` (e.g. "annotation/info/AB"),
 * returning the node or NULL if any component is missing. */
gds_node_t *gds_node_by_path(gds_node_t *folder, const char *path);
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

/* The node's storage class name, e.g. "dInt32", "dFloat64", "dStr8" (the
 * on-disk type). Copies into buf like gds_name; -1 on error. */
int gds_storage(gds_node_t *node, char *buf, int bufsize);

/* ---- read (numeric) ----------------------------------------------------- */
/* Read the whole array into `buf`, converting to `out_svtype`. `n` is the
 * number of elements buf can hold (must be >= gds_total_count). Returns 0/-1.
 * For string nodes use gds_read_str instead. */
int gds_read_data(gds_node_t *node, void *buf, int64_t n, gds_svtype_t out_svtype);

/* Read a hyperslab: `start[]` and `length[]` have gds_dim_cnt entries each
 * (offsets and per-dimension counts). `n` must be >= product(length). Reads
 * into `buf` converting to `out_svtype`. Returns 0/-1. */
int gds_read_data_sub(gds_node_t *node, const int32_t *start, const int32_t *length,
                      void *buf, int64_t n, gds_svtype_t out_svtype);

/* Read a boolean-selected sub-array. Within the hyperslab `start[]`/`length[]`
 * (gds_dim_cnt entries each), `selection` is an array of gds_dim_cnt mask
 * pointers; selection[d] points to length[d] bytes, each 0 (skip) or 1 (keep)
 * for that position of dimension d. The result is the cartesian product of the
 * kept indices, read into `buf` as `out_svtype`. `n` must be >= the number of
 * selected elements (= product over d of the count of 1s in selection[d]).
 * Returns 0/-1. Use this for genomic subsetting (e.g. a subset of samples ×
 * variants from a genotype matrix). */
int gds_read_data_sel(gds_node_t *node, const int32_t *start, const int32_t *length,
                      const uint8_t *const *selection, void *buf, int64_t n,
                      gds_svtype_t out_svtype);

/* ---- read (string) ------------------------------------------------------ */
/* Read `count` string elements from a 1-D string array starting at linear
 * index `start`.
 *
 * Because elements are variable-length, the result is returned in the
 * "lengths + packed bytes" form, which marshals cleanly across a C FFI:
 *   - the raw UTF-8 bytes of the elements are concatenated into `buf`, back to
 *     back, with NO separators and NO NUL terminators;
 *   - `lengths[i]` receives the byte length of element i, so the caller can
 *     slice `buf` (a running prefix sum of `lengths` gives each element's
 *     offset). Element i lives at buf[ sum(lengths[0..i-1]) .. + lengths[i] ).
 * Do not treat `buf` as a C string: contents may contain embedded NULs, and it
 * is not NUL-terminated. Always bound each element by `lengths[i]`.
 *
 * The return value is the TOTAL number of bytes across all `count` elements
 * (independent of `bufsize`), or -1 on error. This enables a two-pass call:
 *
 *     int32_t *len = malloc(count * sizeof(int32_t));
 *     int64_t  need = gds_read_str(node, start, count, NULL, 0, len);  // size
 *     char    *buf  = malloc(need);
 *     gds_read_str(node, start, count, buf, need, len);                // fill
 *     int64_t off = 0;
 *     for (int64_t i = 0; i < count; i++) {
 *         // element i = buf[off .. off+len[i]); e.g. printf("%.*s", len[i], buf+off);
 *         off += len[i];
 *     }
 *
 * Pass buf=NULL (bufsize=0) to run only the sizing pass; `lengths` is still
 * filled when non-NULL. If `bufsize` is smaller than the return value, `buf` is
 * filled only with the elements that fit whole (no partial/truncated element)
 * and the rest are skipped, but `lengths` and the return value still describe
 * all `count` elements. */
int64_t gds_read_str(gds_node_t *node, int64_t start, int64_t count,
                     char *buf, int64_t bufsize, int32_t *lengths);

/* ---- write / create ----------------------------------------------------- */
/* Add a sub-folder named `name` under `parent`. Returns the new node or NULL. */
gds_node_t *gds_add_folder(gds_node_t *parent, const char *name);
/* Add an empty 1-D array named `name` with the given storage type
 * ("int8","uint8","int16",...,"int64","uint64","float32","float64","string").
 * Returns the new node or NULL. */
gds_node_t *gds_add_array(gds_node_t *parent, const char *name, const char *storage);
/* Like gds_add_array but creates an `ndim`-dimensional array sized by `dims[]`
 * (each entry a dimension length). Returns the new node or NULL. */
gds_node_t *gds_add_array_dim(gds_node_t *parent, const char *name, const char *storage,
                              const int32_t *dims, int ndim);
/* Append `n` elements from `buf` (given as `in_svtype`) to a 1-D array. 0/-1.
 * Compressed data cannot be appended to after gds_finalize() or after the
 * file is opened again: call gds_set_compression(node, "") first. */
int gds_append(gds_node_t *node, const void *buf, int64_t n, gds_svtype_t in_svtype);
/* Write `n` elements from `buf` into the hyperslab `start[]`/`length[]` (each
 * with gds_dim_cnt entries) of a pre-sized array. `n` must be >=
 * product(length). Returns 0/-1. */
int gds_write_data_sub(gds_node_t *node, const int32_t *start, const int32_t *length,
                       const void *buf, int64_t n, gds_svtype_t in_svtype);
/* Delete a node from its parent folder (and the file). Returns 0/-1. */
int gds_delete_node(gds_node_t *node);
/* Compress an array with mode "" (none), "ZIP", "ZIP.max", "LZ4", "LZ4.max",
 * or "LZMA". Call this AFTER writing/appending all the data: it compresses the
 * data already in the node. Then call gds_finalize() before reading it back.
 * So the write sequence is:  add_array -> append... -> set_compression ->
 * finalize. On an array with no element, it sets the method of the data
 * appended later. On a compressed array still being written, the writing is
 * finished first, as by gds_finalize(). Mode "" decompresses the data, so
 * that they can be written again. On error (e.g., an unknown mode), the data
 * are kept. Returns 0/-1. */
int gds_set_compression(gds_node_t *node, const char *mode);
/* Like gds_set_compression, but the data are compressed with up to `nthread`
 * threads (>= 1). More than one thread is used only if the new method has
 * random access ("ZIP_RA", "LZ4_RA" or "LZMA_RA", but not ".ultra"), the data
 * are not compressed or compressed by such a method, and there are at least
 * 8 MB of uncompressed data, or 32 times the block size if that is more
 * (e.g., 32 MB for "ZIP_RA:1M"). The data are then
 * compressed in parts (at most 64) that depend only on the size of the data,
 * so the result is the same for any `nthread` > 1, but it is not the same as
 * with one thread. Returns 0/-1. */
int gds_set_compression_nthread(gds_node_t *node, const char *mode, int nthread);
/* Finalize an array after writing: flush buffers and close the compression
 * stream, switching it from write mode to readable mode. Required after
 * writing a compressed array (a no-op for uncompressed ones). Returns 0/-1. */
int gds_finalize(gds_node_t *node);
/* Rename a node. Returns 0/-1. */
int gds_rename_node(gds_node_t *node, const char *new_name);

/* ---- attributes --------------------------------------------------------- */
typedef enum {
    GDS_ATTR_NONE  = 0,   /* absent, or an unsupported/compound value */
    GDS_ATTR_INT   = 1,
    GDS_ATTR_FLOAT = 2,
    GDS_ATTR_STR   = 3
} gds_attr_type_t;

/* Number of attributes on a node (-1 on error). */
int gds_attr_count(gds_node_t *node);
/* Name of the i-th attribute, copied into buf like gds_name; -1 on error. */
int gds_attr_name(gds_node_t *node, int i, char *buf, int bufsize);
/* 1 if an attribute named `name` exists, 0 if not, -1 on error. */
int gds_has_attr(gds_node_t *node, const char *name);
/* gds_attr_type_t of attribute `name` (GDS_ATTR_NONE if absent); -1 on error. */
int gds_attr_type(gds_node_t *node, const char *name);
/* Value of attribute `name` as int / float / string. The int and float
 * getters return 0 on error (check gds_last_error if ambiguous); the string
 * getter copies into buf like gds_name and returns the length, -1 on error. */
int64_t gds_attr_int(gds_node_t *node, const char *name);
double  gds_attr_float(gds_node_t *node, const char *name);
int     gds_attr_str(gds_node_t *node, const char *name, char *buf, int bufsize);
/* Set (creating if needed) attribute `name` to an int / float / string. 0/-1.
 * They fail on a node that could not be loaded from the file. */
int gds_attr_set_int(gds_node_t *node, const char *name, int64_t value);
int gds_attr_set_float(gds_node_t *node, const char *name, double value);
int gds_attr_set_str(gds_node_t *node, const char *name, const char *value);

/* ---- reading with multiple threads -------------------------------------- */
typedef struct gds_parnode gds_parnode_t;   /* an array open in each thread */

/* Open the array `node` for reading with up to `nthread` threads (>= 1),
 * including the calling thread, which uses `node` itself. Each of the other
 * threads gets its own read-only handle of the file: a local file is opened
 * again from its path, and a cloud file gets another connection, with the
 * block cache of the file used by all threads. Fewer threads are used, maybe
 * only the calling one, if the file cannot be opened again (e.g., too many
 * open files, or no connection can be made), the array has no element, or
 * it is a compressed array still being written.
 * In a file opened for writing, the array is saved first; it must not be
 * changed until gds_parnode_close(), but the other nodes can be. On Windows,
 * such a file cannot be opened again, so there is one thread. Do not use
 * `node` in another thread while `par` is reading it, and close `par` before
 * the file. Returns NULL on error. */
gds_parnode_t *gds_parnode_open(gds_node_t *node, int nthread);
/* Close the additional handles of the file and free `par`. Returns 0/-1. */
int gds_parnode_close(gds_parnode_t *par);
/* The number of threads including the calling one, which can be less than
 * `nthread` of gds_parnode_open(); -1 on error. */
int gds_parnode_nthread(gds_parnode_t *par);
/* The number of blocks of the array that can be read independently; -1 on
 * error. It is 1 if the compression method has no random access (e.g., "ZIP"
 * instead of "ZIP_RA") or there is only one thread. Reading is not faster
 * with more threads than blocks. */
int gds_parnode_nblock(gds_parnode_t *par);
/* Read like gds_read_data_sel() with the threads of `par`. `selection` may be
 * NULL to read the whole hyperslab, as gds_read_data_sub() does; otherwise
 * none of its masks may be NULL. The data are divided along dimension 0 (the
 * one that grows when appending), each thread reads whole blocks, and the
 * blocks without a selected element are skipped. Only the calling thread is
 * used if there is one block. `out_svtype` must be a numeric type (use
 * gds_read_str for strings). Returns 0/-1. */
int gds_parnode_read_data_sel(gds_parnode_t *par, const int32_t *start,
                              const int32_t *length,
                              const uint8_t *const *selection, void *buf,
                              int64_t n, gds_svtype_t out_svtype);
/* Call `proc` in each thread of `par` with the thread's own handle of the
 * array, the index of the thread (0 for the calling thread) and `param`, and
 * wait for all of them. `proc` reads its own node with the reading functions,
 * e.g., gds_read_data_sub() on its part of the array (the node is valid until
 * gds_parnode_close(); those of the other threads are in read-only files).
 * It returns 0, or nonzero on error: then gds_parnode_run() returns -1 after
 * all threads finish, and gds_last_error() holds the error of a thread that
 * failed, i.e., its gds_last_error() when `proc` returned (the calling
 * thread's if it failed). Without
 * random access, each thread decompresses the data from the beginning, so
 * only the time on processing the data is shared. Returns 0/-1. */
int gds_parnode_run(gds_parnode_t *par,
                    int (*proc)(gds_node_t *node, int thread, void *param),
                    void *param);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* COREARRAY_CAPI_H_ */
