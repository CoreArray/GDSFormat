// ===========================================================
// gdscloud: Cloud Storage Access for GDS Files
//
// cloud_stream.c: Common cloud stream implementation with LRU block cache
//
// Copyright (C) 2026    Xiuwen Zheng
//
// This file is part of gdscloud.
// LGPL-3 License
// ===========================================================

#include "cloud_stream.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#ifdef _WIN32
#include <windows.h>
#ifndef strncasecmp
#define strncasecmp _strnicmp
#endif
#else
#include <strings.h>
#include <unistd.h>
#include <pthread.h>
#include <time.h>
#endif


// =====================================================================
// Mutex and condition variable
// =====================================================================

#ifdef _WIN32

typedef SRWLOCK CloudMutex;
typedef CONDITION_VARIABLE CloudCond;
#define CLOUD_MUTEX_INIT    SRWLOCK_INIT

static void mutex_init(CloudMutex *m) { InitializeSRWLock(m); }
static void mutex_done(CloudMutex *m) { (void)m; }
static void mutex_lock(CloudMutex *m) { AcquireSRWLockExclusive(m); }
static void mutex_unlock(CloudMutex *m) { ReleaseSRWLockExclusive(m); }
static void cond_init(CloudCond *c) { InitializeConditionVariable(c); }
static void cond_done(CloudCond *c) { (void)c; }
static void cond_broadcast(CloudCond *c) { WakeAllConditionVariable(c); }
/// wait for at most 0.1 second
static void cond_wait(CloudCond *c, CloudMutex *m)
{
	SleepConditionVariableSRW(c, m, 100, 0);
}

#else

typedef pthread_mutex_t CloudMutex;
typedef pthread_cond_t CloudCond;
#define CLOUD_MUTEX_INIT    PTHREAD_MUTEX_INITIALIZER

static void mutex_init(CloudMutex *m) { pthread_mutex_init(m, NULL); }
static void mutex_done(CloudMutex *m) { pthread_mutex_destroy(m); }
static void mutex_lock(CloudMutex *m) { pthread_mutex_lock(m); }
static void mutex_unlock(CloudMutex *m) { pthread_mutex_unlock(m); }
static void cond_init(CloudCond *c) { pthread_cond_init(c, NULL); }
static void cond_done(CloudCond *c) { pthread_cond_destroy(c); }
static void cond_broadcast(CloudCond *c) { pthread_cond_broadcast(c); }
/// wait for at most 0.1 second
static void cond_wait(CloudCond *c, CloudMutex *m)
{
	struct timespec t;
	clock_gettime(CLOCK_REALTIME, &t);
	t.tv_nsec += 100000000L;
	if (t.tv_nsec >= 1000000000L) { t.tv_sec++; t.tv_nsec -= 1000000000L; }
	pthread_cond_timedwait(c, m, &t);
}

#endif

/// for the global variables changed while reading
static CloudMutex g_lock = CLOUD_MUTEX_INIT;


// =====================================================================
// What a stream and its clones share
// =====================================================================

/// a block being downloaded by one of the threads
typedef struct CloudFetch {
	long long offset;
	struct CloudFetch *next;
} CloudFetch;

typedef struct CloudShared {
	CloudMutex lock;        // for the members below, the cache and file_size
	CloudCond cond;         // signaled when a download has finished
	int num_streams;        // the number of streams, including the owner
	int interrupted;        // 0: no, 1: not reported by the owner yet, 2: yes
	CloudFetch *fetching;   // the blocks being downloaded
	void **idle;            // the connections of the closed clones, for new ones
	int num_idle;
} CloudShared;


// =====================================================================
// Fork safety (Unix only)
// =====================================================================

#ifndef _WIN32
static pid_t g_curl_init_pid = 0;
#endif

void cloud_init_fork_tracking(void)
{
#ifndef _WIN32
	g_curl_init_pid = getpid();
#endif
}

void cloud_check_fork(void)
{
#ifndef _WIN32
	pid_t cur_pid = getpid();
	mutex_lock(&g_lock);
	if (g_curl_init_pid != 0 && cur_pid != g_curl_init_pid)
	{
		// We are in a forked child process.
		// Re-initialize libcurl global state (safe to call again per docs).
		curl_global_init(CURL_GLOBAL_ALL);
		g_curl_init_pid = cur_pid;
	}
	mutex_unlock(&g_lock);
#endif
}


