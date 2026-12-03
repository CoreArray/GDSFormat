/* Exercises extension set #2: compression on create, path lookup, rename,
 * file utilities, and boolean-selection read.
 *
 *   ./capi_ext2            -- local (compression/path/rename/utils)
 *   ./capi_ext2 <gds-url>  -- also a selection read of cloud genotype data */
#include <corearray.h>
#include <stdio.h>
#include <stdlib.h>

static int local_test(void)
{
    const char *fn = "capi_ext2.gds";
    {
        gds_file_t *f = gds_open(fn, GDS_CREATE);
        gds_node_t *root = gds_root(f);
        gds_node_t *grp  = gds_add_folder(root, "grp");

        /* compressed int32 array: write data, then compress, then finalize */
        gds_node_t *a = gds_add_array(grp, "vals", "int32");
        int32_t data[100];
        for (int i = 0; i < 100; i++) data[i] = i * i;
        gds_append(a, data, 100, GDS_SV_INT32);
        if (gds_set_compression(a, "ZIP") != 0)
        { printf("set_compression: %s\n", gds_last_error()); return 1; }
        gds_finalize(a);   /* finalize the ZIP stream so it can be read back */

        gds_sync(f); gds_close(f);
    }
    {
        gds_file_t *f = gds_open(fn, GDS_READWRITE);

        char nm[256];
        gds_filename(f, nm, sizeof nm);
        printf("filename=%s readonly=%d\n", nm, gds_is_readonly(f));

        gds_node_t *root = gds_root(f);
        printf("exists grp? %d  exists nope? %d\n",
               gds_node_exists(root, "grp"), gds_node_exists(root, "nope"));

        /* path lookup */
        gds_node_t *a = gds_node_by_path(root, "grp/vals");
        if (!a) { printf("path lookup failed: %s\n", gds_last_error()); return 1; }
        char store[32]; gds_storage(a, store, sizeof store);
        printf("grp/vals: storage=%s total=%lld\n", store, (long long)gds_total_count(a));

        /* verify compressed data survived */
        int32_t got[100];
        gds_read_data(a, got, 100, GDS_SV_INT32);
        if (got[9] != 81 || got[99] != 9801) { printf("FAIL data\n"); return 1; }
        printf("vals[9]=%d vals[99]=%d (compressed read OK)\n", got[9], got[99]);

        /* missing path returns NULL cleanly */
        printf("path grp/missing => %s\n",
               gds_node_by_path(root, "grp/missing") ? "node?!" : "NULL (ok)");

        /* rename */
        gds_rename_node(a, "values");
        printf("after rename, exists grp/vals? %d  grp/values? %d\n",
               gds_node_by_path(root, "grp/vals") ? 1 : 0,
               gds_node_by_path(root, "grp/values") ? 1 : 0);

        gds_sync(f); gds_close(f);
    }
    printf("OK: local extension-2 round-trip succeeded\n\n");
    return 0;
}

static int cloud_sel_test(const char *url)
{
    gds_file_t *f = gds_open(url, GDS_READ);
    if (!f) { printf("open: %s\n", gds_last_error()); return 1; }
    gds_node_t *root = gds_root(f);

    /* genotype is typically [ploidy x variant x sample] or similar; just prove
     * selection read on a 1-D node: pick a sparse subset of `position`. */
    gds_node_t *pos = gds_node_by_path(root, "position");
    if (pos) {
        int nd = gds_dim_cnt(pos);
        int32_t start[1] = {0};
        int32_t length[1] = {10};
        uint8_t mask[10] = {1,0,1,0,1,0,0,0,0,1};  /* keep idx 0,2,4,9 */
        const uint8_t *sel[1] = { mask };
        int32_t out[4];
        if (gds_read_data_sel(pos, start, length, sel, out, 4, GDS_SV_INT32) != 0)
        { printf("sel read: %s\n", gds_last_error()); return 1; }
        printf("position dims=%d; selected [0,2,4,9] = %d %d %d %d\n",
               nd, out[0], out[1], out[2], out[3]);
    }
    gds_close(f);
    printf("OK: cloud selection read succeeded\n");
    return 0;
}

int main(int argc, char **argv)
{
    if (local_test()) return 1;
    if (argc > 1) return cloud_sel_test(argv[1]);
    return 0;
}
