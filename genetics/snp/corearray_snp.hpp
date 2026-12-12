/*
 * corearray_snp.hpp -- a header-only C++ wrapper of corearray_snp.h, to read
 * SNP GDS files (the format of the SNPRelate R package).
 *
 *     #include <corearray_snp.hpp>
 *
 *     gds::SNPFile f("hapmap_geno.gds");
 *     f.select_chrom("1");
 *     std::vector<int8_t> g = f.geno_by_snp(0, 100);  // 100 SNPs x samples
 *     gds::SNPStats st = f.snp_stats();
 *
 * It is built on the C API only, so it does not depend on the C++ ABI of the
 * library. Errors throw gds::Error. The conventions are those of
 * corearray_snp.h: indices start at 0, the selection applies to every read,
 * genotypes are 0, 1, 2 or -1 if missing, and dosages are NaN if missing.
 * C++11.
 *
 * Part of libCoreArray. LGPL-3.
 */
#ifndef COREARRAY_SNP_HPP_
#define COREARRAY_SNP_HPP_

#include "corearray_snp.h"

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace gds {

/* An error reported by the library. */
class Error: public std::runtime_error
{
public:
    explicit Error(const std::string &msg): std::runtime_error(msg) {}
};

namespace detail {

inline void check(int64_t rc)
{
    if (rc < 0) throw Error(gds_last_error());
}

template<typename T> struct SVType;
template<> struct SVType<int8_t>   { static const gds_svtype_t value = GDS_SV_INT8; };
template<> struct SVType<uint8_t>  { static const gds_svtype_t value = GDS_SV_UINT8; };
template<> struct SVType<int16_t>  { static const gds_svtype_t value = GDS_SV_INT16; };
template<> struct SVType<uint16_t> { static const gds_svtype_t value = GDS_SV_UINT16; };
template<> struct SVType<int32_t>  { static const gds_svtype_t value = GDS_SV_INT32; };
template<> struct SVType<uint32_t> { static const gds_svtype_t value = GDS_SV_UINT32; };
template<> struct SVType<int64_t>  { static const gds_svtype_t value = GDS_SV_INT64; };
template<> struct SVType<uint64_t> { static const gds_svtype_t value = GDS_SV_UINT64; };
template<> struct SVType<float>    { static const gds_svtype_t value = GDS_SV_FLOAT32; };
template<> struct SVType<double>   { static const gds_svtype_t value = GDS_SV_FLOAT64; };

/* Unpack the result of a _str function into strings. */
template<typename F>
std::vector<std::string> read_strings(int64_t count, F read)
{
    std::vector<std::string> out;
    if (count <= 0) return out;
    std::vector<int32_t> len((size_t)count);
    int64_t total = read((char *)NULL, (int64_t)0, &len[0]);
    check(total);
    std::string buf((size_t)total, '\0');
    if (total > 0) check(read(&buf[0], total, &len[0]));
    out.reserve((size_t)count);
    size_t off = 0;
    for (size_t i = 0; i < (size_t)count; i++)
    {
        out.push_back(buf.substr(off, (size_t)len[i]));
        off += (size_t)len[i];
    }
    return out;
}

inline std::vector<const char *> c_strings(const std::vector<std::string> &s)
{
    std::vector<const char *> p(s.size());
    for (size_t i = 0; i < s.size(); i++) p[i] = s[i].c_str();
    return p;
}

} /* namespace detail */

/* The memory layout of a genotype matrix (gds_snp_layout_t). */
enum class Layout
{
    SNPMajor    = GDS_SNP_LAYOUT_SNP_MAJOR,     /* [snp][sample]    */
    SampleMajor = GDS_SNP_LAYOUT_SAMPLE_MAJOR   /* [sample][snp]    */
};

/* How a new selection is combined with the current one (gds_snp_sel_t). */
enum class Sel
{
    Set       = GDS_SNP_SEL_SET,
    Intersect = GDS_SNP_SEL_INTERSECT,
    Union     = GDS_SNP_SEL_UNION
};

/* The statistics of the selected SNPs (gds_snp_snp_stats()). */
struct SNPStats
{
    std::vector<double> afreq;    /* frequency of allele A */
    std::vector<double> maf;      /* minor allele frequency */
    std::vector<double> missing;  /* missing rate */
};

/* A SNP GDS file opened for reading. Movable, not copyable. */
class SNPFile
{
public:
    /* Open a local file or a cloud URL. */
    explicit SNPFile(const std::string &filename):
        g_(gds_snp_open(filename.c_str()))
    {
        if (!g_) throw Error(gds_last_error());
    }
    /* Use a file opened with gds_open() or gds_open_cloud(); it must stay
     * open while this object exists. */
    explicit SNPFile(gds_file_t *file): g_(gds_snp_from_file(file))
    {
        if (!g_) throw Error(gds_last_error());
    }
    ~SNPFile() { if (g_) gds_snp_close(g_); }

    SNPFile(SNPFile &&o) noexcept: g_(o.g_) { o.g_ = NULL; }
    SNPFile &operator=(SNPFile &&o) noexcept
    {
        if (this != &o)
        {
            if (g_) gds_snp_close(g_);
            g_ = o.g_; o.g_ = NULL;
        }
        return *this;
    }
    SNPFile(const SNPFile &) = delete;
    SNPFile &operator=(const SNPFile &) = delete;

    /* The C handle and the underlying file. */
    gds_snp_t *handle() const { return g_; }
    gds_file_t *file() const { return gds_snp_file(g_); }

    bool is_dosage() const
    {
        int rc = gds_snp_is_dosage(g_);
        detail::check(rc);
        return rc != 0;
    }
    Layout storage_layout() const
    {
        int rc = gds_snp_storage_layout(g_);
        detail::check(rc);
        return (Layout)rc;
    }

    /* ---- counts ---- */
    int64_t num_sample(bool selected = true) const
    {
        int64_t n = gds_snp_num_sample(g_, selected ? 1 : 0);
        detail::check(n);
        return n;
    }
    int64_t num_snp(bool selected = true) const
    {
        int64_t n = gds_snp_num_snp(g_, selected ? 1 : 0);
        detail::check(n);
        return n;
    }

    /* ---- selection: indices and masks refer to all samples or SNPs ---- */
    void select_samples(const std::vector<int64_t> &idx, Sel action = Sel::Set)
    {
        detail::check(gds_snp_select_sample_index(g_, idx.data(),
            (int64_t)idx.size(), (gds_snp_sel_t)action));
    }
    void select_snps(const std::vector<int64_t> &idx, Sel action = Sel::Set)
    {
        detail::check(gds_snp_select_snp_index(g_, idx.data(),
            (int64_t)idx.size(), (gds_snp_sel_t)action));
    }
    void select_sample_mask(const std::vector<uint8_t> &mask,
        Sel action = Sel::Set)
    {
        detail::check(gds_snp_select_sample_mask(g_, mask.data(),
            (int64_t)mask.size(), (gds_snp_sel_t)action));
    }
    void select_snp_mask(const std::vector<uint8_t> &mask,
        Sel action = Sel::Set)
    {
        detail::check(gds_snp_select_snp_mask(g_, mask.data(),
            (int64_t)mask.size(), (gds_snp_sel_t)action));
    }
    void select_sample_ids(const std::vector<std::string> &ids,
        Sel action = Sel::Set)
    {
        std::vector<const char *> p = detail::c_strings(ids);
        detail::check(gds_snp_select_sample_id(g_, p.data(),
            (int64_t)p.size(), (gds_snp_sel_t)action));
    }
    void select_snp_ids(const std::vector<std::string> &ids,
        Sel action = Sel::Set)
    {
        std::vector<const char *> p = detail::c_strings(ids);
        detail::check(gds_snp_select_snp_id(g_, p.data(),
            (int64_t)p.size(), (gds_snp_sel_t)action));
    }
    /* SNPs on `chrom` with from <= position <= to (to < 0: no upper bound). */
    void select_chrom(const std::string &chrom, int64_t from = 0,
        int64_t to = -1, Sel action = Sel::Set)
    {
        detail::check(gds_snp_select_chrom(g_, chrom.c_str(), from, to,
            (gds_snp_sel_t)action));
    }
    void select_all() { detail::check(gds_snp_select_all(g_)); }

    std::vector<uint8_t> sample_mask() const
    {
        std::vector<uint8_t> m((size_t)num_sample(false));
        detail::check(gds_snp_get_sample_mask(g_, m.data(), (int64_t)m.size()));
        return m;
    }
    std::vector<uint8_t> snp_mask() const
    {
        std::vector<uint8_t> m((size_t)num_snp(false));
        detail::check(gds_snp_get_snp_mask(g_, m.data(), (int64_t)m.size()));
        return m;
    }

    /* ---- variables of the selected samples / SNPs ----
     * `count` < 0 reads to the last selected one. */
    template<typename T>
    std::vector<T> sample_var(const std::string &name, int64_t start = 0,
        int64_t count = -1) const
    {
        if (count < 0) count = num_sample() - start;
        std::vector<T> v((size_t)(count > 0 ? count : 0));
        detail::check(gds_snp_read_sample_var(g_, name.c_str(), start, count,
            v.data(), (int64_t)v.size(), detail::SVType<T>::value));
        return v;
    }
    template<typename T>
    std::vector<T> snp_var(const std::string &name, int64_t start = 0,
        int64_t count = -1) const
    {
        if (count < 0) count = num_snp() - start;
        std::vector<T> v((size_t)(count > 0 ? count : 0));
        detail::check(gds_snp_read_snp_var(g_, name.c_str(), start, count,
            v.data(), (int64_t)v.size(), detail::SVType<T>::value));
        return v;
    }
    std::vector<std::string> sample_str(const std::string &name,
        int64_t start = 0, int64_t count = -1) const
    {
        if (count < 0) count = num_sample() - start;
        gds_snp_t *g = g_;
        return detail::read_strings(count,
            [&](char *buf, int64_t size, int32_t *len) {
                return gds_snp_read_sample_str(g, name.c_str(), start, count,
                    buf, size, len);
            });
    }
    std::vector<std::string> snp_str(const std::string &name,
        int64_t start = 0, int64_t count = -1) const
    {
        if (count < 0) count = num_snp() - start;
        gds_snp_t *g = g_;
        return detail::read_strings(count,
            [&](char *buf, int64_t size, int32_t *len) {
                return gds_snp_read_snp_str(g, name.c_str(), start, count,
                    buf, size, len);
            });
    }

    std::vector<std::string> sample_id() const { return sample_str("sample.id"); }
    std::vector<std::string> snp_id() const { return snp_str("snp.id"); }
    std::vector<int32_t> snp_position() const
        { return snp_var<int32_t>("snp.position"); }
    std::vector<std::string> snp_chromosome() const
        { return snp_str("snp.chromosome"); }
    std::vector<std::string> snp_allele() const { return snp_str("snp.allele"); }

    /* ---- genotypes and dosages ----
     * by_snp: the selected SNPs [start, start+count) and all selected
     * samples; by_sample: the reverse. `count` < 0 reads to the end. */
    std::vector<int8_t> geno_by_snp(int64_t start = 0, int64_t count = -1,
        Layout layout = Layout::SNPMajor) const
    {
        if (count < 0) count = num_snp() - start;
        std::vector<int8_t> v(matrix_size(count, num_sample()));
        detail::check(gds_snp_read_geno_by_snp(g_, start, count, v.data(),
            (int64_t)v.size(), (gds_snp_layout_t)layout));
        return v;
    }
    std::vector<int8_t> geno_by_sample(int64_t start = 0, int64_t count = -1,
        Layout layout = Layout::SampleMajor) const
    {
        if (count < 0) count = num_sample() - start;
        std::vector<int8_t> v(matrix_size(count, num_snp()));
        detail::check(gds_snp_read_geno_by_sample(g_, start, count, v.data(),
            (int64_t)v.size(), (gds_snp_layout_t)layout));
        return v;
    }
    /* T is float or double. */
    template<typename T = double>
    std::vector<T> dosage_by_snp(int64_t start = 0, int64_t count = -1,
        Layout layout = Layout::SNPMajor) const
    {
        if (count < 0) count = num_snp() - start;
        std::vector<T> v(matrix_size(count, num_sample()));
        detail::check(gds_snp_read_dosage_by_snp(g_, start, count, v.data(),
            (int64_t)v.size(), detail::SVType<T>::value,
            (gds_snp_layout_t)layout));
        return v;
    }
    template<typename T = double>
    std::vector<T> dosage_by_sample(int64_t start = 0, int64_t count = -1,
        Layout layout = Layout::SampleMajor) const
    {
        if (count < 0) count = num_sample() - start;
        std::vector<T> v(matrix_size(count, num_snp()));
        detail::check(gds_snp_read_dosage_by_sample(g_, start, count,
            v.data(), (int64_t)v.size(), detail::SVType<T>::value,
            (gds_snp_layout_t)layout));
        return v;
    }

    /* ---- summary statistics ---- */
    SNPStats snp_stats() const
    {
        SNPStats st;
        size_t n = (size_t)num_snp();
        st.afreq.resize(n); st.maf.resize(n); st.missing.resize(n);
        detail::check(gds_snp_snp_stats(g_, st.afreq.data(), st.maf.data(),
            st.missing.data(), (int64_t)n));
        return st;
    }
    std::vector<double> sample_missing() const
    {
        std::vector<double> v((size_t)num_sample());
        detail::check(gds_snp_sample_missing(g_, v.data(), (int64_t)v.size()));
        return v;
    }

private:
    gds_snp_t *g_;

    static size_t matrix_size(int64_t count, int64_t other)
    {
        return (count > 0 && other > 0) ? (size_t)count * (size_t)other : 0;
    }
};

} /* namespace gds */

#endif /* COREARRAY_SNP_HPP_ */
