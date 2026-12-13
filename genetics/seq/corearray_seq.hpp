/*
 * corearray_seq.hpp -- a header-only C++ wrapper of corearray_seq.h, to read
 * SeqArray files (the GDS format of the SeqArray R package).
 *
 *     #include <corearray_seq.hpp>
 *
 *     gds::SeqFile f("CEU_Exon.gds");
 *     f.select_chrom("1", 0, 50000000);
 *     std::vector<int8_t> g = f.geno_by_variant(0, 100);  // [variant][sample][ploidy]
 *     std::vector<double> d = f.dosage_by_variant(0, 100); // [variant][sample]
 *     gds::FieldValues<int32_t> ac = f.info<int32_t>("AC");
 *     gds::VariantStats st = f.variant_stats();
 *
 * It is built on the C API only, so it does not depend on the C++ ABI of the
 * library. Errors throw gds::Error. The conventions are those of
 * corearray_seq.h: indices start at 0, the selection applies to every read,
 * genotypes are allele indices or -1 if missing, and dosages are -1 (or NaN)
 * if missing. A `count` < 0 reads to the last selected variant (or sample).
 * corearray_snp.hpp can be included too: they share gds::Error, gds::Sel
 * and gds::Layout. C++11.
 *
 * Part of libCoreArray. LGPL-3.
 */
#ifndef COREARRAY_SEQ_HPP_
#define COREARRAY_SEQ_HPP_

#include "corearray_seq.h"
#include "corearray_genetics.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace gds {

/* The alleles a dosage counts (gds_seq_dosage_t). */
enum class Dosage
{
    Ref = GDS_SEQ_DOSAGE_REF,   /* the reference allele */
    Alt = GDS_SEQ_DOSAGE_ALT    /* the other alleles    */
};

/* The values of an INFO or FORMAT field for some variants: the number of
 * values (INFO) or entries (FORMAT) of each variant, and the values,
 * concatenated (FORMAT: [entry][sample] for each variant). */
template<typename T>
struct FieldValues
{
    std::vector<int32_t> count;
    std::vector<T> values;
};

/* The statistics of the selected variants (gds_seq_variant_stats()). */
struct VariantStats
{
    std::vector<double> ref_freq;  /* frequency of the reference allele */
    std::vector<double> maf;       /* minor allele frequency */
    std::vector<double> missing;   /* missing rate */
};

/* A SeqArray file opened for reading. Movable, not copyable. */
class SeqFile
{
public:
    /* Open a local file or a cloud URL. */
    explicit SeqFile(const std::string &filename):
        g_(gds_seq_open(filename.c_str()))
    {
        if (!g_) throw Error(gds_last_error());
    }
    /* Use a file opened with gds_open() or gds_open_cloud(); it must stay
     * open while this object exists. */
    explicit SeqFile(gds_file_t *file): g_(gds_seq_from_file(file))
    {
        if (!g_) throw Error(gds_last_error());
    }
    ~SeqFile() { if (g_) gds_seq_close(g_); }

    SeqFile(SeqFile &&o) noexcept: g_(o.g_) { o.g_ = NULL; }
    SeqFile &operator=(SeqFile &&o) noexcept
    {
        if (this != &o)
        {
            if (g_) gds_seq_close(g_);
            g_ = o.g_; o.g_ = NULL;
        }
        return *this;
    }
    SeqFile(const SeqFile &) = delete;
    SeqFile &operator=(const SeqFile &) = delete;

    /* The C handle and the underlying file. */
    gds_seq_t *handle() const { return g_; }
    gds_file_t *file() const { return gds_seq_file(g_); }

    int ploidy() const
    {
        int rc = gds_seq_ploidy(g_);
        detail::check(rc);
        return rc;
    }

    /* ---- counts ---- */
    int64_t num_sample(bool selected = true) const
    {
        int64_t n = gds_seq_num_sample(g_, selected ? 1 : 0);
        detail::check(n);
        return n;
    }
    int64_t num_variant(bool selected = true) const
    {
        int64_t n = gds_seq_num_variant(g_, selected ? 1 : 0);
        detail::check(n);
        return n;
    }

