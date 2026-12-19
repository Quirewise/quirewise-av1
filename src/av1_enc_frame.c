/* AV1 encoder frame/partition layer: partition tree, block syntax (skip,
 * modes, transform traversal), DC prediction, transform/quantisation and
 * reconstruction.  Internal. */

#include "av1_enc_internal.h"

#include "av1_scan_tables.h"
#include "av1_tile_private.h"
#include "av1_txb_tables.h"

#include <stdlib.h>
#include <string.h>

typedef struct QwAv1TxRec {
    int plane;
    int x;
    int y;
    int tx_size;
    int plane_bsize;
    int abs_col;
    int abs_row;
    int eob;
    int32_t q[64]; /* signed quantised levels by position */
} QwAv1TxRec;

/* ------------------------------------------------------------------ */
/* Parser-side syntax helpers (mirrored from av1_tile.c / residual.c)  */
/* ------------------------------------------------------------------ */

static const struct {
    int above;
    int left;
} enc_partition_lookup[QWAV1_BLOCK_SIZES_ALL] = {
    { 31, 31 }, { 31, 30 }, { 30, 31 }, { 30, 30 }, { 30, 28 }, { 28, 30 },
    { 28, 28 }, { 28, 24 }, { 24, 28 }, { 24, 24 }, { 24, 16 }, { 16, 24 },
    { 16, 16 }, { 16, 0 },  { 0, 16 },  { 0, 0 },   { 31, 28 }, { 28, 31 },
    { 30, 24 }, { 24, 30 }, { 28, 16 }, { 16, 28 }
};

static int enc_partition_subsize(int bsize, int partition)
{
    int index;
    switch (bsize) {
    case BLOCK_4X4: index = 0; break;
    case BLOCK_8X8: index = 1; break;
    case BLOCK_16X16: index = 2; break;
    case BLOCK_32X32: index = 3; break;
    case BLOCK_64X64: index = 4; break;
    case BLOCK_128X128: index = 5; break;
    default: return BLOCK_INVALID;
    }
    return qwav1_subsize_lookup[partition][index];
}

static int enc_partition_cdf_length(int bsize)
{
    if (bsize <= BLOCK_8X8) return PARTITION_TYPES;
    if (bsize == BLOCK_128X128) return EXT_PARTITION_TYPES - 2;
    return EXT_PARTITION_TYPES;
}

static uint16_t enc_cdf_element_prob(const uint16_t *cdf, size_t element)
{
    return (uint16_t)((element > 0 ? cdf[element - 1] : 32768u) - cdf[element]);
}

static void enc_gather_horz(uint16_t out[3], const uint16_t *in, int bsize)
{
    uint32_t value = 32768u;
    value -= enc_cdf_element_prob(in, PARTITION_HORZ);
    value -= enc_cdf_element_prob(in, PARTITION_SPLIT);
    value -= enc_cdf_element_prob(in, PARTITION_HORZ_A);
    value -= enc_cdf_element_prob(in, PARTITION_HORZ_B);
    value -= enc_cdf_element_prob(in, PARTITION_VERT_A);
    if (bsize != BLOCK_128X128)
        value -= enc_cdf_element_prob(in, PARTITION_HORZ_4);
    out[0] = (uint16_t)(32768u - value);
    out[1] = 0;
    out[2] = 0;
}

static void enc_gather_vert(uint16_t out[3], const uint16_t *in, int bsize)
{
    uint32_t value = 32768u;
    value -= enc_cdf_element_prob(in, PARTITION_VERT);
    value -= enc_cdf_element_prob(in, PARTITION_SPLIT);
    value -= enc_cdf_element_prob(in, PARTITION_HORZ_A);
    value -= enc_cdf_element_prob(in, PARTITION_VERT_A);
    value -= enc_cdf_element_prob(in, PARTITION_VERT_B);
    if (bsize != BLOCK_128X128)
        value -= enc_cdf_element_prob(in, PARTITION_VERT_4);
    out[0] = (uint16_t)(32768u - value);
    out[1] = 0;
    out[2] = 0;
}


static QwAv1EncBlockInfo *enc_block_at(QwAv1Encoder *e, int row, int col)
{
    return &e->mi[(size_t)row * (size_t)e->mi_stride + (size_t)col];
}

static void enc_set_entropy_contexts(QwAv1Encoder *e, int plane, int tx_size,
                                     int cul_level, int col, int row)
{
    int w = qwav1_tx_size_wide_unit[tx_size];
    int h = qwav1_tx_size_high_unit[tx_size];
    for (int index = 0; index < w; ++index)
        e->above_entropy[plane][col + index] = (uint8_t)cul_level;
    for (int index = 0; index < h; ++index)
        e->left_entropy[plane][row + index] = (uint8_t)cul_level;
}

