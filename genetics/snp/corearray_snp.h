/*
 * corearray_snp.h -- read SNP GDS files, the format of the SNPRelate R package.
 *
 * A SNP GDS file holds the genotypes of biallelic SNPs and their annotation:
 *
 *   sample.id       sample IDs (strings or integers)
 *   snp.id          SNP IDs (integers or strings)
 *   snp.rs.id       optional, rs IDs
 *   snp.position    base positions
 *   snp.chromosome  chromosomes, as strings or integer codes (the attributes
 *                   of the node map names to codes, e.g. X=23)
 *   snp.allele      optional, the two alleles "A/B"
 *   genotype        a matrix of 2-bit values: 0, 1 or 2 copies of allele A
 *                   (the first allele in snp.allele) and 3 if missing; or of
 *                   dosages when the root attribute FileFormat is
 *                   "IMPUTED_DOSAGE"
 *   sample.annot/   optional, per-sample annotation
 *
 * SeqArray files (FileFormat "SEQ_ARRAY") are not SNP GDS files.
 *
 * Conventions:
 *   - Read-only. A gds_snp_t is not thread-safe: use one handle per thread.
 *   - Errors are reported as in corearray.h: functions return NULL or -1, and
 *     gds_last_error() holds the message.
 *   - Indices start at 0.
 *   - A handle has a selection of samples and SNPs, initially all of them.
 *     Every read applies it: `start` and `count` are positions among the
 *     selected samples or SNPs, and the results are in the order of the file.
 *   - Genotypes are int8_t: 0, 1 or 2 copies of allele A, -1 if missing.
 *     Dosages are float or double, NaN if missing.
 *   - A matrix is written to `out` in C order, laid out as `layout` says.
 *
 * Part of libCoreArray. LGPL-3.
 */
#ifndef COREARRAY_SNP_H_
#define COREARRAY_SNP_H_

#include "corearray.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A SNP GDS file opened for reading. */
typedef struct gds_snp gds_snp_t;

/* Memory layout of a genotype matrix. */
typedef enum {
    GDS_SNP_LAYOUT_SNP_MAJOR    = 0,  /* out[snp][sample]: the genotypes of a
                                         SNP are contiguous                  */
    GDS_SNP_LAYOUT_SAMPLE_MAJOR = 1   /* out[sample][snp]: the genotypes of a
                                         sample are contiguous               */
} gds_snp_layout_t;

/* How a new selection is combined with the current one. */
typedef enum {
    GDS_SNP_SEL_SET       = 0,  /* replace the current selection        */
    GDS_SNP_SEL_INTERSECT = 1,  /* keep what is in both                 */
    GDS_SNP_SEL_UNION     = 2   /* keep what is in either               */
} gds_snp_sel_t;

/* ---- open / close ------------------------------------------------------- */
/* Open a SNP GDS file read-only: a local path or a cloud URL as gds_open()
 * accepts. Fails if the file is not a valid SNP GDS file. */
gds_snp_t *gds_snp_open(const char *filename);
/* Use a file opened with gds_open() or gds_open_cloud(), e.g. a cloud file
 * that needs credentials. The handle borrows the file: keep it open until
 * gds_snp_close(), then close it with gds_close(). */
gds_snp_t *gds_snp_from_file(gds_file_t *file);
/* Free the handle, and close the file if gds_snp_open() opened it. 0 / -1. */
int gds_snp_close(gds_snp_t *g);
/* The underlying file, for reading other nodes with the corearray.h API.
 * Owned by the handle when it was opened by gds_snp_open(). */
gds_file_t *gds_snp_file(gds_snp_t *g);

/* 1 if the file holds dosages (FileFormat "IMPUTED_DOSAGE", or a
 * floating-point genotype node), 0 if genotypes, -1 on error. */
int gds_snp_is_dosage(gds_snp_t *g);
/* The layout of the genotype matrix in the file (a gds_snp_layout_t), -1 on
 * error. Reading along it is faster: gds_snp_read_geno_by_snp() for
 * GDS_SNP_LAYOUT_SNP_MAJOR (attribute "sample.order"), and
 * gds_snp_read_geno_by_sample() for GDS_SNP_LAYOUT_SAMPLE_MAJOR (attribute
 * "snp.order", or none). A read across the layout loads a window of up to
 * 32 MB of SNPs (or samples) from the current block on, which the next reads
 * use: read the blocks in increasing order. */
int gds_snp_storage_layout(gds_snp_t *g);

/* ---- counts ------------------------------------------------------------- */
/* Number of samples / SNPs: the selected ones if `selected` is nonzero, else
 * all in the file. -1 on error. */
int64_t gds_snp_num_sample(gds_snp_t *g, int selected);
int64_t gds_snp_num_snp(gds_snp_t *g, int selected);

/* ---- selection ---------------------------------------------------------- */
/* Each function builds a set of samples (or SNPs) and combines it with the
 * current selection by `action`. Indices and masks refer to all samples or
 * SNPs in the file, not to the current selection; their order does not
 * matter. On error the selection is unchanged. Each returns 0 / -1. */

/* `idx[0..n)`: indices in [0, total). */
int gds_snp_select_sample_index(gds_snp_t *g, const int64_t *idx, int64_t n,
                                gds_snp_sel_t action);
int gds_snp_select_snp_index(gds_snp_t *g, const int64_t *idx, int64_t n,
                             gds_snp_sel_t action);
