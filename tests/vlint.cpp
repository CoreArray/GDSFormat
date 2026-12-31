// Reads vl_int and vl_uint arrays through the C API, as a whole and with a
// selection, including values that take 9 bytes: with a selection, these gave
// wrong values or a crash before gdsfmt 1.50.3, and gds_svtype() of vl_uint
// gave the type of signed integers. The arrays are written with the C++ API,
// since the C API cannot create them.
//
//   ./vlint
#include <CoreArray/CoreArray.h>
#include <corearray.h>
#include <cstdio>
#include <vector>

using namespace CoreArray;

static const int N = 3000;

int main()
{
    const char *fn = "vlint.gds";

    // small values (one byte) mixed with ones that take 8 or 9 bytes
    std::vector<C_UInt64> u(N);
    std::vector<C_Int64> s(N);
    C_UInt32 x = 2026;
    for (int i = 0; i < N; i++)
    {
        x = x * 1103515245u + 12345u;
        int r = (x >> 16) % 10;
        C_UInt64 v = (x >> 8) % 200;
        if (r == 0) v = 0xFFFFFFFFFFFFFFFFull;          // 10 bytes in vl_uint
        else if (r == 1) v = (C_UInt64)1 << 60;          // 9 bytes
        else if (r == 2) v = ((C_UInt64)1 << 55) + i;    // 8 bytes
        u[i] = v;
        s[i] = (r == 0) ? (C_Int64)0x8000000000000000ull :
            (r % 2 ? -(C_Int64)v : (C_Int64)v);
    }

    {
        CdGDSFile f(fn, CdGDSFile::dmCreate);
        CdVL_UInt *a = new CdVL_UInt;
        f.Root().AddObj(UTF8String("u"), a);
        a->Append(&u[0], N, svUInt64);
        CdVL_Int *b = new CdVL_Int;
        f.Root().AddObj(UTF8String("s"), b);
        b->Append(&s[0], N, svInt64);
        f.CloseFile();
    }

    gds_file_t *f = gds_open(fn, GDS_READ);
    if (!f) { std::printf("open: %s\n", gds_last_error()); return 1; }

    // every third element, and a run of elements
    std::vector<uint8_t> sel(N);
    int nsel = 0;
    for (int i = 0; i < N; i++)
    {
        sel[i] = (i % 3 == 0) || (i >= 1000 && i < 1100);
        nsel += sel[i];
    }
    const uint8_t *selection[1] = { &sel[0] };
    int32_t start[1] = { 0 }, length[1] = { N };

    int failed = 0;
    for (int k = 0; k < 2; k++)
    {
        const char *name = k ? "s" : "u";
        gds_svtype_t sv = k ? GDS_SV_INT64 : GDS_SV_UINT64;
        gds_node_t *a = gds_child_by_name(gds_root(f), name);
        std::vector<C_UInt64> got(N);   // the bits of the values
        int ok = a && gds_total_count(a) == N &&
            gds_read_data(a, &got[0], N, sv) == 0;
        for (int i = 0; ok && i < N; i++)
            if (got[i] != (k ? (C_UInt64)s[i] : u[i])) ok = 0;
        std::printf("  %s %-10s %s\n", name, "all", ok ? "ok" : "FAIL");
        if (!ok) { std::printf("    last error: %s\n", gds_last_error()); failed++; }

        ok = a && gds_read_data_sel(a, start, length, selection, &got[0],
            nsel, sv) == 0;
        for (int i = 0, j = 0; ok && i < N; i++)
            if (sel[i] && got[j++] != (k ? (C_UInt64)s[i] : u[i])) ok = 0;
        std::printf("  %s %-10s %s\n", name, "selection", ok ? "ok" : "FAIL");
        if (!ok) { std::printf("    last error: %s\n", gds_last_error()); failed++; }

        // the type of unsigned integers for vl_uint, which was signed before
        // gdsfmt 1.50.3
        ok = a && gds_svtype(a) == (k ? svCustomInt : svCustomUInt);
        std::printf("  %s %-10s %s\n", name, "svtype", ok ? "ok" : "FAIL");
        if (!ok) failed++;
    }
    gds_close(f);
    std::remove(fn);
    if (failed) return 1;
    std::printf("OK\n");
    return 0;
}
