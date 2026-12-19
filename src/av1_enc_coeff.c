/* AV1 encoder coefficient syntax and contexts: EOB, base/BR magnitudes,
 * signs, Golomb remainders and the context derivation mirrored from the
 * decoder's residual reader.  Internal. */

#include "av1_enc_internal.h"

#include "av1_scan_tables.h"
#include "av1_tile_private.h"
#include "av1_txb_tables.h"

#include <string.h>

static int enc_clip3(int value)
{
    return value > 3 ? 3 : value;
}

static int enc_padded_index(int index, int bhl)
{
    return index + ((index >> bhl) << 2);
}

static int enc_tx_size_entropy_ctx(int tx_size)
{
    return (qwav1_txsize_sqr_map[tx_size] + qwav1_txsize_sqr_up_map[tx_size] + 1) >> 1;
}

/* Coefficient context helpers (same arithmetic as av1_residual.c). */
static int enc_nz_mag(const uint8_t *levels, int stride, int tx_class)
{
    const uint8_t *lvs = levels + stride;
    int mag = enc_clip3(lvs[0]);
    mag += enc_clip3(levels[1]);
    if (tx_class == 0) {
        mag += enc_clip3(lvs[1]);
        mag += enc_clip3(lvs[stride]);
        mag += enc_clip3(levels[2]);
    } else if (tx_class == 2) {
        mag += enc_clip3(levels[2]);
        mag += enc_clip3(levels[3]);
        mag += enc_clip3(levels[4]);
    } else {
        const uint8_t *lvs2 = lvs + stride;
        mag += enc_clip3(lvs2[0]);
        mag += enc_clip3(lvs2[stride]);
        mag += enc_clip3(lvs2[stride * 2]);
    }
    return mag;
}

static int enc_nz_map_ctx_from_stats(int stats, int coeff_idx, int bhl,
                                     int tx_size, int tx_class)
{
    int ctx;
    if ((tx_class | coeff_idx) == 0) return 0;
    ctx = (stats + 1) >> 1;
    ctx = QWAV1_MIN(ctx, 4);
    if (tx_class == 0)
        return ctx + qwav1_nz_map_ctx_offset[tx_size][coeff_idx];
    if (tx_class == 1) {
        int col = coeff_idx >> bhl;
        return ctx + qwav1_nz1d_offset[col];
    }
    {
        int col = coeff_idx >> bhl;
        int row = coeff_idx - (col << bhl);
        return ctx + qwav1_nz1d_offset[row];
    }
}

static int enc_lower_levels_ctx(const uint8_t *levels, int coeff_idx, int bhl,
                                int tx_size, int tx_class)
{
    const uint8_t *nb = levels + enc_padded_index(coeff_idx, bhl);
    int stride = (1 << bhl) + QWAV1_TX_PAD_HOR;
    int stats;
    if (tx_class == 0) {
        if (coeff_idx == 0) return 0;
        if ((nb[1] | nb[2] | nb[stride] | nb[stride + 1] | nb[2 * stride]) == 0)
            return qwav1_nz_map_ctx_offset[tx_size][coeff_idx];
    } else if (tx_class == 2) {
        if ((nb[stride] | nb[1] | nb[2] | nb[3] | nb[4]) == 0)
            return qwav1_nz1d_offset[coeff_idx & ((1 << bhl) - 1)];
    } else {
        if ((nb[stride] | nb[1] | nb[2 * stride] | nb[3 * stride] |
             nb[4 * stride]) == 0)
            return qwav1_nz1d_offset[coeff_idx >> bhl];
    }
    stats = enc_nz_mag(nb, stride, tx_class);
    return enc_nz_map_ctx_from_stats(stats, coeff_idx, bhl, tx_size, tx_class);
}

