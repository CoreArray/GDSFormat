# libcorearray

C/C++ interface to the CoreArray Genomic Data Structure (GDS) file format.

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
| libcrypto | `libssl-dev`   | `openssl-devel`  | `openssl`   | cloud access\*    |

\* Cloud access (`COREARRAY_WITH_CLOUD`, on by default) can be turned off with
`-DCOREARRAY_WITH_CLOUD=OFF`, dropping the libcurl/libcrypto requirement.

Only **libcrypto** is linked, not libssl: it provides the SHA-256 / HMAC-SHA256
used to sign authenticated S3 and Azure requests. TLS for `https://` is handled
inside libcurl. (libcrypto ships in the same `-dev`/`openssl` package as
libssl, so the install command is unchanged.)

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
<prefix>/lib/pkgconfig/corearray.pc
<prefix>/lib/cmake/CoreArray/CoreArray*.cmake
```

### CMake options

| Option                        | Default | Meaning                              |
|-------------------------------|---------|--------------------------------------|
| `BUILD_SHARED_LIBS`           | `ON`    | Shared library (`OFF` → static)      |
| `COREARRAY_USE_SYSTEM_ZLIB`   | `ON`    | Link system zlib                     |
| `COREARRAY_USE_SYSTEM_LZ4`    | `ON`    | Link system lz4                      |
| `COREARRAY_USE_SYSTEM_LZMA`   | `ON`    | Link system xz/lzma                  |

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

CA_File *f = CA_open("data.gds", CA_CREATE);
CA_Node *g = CA_add_folder(CA_root(f), "group1");
CA_Node *a = CA_add_array(g, "vals", "float64");
double x[3] = {1.5, 2.5, 3.5};
CA_append(a, x, 3, CA_SV_FLOAT64);
CA_sync(f);
CA_close(f);
```

See [`examples/capi_smoke.c`](examples/capi_smoke.c) for a full round-trip
(create → write → reopen → read). Errors are reported via return values
(`NULL` / `-1`) plus a thread-local `CA_last_error()`.

#### Cloud access (read-only)

When built with `COREARRAY_WITH_CLOUD` (the default), `CA_open()` transparently
recognises cloud URLs — `http://`, `https://`, `s3://`, `gs://`, `az://` — and
streams the file over the network using HTTP Range requests with an LRU block
cache (vendored from the gdscloud project). Anonymous access just works:

```c
CA_File *f = CA_open("s3://gds-stat/download/hapmap/hapmap_r23a.gds", CA_READ);
/* ...navigate and read exactly as for a local file... */
CA_close(f);
```

For authenticated buckets, use `CA_open_cloud(url, &opts)` with a
`CA_CloudOptions` (S3 keys, GCS token, Azure account/key, or an HTTP auth
header). `CA_has_cloud()` reports whether cloud support was compiled in.
See [`examples/cloud_smoke.c`](examples/cloud_smoke.c).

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

## License

GNU Lesser General Public License v2.1 (see [LICENSE](LICENSE)).
