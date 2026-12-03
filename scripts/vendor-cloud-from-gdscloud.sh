#!/usr/bin/env bash
#
# vendor-cloud-from-gdscloud.sh -- pull the cloud-access core out of the
# gdscloud R package into this library's cloud/ tree.
#
# What is copied: the block-caching cloud stream, the generic libcurl backend,
# the four providers (HTTP/S3/GCS/Azure) and the SHA-256 / HMAC-SHA256 helpers
# (CommonCrypto on macOS, BCrypt on Windows, OpenSSL elsewhere). These make NO
# R calls; any R include that reappears upstream is stripped as a safeguard.
# The R/SEXP glue (gdscloud.cpp, R_gdscloud.c, *_init.c) is NOT copied; its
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
	curl_backend.h curl_backend.c
	http_backend.c s3_backend.c gcs_backend.c azure_backend.c
	openssl_compat.h
)

mkdir -p "$REPO_ROOT/cloud"
for f in "${FILES[@]}"; do
	cp "$GDSCLOUD/src/$f" "$REPO_ROOT/cloud/$f"
done

# Strip any R include -- the cloud core makes no R calls.
for f in "${FILES[@]}"; do
	python3 "$REPO_ROOT/scripts/scrub-r-includes.py" "$REPO_ROOT/cloud/$f"
done

echo "done. vendored ${#FILES[@]} cloud files into cloud/."
