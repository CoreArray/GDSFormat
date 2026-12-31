// Reads sparse arrays through the C API: the format of gdsfmt 1.50.4 used for
// new nodes ("dSpInt32", ..., and the packed real numbers "dSpReal16" and
// "dSpReal8U"), and the format before it ("dSparseInt32"). The runs of zeros
// need 1, 2 and 3 bytes in the new format, and the matrix is also read with
// multiple threads. The arrays are written with the C++ API, since the C API
// cannot create them; the C API appends to them after the file is opened
// again.
//
//   ./sparse
#include <CoreArray/CoreArray.h>
#include <corearray.h>
#include <cmath>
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

static C_UInt32 seed = 2026;
static int rnd(int n)
{
    seed = seed * 1103515245u + 12345u;
    return (int)((seed >> 8) % (C_UInt32)n);
}

// zeros in runs of 1 to 3 bytes, and a value after each run
static std::vector<C_Int32> sparse_values(int n)
{
    static const int runs[] = { 0, 1, 5, 127, 128, 300, 16383, 16384, 70000 };
    std::vector<C_Int32> v;
    while ((int)v.size() < n)
    {
        int k = runs[rnd(9)];
        for (int i = 0; i < k && (int)v.size() < n; i++) v.push_back(0);
        if ((int)v.size() < n) v.push_back(rnd(2) ? 1 + rnd(30000) : -1 - rnd(30000));
    }
    return v;
}

// the selected elements of v, with every element kept when sel is empty
template<typename T>
static std::vector<T> select(const std::vector<T> &v, const std::vector<uint8_t> &sel)
{
    std::vector<T> out;
    for (size_t i = 0; i < v.size(); i++)
        if (sel.empty() || sel[i]) out.push_back(v[i]);
    return out;
}

static std::vector<uint8_t> random_mask(int n, int percent)
{
    std::vector<uint8_t> m(n);
    for (int i = 0; i < n; i++) m[i] = rnd(100) < percent;
    return m;
}

// read a 1-D integer array as a whole, by parts and with a selection
static void check_int(gds_node_t *a, const std::vector<C_Int32> &v,
    const std::string &name)
{
    const int n = (int)v.size();
    std::vector<C_Int32> got(n);
    check(a && gds_total_count(a) == n && gds_read_data(a, &got[0], n,
        GDS_SV_INT32) == 0 && got == v, name + ": all");

    bool ok = true;
    for (int k = 0; ok && k < 50; k++)
    {
        int32_t st = rnd(n), len = rnd(n - st + 1);
        std::vector<C_Int32> part(len + 1);
        ok = gds_read_data_sub(a, &st, &len, &part[0], len, GDS_SV_INT32) == 0 &&
            std::equal(v.begin() + st, v.begin() + st + len, part.begin());
    }
    check(ok, name + ": random access");

    std::vector<uint8_t> m = random_mask(n, 10);
    std::vector<C_Int32> want = select(v, m);
    const uint8_t *sel[1] = { &m[0] };
    int32_t st = 0, len = n;
    got.assign(want.size() + 1, 0);
    check(gds_read_data_sel(a, &st, &len, sel, &got[0], (int64_t)want.size(),
        GDS_SV_INT32) == 0 && std::equal(want.begin(), want.end(), got.begin()),
        name + ": selection");

    std::vector<double> d(n);
    ok = gds_read_data(a, &d[0], n, GDS_SV_FLOAT64) == 0;
    for (int i = 0; ok && i < n; i++) ok = (d[i] == v[i]);
    check(ok, name + ": as real numbers");
}

// a packed real number in memory: the integer i is i*scale, or NaN
static bool same_real(double x, double want)
{
    return (std::isnan(want) && std::isnan(x)) || (x == want);
}

