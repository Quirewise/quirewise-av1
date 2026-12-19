/* Encode -> decode round-trip tests for quirewise-av1.
 *
 * These tests exercise the encoder and decoder together and verify the
 * bitstream through the public parser.  Independent-decoder validation lives
 * in test_known_decode.c (known corpus) and in the offline cross-check
 * recorded in the release verification report; the build and tests never invoke an
 * external codec.
 *
 * Registered distortion bounds (lossy coding):
 *   - YUV 4:2:0 / 4:4:4 at qindex 80: PSNR >= 30.0 dB, max abs error <= 80.
 *   - RGB 4:2:0 at qindex 80 (gradient, ramp and edge-sized patterns):
 *     PSNR >= 20.0 dB (chroma subsampling dominates saturated chroma edges;
 *     the 4:4:4 checkerboard case is bounded separately at >= 25.0 dB).
 *   - Lossless (qindex 0): bit-exact at the plane level; for RGB input the
 *     encoder uses the 4:4:4 identity matrix so RGB24 round-trips exactly.
 */

#include "test_util.h"

#include <math.h>

static uint8_t clamp8(int v)
{
    if (v < 0) return 0;
    if (v > 255) return 255;
    return (uint8_t)v;
}

static void make_rgb(uint8_t *rgb, int w, int h, int kind)
{
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            uint8_t *p = rgb + ((size_t)y * (size_t)w + (size_t)x) * 3u;
            if (kind == 0) {
                p[0] = clamp8(x * 255 / (w > 1 ? w - 1 : 1));
                p[1] = clamp8(y * 255 / (h > 1 ? h - 1 : 1));
                p[2] = (uint8_t)((x * 3 + y * 5) & 0xff);
            } else if (kind == 1) {
                int check = ((x / 8 + y / 8) & 1) == 0;
                if ((x + y) % 3 == 0) {
                    p[0] = 0; p[1] = 255; p[2] = 0;
                } else if (check) {
                    p[0] = 255; p[1] = 0; p[2] = 0;
                } else {
                    p[0] = 0; p[1] = 0; p[2] = 255;
                }
            } else {
                p[0] = (uint8_t)x;
                p[1] = (uint8_t)y;
                p[2] = (uint8_t)((x + y) / 2);
            }
        }
    }
}

static void make_yuv(QwAv1Image *img, uint16_t *y, uint16_t *u, uint16_t *v,
                     int w, int h, int ssx, int ssy, int kind)
{
    int cw = (w + (1 << ssx) - 1) >> ssx;
    int ch = (h + (1 << ssy) - 1) >> ssy;
    memset(img, 0, sizeof(*img));
    img->width = w;
    img->height = h;
    img->bit_depth = 8;
    img->num_planes = 3;
    img->subsampling_x = ssx;
    img->subsampling_y = ssy;
    img->full_range = 1;
    img->matrix_coefficients = 6;
    img->color_primaries = 1;
    img->transfer_characteristics = 13;
    img->planes[0] = y;
    img->planes[1] = u;
    img->planes[2] = v;
    img->strides[0] = w;
    img->strides[1] = cw;
    img->strides[2] = cw;
    for (int yy = 0; yy < h; ++yy)
        for (int xx = 0; xx < w; ++xx) {
            int val;
            if (kind == 0) val = (xx * 7 + yy * 3) & 0xff;
            else if (kind == 1) val = ((xx * 11) ^ (yy * 5)) & 0xff;
            else val = (xx + yy) & 0xff;
            y[(size_t)yy * (size_t)w + (size_t)xx] = (uint16_t)val;
        }
    for (int yy = 0; yy < ch; ++yy)
        for (int xx = 0; xx < cw; ++xx) {
            u[(size_t)yy * (size_t)cw + (size_t)xx] =
                (uint16_t)((xx * 5 + yy * 11 + 64) & 0xff);
            v[(size_t)yy * (size_t)cw + (size_t)xx] =
                (uint16_t)((xx * 13 + yy * 2 + 32) & 0xff);
        }
}

static void yuv_psnr(const QwAv1Image *a, const QwAv1Image *b, double *psnr,
                     int *maxdiff)
{
    double se = 0.0;
    size_t n = 0;
    int mx = 0;
    for (int p = 0; p < a->num_planes; ++p) {
        int pw = p == 0 ? a->width
                        : (a->width + (1 << a->subsampling_x) - 1) >>
                              a->subsampling_x;
        int ph = p == 0 ? a->height
                        : (a->height + (1 << a->subsampling_y) - 1) >>
                              a->subsampling_y;
        for (int y = 0; y < ph; ++y)
            for (int x = 0; x < pw; ++x) {
                int av = a->planes[p][(size_t)y * (size_t)a->strides[p] + (size_t)x];
                int bv = b->planes[p][(size_t)y * (size_t)b->strides[p] + (size_t)x];
                int d = av - bv;
                if (d < 0) d = -d;
                if (d > mx) mx = d;
                se += (double)d * (double)d;
                ++n;
            }
    }
    *maxdiff = mx;
    *psnr = n && se > 0.0 ? 10.0 * log10(255.0 * 255.0 / (se / (double)n)) : 99.0;
}

