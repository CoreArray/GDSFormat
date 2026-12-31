// ===========================================================
// gdscloud: Cloud Storage Access for GDS Files
//
// cloud_stream.h: Common cloud stream interface with block cache
//
// Copyright (C) 2026    Xiuwen Zheng
//
// This file is part of gdscloud.
// LGPL-3 License
// ===========================================================

#ifndef GDSCLOUD_CLOUD_STREAM_H
#define GDSCLOUD_CLOUD_STREAM_H

#include <stdlib.h>
#include <string.h>
#include <curl/curl.h>

#ifndef _WIN32
#include <unistd.h>
#include <sys/types.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif


// =====================================================================
// Block cache configuration
// =====================================================================

/// Default block size: 1 MB
#define CLOUD_BLOCK_SIZE        (1024 * 1024)
/// Default max cache size: 64 MB
#define CLOUD_MAX_CACHE_SIZE    (64 * 1024 * 1024)
/// Maximum URL length
#define CLOUD_MAX_URL_LEN       4096
/// Max endpoint length: scheme + host + path (path itself may be CLOUD_MAX_URL_LEN)
#define CLOUD_MAX_ENDPOINT_LEN  (CLOUD_MAX_URL_LEN + 1024)
/// Maximum credential string length
#define CLOUD_MAX_CRED_LEN      1024
/// Maximum error message length
#define CLOUD_MAX_ERROR_LEN     4096
// Host-specific strings: the defaults describe the R package; a host that
// links the cloud core without R (e.g. a C library) defines its own at
// compile time

/// HTTP User-Agent sent with every cloud request (identifies this client
/// rather than relying on the default libcurl user agent)
#ifndef GDSCLOUD_USER_AGENT
#define GDSCLOUD_USER_AGENT \
	"gdscloud (R package; +https://bioconductor.org/packages/gdscloud)"
#endif

/// Where the user configures each provider, as named in the hints of
/// error messages, e.g. "see gdsCloudConfigS3()"
#ifndef GDSCLOUD_CONFIG_S3
#define GDSCLOUD_CONFIG_S3        "gdsCloudConfigS3()"
#endif
#ifndef GDSCLOUD_CONFIG_GCS
#define GDSCLOUD_CONFIG_GCS       "gdsCloudConfigGCS()"
#endif
#ifndef GDSCLOUD_CONFIG_AZURE
#define GDSCLOUD_CONFIG_AZURE     "gdsCloudConfigAzure()"
#endif

/// Other places the host reads the Azure storage account name from, named
/// when it is missing ("" if none)
#ifndef GDSCLOUD_AZURE_ACCOUNT_FALLBACK
#define GDSCLOUD_AZURE_ACCOUNT_FALLBACK \
	" or the AZURE_STORAGE_ACCOUNT environment variable"
#endif


// =====================================================================
// Cache block structure (LRU linked list)
// =====================================================================

typedef struct CacheBlock {
	long long offset;           // file offset this block covers
	long long valid_size;       // actual valid bytes in this block
	unsigned char *data;        // block data buffer (CLOUD_BLOCK_SIZE)
	struct CacheBlock *prev;    // LRU: more recently used
	struct CacheBlock *next;    // LRU: less recently used
} CacheBlock;

typedef struct BlockCache {
	CacheBlock *head;           // most recently used
	CacheBlock *tail;           // least recently used
	int num_blocks;             // current number of blocks
	int max_blocks;             // max blocks allowed
	long long block_size;       // size of each block
	long long total_hits;       // cache hit count
	long long total_misses;     // cache miss count
} BlockCache;


// =====================================================================
// Backend vtable (implemented by the generic curl backend, curl_backend.c)
// =====================================================================

struct CloudStream;

typedef struct CloudBackend {
	/// Read a byte range for the stream; return bytes read, or -1 on error
	long long (*read_range)(void *backend_data, struct CloudStream *cs,
		long long offset, long long length, unsigned char *buffer);
	/// Get total file size; return size, or -1 on error
	long long (*get_size)(void *backend_data, struct CloudStream *cs);
	/// Return a backend with its own connection for another thread, using the
	/// credentials of `backend_data` (closed after the returned one), or NULL
	void *(*clone)(void *backend_data);
	/// Free backend resources
	void (*close)(void *backend_data);
	/// Get last error message; may return NULL or empty string
	const char *(*get_last_error)(void *backend_data);
} CloudBackend;


// =====================================================================
// Cloud stream structure (passed as user_data to gdsfmt callbacks)
//
// A stream is used by one thread at a time. cloud_stream_clone() gives
// another thread its own stream of the same file: a clone has its own
// position and connection, and uses the block cache of the original stream
// (its `owner`), so a block is downloaded once and the cache does not grow
// with the number of threads.
// =====================================================================

struct CloudShared;   // what the threads share, defined in cloud_stream.c

typedef struct CloudStream {
	char url[CLOUD_MAX_URL_LEN];    // resolved HTTP(S) URL
	long long file_size;             // total file size (-1 if unknown)
	long long position;              // current read position
	BlockCache cache;                // block cache (empty in a clone)
	CloudBackend backend;            // backend function pointers
	void *backend_data;              // backend-specific state
	char last_error[CLOUD_MAX_ERROR_LEN];  // last error message
	struct CloudStream *owner;       // the original stream, or itself
	struct CloudShared *shared;      // the same in the owner and its clones
#ifndef _WIN32
	pid_t creator_pid;               // pid at creation time (fork detection)
#endif
} CloudStream;


