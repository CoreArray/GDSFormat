/*
 * corearray_seq.h -- read SeqArray files, the GDS format of the SeqArray R
 * package for variant calls (e.g. converted from VCF).
 *
 * A SeqArray file (root attribute FileFormat "SEQ_ARRAY") holds:
 *
 *   sample.id          sample IDs
 *   variant.id         variant IDs (integers)
 *   position           base positions
 *   chromosome         chromosomes, as strings
 *   allele             the alleles of each variant, "REF,ALT1,ALT2,..."
 *   genotype/data      the alleles of each sample: allele indices (0 is the
 *                      reference allele) in 2-bit layers, one or more per
 *                      variant (genotype/@data gives the number)
 *   phase/data         optional, 1 if the alleles of a sample are phased
 *   annotation/        id, qual, filter, and the INFO (info/) and FORMAT
 *                      (format/) fields of VCF
 *   sample.annotation/ optional, per-sample annotation
 *
 * SNP GDS files (the format of SNPRelate) are not SeqArray files: read them
 * with corearray_snp.h.
 *
 * Conventions:
 *   - Read-only. A gds_seq_t is not thread-safe: use one handle per thread.
 *   - Errors are reported as in corearray.h: functions return NULL or -1, and
 *     gds_last_error() holds the message.
 *   - Indices start at 0.
 *   - A handle has a selection of samples and variants, initially all of
 *     them. Every read applies it: `start` and `count` are positions among
 *     the selected variants or samples, and the results are in the order of
 *     the file.
 *   - Genotypes are allele indices, -1 if missing. Dosages are counts of
 *     alleles per sample, -1 (or NaN) if an allele is missing.
 *   - An array is written to `out` in C order, laid out as `layout` says.
 *
 * Part of libCoreArray. LGPL-3.
 */
#ifndef COREARRAY_SEQ_H_
#define COREARRAY_SEQ_H_

#include "corearray.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A SeqArray file opened for reading. */
typedef struct gds_seq gds_seq_t;

/* Memory layout of the values read for a block of variants. */
typedef enum {
    GDS_SEQ_LAYOUT_VARIANT_MAJOR = 0,  /* out[variant][sample]...: the values
                                          of a variant are contiguous       */
    GDS_SEQ_LAYOUT_SAMPLE_MAJOR  = 1   /* out[sample][variant]...: the values
                                          of a sample are contiguous        */
} gds_seq_layout_t;

/* How a new selection is combined with the current one. */
typedef enum {
    GDS_SEQ_SEL_SET       = 0,  /* replace the current selection        */
    GDS_SEQ_SEL_INTERSECT = 1,  /* keep what is in both                 */
    GDS_SEQ_SEL_UNION     = 2   /* keep what is in either               */
} gds_seq_sel_t;

/* The alleles that a dosage counts. */
typedef enum {
    GDS_SEQ_DOSAGE_REF = 0,  /* the reference allele (index 0)           */
    GDS_SEQ_DOSAGE_ALT = 1   /* the other alleles                        */
} gds_seq_dosage_t;

/* ---- open / close ------------------------------------------------------- */
/* Open a SeqArray file read-only: a local path or a cloud URL as gds_open()
 * accepts. Fails if the file is not a SeqArray file. */
gds_seq_t *gds_seq_open(const char *filename);
/* Use a file opened with gds_open() or gds_open_cloud(), e.g. a cloud file
 * that needs credentials. The handle borrows the file: keep it open until
 * gds_seq_close(), then close it with gds_close(). */
gds_seq_t *gds_seq_from_file(gds_file_t *file);
/* Free the handle, and close the file if gds_seq_open() opened it. 0 / -1. */
int gds_seq_close(gds_seq_t *g);
/* The underlying file, for reading other nodes with the corearray.h API.
 * Owned by the handle when it was opened by gds_seq_open(). */
gds_file_t *gds_seq_file(gds_seq_t *g);

/* The number of alleles per sample at a variant (2 if the file has no
 * genotypes), -1 on error. */
int gds_seq_ploidy(gds_seq_t *g);

