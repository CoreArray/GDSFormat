/*
 * cloud_open.cpp -- CoreArray-native glue for opening a GDS file from a cloud
 * URL. This replaces the R/SEXP glue in gdscloud's gdscloud.cpp: it wires the
 * vendored cloud stream (cloud_stream.c + the libcurl backends) to CoreArray's
 * CdCallbackStream and opens a read-only CdGDSFile from it.
 *
 * Supported schemes: http://, https://, s3://, gs://, az://
 *
 * Part of libcorearray. LGPL-2.1.
 */
#include <CoreArray/CoreArray.h>
#include "cloud_stream.h"
#include "corearray.h"

#include <string>
#include <cstring>

using namespace CoreArray;

/* Backends are implemented in the vendored C files. */
extern "C" {

typedef struct HTTPBackendData HTTPBackendData;
HTTPBackendData *http_backend_create(const char *url, const char *auth_header);
extern CloudBackend http_backend_vtable;

typedef struct S3BackendData S3BackendData;
S3BackendData *s3_backend_create(const char *s3_url, const char *access_key,
    const char *secret_key, const char *region, const char *session_token);
extern CloudBackend s3_backend_vtable;

typedef struct GCSBackendData GCSBackendData;
GCSBackendData *gcs_backend_create(const char *gs_url, const char *access_token);
extern CloudBackend gcs_backend_vtable;

typedef struct AzureBackendData AzureBackendData;
AzureBackendData *azure_backend_create(const char *az_url,
    const char *account_name, const char *account_key, const char *sas_token);
extern CloudBackend azure_backend_vtable;

} /* extern "C" */

namespace {

/* ---- gdsfmt-style stream callbacks over a CloudStream ------------------- */
ssize_t cb_read(void *ud, void *buf, ssize_t count)
{
    CloudStream *cs = (CloudStream *)ud;
    long long r = cloud_stream_read(cs, buf, (long long)count);
    if (r < 0)
    {
        const char *e = cloud_stream_get_last_error(cs);
        throw ErrCoreArray(e && e[0] ? e : "cloud stream read error");
    }
    return (ssize_t)r;
}

C_Int64 cb_seek(void *ud, C_Int64 offset, int origin)
{
    return cloud_stream_seek((CloudStream *)ud, offset, origin);
}

C_Int64 cb_getsize(void *ud)
{
    CloudStream *cs = (CloudStream *)ud;
    long long r = cloud_stream_getsize(cs);
    if (r < 0)
    {
        const char *e = cloud_stream_get_last_error(cs);
        throw ErrCoreArray(e && e[0] ? e : "cloud stream get-size error");
    }
    return r;
}

void cb_close(void *ud)
{
    cloud_stream_close((CloudStream *)ud);
}

/* Build a CloudStream for the URL/options, or return NULL with *err set. */
CloudStream *make_stream(const char *url, const gds_cloud_options_t *opt,
    std::string &err)
{
    long long cache = 0;
    if (opt && opt->cache_size_mb > 0)
        cache = (long long)(opt->cache_size_mb * 1024 * 1024);

    void *backend_data = NULL;
    CloudBackend *vtable = NULL;

    if (!std::strncmp(url, "http://", 7) || !std::strncmp(url, "https://", 8))
    {
        backend_data = http_backend_create(url,
            opt ? opt->http_auth_header : NULL);
        vtable = &http_backend_vtable;
    }
    else if (!std::strncmp(url, "s3://", 5))
    {
        backend_data = s3_backend_create(url,
            opt ? opt->s3_access_key : NULL,
            opt ? opt->s3_secret_key : NULL,
            opt ? opt->s3_region : NULL,
            opt ? opt->s3_session_token : NULL);
        vtable = &s3_backend_vtable;
    }
    else if (!std::strncmp(url, "gs://", 5))
    {
        backend_data = gcs_backend_create(url,
            opt ? opt->gcs_access_token : NULL);
        vtable = &gcs_backend_vtable;
    }
    else if (!std::strncmp(url, "az://", 5))
    {
        backend_data = azure_backend_create(url,
            opt ? opt->azure_account : NULL,
            opt ? opt->azure_key : NULL,
            opt ? opt->azure_sas : NULL);
        vtable = &azure_backend_vtable;
    }
    else
    {
        err = std::string("unsupported cloud URL scheme: ") + url;
        return NULL;
    }

    if (!backend_data)
    {
        err = std::string("failed to create cloud backend for ") + url;
        return NULL;
    }

    CloudStream *cs = cloud_stream_create(url, vtable, backend_data,
        CLOUD_BLOCK_SIZE, cache);
    if (!cs)
    {
        vtable->close(backend_data);
        err = std::string("failed to create cloud stream for ") + url;
        return NULL;
    }
    return cs;
}

} /* anonymous namespace */

namespace CoreArray {

/* Open a read-only GDS file from a cloud URL. Returns NULL with *err set on
 * failure. Declared in cloud_open.h and used by the C API. */
CdGDSFile *OpenCloudGDS(const char *url, const gds_cloud_options_t *opt,
    std::string &err)
{
    RegisterClass();  // ensure CoreArray classes are registered

    CloudStream *cs = make_stream(url, opt, err);
    if (!cs) return NULL;

    // Fail fast with a clear message if the object is not reachable.
    if (cloud_stream_getsize(cs) < 0)
    {
        const char *e = cloud_stream_get_last_error(cs);
        err = (e && e[0]) ? std::string(e)
                          : (std::string("cannot access ") + url);
        cloud_stream_close(cs);
        return NULL;
    }

    CdGDSFile *file = NULL;
    try {
        file = new CdGDSFile;
        // CdCallbackStream owns `cs` via cb_close; CdGDSFile holds a ref to the
        // stream, so the stream (and cs) live until the file is deleted.
        TdAutoRef<CdStream> stream(new CdCallbackStream(
            cb_read, NULL, cb_seek, cb_getsize, NULL, cb_close, cs));
        file->LoadStream(stream.get(), /*ReadOnly*/ true, /*AllowError*/ false);
        return file;
    }
    catch (std::exception &e) {
        err = e.what();
        if (file) delete file; else cloud_stream_close(cs);
        return NULL;
    }
}

} /* namespace CoreArray */