// =====================================================================
// Cloud stream API
// =====================================================================

/// Create a new cloud stream
CloudStream *cloud_stream_create(const char *url,
	CloudBackend *backend, void *backend_data,
	long long block_size, long long max_cache_size);

/// Create a stream of the same file for another thread, starting from the
/// beginning; return NULL on failure. The owner is freed when it and all of
/// its clones are closed.
CloudStream *cloud_stream_clone(CloudStream *cs);

/// Read from the cloud stream (updates position)
long long cloud_stream_read(CloudStream *cs, void *buffer, long long count);

/// Seek within the cloud stream
long long cloud_stream_seek(CloudStream *cs, long long offset, int origin);

/// Get the file size
long long cloud_stream_getsize(CloudStream *cs);

/// Close and free the cloud stream
void cloud_stream_close(CloudStream *cs);

/// Get the last error message (empty string if none)
const char *cloud_stream_get_last_error(CloudStream *cs);

/// Format a cloud backend error message (helper for backends)
void cloud_format_error(char *out, size_t out_size,
	const char *prefix, const char *endpoint,
	CURLcode res, long http_code,
	const unsigned char *body, long long body_len);


// =====================================================================
// Transfer setup shared by the backends: timeouts, user interrupts and
// the CA bundle
//
// Without timeouts a stalled connection blocks forever. cloud_curl_setup()
// installs a connect timeout, a low-speed timeout and a progress callback
// that polls for a pending user interrupt through `cloud_interrupt_hook`
// and aborts the transfer; cloud_transfer_interrupted() turns that abort
// into an error message.
// =====================================================================

/// Set by the host (e.g. the R glue): returns 1 if a user interrupt is
/// pending, without unwinding the C stack, so that the transfer is aborted
/// and reported through the normal error path; NULL (the default) never
/// interrupts. It is called in each thread reading a stream: a thread which
/// can only see that an interrupt is pending, but not handle it, returns 2.
/// An interrupt found in one thread stops the others reading the same file
extern int (*cloud_interrupt_hook)(void);

/// Return 1 if reading the stream should stop because of a user interrupt
int cloud_stream_interrupted(CloudStream *cs);

typedef struct CloudTransfer {
	CloudStream *stream;         // the stream being read
	int interrupted;             // set by the progress callback / back-off sleep
} CloudTransfer;

/// Set the timeouts used by cloud_curl_setup() (seconds; <= 0 keeps the
/// current value). `low_speed_time`: abort when < 1 byte/s for this long.
void cloud_set_timeouts(long connect_timeout, long low_speed_time);

/// Set the maximum number of retries for transient failures (< 0 keeps
/// the current value; 0 disables retrying)
void cloud_set_max_retries(int max_retries);

/// Set the CA certificate bundle (a PEM file) used by cloud_curl_setup() to
/// verify TLS peers, e.g., for a libcurl bundled with a Python wheel whose
/// built-in path does not exist on this system; NULL or "" (the default)
/// keeps the libcurl default. Returns 0 on success, -1 if out of memory.
int cloud_set_ca_bundle(const char *path);

/// Total number of retried requests since the package was loaded
long long cloud_total_retries(void);

/// Retry decision after one curl_easy_perform(). Transient failures
/// (connection reset, timeout, HTTP 408/429/5xx) are retried with
/// exponential back-off (0.5 s doubling up to 8 s), at most the configured
/// number of times. Returns 1 if the caller should perform the request
/// again (the back-off sleep has already happened), 0 to stop. The sleep
/// is interruptible; on interrupt `tr->interrupted` is set and 0 returned.
int cloud_should_retry(CloudTransfer *tr, CURLcode res, CURL *curl,
	int attempt);

/// Apply timeouts and the interrupt-checking progress callback to `curl`
/// (call after curl_easy_reset() and before curl_easy_perform())
void cloud_curl_setup(CURL *curl, CloudTransfer *tr, CloudStream *cs);

/// After the transfer: if it was aborted by a user interrupt (during the
/// transfer or a back-off sleep), write a message into `err` and return 1;
/// otherwise 0
int cloud_transfer_interrupted(const CloudTransfer *tr, CURLcode res,
	const char *prefix, char *err, size_t err_size);


// =====================================================================
// Block cache API (internal)
// =====================================================================

void cache_init(BlockCache *bc, long long block_size, long long max_cache_size);
void cache_free(BlockCache *bc);
CacheBlock *cache_get(BlockCache *bc, long long offset);
CacheBlock *cache_put(BlockCache *bc, long long offset, const unsigned char *data,
	long long valid_size);
void cache_clear_all(BlockCache *bc);


// =====================================================================
// Global cache size setting
// =====================================================================

/// Set the default max cache size for new streams (in bytes)
void gdscloud_set_max_cache_size(long long size);
/// Get the current default max cache size
long long gdscloud_get_max_cache_size(void);


// =====================================================================
// Fork safety (Unix only)
// =====================================================================

/// Initialize fork tracking (call once after curl_global_init)
void cloud_init_fork_tracking(void);

/// Check if we are in a forked child; if so, reinitialize libcurl once.
void cloud_check_fork(void);


#ifdef __cplusplus
}
#endif

#endif /* GDSCLOUD_CLOUD_STREAM_H */
