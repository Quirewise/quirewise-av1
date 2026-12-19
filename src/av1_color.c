/* Colour conversion for the standalone AV1 codec.
 *
 * The YCbCr -> RGB24 rules mirror the Quirewise AVIF front end that was
 * validated byte-for-byte against the AVIF fixtures (BT.601/BT.709 with the
 * 13-bit fixed point tables of the original implementation, identity/GBR for
 * matrix_coefficients == 0, and full/limited range handling).  The reverse
 * conversion is used by qwav1_encode_rgb8(). */

#include "av1_color.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static int av1_color_clip(int value)
{
    if (value < 0) return 0;
    if (value > 255) return 255;
    return value;
}

static int av1_color_round(double value)
{
    return (int)floor(value + 0.5);
}

static void av1_color_identity(const QwAv1Image *image, uint8_t *rgb)
{
    size_t width = (size_t)image->width;
    for (int y = 0; y < image->height; ++y) {
        const uint16_t *g = image->planes[0] + (size_t)y * image->strides[0];
        const uint16_t *b = image->planes[1] + (size_t)y * image->strides[1];
        const uint16_t *r = image->planes[2] + (size_t)y * image->strides[2];
        uint8_t *out = rgb + (size_t)y * width * 3u;
        for (int x = 0; x < image->width; ++x) {
            out[x * 3u + 0u] = (uint8_t)r[x];
            out[x * 3u + 1u] = (uint8_t)g[x];
            out[x * 3u + 2u] = (uint8_t)b[x];
        }
    }
}

static int av1_color_matrix_709(int matrix)
{
    return matrix == 1 || matrix == 9 || matrix == 10;
}

static void av1_color_yuv(const QwAv1Image *image, uint8_t *rgb)
{
    int full = image->full_range != 0;
    int limited = !full;
    int is_709 = av1_color_matrix_709(image->matrix_coefficients);
    double crv = is_709 ? 1.5748 : 1.402;
    double cbu = is_709 ? 1.8556 : 1.772;
    double cgu = is_709 ? -0.187324 : -0.344136;
    double cgv = is_709 ? -0.468124 : -0.714136;
    const int32_t crv16 = is_709 ? 117489 : 104597;
    const int32_t cbu16 = is_709 ? 138438 : 132201;
    const int32_t cgu16 = is_709 ? -13975 : -25675;
    const int32_t cgv16 = is_709 ? -34925 : -53279;
    int crv13 = (int)floor(crv * 8192.0 + 0.5);
    int cbu13 = (int)floor(cbu * 8192.0 + 0.5);
    int cgu13 = (int)floor(cgu * 8192.0 + 0.5);
    int cgv13 = (int)floor(cgv * 8192.0 + 0.5);
    int tu[256];
    int tv[256];
    int tlu[256];
    int tlv[256];
    int cgu_l = (int)floor((double)cgu13 * 255.0 / 224.0 + 0.5);
    int cgv_l = (int)floor((double)cgv13 * 255.0 / 224.0 + 0.5);
    int ssx = image->subsampling_x;
    int ssy = image->subsampling_y;
    int cw = (image->width + (1 << ssx) - 1) >> ssx;
    int ch = (image->height + (1 << ssy) - 1) >> ssy;
    (void)cw;
    (void)ch;
    for (int i = 0; i < 256; ++i) {
        tu[i] = (int)floor((double)cgu13 * (double)(i - 128) / 8192.0);
        tv[i] = (int)floor((double)cgv13 * (double)(i - 128) / 8192.0);
        tlu[i] = (int)floor((double)cgu_l * (double)(i - 128) / 8192.0);
        tlv[i] = (int)floor((double)cgv_l * (double)(i - 128) / 8192.0);
    }
    for (int y = 0; y < image->height; ++y) {
        const uint16_t *yp =
            image->planes[0] + (size_t)y * image->strides[0];
        const uint16_t *up =
            image->planes[1] +
            (size_t)(y >> ssy) * (size_t)image->strides[1];
        const uint16_t *vp =
            image->planes[2] +
            (size_t)(y >> ssy) * (size_t)image->strides[2];
        uint8_t *out = rgb + (size_t)y * (size_t)image->width * 3u;
        for (int x = 0; x < image->width; ++x) {
            int yy = yp[x];
            int uu = up[x >> ssx];
            int vv = vp[x >> ssx];
            int r, g, b;
            if (limited && (ssx || ssy)) {
                int ylin = (int)(((yy - 16) * 255) / 219.0);
                r = (int)((double)ylin +
                          (double)crv13 * (double)(vv - 128) * 255.0 / 224.0 /
                              8192.0);
                b = (int)((double)ylin +
                          (double)cbu13 * (double)(uu - 128) * 255.0 / 224.0 /
                              8192.0);
                g = ylin + tlu[uu] + tlv[vv];
            } else if (limited) {
                const int32_t cy13 = 9539;
                const int32_t rv13 = (int32_t)((crv16 * 8192 + 32768) >> 16);
                const int32_t bu13 = (int32_t)((cbu16 * 8192 + 32768) >> 16);
                const int32_t gu13 = (int32_t)((cgu16 * 8192 + 32768) >> 16);
                const int32_t gv13 = (int32_t)((cgv16 * 8192 + 32768) >> 16);
                int64_t rgb_r =
                    (int64_t)cy13 * (yy - 16) + (int64_t)rv13 * (vv - 128);
                int64_t rgb_b =
                    (int64_t)cy13 * (yy - 16) + (int64_t)bu13 * (uu - 128);
                int64_t rgb_g = (int64_t)cy13 * (yy - 16) +
                                (int64_t)gu13 * (uu - 128) +
                                (int64_t)gv13 * (vv - 128);
                r = (int)((rgb_r + 4096) >> 13);
                b = (int)((rgb_b + 4096) >> 13);
                g = (int)((rgb_g + 4096) >> 13);
            } else {
                r = (int)((double)yy +
                          (double)crv13 * (double)(vv - 128) / 8192.0);
                b = (int)((double)yy +
                          (double)cbu13 * (double)(uu - 128) / 8192.0);
                g = yy + tu[uu] + tv[vv];
            }
            out[x * 3u + 0u] = (uint8_t)av1_color_clip(r);
            out[x * 3u + 1u] = (uint8_t)av1_color_clip(g);
            out[x * 3u + 2u] = (uint8_t)av1_color_clip(b);
        }
    }
}

