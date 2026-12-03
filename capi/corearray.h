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
/* The file's path/URL, copied into buf like CA_name; -1 on error. */
int CA_filename(CA_File *file, char *buf, int bufsize);
/* 1 if the file is open read-only, 0 if read-write, -1 on error. */
int CA_is_readonly(CA_File *file);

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
/* 1 if `folder` has a direct child named `name`, 0 if not, -1 on error. */
int CA_node_exists(CA_Node *folder, const char *name);
/* Resolve a "/"-separated path relative to `folder` (e.g. "annotation/info/AB"),
 * returning the node or NULL if any component is missing. */
CA_Node *CA_node_by_path(CA_Node *folder, const char *path);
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

/* The node's storage class name, e.g. "dInt32", "dFloat64", "dStr8" (the
 * on-disk type). Copies into buf like CA_name; -1 on error. */
int CA_storage(CA_Node *node, char *buf, int bufsize);

/* ---- read (numeric) ----------------------------------------------------- */
/* Read the whole array into `buf`, converting to `out_svtype`. `n` is the
 * number of elements buf can hold (must be >= CA_total_count). Returns 0/-1.
 * For string nodes use CA_read_str instead. */
int CA_read_data(CA_Node *node, void *buf, int64_t n, CA_SVType out_svtype);

/* Read a hyperslab: `start[]` and `length[]` have CA_dim_cnt entries each
 * (offsets and per-dimension counts). `n` must be >= product(length). Reads
 * into `buf` converting to `out_svtype`. Returns 0/-1. */
int CA_read_data_sub(CA_Node *node, const int32_t *start, const int32_t *length,
                     void *buf, int64_t n, CA_SVType out_svtype);

/* Read a boolean-selected sub-array. Within the hyperslab `start[]`/`length[]`
 * (CA_dim_cnt entries each), `selection` is an array of CA_dim_cnt mask
 * pointers; selection[d] points to length[d] bytes, each 0 (skip) or 1 (keep)
 * for that position of dimension d. The result is the cartesian product of the
 * kept indices, read into `buf` as `out_svtype`. `n` must be >= the number of
 * selected elements (= product over d of the count of 1s in selection[d]).
 * Returns 0/-1. Use this for genomic subsetting (e.g. a subset of samples ×
 * variants from a genotype matrix). */
int CA_read_data_sel(CA_Node *node, const int32_t *start, const int32_t *length,
                     const uint8_t *const *selection, void *buf, int64_t n,
                     CA_SVType out_svtype);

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
 *     int64_t  need = CA_read_str(node, start, count, NULL, 0, len);  // size
 *     char    *buf  = malloc(need);
 *     CA_read_str(node, start, count, buf, need, len);                // fill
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
int64_t CA_read_str(CA_Node *node, int64_t start, int64_t count,
                    char *buf, int64_t bufsize, int32_t *lengths);

/* ---- write / create ----------------------------------------------------- */
/* Add a sub-folder named `name` under `parent`. Returns the new node or NULL. */
CA_Node *CA_add_folder(CA_Node *parent, const char *name);
/* Add an empty 1-D array named `name` with the given storage type
 * ("int8","uint8","int16",...,"int64","uint64","float32","float64","string").
 * Returns the new node or NULL. */
CA_Node *CA_add_array(CA_Node *parent, const char *name, const char *storage);
/* Like CA_add_array but creates an `ndim`-dimensional array sized by `dims[]`
 * (each entry a dimension length). Returns the new node or NULL. */
CA_Node *CA_add_array_dim(CA_Node *parent, const char *name, const char *storage,
                          const int32_t *dims, int ndim);
/* Append `n` elements from `buf` (given as `in_svtype`) to a 1-D array. 0/-1. */
int CA_append(CA_Node *node, const void *buf, int64_t n, CA_SVType in_svtype);
/* Write `n` elements from `buf` into the hyperslab `start[]`/`length[]` (each
 * with CA_dim_cnt entries) of a pre-sized array. `n` must be >=
 * product(length). Returns 0/-1. */
int CA_write_data_sub(CA_Node *node, const int32_t *start, const int32_t *length,
                      const void *buf, int64_t n, CA_SVType in_svtype);
/* Delete a node from its parent folder (and the file). Returns 0/-1. */
int CA_delete_node(CA_Node *node);
/* Compress an array with mode "" (none), "ZIP", "ZIP.max", "LZ4", "LZ4.max",
 * or "LZMA". Call this AFTER writing/appending all the data: it compresses the
 * data already in the node. Then call CA_finalize() before reading it back.
 * So the write sequence is:  add_array -> append... -> set_compression ->
 * finalize. Returns 0/-1. */
int CA_set_compression(CA_Node *node, const char *mode);
/* Finalize an array after writing: flush buffers and close the compression
 * stream, switching it from write mode to readable mode. Required after
 * writing a compressed array (a no-op for uncompressed ones). Returns 0/-1. */
int CA_finalize(CA_Node *node);
/* Rename a node. Returns 0/-1. */
int CA_rename_node(CA_Node *node, const char *new_name);

/* ---- attributes --------------------------------------------------------- */
typedef enum {
    CA_ATTR_NONE  = 0,   /* absent, or an unsupported/compound value */
    CA_ATTR_INT   = 1,
    CA_ATTR_FLOAT = 2,
    CA_ATTR_STR   = 3
} CA_AttrType;

/* Number of attributes on a node (-1 on error). */
int CA_attr_count(CA_Node *node);
/* Name of the i-th attribute, copied into buf like CA_name; -1 on error. */
int CA_attr_name(CA_Node *node, int i, char *buf, int bufsize);
/* 1 if an attribute named `name` exists, 0 if not, -1 on error. */
int CA_has_attr(CA_Node *node, const char *name);
/* CA_AttrType of attribute `name` (CA_ATTR_NONE if absent); -1 on error. */
int CA_attr_type(CA_Node *node, const char *name);
/* Value of attribute `name` as int / float / string. The int and float
 * getters return 0 on error (check CA_last_error if ambiguous); the string
 * getter copies into buf like CA_name and returns the length, -1 on error. */
int64_t CA_attr_int(CA_Node *node, const char *name);
double  CA_attr_float(CA_Node *node, const char *name);
int     CA_attr_str(CA_Node *node, const char *name, char *buf, int bufsize);
/* Set (creating if needed) attribute `name` to an int / float / string. 0/-1. */
int CA_attr_set_int(CA_Node *node, const char *name, int64_t value);
int CA_attr_set_float(CA_Node *node, const char *name, double value);
int CA_attr_set_str(CA_Node *node, const char *name, const char *value);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* COREARRAY_CAPI_H_ */
