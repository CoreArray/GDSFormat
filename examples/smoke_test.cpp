// Minimal end-to-end check that the installed libCoreArray works:
//   create a GDS file -> add a folder -> reopen read-only -> verify.
// Built against the *installed* library via pkg-config and via find_package.
#include <CoreArray/CoreArray.h>
#include <cstdio>

using namespace CoreArray;

int main()
{
    const char *fn = "smoke_test.gds";

    // --- write ---
    {
        CdGDSFile f(fn, CdGDSFile::dmCreate);
        f.Root().AddFolder(UTF8String("group1"));
        f.Root().AddFolder(UTF8String("group2"));
        f.SyncFile();
        f.CloseFile();
    }

    // --- read back ---
    {
        CdGDSFile f(fn, CdGDSFile::dmOpenRead);
        int n = f.Root().NodeCount();
        std::printf("reopened %s, root node count = %d\n", fn, n);
        if (n != 2) { std::printf("FAIL: expected 2 nodes\n"); return 1; }
        for (int i = 0; i < n; i++)
            std::printf("  node[%d] = %s\n", i, f.Root().ObjItem(i)->Name().c_str());
        f.CloseFile();
    }

    std::printf("OK: libCoreArray round-trip succeeded\n");
    return 0;
}
