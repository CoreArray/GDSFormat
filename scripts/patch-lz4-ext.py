#!/usr/bin/env python3
"""Add a COREARRAY_USE_LZ4_EXT switch to a vendored dStream.h.

Upstream CoreArray always vendors LZ4 (`#include "../LZ4/lz4.h"`), unlike zlib
and lzma which already have COREARRAY_USE_*_EXT switches to pick the system
copy. This rewrites the LZ4 include block to add the same switch, so the
standalone library can link the platform's liblz4. Idempotent.
"""
import sys

VENDORED = (
    '#ifndef COREARRAY_NO_LZ4\n'
    '#   include "../LZ4/lz4.h"\n'
    '#   include "../LZ4/lz4hc.h"\n'
    '#   include "../LZ4/lz4frame.h"\n'
    '#endif\n'
)

SWITCHED = (
    '#ifndef COREARRAY_NO_LZ4\n'
    '#   ifdef COREARRAY_USE_LZ4_EXT\n'
    '#       include <lz4.h>\n'
    '#       include <lz4hc.h>\n'
    '#       include <lz4frame.h>\n'
    '#   else\n'
    '#       include "../LZ4/lz4.h"\n'
    '#       include "../LZ4/lz4hc.h"\n'
    '#       include "../LZ4/lz4frame.h"\n'
    '#   endif\n'
    '#endif\n'
)


def main(path: str) -> int:
    with open(path, "r", encoding="utf-8") as fh:
        text = fh.read()
    if "COREARRAY_USE_LZ4_EXT" in text:
        print(f"  patch-lz4-ext: {path} already patched, skipping")
        return 0
    if VENDORED not in text:
        print(f"  patch-lz4-ext: WARNING expected LZ4 block not found in {path}",
              file=sys.stderr)
        return 1
    text = text.replace(VENDORED, SWITCHED, 1)
    with open(path, "w", encoding="utf-8") as fh:
        fh.write(text)
    print(f"  patch-lz4-ext: added COREARRAY_USE_LZ4_EXT switch to {path}")
    return 0


if __name__ == "__main__":
    if len(sys.argv) != 2:
        print("usage: patch-lz4-ext.py <dStream.h>", file=sys.stderr)
        sys.exit(2)
    sys.exit(main(sys.argv[1]))
