/* Public API front end: probe, parse, decode, encode dispatch, ownership. */

#include "quirewise/av1/av1.h"

#include "av1_color.h"
#include "av1_decoder.h"
#include "av1_enc.h"
#include "av1_internal.h"

#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* Version and status                                                  */
/* ------------------------------------------------------------------ */

const char *qwav1_version_string(void)
{
    return QWAV1_VERSION_STRING;
}

uint32_t qwav1_abi_version(void)
{
    return QWAV1_ABI_VERSION;
}

const char *qwav1_status_string(int status)
{
    switch (status) {
    case QWAV1_OK: return "ok";
    case QWAV1_ERR_INVALID_ARGUMENT: return "invalid argument";
    case QWAV1_ERR_OUT_OF_MEMORY: return "out of memory";
    case QWAV1_ERR_MALFORMED: return "malformed bitstream";
    case QWAV1_ERR_TRUNCATED: return "truncated bitstream";
    case QWAV1_ERR_UNSUPPORTED_BIT_DEPTH: return "unsupported bit depth";
    case QWAV1_ERR_UNSUPPORTED_PROFILE: return "unsupported profile";
    case QWAV1_ERR_UNSUPPORTED_FEATURE: return "unsupported feature";
    case QWAV1_ERR_LIMIT_EXCEEDED: return "limit exceeded";
    case QWAV1_ERR_BUFFER_TOO_SMALL: return "buffer too small";
    case QWAV1_ERR_INTERNAL: return "internal error";
    default: return "unknown status";
    }
}

/* ------------------------------------------------------------------ */
/* OBU framing scanner                                                 */
/* ------------------------------------------------------------------ */

enum {
    QWAV1_OBU_SEQ = 1,
    QWAV1_OBU_TD = 2,
    QWAV1_OBU_FRAME_HEADER = 3,
    QWAV1_OBU_TILE_GROUP = 4,
    QWAV1_OBU_METADATA = 5,
    QWAV1_OBU_FRAME = 6,
    QWAV1_OBU_REDUNDANT_FRAME_HEADER = 7,
    QWAV1_OBU_PADDING = 15
};

typedef struct QwAv1ParsedObu {
    int type;
    const uint8_t *payload;
    size_t payload_size;
} QwAv1ParsedObu;

/* Reads the next OBU.  Returns 1 and fills out (and advances *position) when
 * an OBU is present, 0 at clean end of stream, or a negative status. */
static int av1_next_obu(const uint8_t *data, size_t size, size_t *position,
                        QwAv1ParsedObu *out)
{
    size_t pos = *position;
    uint8_t header;
    int type;
    int has_size;
    size_t payload_size;
    if (pos >= size) return 0;
    header = data[pos++];
    if ((header & 0x80u) != 0u) return QWAV1_ERR_MALFORMED;
    type = (header >> 3) & 0x0f;
    has_size = (header >> 1) & 1;
    if ((header & 0x01u) != 0u) return QWAV1_ERR_MALFORMED;
    if ((header >> 2) & 1) {
        if (pos >= size) return QWAV1_ERR_TRUNCATED;
        if ((data[pos] & 0x07u) != 0u) return QWAV1_ERR_MALFORMED;
        ++pos;
    }
    if (has_size) {
        uint64_t value = 0;
        unsigned shift = 0;
        int done = 0;
        while (!done) {
            uint8_t byte;
            if (pos >= size) return QWAV1_ERR_TRUNCATED;
            byte = data[pos++];
            if (shift > 56u) return QWAV1_ERR_MALFORMED;
            value |= (uint64_t)(byte & 0x7fu) << shift;
            shift += 7u;
            if ((byte & 0x80u) == 0u) done = 1;
        }
        if (value > (uint64_t)(size - pos)) return QWAV1_ERR_TRUNCATED;
        payload_size = (size_t)value;
    } else {
        payload_size = size - pos;
    }
    out->type = type;
    out->payload = data + pos;
    out->payload_size = payload_size;
    *position = pos + payload_size;
    return 1;
}

/* Validates OBU framing over the whole buffer. */
static int av1_validate_obu_stream(const uint8_t *data, size_t size)
{
    size_t pos = 0;
    while (pos < size) {
        QwAv1ParsedObu obu;
        int rc = av1_next_obu(data, size, &pos, &obu);
        if (rc < 0) return rc;
        if (rc == 0) break;
    }
    return QWAV1_OK;
}

/* ------------------------------------------------------------------ */
/* Probe                                                               */
/* ------------------------------------------------------------------ */