static int enc_lower_levels_ctx_2d(const uint8_t *levels, int coeff_idx,
                                   int bhl, int tx_size)
{
    int mag;
    int ctx;
    levels = levels + enc_padded_index(coeff_idx, bhl);
    mag = QWAV1_MIN(levels[(1 << bhl) + QWAV1_TX_PAD_HOR], 3);
    mag += QWAV1_MIN(levels[1], 3);
    mag += QWAV1_MIN(levels[(1 << bhl) + QWAV1_TX_PAD_HOR + 1], 3);
    mag += QWAV1_MIN(levels[(2 << bhl) + 8], 3);
    mag += QWAV1_MIN(levels[2], 3);
    ctx = QWAV1_MIN((mag + 1) >> 1, 4);
    return ctx + qwav1_nz_map_ctx_offset[tx_size][coeff_idx];
}

static int enc_br_ctx(const uint8_t *levels, int c, int bhl, int tx_class)
{
    int stride = (1 << bhl) + QWAV1_TX_PAD_HOR;
    int col = c >> bhl;
    const uint8_t *lv = levels + c + (col << 2);
    const uint8_t *lvs = lv + stride;
    int mag = lv[1] + lvs[0];
    if (tx_class == 0) {
        int row = c & (stride - (QWAV1_TX_PAD_HOR + 1));
        mag += lvs[1];
        mag = QWAV1_MIN((mag + 1) >> 1, 6);
        if (c == 0) return mag;
        if ((row | col) < 2) return mag + 7;
    } else if (tx_class == 1) {
        mag += lvs[stride];
        mag = QWAV1_MIN((mag + 1) >> 1, 6);
        if (c == 0) return mag;
        if (col == 0) return mag + 7;
    } else {
        int row = c & (stride - (QWAV1_TX_PAD_HOR + 1));
        mag += lv[2];
        mag = QWAV1_MIN((mag + 1) >> 1, 6);
        if (c == 0) return mag;
        if (row == 0) return mag + 7;
    }
    return mag + 14;
}

static int enc_br_ctx_2d(const uint8_t *levels, int c, int bhl)
{
    int col = c >> bhl;
    int row = c - (col << bhl);
    int stride = (1 << bhl) + QWAV1_TX_PAD_HOR;
    const uint8_t *lv = levels + c + (col << 2);
    const uint8_t *lvs = lv + stride;
    int mag = lv[1] + lvs[0] + lvs[1];
    mag = QWAV1_MIN((mag + 1) >> 1, 6);
    if ((row | col) < 2) return mag + 7;
    return mag + 14;
}

static int enc_br_ctx_eob(int c, int bhl, int tx_class)
{
    int col;
    int row;
    if (c == 0) return 0;
    col = c >> bhl;
    row = c & ((1 << bhl) - 1);
    if ((tx_class == 0 && ((row | col) < 2)) ||
        (tx_class == 1 && col == 0) || (tx_class == 2 && row == 0))
        return 7;
    return 14;
}

static int enc_entropy_context(int tx_size, const uint8_t *above,
                               const uint8_t *left)
{
    int above_ec = 0;
    int left_ec = 0;
    int w = qwav1_tx_size_wide_unit[tx_size];
    int h = qwav1_tx_size_high_unit[tx_size];
    for (int index = 0; index < w; ++index)
        above_ec |= above[index] != 0;
    for (int index = 0; index < h; ++index)
        left_ec |= left[index] != 0;
    return above_ec + left_ec;
}

typedef struct QwAv1EncTxbCtx {
    int txb_skip_ctx;
    int dc_sign_ctx;
} QwAv1EncTxbCtx;

