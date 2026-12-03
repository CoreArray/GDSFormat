#!/usr/bin/env python3
"""Strip vestigial R headers from vendored cloud backend sources.

The gdscloud backends `#include <R.h>` / `<Rinternals.h>` but make no R calls,
so the includes can be removed to decouple the cloud core from R. Idempotent.
"""
import re
import sys

# Match a whole line that includes an R header, optionally with surrounding
# blank handling left to the caller.
R_INCLUDE = re.compile(r'^\s*#\s*include\s*[<"]R(?:internals|defines|\.h)[^>"]*[>"]\s*$')


def scrub(path: str) -> int:
    with open(path, "r", encoding="utf-8") as fh:
        lines = fh.readlines()
    out = [ln for ln in lines if not R_INCLUDE.match(ln)]
    removed = len(lines) - len(out)
    if removed:
        with open(path, "w", encoding="utf-8") as fh:
            fh.writelines(out)
        print(f"  scrub-r-includes: removed {removed} R include(s) from {path}")
    else:
        print(f"  scrub-r-includes: no R includes in {path}")
    return 0


if __name__ == "__main__":
    if len(sys.argv) < 2:
        print("usage: scrub-r-includes.py <file> [<file> ...]", file=sys.stderr)
        sys.exit(2)
    for p in sys.argv[1:]:
        scrub(p)