// =====================================================================
// Global default cache size
// =====================================================================

static long long g_max_cache_size = CLOUD_MAX_CACHE_SIZE;

void gdscloud_set_max_cache_size(long long size)
{
	if (size > 0)
		g_max_cache_size = size;
}

long long gdscloud_get_max_cache_size(void)
{
	return g_max_cache_size;
}


// =====================================================================
// Block cache implementation (LRU doubly-linked list)
// =====================================================================

void cache_init(BlockCache *bc, long long block_size, long long max_cache_size)
{
	bc->head = NULL;
	bc->tail = NULL;
	bc->num_blocks = 0;
	bc->block_size = (block_size > 0) ? block_size : CLOUD_BLOCK_SIZE;
	bc->max_blocks = (int)(max_cache_size / bc->block_size);
	if (bc->max_blocks < 1) bc->max_blocks = 1;
	bc->total_hits = 0;
	bc->total_misses = 0;
}

void cache_free(BlockCache *bc)
{
	CacheBlock *cur = bc->head;
	while (cur)
	{
		CacheBlock *next = cur->next;
		free(cur->data);
		free(cur);
		cur = next;
	}
	bc->head = bc->tail = NULL;
	bc->num_blocks = 0;
}

/// Move a block to the head of the LRU list (most recently used)
static void cache_promote(BlockCache *bc, CacheBlock *block)
{
	if (block == bc->head) return;  // already at head

	// unlink from current position
	if (block->prev) block->prev->next = block->next;
	if (block->next) block->next->prev = block->prev;
	if (block == bc->tail) bc->tail = block->prev;

	// insert at head
	block->prev = NULL;
	block->next = bc->head;
	if (bc->head) bc->head->prev = block;
	bc->head = block;
	if (!bc->tail) bc->tail = block;
}

/// Evict the least recently used block (tail)
static void cache_evict(BlockCache *bc)
{
	if (!bc->tail) return;
	CacheBlock *victim = bc->tail;
	if (victim->prev)
		victim->prev->next = NULL;
	else
		bc->head = NULL;
	bc->tail = victim->prev;
	free(victim->data);
	free(victim);
	bc->num_blocks--;
}

CacheBlock *cache_get(BlockCache *bc, long long offset)
{
	// linear search (sufficient for typical cache sizes of ~64 blocks)
	CacheBlock *cur = bc->head;
	while (cur)
	{
		if (cur->offset == offset)
		{
			cache_promote(bc, cur);
			bc->total_hits++;
			return cur;
		}
		cur = cur->next;
	}
	bc->total_misses++;
	return NULL;
}

CacheBlock *cache_put(BlockCache *bc, long long offset,
	const unsigned char *data, long long valid_size)
{
	// evict if at capacity
	while (bc->num_blocks >= bc->max_blocks)
		cache_evict(bc);

	// allocate new block
	CacheBlock *block = (CacheBlock *)calloc(1, sizeof(CacheBlock));
	if (!block) return NULL;
	block->data = (unsigned char *)malloc(bc->block_size);
	if (!block->data)
	{
		free(block);
		return NULL;
	}

	block->offset = offset;
	block->valid_size = valid_size;
	memcpy(block->data, data, (size_t)valid_size);

	// insert at head
	block->prev = NULL;
	block->next = bc->head;
	if (bc->head) bc->head->prev = block;
	bc->head = block;
	if (!bc->tail) bc->tail = block;
	bc->num_blocks++;

	return block;
}

void cache_clear_all(BlockCache *bc)
{
	long long bs = bc->block_size;
	int mb = bc->max_blocks;
	cache_free(bc);
	bc->block_size = bs;
	bc->max_blocks = mb;
	bc->total_hits = 0;
	bc->total_misses = 0;
}


// =====================================================================
// Error formatting helper
// =====================================================================

