/* Checks that the library matches the build that produced it: the version
 * string, and whether cloud access is compiled in.
 *
 *   ./build_config <version> <with-cloud: 0|1> */
#include <corearray.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
    if (argc != 3) {
        printf("usage: %s <version> <with-cloud: 0|1>\n", argv[0]);
        return 2;
    }
    int failed = 0;

    printf("gds_version() = %s\n", gds_version());
    if (strcmp(gds_version(), argv[1]) != 0) {
        printf("FAIL: expected version %s\n", argv[1]);
        failed++;
    }

    int cloud = atoi(argv[2]);
    printf("gds_has_cloud() = %d\n", gds_has_cloud());
    if (gds_has_cloud() != cloud) {
        printf("FAIL: expected gds_has_cloud() = %d\n", cloud);
        failed++;
    }

    if (!cloud) {
        /* The cloud entry points exist but fail with a message. */
        gds_file_t *f = gds_open_cloud("https://invalid.invalid/x.gds", NULL);
        printf("gds_open_cloud() -> %s (%s)\n", f ? "non-NULL" : "NULL", gds_last_error());
        if (f || gds_last_error()[0] == '\0') failed++;
        if (gds_cloud_set_timeouts(10, 10) != -1 || gds_cloud_set_max_retries(1) != -1 ||
            gds_cloud_set_ca_bundle(NULL) != -1)
        {
            printf("FAIL: cloud setters should return -1\n");
            failed++;
        }
    }

    if (failed) return 1;
    printf("OK\n");
    return 0;
}
