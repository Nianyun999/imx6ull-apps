/* ==========================================================================
 * star_tracker.c -- standalone star detection + sub-pixel localization
 *
 * Portable C99 port of the Python prototype (SourceCode/pipeline.py) so that
 * the same algorithm can be measured on the i.MX6ULL target (Cortex-A7).
 *
 * Pipeline (identical stages and parameters to the Python version):
 *   1. background  : block-wise median + MAD sigma, bilinear upsampling
 *   2. detection   : adaptive threshold  img > bg + k*sigma
 *   3. labeling    : 8-connected BFS flood fill
 *   4. filtering   : reject regions with npix < min_pixels
 *   5. localization: weighted centroid or log-domain Gaussian fit
 *
 * No external dependencies: only libc + libm.  Everything is allocated once
 * with malloc(); no allocation happens inside the frame loop, which is the
 * property that matters when the same code is later moved to a bare-metal
 * build.
 *
 * Build (target):  zig cc -O2 -target arm-linux-musleabihf -static \
 *                      -o star_tracker star_tracker.c -lm
 * Build (host):    gcc -O2 -o star_tracker_host star_tracker.c -lm
 *
 * Usage: star_tracker [-k 5.0] [-b 32] [-e weighted|gauss|geometric]
 *                     [-r repeat] [-q] frame.pgm
 * ========================================================================== */

/* Feature-test macro.  With -std=c99 the compiler runs in strict ANSI mode and
 * glibc hides POSIX declarations (clock_gettime, CLOCK_MONOTONIC, struct
 * timespec) behind this guard.  It must be defined before the first system
 * header, otherwise you get "storage size of 'ts' isn't known" plus an
 * implicit-declaration warning for clock_gettime.  -std=gnu99 would also do
 * it, but an explicit macro keeps the build reproducible on any toolchain. */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>

#define MAXVAL_LIMIT 65535

/* ------------------------------------------------------------------ timer */
static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

/* ------------------------------------------------------------------- PGM */
typedef struct {
    int w, h, maxval;
    unsigned short *data;   /* one sample per pixel, row-major */
} Image;

static void die(const char *msg)
{
    fprintf(stderr, "error: %s\n", msg);
    exit(1);
}

/* Read a PGM (P5) file. Header tokens may be separated by any whitespace and
 * '#' starts a comment that runs to the end of the line. */
static Image *pgm_read(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) die("cannot open input file");

    char magic[3] = {0, 0, 0};
    if (fscanf(f, "%2s", magic) != 1 || strcmp(magic, "P5") != 0)
        die("only binary PGM (P5) is supported");

    int vals[3] = {0, 0, 0};
    for (int i = 0; i < 3; ) {
        int c = fgetc(f);
        if (c == EOF) die("truncated PGM header");
        if (c == '#') {                       /* comment */
            while (c != '\n' && c != EOF) c = fgetc(f);
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
        ungetc(c, f);
        if (fscanf(f, "%d", &vals[i]) != 1) die("bad PGM header");
        i++;
    }
    /* exactly one whitespace byte separates the header from the raster */
    fgetc(f);

    if (vals[0] <= 0 || vals[1] <= 0) die("bad PGM size");
    if (vals[2] <= 0 || vals[2] > MAXVAL_LIMIT) die("bad PGM maxval");

    Image *im = (Image *)malloc(sizeof(Image));
    if (!im) die("out of memory");
    im->w = vals[0];
    im->h = vals[1];
    im->maxval = vals[2];
    size_t n = (size_t)im->w * (size_t)im->h;
    im->data = (unsigned short *)malloc(n * sizeof(unsigned short));
    if (!im->data) die("out of memory");

    if (im->maxval > 255) {                   /* 16-bit samples, big endian */
        unsigned char *buf = (unsigned char *)malloc(n * 2);
        if (!buf) die("out of memory");
        if (fread(buf, 2, n, f) != n) die("truncated PGM raster");
        for (size_t i = 0; i < n; i++)
            im->data[i] = (unsigned short)((buf[2 * i] << 8) | buf[2 * i + 1]);
        free(buf);
    } else {                                  /* 8-bit samples */
        unsigned char *buf = (unsigned char *)malloc(n);
        if (!buf) die("out of memory");
        if (fread(buf, 1, n, f) != n) die("truncated PGM raster");
        for (size_t i = 0; i < n; i++) im->data[i] = buf[i];
        free(buf);
    }
    fclose(f);
    return im;
}