static void enc_reset_entropy_context(QwAv1Encoder *e, int row, int col,
                                      int bsize, int is_chroma_ref)
{
    for (int plane = 0; plane < e->num_planes; ++plane) {
        int ssx = plane ? e->ssx : 0;
        int ssy = plane ? e->ssy : 0;
        int plane_bsize;
        int w;
        int h;
        int plane_col;
        int plane_row;
        if (plane && !is_chroma_ref) break;
        plane_bsize = qwav1_get_plane_block_size(bsize, ssx, ssy);
        if (plane_bsize == BLOCK_INVALID) continue;
        w = qwav1_mi_size_wide[plane_bsize];
        h = qwav1_mi_size_high[plane_bsize];
        plane_col = col >> ssx;
        plane_row = row >> ssy;
        for (int index = 0; index < w; ++index)
            e->above_entropy[plane][plane_col + index] = 0;
        for (int index = 0; index < h; ++index)
            e->left_entropy[plane][plane_row + index] = 0;
    }
}

static void enc_set_partition_context(QwAv1Encoder *e, int row, int col,
                                      int bsize, int subsize)
{
    int bw = qwav1_mi_size_wide[bsize];
    int bh = qwav1_mi_size_high[bsize];
    memset(e->above_partition + col, enc_partition_lookup[subsize].above,
           (size_t)bw);
    memset(e->left_partition + (row & QWAV1_MAX_MIB_MASK),
           enc_partition_lookup[subsize].left, (size_t)bh);
}

static void enc_update_partition_context(QwAv1Encoder *e, int row, int col,
                                         int subsize, int bsize, int partition)
{
    int hbs;
    int bsize2;
    if (bsize < BLOCK_8X8) return;
    hbs = qwav1_mi_size_wide[bsize] / 2;
    bsize2 = enc_partition_subsize(bsize, PARTITION_SPLIT);
    switch (partition) {
    case PARTITION_SPLIT:
        if (bsize != BLOCK_8X8) break;
        /* fall through */
    case PARTITION_NONE:
    case PARTITION_HORZ:
    case PARTITION_VERT:
    case PARTITION_HORZ_4:
    case PARTITION_VERT_4:
        enc_set_partition_context(e, row, col, bsize, subsize);
        break;
    case PARTITION_HORZ_A:
        enc_set_partition_context(e, row, col, subsize, bsize2);
        enc_set_partition_context(e, row + hbs, col, subsize, subsize);
        break;
    case PARTITION_HORZ_B:
        enc_set_partition_context(e, row, col, subsize, subsize);
        enc_set_partition_context(e, row + hbs, col, subsize, bsize2);
        break;
    case PARTITION_VERT_A:
        enc_set_partition_context(e, row, col, subsize, bsize2);
        enc_set_partition_context(e, row, col + hbs, subsize, subsize);
        break;
    case PARTITION_VERT_B:
        enc_set_partition_context(e, row, col, subsize, subsize);
        enc_set_partition_context(e, row, col + hbs, subsize, bsize2);
        break;
    default:
        break;
    }
}

static int enc_partition_context(const QwAv1Encoder *e, int row, int col,
                                 int bsize)
{
    int bsl = qwav1_mi_size_wide_log2[bsize] - 1;
    int above = (e->above_partition[col] >> bsl) & 1;
    int left = (e->left_partition[row & QWAV1_MAX_MIB_MASK] >> bsl) & 1;
    return left * 2 + above + bsl * QWAV1_PARTITION_PLOFFSET;
}

/* ------------------------------------------------------------------ */
/* Block encoding                                                      */
/* ------------------------------------------------------------------ */

static int enc_plane_tx_size(const QwAv1Encoder *e, int plane, int bsize,
                             int plane_bsize)
{
    int tx_size;
    if (e->lossless) return TX_4X4;
    if (plane == 0) {
        tx_size = bsize == BLOCK_4X4 ? TX_4X4 : TX_8X8;
    } else {
        tx_size = plane_bsize == BLOCK_4X4 ? TX_4X4 : TX_8X8;
    }
    return tx_size;
}