/* `mask[0..n)`: one byte per sample (or SNP) in the file, nonzero to select;
 * `n` must be the total number. */
int gds_snp_select_sample_mask(gds_snp_t *g, const uint8_t *mask, int64_t n,
                               gds_snp_sel_t action);
int gds_snp_select_snp_mask(gds_snp_t *g, const uint8_t *mask, int64_t n,
                            gds_snp_sel_t action);
/* `ids[0..n)`: values of sample.id (or snp.id); integer IDs are matched as
 * decimal text. Fails if an ID is not in the file. */
int gds_snp_select_sample_id(gds_snp_t *g, const char *const *ids, int64_t n,
                             gds_snp_sel_t action);
int gds_snp_select_snp_id(gds_snp_t *g, const char *const *ids, int64_t n,
                          gds_snp_sel_t action);
/* The SNPs on chromosome `chrom` with from <= position <= to; `to` < 0 means
 * no upper bound. `chrom` is matched with snp.chromosome as text; if it is
 * stored as integer codes, a name such as "X" is translated with the
 * attributes of snp.chromosome. */
int gds_snp_select_chrom(gds_snp_t *g, const char *chrom, int64_t from,
                         int64_t to, gds_snp_sel_t action);
/* Select all samples and all SNPs. */
int gds_snp_select_all(gds_snp_t *g);
/* The current selection: one byte (0 or 1) per sample (or SNP) in the file;
 * `n` must be at least the total number. */
int gds_snp_get_sample_mask(gds_snp_t *g, uint8_t *mask, int64_t n);
int gds_snp_get_snp_mask(gds_snp_t *g, uint8_t *mask, int64_t n);

/* ---- per-sample and per-SNP variables ----------------------------------- */
/* Read the selected elements [start, start+count) of a variable with one
 * value per sample (or per SNP), e.g. "sample.id", "sample.annot/sex" (or
 * "snp.position", "snp.chromosome", "snp.allele"). `name` is a path from the
 * root; the node must be a 1-D array with one element per sample (or SNP).
 * Numbers are converted to `out_svtype` as gds_read_data() does; `n` is the
 * number of elements `buf` can hold. Returns 0 / -1. */
int gds_snp_read_sample_var(gds_snp_t *g, const char *name, int64_t start,
                            int64_t count, void *buf, int64_t n,
                            gds_svtype_t out_svtype);
int gds_snp_read_snp_var(gds_snp_t *g, const char *name, int64_t start,
                         int64_t count, void *buf, int64_t n,
                         gds_svtype_t out_svtype);
/* The same as strings (numbers as decimal text), returned as gds_read_str()
 * does: packed bytes in `buf` and the byte length of each element in
 * `lengths`. Returns the total number of bytes, or -1 on error. */
int64_t gds_snp_read_sample_str(gds_snp_t *g, const char *name, int64_t start,
                                int64_t count, char *buf, int64_t bufsize,
                                int32_t *lengths);
int64_t gds_snp_read_snp_str(gds_snp_t *g, const char *name, int64_t start,
                             int64_t count, char *buf, int64_t bufsize,
                             int32_t *lengths);

/* ---- genotypes ---------------------------------------------------------- */
/* Genotypes of the selected SNPs [start, start+count) and all selected
 * samples: count x (selected samples) values in `out`, which holds `n`. In a
 * dosage file a genotype is the dosage rounded to the nearest integer (ties
 * up), and -1 if that is not 0, 1 or 2. Returns 0 / -1. */
int gds_snp_read_geno_by_snp(gds_snp_t *g, int64_t start, int64_t count,
                             int8_t *out, int64_t n, gds_snp_layout_t layout);
/* Genotypes of the selected samples [start, start+count) and all selected
 * SNPs. */
int gds_snp_read_geno_by_sample(gds_snp_t *g, int64_t start, int64_t count,
                                int8_t *out, int64_t n,
                                gds_snp_layout_t layout);
/* Dosages, as GDS_SV_FLOAT32 (float) or GDS_SV_FLOAT64 (double); in a
 * genotype file, the dosage is the genotype. */
int gds_snp_read_dosage_by_snp(gds_snp_t *g, int64_t start, int64_t count,
                               void *out, int64_t n, gds_svtype_t out_svtype,
                               gds_snp_layout_t layout);
int gds_snp_read_dosage_by_sample(gds_snp_t *g, int64_t start, int64_t count,
                                  void *out, int64_t n,
                                  gds_svtype_t out_svtype,
                                  gds_snp_layout_t layout);

/* ---- summary statistics ------------------------------------------------- */
/* For each selected SNP, over the selected samples: the frequency of allele A
 * (`afreq`), the minor allele frequency (`maf`) and the missing rate
 * (`missing`), as snpgdsSNPRateFreq() in SNPRelate. A frequency is NaN if all
 * genotypes are missing. In a dosage file the frequencies come from the
 * dosages. Any output may be NULL; each must hold `n` >= the number of
 * selected SNPs. Returns 0 / -1. */
int gds_snp_snp_stats(gds_snp_t *g, double *afreq, double *maf,
                      double *missing, int64_t n);
/* For each selected sample, the missing rate over the selected SNPs, as
 * snpgdsSampMissRate(). `n` >= the number of selected samples. 0 / -1. */
int gds_snp_sample_missing(gds_snp_t *g, double *missing, int64_t n);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* COREARRAY_SNP_H_ */