static void test_rgb_lossless(QwTestState *st)
{
    static const int sizes[][2] = {
        { 5, 3 }, { 17, 13 }, { 30, 22 }, { 32, 24 }, { 64, 48 }, { 256, 256 }
    };
    for (size_t s = 0; s < sizeof(sizes) / sizeof(sizes[0]); ++s) {
        int w = sizes[s][0];
        int h = sizes[s][1];
        size_t raw = (size_t)w * (size_t)h * 3u;
        uint8_t *rgb = (uint8_t *)malloc(raw);
        uint8_t *obu = NULL;
        size_t obu_size = 0;
        QwAv1EncodeOptions opts = QWAV1_ENCODE_OPTIONS_INIT;
        QwAv1StreamInfo info;
        QwAv1Image frame;
        uint8_t *out = (uint8_t *)malloc(raw);
        int rc;
        opts.qindex = 0;
        make_rgb(rgb, w, h, s % 3);
        rc = qwav1_encode_rgb8(rgb, raw, w, h, &opts, &obu, &obu_size);
        QW_CHECK(st, rc == QWAV1_OK, "rgb lossless %dx%d encode rc=%d", w, h, rc);
        if (rc != QWAV1_OK) {
            free(rgb); free(out); continue;
        }
        memset(&info, 0, sizeof(info));
        info.struct_size = (uint32_t)sizeof(info);
        rc = qwav1_parse(obu, obu_size, &info);
        QW_CHECK(st, rc == QWAV1_OK, "rgb lossless %dx%d parse rc=%d", w, h, rc);
        QW_CHECK(st, info.profile == 1 && info.width == w && info.height == h,
                 "rgb lossless %dx%d metadata profile=%d %dx%d", w, h,
                 info.profile, info.width, info.height);
        QW_CHECK(st, info.matrix_coefficients == 0 && info.full_range == 1 &&
                         info.subsampling_x == 0 && info.subsampling_y == 0,
                 "rgb lossless %dx%d colour config matrix=%d range=%d ss=%d/%d",
                 w, h, info.matrix_coefficients, info.full_range,
                 info.subsampling_x, info.subsampling_y);
        QW_CHECK(st, info.coded_lossless == 1 && info.base_q_idx == 0,
                 "rgb lossless %dx%d coded_lossless=%d q=%d", w, h,
                 info.coded_lossless, info.base_q_idx);
        memset(&frame, 0, sizeof(frame));
        rc = qwav1_decode(obu, obu_size, &frame);
        QW_CHECK(st, rc == QWAV1_OK, "rgb lossless %dx%d decode rc=%d", w, h, rc);
        if (rc == QWAV1_OK) {
            rc = qwav1_yuv_to_rgb8(&frame, out, raw);
            QW_CHECK(st, rc == QWAV1_OK && memcmp(out, rgb, raw) == 0,
                     "rgb lossless %dx%d pixels differ (rc=%d)", w, h, rc);
            qwav1_image_free(&frame);
        }
        qwav1_buffer_free(obu);
        free(rgb);
        free(out);
    }
}