void cloud_format_error(char *out, size_t out_size,
	const char *prefix, const char *endpoint,
	CURLcode res, long http_code,
	const unsigned char *body, long long body_len)
{
	if (!out || out_size == 0) return;
	out[0] = '\0';

	if (res != CURLE_OK)
	{
		snprintf(out, out_size, "%s: curl error accessing '%s': %s",
			prefix, endpoint, curl_easy_strerror(res));
		return;
	}

	// truncate body at 1024 chars
	if (body && body_len > 0)
	{
		char body_snippet[1025];
		long long copy_len = (body_len > 1024) ? 1024 : body_len;
		memcpy(body_snippet, body, (size_t)copy_len);
		body_snippet[copy_len] = '\0';
		if (body_len > 1024)
		{
			snprintf(out, out_size,
				"%s: HTTP %ld accessing '%s'. Server response: %s... [truncated]",
				prefix, http_code, endpoint, body_snippet);
		} else {
			snprintf(out, out_size,
				"%s: HTTP %ld accessing '%s'. Server response: %s",
				prefix, http_code, endpoint, body_snippet);
		}
	}
	else
	{
		snprintf(out, out_size, "%s: HTTP %ld accessing '%s'",
			prefix, http_code, endpoint);
	}
}


// =====================================================================
// Transfer setup: timeouts, user interrupts and the CA bundle
// =====================================================================

static long g_connect_timeout = 30;   // seconds
static long g_low_speed_time = 60;    // seconds below 1 byte/s before abort
static char *g_ca_bundle = NULL;      // NULL: the libcurl default

void cloud_set_timeouts(long connect_timeout, long low_speed_time)
{
	if (connect_timeout > 0) g_connect_timeout = connect_timeout;
	if (low_speed_time > 0) g_low_speed_time = low_speed_time;
}

int cloud_set_ca_bundle(const char *path)
{
	char *s = NULL;
	if (path && path[0])
	{
		s = (char *)malloc(strlen(path) + 1);
		if (!s) return -1;
		strcpy(s, path);
	}
	free(g_ca_bundle);
	g_ca_bundle = s;
	return 0;
}

int (*cloud_interrupt_hook)(void) = NULL;

int cloud_stream_interrupted(CloudStream *cs)
{
	CloudShared *sh = cs->shared;
	int rv = cloud_interrupt_hook ? cloud_interrupt_hook() : 0;
	mutex_lock(&sh->lock);
	if (rv) sh->interrupted = (rv == 1 && cs != cs->owner) ? 1 : 2;
	rv = (sh->interrupted != 0);
	mutex_unlock(&sh->lock);
	return rv;
}

#if LIBCURL_VERSION_NUM >= 0x072000
static int xferinfo_cb(void *clientp, curl_off_t dltotal, curl_off_t dlnow,
	curl_off_t ultotal, curl_off_t ulnow)
{
	(void)dltotal; (void)dlnow; (void)ultotal; (void)ulnow;
#else
static int xferinfo_cb(void *clientp, double dltotal, double dlnow,
	double ultotal, double ulnow)
{
	(void)dltotal; (void)dlnow; (void)ultotal; (void)ulnow;
#endif
	CloudTransfer *tr = (CloudTransfer *)clientp;
	if (cloud_stream_interrupted(tr->stream))
	{
		tr->interrupted = 1;
		return 1;   // non-zero aborts the transfer
	}
	return 0;
}

void cloud_curl_setup(CURL *curl, CloudTransfer *tr, CloudStream *cs)
{
	tr->stream = cs;
	tr->interrupted = 0;
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, g_connect_timeout);
	curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
	curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, g_low_speed_time);
	if (g_ca_bundle) curl_easy_setopt(curl, CURLOPT_CAINFO, g_ca_bundle);
	curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
#if LIBCURL_VERSION_NUM >= 0x072000
	curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, xferinfo_cb);
	curl_easy_setopt(curl, CURLOPT_XFERINFODATA, tr);
#else
	curl_easy_setopt(curl, CURLOPT_PROGRESSFUNCTION, xferinfo_cb);
	curl_easy_setopt(curl, CURLOPT_PROGRESSDATA, tr);
#endif
}

int cloud_transfer_interrupted(const CloudTransfer *tr, CURLcode res,
	const char *prefix, char *err, size_t err_size)
{
	(void)res;
	if (tr->interrupted)
	{
		snprintf(err, err_size, "%s: transfer interrupted by the user", prefix);
		return 1;
	}
	return 0;
}


