/* Changes to compressed arrays after a GDS file is opened again, and damaged
 * arrays (the bugs fixed in gdsfmt 1.50.2 and 1.50.3):
 *
 *   1. gds_set_compression() on an array with no element saves the new method
 *      in the file, also when the array had another method before;
 *   2. gds_append() on a compressed array in a file opened again gives an
 *      error, and the file can still be closed; after
 *      gds_set_compression(node, "") the array can be appended to (the C API
 *      also names the function to call when a compressed array cannot be
 *      written or read, or when the file is read-only);
 *   3. an array whose compressed data cannot be decoded is still loaded,
 *      reading it gives the error, the other arrays are not affected, and it
 *      can be deleted;
 *   4. an array whose description is damaged gives the error when it is
 *      loaded, and then is a node that can be deleted but not changed: the
 *      C API refuses its attributes, which would make closing the file fail.
 *
 *   ./reopen */
#include <corearray.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define N 20000

static int failed = 0;

#define CHECK(cond, ...) do { \
    if (!(cond)) { \
        printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); \
        printf(" [last error: %s]\n", gds_last_error()); failed++; \
    } } while (0)

static int32_t data[N], got[2 * N];

/* the array `name` holds `n` elements: data[0..n0) then data[0..n-n0) */
static int check_array(gds_node_t *root, const char *name, int64_t n, int64_t n0)
{
    gds_node_t *a = gds_child_by_name(root, name);
    if (!a || gds_total_count(a) != n) return 0;
    if (n == 0) return 1;
    if (gds_read_data(a, got, n, GDS_SV_INT32) != 0) return 0;
    for (int64_t i = 0; i < n; i++)
        if (got[i] != data[i < n0 ? i : i - n0]) return 0;
    return 1;
}

/* the methods of an empty array before and after the file is opened again */
static const char *methods[] = { "", "ZIP", "ZIP_RA", "LZ4_RA", "LZMA" };
#define NMETHOD (int)(sizeof methods / sizeof methods[0])

static void empty_array_compression(void)
{
    const char *fn = "reopen_empty.gds";
    char name[16];

    gds_file_t *f = gds_open(fn, GDS_CREATE);
    CHECK(f, "create %s", fn);
    if (!f) return;
    for (int i = 0; i < NMETHOD; i++)
        for (int j = 0; j < NMETHOD; j++) {
            snprintf(name, sizeof name, "e%d%d", i, j);
            gds_node_t *a = gds_add_array(gds_root(f), name, "int32");
            CHECK(a && gds_set_compression(a, methods[i]) == 0,
                "set '%s' on empty %s", methods[i], name);
        }
    CHECK(gds_close(f) == 0, "close %s", fn);

    f = gds_open(fn, GDS_READWRITE);
    CHECK(f, "open %s for writing", fn);
    if (!f) return;
    for (int i = 0; i < NMETHOD; i++)
        for (int j = 0; j < NMETHOD; j++) {
            snprintf(name, sizeof name, "e%d%d", i, j);
            gds_node_t *a = gds_child_by_name(gds_root(f), name);
            CHECK(a && gds_set_compression(a, methods[j]) == 0 &&
                gds_append(a, data, N, GDS_SV_INT32) == 0 && gds_finalize(a) == 0,
                "'%s' -> '%s': set and append", methods[i], methods[j]);
        }
    CHECK(gds_close(f) == 0, "close %s", fn);

    f = gds_open(fn, GDS_READ);
    CHECK(f, "open %s", fn);
    if (!f) return;
    for (int i = 0; i < NMETHOD; i++)
        for (int j = 0; j < NMETHOD; j++) {
            snprintf(name, sizeof name, "e%d%d", i, j);
            CHECK(check_array(gds_root(f), name, N, N),
                "'%s' -> '%s': read after reopening", methods[i], methods[j]);
        }
    CHECK(gds_close(f) == 0, "close %s", fn);
    remove(fn);
}

