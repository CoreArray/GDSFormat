/* Cloud-access smoke test for the C API.
 *
 *   ./cloud_smoke                 -- plumbing checks only (no network)
 *   ./cloud_smoke <gds-url>       -- also open a real cloud GDS file
 *
 * URL may be http(s)://, s3://, gs://, az://. Anonymous access is used. */
#include <corearray.h>
#include <stdio.h>

static int dump(gds_file_t *f, const char *what)
{
    if (!f) { printf("open(%s) failed: %s\n", what, gds_last_error()); return 1; }
    gds_node_t *root = gds_root(f);
    int n = gds_num_child(root);
    printf("opened %s: root has %d child node(s)\n", what, n);
    for (int i = 0; i < n && i < 20; i++) {
        char nm[128];
        gds_node_t *c = gds_child_by_index(root, i);
        gds_name(c, nm, sizeof nm);
        printf("  [%d] %s%s\n", i, nm, gds_is_folder(c) ? "/" : "");
    }
    gds_close(f);
    return 0;
}

int main(int argc, char **argv)
{
    printf("gds_has_cloud() = %d\n", gds_has_cloud());
    if (!gds_has_cloud()) { printf("built without cloud support\n"); return 1; }

    /* Plumbing check: a malformed URL must fail cleanly, not crash. */
    gds_file_t *bad = gds_open_cloud("https://invalid.invalid/nope.gds", NULL);
    printf("bad-url open returned %s (err: %s)\n",
           bad ? "non-NULL?!" : "NULL", gds_last_error());
    if (bad) gds_close(bad);

    if (argc > 1)
        return dump(gds_open(argv[1], GDS_READ), argv[1]);

    printf("OK: cloud plumbing works (pass a URL to test a real open)\n");
    return 0;
}