// =====================================================================
// Retries with exponential back-off
// =====================================================================

static int g_max_retries = 3;
static long long g_total_retries = 0;

void cloud_set_max_retries(int max_retries)
{
	if (max_retries >= 0) g_max_retries = max_retries;
}

long long cloud_total_retries(void)
{
	mutex_lock(&g_lock);
	long long n = g_total_retries;
	mutex_unlock(&g_lock);
	return n;
}

static int curl_error_is_transient(CURLcode res)
{
	switch (res)
	{
		case CURLE_COULDNT_CONNECT:
		case CURLE_OPERATION_TIMEDOUT:
		case CURLE_SSL_CONNECT_ERROR:
		case CURLE_SEND_ERROR:
		case CURLE_RECV_ERROR:
		case CURLE_PARTIAL_FILE:
		case CURLE_GOT_NOTHING:
#ifdef CURLE_HTTP2
		case CURLE_HTTP2:
#endif
#ifdef CURLE_HTTP2_STREAM
		case CURLE_HTTP2_STREAM:
#endif
			return 1;
		default:
			return 0;
	}
}

static int http_status_is_transient(long code)
{
	return code == 408 || code == 429 || code == 500 || code == 502 ||
		code == 503 || code == 504;
}

static void sleep_ms(int ms)
{
#ifdef _WIN32
	Sleep((DWORD)ms);
#else
	usleep((useconds_t)ms * 1000);
#endif
}

/// sleep for `ms` milliseconds in small steps; return 1 if interrupted
static int interruptible_sleep(CloudStream *cs, int ms)
{
	while (ms > 0)
	{
		int step = (ms < 100) ? ms : 100;
		sleep_ms(step);
		ms -= step;
		if (cloud_stream_interrupted(cs)) return 1;
	}
	return 0;
}

int cloud_should_retry(CloudTransfer *tr, CURLcode res, CURL *curl,
	int attempt)
{
	if (tr->interrupted || attempt >= g_max_retries) return 0;

	int transient;
	if (res != CURLE_OK)
	{
		transient = curl_error_is_transient(res);
	} else {
		long http_code = 0;
		curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
		transient = http_status_is_transient(http_code);
	}
	if (!transient) return 0;

	// 0.5 s, 1 s, 2 s, 4 s, 8 s, 8 s, ...
	int backoff_ms = 500 << ((attempt < 4) ? attempt : 4);
	if (interruptible_sleep(tr->stream, backoff_ms))
	{
		tr->interrupted = 1;
		return 0;
	}
	mutex_lock(&g_lock);
	g_total_retries++;
	mutex_unlock(&g_lock);
	return 1;
}


// =====================================================================
// Cloud stream implementation
// =====================================================================

CloudStream *cloud_stream_create(const char *url,
	CloudBackend *backend, void *backend_data,
	long long block_size, long long max_cache_size)
{
	CloudStream *cs = (CloudStream *)calloc(1, sizeof(CloudStream));
	if (!cs) return NULL;
	CloudShared *sh = (CloudShared *)calloc(1, sizeof(CloudShared));
	if (!sh)
	{
		free(cs);
		return NULL;
	}
	mutex_init(&sh->lock);
	cond_init(&sh->cond);
	sh->num_streams = 1;
	cs->owner = cs;
	cs->shared = sh;

	// copy URL
	strncpy(cs->url, url, CLOUD_MAX_URL_LEN - 1);
	cs->url[CLOUD_MAX_URL_LEN - 1] = '\0';

	cs->file_size = -1;  // unknown until first query
	cs->position = 0;
	cs->backend = *backend;
	cs->backend_data = backend_data;

#ifndef _WIN32
	cs->creator_pid = getpid();
#endif

	// initialize cache
	if (block_size <= 0) block_size = CLOUD_BLOCK_SIZE;
	if (max_cache_size <= 0) max_cache_size = g_max_cache_size;
	cache_init(&cs->cache, block_size, max_cache_size);

	return cs;
}

