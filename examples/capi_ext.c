/* Exercises the extended C API: hyperslab read/write, string read,
 * attributes, multi-dim create, delete, storage name.
 *
 *   ./capi_ext            -- local round-trip (no network)
 *   ./capi_ext <gds-url>  -- also string/hyperslab read from a cloud file */
#include <corearray.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int local_test(void)
{
    const char *fn = "capi_ext.gds";

    /* --- create: a 3x4 int32 matrix + attributes --- */
    {
        gds_file_t *f = gds_open(fn, GDS_CREATE);
        gds_node_t *root = gds_root(f);
        int32_t dims[2] = {3, 4};
        gds_node_t *m = gds_add_array_dim(root, "mat", "int32", dims, 2);
        if (!m) { printf("add_array_dim: %s\n", gds_last_error()); return 1; }

        /* write row 1 (start={1,0}, length={1,4}) = [10,11,12,13] */
        int32_t row[4] = {10, 11, 12, 13};
        int32_t st[2] = {1, 0}, ln[2] = {1, 4};
        if (gds_write_data_sub(m, st, ln, row, 4, GDS_SV_INT32) != 0)
        { printf("write_sub: %s\n", gds_last_error()); return 1; }

        gds_attr_set_str(m, "units", "counts");
        gds_attr_set_int(m, "version", 7);
        gds_attr_set_float(m, "scale", 2.5);

        /* a node to delete */
        gds_add_array(root, "scratch", "int32");

        gds_sync(f); gds_close(f);
    }

    /* --- reopen read-write: verify, then delete scratch --- */
    {
        gds_file_t *f = gds_open(fn, GDS_READWRITE);
        gds_node_t *root = gds_root(f);
        gds_node_t *m = gds_child_by_name(root, "mat");

        char store[32]; gds_storage(m, store, sizeof store);
        printf("mat: storage=%s dims=%d total=%lld\n",
               store, gds_dim_cnt(m), (long long)gds_total_count(m));

        /* hyperslab read of row 1 back */
        int32_t got[4]; int32_t st[2] = {1, 0}, ln[2] = {1, 4};
        gds_read_data_sub(m, st, ln, got, 4, GDS_SV_INT32);
        printf("row1 = %d %d %d %d\n", got[0], got[1], got[2], got[3]);
        if (got[0]!=10||got[3]!=13) { printf("FAIL hyperslab\n"); return 1; }

        /* attributes */
        int nattr = gds_attr_count(m);
        printf("attrs (%d):\n", nattr);
        for (int i = 0; i < nattr; i++) {
            char nm[64]; gds_attr_name(m, i, nm, sizeof nm);
            int t = gds_attr_type(m, nm);
            printf("  %s [type %d] = ", nm, t);
            if (t == GDS_ATTR_STR) { char v[64]; gds_attr_str(m, nm, v, sizeof v); printf("\"%s\"\n", v); }
            else if (t == GDS_ATTR_INT) printf("%lld\n", (long long)gds_attr_int(m, nm));
            else if (t == GDS_ATTR_FLOAT) printf("%g\n", gds_attr_float(m, nm));
            else printf("?\n");
        }
        if (gds_attr_int(m, "version") != 7) { printf("FAIL attr int\n"); return 1; }

        /* delete scratch */
        gds_node_t *s = gds_child_by_name(root, "scratch");
        printf("before delete: root children = %d\n", gds_num_child(root));
        gds_delete_node(s);
        printf("after delete:  root children = %d\n", gds_num_child(root));

        gds_sync(f); gds_close(f);
    }
    printf("OK: local extended-API round-trip succeeded\n\n");
    return 0;
}

static int cloud_test(const char *url)
{
    gds_file_t *f = gds_open(url, GDS_READ);
    if (!f) { printf("open: %s\n", gds_last_error()); return 1; }
    gds_node_t *root = gds_root(f);

    /* string read: first 5 sample IDs */
    gds_node_t *sid = gds_child_by_name(root, "sample.id");
    if (sid) {
        char store[32]; gds_storage(sid, store, sizeof store);
        long long n = gds_total_count(sid);
        printf("sample.id: storage=%s total=%lld; first 5:\n", store, n);
        long long k = n < 5 ? n : 5;
        int32_t lens[5];
        long long bytes = gds_read_str(sid, 0, k, NULL, 0, lens); /* size pass */
        char *buf = (char*)malloc(bytes + 1);
        gds_read_str(sid, 0, k, buf, bytes, lens);
        long long off = 0;
        for (long long i = 0; i < k; i++) {
            printf("  [%lld] \"%.*s\"\n", i, lens[i], buf + off);
            off += lens[i];
        }
        free(buf);
    }

    /* hyperslab read: positions 100..104 */
    gds_node_t *pos = gds_child_by_name(root, "position");
    if (pos) {
        int32_t st[1] = {100}, ln[1] = {5}, got[5];
        gds_read_data_sub(pos, st, ln, got, 5, GDS_SV_INT32);
        printf("position[100..104] = %d %d %d %d %d\n",
               got[0], got[1], got[2], got[3], got[4]);
    }
    gds_close(f);
    printf("OK: cloud extended-API read succeeded\n");
    return 0;
}

int main(int argc, char **argv)
{
    if (local_test()) return 1;
    if (argc > 1) return cloud_test(argv[1]);
    return 0;
}