int main()
{
    const char *fn = "sparse.gds";
    const int N = 400000;
    const int NROW = 1000, NCOL = 1200;
    const double SCALE = 0.001;

    int ncol = NCOL;  // one more column is appended
    std::vector<C_Int32> v = sparse_values(N);
    // a matrix with 30% non-zero values, column by column
    std::vector<C_Int32> mat((size_t)NROW * NCOL);
    for (size_t i = 0; i < mat.size(); i++)
        mat[i] = (rnd(100) < 30) ? 1 + rnd(1000) : 0;
    // packed real numbers: multiples of the scale come back exactly
    std::vector<double> r16(N), r16_want(N), r8(N), r8_want(N);
    for (int i = 0; i < N; i++)
    {
        r16[i] = r16_want[i] = v[i] * SCALE;
        r8[i] = r8_want[i] = (v[i] % 200) * 0.01;
        if (r8[i] < 0) r8_want[i] = NAN;  // not in an unsigned integer
    }
    r16[7] = 1e6; r16_want[7] = NAN;  // out of the range
    r16[8] = NAN; r16_want[8] = NAN;
    r16[9] = 0.0004; r16_want[9] = 0;  // rounded to zero, not stored

    {
        CdGDSFile f(fn, CdGDSFile::dmCreate);
        CdSpInt32 *a = new CdSpInt32;
        f.Root().AddObj(UTF8String("new"), a);
        a->Append(&v[0], N, svInt32);
        CdSparseInt32 *b = new CdSparseInt32;
        f.Root().AddObj(UTF8String("old"), b);
        b->Append(&v[0], N, svInt32);
        CdSpReal16 *c = new CdSpReal16;
        f.Root().AddObj(UTF8String("real16"), c);
        c->SetScale(SCALE);
        c->Append(&r16[0], N, svFloat64);
        CdSpReal8u *d = new CdSpReal8u;
        f.Root().AddObj(UTF8String("real8u"), d);
        d->Append(&r8[0], N, svFloat64);
        CdSpInt32 *m = new CdSpInt32;
        f.Root().AddObj(UTF8String("matrix"), m);
        C_Int32 dims[2] = { 0, NROW };
        m->ResetDim(dims, 2);
        m->Append(&mat[0], (ssize_t)mat.size(), svInt32);
        f.CloseFile();
    }

    gds_file_t *f = gds_open(fn, GDS_READWRITE);
    if (!f) { std::printf("open: %s\n", gds_last_error()); return 1; }
    gds_node_t *root = gds_root(f);

    static const char *const names[] = { "new", "old", "real16", "real8u", "matrix" };
    static const char *const classes[] = { "dSpInt32", "dSparseInt32", "dSpReal16",
        "dSpReal8U", "dSpInt32" };
    for (int k = 0; k < 5; k++)
    {
        char buf[64] = "";
        gds_node_t *a = gds_child_by_name(root, names[k]);
        check(a && gds_storage(a, buf, sizeof(buf)) > 0 &&
            strcmp(buf, classes[k]) == 0, std::string(names[k]) + ": " + buf);
    }

    for (int pass = 0; pass < 2; pass++)
    {
        const std::string when = pass ? " (appended)" : "";
        check_int(gds_child_by_name(root, "new"), v, "new format" + when);
        check_int(gds_child_by_name(root, "old"), v, "old format" + when);

        // packed real numbers
        for (int k = 0; k < 2; k++)
        {
            gds_node_t *a = gds_child_by_name(root, k ? "real8u" : "real16");
            const std::vector<double> &want = k ? r8_want : r16_want;
            std::vector<double> got(want.size());
            bool ok = a && gds_total_count(a) == (int64_t)want.size() &&
                gds_read_data(a, &got[0], (int64_t)want.size(), GDS_SV_FLOAT64) == 0;
            for (size_t i = 0; ok && i < want.size(); i++)
                ok = same_real(got[i], want[i]);
            check(ok, std::string(k ? "real8u" : "real16") + when);

            std::vector<uint8_t> m = random_mask((int)want.size(), 10);
            std::vector<double> w = select(want, m);
            const uint8_t *sel[1] = { &m[0] };
            int32_t st = 0, len = (int32_t)want.size();
            got.assign(w.size(), 0);
            ok = gds_read_data_sel(a, &st, &len, sel, &got[0], (int64_t)w.size(),
                GDS_SV_FLOAT64) == 0;
            for (size_t i = 0; ok && i < w.size(); i++) ok = same_real(got[i], w[i]);
            check(ok, std::string(k ? "real8u" : "real16") + ": selection" + when);
        }

        // the matrix, with selected rows and columns, also with threads
        gds_node_t *a = gds_child_by_name(root, "matrix");
        std::vector<uint8_t> m0 = random_mask(ncol, 20), m1 = random_mask(NROW, 50);
        std::vector<C_Int32> want;
        for (int i = 0; i < ncol; i++)
            for (int j = 0; j < NROW; j++)
                if (m0[i] && m1[j]) want.push_back(mat[(size_t)i * NROW + j]);
        const uint8_t *sel[2] = { &m0[0], &m1[0] };
        int32_t st[2] = { 0, 0 }, len[2] = { ncol, NROW };
        std::vector<C_Int32> got(want.size());
        check(a && gds_dim(a, 0) == ncol && gds_dim(a, 1) == NROW &&
            gds_read_data_sel(a, st, len, sel, &got[0], (int64_t)got.size(),
            GDS_SV_INT32) == 0 && got == want, "matrix: selection" + when);

        gds_parnode_t *p = gds_parnode_open(a, 3);
        std::vector<C_Int32> all(mat.size());
        check(p && gds_parnode_nthread(p) == 3 && gds_parnode_nblock(p) > 1 &&
            gds_parnode_read_data_sel(p, st, len, NULL, &all[0], (int64_t)all.size(),
            GDS_SV_INT32) == 0 && all == mat, "matrix: threads" + when);
        got.assign(want.size(), 0);
        check(p && gds_parnode_read_data_sel(p, st, len, sel, &got[0],
            (int64_t)got.size(), GDS_SV_INT32) == 0 && got == want,
            "matrix: threads, selection" + when);
        gds_parnode_close(p);

        if (pass == 0)
        {
            // append with the C API, after the file is opened again
            std::vector<C_Int32> w = sparse_values(100000);
            check(gds_append(gds_child_by_name(root, "new"), &w[0],
                (int64_t)w.size(), GDS_SV_INT32) == 0, "append: new format");
            check(gds_append(gds_child_by_name(root, "old"), &w[0],
                (int64_t)w.size(), GDS_SV_INT32) == 0, "append: old format");
            v.insert(v.end(), w.begin(), w.end());

            std::vector<double> x(1000), x16(1000), x8(1000);
            for (int i = 0; i < 1000; i++)
            {
                x[i] = (i % 3) ? 0 : (i % 101) * 0.01;
                x16[i] = x[i] * 0.1;
                // on the scale of the node: 0.001 for real16, 0.01 for real8u
                x16[i] = std::round(x16[i] / SCALE) * SCALE;
            }
            check(gds_append(gds_child_by_name(root, "real16"), &x16[0], 1000,
                GDS_SV_FLOAT64) == 0, "append: real16");
            check(gds_append(gds_child_by_name(root, "real8u"), &x[0], 1000,
                GDS_SV_FLOAT64) == 0, "append: real8u");
            for (int i = 0; i < 1000; i++)
            {
                r16_want.push_back(x16[i]);
                r8_want.push_back(x[i]);
            }
            std::vector<C_Int32> col(NROW);
            for (int j = 0; j < NROW; j++) col[j] = (j % 7) ? 0 : j;
            check(gds_append(a, &col[0], NROW, GDS_SV_INT32) == 0, "append: matrix");
            mat.insert(mat.end(), col.begin(), col.end());
            ncol++;

            gds_close(f);
            f = gds_open(fn, GDS_READ);
            root = gds_root(f);
        }
    }
    gds_close(f);
    std::remove(fn);
    if (failed) { std::printf("%d failure(s)\n", failed); return 1; }
    std::printf("OK\n");
    return 0;
}