CloudStream *cloud_stream_clone(CloudStream *cs)
{
	if (!cs || !cs->backend.clone) return NULL;
	CloudStream *own = cs->owner;
	CloudShared *sh = own->shared;
	CloudStream *s = (CloudStream *)calloc(1, sizeof(CloudStream));
	if (!s) return NULL;
	memcpy(s->url, own->url, sizeof(s->url));
	s->file_size = -1;  // see that of the owner
	s->backend = own->backend;
	s->owner = own;
	s->shared = sh;
#ifndef _WIN32
	s->creator_pid = getpid();
#endif

	// use a connection which is still open, if any
	mutex_lock(&sh->lock);
	if (sh->num_idle > 0) s->backend_data = sh->idle[--sh->num_idle];
	mutex_unlock(&sh->lock);
	if (!s->backend_data)
		s->backend_data = own->backend.clone(own->backend_data);
	if (!s->backend_data)
	{
		free(s);
		return NULL;
	}

	mutex_lock(&sh->lock);
	sh->num_streams++;
	sh->interrupted = 0;
	mutex_unlock(&sh->lock);
	return s;
}

/// Set the error message of the stream
static void set_error(CloudStream *cs, const char *msg)
{
	snprintf(cs->last_error, sizeof(cs->last_error), "%s", msg);
}

/// Copy the error message of the backend to the stream
static void copy_error(CloudStream *cs)
{
	if (!cs->backend.get_last_error) return;
	const char *err = cs->backend.get_last_error(cs->backend_data);
	if (err && err[0]) set_error(cs, err);
}

/// Called before reading, return 0 if it should stop because of an interrupt
static int begin_read(CloudStream *cs)
{
	CloudStream *own = cs->owner;
	CloudShared *sh = own->shared;
	mutex_lock(&sh->lock);
#ifndef _WIN32
	// Fork detection: if we are in a child process, clear stale cache
	// and force re-query of file size through the fresh CURL handle.
	if (own->creator_pid != 0 && getpid() != own->creator_pid)
	{
		cache_clear_all(&own->cache);
		own->file_size = -1;
		own->creator_pid = getpid();
	}
#endif
	// the owner gives the error of an interrupt once, and its clones stop until
	// it reads again
	int stop = (sh->interrupted == 1) || (sh->interrupted && cs != own);
	if (cs == own) sh->interrupted = stop ? 2 : 0;
	mutex_unlock(&sh->lock);
	if (stop) set_error(cs, "transfer interrupted by the user");
	return !stop;
}

/// Get a block from the cache, or download it; return NULL on failure. The
/// lock should be held by the caller, and it is released during a download.
static CacheBlock *get_block(CloudStream *cs, long long offset,
	long long file_size)
{
	BlockCache *bc = &cs->owner->cache;
	CloudShared *sh = cs->shared;

	// wait if another thread is downloading it
	for (;;)
	{
		CloudFetch *p = sh->fetching;
		while (p && p->offset != offset) p = p->next;
		if (!p) break;
		cond_wait(&sh->cond, &sh->lock);
		mutex_unlock(&sh->lock);
		int stop = cloud_stream_interrupted(cs);
		mutex_lock(&sh->lock);
		if (stop)
		{
			set_error(cs, "transfer interrupted by the user");
			return NULL;
		}
	}
	CacheBlock *blk = cache_get(bc, offset);
	if (blk) return blk;

	// fetch from backend
	CloudFetch self;
	self.offset = offset;
	self.next = sh->fetching;
	sh->fetching = &self;
	mutex_unlock(&sh->lock);

	long long fetch_size = bc->block_size;
	if (offset + fetch_size > file_size) fetch_size = file_size - offset;
	long long got = -1;
	unsigned char *tmpbuf = (unsigned char *)malloc((size_t)fetch_size);
	if (tmpbuf)
	{
		got = cs->backend.read_range(cs->backend_data, cs, offset, fetch_size,
			tmpbuf);
		if (got <= 0) copy_error(cs);
	}

	mutex_lock(&sh->lock);
	if (got > 0)
	{
		// the limit of the cache should allow two blocks for each thread, so
		// they do not remove the blocks in use from the cache
		const int max_blocks = bc->max_blocks;
		if (sh->num_streams > 1 && max_blocks < 2 * sh->num_streams)
			bc->max_blocks = 2 * sh->num_streams;
		blk = cache_put(bc, offset, tmpbuf, got);
		bc->max_blocks = max_blocks;
	}
	CloudFetch **pp = &sh->fetching;
	while (*pp != &self) pp = &(*pp)->next;
	*pp = self.next;
	cond_broadcast(&sh->cond);
	free(tmpbuf);
	return blk;
}

