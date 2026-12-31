/*
 * cloud_open.cpp -- CoreArray-native glue for opening a GDS file from a cloud
 * URL. This replaces the R/SEXP glue in gdscloud's gdscloud.cpp: it wires the
 * vendored cloud stream (cloud_stream.c + the generic libcurl backend and its
 * providers) to CoreArray's CdCallbackStream and opens a read-only CdGDSFile
 * from it.
 *
 * Supported schemes: http://, https://, s3://, gs://, az://
 *
 * Part of libcorearray. LGPL-3.
 */
#include <CoreArray/CoreArray.h>
#include "curl_backend.h"
#include "corearray.h"

#include <string>
#include <cstring>

using namespace CoreArray;

/* Providers are implemented in the vendored C files. Each one only resolves
 * the request URL and adds its authentication headers; curl_backend.c does
 * the transfers. A *_provider_create() returns NULL with a message in `err`
 * on invalid input. */
extern "C" {

extern const CurlProvider http_provider;
void *http_provider_create(const char *url, const char *auth,
    char *err, size_t err_size);

extern const CurlProvider s3_provider;
void *s3_provider_create(const char *url, const char *access_key,
    const char *secret_key, const char *region, const char *session_token,
    const char *endpoint, int path_style, char *err, size_t err_size);

extern const CurlProvider gcs_provider;
void *gcs_provider_create(const char *url, const char *access_token,
    char *err, size_t err_size);

extern const CurlProvider azure_provider;
void *azure_provider_create(const char *url, const char *account_name,
    const char *account_key, const char *sas_token, const char *access_token,
    const char *endpoint_suffix, const char *endpoint,
    char *err, size_t err_size);

} /* extern "C" */

namespace {

/* The providers take "" (not NULL) for an option that is not set. */
inline const char *str_or_empty(const char *s) { return s ? s : ""; }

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

/* a stream of the same file for another thread (see gds_parnode_open()): it
 * has its own connection, and uses the block cache of the original stream */
void *cb_clone(void *ud)
{
    return cloud_stream_clone((CloudStream *)ud);
}

/* Build a CloudStream for the URL/options, or return NULL with *err set. */
CloudStream *make_stream(const char *url, const gds_cloud_options_t *opt,
    std::string &err)
{
    long long cache = 0;
    if (opt && opt->cache_size_mb > 0)
        cache = (long long)(opt->cache_size_mb * 1024 * 1024);

    const gds_cloud_options_t none = gds_cloud_options_t();
    if (!opt) opt = &none;

    const CurlProvider *provider = NULL;
    void *provider_data = NULL;
    char msg[512] = "";

    if (!std::strncmp(url, "http://", 7) || !std::strncmp(url, "https://", 8))
    {
        provider = &http_provider;
        provider_data = http_provider_create(url,
            str_or_empty(opt->http_auth_header), msg, sizeof(msg));
    }
    else if (!std::strncmp(url, "s3://", 5))
    {
        int path_style;   /* as s3_provider_create() expects it */
        switch (opt->s3_path_style)
        {
            case GDS_S3_STYLE_AUTO:           path_style = -1; break;
            case GDS_S3_STYLE_PATH:           path_style =  1; break;
            case GDS_S3_STYLE_VIRTUAL_HOSTED: path_style =  0; break;
            default:
                err = "invalid s3_path_style " +
                    std::to_string(opt->s3_path_style) +
                    " (expected a gds_s3_style_t)";
                return NULL;
        }
        provider = &s3_provider;
        provider_data = s3_provider_create(url,
            str_or_empty(opt->s3_access_key),
            str_or_empty(opt->s3_secret_key),
            str_or_empty(opt->s3_region),
            str_or_empty(opt->s3_session_token),
            str_or_empty(opt->s3_endpoint),
            path_style, msg, sizeof(msg));
    }
    else if (!std::strncmp(url, "gs://", 5))
    {
        provider = &gcs_provider;
        provider_data = gcs_provider_create(url,
            str_or_empty(opt->gcs_access_token), msg, sizeof(msg));
    }
    else if (!std::strncmp(url, "az://", 5))
    {
        provider = &azure_provider;
        provider_data = azure_provider_create(url,
            str_or_empty(opt->azure_account),
            str_or_empty(opt->azure_key),
            str_or_empty(opt->azure_sas),
            str_or_empty(opt->azure_access_token),
            str_or_empty(opt->azure_endpoint_suffix),
            str_or_empty(opt->azure_endpoint),
            msg, sizeof(msg));
    }
    else
    {
        err = std::string("unsupported cloud URL scheme: ") + url;
        return NULL;
    }

    if (!provider_data)
    {
        err = std::string("cannot open '") + url + "': " +
            (msg[0] ? msg : "out of memory");
        return NULL;
    }

    /* takes ownership of provider_data, also when it fails */
    CurlBackendData *bd = curl_backend_create(provider, provider_data);
    if (!bd)
    {
        err = std::string("failed to initialize libcurl for ") + url;
        return NULL;
    }

    CloudStream *cs = cloud_stream_create(url, &curl_backend_vtable, bd,
        CLOUD_BLOCK_SIZE, cache);
    if (!cs)
    {
        curl_backend_vtable.close(bd);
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
        CdCallbackStream *cbs = new CdCallbackStream(
            cb_read, NULL, cb_seek, cb_getsize, NULL, cb_close, cs);
        TdAutoRef<CdStream> stream(cbs);
        // the file can be opened again for other threads
        cbs->SetCloneFn(cb_clone);
        file->LoadStream(stream.get(), /*ReadOnly*/ true, /*AllowError*/ false);
        return file;
    }
    catch (std::exception &e) {
        err = e.what();
        if (file) delete file; else cloud_stream_close(cs);
        return NULL;
    }
}

void SetCloudTimeouts(long connect_timeout, long low_speed_time)
{
    cloud_set_timeouts(connect_timeout, low_speed_time);
}

void SetCloudMaxRetries(int max_retries)
{
    cloud_set_max_retries(max_retries);
}

bool SetCloudCABundle(const char *path)
{
    return cloud_set_ca_bundle(path) == 0;
}

} /* namespace CoreArray */