static void append_compressed(void)
{
    const char *fn = "reopen_append.gds";

    gds_file_t *f = gds_open(fn, GDS_CREATE);
    CHECK(f, "create %s", fn);
    if (!f) return;
    gds_node_t *a = gds_add_array(gds_root(f), "z", "int32");
    CHECK(a && gds_append(a, data, N, GDS_SV_INT32) == 0 &&
        gds_set_compression(a, "ZIP") == 0 && gds_finalize(a) == 0, "write z");
    /* compressed data being written cannot be read */
    a = gds_add_array(gds_root(f), "w", "int32");
    CHECK(a && gds_set_compression(a, "ZIP") == 0 &&
        gds_append(a, data, N, GDS_SV_INT32) == 0, "write w");
    CHECK(a && gds_read_data(a, got, N, GDS_SV_INT32) != 0 &&
        strstr(gds_last_error(), "gds_finalize") != NULL,
        "reading w before gds_finalize() should fail and name it");
    CHECK(a && gds_finalize(a) == 0 && check_array(gds_root(f), "w", N, N),
        "read w after gds_finalize()");
    CHECK(gds_close(f) == 0, "close %s", fn);

    f = gds_open(fn, GDS_READ);
    CHECK(f, "open %s", fn);
    if (!f) return;
    a = gds_child_by_name(gds_root(f), "z");
    CHECK(a && gds_append(a, data, N, GDS_SV_INT32) != 0 &&
        strstr(gds_last_error(), "read-only") != NULL,
        "appending in a read-only file should fail");
    CHECK(gds_close(f) == 0, "close %s", fn);

    /* appending to compressed data in a file opened again is an error */
    f = gds_open(fn, GDS_READWRITE);
    CHECK(f, "open %s for writing", fn);
    if (!f) return;
    a = gds_child_by_name(gds_root(f), "z");
    CHECK(a && gds_append(a, data, N, GDS_SV_INT32) != 0,
        "appending to compressed z should fail");
    CHECK(strstr(gds_last_error(), "gds_set_compression") != NULL,
        "the error should name gds_set_compression(): '%s'", gds_last_error());
    CHECK(gds_close(f) == 0, "close %s after the failed append", fn);

    f = gds_open(fn, GDS_READ);
    CHECK(f, "open %s", fn);
    if (!f) return;
    CHECK(check_array(gds_root(f), "z", N, N), "z after the failed append");
    CHECK(gds_close(f) == 0, "close %s", fn);

    /* after removing the compression, the array can be appended to */
    f = gds_open(fn, GDS_READWRITE);
    CHECK(f, "open %s for writing", fn);
    if (!f) return;
    a = gds_child_by_name(gds_root(f), "z");
    CHECK(a && gds_set_compression(a, "") == 0 &&
        gds_append(a, data, N, GDS_SV_INT32) == 0, "decompress and append z");
    CHECK(gds_close(f) == 0, "close %s", fn);

    f = gds_open(fn, GDS_READ);
    CHECK(f, "open %s", fn);
    if (!f) return;
    CHECK(check_array(gds_root(f), "z", 2 * N, N), "z after appending");
    CHECK(gds_close(f) == 0, "close %s", fn);
    remove(fn);
}

/* replace the first occurrence of `from` in the file by `to`, both of `len`
 * bytes; 0 if not found */
static int replace_first(const char *fn, const void *from, const void *to,
    size_t len)
{
    FILE *fp = fopen(fn, "r+b");
    if (!fp) return 0;
    fseek(fp, 0, SEEK_END);
    long size = ftell(fp);
    char *buf = (char *)malloc((size_t)size);
    fseek(fp, 0, SEEK_SET);
    int found = 0;
    if (fread(buf, 1, (size_t)size, fp) == (size_t)size) {
        for (long i = 0; i + (long)len <= size; i++)
            if (memcmp(buf + i, from, len) == 0) {
                fseek(fp, i, SEEK_SET);
                found = fwrite(to, 1, len, fp) == len;
                break;
            }
    }
    free(buf);
    fclose(fp);
    return found;
}

/* overwrite the first occurrence of `magic` in the file; 0 if not found */
static int damage(const char *fn, const char *magic, size_t len)
{
    return replace_first(fn, magic, "XXXXXXXX", len);
}

/* a class name as stored in a GDS file: its length, then 7 bits a character
 * (CdWriter::WriteClassName()); returns the number of bytes */
static size_t class_name(const char *name, unsigned char *out)
{
    size_t n = strlen(name), nb = 0;
    unsigned bits = 0, nbits = 0;
    out[nb++] = (unsigned char)n;
    for (size_t i = 0; i < n; i++) {
        bits |= (unsigned)(name[i] & 0x7F) << nbits;
        for (nbits += 7; nbits >= 8; nbits -= 8, bits >>= 8)
            out[nb++] = (unsigned char)(bits & 0xFF);
    }
    if (nbits > 0) out[nb++] = (unsigned char)(bits & 0xFF);
    return nb;
}

