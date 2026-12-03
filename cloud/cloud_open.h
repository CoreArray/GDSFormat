/*
 * cloud_open.h -- internal C++ entry point for opening a GDS file from a
 * cloud URL. Implemented in cloud_open.cpp; called by the C API.
 *
 * Part of libcorearray. LGPL-3.
 */
#ifndef COREARRAY_CLOUD_OPEN_H_
#define COREARRAY_CLOUD_OPEN_H_

#include <string>
#include "corearray.h"   /* gds_cloud_options_t */

namespace CoreArray {

class CdGDSFile;

/* Open a read-only GDS file from a cloud URL (http(s)://, s3://, gs://,
 * az://). `opt` may be NULL for anonymous access and default cache size.
 * Returns NULL on failure with `err` set to a human-readable message. */
CdGDSFile *OpenCloudGDS(const char *url, const gds_cloud_options_t *opt,
    std::string &err);

/* Process-wide transfer settings, wrapping the vendored cloud core; see
 * gds_cloud_set_timeouts() etc. in corearray.h. */
void SetCloudTimeouts(long connect_timeout, long low_speed_time);
void SetCloudMaxRetries(int max_retries);
bool SetCloudCABundle(const char *path);   /* false if out of memory */

} /* namespace CoreArray */

#endif /* COREARRAY_CLOUD_OPEN_H_ */
