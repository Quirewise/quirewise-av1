#include "av1_bits.h"


#include <limits.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#define QWAV1_EC_WINDOW_BITS 32
#define QWAV1_EC_PROB_SHIFT 6
#define QWAV1_EC_MIN_PROB 4
#define QWAV1_EC_LOTS_OF_BITS 0x4000
#define QWAV1_EC_PROB_TOP 32768u

void qwav1_bits_init_at(QwBitReader *reader, const void *data, size_t size,
                          size_t bit_offset)
{
    if (!reader) return;
    reader->data = (const uint8_t *)data;
    reader->size = data ? size : 0u;
    reader->bit_offset = data ? bit_offset : 0u;
    reader->error = 0;
    if (reader->bit_offset > reader->size * 8u) {
        reader->bit_offset = reader->size * 8u;
        reader->error = 1;
    }
}

void qwav1_bits_init(QwBitReader *reader, const void *data, size_t size)
{
    qwav1_bits_init_at(reader, data, size, 0u);
}

int qwav1_bits_available(const QwBitReader *reader)
{
    if (!reader || reader->error) return 0;
    return reader->bit_offset < reader->size * 8u;
}

uint32_t qwav1_bits_read(QwBitReader *reader, unsigned count)
{
    uint32_t value = 0u;
    if (!reader || reader->error || count > 32u) {
        if (reader) reader->error = 1;
        return 0u;
    }
    if (count == 0u) return 0u;
    if ((size_t)count > reader->size * 8u - reader->bit_offset) {
        reader->error = 1;
        return 0u;
    }
    for (unsigned index = 0u; index < count; ++index) {
        size_t position = reader->bit_offset + index;
        unsigned bit = (reader->data[position >> 3] >>
                        (7u - (unsigned)(position & 7u))) & 1u;
        value = (value << 1) | bit;
    }
    reader->bit_offset += count;
    return value;
}

uint64_t qwav1_bits_read64(QwBitReader *reader, unsigned count)
{
    uint64_t value;
    if (!reader || count > 64u) {
        if (reader) reader->error = 1;
        return 0u;
    }
    if (count <= 32u) return (uint64_t)qwav1_bits_read(reader, count);
    value = qwav1_bits_read(reader, count - 32u);
    value = (value << 32) | qwav1_bits_read(reader, 32u);
    return value;
}

size_t qwav1_bits_position(const QwBitReader *reader)
{
    return reader ? reader->bit_offset : 0u;
}

/* AV1 uvlc(): count leading zeros, then read that many value bits. */
uint32_t qwav1_bits_read_uvlc(QwBitReader *reader)
{
    unsigned leading_zeros = 0u;
    uint32_t value;
    if (!reader || reader->error) return 0u;
    while (qwav1_bits_read(reader, 1u) == 0u) {
        if (reader->error || ++leading_zeros >= 32u) {
            reader->error = 1;
            return 0u;
        }
    }
    value = leading_zeros == 0u
        ? 0u
        : (qwav1_bits_read(reader, leading_zeros) +
           (1u << leading_zeros) - 1u);
    if (reader->error) return 0u;
    return value;
}

int qwav1_bits_read_leb128(QwBitReader *reader, uint64_t *out_value)
{
    uint64_t value = 0u;
    unsigned shift = 0u;
    if (!reader || !out_value || reader->error) return 0;
    if ((reader->bit_offset & 7u) != 0u) {
        reader->error = 1;
        return 0;
    }
    for (;;) {
        uint32_t byte;
        if (!qwav1_bits_available(reader) || shift > 63u) {
            reader->error = 1;
            return 0;
        }
        byte = qwav1_bits_read(reader, 8u);
        if (reader->error) return 0;
        if (shift < 64u) value |= (uint64_t)(byte & 0x7fu) << shift;
        shift += 7u;
        if ((byte & 0x80u) == 0u) break;
        if (shift > 63u) {
            reader->error = 1;
            return 0;
        }
    }
    *out_value = value;
    return 1;
}

/* AV1 two's-complement signed literal of `bits` bits (the specification's
 * su(n), used for delta values). */
int qwav1_bits_read_signed(QwBitReader *reader, unsigned bits)
{
    uint32_t raw;
    int32_t value;
    if (!reader || bits == 0u || bits > 31u) {
        if (reader) reader->error = 1;
        return 0;
    }
    raw = qwav1_bits_read(reader, bits);
    value = (int32_t)raw;
    if (raw & (1u << (bits - 1u)))
        value = (int32_t)(raw - (1u << bits));
    return value;
}

static void range_refill(QwRangeDecoder *decoder)
{
    int shift;
    uint32_t dif = decoder->dif;
    int16_t cnt = decoder->cnt;
    const uint8_t *bptr = decoder->bptr;
    const uint8_t *end = decoder->end;

    shift = QWAV1_EC_WINDOW_BITS - 9 - (cnt + 15);
    for (; shift >= 0 && bptr < end; shift -= 8, ++bptr) {
        if (shift <= QWAV1_EC_WINDOW_BITS - 8) {
            dif ^= (uint32_t)(*bptr) << shift;
            cnt = (int16_t)(cnt + 8);
        }
    }
    if (bptr >= end) {
        decoder->tell_offs += QWAV1_EC_LOTS_OF_BITS - cnt;
        cnt = QWAV1_EC_LOTS_OF_BITS;
    }
    decoder->dif = dif;
    decoder->cnt = cnt;
    decoder->bptr = bptr;
}

