/*
 * corearray_genetics.hpp -- the parts shared by the header-only C++ wrappers
 * of the genetics readers, corearray_snp.hpp and corearray_seq.hpp, which
 * include it: the error type, the selection actions and the memory layouts.
 *
 * C++11. Part of libCoreArray. LGPL-3.
 */
#ifndef COREARRAY_GENETICS_HPP_
#define COREARRAY_GENETICS_HPP_

#include "corearray.h"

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

/* How a new selection is combined with the current one (gds_snp_sel_t,
 * gds_seq_sel_t). */
enum class Sel
{
    Set       = 0,  /* replace the current selection */
    Intersect = 1,  /* keep what is in both          */
    Union     = 2   /* keep what is in either        */
};

/* The memory layout of a matrix of genotypes (gds_snp_layout_t,
 * gds_seq_layout_t): the values of a SNP (or variant) are contiguous, or
 * those of a sample. */
enum class Layout
{
    SNPMajor     = 0,  /* [snp][sample]          */
    VariantMajor = 0,  /* [variant][sample]...   */
    SampleMajor  = 1   /* [sample][snp or variant] */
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

/* Unpack the result of a _str function, `count` strings, into strings. */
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

/* count x other, or 0 if either is not positive. */
inline size_t matrix_size(int64_t count, int64_t other, int64_t elem = 1)
{
    return (count > 0 && other > 0 && elem > 0) ?
        (size_t)count * (size_t)other * (size_t)elem : 0;
}

} /* namespace detail */

} /* namespace gds */

#endif /* COREARRAY_GENETICS_HPP_ */
