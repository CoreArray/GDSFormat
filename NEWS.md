CHANGES IN VERSION 1.2.1
========

* update the CoreArray engine according to gdsfmt_v1.50.2, which fixes these
  bugs:
  - `gds_set_compression()` on an array with no element in a file opened
    again did not save the new method, and the data appended later could not
    be read
  - `gds_append()` on compressed data in a file opened again seemed to
    succeed, and then closing the file failed; it now gives an error
  - closing a file after a node failed to load crashed
  - a node whose compressed data cannot be decoded (e.g., a damaged header)
    could not be loaded; it is now loaded, and reading its data gives the
    error
  - copying `vl_int` and `vl_uint` arrays in C++ did not work
  - `gds_set_compression()` right after the data of an array were written
    (e.g., by `gds_write_data_sub()`), while they were still in the buffer,
    could damage the data
  - `gds_set_compression()` on an existing `vl_int` or `vl_uint` array lost
    the last part of the data, unless every value took one byte
  - appending data that made the last dimension longer than 2^31-1 saved a
    wrong dimension; it now gives an error before writing any data, and the
    errors in appending name the dimension
  - in C++, resizing, overwriting or appending to a variable-length string
    array could give wrong or unreadable values, and changing the length of a
    `vl_int`, `vl_uint` or sparse array could damage its data
  - in C++, appending an array of at least 65536 elements from another array
    could write the data at a wrong position, and copying a packed real array
    (e.g., `packedreal16`) did not keep its offset and scale
  - `CParallelBase::RunThreads()` ignored the errors in the worker threads,
    and returned without waiting for them if the calling thread had an error;
    it now waits for all threads and then throws the first error

* faster reading of a variable-length string array at many positions that are
  close but not adjacent (e.g., with a selection), according to
  gdsfmt_v1.50.2

* in the C API, the error for compressed data that cannot be written or read
  says to call `gds_set_compression(node, "")` or `gds_finalize(node)` first;
  `gds_append()` and `gds_write_data_sub()` report a file opened read-only


CHANGES IN VERSION 1.2.0 (2026-12-12)
========

* update the CoreArray engine according to gdsfmt_v1.50.1

* CMake build replaces the Makefile; installs libCoreArray with a pkg-config
  file (`corearray.pc`) and a CMake package (`find_package(CoreArray)`,
  target `CoreArray::CoreArray`)

* tests run with `ctest` (`-DCOREARRAY_BUILD_TESTS=ON`); GitHub Actions CI on
  Linux and macOS

* public headers are installed under `include/CoreArray/`

* links the system zlib, lz4 and xz/lzma instead of bundled copies

* new stable C API (`corearray.h`, prefix `gds_`) for C and other languages via FFI

* read-only cloud access to http(s)://, s3://, gs:// and az:// URLs via
  libcurl, according to gdscloud_v0.99.7; S3 and Azure requests are signed
  with CommonCrypto on macOS, BCrypt on Windows and OpenSSL elsewhere

* `gds_cloud_options_t` covers S3-compatible services (`s3_endpoint`,
  `s3_path_style`) and Azure OAuth2 tokens, sovereign clouds and custom
  endpoints (`azure_access_token`, `azure_endpoint_suffix`,
  `azure_endpoint`); `gds_cloud_set_timeouts()`,
  `gds_cloud_set_max_retries()` and `gds_cloud_set_ca_bundle()` tune cloud
  transfers

* the license text is now in LICENSE (LGPL-3) and LICENSE.GPL-3

* GenoGDS is removed


CHANGES IN VERSION 1.1.2 (2021-09-20)
========

* update according to gdsfmt_v1.28.0


CHANGES IN VERSION 1.1.0
========

* fully supports big-endian systems, implemented in gdsfmt_v1.1.0


INITIAL VERSION 1.0.0
========

* implemented in gdsfmt_v1.0.0