/* ---- counts ------------------------------------------------------------- */
/* Number of samples / variants: the selected ones if `selected` is nonzero,
 * else all in the file. -1 on error. */
int64_t gds_seq_num_sample(gds_seq_t *g, int selected);
int64_t gds_seq_num_variant(gds_seq_t *g, int selected);

/* ---- selection ---------------------------------------------------------- */
/* Each function builds a set of samples (or variants) and combines it with
 * the current selection by `action`. Indices and masks refer to all samples
 * or variants in the file, not to the current selection; their order does
 * not matter. On error the selection is unchanged. Each returns 0 / -1. */

/* `idx[0..n)`: indices in [0, total). */
int gds_seq_select_sample_index(gds_seq_t *g, const int64_t *idx, int64_t n,
                                gds_seq_sel_t action);
int gds_seq_select_variant_index(gds_seq_t *g, const int64_t *idx, int64_t n,
                                 gds_seq_sel_t action);
/* `mask[0..n)`: one byte per sample (or variant) in the file, nonzero to
 * select; `n` must be the total number. */
int gds_seq_select_sample_mask(gds_seq_t *g, const uint8_t *mask, int64_t n,
                               gds_seq_sel_t action);
int gds_seq_select_variant_mask(gds_seq_t *g, const uint8_t *mask, int64_t n,
                                gds_seq_sel_t action);
/* `ids[0..n)`: values of sample.id (or variant.id); integer IDs are matched
 * as decimal text. Fails if an ID is not in the file. */
int gds_seq_select_sample_id(gds_seq_t *g, const char *const *ids, int64_t n,
                             gds_seq_sel_t action);
int gds_seq_select_variant_id(gds_seq_t *g, const char *const *ids,
                              int64_t n, gds_seq_sel_t action);
/* The variants on chromosome `chrom` with from <= position <= to; `to` < 0
 * means no upper bound. */
int gds_seq_select_chrom(gds_seq_t *g, const char *chrom, int64_t from,
                         int64_t to, gds_seq_sel_t action);
/* Select all samples and all variants. */
int gds_seq_select_all(gds_seq_t *g);
/* The current selection: one byte (0 or 1) per sample (or variant) in the
 * file; `n` must be at least the total number. */
int gds_seq_get_sample_mask(gds_seq_t *g, uint8_t *mask, int64_t n);
int gds_seq_get_variant_mask(gds_seq_t *g, uint8_t *mask, int64_t n);
/* Save the selection of samples and variants on a stack, and restore the
 * last one saved, which is removed from the stack. Pop fails if the stack is
 * empty. 0 / -1. */
int gds_seq_push_selection(gds_seq_t *g);
int gds_seq_pop_selection(gds_seq_t *g);

/* ---- per-sample and per-variant variables ------------------------------- */
/* Read the selected elements [start, start+count) of a variable with one
 * value per sample (or per variant), e.g. "sample.id",
 * "sample.annotation/family" (or "position", "chromosome", "allele",
 * "annotation/id", "annotation/qual"). `name` is a path from the root; the
 * node must be a 1-D array with one element per sample (or variant).
 * Numbers are converted to `out_svtype` as gds_read_data() does; `n` is the
 * number of elements `buf` can hold. Returns 0 / -1.
 *
 * For variants, `name` can also be a variable derived from "allele",
 * "chromosome" and "position", as in seqGetData() of SeqArray:
 *   "$ref"              the reference allele (strings)
 *   "$alt"              the other alleles, "ALT1,ALT2,..." (strings)
 *   "$num_allele"       the number of alleles (numbers)
 *   "$chrom_pos"        "chromosome:position" (strings)
 *   "$chrom_pos_allele" "chromosome:position_REF_ALT1_..." (strings) */
int gds_seq_read_sample_var(gds_seq_t *g, const char *name, int64_t start,
                            int64_t count, void *buf, int64_t n,
                            gds_svtype_t out_svtype);
int gds_seq_read_variant_var(gds_seq_t *g, const char *name, int64_t start,
                             int64_t count, void *buf, int64_t n,
                             gds_svtype_t out_svtype);
/* The same as strings (numbers as decimal text), returned as gds_read_str()
 * does: packed bytes in `buf` and the byte length of each element in
 * `lengths`. Returns the total number of bytes, or -1 on error. */
