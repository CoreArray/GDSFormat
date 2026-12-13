# Creates the SeqArray test files in tests/genetics/data/ and the reference
# values that the tests compare with, computed by the SeqArray R package.
#
#   Rscript tests/genetics/make_seq_golden.R    (from the top folder)
#
# Needs the R packages gdsfmt and SeqArray. The output is committed, so this
# script only needs to run again when the tests change.
#
# Files written to tests/genetics/data/:
#   seq_small.gds    from a generated VCF: 24 samples and 147 variants on
#                    chromosomes 1, 2, X and MT; multi-allelic sites (up to
#                    131 alleles, i.e. four 2-bit layers), missing and partly
#                    missing genotypes, phased and unphased genotypes,
#                    haploid calls on MT, INFO and FORMAT fields; LZMA_RA
#   seq_golden.gds   one folder of reference values per test file (see
#                    golden() below), also for examples/data/CEU_Exon.gds;
#                    all indices are 0-based, missing values are -1, and
#                    arrays are stored [variant][sample][ploidy] in C order
#                    (R dims ploidy x sample x variant)

suppressPackageStartupMessages({
    library(gdsfmt)
    library(SeqArray)
})

outdir <- "tests/genetics/data"
ceu_fn <- "examples/data/CEU_Exon.gds"
stopifnot(file.exists(ceu_fn))
dir.create(outdir, showWarnings=FALSE, recursive=TRUE)

cat("SeqArray", as.character(packageVersion("SeqArray")),
    "gdsfmt", as.character(packageVersion("gdsfmt")), "\n")

write_vcf <- function(fn, hd, lines)
{
    con <- file(fn, "wt")
    writeLines(c(hd, lines), con)
    close(con)
}


#######################################################################
# seq_small.gds