int qwav1_color_yuv_to_rgb8(const QwAv1Image *image, uint8_t *out_rgb)
{
    if (!image || !out_rgb) return QWAV1_ERR_INVALID_ARGUMENT;
    if (image->bit_depth != 8 || image->width <= 0 || image->height <= 0)
        return QWAV1_ERR_INVALID_ARGUMENT;
    if (image->num_planes == 1) {
        if (!image->planes[0]) return QWAV1_ERR_INVALID_ARGUMENT;
        for (int y = 0; y < image->height; ++y) {
            const uint16_t *p =
                image->planes[0] + (size_t)y * image->strides[0];
            uint8_t *out = out_rgb + (size_t)y * (size_t)image->width * 3u;
            for (int x = 0; x < image->width; ++x) {
                out[x * 3u + 0u] = (uint8_t)p[x];
                out[x * 3u + 1u] = (uint8_t)p[x];
                out[x * 3u + 2u] = (uint8_t)p[x];
            }
        }
        return QWAV1_OK;
    }
    if (image->num_planes != 3 || !image->planes[0] || !image->planes[1] ||
        !image->planes[2])
        return QWAV1_ERR_INVALID_ARGUMENT;
    if (image->matrix_coefficients == 0) {
        if (image->subsampling_x || image->subsampling_y)
            return QWAV1_ERR_MALFORMED;
        av1_color_identity(image, out_rgb);
    } else {
        av1_color_yuv(image, out_rgb);
    }
    return QWAV1_OK;
}

/* Per-pixel YCbCr conversion used by RGB -> YUV.  luma is in 0..255 units,
 * chroma in 0..255 units (already offset by 128). */
static void av1_color_rgb_pixel(int r, int g, int b, int is_709,
                                int full_range, double *y_out, double *cb_out,
                                double *cr_out)
{
    double y;
    double cb;
    double cr;
    double kr;
    double kb;
    if (is_709) {
        kr = 0.2126;
        kb = 0.0722;
    } else {
        kr = 0.299;
        kb = 0.114;
    }
    y = kr * r + (1.0 - kr - kb) * g + kb * b;
    if (full_range) {
        cb = 128.0 + (b - y) / (2.0 * (1.0 - kb));
        cr = 128.0 + (r - y) / (2.0 * (1.0 - kr));
    } else {
        double yl = 16.0 + 219.0 * (y / 255.0);
        double cbl = (b - y) / (2.0 * (1.0 - kb));
        double crl = (r - y) / (2.0 * (1.0 - kr));
        cb = 128.0 + 224.0 * (cbl / 255.0);
        cr = 128.0 + 224.0 * (crl / 255.0);
        y = yl;
    }
    *y_out = y;
    *cb_out = cb;
    *cr_out = cr;
}