int64_t gds_seq_read_sample_str(gds_seq_t *g, const char *name, int64_t start,
                                int64_t count, char *buf, int64_t bufsize,
                                int32_t *lengths);
int64_t gds_seq_read_variant_str(gds_seq_t *g, const char *name,
                                 int64_t start, int64_t count, char *buf,
                                 int64_t bufsize, int32_t *lengths);

/* ---- genotypes ---------------------------------------------------------- */
/* Each function reads the selected variants [start, start+count) with all
 * selected samples into `out`, which holds `n` values, laid out as `layout`
 * says. Reading blocks of variants in increasing order is fastest.
 * Returns 0 / -1. */

/* The allele indices: count x (selected samples) x ploidy values, -1 if
 * missing, as GDS_SV_INT8, GDS_SV_INT16 or GDS_SV_INT32 (int8_t, int16_t,
 * int32_t). Fails if an index does not fit in the type, which needs a
 * variant with more than 128 alleles for GDS_SV_INT8. */
int gds_seq_read_geno_by_variant(gds_seq_t *g, int64_t start, int64_t count,
                                 void *out, int64_t n,
                                 gds_svtype_t out_svtype,
                                 gds_seq_layout_t layout);
/* The dosages: count x (selected samples) values, the number of alleles of
 * a sample that are the reference allele (or, for GDS_SEQ_DOSAGE_ALT, any
 * other allele), as $dosage (or $dosage_alt) in SeqArray. Missing if any
 * allele of the sample is missing: -1 as GDS_SV_INT8 (int8_t), NaN as
 * GDS_SV_FLOAT32 or GDS_SV_FLOAT64 (float, double).
 * In a file without genotypes, e.g. of imputed dosages, they come from the
 * FORMAT field DS (the dosages of the alternative alleles): the dosage of
 * the other alleles is the sum of the DS values of the sample, and that of
 * the reference allele is the ploidy (2) minus this sum; NaN if a DS value
 * is missing. They are read as GDS_SV_FLOAT32 or GDS_SV_FLOAT64 only. */
int gds_seq_read_dosage_by_variant(gds_seq_t *g, int64_t start,
                                   int64_t count, void *out, int64_t n,
                                   gds_svtype_t out_svtype,
                                   gds_seq_dosage_t allele,
                                   gds_seq_layout_t layout);
/* The phases (phase/data): count x (selected samples) x (ploidy - 1)
 * values; value j of a sample is 1 if its alleles j and j+1 are phased ("|"
 * between them in VCF), else 0. Fails if the file has no phases. */
int gds_seq_read_phase_by_variant(gds_seq_t *g, int64_t start, int64_t count,
                                  int8_t *out, int64_t n,
                                  gds_seq_layout_t layout);

/* ---- genotypes by sample ------------------------------------------------ */
/* The same as the _by_variant functions, for the selected samples
 * [start, start+count) with all selected variants: count x (selected
 * variants) x ploidy values (x 1 for dosages, x (ploidy - 1) for phases),
 * laid out [sample][variant]... with GDS_SEQ_LAYOUT_SAMPLE_MAJOR, or
 * [variant][sample]....
 * As seqApply(margin="by.sample") in SeqArray, they need the data stored by
 * sample, which seqOptimize(..., target="by.sample") writes: genotype/~data
 * for genotypes and dosages, phase/~data for phases, and
 * annotation/format/DS/~data for the dosages of a file without genotypes.
 * They fail if the file does not have it. Returns 0 / -1. */
int gds_seq_read_geno_by_sample(gds_seq_t *g, int64_t start, int64_t count,
                                void *out, int64_t n, gds_svtype_t out_svtype,
                                gds_seq_layout_t layout);
int gds_seq_read_dosage_by_sample(gds_seq_t *g, int64_t start, int64_t count,
                                  void *out, int64_t n,
                                  gds_svtype_t out_svtype,
                                  gds_seq_dosage_t allele,
                                  gds_seq_layout_t layout);
int gds_seq_read_phase_by_sample(gds_seq_t *g, int64_t start, int64_t count,
                                 int8_t *out, int64_t n,
                                 gds_seq_layout_t layout);