make_small_vcf <- function(fn)
{
    set.seed(2026)
    nsamp <- 24L
    samp <- sprintf("S%02d", seq_len(nsamp))
    chr <- c(rep("1", 60L), rep("2", 45L), rep("X", 30L), rep("MT", 12L))
    nvar <- length(chr)
    # positions, with duplicates within a chromosome
    pos <- unlist(lapply(split(seq_len(nvar), factor(chr, unique(chr))),
        function(i) sort(sample.int(5000L, length(i), replace=TRUE)) * 7L))
    pos[c(11L, 12L)] <- pos[10L]
    # the number of alternative alleles
    nalt <- sample(c(1L, 2L, 3L, 4L, 6L), nvar, replace=TRUE,
        prob=c(0.70, 0.12, 0.08, 0.06, 0.04))
    nalt[c(1L, 2L, 3L)] <- 1L
    nalt[40L] <- 130L    # four 2-bit layers, allele indices above 127
    nalt[90L] <- 20L     # three layers
    haploid <- chr == "MT"

    hd <- c(
        "##fileformat=VCFv4.2",
        "##FILTER=<ID=PASS,Description=\"All filters passed\">",
        "##FILTER=<ID=q10,Description=\"Quality below 10\">",
        "##INFO=<ID=NS,Number=1,Type=Integer,Description=\"Number of samples with data\">",
        "##INFO=<ID=DP,Number=1,Type=Integer,Description=\"Total depth\">",
        "##INFO=<ID=AC,Number=A,Type=Integer,Description=\"Allele count\">",
        "##INFO=<ID=AA,Number=1,Type=String,Description=\"Ancestral allele\">",
        "##INFO=<ID=DB,Number=0,Type=Flag,Description=\"dbSNP membership\">",
        "##INFO=<ID=VT,Number=.,Type=String,Description=\"Variant types\">",
        "##FORMAT=<ID=GT,Number=1,Type=String,Description=\"Genotype\">",
        "##FORMAT=<ID=DP,Number=1,Type=Integer,Description=\"Read depth\">",
        "##FORMAT=<ID=GQ,Number=1,Type=Float,Description=\"Genotype quality\">",
        "##FORMAT=<ID=AD,Number=R,Type=Integer,Description=\"Allelic depths\">",
        "##contig=<ID=1,length=40000>", "##contig=<ID=2,length=40000>",
        "##contig=<ID=X,length=40000>", "##contig=<ID=MT,length=40000>",
        paste(c("#CHROM", "POS", "ID", "REF", "ALT", "QUAL", "FILTER",
            "INFO", "FORMAT", samp), collapse="\t"))

    lines <- character(nvar)
    nuc <- c("A", "C", "G", "T")
    for (i in seq_len(nvar))
    {
        na <- nalt[i]
        ref <- sample(nuc, 1L)
        if (na <= 3L)
            alt <- sample(setdiff(nuc, ref), na)
        else {
            # insertions: the digits of k (base 4) as nucleotides
            alt <- paste0(ref, vapply(seq_len(na), function(k)
            {
                d <- integer()
                while (k > 0L) { d <- c(k %% 4L, d); k <- k %/% 4L }
                paste(nuc[d + 1L], collapse="")
            }, ""))
        }
        stopifnot(!anyDuplicated(alt), length(alt) == na)
        id <- if (runif(1L) < 0.1) "." else sprintf("rs%d", 1000L + i)
        qual <- if (runif(1L) < 0.1) "." else
            format(round(runif(1L, 5, 200), 1L), nsmall=1L)
        flt <- sample(c("PASS", "q10", "."), 1L, prob=c(0.8, 0.15, 0.05))
        # genotypes
        p <- rev(sort(runif(na + 1L)))^2; p <- p / sum(p)
        a1 <- sample.int(na + 1L, nsamp, replace=TRUE, prob=p) - 1L
        a2 <- sample.int(na + 1L, nsamp, replace=TRUE, prob=p) - 1L
        if (na >= 20L)
        {
            # the largest allele indices
            a1[1:3] <- c(na, na - 1L, 0L)
            a2[1:3] <- c(0L, na, na - 2L)
        }
        miss <- runif(nsamp) < 0.06
        part <- runif(nsamp) < 0.04
        if (i == 2L) miss[] <- TRUE    # all genotypes are missing
        if (i == 3L) { a1[] <- 0L; a2[] <- 0L; miss[] <- FALSE }
        s1 <- ifelse(miss, ".", a1)
        if (haploid[i])
            gt <- s1
        else {
            s2 <- ifelse(miss | part, ".", a2)
            sep <- ifelse(runif(nsamp) < 0.5, "|", "/")
            gt <- paste0(s1, sep, s2)
        }
        # FORMAT
        dp <- ifelse(miss | (runif(nsamp) < 0.05), ".",
            sample.int(60L, nsamp, replace=TRUE))
        gq <- ifelse(miss | (runif(nsamp) < 0.05), ".",
            format(round(runif(nsamp, 0, 99), 1L), nsmall=1L, trim=TRUE))
        ad <- vapply(seq_len(nsamp), function(k)
            if (miss[k] || runif(1L) < 0.1) "." else
                paste(sample.int(30L, min(na, 6L) + 1L, replace=TRUE) - 1L,
                    collapse=","), "")
        if (na > 6L) ad[ad != "."] <- "."
        fmt <- paste(gt, dp, gq, ad, sep=":")
        # INFO
        ac <- vapply(seq_len(na), function(k)
            sum(a1[!miss] == k) + sum(a2[!(miss | part)] == k), 0L)
        info <- c(
            sprintf("NS=%d", sum(!miss)),
            if (runif(1L) < 0.9) sprintf("DP=%d", sample.int(2000L, 1L)),
            if (na <= 6L) paste0("AC=", paste(ac, collapse=",")),
            if (runif(1L) < 0.8) paste0("AA=", sample(nuc, 1L)),
            if (runif(1L) < 0.4) "DB",
            {
                k <- sample(0:3, 1L, prob=c(0.3, 0.4, 0.2, 0.1))
                if (k > 0L) paste0("VT=", paste(sample(
                    c("SNP", "INDEL", "SV", "MNP"), k), collapse=","))
            })
        lines[i] <- paste(c(chr[i], pos[i], id, ref, paste(alt, collapse=","),
            qual, flt, paste(info, collapse=";"), "GT:DP:GQ:AD", fmt),
            collapse="\t")
    }
    write_vcf(fn, hd, lines)
}

small_fn <- file.path(outdir, "seq_small.gds")
vcf_fn <- tempfile(fileext=".vcf")
make_small_vcf(vcf_fn)
unlink(small_fn, force=TRUE)
seqVCF2GDS(vcf_fn, small_fn, storage.option="LZMA_RA", parallel=FALSE,
    verbose=FALSE)
unlink(vcf_fn)


#######################################################################
# Reference values

gf <- createfn.gds(file.path(outdir, "seq_golden.gds"))
put.attr.gdsn(gf$root, "SeqArray", as.character(packageVersion("SeqArray")))

