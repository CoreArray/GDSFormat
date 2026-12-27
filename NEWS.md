CHANGES IN VERSION 1.2.1
========

* update the CoreArray engine according to gdsfmt_v1.50.3, which fixes these
  bugs:
  - `gds_set_compression()` on an array with no element in a file opened
    again did not save the new method, and the data appended later could not
    be read
  - `gds_append()` on compressed data in a file opened again seemed to
    succeed, and then closing the file failed; it now gives an error
  - `gds_set_compression()` right after the data of an array were written
    (e.g., by `gds_write_data_sub()`), while they were still in the buffer,
    could damage the data
  - `gds_set_compression()` on an existing `vl_int` or `vl_uint` array lost
    the last part of the data, unless every value took one byte
  - `gds_set_compression()` on a compressed array still being written failed
    and then crashed; now it finishes the writing first, as `gds_finalize()`
    does; an invalid method could also make a compressed array unreadable, and
    in C++, changing the compression of a file node lost its data
  - after `gds_sync()`, a compressed array still being written could not be
    read if the program stopped before it was finalized; now it has the data
    appended before the last `gds_sync()`
  - `gds_read_data_sel()` on a `vl_int` or `vl_uint` array could give wrong
    values or crash, if some values took 9 bytes or more
  - appending data that made the last dimension longer than 2^31-1 saved a
    wrong dimension; it now gives an error before writing any data, and the
    errors in appending name the dimension
  - if a file could not be saved when it was closed (e.g., the disk was
    full), the program was terminated; now the error is given
  - a virtual folder linking back to its own GDS file is not opened any more
    (it was opened again and again), and a virtual folder whose linked file
    does not exist can be deleted
  - in C++, resizing, overwriting or appending to a variable-length string
    array could give wrong or unreadable values, and changing the length of a
    `vl_int`, `vl_uint` or sparse array could damage its data
  - in C++, appending an array of at least 65536 elements from another array
    could write the data at a wrong position, appending an `LZ4_RA` array to
    another one could make it unreadable, copying `vl_int` and `vl_uint`
    arrays did not work, and copying a packed real array (e.g.,
    `packedreal16`) did not keep its offset and scale
  - `CParallelBase::RunThreads()` ignored the errors in the worker threads,
    and returned without waiting for them if the calling thread had an error;
    it now waits for all threads and then throws the first error; the program
    might also crash or never return if a thread could not be created

* damaged GDS files are handled better, according to gdsfmt_v1.50.3:
  - closing a file crashed after a node failed to load, or with a damaged
    node or damaged attributes; deleting a node crashed if its data were
    shared with another node
  - a node whose compressed data cannot be decoded (e.g., a damaged header)
    is now loaded, and reading its data gives the error
  - a folder, label, virtual folder or file node with a damaged description
    looked empty, and closing the file crashed; now it is a node of unknown
    type, as an array with a damaged description is
  - reading damaged compressed data, or a run-length encoded or sparse array
    with a damaged index, could never return or use a huge amount of memory,
    and a folder containing itself made the traversal of the folders endless
  - wrong values could be read without an error: the undamaged elements after
    a failed reading of a damaged array, the undamaged part of a damaged
    variable-length string, `vl_int` or `vl_uint` array, and data compressed
    with a random-access method if a damaged block was longer than expected
  - in C++, loading a file cut off at the end, or with zeros at the end (e.g.,
    after a system crash), could fail or never return when errors were
    allowed, and writing to such a file could make all its nodes unreadable
  - in C++, `CdGDSFile::DuplicateFile()` with sorting failed if a node could
    not be loaded

* faster reading of a variable-length string array at many positions that are
  close but not adjacent (e.g., with a selection), according to
  gdsfmt_v1.50.3

* in the C API:
  - the error for compressed data that cannot be written or read says to call
    `gds_set_compression(node, "")` or `gds_finalize(node)` first
  - `gds_append()` and `gds_write_data_sub()` report a file opened read-only
  - `gds_close()` frees the file even if it cannot be saved
  - `gds_attr_set_int()`, `gds_attr_set_float()` and `gds_attr_set_str()`
    fail on a node that could not be loaded from the file; before, closing the
    file failed afterwards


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