static unsigned range_log2(unsigned value)
{
    unsigned bits = 0u;
    while (value > 1u) {
        value >>= 1;
        ++bits;
    }
    return bits + 1u;
}

static int range_normalize(QwRangeDecoder *decoder, uint32_t dif,
                           unsigned rng, int value)
{
    int shift;
    if (rng == 0u) {
        decoder->error = 1;
        return value;
    }
    shift = 16 - (int)range_log2(rng);
    decoder->cnt = (int16_t)(decoder->cnt - shift);
    decoder->dif = ((dif + 1u) << shift) - 1u;
    decoder->rng = (uint16_t)(rng << shift);
    if (decoder->cnt < 0) range_refill(decoder);
    return value;
}

void qwav1_range_init(QwRangeDecoder *decoder, const void *data, size_t size)
{
    if (!decoder) return;
    memset(decoder, 0, sizeof(*decoder));
    decoder->buf = (const uint8_t *)data;
    decoder->end = decoder->buf + (data ? size : 0u);
    decoder->bptr = decoder->buf;
    decoder->tell_offs = 10 - (QWAV1_EC_WINDOW_BITS - 8);
    decoder->dif = (1u << (QWAV1_EC_WINDOW_BITS - 1)) - 1u;
    decoder->rng = 0x8000u;
    decoder->cnt = -15;
    decoder->allow_update_cdf = 1;
    range_refill(decoder);
}

static int range_decode_bool_q15(QwRangeDecoder *decoder, unsigned probability)
{
    uint32_t dif = decoder->dif;
    unsigned rng = decoder->rng;
    unsigned scaled;
    uint32_t threshold;
    unsigned new_range;
    int value = 1;

    if (probability == 0u || probability >= QWAV1_EC_PROB_TOP) {
        decoder->error = 1;
        return 0;
    }
    scaled = ((rng >> 8) * (probability >> QWAV1_EC_PROB_SHIFT)) >>
             (7 - QWAV1_EC_PROB_SHIFT);
    scaled += QWAV1_EC_MIN_PROB;
    threshold = scaled << (QWAV1_EC_WINDOW_BITS - 16);
    new_range = scaled;
    if (dif >= threshold) {
        new_range = rng - scaled;
        dif -= threshold;
        value = 0;
    }
    return range_normalize(decoder, dif, new_range, value);
}

static void range_update_cdf(uint16_t *cdf, int symbol, int nsyms)
{
    int count;
    int rate;
    int index = 0;
    if (!cdf || nsyms < 2 || nsyms > 16) return;
    count = cdf[nsyms];
    rate = 4 + (count >> 4) + (nsyms > 3 ? 1 : 0);
    do {
        int up = cdf[index] + ((QWAV1_EC_PROB_TOP - cdf[index]) >> rate);
        int down = cdf[index] - (cdf[index] >> rate);
        cdf[index] = (uint16_t)(index < symbol ? up : down);
    } while (++index < nsyms - 1);
    if (count < 32) ++cdf[nsyms];
}

int qwav1_range_read_symbol(QwRangeDecoder *decoder, uint16_t *cdf, int nsyms)
{
    uint32_t dif;
    unsigned rng;
    unsigned scaled;
    unsigned code;
    unsigned u;
    int symbol = -1;

    if (!decoder || !cdf || nsyms < 2 || nsyms > 16 || decoder->error)
        return 0;
    dif = decoder->dif;
    rng = decoder->rng;
    if (rng < 32768u) {
        decoder->error = 1;
        return 0;
    }
    code = dif >> (QWAV1_EC_WINDOW_BITS - 16);
    if (code >= rng) {
        decoder->error = 1;
        return 0;
    }
    scaled = rng;
    for (;;) {
        if (++symbol >= nsyms) {
            decoder->error = 1;
            return 0;
        }
        u = scaled;
        scaled = ((rng >> 8) * (unsigned)(cdf[symbol] >> QWAV1_EC_PROB_SHIFT)) >>
                 (7 - QWAV1_EC_PROB_SHIFT);
        scaled += QWAV1_EC_MIN_PROB * (unsigned)(nsyms - 1 - symbol);
        if (code >= scaled) break;
    }
    rng = u - scaled;
    dif -= (uint32_t)scaled << (QWAV1_EC_WINDOW_BITS - 16);
    range_normalize(decoder, dif, rng, symbol);
    if (decoder->allow_update_cdf)
        range_update_cdf(cdf, symbol, nsyms);
return symbol;
}

int qwav1_range_read_bool(QwRangeDecoder *decoder, unsigned probability)
{
    unsigned p;
    int value;
    if (!decoder || decoder->error) return 0;
    if (probability > 255u) {
        decoder->error = 1;
        return 0;
    }
    p = (0x7FFFFFu - (probability << 15) + probability) >> 8;
    value = range_decode_bool_q15(decoder, p);
    return value;
}

int qwav1_range_read_bit(QwRangeDecoder *decoder)
{
    return qwav1_range_read_bool(decoder, 128u);
}

int qwav1_range_read_literal(QwRangeDecoder *decoder, unsigned bits)
{
    int literal = 0;
    unsigned bit;
    if (!decoder || bits > 31u) {
        if (decoder) decoder->error = 1;
        return 0;
    }
    for (bit = bits; bit > 0u; --bit)
        literal = (literal << 1) | qwav1_range_read_bit(decoder);
    return literal;
}