/* ---- INFO and FORMAT fields -------------------------------------------- */
/* `name` is the ID of a field, e.g. "DP" for annotation/info/DP (or
 * annotation/format/DP); a path that starts with "annotation/" is used as
 * it is. Each function reads the selected variants [start, start+count).
 *
 * An INFO field has a number of values per variant: one, a fixed number
 * (VCF Number=2, ...), or a variable number (Number=A, R, G or ., with the
 * index annotation/info/@NAME), which can be 0. The values of the variants
 * are concatenated.
 *
 * A FORMAT field has a number of entries per variant: usually one, or a
 * variable number (Number=A, R, ..., with the index
 * annotation/format/NAME/@data). Each entry has one value per selected
 * sample: the values of a variant are [entry][sample], and those of the
 * variants are concatenated.
 *
 * Missing values are as SeqArray stores them: NA of R for integers
 * (INT32_MIN: read them as GDS_SV_INT32 or a wider type), NaN for floats,
 * and empty strings. A flag (Number=0) is 0 or 1. */

/* The number of values (INFO) or of entries (FORMAT) of each variant in
 * `per_variant`, which holds `count` (or is NULL). Returns their sum, or -1
 * on error. */
int64_t gds_seq_info_count(gds_seq_t *g, const char *name, int64_t start,
                           int64_t count, int32_t *per_variant);
int64_t gds_seq_format_count(gds_seq_t *g, const char *name, int64_t start,
                             int64_t count, int32_t *per_variant);
/* The values as numbers, converted to `out_svtype` as gds_read_data()
 * does. `buf` holds `n` values: at least the sum from gds_seq_info_count()
 * (for FORMAT, the sum from gds_seq_format_count() times the selected
 * samples). Returns 0 / -1. */
int gds_seq_read_info(gds_seq_t *g, const char *name, int64_t start,
                      int64_t count, void *buf, int64_t n,
                      gds_svtype_t out_svtype);
int gds_seq_read_format(gds_seq_t *g, const char *name, int64_t start,
                        int64_t count, void *buf, int64_t n,
                        gds_svtype_t out_svtype);
/* The values as strings (numbers as decimal text), returned as
 * gds_read_str() does: packed bytes in `buf`, and in `lengths` the byte
 * length of each value (it holds as many as the values). Returns the total
 * number of bytes, or -1 on error. */
int64_t gds_seq_read_info_str(gds_seq_t *g, const char *name, int64_t start,
                              int64_t count, char *buf, int64_t bufsize,
                              int32_t *lengths);
int64_t gds_seq_read_format_str(gds_seq_t *g, const char *name,
                                int64_t start, int64_t count, char *buf,
                                int64_t bufsize, int32_t *lengths);

/* ---- summary statistics ------------------------------------------------- */
/* For each selected variant, over the selected samples: the frequency of
 * the reference allele (`ref_freq`), the minor allele frequency
 * min(f, 1 - f) (`maf`) and the missing rate (`missing`), as
 * seqAlleleFreq(ref.allele=0) and seqMissing() in SeqArray. With genotypes,
 * the frequency is among the alleles that are not missing, and the missing
 * rate is the fraction of missing alleles. In a file of dosages (FORMAT DS,
 * without genotypes), the frequency is 1 minus the mean of the DS values
 * that are not missing times their number per sample, divided by the
 * ploidy (2), and the missing rate is the fraction of missing DS values. NaN
 * if there is no value. Any output may be NULL; each holds `n` >= the
 * number of selected variants. Returns 0 / -1. */
int gds_seq_variant_stats(gds_seq_t *g, double *ref_freq, double *maf,
                          double *missing, int64_t n);
/* For each selected sample, the missing rate over the selected variants, as
 * seqMissing(per.variant=FALSE): the fraction of its alleles that are
 * missing (in a file of dosages, of the variants where one of its DS values
 * is missing). `n` >= the number of selected samples. Returns 0 / -1. */
int gds_seq_sample_missing(gds_seq_t *g, double *missing, int64_t n);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* COREARRAY_SEQ_H_ */
