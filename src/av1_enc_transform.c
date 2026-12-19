/* Forward transforms for the AV1 encoder.
 *
 * The lossless 4x4 WHT is the exact inverse of the decoder's lifting
 * butterfly; the lossy DCT basis is derived from the decoder's own inverse
 * transform so quantisation and reconstruction agree.  Internal. */

#include "av1_enc_internal.h"

#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* Transforms                                                          */
/* ------------------------------------------------------------------ */

/* One pass of the 4-point reversible Walsh-Hadamard butterfly used by the
 * lossless inverse transform (av1_transform.c). */
static void enc_wht4_1d(const int32_t in[4], int32_t out[4])
{
    int32_t a = in[0];
    int32_t c = in[1];
    int32_t d = in[2];
    int32_t b = in[3];
    int32_t e;
    a += c;
    d -= b;
    e = (a - d) >> 1;
    b = e - b;
    c = e - c;
    a -= b;
    d += c;
    out[0] = a;
    out[1] = b;
    out[2] = c;
    out[3] = d;
}

/* Forward 4x4 WHT, the exact inverse of av1_iwht4x4_16_add in
 * av1_transform.c.  The decoder applies T to each column of C, stores the
 * result in tmp rows (tmp[i][r] = T(C[:,i])[r]), then applies T to each row
 * of tmp and writes it down the corresponding column of the residual.  The
 * forward pass reverses those two nonlinear lifting steps verbatim. */
void enc_fwht4x4(const int32_t r[16], int32_t c[16])
{
    int32_t tmp[16];
    for (int i = 0; i < 4; ++i) {
        int32_t v[4];
        int32_t o[4];
        for (int k = 0; k < 4; ++k) v[k] = r[k * 4 + i];
        enc_wht4_1d(v, o);
        for (int k = 0; k < 4; ++k) tmp[i * 4 + k] = o[k];
    }
    for (int i = 0; i < 4; ++i) {
        int32_t v[4];
        int32_t o[4];
        for (int k = 0; k < 4; ++k) v[k] = tmp[k * 4 + i];
        enc_wht4_1d(v, o);
        for (int k = 0; k < 4; ++k) c[k * 4 + i] = o[k];
    }
}

void enc_dct_basis_free(QwAv1Encoder *e)
{
    for (int t = 0; t < 2; ++t) {
        free(e->dct[t].basis);
        free(e->dct[t].norm);
        free(e->dct[t].scale);
        memset(&e->dct[t], 0, sizeof(e->dct[t]));
    }
    e->dct_ready = 0;
}

/* Builds the forward DCT basis from the decoder's own inverse transform so
 * that quantisation and reconstruction agree.  tx index 0 = 4x4, 1 = 8x8. */
int enc_prepare_dct_basis(QwAv1Encoder *e)
{
    static const int tx_sizes[2] = { TX_4X4, TX_8X8 };
    if (e->dct_ready) return 1;
    for (int t = 0; t < 2; ++t) {
        int tx_size = tx_sizes[t];
        int w = qwav1_tx_size_wide[tx_size];
        int h = qwav1_tx_size_high[tx_size];
        int n = w * h;
        QwAv1DctBasis *b = &e->dct[t];
        b->w = w;
        b->h = h;
        b->n = n;
        b->basis = (int32_t *)calloc((size_t)n * (size_t)n, sizeof(int32_t));
        b->norm = (int64_t *)calloc((size_t)n, sizeof(int64_t));
        b->scale = (int32_t *)calloc((size_t)n, sizeof(int32_t));
        if (!b->basis || !b->norm || !b->scale) {
            enc_dct_basis_free(e);
            return 0;
        }
        for (int k = 0; k < n; ++k) {
            int32_t coef[64];
            int32_t res[64];
            int32_t scale = 256;
            int64_t norm = 0;
            int32_t maxabs = 0;
            int ok = 0;
            for (int attempt = 0; attempt < 8 && !ok; ++attempt) {
                memset(coef, 0, sizeof(coef));
                memset(res, 0, sizeof(res));
                coef[k] = scale;
                qwav1_inverse_transform_2d_raw(coef, w, h, tx_size, DCT_DCT, 8,
                                               res);
                norm = 0;
                maxabs = 0;
                for (int p = 0; p < n; ++p) {
                    int32_t av = res[p] < 0 ? -res[p] : res[p];
                    if (av > maxabs) maxabs = av;
                    norm += (int64_t)res[p] * (int64_t)res[p];
                }
                if (maxabs > 0 && norm > 0) {
                    ok = 1;
                } else {
                    scale *= 4;
                }
            }
            if (!ok) {
                enc_dct_basis_free(e);
                return 0;
            }
            memcpy(b->basis + (size_t)k * (size_t)n, res,
                   (size_t)n * sizeof(int32_t));
            b->norm[k] = norm;
            b->scale[k] = scale;
        }
    }
    e->dct_ready = 1;
    return 1;
}

static int64_t enc_round_div(int64_t num, int64_t den)
{
    if (den <= 0) return 0;
    if (num >= 0) return (num + den / 2) / den;
    return -((-num + den / 2) / den);
}

/* Forward DCT: returns signed quantised levels (dequant units of dqv) in
 * out_q[0..n-1]. */
void enc_forward_dct(const QwAv1DctBasis *b, const int32_t *residual,
                            int32_t dc_q, int32_t ac_q, int32_t *out_q)
{
    int n = b->n;
    for (int k = 0; k < n; ++k) {
        const int32_t *basis = b->basis + (size_t)k * (size_t)n;
        int64_t dot = 0;
        int64_t coeff;
        int64_t dqv = k == 0 ? dc_q : ac_q;
        for (int p = 0; p < n; ++p)
            dot += (int64_t)residual[p] * (int64_t)basis[p];
        coeff = enc_round_div(dot * (int64_t)b->scale[k], b->norm[k]);
        out_q[k] = (int32_t)enc_round_div(coeff, dqv);
    }
}