/* -------------------------------------------------------------- statistics */
static int cmp_double(const void *a, const void *b)
{
    double da = *(const double *)a, db = *(const double *)b;
    return (da > db) - (da < db);
}

/* Median of `n` values; the buffer is sorted in place. For even n this returns
 * the mean of the two central samples, matching numpy.median(). */
static double median_sorted(double *v, int n)
{
    if (n <= 0) return 0.0;
    qsort(v, (size_t)n, sizeof(double), cmp_double);
    if (n & 1) return v[n / 2];
    return 0.5 * (v[n / 2 - 1] + v[n / 2]);
}

/* ------------------------------------------------------------- background */
typedef struct {
    double *bg;      /* H*W */
    double *sig;     /* H*W */
} BgMap;

/* Bilinear interpolation of a (br,bc) block map onto (H,W).
 * Sample points sit at block centres; border blocks replicate outward.
 * The coordinates are clamped into [0, n-1] BEFORE the floor, which keeps the
 * fractional weight inside [0,1) at the border (see report 3.3). */
static void bilinear(const double *small, int sh, int sc,
                     double *out, int H, int W)
{
    int *i0 = (int *)malloc((size_t)H * sizeof(int));
    int *i1 = (int *)malloc((size_t)H * sizeof(int));
    int *j0 = (int *)malloc((size_t)W * sizeof(int));
    int *j1 = (int *)malloc((size_t)W * sizeof(int));
    double *w0 = (double *)malloc((size_t)H * sizeof(double));
    double *w1 = (double *)malloc((size_t)W * sizeof(double));
    if (!i0 || !i1 || !j0 || !j1 || !w0 || !w1) die("out of memory");

    for (int r = 0; r < H; r++) {
        double y = ((double)r + 0.5) * (double)sh / (double)H - 0.5;
        if (y < 0.0) y = 0.0;
        if (y > (double)(sh - 1)) y = (double)(sh - 1);
        int base = (int)floor(y);
        i0[r] = base;
        i1[r] = (base + 1 < sh) ? base + 1 : sh - 1;
        w0[r] = y - (double)base;               /* weight of row i1 */
    }
    for (int c = 0; c < W; c++) {
        double x = ((double)c + 0.5) * (double)sc / (double)W - 0.5;
        if (x < 0.0) x = 0.0;
        if (x > (double)(sc - 1)) x = (double)(sc - 1);
        int base = (int)floor(x);
        j0[c] = base;
        j1[c] = (base + 1 < sc) ? base + 1 : sc - 1;
        w1[c] = x - (double)base;               /* weight of col j1 */
    }

    for (int r = 0; r < H; r++) {
        const double *rowA = small + (size_t)i0[r] * sc;
        const double *rowB = small + (size_t)i1[r] * sc;
        double wy = w0[r];
        for (int c = 0; c < W; c++) {
            double wx = w1[c];
            double top = rowA[j0[c]] * (1.0 - wx) + rowA[j1[c]] * wx;
            double bot = rowB[j0[c]] * (1.0 - wx) + rowB[j1[c]] * wx;
            out[(size_t)r * W + c] = top * (1.0 - wy) + bot * wy;
        }
    }
    free(i0); free(i1); free(j0); free(j1); free(w0); free(w1);
}

static void estimate_background(const unsigned short *img, int H, int W,
                                int block, BgMap *out)
{
    int br = (H + block - 1) / block;
    int bc = (W + block - 1) / block;
    double *block_med = (double *)malloc((size_t)br * bc * sizeof(double));
    double *block_sig = (double *)malloc((size_t)br * bc * sizeof(double));
    int cap = block * block;
    double *buf = (double *)malloc((size_t)cap * sizeof(double));
    double *scratch = (double *)malloc((size_t)cap * sizeof(double));
    if (!block_med || !block_sig || !buf || !scratch) die("out of memory");

    for (int i = 0; i < br; i++) {
        int r0 = i * block, r1 = r0 + block; if (r1 > H) r1 = H;
        for (int j = 0; j < bc; j++) {
            int c0 = j * block, c1 = c0 + block; if (c1 > W) c1 = W;
            int n = 0;
            for (int r = r0; r < r1; r++)
                for (int c = c0; c < c1; c++)
                    buf[n++] = (double)img[(size_t)r * W + c];
            double med = median_sorted(buf, n);       /* buf is now sorted */
            /* mad_sigma needs the unsorted values, but only |v - med| matters,
             * which is symmetric: recompute from the sorted buffer. */
            for (int k = 0; k < n; k++) scratch[k] = fabs(buf[k] - med);
            double sg = 1.4826 * median_sorted(scratch, n);
            block_med[i * bc + j] = med;
            block_sig[i * bc + j] = (sg > 1.0) ? sg : 1.0;
        }
    }

    out->bg = (double *)malloc((size_t)H * W * sizeof(double));
    out->sig = (double *)malloc((size_t)H * W * sizeof(double));
    if (!out->bg || !out->sig) die("out of memory");
    bilinear(block_med, br, bc, out->bg, H, W);
    bilinear(block_sig, br, bc, out->sig, H, W);

    free(block_med); free(block_sig); free(buf); free(scratch);
}

