/*
 * capi_internal.h -- helpers shared by the C API implementations: the base C
 * API in corearray_capi.cpp and the genetics APIs in genetics/.
 *
 * Internal to the library: this header is not installed.
 *
 * Part of libCoreArray. LGPL-3.
 */
#ifndef COREARRAY_CAPI_INTERNAL_H_
#define COREARRAY_CAPI_INTERNAL_H_

#include "corearray.h"

#include <CoreArray/CoreArray.h>

#include <exception>

namespace CoreArrayCAPI {

/* The thread-local error message returned by gds_last_error(). */
void set_error(const char *msg);
void clear_error();

/* Register the built-in CoreArray classes, once, before a file is opened. */
void ensure_registered();

/* gds_file_t is an opaque handle of a CdGDSFile. */
inline CoreArray::CdGDSFile *as_file(gds_file_t *f)
    { return reinterpret_cast<CoreArray::CdGDSFile *>(f); }
inline gds_file_t *as_handle(CoreArray::CdGDSFile *f)
    { return reinterpret_cast<gds_file_t *>(f); }

} /* namespace CoreArrayCAPI */

/* Wrap the body of an extern "C" function in a try/catch, so that no C++
 * exception crosses the C boundary: an exception sets the error message and
 * returns NULL or -1. */
#define GDS_TRY_PTR(body) \
    try { CoreArrayCAPI::clear_error(); body } \
    catch (std::exception &e) { CoreArrayCAPI::set_error(e.what()); return NULL; } \
    catch (...) { CoreArrayCAPI::set_error("unknown C++ exception"); return NULL; }

#define GDS_TRY_INT(body) \
    try { CoreArrayCAPI::clear_error(); body } \
    catch (std::exception &e) { CoreArrayCAPI::set_error(e.what()); return -1; } \
    catch (...) { CoreArrayCAPI::set_error("unknown C++ exception"); return -1; }

#endif /* COREARRAY_CAPI_INTERNAL_H_ */
