#!/usr/bin/env python3
"""Give the errors in threads to the caller in a vendored dParallel.h.

Unless COREARRAY_NO_STD_IN_OUT is defined (it is in R), upstream CoreArray
wraps the procedure of each thread in CParallelBase::RunThreads() with a
try/catch that prints the error and calls std::abort(), so that an error in
any thread (e.g., damaged data being compressed with multiple threads)
terminates the program. That is not needed: CdThread keeps the error of a
worker thread, and RunThreads() throws the first error after waiting for all
threads, as in R. This rewrites the macros so that a standalone library gives
the error to the caller too. Idempotent.
"""
import sys

ABORT = (
    '\t#ifndef COREARRAY_NO_STD_IN_OUT\n'
    '\t\t// Use std::abort() rather than std::exit() when terminating from a\n'
    '\t\t// worker thread: std::exit runs atexit handlers and static destructors\n'
    '\t\t// which is undefined behavior when invoked from a non-main thread\n'
    '\t\t// while the main thread is still running.\n'
    '\t\t#define COREARRAY_PARALLEL_TRY\t\ttry {\n'
    '\t\t#define COREARRAY_PARALLEL_CATCH\t\\\n'
    '\t\t\t} catch(std::exception &E) {\t\\\n'
    '\t\t\t\tstd::cerr << E.what() << std::endl; std::abort(); \\\n'
    '\t\t\t} catch(const char *E) { \\\n'
    '\t\t\t\tstd::cerr << E << std::endl; std::abort(); \\\n'
    '\t\t\t} catch(const int E) { \\\n'
    '\t\t\t\tstd::cerr << "Error: " << E << std::endl; std::abort(); \\\n'
    '\t\t\t} catch(...) { \\\n'
    '\t\t\t\tstd::abort(); \\\n'
    '\t\t\t}\n'
    '\t#else\n'
    '\t\t#define COREARRAY_PARALLEL_TRY\t\t{\n'
    '\t\t#define COREARRAY_PARALLEL_CATCH\t}\n'
    '\t#endif\n'
)

MARKER = 'libCoreArray: the errors in threads are given to the caller'

PASS = (
    '\t// ' + MARKER + '\n'
    '\t// (scripts/patch-parallel-catch.py): CdThread keeps the error of a worker\n'
    '\t// thread, and RunThreads() throws the first one after all threads finish\n'
    '\t#define COREARRAY_PARALLEL_TRY\t\t{\n'
    '\t#define COREARRAY_PARALLEL_CATCH\t}\n'
)


def main(path: str) -> int:
    with open(path, "r", encoding="utf-8") as fh:
        text = fh.read()
    if MARKER in text:
        print(f"  patch-parallel-catch: {path} already patched, skipping")
        return 0
    if ABORT not in text:
        print(f"  patch-parallel-catch: WARNING expected block not found in {path}",
              file=sys.stderr)
        return 1
    text = text.replace(ABORT, PASS, 1)
    with open(path, "w", encoding="utf-8") as fh:
        fh.write(text)
    print(f"  patch-parallel-catch: errors in threads are given to the caller in {path}")
    return 0


if __name__ == "__main__":
    if len(sys.argv) != 2:
        print("usage: patch-parallel-catch.py <dParallel.h>", file=sys.stderr)
        sys.exit(2)
    sys.exit(main(sys.argv[1]))