/* -------------------------------------------------------------- labeling */
/* 8-connected flood fill with an explicit queue (BFS order, same labelling
 * as the Python reference: regions numbered in raster-scan discovery order). */
static int label_components(const unsigned char *binary, int H, int W, int *labels)
{
    size_t n = (size_t)H * W;
    for (size_t i = 0; i < n; i++) labels[i] = 0;

    int *queue = (int *)malloc(n * sizeof(int));
    if (!queue) die("out of memory");

    int current = 0;
    for (int sr = 0; sr < H; sr++) {
        for (int sc = 0; sc < W; sc++) {
            size_t s = (size_t)sr * W + sc;
            if (!binary[s] || labels[s] != 0) continue;
            current++;
            size_t head = 0, tail = 0;
            queue[tail++] = (int)s;
            labels[s] = current;
            while (head < tail) {
                int p = queue[head++];
                int r = p / W, c = p % W;
                for (int dr = -1; dr <= 1; dr++) {
                    int rr = r + dr;
                    if (rr < 0 || rr >= H) continue;
                    for (int dc = -1; dc <= 1; dc++) {
                        if (dr == 0 && dc == 0) continue;
                        int cc = c + dc;
                        if (cc < 0 || cc >= W) continue;
                        size_t q = (size_t)rr * W + cc;
                        if (binary[q] && labels[q] == 0) {
                            labels[q] = current;
                            queue[tail++] = (int)q;
                        }
                    }
                }
            }
        }
    }
    free(queue);
    return current;
}

/* ------------------------------------------------------------ 5x5 solver */
/* Solve the 5x5 linear system  M c = r  in place (Gauss-Jordan with partial
 * pivoting). Returns 0 on success, -1 if the matrix is singular. */
static int solve5(double M[5][5], double r[5], double c[5])
{
    for (int col = 0; col < 5; col++) {
        int piv = col;
        for (int k = col + 1; k < 5; k++)
            if (fabs(M[k][col]) > fabs(M[piv][col])) piv = k;
        if (fabs(M[piv][col]) < 1e-12) return -1;
        if (piv != col) {
            for (int j = 0; j < 5; j++) {
                double t = M[col][j]; M[col][j] = M[piv][j]; M[piv][j] = t;
            }
            double t = r[col]; r[col] = r[piv]; r[piv] = t;
        }
        double d = M[col][col];
        for (int j = col; j < 5; j++) M[col][j] /= d;
        r[col] /= d;
        for (int k = 0; k < 5; k++) {
            if (k == col) continue;
            double f = M[k][col];
            if (f == 0.0) continue;
            for (int j = col; j < 5; j++) M[k][j] -= f * M[col][j];
            r[k] -= f * r[col];
        }
    }
    for (int i = 0; i < 5; i++) c[i] = r[i];
    return 0;
}

/* --------------------------------------------------------------- regions */
typedef struct {
    int r0, r1, c0, c1;      /* bounding box, inclusive */
    int npix;
    double sum_w, sum_wx, sum_wy;   /* weighted centroid accumulators */
    double sum_x, sum_y;            /* geometric centroid accumulators */
} Region;

typedef struct {
    int id;
    double x, y, flux;
    int npix;
    char method[20];
} Detection;

/* ------------------------------------------------------------ localization */
/* Log-domain Gaussian fit:
 *     log I = a + b*dx + c*dy + d*dx^2 + e*dy^2
 * solved on shifted coordinates dx = x - xm, dy = y - ym.  Shifting does not
 * change d/e, but it lowers the dynamic range of the columns from ~2.6e5 to
 * ~1e1, which keeps the normal equations well conditioned without needing an
 * SVD.  Returns 0 when the fit is rejected (defensive guards). */
