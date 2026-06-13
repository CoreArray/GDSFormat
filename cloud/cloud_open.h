/*
 * cloud_open.h -- internal C++ entry point for opening a GDS file from a
 * cloud URL. Implemented in cloud_open.cpp; called by the C API.
 *
 * Part of libcorearray. LGPL-2.1.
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

} /* namespace CoreArray */

#endif /* COREARRAY_CLOUD_OPEN_H_ */
