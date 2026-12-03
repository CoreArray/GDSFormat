#!/usr/bin/env bash
#
# vendor-cloud-from-gdscloud.sh -- pull the cloud-access core out of the
# gdscloud R package into this library's cloud/ tree.
#
# What is copied: the block-caching cloud stream plus the four libcurl
# backends (HTTP/S3/GCS/Azure) and the OpenSSL signing helpers. These make NO
# real R calls -- they only carry a vestigial `#include <R.h>`, which this
# script strips. The R/SEXP glue (gdscloud.cpp, *_init.c) is NOT copied; its
# CoreArray-native replacement lives in cloud/cloud_open.cpp (hand-written).
#
# Usage:  scripts/vendor-cloud-from-gdscloud.sh [path-to-gdscloud]

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
GDSCLOUD="${1:-$REPO_ROOT/../gdscloud}"

if [[ ! -f "$GDSCLOUD/src/cloud_stream.h" ]]; then
	echo "error: cannot find gdscloud at '$GDSCLOUD' (no src/cloud_stream.h)" >&2
	echo "usage: $0 [path-to-gdscloud]" >&2
	exit 1
fi

echo "vendoring cloud core from: $GDSCLOUD"

FILES=(
	cloud_stream.h cloud_stream.c
	http_backend.c s3_backend.c gcs_backend.c azure_backend.c
	openssl_compat.h
)

mkdir -p "$REPO_ROOT/cloud"
for f in "${FILES[@]}"; do
	cp "$GDSCLOUD/src/$f" "$REPO_ROOT/cloud/$f"
done

# Strip the vestigial R includes -- the cloud core makes no R calls.
python3 "$REPO_ROOT/scripts/scrub-r-includes.py" \
	"$REPO_ROOT/cloud/http_backend.c" \
	"$REPO_ROOT/cloud/s3_backend.c" \
	"$REPO_ROOT/cloud/gcs_backend.c" \
	"$REPO_ROOT/cloud/azure_backend.c"

echo "done. vendored ${#FILES[@]} cloud files into cloud/."