static void enc_get_txb_context(int plane_bsize, int tx_size, int plane,
                                const uint8_t *above, const uint8_t *left,
                                QwAv1EncTxbCtx *ctx)
{
    int w = qwav1_tx_size_wide_unit[tx_size];
    int h = qwav1_tx_size_high_unit[tx_size];
    int dc_sign = 0;
    for (int index = 0; index < w; ++index) {
        int sign = above[index] >> QWAV1_COEFF_CONTEXT_BITS;
        dc_sign += sign == 1 ? -1 : (sign == 2 ? 1 : 0);
    }
    for (int index = 0; index < h; ++index) {
        int sign = left[index] >> QWAV1_COEFF_CONTEXT_BITS;
        dc_sign += sign == 1 ? -1 : (sign == 2 ? 1 : 0);
    }
    ctx->dc_sign_ctx = qwav1_kdc_sign[dc_sign + 2 * 16];
    if (plane == 0) {
        if (plane_bsize == qwav1_txsize_to_bsize[tx_size]) {
            ctx->txb_skip_ctx = 0;
        } else {
            int top = 0;
            int lft = 0;
            for (int index = 0; index < w; ++index) top |= above[index];
            for (int index = 0; index < h; ++index) lft |= left[index];
            top = QWAV1_MIN(top & QWAV1_COEFF_CONTEXT_MASK, 4);
            lft = QWAV1_MIN(lft & QWAV1_COEFF_CONTEXT_MASK, 4);
            ctx->txb_skip_ctx = qwav1_kskip[top][lft];
        }
    } else {
        int base = enc_entropy_context(tx_size, above, left);
        int offset = qwav1_num_pels_log2_lookup[plane_bsize] >
                             qwav1_num_pels_log2_lookup[qwav1_txsize_to_bsize[tx_size]]
                         ? 10
                         : 7;
        ctx->txb_skip_ctx = base + offset;
    }
}

/* ------------------------------------------------------------------ */
/* Coefficient coding                                                  */
/* ------------------------------------------------------------------ */

static void enc_coeff_br(QwAv1RangeEncoder *e, const uint16_t *cdf,
                         int32_t level)
{
    int32_t rem = level - 3;
    for (int idx = 0; idx < QWAV1_COEFF_BASE_RANGE; idx += 3) {
        int k = rem >= 3 ? 3 : (int)rem;
        renc_symbol(e, cdf, 4, k);
        rem -= k;
        if (k < 3) break;
    }
}

static void enc_write_golomb(QwAv1RangeEncoder *e, uint32_t value)
{
    renc_golomb(e, value);
}

/* Encodes one transform block's coefficients.  Returns the cul_level that
 * the decoder will derive (for entropy-context updates). */
