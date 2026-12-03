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
        CA_File *f = CA_open(fn, CA_CREATE);
        CA_Node *root = CA_root(f);
        int32_t dims[2] = {3, 4};
        CA_Node *m = CA_add_array_dim(root, "mat", "int32", dims, 2);
        if (!m) { printf("add_array_dim: %s\n", CA_last_error()); return 1; }

        /* write row 1 (start={1,0}, length={1,4}) = [10,11,12,13] */
        int32_t row[4] = {10, 11, 12, 13};
        int32_t st[2] = {1, 0}, ln[2] = {1, 4};
        if (CA_write_data_sub(m, st, ln, row, 4, CA_SV_INT32) != 0)
        { printf("write_sub: %s\n", CA_last_error()); return 1; }

        CA_attr_set_str(m, "units", "counts");
        CA_attr_set_int(m, "version", 7);
        CA_attr_set_float(m, "scale", 2.5);

        /* a node to delete */
        CA_add_array(root, "scratch", "int32");

        CA_sync(f); CA_close(f);
    }

    /* --- reopen read-write: verify, then delete scratch --- */
    {
        CA_File *f = CA_open(fn, CA_READWRITE);
        CA_Node *root = CA_root(f);
        CA_Node *m = CA_child_by_name(root, "mat");

        char store[32]; CA_storage(m, store, sizeof store);
        printf("mat: storage=%s dims=%d total=%lld\n",
               store, CA_dim_cnt(m), (long long)CA_total_count(m));

        /* hyperslab read of row 1 back */
        int32_t got[4]; int32_t st[2] = {1, 0}, ln[2] = {1, 4};
        CA_read_data_sub(m, st, ln, got, 4, CA_SV_INT32);
        printf("row1 = %d %d %d %d\n", got[0], got[1], got[2], got[3]);
        if (got[0]!=10||got[3]!=13) { printf("FAIL hyperslab\n"); return 1; }

        /* attributes */
        int nattr = CA_attr_count(m);
        printf("attrs (%d):\n", nattr);
        for (int i = 0; i < nattr; i++) {
            char nm[64]; CA_attr_name(m, i, nm, sizeof nm);
            int t = CA_attr_type(m, nm);
            printf("  %s [type %d] = ", nm, t);
            if (t == CA_ATTR_STR) { char v[64]; CA_attr_str(m, nm, v, sizeof v); printf("\"%s\"\n", v); }
            else if (t == CA_ATTR_INT) printf("%lld\n", (long long)CA_attr_int(m, nm));
            else if (t == CA_ATTR_FLOAT) printf("%g\n", CA_attr_float(m, nm));
            else printf("?\n");
        }
        if (CA_attr_int(m, "version") != 7) { printf("FAIL attr int\n"); return 1; }

        /* delete scratch */
        CA_Node *s = CA_child_by_name(root, "scratch");
        printf("before delete: root children = %d\n", CA_num_child(root));
        CA_delete_node(s);
        printf("after delete:  root children = %d\n", CA_num_child(root));

        CA_sync(f); CA_close(f);
    }
    printf("OK: local extended-API round-trip succeeded\n\n");
    return 0;
}

static int cloud_test(const char *url)
{
    CA_File *f = CA_open(url, CA_READ);
    if (!f) { printf("open: %s\n", CA_last_error()); return 1; }
    CA_Node *root = CA_root(f);

    /* string read: first 5 sample IDs */
    CA_Node *sid = CA_child_by_name(root, "sample.id");
    if (sid) {
        char store[32]; CA_storage(sid, store, sizeof store);
        long long n = CA_total_count(sid);
        printf("sample.id: storage=%s total=%lld; first 5:\n", store, n);
        long long k = n < 5 ? n : 5;
        int32_t lens[5];
        long long bytes = CA_read_str(sid, 0, k, NULL, 0, lens); /* size pass */
        char *buf = (char*)malloc(bytes + 1);
        CA_read_str(sid, 0, k, buf, bytes, lens);
        long long off = 0;
        for (long long i = 0; i < k; i++) {
            printf("  [%lld] \"%.*s\"\n", i, lens[i], buf + off);
            off += lens[i];
        }
        free(buf);
    }

    /* hyperslab read: positions 100..104 */
    CA_Node *pos = CA_child_by_name(root, "position");
    if (pos) {
        int32_t st[1] = {100}, ln[1] = {5}, got[5];
        CA_read_data_sub(pos, st, ln, got, 5, CA_SV_INT32);
        printf("position[100..104] = %d %d %d %d %d\n",
               got[0], got[1], got[2], got[3], got[4]);
    }
    CA_close(f);
    printf("OK: cloud extended-API read succeeded\n");
    return 0;
}

int main(int argc, char **argv)
{
    if (local_test()) return 1;
    if (argc > 1) return cloud_test(argv[1]);
    return 0;
}