    /* ---- selection: indices and masks refer to all samples or variants ---- */
    void select_samples(const std::vector<int64_t> &idx, Sel action = Sel::Set)
    {
        detail::check(gds_seq_select_sample_index(g_, idx.data(),
            (int64_t)idx.size(), (gds_seq_sel_t)action));
    }
    void select_variants(const std::vector<int64_t> &idx,
        Sel action = Sel::Set)
    {
        detail::check(gds_seq_select_variant_index(g_, idx.data(),
            (int64_t)idx.size(), (gds_seq_sel_t)action));
    }
    void select_sample_mask(const std::vector<uint8_t> &mask,
        Sel action = Sel::Set)
    {
        detail::check(gds_seq_select_sample_mask(g_, mask.data(),
            (int64_t)mask.size(), (gds_seq_sel_t)action));
    }
    void select_variant_mask(const std::vector<uint8_t> &mask,
        Sel action = Sel::Set)
    {
        detail::check(gds_seq_select_variant_mask(g_, mask.data(),
            (int64_t)mask.size(), (gds_seq_sel_t)action));
    }
    void select_sample_ids(const std::vector<std::string> &ids,
        Sel action = Sel::Set)
    {
        std::vector<const char *> p = detail::c_strings(ids);
        detail::check(gds_seq_select_sample_id(g_, p.data(),
            (int64_t)p.size(), (gds_seq_sel_t)action));
    }
    void select_variant_ids(const std::vector<std::string> &ids,
        Sel action = Sel::Set)
    {
        std::vector<const char *> p = detail::c_strings(ids);
        detail::check(gds_seq_select_variant_id(g_, p.data(),
            (int64_t)p.size(), (gds_seq_sel_t)action));
    }
    /* Variants on `chrom` with from <= position <= to (to < 0: no upper
     * bound). */
    void select_chrom(const std::string &chrom, int64_t from = 0,
        int64_t to = -1, Sel action = Sel::Set)
    {
        detail::check(gds_seq_select_chrom(g_, chrom.c_str(), from, to,
            (gds_seq_sel_t)action));
    }
    void select_all() { detail::check(gds_seq_select_all(g_)); }
    /* Save the selection, and restore the last one saved. */
    void push_selection() { detail::check(gds_seq_push_selection(g_)); }
    void pop_selection() { detail::check(gds_seq_pop_selection(g_)); }

    std::vector<uint8_t> sample_mask() const
    {
        std::vector<uint8_t> m((size_t)num_sample(false));
        detail::check(gds_seq_get_sample_mask(g_, m.data(), (int64_t)m.size()));
        return m;
    }
    std::vector<uint8_t> variant_mask() const
    {
        std::vector<uint8_t> m((size_t)num_variant(false));
        detail::check(gds_seq_get_variant_mask(g_, m.data(),
            (int64_t)m.size()));
        return m;
    }

    /* ---- variables of the selected samples / variants ---- */
    template<typename T>
    std::vector<T> sample_var(const std::string &name, int64_t start = 0,
        int64_t count = -1) const
    {
        if (count < 0) count = num_sample() - start;
        std::vector<T> v((size_t)(count > 0 ? count : 0));
        detail::check(gds_seq_read_sample_var(g_, name.c_str(), start, count,
            v.data(), (int64_t)v.size(), detail::SVType<T>::value));
        return v;
    }
    /* Also "$num_allele". */
    template<typename T>
    std::vector<T> variant_var(const std::string &name, int64_t start = 0,
        int64_t count = -1) const
    {
        if (count < 0) count = num_variant() - start;
        std::vector<T> v((size_t)(count > 0 ? count : 0));
        detail::check(gds_seq_read_variant_var(g_, name.c_str(), start, count,
            v.data(), (int64_t)v.size(), detail::SVType<T>::value));
        return v;
    }
    std::vector<std::string> sample_str(const std::string &name,
        int64_t start = 0, int64_t count = -1) const
    {
        if (count < 0) count = num_sample() - start;
        gds_seq_t *g = g_;
        return detail::read_strings(count,
            [&](char *buf, int64_t size, int32_t *len) {
                return gds_seq_read_sample_str(g, name.c_str(), start, count,
                    buf, size, len);
            });
    }
    /* Also "$ref", "$alt", "$chrom_pos", "$chrom_pos_allele". */
    std::vector<std::string> variant_str(const std::string &name,
        int64_t start = 0, int64_t count = -1) const
    {
        if (count < 0) count = num_variant() - start;
        gds_seq_t *g = g_;
        return detail::read_strings(count,
            [&](char *buf, int64_t size, int32_t *len) {
                return gds_seq_read_variant_str(g, name.c_str(), start, count,
                    buf, size, len);
            });
    }

