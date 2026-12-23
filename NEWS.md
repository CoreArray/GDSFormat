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