int qwav1_probe(const void *data, size_t size)
{
    const uint8_t *bytes = (const uint8_t *)data;
    size_t pos = 0;
    if (!bytes || size == 0) return 0;
    while (pos < size) {
        QwAv1ParsedObu obu;
        int rc = av1_next_obu(bytes, size, &pos, &obu);
        QwAv1SequenceHeader seq;
        if (rc <= 0) return 0;
        if (obu.type == QWAV1_OBU_TD || obu.type == QWAV1_OBU_METADATA ||
            obu.type == QWAV1_OBU_PADDING)
            continue;
        if (obu.type != QWAV1_OBU_SEQ) return 0;
        if (!qwav1_parse_sequence_header(obu.payload, obu.payload_size, &seq))
            return 0;
        return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Parse                                                               */
/* ------------------------------------------------------------------ */

static int av1_frame_is_supported_type(const uint8_t *payload, size_t size,
                                       const QwAv1SequenceHeader *seq)
{
    if (seq->reduced_still_picture_header) return 1;
    if (!payload || size == 0) return 0;
    /* Non-reduced header: show_existing_frame(1), frame_type(2). */
    if ((payload[0] & 0x80u) != 0u) return 0;
    if (((payload[0] >> 5) & 0x03u) != 0u) return 0;
    return 1;
}

int qwav1_parse(const void *data, size_t size, QwAv1StreamInfo *out_info)
{
    const uint8_t *bytes = (const uint8_t *)data;
    size_t pos = 0;
    const uint8_t *seq_payload = NULL;
    size_t seq_size = 0;
    const uint8_t *frame_payload = NULL;
    size_t frame_size = 0;
    QwAv1SequenceHeader seq;
    QwAv1FrameHeader frame;
    QwAv1StreamInfo info;
    int rc;

    if (!bytes || size == 0 || !out_info) return QWAV1_ERR_INVALID_ARGUMENT;
    rc = av1_validate_obu_stream(bytes, size);
    if (rc != QWAV1_OK) return rc;

    pos = 0;
    while (pos < size) {
        QwAv1ParsedObu obu;
        rc = av1_next_obu(bytes, size, &pos, &obu);
        if (rc <= 0) break;
        if (obu.type == QWAV1_OBU_SEQ) {
            if (seq_payload) return QWAV1_ERR_MALFORMED;
            seq_payload = obu.payload;
            seq_size = obu.payload_size;
        } else if (obu.type == QWAV1_OBU_FRAME ||
                   obu.type == QWAV1_OBU_FRAME_HEADER) {
            if (!frame_payload) {
                frame_payload = obu.payload;
                frame_size = obu.payload_size;
            }
        }
    }
    if (!seq_payload || !frame_payload) return QWAV1_ERR_MALFORMED;
    if (!qwav1_parse_sequence_header(seq_payload, seq_size, &seq))
        return QWAV1_ERR_MALFORMED;
    if (seq.bit_depth != 8) {
        /* Headers of 10/12-bit streams still parse; report them so callers
         * can tell an unsupported depth from a malformed stream. */
    }
    if (!av1_frame_is_supported_type(frame_payload, frame_size, &seq))
        return QWAV1_ERR_UNSUPPORTED_FEATURE;
    memset(&frame, 0, sizeof(frame));
    if (!qwav1_parse_still(bytes, size, &seq, &frame))
        return QWAV1_ERR_MALFORMED;

    memset(&info, 0, sizeof(info));
    info.struct_size = (uint32_t)sizeof(info);
    info.profile = seq.profile;
    info.width = frame.upscaled_width;
    info.height = frame.upscaled_height;
    info.frame_width = frame.frame_width;
    info.frame_height = frame.frame_height;
    info.bit_depth = seq.bit_depth;
    info.monochrome = seq.monochrome;
    info.subsampling_x = seq.subsampling_x;
    info.subsampling_y = seq.subsampling_y;
    info.full_range = seq.color_range;
    info.matrix_coefficients = seq.matrix_coefficients;
    info.color_primaries = seq.color_primaries;
    info.transfer_characteristics = seq.transfer_characteristics;
    info.still_picture = seq.still_picture;
    info.reduced_still_picture_header = seq.reduced_still_picture_header;
    info.frame_type = frame.frame_type;
    info.show_frame = frame.show_frame;
    info.tile_cols = frame.tiles.cols;
    info.tile_rows = frame.tiles.rows;
    info.tile_count = frame.tile_count;
    info.use_superres = frame.use_superres;
    info.superres_denom = frame.superres_denom;
    info.allow_screen_content_tools = frame.allow_screen_content_tools;
    info.allow_intrabc = frame.allow_intrabc;
    info.base_q_idx = frame.quant.base_q_idx;
    info.coded_lossless = frame.coded_lossless;
    info.enable_cdef = seq.enable_cdef;
    info.enable_restoration = seq.enable_restoration;
    *out_info = info;
    return QWAV1_OK;
}

/* ------------------------------------------------------------------ */
/* Decode                                                              */
/* ------------------------------------------------------------------ */

void qwav1_image_free(QwAv1Image *image)
{
    if (!image) return;
    for (int plane = 0; plane < QWAV1_MAX_PLANES; ++plane) {
        free(image->planes[plane]);
        image->planes[plane] = NULL;
        image->strides[plane] = 0;
    }
    image->width = 0;
    image->height = 0;
    image->bit_depth = 0;
    image->num_planes = 0;
    image->subsampling_x = 0;
    image->subsampling_y = 0;
    image->full_range = 0;
    image->matrix_coefficients = 0;
    image->color_primaries = 0;
    image->transfer_characteristics = 0;
}

void qwav1_buffer_free(void *buffer)
{
    free(buffer);
}

static int av1_check_decode_support(const QwAv1StreamInfo *info)
{
    if (info->bit_depth != 8) return QWAV1_ERR_UNSUPPORTED_BIT_DEPTH;
    if (info->profile != 0 && info->profile != 1)
        return QWAV1_ERR_UNSUPPORTED_PROFILE;
    if (info->monochrome) return QWAV1_ERR_UNSUPPORTED_FEATURE;
    if (info->tile_count != 1) return QWAV1_ERR_UNSUPPORTED_FEATURE;
    if (info->use_superres) return QWAV1_ERR_UNSUPPORTED_FEATURE;
    if (info->frame_type != 0) return QWAV1_ERR_UNSUPPORTED_FEATURE;
    if (info->width <= 0 || info->height <= 0) return QWAV1_ERR_MALFORMED;
    if (info->width > QWAV1_MAX_WIDTH || info->height > QWAV1_MAX_HEIGHT ||
        (uint64_t)info->width * (uint64_t)info->height > QWAV1_MAX_PIXELS)
        return QWAV1_ERR_LIMIT_EXCEEDED;
    if (info->profile == 0 && (info->subsampling_x != 1 || info->subsampling_y != 1))
        return QWAV1_ERR_UNSUPPORTED_FEATURE;
    if (info->profile == 1 && (info->subsampling_x != 0 || info->subsampling_y != 0))
        return QWAV1_ERR_UNSUPPORTED_FEATURE;
    return QWAV1_OK;
}

int qwav1_decode(const void *data, size_t size, QwAv1Image *out_image)
{
    QwAv1StreamInfo info;
    QwAv1DecodedImage decoded;
    QwAv1Image out;
    int rc;
    int plane;

    if (!data || size == 0 || !out_image) return QWAV1_ERR_INVALID_ARGUMENT;
    memset(out_image, 0, sizeof(*out_image));
    rc = qwav1_parse(data, size, &info);
    if (rc != QWAV1_OK) return rc;
    rc = av1_check_decode_support(&info);
    if (rc != QWAV1_OK) return rc;

    memset(&decoded, 0, sizeof(decoded));
    if (!qwav1_decode_image(data, size, &decoded))
        return QWAV1_ERR_MALFORMED;
    if (decoded.width <= 0 || decoded.height <= 0 || decoded.bit_depth != 8 ||
        decoded.num_planes != 3) {
        qwav1_decoded_free(&decoded);
        return QWAV1_ERR_MALFORMED;
    }

    memset(&out, 0, sizeof(out));
    out.width = decoded.width;
    out.height = decoded.height;
    out.bit_depth = decoded.bit_depth;
    out.num_planes = decoded.num_planes;
    out.subsampling_x = decoded.subsampling_x;
    out.subsampling_y = decoded.subsampling_y;
    out.full_range = decoded.full_range;
    out.matrix_coefficients = decoded.matrix_coefficients;
    out.color_primaries = decoded.color_primaries;
    out.transfer_characteristics = decoded.transfer_characteristics;
    for (plane = 0; plane < 3; ++plane) {
        int pw = decoded.planes[plane].width;
        int ph = decoded.planes[plane].height;
        int py;
        uint16_t *dst;
        if (pw <= 0 || ph <= 0) {
            qwav1_image_free(&out);
            qwav1_decoded_free(&decoded);
            return QWAV1_ERR_MALFORMED;
        }
        dst = (uint16_t *)malloc((size_t)pw * (size_t)ph * sizeof(uint16_t));
        if (!dst) {
            qwav1_image_free(&out);
            qwav1_decoded_free(&decoded);
            return QWAV1_ERR_OUT_OF_MEMORY;
        }
        for (py = 0; py < ph; ++py) {
            memcpy(dst + (size_t)py * (size_t)pw,
                   decoded.planes[plane].data +
                       (size_t)py * (size_t)decoded.planes[plane].stride,
                   (size_t)pw * sizeof(uint16_t));
        }
        out.planes[plane] = dst;
        out.strides[plane] = pw;
    }
    qwav1_decoded_free(&decoded);
    *out_image = out;
    return QWAV1_OK;
}

int qwav1_yuv_to_rgb8(const QwAv1Image *image, uint8_t *out_rgb,
                      size_t out_size)
{
    size_t needed;
    int rc;
    if (!image || !out_rgb) return QWAV1_ERR_INVALID_ARGUMENT;
    if (image->width <= 0 || image->height <= 0 ||
        image->bit_depth != 8 || image->num_planes < 1 ||
        image->num_planes > 3)
        return QWAV1_ERR_INVALID_ARGUMENT;
    needed = (size_t)image->width * (size_t)image->height * 3u;
    if (out_size < needed) return QWAV1_ERR_BUFFER_TOO_SMALL;
    rc = qwav1_color_yuv_to_rgb8(image, out_rgb);
    return rc;
}

int qwav1_decode_rgb8(const void *data, size_t size, uint8_t **out_rgb,
                      int32_t *out_width, int32_t *out_height)
{
    QwAv1Image image;
    uint8_t *rgb;
    size_t rgb_size;
    int rc;
    if (!out_rgb) return QWAV1_ERR_INVALID_ARGUMENT;
    *out_rgb = NULL;
    if (out_width) *out_width = 0;
    if (out_height) *out_height = 0;
    rc = qwav1_decode(data, size, &image);
    if (rc != QWAV1_OK) return rc;
    rgb_size = (size_t)image.width * (size_t)image.height * 3u;
    rgb = (uint8_t *)malloc(rgb_size ? rgb_size : 1u);
    if (!rgb) {
        qwav1_image_free(&image);
        return QWAV1_ERR_OUT_OF_MEMORY;
    }
    rc = qwav1_color_yuv_to_rgb8(&image, rgb);
    if (rc != QWAV1_OK) {
        free(rgb);
        qwav1_image_free(&image);
        return rc;
    }
    if (out_width) *out_width = image.width;
    if (out_height) *out_height = image.height;
    qwav1_image_free(&image);
    *out_rgb = rgb;
    return QWAV1_OK;
}

/* ------------------------------------------------------------------ */
/* Encode                                                              */
/* ------------------------------------------------------------------ */

static int av1_normalize_options(const QwAv1EncodeOptions *options,
                                 QwAv1EncodeOptions *out)
{
    QwAv1EncodeOptions defaults = QWAV1_ENCODE_OPTIONS_INIT;
    if (!options) {
        *out = defaults;
        return QWAV1_OK;
    }
    if (options->struct_size != 0 &&
        options->struct_size < (uint32_t)sizeof(QwAv1EncodeOptions)) {
        /* Older callers may pass a prefix; fields beyond their struct are not
         * available.  The first five fields are always present in ABI 1. */
        *out = defaults;
        out->qindex = options->qindex;
        out->matrix_coefficients = options->matrix_coefficients;
        out->full_range = options->full_range;
        out->subsampling = options->subsampling;
    } else {
        *out = *options;
    }
    if (out->qindex < 0 || out->qindex > 255)
        return QWAV1_ERR_INVALID_ARGUMENT;
    if (out->full_range != 0 && out->full_range != 1)
        return QWAV1_ERR_INVALID_ARGUMENT;
    if (out->subsampling < 0 || out->subsampling > 2)
        return QWAV1_ERR_INVALID_ARGUMENT;
    if (out->matrix_coefficients < 0 || out->matrix_coefficients > 255)
        return QWAV1_ERR_INVALID_ARGUMENT;
    if (out->matrix_coefficients == 0 &&
        (out->full_range != 1 || out->subsampling == 1))
        return QWAV1_ERR_INVALID_ARGUMENT;
    return QWAV1_OK;
}

int qwav1_encode(const QwAv1Image *src, const QwAv1EncodeOptions *options,
                 uint8_t **out_data, size_t *out_size)
{
    QwAv1EncodeOptions opts;
    int rc;
    int identity;
    if (!src || !out_data || !out_size) return QWAV1_ERR_INVALID_ARGUMENT;
    *out_data = NULL;
    *out_size = 0;
    rc = av1_normalize_options(options, &opts);
    if (rc != QWAV1_OK) return rc;
    if (src->width <= 0 || src->height <= 0 || src->bit_depth != 8 ||
        src->num_planes != 3 || src->num_planes > QWAV1_MAX_PLANES)
        return QWAV1_ERR_INVALID_ARGUMENT;
    if (src->subsampling_x < 0 || src->subsampling_x > 1 ||
        src->subsampling_y < 0 || src->subsampling_y > 1)
        return QWAV1_ERR_INVALID_ARGUMENT;
    identity = src->matrix_coefficients == 0;
    if (identity) {
        if (src->subsampling_x || src->subsampling_y)
            return QWAV1_ERR_INVALID_ARGUMENT;
        if (src->full_range != 1) return QWAV1_ERR_INVALID_ARGUMENT;
    } else {
        if (!((src->subsampling_x == 1 && src->subsampling_y == 1) ||
              (src->subsampling_x == 0 && src->subsampling_y == 0)))
            return QWAV1_ERR_UNSUPPORTED_FEATURE;
    }
    if (src->matrix_coefficients < 0 || src->matrix_coefficients > 255)
        return QWAV1_ERR_INVALID_ARGUMENT;
    if (src->full_range != 0 && src->full_range != 1)
        return QWAV1_ERR_INVALID_ARGUMENT;
    if (opts.matrix_coefficients != src->matrix_coefficients)
        return QWAV1_ERR_INVALID_ARGUMENT;
    if (opts.full_range != src->full_range)
        return QWAV1_ERR_INVALID_ARGUMENT;
    if (opts.subsampling != 0) {
        int want_x = opts.subsampling == 1 ? 1 : 0;
        int want_y = opts.subsampling == 1 ? 1 : 0;
        if (src->subsampling_x != want_x || src->subsampling_y != want_y)
            return QWAV1_ERR_INVALID_ARGUMENT;
    }
    if (src->width > QWAV1_MAX_WIDTH || src->height > QWAV1_MAX_HEIGHT ||
        (uint64_t)src->width * (uint64_t)src->height > QWAV1_MAX_PIXELS)
        return QWAV1_ERR_LIMIT_EXCEEDED;
    if (!src->planes[0] || !src->planes[1] || !src->planes[2])
        return QWAV1_ERR_INVALID_ARGUMENT;
    if (src->strides[0] < src->width ||
        src->strides[1] < ((src->width + (1 << src->subsampling_x) - 1) >>
                           src->subsampling_x) ||
        src->strides[2] < ((src->width + (1 << src->subsampling_x) - 1) >>
                           src->subsampling_x))
        return QWAV1_ERR_INVALID_ARGUMENT;
    return qwav1_encode_image(src, &opts, out_data, out_size);
}

int qwav1_encode_rgb8(const uint8_t *rgb, size_t rgb_size, int32_t width,
                      int32_t height, const QwAv1EncodeOptions *options,
                      uint8_t **out_data, size_t *out_size)
{
    QwAv1EncodeOptions opts;
    QwAv1Image yuv;
    int rc;
    if (!rgb || !out_data || !out_size) return QWAV1_ERR_INVALID_ARGUMENT;
    *out_data = NULL;
    *out_size = 0;
    rc = av1_normalize_options(options, &opts);
    if (rc != QWAV1_OK) return rc;
    if (width <= 0 || height <= 0) return QWAV1_ERR_INVALID_ARGUMENT;
    if (width > QWAV1_MAX_WIDTH || height > QWAV1_MAX_HEIGHT ||
        (uint64_t)width * (uint64_t)height > QWAV1_MAX_PIXELS)
        return QWAV1_ERR_LIMIT_EXCEEDED;
    if (rgb_size < (size_t)width * (size_t)height * 3u)
        return QWAV1_ERR_INVALID_ARGUMENT;
    memset(&yuv, 0, sizeof(yuv));
    if (opts.qindex == 0) {
        /* Lossless RGB coding uses the 4:4:4 identity matrix so that the
         * decoded planes reproduce the RGB samples exactly. */
        opts.matrix_coefficients = 0;
        opts.full_range = 1;
        opts.subsampling = 2;
        rc = qwav1_color_rgb8_to_yuv8(rgb, rgb_size, width, height, 0, 1, 2,
                                      &yuv);
    } else {
        rc = qwav1_color_rgb8_to_yuv8(rgb, rgb_size, width, height,
                                      opts.matrix_coefficients,
                                      opts.full_range, opts.subsampling, &yuv);
    }
    if (rc != QWAV1_OK) return rc;
    rc = qwav1_encode(&yuv, &opts, out_data, out_size);
    qwav1_image_free(&yuv);
    return rc;
}
