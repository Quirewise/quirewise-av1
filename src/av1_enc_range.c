/* AV1 arithmetic range encoder (inverse of qwav1_range_* in av1_bits.c).
 * Mirrors the decoder's Q15 CDF layout and normalization for the encoder's
 * symbol/bool/literal/Golomb primitives.  Internal to quirewise-av1. */

#include "av1_enc_internal.h"

#include <string.h>

static int enc_ilog(uint32_t value)
{
    int bits = 0;
    while (value > 1u) {
        value >>= 1;
        ++bits;
    }
    return bits + 1;
}

static void renc_emit(QwAv1RangeEncoder *e)
{
    for (;;) {
        uint64_t low = e->P - e->U * (uint64_t)e->rng;
        uint64_t high = e->P;
        uint64_t byte;
        if ((low >> QWAV1_ENC_FRAC) != ((high - 1u) >> QWAV1_ENC_FRAC))
            break;
        byte = low >> QWAV1_ENC_FRAC;
        enc_buf_put(e->buf, (uint8_t)byte);
        e->P = (e->P - (byte << QWAV1_ENC_FRAC)) << 8;
        e->U <<= 8;
        if (e->buf->error) {
            e->error = 1;
            return;
        }
    }
}

void renc_init(QwAv1RangeEncoder *e, QwAv1Buf *buf)
{
    memset(e, 0, sizeof(*e));
    e->buf = buf;
    e->P = 256ULL << QWAV1_ENC_FRAC;
    e->U = (1ULL << QWAV1_ENC_FRAC) / 128u;
    e->rng = 0x8000u;
}

static void renc_update(QwAv1RangeEncoder *e, uint32_t a, uint32_t b)
{
    uint32_t range = b - a;
    int shift;
    if (e->error || a >= b || b > e->rng) {
        e->error = 1;
        return;
    }
    shift = 16 - enc_ilog(range);
    e->P -= e->U * (uint64_t)a;
    e->U >>= shift;
    e->rng = range << shift;
    renc_emit(e);
}

/* Precondition: cdf has nsyms entries, symbol in [0, nsyms). */
void renc_symbol(QwAv1RangeEncoder *e, const uint16_t *cdf, int nsyms,
                        int symbol)
{
    uint32_t scaled_prev = e->rng;
    uint32_t a = 0;
    uint32_t b = 0;
    if (e->error || !cdf || nsyms < 2 || nsyms > 16 || symbol < 0 ||
        symbol >= nsyms) {
        e->error = 1;
        return;
    }
    for (int s = 0; s <= symbol; ++s) {
        uint32_t scaled =
            ((e->rng >> 8) * (uint32_t)(cdf[s] >> 6)) >> 1;
        scaled += (uint32_t)QWAV1_EC_MIN_PROB * (uint32_t)(nsyms - 1 - s);
        if (s == symbol) {
            a = scaled;
            b = scaled_prev;
            break;
        }
        scaled_prev = scaled;
    }
    renc_update(e, a, b);
}

static void renc_bool(QwAv1RangeEncoder *e, unsigned probability, int value)
{
    uint32_t p;
    uint32_t scaled;
    if (e->error || probability > 255u) {
        e->error = 1;
        return;
    }
    p = (0x7FFFFFu - (probability << 15) + probability) >> 8;
    scaled = ((e->rng >> 8) * (p >> 6)) >> 1;
    scaled += (uint32_t)QWAV1_EC_MIN_PROB;
    if (value) {
        renc_update(e, 0u, scaled);
    } else {
        renc_update(e, scaled, e->rng);
    }
}

void renc_bit(QwAv1RangeEncoder *e, int value)
{
    renc_bool(e, 128u, value);
}

void renc_golomb(QwAv1RangeEncoder *e, uint32_t value)
{
    uint32_t x = value + 1u;
    int length = 0;
    while ((x >> length) != 0u) ++length;
    for (int i = 0; i < length - 1; ++i) renc_bit(e, 0);
    renc_bit(e, 1);
    for (int i = length - 2; i >= 0; --i) renc_bit(e, (int)((x >> i) & 1u));
}

/* Flushes the range coder and returns the tile bytes in a freshly allocated
 * buffer. */
int renc_finish(QwAv1RangeEncoder *e, uint8_t **out, size_t *out_size)
{
    uint64_t low;
    uint64_t high;
    uint64_t mid;
    if (e->error || e->buf->error) return 0;
    renc_emit(e);
    low = e->P - e->U * (uint64_t)e->rng;
    high = e->P;
    mid = low + ((high - low) >> 1);
    /* Emit the remaining digits of the midpoint plus enough trailing zero
     * bytes to fix its value regardless of decoder look-ahead. */
    for (int i = 0; i < 9; ++i) {
        uint8_t byte = (uint8_t)((mid >> QWAV1_ENC_FRAC) & 0xffu);
        enc_buf_put(e->buf, byte);
        mid = (mid & ((1ULL << QWAV1_ENC_FRAC) - 1u)) << 8;
    }
    if (e->buf->error) return 0;
    *out = e->buf->data;
    *out_size = e->buf->size;
    e->buf->data = NULL;
    e->buf->size = 0;
    e->buf->cap = 0;
    return 1;
}
