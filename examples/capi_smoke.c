/* C (not C++) round-trip against the stable C API: create an array, write
 * data, reopen, read it back. Compiling this as C proves the ABI is usable
 * from a plain C / FFI caller. */
#include <corearray.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    const char *fn = "capi_smoke.gds";
    const int N = 5;
    double in[5] = {1.5, 2.5, 3.5, 4.5, 5.5};

    printf("libcorearray C-API version: %s\n", CA_version());

    /* --- create + write --- */
    {
        CA_File *f = CA_open(fn, CA_CREATE);
        if (!f) { printf("open(create) failed: %s\n", CA_last_error()); return 1; }
        CA_Node *root = CA_root(f);
        CA_Node *grp  = CA_add_folder(root, "group1");
        CA_Node *arr  = CA_add_array(grp, "vals", "float64");
        if (!arr) { printf("add_array failed: %s\n", CA_last_error()); return 1; }
        if (CA_append(arr, in, N, CA_SV_FLOAT64) != 0) {
            printf("append failed: %s\n", CA_last_error()); return 1;
        }
        CA_sync(f);
        CA_close(f);
    }

    /* --- reopen + read --- */
    {
        CA_File *f = CA_open(fn, CA_READ);
        if (!f) { printf("open(read) failed: %s\n", CA_last_error()); return 1; }
        CA_Node *arr = CA_child_by_name(CA_child_by_name(CA_root(f), "group1"), "vals");
        if (!arr) { printf("lookup failed: %s\n", CA_last_error()); return 1; }

        char nm[64]; CA_full_name(arr, nm, sizeof nm);
        long long total = CA_total_count(arr);
        printf("found %s: svtype=%d dims=%d total=%lld\n",
               nm, CA_svtype(arr), CA_dim_cnt(arr), total);

        double out[5] = {0};
        if (CA_read_data(arr, out, N, CA_SV_FLOAT64) != 0) {
            printf("read failed: %s\n", CA_last_error()); return 1;
        }
        for (int i = 0; i < N; i++) {
            printf("  out[%d] = %g\n", i, out[i]);
            if (out[i] != in[i]) { printf("MISMATCH\n"); return 1; }
        }
        CA_close(f);
    }

    printf("OK: C-API round-trip succeeded\n");
    return 0;
}
