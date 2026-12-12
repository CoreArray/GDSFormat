# Creates the SNP GDS test files in tests/genetics/data/ and the reference
# values that the tests compare with, computed by the SNPRelate R package.
#
#   Rscript tests/genetics/make_golden.R        (from the top folder)
#
# Needs the R packages gdsfmt and SNPRelate. The output is committed, so this
# script only needs to run again when the tests change.
#
# Files written to tests/genetics/data/:
#   snp_snporder.gds  from examples/data/hapmap_geno.gds: every third SNP;
#                     genotypes stored in "snp.order" (one sample's genotypes
#                     contiguous) and compressed; integer sample.id, string
#                     snp.id (the rs ID, or "snp<id>" if it is unknown) and
#                     snp.chromosome, and no FileFormat attribute
#   snp_dosage.gds    FileFormat "IMPUTED_DOSAGE": float32 dosages with
#                     missing values, stored in "sample.order"
#   snp_golden.gds    one folder of reference values per test file (see
#                     golden() below); all indices are 0-based, and matrices
#                     are stored [snp][sample] in C order (R dims
#                     sample x snp)

suppressPackageStartupMessages({
    library(gdsfmt)
    library(SNPRelate)
})

outdir <- "tests/genetics/data"
hapmap_fn <- "examples/data/hapmap_geno.gds"
stopifnot(file.exists(hapmap_fn))
dir.create(outdir, showWarnings=FALSE, recursive=TRUE)

compress <- "LZMA_ra"


#######################################################################
# snp_snporder.gds

src <- snpgdsOpen(hapmap_fn)
samp_id <- read.gdsn(index.gdsn(src, "sample.id"))
snp_id  <- read.gdsn(index.gdsn(src, "snp.id"))
snp_rs  <- read.gdsn(index.gdsn(src, "snp.rs.id"))
snp_pos <- read.gdsn(index.gdsn(src, "snp.position"))
snp_chr <- read.gdsn(index.gdsn(src, "snp.chromosome"))
snp_all <- read.gdsn(index.gdsn(src, "snp.allele"))
sex     <- read.gdsn(index.gdsn(src, "sample.annot/sex"))
ii <- seq(1L, length(snp_id), by=3L)
geno <- snpgdsGetGeno(src, snp.id=snp_id[ii], snpfirstdim=TRUE,
    verbose=FALSE)                       # snp x sample, NA if missing
snpgdsClose(src)

geno[is.na(geno)] <- 3L
rs_id <- ifelse(snp_rs[ii] == "---", paste0("snp", snp_id[ii]), snp_rs[ii])
stopifnot(!anyDuplicated(rs_id))
chr_str <- as.character(snp_chr[ii])
chr_str[chr_str == "23"] <- "X"

f <- createfn.gds(file.path(outdir, "snp_snporder.gds"))
add.gdsn(f, "sample.id", 1000L + seq_along(samp_id), storage="int32",
    compress=compress, closezip=TRUE)
add.gdsn(f, "snp.id", rs_id, compress=compress, closezip=TRUE)
add.gdsn(f, "snp.position", snp_pos[ii], storage="int32",
    compress=compress, closezip=TRUE)
add.gdsn(f, "snp.chromosome", chr_str, compress=compress, closezip=TRUE)
add.gdsn(f, "snp.allele", snp_all[ii], compress=compress, closezip=TRUE)
n <- add.gdsn(f, "genotype", geno, storage="bit2", compress=compress,
    closezip=TRUE)
put.attr.gdsn(n, "snp.order")
a <- addfolder.gdsn(f, "sample.annot")
add.gdsn(a, "sex", sex, compress=compress, closezip=TRUE)
closefn.gds(f)


#######################################################################
# snp_dosage.gds

set.seed(1000)
n_samp <- 50L; n_snp <- 400L
g <- matrix(sample(0:2, n_samp*n_snp, replace=TRUE), nrow=n_samp)
dos <- g + matrix(runif(n_samp*n_snp, -0.49, 0.49), nrow=n_samp)
dos <- pmin(pmax(round(dos, 3), 0), 2)
dos[sample.int(length(dos), 1000L)] <- NaN
dos[1:4, 1] <- c(0.5, 1.5, 2, 0)         # ties are rounded up

f <- createfn.gds(file.path(outdir, "snp_dosage.gds"))
put.attr.gdsn(f$root, "FileFormat", "IMPUTED_DOSAGE")
add.gdsn(f, "sample.id", sprintf("S%03d", seq_len(n_samp)))
add.gdsn(f, "snp.id", seq_len(n_snp))
add.gdsn(f, "snp.position", seq_len(n_snp) * 100L)
chr <- rep(c(1L, 2L), each=n_snp/2)
v <- add.gdsn(f, "snp.chromosome", chr, storage="uint8")
put.attr.gdsn(v, "autosome.start", 1L)
put.attr.gdsn(v, "autosome.end", 22L)
add.gdsn(f, "snp.allele", rep("A/G", n_snp))
n <- add.gdsn(f, "genotype", dos, storage="float32", compress=compress,
    closezip=TRUE)                       # sample x snp