static void enc_store_block(QwAv1Encoder *e, int row, int col, int bsize,
                            int skip, int mode, int uv_mode)
{
    int bw = qwav1_mi_size_wide[bsize];
    int bh = qwav1_mi_size_high[bsize];
    for (int y = 0; y < bh && row + y < e->mi_rows; ++y) {
        for (int x = 0; x < bw && col + x < e->mi_cols; ++x) {
            QwAv1EncBlockInfo *info = enc_block_at(e, row + y, col + x);
            info->coded = 1;
            info->skip = (uint8_t)skip;
            info->mode = (uint8_t)mode;
            info->uv_mode = (uint8_t)uv_mode;
            info->bsize = (uint8_t)bsize;
        }
    }
}

static int enc_block(QwAv1Encoder *e, int row, int col, int bsize)
{
    QwAv1EncBlockInfo *above = row > 0 ? enc_block_at(e, row - 1, col) : NULL;
    QwAv1EncBlockInfo *left = col > 0 ? enc_block_at(e, row, col - 1) : NULL;
    int is_chroma_ref = qwav1_is_chroma_reference(row, col, bsize, e->ssx,
                                                  e->ssy);
    QwAv1TxRec recs[QWAV1_ENC_MAX_TX_PER_BLOCK];
    int nrec = 0;
    int skip = 1;
    int max_blocks_wide = qwav1_mi_size_wide[bsize];
    int max_blocks_high = qwav1_mi_size_high[bsize];
    int unit_row;
    int unit_col;
    int i;

/* ---- Phase 1: predict, transform, quantise, reconstruct ---- */
    for (unit_row = 0; unit_row < max_blocks_high; unit_row += 16) {
        for (unit_col = 0; unit_col < max_blocks_wide; unit_col += 16) {
            int unit_height = QWAV1_MIN(unit_row + 16, max_blocks_high);
            int unit_width = QWAV1_MIN(unit_col + 16, max_blocks_wide);
            for (int plane = 0; plane < e->num_planes; ++plane) {
                int ssx = plane ? e->ssx : 0;
                int ssy = plane ? e->ssy : 0;
                int tx_size;
                int txw;
                int txh;
                int plane_unit_height;
                int plane_unit_width;
                int plane_bsize;
                QwAv1Plane *pp;
                if (plane && !is_chroma_ref) break;
                plane_bsize = qwav1_get_plane_block_size(bsize, ssx, ssy);
                tx_size = enc_plane_tx_size(e, plane, bsize, plane_bsize);
                txw = qwav1_tx_size_wide_unit[tx_size];
                txh = qwav1_tx_size_high_unit[tx_size];
                plane_unit_height = (unit_height + (1 << ssy) - 1) >> ssy;
                plane_unit_width = (unit_width + (1 << ssx) - 1) >> ssx;
                pp = &e->st.image.planes[plane];
                for (int blk_row = unit_row >> ssy; blk_row < plane_unit_height;
                     blk_row += txh) {
                    for (int blk_col = unit_col >> ssx;
                         blk_col < plane_unit_width; blk_col += txw) {
                        int abs_row = (row >> ssy) + blk_row;
                        int abs_col = (col >> ssx) + blk_col;
                        int x;
                        int y;
                        int w;
                        int h;
                        int32_t residual[64];
                        int32_t q[64];
                        int eob = 0;
                        QwAv1TxRec *rec;
                        if (abs_col >= e->mi_cols || abs_row >= e->mi_rows)
                            continue;
                        if (nrec >= QWAV1_ENC_MAX_TX_PER_BLOCK) {
                            e->error = 1;
                            return 0;
                        }
                        x = abs_col * 4;
                        y = abs_row * 4;
                        w = qwav1_tx_size_wide[tx_size];
                        h = qwav1_tx_size_high[tx_size];
                        /* DC prediction writes the prediction into the
                         * reconstruction planes. */
                        qwav1_predict_intra_block(&e->st, plane, x, y, w, h,
                                                  DC_PRED, 0, 0, 0, 0, -1, 0,
                                                  0, 0);
                        memset(residual, 0, sizeof(residual));
                        for (int ry = 0; ry < h; ++ry) {
                            for (int rx = 0; rx < w; ++rx) {
                                int gy = y + ry;
                                int gx = x + rx;
                                int target;
                                if (gy >= pp->height || gx >= pp->width) {
                                    /* Outside the visible frame: treat the
                                     * prediction as the target so the
                                     * residual is zero. */
                                    residual[ry * w + rx] = 0;
                                    continue;
                                }
                                target = (int)(e->src->planes[plane]
                                                   [(size_t)gy *
                                                        (size_t)e->src->strides[plane] +
                                                    (size_t)gx]);
                                residual[ry * w + rx] =
                                    target -
                                    (int)pp->data[(size_t)gy * pp->stride + gx];
                            }
                        }
                        memset(q, 0, sizeof(q));
                        if (e->lossless) {
                            int32_t c[16];
                            enc_fwht4x4(residual, c);
                            memcpy(q, c, sizeof(c));
                        } else {
                            int bd_index = 0;
                            int32_t dc_q = qwav1_dc_qlookup[bd_index][e->qindex];
                            int32_t ac_q = qwav1_ac_qlookup[bd_index][e->qindex];
                            enc_forward_dct(&e->dct[tx_size == TX_4X4 ? 0 : 1],
                                            residual, dc_q, ac_q, q);
                        }
                        rec = &recs[nrec];
                        memset(rec, 0, sizeof(*rec));
                        rec->plane = plane;
                        rec->x = x;
                        rec->y = y;
                        rec->tx_size = tx_size;
                        rec->plane_bsize = plane_bsize;
                        rec->abs_col = abs_col;
                        rec->abs_row = abs_row;
                        for (int c = 0; c < w * h; ++c) {
                            int pos = c;
                            rec->q[pos] = q[pos];
                        }
                        {
                            const int16_t *scan =
                                qwav1_scan_orders[tx_size][DCT_DCT].scan;
                            for (int c = 0; c < w * h; ++c) {
                                if (q[scan[c]] != 0) eob = c + 1;
                            }
                        }
                        rec->eob = eob;
                        if (eob > 0 || !e->lossless) {
                            int32_t dqv_dc = e->lossless ? 4
                                : qwav1_dc_qlookup[0][e->qindex];
                            int32_t dqv_ac = e->lossless ? 4
                                : qwav1_ac_qlookup[0][e->qindex];
                            if (eob > 0) {
                                const int16_t *scan =
                                    qwav1_scan_orders[tx_size][DCT_DCT].scan;
                                memset(e->st.coeffs, 0, sizeof(e->st.coeffs));
                                for (int c = 0; c < eob; ++c) {
                                    int pos = scan[c];
                                    int32_t mag =
                                        q[pos] < 0 ? -q[pos] : q[pos];
                                    if (!mag) continue;
                                    {
                                        int32_t dqv = c == 0 ? dqv_dc : dqv_ac;
                                        int32_t dq = mag * dqv;
                                        e->st.coeffs[pos] = q[pos] < 0 ? -dq : dq;
                                    }
                                }
                                e->st.eob = eob;
                                e->st.tx_type = DCT_DCT;
                                qwav1_inverse_transform_add(&e->st, plane, x, y,
                                                            tx_size, DCT_DCT);
                            }
                            if (!e->lossless) {
                                e->st.seg_lossless[0] = 0;
                            }
                        }
                        if (eob > 0) skip = 0;
                        ++nrec;
                    }
                }
            }
        }
    }
    if (e->error) return 0;

    /* ---- Phase 2: write block syntax in decoder order ---- */
    {
        int above_ctx = above ? qwav1_intra_mode_context[above->mode]
                              : qwav1_intra_mode_context[DC_PRED];
        int left_ctx = left ? qwav1_intra_mode_context[left->mode]
                            : qwav1_intra_mode_context[DC_PRED];
        int skip_ctx = (above && above->skip) + (left && left->skip);
renc_symbol(&e->renc, e->cdf.skip_txfm_cdf[skip_ctx], 2, skip);
renc_symbol(&e->renc, e->cdf.kf_y_mode_cdf[above_ctx][left_ctx],
                    INTRA_MODES, DC_PRED);
if (!is_chroma_ref) {
            /* no chroma mode syntax */
        } else {
            int cfl_allowed;
            int chroma_plane_bsize =
                qwav1_get_plane_block_size(bsize, e->ssx, e->ssy);
            if (e->lossless) {
                cfl_allowed = chroma_plane_bsize == BLOCK_4X4;
            } else {
                cfl_allowed = qwav1_block_size_wide[bsize] <= 32 &&
                              qwav1_block_size_high[bsize] <= 32;
            }
renc_symbol(&e->renc, e->cdf.uv_mode_cdf[cfl_allowed][DC_PRED],
                        UV_INTRA_MODES - !cfl_allowed, UV_DC_PRED);
}
        enc_store_block(e, row, col, bsize, skip, DC_PRED, UV_DC_PRED);
        if (skip) {
            enc_reset_entropy_context(e, row, col, bsize, is_chroma_ref);
        } else {
            for (i = 0; i < nrec; ++i) {
                QwAv1TxRec *rec = &recs[i];
                int cul = enc_coeffs_txb(e, rec->plane, rec->tx_size,
                                         rec->plane_bsize, rec->abs_col,
                                         rec->abs_row, rec->q);
                enc_set_entropy_contexts(e, rec->plane, rec->tx_size, cul,
                                         rec->abs_col, rec->abs_row);
                if (e->renc.error) {
                    e->error = 1;
                    return 0;
                }
            }
        }
        if (e->renc.error) {
            e->error = 1;
            return 0;
        }
    }
    return 1;
}

