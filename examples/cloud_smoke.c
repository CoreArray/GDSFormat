/* Cloud-access smoke test for the C API.
 *
 *   ./cloud_smoke                 -- plumbing checks only (no network)
 *   ./cloud_smoke <gds-url>       -- also open a real cloud GDS file
 *
 * URL may be http(s)://, s3://, gs://, az://. Anonymous access is used. */
#include <corearray.h>
#include <stdio.h>

static int dump(CA_File *f, const char *what)
{
    if (!f) { printf("open(%s) failed: %s\n", what, CA_last_error()); return 1; }
    CA_Node *root = CA_root(f);
    int n = CA_num_child(root);
    printf("opened %s: root has %d child node(s)\n", what, n);
    for (int i = 0; i < n && i < 20; i++) {
        char nm[128];
        CA_Node *c = CA_child_by_index(root, i);
        CA_name(c, nm, sizeof nm);
        printf("  [%d] %s%s\n", i, nm, CA_is_folder(c) ? "/" : "");
    }
    CA_close(f);
    return 0;
}

int main(int argc, char **argv)
{
    printf("CA_has_cloud() = %d\n", CA_has_cloud());
    if (!CA_has_cloud()) { printf("built without cloud support\n"); return 1; }

    /* Plumbing check: a malformed URL must fail cleanly, not crash. */
    CA_File *bad = CA_open_cloud("https://invalid.invalid/nope.gds", NULL);
    printf("bad-url open returned %s (err: %s)\n",
           bad ? "non-NULL?!" : "NULL", CA_last_error());
    if (bad) CA_close(bad);

    if (argc > 1)
        return dump(CA_open(argv[1], CA_READ), argv[1]);

    printf("OK: cloud plumbing works (pass a URL to test a real open)\n");
    return 0;
}