put.attr.gdsn(n, "sample.order")
closefn.gds(f)


#######################################################################
# Reference values

gf <- createfn.gds(file.path(outdir, "snp_golden.gds"))

put <- function(folder, name, val, storage=NULL)
{
    if (is.null(storage))
        add.gdsn(folder, name, val, compress=compress, closezip=TRUE)
    else
        add.gdsn(folder, name, val, storage=storage, compress=compress,
            closezip=TRUE)
}

# a random subset of 1..n, sorted
subset_idx <- function(n, k) sort(sample.int(n, k))

golden <- function(fn, name, chrom, from, to)
{
    gd <- addfolder.gdsn(gf, name)
    f <- snpgdsOpen(fn)
    on.exit(snpgdsClose(f))
    samp_id <- read.gdsn(index.gdsn(f, "sample.id"))
    snp_id  <- read.gdsn(index.gdsn(f, "snp.id"))
    pos <- read.gdsn(index.gdsn(f, "snp.position"))
    chr <- read.gdsn(index.gdsn(f, "snp.chromosome"))
    ns <- length(samp_id); nv <- length(snp_id)
    gt <- index.gdsn(f, "genotype")
    is_dosage <- objdesp.gdsn(gt)$type == "Real"

    # the selection of samples and SNPs
    si <- subset_idx(ns, ns %/% 2L)
    vi <- subset_idx(nv, (nv * 2L) %/% 3L)
    put(gd, "sample.sel", si - 1L, "int32")
    put(gd, "snp.sel", vi - 1L, "int32")

    # genotypes (and dosages) of the selection, [snp][sample] in C order
    if (!is_dosage)
    {
        m <- snpgdsGetGeno(f, sample.id=samp_id[si], snp.id=snp_id[vi],
            snpfirstdim=FALSE, verbose=FALSE)    # sample x snp
        m[is.na(m)] <- -1L
        put(gd, "geno", m, "int8")
        st <- snpgdsSNPRateFreq(f, sample.id=samp_id[si], snp.id=snp_id[vi])
        put(gd, "afreq", st$AlleleFreq, "float64")
        put(gd, "maf", st$MinorFreq, "float64")
        put(gd, "missing", st$MissingRate, "float64")
        put(gd, "sample.missing", snpgdsSampMissRate(f,
            sample.id=samp_id[si], snp.id=snp_id[vi]), "float64")
    } else {
        d <- read.gdsn(gt)                       # sample x snp in the file
        if (!is.null(get.attr.gdsn(gt)$snp.order)) d <- t(d)
        d <- d[si, vi]
        put(gd, "dosage", d, "float64")
        r <- floor(d + 0.5)
        r[is.na(r) | r < 0 | r > 2] <- -1L
        put(gd, "geno", r, "int8")
        ok <- !is.na(d)
        af <- colSums(d, na.rm=TRUE) / (2 * colSums(ok))
        put(gd, "afreq", af, "float64")
        put(gd, "maf", pmin(af, 1 - af), "float64")
        put(gd, "missing", 1 - colSums(ok) / nrow(d), "float64")
        put(gd, "sample.missing", 1 - rowSums(ok) / ncol(d), "float64")
    }

    # per-sample and per-SNP variables of the selection
    put(gd, "sample.id", as.character(samp_id[si]))
    put(gd, "snp.id", as.character(snp_id[vi]))
    put(gd, "snp.position", pos[vi], "int32")
    put(gd, "snp.chromosome", as.character(chr[vi]))

    # a chromosome region, among all SNPs
    code <- chrom
    a <- get.attr.gdsn(index.gdsn(f, "snp.chromosome"))
    if (is.numeric(chr) && !is.null(a[[chrom]])) code <- a[[chrom]]
    k <- which(chr == code & pos >= from & (to < 0 | pos <= to))
    stopifnot(length(k) > 0L)
    r <- addfolder.gdsn(gd, "region")
    put.attr.gdsn(r, "chrom", chrom)
    put.attr.gdsn(r, "from", from)
    put.attr.gdsn(r, "to", to)
    put(r, "snp.idx", k - 1L, "int32")

    # selection by ID, among all samples and SNPs
    i <- subset_idx(ns, 7L)
    put(gd, "id.sample", as.character(samp_id[i]))
    put(gd, "id.sample.idx", i - 1L, "int32")
    i <- subset_idx(nv, 11L)
    put(gd, "id.snp", as.character(snp_id[i]))
    put(gd, "id.snp.idx", i - 1L, "int32")

    invisible()
}

set.seed(2000)
golden(hapmap_fn, "hapmap", "X", 10000000L, 60000000L)
golden(file.path(outdir, "snp_snporder.gds"), "snporder", "5", 0L, -1L)
golden(file.path(outdir, "snp_dosage.gds"), "dosage", "2", 25000L, 30000L)

closefn.gds(gf)
cat("Written to", outdir, "\n")