int enc_partition(QwAv1Encoder *e, int row, int col, int bsize)
{
    int num4x4;
    int half;
    int has_rows;
    int has_cols;
    int partition;
    int subsize;
    int split_size;

    if (row >= e->mi_rows || col >= e->mi_cols) return 1;
    num4x4 = qwav1_mi_size_wide[bsize];
    half = num4x4 >> 1;
    has_rows = (row + half) < e->mi_rows;
    has_cols = (col + half) < e->mi_cols;
    if (bsize < BLOCK_8X8) {
        partition = PARTITION_NONE;
    } else if (has_rows && has_cols) {
        int ctx = enc_partition_context(e, row, col, bsize);
        if (bsize > BLOCK_8X8) {
            partition = PARTITION_SPLIT;
            renc_symbol(&e->renc, e->cdf.partition_cdf[ctx],
                        enc_partition_cdf_length(bsize), partition);
        } else {
            partition = PARTITION_NONE;
            renc_symbol(&e->renc, e->cdf.partition_cdf[ctx],
                        enc_partition_cdf_length(bsize), partition);
        }
    } else if (has_cols) {
        uint16_t cdf[3];
        enc_gather_vert(cdf, e->cdf.partition_cdf[enc_partition_context(e, row, col, bsize)],
                        bsize);
        partition = PARTITION_SPLIT;
        /* allow_update_cdf is disabled during this 2-symbol read; with
         * disable_cdf_update=1 the CDF tables never adapt anyway. */
        renc_symbol(&e->renc, cdf, 2, 1);
    } else if (has_rows) {
        uint16_t cdf[3];
        enc_gather_horz(cdf, e->cdf.partition_cdf[enc_partition_context(e, row, col, bsize)],
                        bsize);
        partition = PARTITION_SPLIT;
        renc_symbol(&e->renc, cdf, 2, 1);
    } else {
        partition = PARTITION_SPLIT;
    }
    subsize = enc_partition_subsize(bsize, partition);
    split_size = enc_partition_subsize(bsize, PARTITION_SPLIT);
    if (subsize == BLOCK_INVALID || e->renc.error) {
        e->error = 1;
        return 0;
    }
    switch (partition) {
    case PARTITION_NONE:
        if (!enc_block(e, row, col, subsize)) return 0;
        break;
    case PARTITION_SPLIT:
        if (!enc_partition(e, row, col, subsize) ||
            !enc_partition(e, row, col + half, subsize) ||
            !enc_partition(e, row + half, col, subsize) ||
            !enc_partition(e, row + half, col + half, subsize))
            return 0;
        break;
    case PARTITION_HORZ:
        if (!enc_block(e, row, col, subsize)) return 0;
        if (has_rows && !enc_block(e, row + half, col, subsize)) return 0;
        break;
    case PARTITION_VERT:
        if (!enc_block(e, row, col, subsize)) return 0;
        if (has_cols && !enc_block(e, row, col + half, subsize)) return 0;
        break;
    case PARTITION_HORZ_A:
        if (!enc_block(e, row, col, split_size) ||
            !enc_block(e, row, col + half, split_size) ||
            !enc_block(e, row + half, col, subsize))
            return 0;
        break;
    case PARTITION_HORZ_B:
        if (!enc_block(e, row, col, subsize) ||
            !enc_block(e, row + half, col, split_size) ||
            !enc_block(e, row + half, col + half, split_size))
            return 0;
        break;
    case PARTITION_VERT_A:
        if (!enc_block(e, row, col, split_size) ||
            !enc_block(e, row + half, col, split_size) ||
            !enc_block(e, row, col + half, subsize))
            return 0;
        break;
    case PARTITION_VERT_B:
        if (!enc_block(e, row, col, subsize) ||
            !enc_block(e, row, col + half, split_size) ||
            !enc_block(e, row + half, col + half, split_size))
            return 0;
        break;
    default:
        e->error = 1;
        return 0;
    }
    enc_update_partition_context(e, row, col, subsize, bsize, partition);
    return 1;
}
