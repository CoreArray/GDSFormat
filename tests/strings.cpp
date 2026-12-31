// Variable-length strings ("string", dStr8) read through the C API (fixed in
// gdsfmt 1.50.3):
//
//   1. if the program stopped after the file was synchronized, the strings
//      appended to the array later, after the file was opened again, were
//      saved at a wrong position;
//   2. reading a string with a damaged length could take very long and use a
//      huge amount of memory; it gives an error now.
//
// The strings are written with the C++ API, since the C API cannot write them.
//
//   ./strings
#include <CoreArray/CoreArray.h>
#include <corearray.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace CoreArray;

static int failed = 0;

static void check(bool ok, const std::string &msg)
{
    std::printf("  %-44s %s\n", msg.c_str(), ok ? "ok" : "FAIL");
    if (!ok)
    {
        std::printf("    last error: %s\n", gds_last_error());
        failed++;
    }
}

// read `count` strings from `start` with the C API
static bool read_str(gds_node_t *a, int64_t start, int64_t count,
    std::vector<std::string> &out)
{
    out.clear();
    if (!a) return false;
    std::vector<int32_t> len(count + 1);
    int64_t n = gds_read_str(a, start, count, NULL, 0, &len[0]);
    if (n < 0) return false;
    std::vector<char> buf(n + 1);
    if (gds_read_str(a, start, count, &buf[0], n, &len[0]) != n) return false;
    for (int64_t i = 0, off = 0; i < count; off += len[i++])
        out.push_back(std::string(&buf[off], len[i]));
    return true;
}

static void append(CdAbstractArray *a, const std::vector<UTF8String> &v)
{
    a->Append(&v[0], (ssize_t)v.size(), svStrUTF8);
}

static std::vector<UTF8String> strings(const std::vector<int> &v)
{
    std::vector<UTF8String> s;
    for (size_t i = 0; i < v.size(); i++) s.push_back(UTF8String(std::to_string(v[i])));
    return s;
}

static bool copy_file(const char *from, const char *to)
{
    FILE *in = std::fopen(from, "rb"), *out = std::fopen(to, "wb");
    char buf[65536];
    size_t n;
    bool ok = in && out;
    while (ok && (n = std::fread(buf, 1, sizeof buf, in)) > 0)
        ok = std::fwrite(buf, 1, n, out) == n;
    if (in) std::fclose(in);
    if (out) std::fclose(out);
    return ok;
}

static void sync_append()
{
    const char *fn = "strings.gds", *copy = "strings_copy.gds";
    C_UInt32 x = 1000;
    std::vector<int> v1a(1000, 7), v1b(100000), v2;
    for (size_t i = 0; i < v1b.size(); i++)
    {
        x = x * 1103515245u + 12345u;
        v1b[i] = (x >> 16) % 10;
    }
    for (int i = 0; i < 50000; i++)
        { v2.push_back(7); v2.push_back(7); v2.push_back(0); v2.push_back(3); }
    std::vector<int> nine;
    for (int i = 1; i <= 9; i++) nine.push_back(i);

    for (int k = 0; k < 2; k++)
    {
        const std::vector<int> &v1 = k ? v1b : v1a;
        const std::string msg = "sync, " + std::to_string(v1.size()) + " strings";
        {
            CdGDSFile f(fn, CdGDSFile::dmCreate);
            CdStr8 *a = new CdStr8;
            f.Root().AddObj(UTF8String("x"), a);
            append(a, strings(v1));
            f.SyncFile();
            // the first values continue the last one before the sync
            std::vector<int> w(300, v1.back());
            w.insert(w.end(), v2.begin(), v2.end());
            append(a, strings(w));
            // the file as it would be if the program stopped now
            copy_file(fn, copy);
            f.CloseFile();
        }

        std::vector<std::string> got;
        std::vector<UTF8String> want = strings(v1);
        gds_file_t *f = gds_open(copy, GDS_READ);
        check(f && read_str(gds_child_by_name(gds_root(f), "x"), 0, v1.size(), got) &&
            std::equal(got.begin(), got.end(), want.begin()) &&
            gds_total_count(gds_child_by_name(gds_root(f), "x")) == (int64_t)v1.size(),
            msg + ": before the sync");
        if (f) gds_close(f);

        // append to the copy
        {
            CdGDSFile f2;
            f2.LoadFile(copy, false, true);
            CdAbstractArray *a = static_cast<CdAbstractArray*>(f2.Root().Path("x"));
            append(a, strings(nine));
            append(a, strings(v2));
            f2.CloseFile();
        }
        std::vector<int> all(v1);
        all.insert(all.end(), nine.begin(), nine.end());
        all.insert(all.end(), v2.begin(), v2.end());
        want = strings(all);
        f = gds_open(copy, GDS_READ);
        gds_node_t *a = f ? gds_child_by_name(gds_root(f), "x") : NULL;
        check(a && gds_total_count(a) == (int64_t)all.size() &&
            read_str(a, 0, all.size(), got) &&
            std::equal(got.begin(), got.end(), want.begin()), msg + ": appended");
        check(read_str(a, 131072, 5, got) &&
            std::equal(got.begin(), got.end(), want.begin() + 131072),
            msg + ": random access");
        if (f) gds_close(f);
    }
    std::remove(fn);
    std::remove(copy);
}

static void damaged_length()
{
    const char *fn = "strings.gds";
    const char *s = "ABCDEFGHIJKLMNO";
    {
        CdGDSFile f(fn, CdGDSFile::dmCreate);
        CdStr8 *a = new CdStr8;
        f.Root().AddObj(UTF8String("x"), a);
        std::vector<UTF8String> v;
        v.push_back("a"); v.push_back(s); v.push_back("b");
        append(a, v);
        f.CloseFile();
    }
    // the length is the byte before the string
    std::vector<unsigned char> b;
    {
        FILE *in = std::fopen(fn, "rb");
        int c;
        while ((c = std::fgetc(in)) != EOF) b.push_back((unsigned char)c);
        std::fclose(in);
    }
    size_t i = 0;
    for (; i + 15 <= b.size(); i++)
        if (std::memcmp(&b[i], s, 15) == 0) break;
    check(i > 0 && i + 15 <= b.size() && b[i-1] == 15, "the length of the string");
    if (i == 0 || i + 15 > b.size()) return;
    static const unsigned char huge[7] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x01 };
    std::memcpy(&b[i-1], huge, sizeof(huge));
    {
        FILE *out = std::fopen(fn, "wb");
        std::fwrite(&b[0], 1, b.size(), out);
        std::fclose(out);
    }

    gds_file_t *f = gds_open(fn, GDS_READ);
    gds_node_t *a = f ? gds_child_by_name(gds_root(f), "x") : NULL;
    std::vector<std::string> got;
    check(a && !read_str(a, 0, 3, got), "a damaged length: an error");
    check(read_str(a, 0, 1, got) && got.size() == 1 && got[0] == "a",
        "the string before it");
    if (f) gds_close(f);
    std::remove(fn);
}

int main()
{
    sync_append();
    damaged_length();
    if (failed) { std::printf("%d failure(s)\n", failed); return 1; }
    std::printf("OK\n");
    return 0;
}
