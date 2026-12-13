# GDSFormat (libCoreArray)

[![CI](https://github.com/CoreArray/GDSFormat/actions/workflows/ci.yml/badge.svg)](https://github.com/CoreArray/GDSFormat/actions/workflows/ci.yml)

C/C++ library for reading and writing CoreArray Genomic Data Structure (GDS)
files.

This is the CoreArray storage engine — the same code that powers the
[gdsfmt](https://github.com/zhengxwen/gdsfmt) R package — packaged as a
standalone, system-installable C/C++ library with a CMake build, `pkg-config`
support, and a CMake package config. It has **no dependency on R**.

## Dependencies

The library links the system copies of these libraries:

| Library  | Debian/Ubuntu   | Fedora/RHEL      | Homebrew    | Needed for        |
|----------|-----------------|------------------|-------------|-------------------|
| zlib     | `zlib1g-dev`    | `zlib-devel`     | `zlib`      | always            |
| lz4      | `liblz4-dev`    | `lz4-devel`      | `lz4`       | always            |
| xz/lzma  | `liblzma-dev`   | `xz-devel`       | `xz`        | always            |
| libcurl  | `libcurl4-openssl-dev` | `libcurl-devel` | `curl` | cloud access\*    |
| libcrypto | `libssl-dev`   | `openssl-devel`  | not needed  | cloud access\*, Linux and other Unix |

\* Cloud access (`COREARRAY_WITH_CLOUD`, on by default) can be turned off with
`-DCOREARRAY_WITH_CLOUD=OFF`, dropping the libcurl/libcrypto requirement.

Authenticated S3 and Azure requests are signed with SHA-256 / HMAC-SHA256 from
the platform's crypto library: CommonCrypto on macOS and BCrypt on Windows,
both part of the system, and OpenSSL's **libcrypto** on Linux and other
Unix-like systems. libssl is never linked: TLS for `https://` is handled
inside libcurl. (libcrypto ships in the same `-dev` package as libssl.)

Plus a C++11 compiler, CMake ≥ 3.16, and `pkg-config`.

## Build & install

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
cmake --install build            # add --prefix <dir> for a custom location
```

This installs:

```
<prefix>/lib/libCoreArray.so.<ver>      (+ .so.N and .so symlinks)
<prefix>/include/CoreArray/*.h
<prefix>/include/corearray*.h, corearray*.hpp   (C API, genetics readers)
<prefix>/lib/pkgconfig/corearray.pc
<prefix>/lib/cmake/CoreArray/CoreArray*.cmake
```

### CMake options

| Option                        | Default | Meaning                                           |
|-------------------------------|---------|---------------------------------------------------|
| `BUILD_SHARED_LIBS`           | `ON`    | Shared library (`OFF` → static)                   |
| `COREARRAY_USE_SYSTEM_ZLIB`   | `ON`    | Link system zlib                                  |
| `COREARRAY_USE_SYSTEM_LZ4`    | `ON`    | Link system lz4                                   |
| `COREARRAY_USE_SYSTEM_LZMA`   | `ON`    | Link system xz/lzma                               |
| `COREARRAY_WITH_CLOUD`        | `ON`    | Cloud access (needs libcurl)                      |
| `COREARRAY_WITH_GENETICS`     | `ON`    | Readers of SNP GDS (SNPRelate) and SeqArray files |
| `COREARRAY_BUILD_TESTS`       | `OFF`   | Build the tests and examples                      |

### Tests

```sh
cmake -S . -B build -DCOREARRAY_BUILD_TESTS=ON
cmake --build build -j
ctest --test-dir build --output-on-failure
```

The tests run the programs in `examples/` and read the files in
`examples/data/`. Tests labelled `network` read a public file on S3; skip them
with `ctest -LE network`. The readers of genetics files are compared with
reference values of the R packages, in `tests/genetics/data/`; to make them
again, run `Rscript tests/genetics/make_golden.R` (needs gdsfmt and SNPRelate)
and `Rscript tests/genetics/make_seq_golden.R` (needs gdsfmt and SeqArray).
CI runs the tests on Linux and macOS, for shared and
static builds, and builds the examples against the installed library with
`find_package` and `pkg-config`.

## Using the library

Link with CMake:

```cmake
find_package(CoreArray REQUIRED)
target_link_libraries(myapp PRIVATE CoreArray::CoreArray)
```

or pkg-config:

```sh
cc  myapp.c   $(pkg-config --cflags --libs corearray) -o myapp   # C  API
c++ myapp.cpp $(pkg-config --cflags --libs corearray) -o myapp   # C++ API
```

### C API (stable ABI — recommended for FFI)

`<corearray.h>` is a small `extern "C"` interface with opaque handles. Use it
from C, or from any language with a C FFI (Julia `ccall`, Python
`ctypes`/`cffi`, …). It has a stable ABI, unlike the C++ classes.

```c
#include <corearray.h>

gds_file_t *f = gds_open("data.gds", GDS_CREATE);
gds_node_t *g = gds_add_folder(gds_root(f), "group1");
gds_node_t *a = gds_add_array(g, "vals", "float64");
double x[3] = {1.5, 2.5, 3.5};
gds_append(a, x, 3, GDS_SV_FLOAT64);
gds_sync(f);
gds_close(f);
```

See [`examples/capi_smoke.c`](examples/capi_smoke.c) for a full round-trip
(create → write → reopen → read). Errors are reported via return values
(`NULL` / `-1`) plus a thread-local `gds_last_error()`.

The C API covers:

- **files** — `gds_open`/`gds_close`/`gds_sync`/`gds_root` (local or, read-only,
  cloud URLs); `gds_open_cloud` with credentials and endpoints;
  `gds_cloud_set_timeouts`/`_max_retries`/`_ca_bundle`.
- **navigation** — `gds_num_child`, `gds_child_by_index`/`_by_name`,
  `gds_node_exists`, `gds_node_by_path` ("a/b/c"), `gds_name`, `gds_full_name`,
  `gds_is_folder`; file info `gds_filename`, `gds_is_readonly`.
- **array info** — `gds_dim_cnt`, `gds_dim`, `gds_total_count`, `gds_svtype`,
  `gds_storage` (on-disk class name).
- **read** — `gds_read_data` (whole array), `gds_read_data_sub` (hyperslab via
  `start[]`/`length[]`), `gds_read_data_sel` (boolean-mask selection, for
  genomic subsetting), `gds_read_str` (string arrays → packed UTF-8 + lengths).
- **write / structure** — `gds_add_folder`, `gds_add_array`, `gds_add_array_dim`
  (multi-dimensional), `gds_append`, `gds_write_data_sub`, `gds_set_compression`
  + `gds_finalize` (write data → compress → finalize), `gds_rename_node`,
  `gds_delete_node`.
- **attributes** — `gds_attr_count`/`_name`/`_type`/`_has_attr`, typed getters
  `gds_attr_int`/`_float`/`_str`, setters `gds_attr_set_int`/`_float`/`_str`.

See [`examples/capi_ext.c`](examples/capi_ext.c) (hyperslabs, string reads,
attributes, multi-dim create, delete) and
[`examples/capi_ext2.c`](examples/capi_ext2.c) (compression, path lookup,
rename, file utils, selection read) — both run locally and against cloud.

#### Cloud access (read-only)

When built with `COREARRAY_WITH_CLOUD` (the default), `gds_open()` transparently
recognises cloud URLs — `http://`, `https://`, `s3://`, `gs://`, `az://` — and
streams the file over the network using HTTP Range requests with an LRU block
cache (vendored from the gdscloud project). Anonymous access just works:

```c
gds_file_t *f = gds_open("s3://gds-stat/download/hapmap/hapmap_r23a.gds", GDS_READ);
/* ...navigate and read exactly as for a local file... */
gds_close(f);
```

For authenticated buckets or other endpoints, use `gds_open_cloud(url, &opts)`
with a zero-initialized `gds_cloud_options_t`, setting only what you need:

- **HTTP(S)** — `http_auth_header`.
- **S3** — `s3_access_key`/`s3_secret_key`/`s3_session_token`, `s3_region`;
  `s3_endpoint` and `s3_path_style` for S3-compatible services (MinIO, Ceph
  RGW, Cloudflare R2, …).
- **GCS** — `gcs_access_token`.
- **Azure** — `azure_account` with `azure_key`, `azure_sas` or
  `azure_access_token` (Microsoft Entra ID); `azure_endpoint_suffix` for
  sovereign clouds, `azure_endpoint` for the Azurite emulator or a
  self-hosted endpoint.
- **all** — `cache_size_mb`.

```c
gds_cloud_options_t opt;
memset(&opt, 0, sizeof opt);
opt.s3_endpoint   = "http://localhost:9000";   /* e.g. MinIO */
opt.s3_access_key = "...";
opt.s3_secret_key = "...";
gds_file_t *f = gds_open_cloud("s3://bucket/data.gds", &opt);
```

Process-wide transfer settings: `gds_cloud_set_timeouts`,
`gds_cloud_set_max_retries` (transient failures are retried with exponential
back-off) and `gds_cloud_set_ca_bundle` (a PEM file of CA certificates, for a
libcurl whose built-in CA path does not exist on the system).
`gds_has_cloud()` reports whether cloud support was compiled in. See
[`examples/cloud_smoke.c`](examples/cloud_smoke.c).

### SNP GDS files (SNPRelate)

`<corearray_snp.h>` reads SNP GDS files, the format of the
[SNPRelate](https://bioconductor.org/packages/SNPRelate) R package: genotypes
of biallelic SNPs (or dosages, `FileFormat=IMPUTED_DOSAGE`), sample and SNP
IDs, positions, chromosomes and alleles. It is read-only, and works on local
files and cloud URLs. Functions start with `gds_snp_`.

```c
#include <corearray_snp.h>

gds_snp_t *g = gds_snp_open("hapmap_geno.gds");
gds_snp_select_chrom(g, "1", 0, 50000000, GDS_SNP_SEL_SET);   /* chr1:0-50 Mb */
int64_t ns = gds_snp_num_sample(g, 1), nv = gds_snp_num_snp(g, 1);

int8_t *geno = malloc(64 * ns);                  /* 64 SNPs at a time */
for (int64_t st = 0; st < nv; st += 64) {
    int64_t cnt = nv - st < 64 ? nv - st : 64;
    gds_snp_read_geno_by_snp(g, st, cnt, geno, 64 * ns, GDS_SNP_LAYOUT_SNP_MAJOR);
    /* geno[snp * ns + sample]: 0, 1, 2 copies of allele A, -1 if missing */
}
gds_snp_close(g);
```

- **selection** — a handle has a selection of samples and SNPs that every read
  applies: by index, mask, ID, or chromosome region (`gds_snp_select_*`),
  combined with the current one (`GDS_SNP_SEL_SET`, `_INTERSECT`, `_UNION`).
- **variables** — `gds_snp_read_sample_var`/`_snp_var` (numbers) and
  `_sample_str`/`_snp_str` (strings) read `sample.id`, `snp.position`,
  `snp.chromosome`, `sample.annot/...` and other per-sample or per-SNP nodes.
- **genotypes** — `gds_snp_read_geno_by_snp`/`_by_sample` read a block of SNPs
  (or samples) as `int8_t`, and `gds_snp_read_dosage_by_snp`/`_by_sample` as
  `float` or `double`, in either layout (`[snp][sample]` or `[sample][snp]`).
- **statistics** — `gds_snp_snp_stats` (allele frequency, MAF, missing rate per
  SNP) and `gds_snp_sample_missing`, as `snpgdsSNPRateFreq()` and
  `snpgdsSampMissRate()` in SNPRelate.

`<corearray_snp.hpp>` is a header-only C++11 wrapper over this C API: the
class `gds::SNPFile` returns `std::vector`s and throws `gds::Error`. See
[`examples/snp_example.c`](examples/snp_example.c) and
[`examples/snp_example.cpp`](examples/snp_example.cpp).

### SeqArray files

`<corearray_seq.h>` reads SeqArray files, the GDS format of the
[SeqArray](https://bioconductor.org/packages/SeqArray) R package for variant
calls (e.g. converted from VCF): genotypes of any ploidy with multi-allelic
variants, phases, dosages, the INFO and FORMAT fields, and sample and variant
annotation. It is read-only, and works on local files and cloud URLs.
Functions start with `gds_seq_`.

```c
#include <corearray_seq.h>

gds_seq_t *g = gds_seq_open("CEU_Exon.gds");
gds_seq_select_chrom(g, "1", 0, 50000000, GDS_SEQ_SEL_SET);   /* chr1:0-50 Mb */
int64_t ns = gds_seq_num_sample(g, 1), nv = gds_seq_num_variant(g, 1);
int p = gds_seq_ploidy(g);

int8_t *geno = malloc(64 * ns * p);               /* 64 variants at a time */
for (int64_t st = 0; st < nv; st += 64) {
    int64_t cnt = nv - st < 64 ? nv - st : 64;
    gds_seq_read_geno_by_variant(g, st, cnt, geno, 64 * ns * p, GDS_SV_INT8,
                                 GDS_SEQ_LAYOUT_VARIANT_MAJOR);
    /* geno[(variant * ns + sample) * p + j]: allele index, -1 if missing */
}
gds_seq_close(g);
```

- **selection** — by index, mask, ID, or chromosome region
  (`gds_seq_select_*`), combined with the current one (`GDS_SEQ_SEL_SET`,
  `_INTERSECT`, `_UNION`); `gds_seq_push_selection`/`_pop_selection` save and
  restore it.
- **variables** — `gds_seq_read_sample_var`/`_variant_var` (numbers) and
  `_sample_str`/`_variant_str` (strings) read `sample.id`, `position`,
  `chromosome`, `allele`, `annotation/qual`, `sample.annotation/...`, and the
  derived `$ref`, `$alt`, `$num_allele`, `$chrom_pos`, `$chrom_pos_allele`.
- **genotypes** — `gds_seq_read_geno_by_variant` reads the allele indices of a
  block of variants (`int8_t`, `int16_t` or `int32_t`),
  `gds_seq_read_dosage_by_variant` the dosages of the reference allele or of
  the others (`int8_t`, `float` or `double`; from the FORMAT field DS in a
  file without genotypes), and `gds_seq_read_phase_by_variant` the phases, in
  either layout (`[variant][sample]` or `[sample][variant]`).
- **by sample** — `gds_seq_read_geno_by_sample`, `_dosage_by_sample` and
  `_phase_by_sample` read a block of samples with all selected variants. As
  `seqApply(margin="by.sample")` in SeqArray, they need the data stored by
  sample (`genotype/~data`, ...), which `seqOptimize(target="by.sample")`
  writes.
- **INFO and FORMAT** — `gds_seq_info_count`/`_format_count` give the number
  of values of each variant, and `gds_seq_read_info`/`_format` (and `_str`)
  read them, e.g. `"AC"` or `"DP"`.
- **statistics** — `gds_seq_variant_stats` (reference allele frequency, MAF,
  missing rate per variant) and `gds_seq_sample_missing`, as
  `seqAlleleFreq()` and `seqMissing()` in SeqArray.

`<corearray_seq.hpp>` is a header-only C++11 wrapper over this C API, the
class `gds::SeqFile`; it can be used together with `<corearray_snp.hpp>`. See
[`examples/seq_example.c`](examples/seq_example.c) and
[`examples/seq_example.cpp`](examples/seq_example.cpp).

### C++ API (full engine)

```cpp
#include <CoreArray/CoreArray.h>
using namespace CoreArray;

CdGDSFile f("data.gds", CdGDSFile::dmCreate);
f.Root().AddFolder(UTF8String("group1"));
f.SyncFile();
f.CloseFile();
```

See [`examples/smoke_test.cpp`](examples/smoke_test.cpp) for a full round-trip.

## Maintaining the vendored sources

Two reproducible vendoring scripts pull code from the upstream R packages:

- [`scripts/vendor-from-gdsfmt.sh`](scripts/vendor-from-gdsfmt.sh) copies the
  CoreArray engine from **gdsfmt** (`src/CoreArray/*` plus the three engine
  headers in `inst/include/`) into `src/` and `include/CoreArray/`, and patches
  `dStream.h` to add a `COREARRAY_USE_LZ4_EXT` switch for the system lz4.
- [`scripts/vendor-cloud-from-gdscloud.sh`](scripts/vendor-cloud-from-gdscloud.sh)
  copies the cloud stream + libcurl backends from **gdscloud** into `cloud/`
  and strips their vestigial `#include <R.h>` lines (the cloud core makes no R
  calls). The R/SEXP glue is not copied; its CoreArray-native replacement is
  the hand-written [`cloud/cloud_open.cpp`](cloud/cloud_open.cpp).

```sh
scripts/vendor-from-gdsfmt.sh      /path/to/gdsfmt
scripts/vendor-cloud-from-gdscloud.sh /path/to/gdscloud
```

## History

This repository started in 2015 as a standalone C/C++ release of the CoreArray
engine from gdsfmt, built with a Makefile and bundled copies of zlib, LZ4 and
XZ. Its last release in that form was 1.1.2 (2021, from gdsfmt 1.28.0).

In 2026 the engine was repackaged as *libcorearray*, which added the CMake
build, the C API and cloud access, and that work was merged back here as
version 1.2.0. See [NEWS.md](NEWS.md) for the list of changes.

## License

GNU Lesser General Public License v3 (see [LICENSE](LICENSE)).