static void test_yuv_lossless(QwTestState *st)
{
    static const int cases[][4] = {
        { 32, 24, 1, 1 }, { 30, 22, 1, 1 }, { 64, 48, 1, 1 },
        { 32, 24, 0, 0 }, { 30, 22, 0, 0 }, { 64, 48, 0, 0 }
    };
    for (size_t c = 0; c < sizeof(cases) / sizeof(cases[0]); ++c) {
        int w = cases[c][0];
        int h = cases[c][1];
        int ssx = cases[c][2];
        int ssy = cases[c][3];
        int cw = (w + (1 << ssx) - 1) >> ssx;
        int ch = (h + (1 << ssy) - 1) >> ssy;
        size_t ycount = (size_t)w * (size_t)h;
        size_t ccount = (size_t)cw * (size_t)ch;
        uint16_t *yp = (uint16_t *)malloc(ycount * sizeof(uint16_t));
        uint16_t *up = (uint16_t *)malloc(ccount * sizeof(uint16_t));
        uint16_t *vp = (uint16_t *)malloc(ccount * sizeof(uint16_t));
        QwAv1Image in;
        QwAv1Image out;
        QwAv1EncodeOptions opts = QWAV1_ENCODE_OPTIONS_INIT;
        uint8_t *obu = NULL;
        size_t obu_size = 0;
        int rc;
        int maxdiff = 0;
        make_yuv(&in, yp, up, vp, w, h, ssx, ssy, (int)(c % 3));
        opts.qindex = 0;
        rc = qwav1_encode(&in, &opts, &obu, &obu_size);
        QW_CHECK(st, rc == QWAV1_OK, "yuv lossless %dx%d ss=%d/%d encode rc=%d",
                 w, h, ssx, ssy, rc);
        if (rc == QWAV1_OK) {
            memset(&out, 0, sizeof(out));
            rc = qwav1_decode(obu, obu_size, &out);
            QW_CHECK(st, rc == QWAV1_OK, "yuv lossless %dx%d ss=%d/%d decode rc=%d",
                     w, h, ssx, ssy, rc);
            if (rc == QWAV1_OK) {
                size_t bad = 0;
                bad += qw_test_compare_plane_u16(out.planes[0], yp, ycount, &maxdiff);
                bad += qw_test_compare_plane_u16(out.planes[1], up, ccount, &maxdiff);
                bad += qw_test_compare_plane_u16(out.planes[2], vp, ccount, &maxdiff);
                QW_CHECK(st, bad == 0, "yuv lossless %dx%d ss=%d/%d: %zu samples differ (max %d)",
                         w, h, ssx, ssy, bad, maxdiff);
                QW_CHECK(st, out.width == w && out.height == h &&
                                 out.subsampling_x == ssx &&
                                 out.subsampling_y == ssy &&
                                 out.matrix_coefficients == 6 &&
                                 out.full_range == 1,
                         "yuv lossless %dx%d ss=%d/%d: metadata mismatch", w, h,
                         ssx, ssy);
                qwav1_image_free(&out);
            }
            qwav1_buffer_free(obu);
        }
        free(yp);
        free(up);
        free(vp);
    }
}

static void test_lossy_yuv(QwTestState *st)
{
    static const int cases[][4] = {
        { 32, 24, 1, 1 }, { 64, 48, 1, 1 }, { 30, 22, 1, 1 },
        { 32, 24, 0, 0 }, { 64, 48, 0, 0 }, { 30, 22, 0, 0 }
    };
    for (size_t c = 0; c < sizeof(cases) / sizeof(cases[0]); ++c) {
        int w = cases[c][0];
        int h = cases[c][1];
        int ssx = cases[c][2];
        int ssy = cases[c][3];
        int cw = (w + (1 << ssx) - 1) >> ssx;
        int ch = (h + (1 << ssy) - 1) >> ssy;
        size_t ycount = (size_t)w * (size_t)h;
        size_t ccount = (size_t)cw * (size_t)ch;
        uint16_t *yp = (uint16_t *)malloc(ycount * sizeof(uint16_t));
        uint16_t *up = (uint16_t *)malloc(ccount * sizeof(uint16_t));
        uint16_t *vp = (uint16_t *)malloc(ccount * sizeof(uint16_t));
        QwAv1Image in;
        QwAv1Image out;
        QwAv1EncodeOptions opts = QWAV1_ENCODE_OPTIONS_INIT;
        uint8_t *obu = NULL;
        size_t obu_size = 0;
        double psnr = 0.0;
        int maxdiff = 0;
        int rc;
        make_yuv(&in, yp, up, vp, w, h, ssx, ssy, 0);
        opts.qindex = 80;
        rc = qwav1_encode(&in, &opts, &obu, &obu_size);
        QW_CHECK(st, rc == QWAV1_OK, "yuv lossy %dx%d ss=%d/%d encode rc=%d", w, h,
                 ssx, ssy, rc);
        if (rc == QWAV1_OK) {
            QwAv1StreamInfo info;
            memset(&info, 0, sizeof(info));
            info.struct_size = (uint32_t)sizeof(info);
            QW_CHECK(st, qwav1_parse(obu, obu_size, &info) == QWAV1_OK &&
                             info.base_q_idx == 80 && info.coded_lossless == 0 &&
                             info.tile_count == 1,
                     "yuv lossy %dx%d ss=%d/%d: parsed q=%d lossless=%d tiles=%d",
                     w, h, ssx, ssy, info.base_q_idx, info.coded_lossless,
                     info.tile_count);
            memset(&out, 0, sizeof(out));
            rc = qwav1_decode(obu, obu_size, &out);
            QW_CHECK(st, rc == QWAV1_OK, "yuv lossy %dx%d ss=%d/%d decode rc=%d", w,
                     h, ssx, ssy, rc);
            if (rc == QWAV1_OK) {
                yuv_psnr(&in, &out, &psnr, &maxdiff);
                QW_CHECK(st, psnr >= 30.0,
                         "yuv lossy %dx%d ss=%d/%d: PSNR %.2f < 30.0 dB", w, h,
                         ssx, ssy, psnr);
                QW_CHECK(st, maxdiff <= 80,
                         "yuv lossy %dx%d ss=%d/%d: max error %d > 80", w, h,
                         ssx, ssy, maxdiff);
                qwav1_image_free(&out);
            }
            qwav1_buffer_free(obu);
        }
        free(yp);
        free(up);
        free(vp);
    }
}

