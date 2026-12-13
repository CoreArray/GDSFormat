CHANGES IN VERSION 1.2.0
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

* new read-only API for SNP GDS files, the format of the SNPRelate R package
  (`corearray_snp.h`, prefix `gds_snp_`): selection of samples and SNPs,
  genotypes and dosages in blocks, per-sample and per-SNP variables, allele
  frequencies and missing rates; with a header-only C++ wrapper
  (`corearray_snp.hpp`)

* new read-only API for SeqArray files (`corearray_seq.h`, prefix
  `gds_seq_`): selection of samples and variants (with a stack), genotypes of
  any ploidy and multi-allelic variants, dosages (also from the FORMAT field
  DS) and phases, read by variant or by sample (from `genotype/~data`),
  INFO and FORMAT fields, derived variables (`$ref`, `$alt`, ...), reference
  allele frequencies and missing rates; with a header-only C++ wrapper
  (`corearray_seq.hpp`)

* the license text is now in LICENSE (LGPL-3) and LICENSE.GPL-3

* GenoGDS is removed


CHANGES IN VERSION 1.1.2 (2021-09-20)
========

* update according to gdsfmt_v1.28.0


CHANGES IN VERSION 1.1.1
========

* supports efficient random access of zlib compressed data, which are composed of independent compressed blocks

* 8/16/32-bit packed real numbers, implemented in gdsfmt_v1.3.6


CHANGES IN VERSION 1.1.0
========

* fully supports big-endian systems, implemented in gdsfmt_v1.1.0


INITIAL VERSION 1.0.0
========

* implemented in gdsfmt_v1.0.0