long long cloud_stream_read(CloudStream *cs, void *buffer, long long count)
{
	if (!cs || count <= 0) return 0;
	if (!begin_read(cs)) return -1;
	CloudShared *sh = cs->shared;

	// ensure file size is known
	const long long file_size = cloud_stream_getsize(cs);
	if (file_size < 0) return -1;

	// clamp to remaining bytes
	if (cs->position >= file_size) return 0;
	if (cs->position + count > file_size)
		count = file_size - cs->position;

	long long total_read = 0;
	unsigned char *out = (unsigned char *)buffer;
	const long long block_size = cs->owner->cache.block_size;

	while (count > 0)
	{
		// which cache block does position fall in?
		long long block_offset = (cs->position / block_size) * block_size;
		long long offset_in_block = cs->position - block_offset;

		mutex_lock(&sh->lock);
		CacheBlock *blk = get_block(cs, block_offset, file_size);
		if (!blk)
		{
			mutex_unlock(&sh->lock);
			return (total_read > 0 && !cloud_stream_interrupted(cs)) ?
				total_read : -1;
		}
		// copy available bytes from this block
		long long avail = blk->valid_size - offset_in_block;
		if (avail > count) avail = count;
		if (avail > 0)
			memcpy(out, blk->data + offset_in_block, (size_t)avail);
		mutex_unlock(&sh->lock);

		if (avail <= 0) break;
		out += avail;
		cs->position += avail;
		total_read += avail;
		count -= avail;
	}

	return total_read;
}

long long cloud_stream_seek(CloudStream *cs, long long offset, int origin)
{
	if (!cs) return -1;

	long long new_pos;
	switch (origin)
	{
		case 0:  // soBeginning
			new_pos = offset;
			break;
		case 1:  // soCurrent
			new_pos = cs->position + offset;
			break;
		case 2:  // soEnd
			new_pos = cloud_stream_getsize(cs);
			if (new_pos < 0) return -1;
			new_pos += offset;
			break;
		default:
			return -1;
	}

	if (new_pos < 0) new_pos = 0;
	cs->position = new_pos;
	return cs->position;
}

long long cloud_stream_getsize(CloudStream *cs)
{
	if (!cs) return -1;
	CloudStream *own = cs->owner;
	CloudShared *sh = own->shared;
	mutex_lock(&sh->lock);
	long long size = own->file_size;
	mutex_unlock(&sh->lock);
	if (size < 0)
	{
		size = cs->backend.get_size(cs->backend_data, cs);
		if (size >= 0)
		{
			mutex_lock(&sh->lock);
			own->file_size = size;
			mutex_unlock(&sh->lock);
		} else
			copy_error(cs);
	}
	return size;
}

const char *cloud_stream_get_last_error(CloudStream *cs)
{
	if (!cs) return "";
	return cs->last_error;
}

void cloud_stream_close(CloudStream *cs)
{
	if (!cs) return;
	CloudStream *own = cs->owner;
	CloudShared *sh = own->shared;

	mutex_lock(&sh->lock);
	const int n = --sh->num_streams;
	if (cs != own)
	{
		// keep the connection for a new clone
		void **p = (void **)realloc(sh->idle,
			sizeof(void *) * (size_t)(sh->num_idle + 1));
		if (p)
		{
			sh->idle = p;
			sh->idle[sh->num_idle++] = cs->backend_data;
		} else
			cs->backend.close(cs->backend_data);
	}
	mutex_unlock(&sh->lock);
	if (cs != own) free(cs);
	if (n > 0) return;

	// the last one
	for (int i = 0; i < sh->num_idle; i++)
		own->backend.close(sh->idle[i]);
	if (own->backend.close)
		own->backend.close(own->backend_data);
	cache_free(&own->cache);
	free(sh->idle);
	cond_done(&sh->cond);
	mutex_done(&sh->lock);
	free(sh);
	free(own);
}