int qwav1_color_rgb8_to_yuv8(const uint8_t *rgb, size_t rgb_size,
                             int32_t width, int32_t height, int32_t matrix,
                             int32_t full_range, int32_t subsampling,
                             QwAv1Image *out_image)
{
    int identity;
    int is_709;
    int ssx;
    int ssy;
    int cw;
    int ch;
    uint16_t *y_plane;
    uint16_t *u_plane;
    uint16_t *v_plane;
    size_t pixels;

    if (!rgb || !out_image || width <= 0 || height <= 0)
        return QWAV1_ERR_INVALID_ARGUMENT;
    if (width > QWAV1_MAX_WIDTH || height > QWAV1_MAX_HEIGHT ||
        (uint64_t)width * (uint64_t)height > QWAV1_MAX_PIXELS)
        return QWAV1_ERR_LIMIT_EXCEEDED;
    if (rgb_size < (size_t)width * (size_t)height * 3u)
        return QWAV1_ERR_INVALID_ARGUMENT;
    identity = matrix == 0;
    if (identity) {
        if (subsampling == 1 || subsampling == 420) return QWAV1_ERR_INVALID_ARGUMENT;
        if (!full_range) return QWAV1_ERR_INVALID_ARGUMENT;
        ssx = 0;
        ssy = 0;
    } else {
        if (subsampling == 2 || subsampling == 444) {
            ssx = 0;
            ssy = 0;
        } else if (subsampling == 0 || subsampling == 1) {
            ssx = 1;
            ssy = 1;
        } else {
            return QWAV1_ERR_INVALID_ARGUMENT;
        }
    }
    is_709 = av1_color_matrix_709(matrix);
    pixels = (size_t)width * (size_t)height;
    cw = (width + (1 << ssx) - 1) >> ssx;
    ch = (height + (1 << ssy) - 1) >> ssy;
    memset(out_image, 0, sizeof(*out_image));
    y_plane = (uint16_t *)malloc(pixels * sizeof(uint16_t));
    u_plane = (uint16_t *)malloc((size_t)cw * (size_t)ch * sizeof(uint16_t));
    v_plane = (uint16_t *)malloc((size_t)cw * (size_t)ch * sizeof(uint16_t));
    if (!y_plane || !u_plane || !v_plane) {
        free(y_plane);
        free(u_plane);
        free(v_plane);
        return QWAV1_ERR_OUT_OF_MEMORY;
    }
    if (identity) {
        /* GBR planes: plane 0 = green, plane 1 = blue, plane 2 = red. */
        for (size_t i = 0; i < pixels; ++i) {
            const uint8_t *px = rgb + i * 3u;
            y_plane[i] = px[1];
            u_plane[i] = px[2];
            v_plane[i] = px[0];
        }
    } else {
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const uint8_t *px = rgb + ((size_t)y * (size_t)width + (size_t)x) * 3u;
                double yy, cb, cr;
                av1_color_rgb_pixel(px[0], px[1], px[2], is_709, full_range != 0,
                                    &yy, &cb, &cr);
                y_plane[(size_t)y * (size_t)width + (size_t)x] =
                    (uint16_t)av1_color_clip(av1_color_round(yy));
                if (!ssx && !ssy) {
                    u_plane[(size_t)y * (size_t)width + (size_t)x] =
                        (uint16_t)av1_color_clip(av1_color_round(cb));
                    v_plane[(size_t)y * (size_t)width + (size_t)x] =
                        (uint16_t)av1_color_clip(av1_color_round(cr));
                }
            }
        }
        if (ssx || ssy) {
            for (int by = 0; by < ch; ++by) {
                for (int bx = 0; bx < cw; ++bx) {
                    double cb_sum = 0.0;
                    double cr_sum = 0.0;
                    int count = 0;
                    for (int dy = 0; dy < (1 << ssy); ++dy) {
                        int sy = (by << ssy) + dy;
                        if (sy >= height) break;
                        for (int dx = 0; dx < (1 << ssx); ++dx) {
                            int sx = (bx << ssx) + dx;
                            const uint8_t *px;
                            double yy, cb, cr;
                            if (sx >= width) break;
                            px = rgb + ((size_t)sy * (size_t)width + (size_t)sx) * 3u;
                            av1_color_rgb_pixel(px[0], px[1], px[2], is_709,
                                                full_range != 0, &yy, &cb, &cr);
                            cb_sum += cb;
                            cr_sum += cr;
                            ++count;
                        }
                    }
                    if (count > 0) {
                        u_plane[(size_t)by * (size_t)cw + (size_t)bx] =
                            (uint16_t)av1_color_clip(
                                av1_color_round(cb_sum / count));
                        v_plane[(size_t)by * (size_t)cw + (size_t)bx] =
                            (uint16_t)av1_color_clip(
                                av1_color_round(cr_sum / count));
                    }
                }
            }
        }
    }
    out_image->width = width;
    out_image->height = height;
    out_image->bit_depth = 8;
    out_image->num_planes = 3;
    out_image->subsampling_x = ssx;
    out_image->subsampling_y = ssy;
    out_image->full_range = full_range != 0;
    out_image->matrix_coefficients = matrix;
    out_image->color_primaries = 1;
    out_image->transfer_characteristics = 13;
    out_image->planes[0] = y_plane;
    out_image->planes[1] = u_plane;
    out_image->planes[2] = v_plane;
    out_image->strides[0] = width;
    out_image->strides[1] = cw;
    out_image->strides[2] = cw;
    return QWAV1_OK;
}