    std::vector<std::string> sample_id() const { return sample_str("sample.id"); }
    std::vector<int32_t> variant_id() const
        { return variant_var<int32_t>("variant.id"); }
    std::vector<int32_t> position() const
        { return variant_var<int32_t>("position"); }
    std::vector<std::string> chromosome() const
        { return variant_str("chromosome"); }
    std::vector<std::string> allele() const { return variant_str("allele"); }
    std::vector<std::string> ref() const { return variant_str("$ref"); }
    std::vector<std::string> alt() const { return variant_str("$alt"); }

    /* ---- genotypes, dosages and phases of the selected variants [start,
     * start+count) and all selected samples ---- */
    /* T is int8_t, int16_t or int32_t: [variant][sample][ploidy] (or
     * [sample][variant][ploidy]). */
    template<typename T = int8_t>
    std::vector<T> geno_by_variant(int64_t start = 0, int64_t count = -1,
        Layout layout = Layout::VariantMajor) const
    {
        if (count < 0) count = num_variant() - start;
        std::vector<T> v(detail::matrix_size(count, num_sample(), ploidy()));
        detail::check(gds_seq_read_geno_by_variant(g_, start, count,
            v.data(), (int64_t)v.size(), detail::SVType<T>::value,
            (gds_seq_layout_t)layout));
        return v;
    }
    /* T is int8_t, float or double (float or double only in a file of
     * dosages): [variant][sample] (or [sample][variant]). */
    template<typename T = double>
    std::vector<T> dosage_by_variant(int64_t start = 0, int64_t count = -1,
        Dosage allele = Dosage::Ref, Layout layout = Layout::VariantMajor) const
    {
        if (count < 0) count = num_variant() - start;
        std::vector<T> v(detail::matrix_size(count, num_sample()));
        detail::check(gds_seq_read_dosage_by_variant(g_, start, count,
            v.data(), (int64_t)v.size(), detail::SVType<T>::value,
            (gds_seq_dosage_t)allele, (gds_seq_layout_t)layout));
        return v;
    }
    /* [variant][sample][ploidy - 1] (or [sample][variant][ploidy - 1]). */
    std::vector<int8_t> phase_by_variant(int64_t start = 0, int64_t count = -1,
        Layout layout = Layout::VariantMajor) const
    {
        if (count < 0) count = num_variant() - start;
        std::vector<int8_t> v(detail::matrix_size(count, num_sample(),
            ploidy() - 1));
        detail::check(gds_seq_read_phase_by_variant(g_, start, count,
            v.data(), (int64_t)v.size(), (gds_seq_layout_t)layout));
        return v;
    }

    /* ---- the same by sample: the selected samples [start, start+count)
     * and all selected variants, [sample][variant]... by default; they
     * need the data stored by sample, genotype/~data ..., as written by
     * seqOptimize(target="by.sample") in SeqArray ---- */
    template<typename T = int8_t>
    std::vector<T> geno_by_sample(int64_t start = 0, int64_t count = -1,
        Layout layout = Layout::SampleMajor) const
    {
        if (count < 0) count = num_sample() - start;
        std::vector<T> v(detail::matrix_size(count, num_variant(), ploidy()));
        detail::check(gds_seq_read_geno_by_sample(g_, start, count,
            v.data(), (int64_t)v.size(), detail::SVType<T>::value,
            (gds_seq_layout_t)layout));
        return v;
    }
    template<typename T = double>
    std::vector<T> dosage_by_sample(int64_t start = 0, int64_t count = -1,
        Dosage allele = Dosage::Ref, Layout layout = Layout::SampleMajor) const
    {
        if (count < 0) count = num_sample() - start;
        std::vector<T> v(detail::matrix_size(count, num_variant()));
        detail::check(gds_seq_read_dosage_by_sample(g_, start, count,
            v.data(), (int64_t)v.size(), detail::SVType<T>::value,
            (gds_seq_dosage_t)allele, (gds_seq_layout_t)layout));
        return v;
    }
    std::vector<int8_t> phase_by_sample(int64_t start = 0, int64_t count = -1,
        Layout layout = Layout::SampleMajor) const
    {
        if (count < 0) count = num_sample() - start;
        std::vector<int8_t> v(detail::matrix_size(count, num_variant(),
            ploidy() - 1));
        detail::check(gds_seq_read_phase_by_sample(g_, start, count,
            v.data(), (int64_t)v.size(), (gds_seq_layout_t)layout));
        return v;
    }