static void test_lossy_rgb(QwTestState *st)
{
    static const struct {
        int w, h, kind, subsampling;
        double min_psnr;
    } cases[] = {
        { 64, 48, 0, 0, 20.0 },   /* gradient, 4:2:0 */
        { 256, 256, 2, 0, 30.0 }, /* ramp, 4:2:0 */
        { 30, 22, 0, 0, 20.0 },   /* edge-aligned gradient, 4:2:0 */
        { 17, 13, 0, 0, 20.0 },   /* small odd frame, 4:2:0 */
        { 32, 24, 1, 2, 25.0 }    /* saturated checkerboard, 4:4:4 */
    };
    for (size_t c = 0; c < sizeof(cases) / sizeof(cases[0]); ++c) {
        int w = cases[c].w;
        int h = cases[c].h;
        size_t raw = (size_t)w * (size_t)h * 3u;
        uint8_t *rgb = (uint8_t *)malloc(raw);
        uint8_t *decoded = NULL;
        uint8_t *obu = NULL;
        size_t obu_size = 0;
        QwAv1EncodeOptions opts = QWAV1_ENCODE_OPTIONS_INIT;
        int rc;
        int maxdiff = 0;
        uint64_t sad = 0;
        double psnr;
        int mse_num = 0;
        make_rgb(rgb, w, h, cases[c].kind);
        opts.qindex = 80;
        opts.subsampling = cases[c].subsampling;
        rc = qwav1_encode_rgb8(rgb, raw, w, h, &opts, &obu, &obu_size);
        QW_CHECK(st, rc == QWAV1_OK, "rgb lossy %dx%d kind=%d encode rc=%d", w, h,
                 cases[c].kind, rc);
        if (rc == QWAV1_OK) {
            rc = qwav1_decode_rgb8(obu, obu_size, NULL, NULL, NULL);
            QW_CHECK(st, rc == QWAV1_ERR_INVALID_ARGUMENT,
                     "decode_rgb8 invalid out pointer rc=%d", rc);
            {
                uint8_t *outp = NULL;
                int32_t dw = 0;
                int32_t dh = 0;
                rc = qwav1_decode_rgb8(obu, obu_size, &outp, &dw, &dh);
                QW_CHECK(st, rc == QWAV1_OK && outp && dw == w && dh == h,
                         "rgb lossy %dx%d kind=%d decode rc=%d %dx%d", w, h,
                         cases[c].kind, rc, dw, dh);
                if (rc == QWAV1_OK && outp) {
                    decoded = outp;
                }
            }
            if (rc == QWAV1_OK && decoded) {
                qw_test_compare_rgb(rgb, decoded, raw, &maxdiff, &sad);
                for (size_t i = 0; i < raw; ++i) {
                    int d = (int)rgb[i] - (int)decoded[i];
                    mse_num += d * d;
                }
                psnr = mse_num ? 10.0 * log10(255.0 * 255.0 /
                                              ((double)mse_num / (double)raw))
                               : 99.0;
                QW_CHECK(st, psnr >= cases[c].min_psnr,
                         "rgb lossy %dx%d kind=%d sub=%d: PSNR %.2f < %.1f dB", w,
                         h, cases[c].kind, cases[c].subsampling, psnr,
                         cases[c].min_psnr);
                QW_CHECK(st, maxdiff <= 200,
                         "rgb lossy %dx%d kind=%d: max channel error %d > 200", w,
                         h, cases[c].kind, maxdiff);
            }
            if (decoded) qwav1_buffer_free(decoded);
            qwav1_buffer_free(obu);
        }
        free(rgb);
    }
}

int main(int argc, char **argv)
{
    QwTestState st;
    (void)argc;
    (void)argv;
    memset(&st, 0, sizeof(st));
    test_rgb_lossless(&st);
    test_yuv_lossless(&st);
    test_lossy_yuv(&st);
    test_lossy_rgb(&st);
    printf("roundtrip: %d checks, %d failures\n", st.checks, st.failures);
    return st.failures == 0 ? 0 : 1;
}
