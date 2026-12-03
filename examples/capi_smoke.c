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

    printf("libcorearray C-API version: %s\n", gds_version());

    /* --- create + write --- */
    {
        gds_file_t *f = gds_open(fn, GDS_CREATE);
        if (!f) { printf("open(create) failed: %s\n", gds_last_error()); return 1; }
        gds_node_t *root = gds_root(f);
        gds_node_t *grp  = gds_add_folder(root, "group1");
        gds_node_t *arr  = gds_add_array(grp, "vals", "float64");
        if (!arr) { printf("add_array failed: %s\n", gds_last_error()); return 1; }
        if (gds_append(arr, in, N, GDS_SV_FLOAT64) != 0) {
            printf("append failed: %s\n", gds_last_error()); return 1;
        }
        gds_sync(f);
        gds_close(f);
    }

    /* --- reopen + read --- */
    {
        gds_file_t *f = gds_open(fn, GDS_READ);
        if (!f) { printf("open(read) failed: %s\n", gds_last_error()); return 1; }
        gds_node_t *arr = gds_child_by_name(gds_child_by_name(gds_root(f), "group1"), "vals");
        if (!arr) { printf("lookup failed: %s\n", gds_last_error()); return 1; }

        char nm[64]; gds_full_name(arr, nm, sizeof nm);
        long long total = gds_total_count(arr);
        printf("found %s: svtype=%d dims=%d total=%lld\n",
               nm, gds_svtype(arr), gds_dim_cnt(arr), total);

        double out[5] = {0};
        if (gds_read_data(arr, out, N, GDS_SV_FLOAT64) != 0) {
            printf("read failed: %s\n", gds_last_error()); return 1;
        }
        for (int i = 0; i < N; i++) {
            printf("  out[%d] = %g\n", i, out[i]);
            if (out[i] != in[i]) { printf("MISMATCH\n"); return 1; }
        }
        gds_close(f);
    }

    printf("OK: C-API round-trip succeeded\n");
    return 0;
}