    /* ---- INFO and FORMAT fields, e.g. "AC" or "annotation/info/AC" ---- */
    template<typename T>
    FieldValues<T> info(const std::string &name, int64_t start = 0,
        int64_t count = -1) const
    {
        return read_field<T>(false, name, start, count);
    }
    FieldValues<std::string> info_str(const std::string &name,
        int64_t start = 0, int64_t count = -1) const
    {
        return read_field_str(false, name, start, count);
    }
    template<typename T>
    FieldValues<T> format(const std::string &name, int64_t start = 0,
        int64_t count = -1) const
    {
        return read_field<T>(true, name, start, count);
    }
    FieldValues<std::string> format_str(const std::string &name,
        int64_t start = 0, int64_t count = -1) const
    {
        return read_field_str(true, name, start, count);
    }

    /* ---- summary statistics ---- */
    VariantStats variant_stats() const
    {
        VariantStats st;
        size_t n = (size_t)num_variant();
        st.ref_freq.resize(n); st.maf.resize(n); st.missing.resize(n);
        detail::check(gds_seq_variant_stats(g_, st.ref_freq.data(),
            st.maf.data(), st.missing.data(), (int64_t)n));
        return st;
    }
    std::vector<double> sample_missing() const
    {
        std::vector<double> v((size_t)num_sample());
        detail::check(gds_seq_sample_missing(g_, v.data(), (int64_t)v.size()));
        return v;
    }

private:
    gds_seq_t *g_;

    /* The number of values (INFO) or entries (FORMAT) per variant in
     * `count`, and the number of values in all. */
    int64_t field_count(bool format, const std::string &name, int64_t start,
        int64_t &count, std::vector<int32_t> &per) const
    {
        if (count < 0) count = num_variant() - start;
        per.assign((size_t)(count > 0 ? count : 0), 0);
        int64_t total = format ?
            gds_seq_format_count(g_, name.c_str(), start, count, per.data()) :
            gds_seq_info_count(g_, name.c_str(), start, count, per.data());
        detail::check(total);
        return format ? total * num_sample() : total;
    }

    template<typename T>
    FieldValues<T> read_field(bool format, const std::string &name,
        int64_t start, int64_t count) const
    {
        FieldValues<T> f;
        int64_t n = field_count(format, name, start, count, f.count);
        f.values.resize((size_t)n);
        detail::check(format ?
            gds_seq_read_format(g_, name.c_str(), start, count,
                f.values.data(), n, detail::SVType<T>::value) :
            gds_seq_read_info(g_, name.c_str(), start, count,
                f.values.data(), n, detail::SVType<T>::value));
        return f;
    }

    FieldValues<std::string> read_field_str(bool format,
        const std::string &name, int64_t start, int64_t count) const
    {
        FieldValues<std::string> f;
        int64_t n = field_count(format, name, start, count, f.count);
        gds_seq_t *g = g_;
        f.values = detail::read_strings(n,
            [&](char *buf, int64_t size, int32_t *len) {
                return format ?
                    gds_seq_read_format_str(g, name.c_str(), start, count,
                        buf, size, len) :
                    gds_seq_read_info_str(g, name.c_str(), start, count,
                        buf, size, len);
            });
        return f;
    }
};

} /* namespace gds */

#endif /* COREARRAY_SEQ_HPP_ */