int enc_coeffs_txb(QwAv1Encoder *e, int plane, int tx_size,
                          int plane_bsize, int abs_col, int abs_row,
                          const int32_t *q_signed)
{
    QwAv1CdfContext *cdf = &e->cdf;
    int q_ctx = e->st.q_ctx;
    int txs_ctx = enc_tx_size_entropy_ctx(tx_size);
    int plane_type = plane == 0 ? PLANE_TYPE_Y : PLANE_TYPE_UV;
    int bhl = qwav1_txb_bhl_tab[tx_size];
    int width = qwav1_txb_wide_tab[tx_size];
    int height = qwav1_txb_high_tab[tx_size];
    int n = width * height;
    int tx_class = 0; /* DCT_DCT (and the lossless WHT path) */
    uint8_t levels_buf[QWAV1_TX_PAD_2D];
    uint8_t *levels = levels_buf;
    const int16_t *scan = qwav1_scan_orders[tx_size][DCT_DCT].scan;
    QwAv1EncTxbCtx txb_ctx;
    int32_t mag[64];
    int32_t eob = 0;
    int cul_level = 0;
    int dc_sign_value = 0;

    memset(levels_buf, 0, sizeof(levels_buf));
    memset(mag, 0, sizeof(mag));
    for (int c = 0; c < n; ++c) {
        int pos = scan[c];
        if (q_signed[pos] != 0) eob = c + 1;
    }
    for (int pos = 0; pos < n; ++pos) {
        int32_t v = q_signed[pos];
        mag[pos] = v < 0 ? -v : v;
    }
    enc_get_txb_context(plane_bsize, tx_size, plane,
                        e->above_entropy[plane] + abs_col,
                        e->left_entropy[plane] + abs_row, &txb_ctx);
    if (eob == 0) {
renc_symbol(&e->renc, cdf->txb_skip_cdf[q_ctx][txs_ctx][txb_ctx.txb_skip_ctx],
                    2, 1);
        return 0;
    }
renc_symbol(&e->renc, cdf->txb_skip_cdf[q_ctx][txs_ctx][txb_ctx.txb_skip_ctx],
                2, 0);

    /* Transform type for luma (DCT_DCT is symbol 1 in ext tx set 3 with
     * reduced_tx_set_used == 0 for TX_4X4/TX_8X8; no symbol at qindex 0). */
    if (plane == 0 && e->qindex != 0) {
        int square = qwav1_txsize_sqr_map[tx_size];
        renc_symbol(&e->renc, cdf->intra_ext_tx_cdf[1][square][DC_PRED], 7, 1);
    }

    /* EOB. */
    {
        int eob_multi_size = qwav1_txsize_log2_minus4[tx_size];
        int eob_multi_ctx = tx_class == 0 ? 0 : 1;
        const uint16_t *ecdf;
        int nsyms;
        int eob_pt = 0;
        int offset_bits;
        int eob_extra = 0;
        if (eob_multi_size == 0) {
            ecdf = &cdf->eob_multi16_cdf[q_ctx][plane_type][eob_multi_ctx][0];
            nsyms = 5;
        } else if (eob_multi_size == 1) {
            ecdf = &cdf->eob_multi32_cdf[q_ctx][plane_type][eob_multi_ctx][0];
            nsyms = 6;
        } else if (eob_multi_size == 2) {
            ecdf = &cdf->eob_multi64_cdf[q_ctx][plane_type][eob_multi_ctx][0];
            nsyms = 7;
        } else if (eob_multi_size == 3) {
            ecdf = &cdf->eob_multi128_cdf[q_ctx][plane_type][eob_multi_ctx][0];
            nsyms = 8;
        } else if (eob_multi_size == 4) {
            ecdf = &cdf->eob_multi256_cdf[q_ctx][plane_type][eob_multi_ctx][0];
            nsyms = 9;
        } else if (eob_multi_size == 5) {
            ecdf = &cdf->eob_multi512_cdf[q_ctx][plane_type][eob_multi_ctx][0];
            nsyms = 10;
        } else {
            ecdf = &cdf->eob_multi1024_cdf[q_ctx][plane_type][eob_multi_ctx][0];
            nsyms = 11;
        }
        for (int pt = 1; pt <= 11; ++pt) {
            if (eob >= qwav1_eob_group_start[pt] &&
                (pt == 11 || eob < qwav1_eob_group_start[pt + 1])) {
                eob_pt = pt;
                break;
            }
        }
        if (eob_pt < 1 || eob_pt > nsyms) {
            e->error = 1;
            return 0;
        }
        renc_symbol(&e->renc, ecdf, nsyms, eob_pt - 1);
        offset_bits = qwav1_eob_offset_bits[eob_pt];
        if (offset_bits > 0) {
            int eob_ctx = eob_pt - 3;
            int bit;
            eob_extra = eob - qwav1_eob_group_start[eob_pt];
            bit = (eob_extra >> (offset_bits - 1)) & 1;
            renc_symbol(&e->renc,
                        &cdf->eob_extra_cdf[q_ctx][txs_ctx][plane_type][eob_ctx][0],
                        2, bit);
            for (int index = 1; index < offset_bits; ++index) {
                bit = (eob_extra >> (offset_bits - 1 - index)) & 1;
                renc_bit(&e->renc, bit);
            }
        }
    }

    /* EOB coefficient. */
    {
        int c = eob - 1;
        int pos = scan[c];
        int coeff_ctx;
        int level = mag[pos];
        /* coeff_base_eob_cdf has three symbols: level 1, level 2, level >= 3
         * (the decoder adds one to the decoded symbol). */
        int base = level >= 3 ? 2 : level - 1;
        if (c == 0) coeff_ctx = 0;
        else if (c <= ((width << bhl) >> 3)) coeff_ctx = 1;
        else if (c <= ((width << bhl) >> 2)) coeff_ctx = 2;
        else coeff_ctx = 3;
        renc_symbol(&e->renc,
                    &cdf->coeff_base_eob_cdf[q_ctx][txs_ctx][plane_type][coeff_ctx][0],
                    3, base);
        if (level >= 3) {
            int br_ctx = enc_br_ctx_eob(pos, bhl, tx_class);
            enc_coeff_br(&e->renc,
                         &cdf->coeff_br_cdf[q_ctx][QWAV1_MIN(txs_ctx, TX_32X32)]
                                            [plane_type][br_ctx][0],
                         level);
        }
        /* The decoder stores min(level, 15) in its context array: base+br
         * saturates at 15 and Golomb remainders are added only in the sign
         * pass.  Mirror that so later coefficient contexts match. */
        levels[enc_padded_index(pos, bhl)] =
            (uint8_t)(level > QWAV1_MAX_BASE_BR_RANGE ? QWAV1_MAX_BASE_BR_RANGE
                                                      : level);
    }

    if (eob > 1) {
        for (int c = eob - 2; c >= 1; --c) {
            int pos = scan[c];
            int coeff_ctx = tx_class == 0
                ? enc_lower_levels_ctx_2d(levels, pos, bhl, tx_size)
                : enc_lower_levels_ctx(levels, pos, bhl, tx_size, tx_class);
            int level = mag[pos];
            int base = level >= 3 ? 3 : level;
            renc_symbol(&e->renc,
                        &cdf->coeff_base_cdf[q_ctx][txs_ctx][plane_type][coeff_ctx][0],
                        4, base);
            if (base == 3) {
                int br_ctx = tx_class == 0
                    ? enc_br_ctx_2d(levels, pos, bhl)
                    : enc_br_ctx(levels, pos, bhl, tx_class);
                enc_coeff_br(&e->renc,
                             &cdf->coeff_br_cdf[q_ctx][QWAV1_MIN(txs_ctx, TX_32X32)]
                                                [plane_type][br_ctx][0],
                             level);
            }
            levels[enc_padded_index(pos, bhl)] =
                (uint8_t)(level > QWAV1_MAX_BASE_BR_RANGE
                              ? QWAV1_MAX_BASE_BR_RANGE
                              : level);
        }
        {
            int pos = scan[0];
            int coeff_ctx = enc_lower_levels_ctx(levels, pos, bhl, tx_size,
                                                 tx_class);
            int level = mag[pos];
            int base = level >= 3 ? 3 : level;
            renc_symbol(&e->renc,
                        &cdf->coeff_base_cdf[q_ctx][txs_ctx][plane_type][coeff_ctx][0],
                        4, base);
            if (base == 3) {
                int br_ctx = enc_br_ctx(levels, pos, bhl, tx_class);
                enc_coeff_br(&e->renc,
                             &cdf->coeff_br_cdf[q_ctx][QWAV1_MIN(txs_ctx, TX_32X32)]
                                                [plane_type][br_ctx][0],
                             level);
            }
            levels[enc_padded_index(pos, bhl)] =
                (uint8_t)(level > QWAV1_MAX_BASE_BR_RANGE
                              ? QWAV1_MAX_BASE_BR_RANGE
                              : level);
        }
    }

    /* Signs and Golomb remainders. */
    for (int c = 0; c < eob; ++c) {
        int pos = scan[c];
        int level = mag[pos];
        int sign;
        if (level == 0) continue;
        sign = q_signed[pos] < 0 ? 1 : 0;
        if (c == 0) {
            renc_symbol(&e->renc,
                        &cdf->dc_sign_cdf[q_ctx][plane_type][txb_ctx.dc_sign_ctx][0],
                        2, sign);
            dc_sign_value = sign ? -level : level;
        } else {
            renc_bit(&e->renc, sign);
        }
        if (level >= QWAV1_MAX_BASE_BR_RANGE)
            enc_write_golomb(&e->renc, (uint32_t)(level - QWAV1_MAX_BASE_BR_RANGE));
        cul_level += level;
    }
    cul_level = QWAV1_MIN(QWAV1_COEFF_CONTEXT_MASK, cul_level);
    cul_level += ((dc_sign_value < 0) + ((dc_sign_value > 0) << 1))
                 << QWAV1_COEFF_CONTEXT_BITS;
    return cul_level;
}