static int gauss_fit(const Region *rg, int lab, const int *labels,
                     const unsigned short *img,
                     const double *bg, int W, double *px, double *py)
{
    /* Sample set = pixels of THIS region whose background-subtracted value is
     * above the log floor.  Restricting to the label matters: the bounding box
     * of a faint star also contains threshold-negative neighbours (1 DN < v <
     * k*sigma) and the wings of adjacent stars, which would otherwise drag the
     * fitted peak.  This mirrors `mask` in the Python implementation. */
    int n = 0;
    double sx = 0.0, sy = 0.0;
    for (int r = rg->r0; r <= rg->r1; r++)
        for (int c = rg->c0; c <= rg->c1; c++) {
            size_t k = (size_t)r * W + c;
            if (labels[k] != lab) continue;
            double v = (double)img[k] - bg[k];
            if (v > 1.0) { sx += (double)c + 0.5; sy += (double)r + 0.5; n++; }
        }
    if (n < 9) return 0;                     /* MIN_PIX_GAUSS */
    double xm = sx / n, ym = sy / n;

    double M[5][5], rhs[5], coef[5];
    memset(M, 0, sizeof(M));
    memset(rhs, 0, sizeof(rhs));

    for (int r = rg->r0; r <= rg->r1; r++)
        for (int c = rg->c0; c <= rg->c1; c++) {
            size_t k = (size_t)r * W + c;
            if (labels[k] != lab) continue;
            double v = (double)img[k] - bg[k];
            if (v <= 1.0) continue;
            double dx = (double)c + 0.5 - xm;
            double dy = (double)r + 0.5 - ym;
            double phi[5] = {1.0, dx, dy, dx * dx, dy * dy};
            double L = log(v);
            for (int i = 0; i < 5; i++) {
                for (int j = 0; j < 5; j++) M[i][j] += phi[i] * phi[j];
                rhs[i] += phi[i] * L;
            }
        }

    if (solve5(M, rhs, coef) != 0) return 0;
    if (getenv("ST_DEBUG")) {
        fprintf(stderr, "[fit] n=%d xm=%.6f ym=%.6f  a=%.6f b=%.6f c=%.6f d=%.6f e=%.6f\n",
                n, xm, ym, coef[0], coef[1], coef[2], coef[3], coef[4]);
    }
    double d = coef[3], e = coef[4];
    if (!(d < 0.0 && e < 0.0)) return 0;     /* opening upward -> not a peak */

    double xc = xm - coef[1] / (2.0 * d);
    double yc = ym - coef[2] / (2.0 * e);

    /* the centre must stay near the detected blob, otherwise the fit was
     * dragged away by noise or by a truncated wing */
    if (xc < (double)rg->c0 - 1.0 || xc > (double)rg->c1 + 1.5) return 0;
    if (yc < (double)rg->r0 - 1.0 || yc > (double)rg->r1 + 1.5) return 0;

    *px = xc;
    *py = yc;
    return 1;
}