put <- function(folder, name, val, storage=NULL)
{
    if (is.null(storage))
        add.gdsn(folder, name, val, compress="LZMA_ra", closezip=TRUE)
    else
        add.gdsn(folder, name, val, storage=storage, compress="LZMA_ra",
            closezip=TRUE)
}

# missing values (NA) as -1
na1 <- function(x) { x[is.na(x)] <- -1L; x }

# a random subset of 1..n, sorted
subset_idx <- function(n, k) sort(sample.int(n, k))

golden <- function(fn, name, chrom, from, to)
{
    gd <- addfolder.gdsn(gf, name)
    f <- seqOpen(fn)
    on.exit(seqClose(f))
    samp_id <- seqGetData(f, "sample.id")
    var_id <- seqGetData(f, "variant.id")
    pos <- seqGetData(f, "position")
    chr <- seqGetData(f, "chromosome")
    ns <- length(samp_id); nv <- length(var_id)
    put.attr.gdsn(gd, "ploidy", SeqArray:::.dim(f)[1L])

    si <- subset_idx(ns, ns %/% 2L)
    vi <- subset_idx(nv, (nv * 2L) %/% 3L)
    for (ck in c("all", "sub"))
    {
        d <- addfolder.gdsn(gd, ck)
        if (ck == "all")
            seqResetFilter(f, verbose=FALSE)
        else {
            seqSetFilter(f, sample.sel=si, variant.sel=vi, verbose=FALSE)
            put(d, "sample.sel", si - 1L, "int32")
            put(d, "variant.sel", vi - 1L, "int32")
        }
        # genotypes, dosages and phases of the selection
        put(d, "geno", na1(seqGetData(f, "genotype")), "int16")
        put(d, "dosage", na1(seqGetData(f, "$dosage")), "int8")
        put(d, "dosage.alt", na1(seqGetData(f, "$dosage_alt")), "int8")
        put(d, "phase", seqGetData(f, "phase"), "int8")
        # per-sample and per-variant variables
        put(d, "sample.id", seqGetData(f, "sample.id"))
        put(d, "variant.id", as.character(seqGetData(f, "variant.id")))
        put(d, "position", seqGetData(f, "position"), "int32")
        put(d, "chromosome", seqGetData(f, "chromosome"))
        put(d, "allele", seqGetData(f, "allele"))
        put(d, "annotation.id", seqGetData(f, "annotation/id"))
        put(d, "qual", seqGetData(f, "annotation/qual"), "float64")
    }
    seqResetFilter(f, verbose=FALSE)

    # a chromosome region, among all variants
    k <- which(chr == chrom & pos >= from & (to < 0 | pos <= to))
    stopifnot(length(k) > 0L)
    seqSetFilterChrom(f, chrom, from.bp=from,
        to.bp=if (to < 0) .Machine$integer.max else to, verbose=FALSE)
    stopifnot(identical(which(seqGetFilter(f)$variant.sel), k))
    seqResetFilter(f, verbose=FALSE)
    r <- addfolder.gdsn(gd, "region")
    put.attr.gdsn(r, "chrom", chrom)
    put.attr.gdsn(r, "from", from)
    put.attr.gdsn(r, "to", to)
    put(r, "variant.idx", k - 1L, "int32")

    # selection by ID, among all samples and variants
    i <- subset_idx(ns, 7L)
    put(gd, "id.sample", as.character(samp_id[i]))
    put(gd, "id.sample.idx", i - 1L, "int32")
    i <- subset_idx(nv, 11L)
    put(gd, "id.variant", as.character(var_id[i]))
    put(gd, "id.variant.idx", i - 1L, "int32")

    invisible()
}

# the position of the i-th variant on a chromosome, for a region whose
# bounds are positions of variants
pos_on <- function(fn, chrom, i)
{
    f <- seqOpen(fn)
    on.exit(seqClose(f))
    seqGetData(f, "position")[seqGetData(f, "chromosome") == chrom][i]
}

ceu_rng <- c(pos_on(ceu_fn, "1", 10L), pos_on(ceu_fn, "1", 60L))
small_rng <- c(pos_on(small_fn, "2", 5L), pos_on(small_fn, "2", 30L))

set.seed(3000)
golden(ceu_fn, "ceu", "1", ceu_rng[1L], ceu_rng[2L])
golden(small_fn, "small", "2", small_rng[1L], small_rng[2L])

closefn.gds(gf)
cat("Written to", outdir, "\n")
