#!/usr/bin/env bash
#
# vendor-from-gdsfmt.sh — pull the CoreArray engine sources out of the gdsfmt
# R package into this standalone library tree.
#
# The engine itself has no hard R dependency: R-specific code paths sit behind
# the COREARRAY_USING_R macro, and the R glue (R_CoreArray.cpp, gdsfmt.cpp,
# digest.cpp) lives outside CoreArray/ and is intentionally NOT copied here.
#
# Usage:  scripts/vendor-from-gdsfmt.sh [path-to-gdsfmt]
# Default gdsfmt path is ../gdsfmt relative to this repo root.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
GDSFMT="${1:-$REPO_ROOT/../gdsfmt}"

if [[ ! -d "$GDSFMT/src/CoreArray" ]]; then
	echo "error: cannot find gdsfmt at '$GDSFMT' (no src/CoreArray)" >&2
	echo "usage: $0 [path-to-gdsfmt]" >&2
	exit 1
fi

echo "vendoring CoreArray engine from: $GDSFMT"

# 1. Engine sources (.cpp/.c) -> src/
rm -f "$REPO_ROOT"/src/*.cpp "$REPO_ROOT"/src/*.c
cp "$GDSFMT"/src/CoreArray/*.cpp "$REPO_ROOT/src/"
cp "$GDSFMT"/src/CoreArray/*.c   "$REPO_ROOT/src/"

# 2. Public C++ headers -> include/CoreArray/
#    All of CoreArray/*.h plus the three engine headers that gdsfmt keeps in
#    inst/include. R-facing headers (R_GDS*.h) are deliberately excluded.
rm -f "$REPO_ROOT"/include/CoreArray/*.h
cp "$GDSFMT"/src/CoreArray/*.h "$REPO_ROOT/include/CoreArray/"
cp "$GDSFMT"/inst/include/CoreDEF.h \
   "$GDSFMT"/inst/include/dType.h \
   "$GDSFMT"/inst/include/dTrait.h \
   "$REPO_ROOT/include/CoreArray/"

# 3. Patch dStream.h so the LZ4 include can also resolve to the *system* lz4,
#    matching the existing COREARRAY_USE_ZLIB_EXT / COREARRAY_USE_LZMA_EXT
#    switches. Upstream only ever vendored LZ4; for a system library we want to
#    link the platform's liblz4 instead.
python3 "$REPO_ROOT/scripts/patch-lz4-ext.py" "$REPO_ROOT/include/CoreArray/dStream.h"

# 4. Patch dParallel.h so that an error in a thread is given to the caller of
#    CParallelBase::RunThreads(), as in R, instead of aborting the program.
python3 "$REPO_ROOT/scripts/patch-parallel-catch.py" "$REPO_ROOT/include/CoreArray/dParallel.h"

echo "done. vendored $(ls "$REPO_ROOT"/src/*.cpp "$REPO_ROOT"/src/*.c | wc -l | tr -d ' ') sources, $(ls "$REPO_ROOT"/include/CoreArray/*.h | wc -l | tr -d ' ') headers."