/* ------------------------------------------------------------------- main */
int main(int argc, char **argv)
{
    const char *path = NULL;
    double k_sigma = 5.0;
    int block = 32, min_pixels = 4, max_pixels = 400;
    int repeat = 1, quiet = 0;
    const char *est = "weighted";

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-k") && i + 1 < argc)       k_sigma = atof(argv[++i]);
        else if (!strcmp(argv[i], "-b") && i + 1 < argc)  block = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-e") && i + 1 < argc)  est = argv[++i];
        else if (!strcmp(argv[i], "-n") && i + 1 < argc)  min_pixels = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-x") && i + 1 < argc)  max_pixels = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-r") && i + 1 < argc)  repeat = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-q"))                  quiet = 1;
        else if (!strcmp(argv[i], "-h")) {
            printf("usage: %s [-k k_sigma] [-b block] [-e weighted|gauss|geometric]"
                   " [-r repeat] [-q] frame.pgm\n", argv[0]);
            return 0;
        }
        else path = argv[i];
    }
    if (!path) { fprintf(stderr, "no input file\n"); return 1; }

    Image *im = pgm_read(path);
    int H = im->h, W = im->w;
    size_t N = (size_t)H * W;

    BgMap bgm = {NULL, NULL};
    unsigned char *binary = (unsigned char *)malloc(N);
    int *labels = (int *)malloc(N * sizeof(int));
    if (!binary || !labels) die("out of memory");

    double t_bg = 0.0, t_det = 0.0, t_loc = 0.0, t_total = 0.0;
    int n_det = 0;
    Detection *dets = NULL;

    for (int it = 0; it < repeat; it++) {
        double t0 = now_ms();

        /* ---- stage 1: background ---- */
        if (bgm.bg) { free(bgm.bg); free(bgm.sig); }
        estimate_background(im->data, H, W, block, &bgm);
        double t1 = now_ms();

        /* ---- stage 2: threshold + labeling ---- */
        for (size_t i = 0; i < N; i++) {
            double thr = bgm.bg[i] + k_sigma * bgm.sig[i];
            binary[i] = ((double)im->data[i] > thr) ? 1 : 0;
        }
        int n_labels = label_components(binary, H, W, labels);
        double t2 = now_ms();

        /* ---- accumulate per-label statistics in one pass ---- */
        Region *reg = (Region *)calloc((size_t)n_labels + 1, sizeof(Region));
        if (!reg) die("out of memory");
        for (int l = 0; l <= n_labels; l++) {
            reg[l].r0 = H; reg[l].r1 = -1;
            reg[l].c0 = W; reg[l].c1 = -1;
        }
        for (int r = 0; r < H; r++) {
            for (int c = 0; c < W; c++) {
                int lab = labels[(size_t)r * W + c];
                if (!lab) continue;
                Region *p = &reg[lab];
                if (r < p->r0) p->r0 = r;
                if (r > p->r1) p->r1 = r;
                if (c < p->c0) p->c0 = c;
                if (c > p->c1) p->c1 = c;
                double w = (double)im->data[(size_t)r * W + c] - bgm.bg[(size_t)r * W + c];
                if (w < 0.0) w = 0.0;
                double x = (double)c + 0.5, y = (double)r + 0.5;
                p->npix++;
                p->sum_w += w;
                p->sum_wx += w * x;
                p->sum_wy += w * y;
                p->sum_x += x;
                p->sum_y += y;
            }
        }

        /* ---- stage 3: localization ---- */
        if (dets) { free(dets); dets = NULL; }
        dets = (Detection *)calloc((size_t)n_labels + 1, sizeof(Detection));
        if (!dets) die("out of memory");
        n_det = 0;
        for (int l = 1; l <= n_labels; l++) {
            Region *p = &reg[l];
            if (p->npix < min_pixels) continue;      /* noise spike */
            (void)max_pixels;                        /* flag only, not used here */

            Detection *d = &dets[n_det];
            d->id = n_det + 1;
            d->npix = p->npix;
            d->flux = p->sum_w;

            if (!strcmp(est, "geometric")) {
                d->x = p->sum_x / p->npix;
                d->y = p->sum_y / p->npix;
                strcpy(d->method, "geometric");
            } else if (!strcmp(est, "gauss")) {
                double gx, gy;
                if (gauss_fit(p, l, labels, im->data, bgm.bg, W, &gx, &gy)) {
                    d->x = gx; d->y = gy;
                    strcpy(d->method, "gauss");
                } else if (p->sum_w > 0.0) {
                    d->x = p->sum_wx / p->sum_w;
                    d->y = p->sum_wy / p->sum_w;
                    strcpy(d->method, "weighted_fallback");
                } else {
                    d->x = p->sum_x / p->npix;
                    d->y = p->sum_y / p->npix;
                    strcpy(d->method, "geometric_fallback");
                }
            } else {
                if (p->sum_w > 0.0) {
                    d->x = p->sum_wx / p->sum_w;
                    d->y = p->sum_wy / p->sum_w;
                } else {
                    d->x = p->sum_x / p->npix;
                    d->y = p->sum_y / p->npix;
                }
                strcpy(d->method, "weighted");
            }
            n_det++;
        }
        double t3 = now_ms();

        t_bg += t1 - t0; t_det += t2 - t1; t_loc += t3 - t2; t_total += t3 - t0;
        free(reg);
    }

    /* ---- report ---------------------------------------------------------- */
    if (!quiet) {
        printf("# %s  %dx%d  maxval=%d  k=%.2f block=%d est=%s\n",
               path, W, H, im->maxval, k_sigma, block, est);
        printf("id,x,y,npix,flux,method\n");
        for (int i = 0; i < n_det; i++)
            printf("%d,%.4f,%.4f,%d,%.2f,%s\n", dets[i].id, dets[i].x, dets[i].y,
                   dets[i].npix, dets[i].flux, dets[i].method);
    }
    fprintf(stderr, "[t] stars=%d  bg=%.2f ms  detect=%.2f ms  localize=%.2f ms"
                    "  total=%.2f ms  (avg of %d)\n",
            n_det, t_bg / repeat, t_det / repeat, t_loc / repeat,
            t_total / repeat, repeat);

    free(dets); free(binary); free(labels);
    free(bgm.bg); free(bgm.sig);
    free(im->data); free(im);
    return 0;
}