static void damaged_compressed(void)
{
    const char *fn = "reopen_damaged.gds";

    gds_file_t *f = gds_open(fn, GDS_CREATE);
    CHECK(f, "create %s", fn);
    if (!f) return;
    gds_node_t *a = gds_add_array(gds_root(f), "bad", "int32");
    CHECK(a && gds_append(a, data, N, GDS_SV_INT32) == 0 &&
        gds_set_compression(a, "ZIP_RA") == 0 && gds_finalize(a) == 0, "write bad");
    a = gds_add_array(gds_root(f), "good", "int32");
    CHECK(a && gds_append(a, data, N, GDS_SV_INT32) == 0, "write good");
    CHECK(gds_close(f) == 0, "close %s", fn);

    /* the magic number of ZIP_RA data, at the start of the data of "bad" */
    CHECK(damage(fn, "ZRA\x10", 4), "find the ZIP_RA header in %s", fn);

    f = gds_open(fn, GDS_READ);
    CHECK(f, "open the damaged %s", fn);
    if (!f) return;
    gds_node_t *root = gds_root(f);
    CHECK(gds_num_child(root) == 2, "two nodes");
    for (int k = 0; k < 2; k++) {   /* the same, when accessed again */
        a = gds_child_by_name(root, "bad");
        CHECK(a != NULL, "load the damaged node (access %d)", k + 1);
        CHECK(a && gds_total_count(a) == N, "the length of the damaged node");
        CHECK(a && gds_read_data(a, got, N, GDS_SV_INT32) != 0,
            "reading the damaged node should fail");
    }
    CHECK(check_array(root, "good", N, N), "read good");
    CHECK(gds_close(f) == 0, "close the damaged %s", fn);

    f = gds_open(fn, GDS_READWRITE);
    CHECK(f, "open the damaged %s for writing", fn);
    if (!f) return;
    a = gds_child_by_name(gds_root(f), "bad");
    CHECK(a && gds_delete_node(a) == 0, "delete the damaged node");
    CHECK(gds_close(f) == 0, "close %s", fn);

    f = gds_open(fn, GDS_READ);
    CHECK(f, "open %s", fn);
    if (!f) return;
    CHECK(gds_node_exists(gds_root(f), "bad") == 0, "bad is deleted");
    CHECK(check_array(gds_root(f), "good", N, N), "read good after deleting bad");
    CHECK(gds_close(f) == 0, "close %s", fn);
    remove(fn);
}

static void damaged_description(void)
{
    const char *fn = "reopen_desc.gds";

    gds_file_t *f = gds_open(fn, GDS_CREATE);
    CHECK(f, "create %s", fn);
    if (!f) return;
    gds_node_t *a = gds_add_array(gds_root(f), "bad", "int32");
    CHECK(a && gds_append(a, data, N, GDS_SV_INT32) == 0, "write bad");
    a = gds_add_array(gds_root(f), "good", "int16");
    CHECK(a && gds_append(a, data, N, GDS_SV_INT32) == 0, "write good");
    CHECK(gds_close(f) == 0, "close %s", fn);

    /* the class of "bad" becomes one that does not exist */
    unsigned char from[16], to[16];
    size_t len = class_name("dInt32", from);
    class_name("dQnt32", to);
    CHECK(replace_first(fn, from, to, len), "find the class of bad in %s", fn);

    f = gds_open(fn, GDS_READWRITE);
    CHECK(f, "open the damaged %s for writing", fn);
    if (!f) return;
    gds_node_t *root = gds_root(f);
    CHECK(gds_num_child(root) == 2, "two nodes");
    a = gds_child_by_name(root, "bad");
    CHECK(a == NULL && strstr(gds_last_error(), "dQnt32") != NULL,
        "loading the damaged node should give the error");
    a = gds_child_by_name(root, "bad");   /* then a node of unknown type */
    CHECK(a != NULL, "the damaged node, accessed again");
    CHECK(a && gds_attr_set_int(a, "x", 1) != 0 &&
        strstr(gds_last_error(), "could not be loaded") != NULL,
        "an attribute of the damaged node should be refused");
    CHECK(a && gds_read_data(a, got, N, GDS_SV_INT32) != 0,
        "reading the damaged node should fail");
    CHECK(check_array(root, "good", N, N), "read good");
    CHECK(gds_close(f) == 0, "close the damaged %s", fn);

    f = gds_open(fn, GDS_READWRITE);
    CHECK(f, "open the damaged %s for writing", fn);
    if (!f) return;
    a = gds_child_by_name(gds_root(f), "bad");
    if (!a) a = gds_child_by_name(gds_root(f), "bad");
    CHECK(a && gds_delete_node(a) == 0, "delete the damaged node");
    CHECK(gds_close(f) == 0, "close %s", fn);

    f = gds_open(fn, GDS_READ);
    CHECK(f, "open %s", fn);
    if (!f) return;
    CHECK(gds_node_exists(gds_root(f), "bad") == 0, "bad is deleted");
    CHECK(check_array(gds_root(f), "good", N, N), "read good after deleting bad");
    CHECK(gds_close(f) == 0, "close %s", fn);
    remove(fn);
}

int main(void)
{
    uint32_t x = 2026;
    for (int i = 0; i < N; i++) {
        x = x * 1103515245u + 12345u;
        data[i] = (int32_t)((x >> 16) % 100) + i / 100;
    }

    printf("compression of an empty array after reopening\n");
    empty_array_compression();
    printf("appending to a compressed array after reopening\n");
    append_compressed();
    printf("an array with damaged compressed data\n");
    damaged_compressed();
    printf("an array with a damaged description\n");
    damaged_description();

    if (failed) { printf("%d check(s) failed\n", failed); return 1; }
    printf("OK\n");
    return 0;
}
