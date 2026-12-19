/*
 * Quirewise AV1 - standalone C11 AV1 image-frame codec.
 *
 * Public API.  The library encodes and decodes AV1 image-frame bitstreams
 * (raw OBU streams as carried by AVIF/HEIF or stored as `.obu` files).  It is
 * self-contained: no dependency on Quirewise Image, PDF, SDK, CLI or any
 * third-party codec is required to build, link or run it.
 *
 * Coverage (see README.md and docs/CAPABILITY-MATRIX.md for the current,
 * test-backed matrix):
 *   decode: 8-bit intra-only key frames, single tile, profile 0 (4:2:0) and
 *           profile 1 (4:4:4), 4:4:4 identity (RGB) and YCbCr matrix 1/6/2.
 *   encode: 8-bit intra-only key frames, single tile, 4:2:0 and 4:4:4,
 *           lossless (qindex 0, 4x4 reversible WHT) and lossy (DCT 4x4/8x8,
 *           DC prediction), CDF updates disabled.
 * Unsupported bit depths, profiles, inter frames, multi-tile streams,
 * super-resolution, monochrome streams and over-limit dimensions are
 * rejected with a documented status code; they are never silently accepted.
 */

#ifndef QUIREWISE_AV1_AV1_H
#define QUIREWISE_AV1_AV1_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------ */
/* Version and ABI                                                     */
/* ------------------------------------------------------------------ */

#define QWAV1_VERSION_MAJOR 0
#define QWAV1_VERSION_MINOR 1
#define QWAV1_VERSION_PATCH 0
#define QWAV1_VERSION_STRING "0.1.0"

/* Bumped whenever a public structure layout or exported symbol changes in a
 * way that is not binary compatible.  Consumers may compare this value with
 * qwav1_abi_version() at runtime. */
#define QWAV1_ABI_VERSION 1u

/* Maximum accepted frame dimensions and pixel count for this release.  They
 * mirror the AV1 single-tile limits used by the migration (4096 wide, tile
 * area 4096*2304) and bound memory allocation. */
#define QWAV1_MAX_WIDTH 4096
#define QWAV1_MAX_HEIGHT 4096
#define QWAV1_MAX_PIXELS (4096u * 2304u)
#define QWAV1_MAX_PLANES 3

#if defined(_WIN32) || defined(__CYGWIN__)
#  if defined(QWAV1_STATIC)
#    define QWAV1_API
#  elif defined(QWAV1_BUILDING_SHARED)
#    define QWAV1_API __declspec(dllexport)
#  else
#    define QWAV1_API __declspec(dllimport)
#  endif
#elif defined(__GNUC__) && __GNUC__ >= 4
#  define QWAV1_API __attribute__((visibility("default")))
#else
#  define QWAV1_API
#endif

/* ------------------------------------------------------------------ */
/* Status codes                                                        */
/* ------------------------------------------------------------------ */

/* All functions that return int return one of these values (or the boolean
 * result documented for qwav1_probe).  QWAV1_OK is 0; every error is
 * negative, so `rc < 0` is a reliable failure test. */
typedef enum QwAv1Status {
    QWAV1_OK = 0,
    QWAV1_ERR_INVALID_ARGUMENT = -1,       /* NULL pointer, bad size, bad field */
    QWAV1_ERR_OUT_OF_MEMORY = -2,          /* allocation failed */
    QWAV1_ERR_MALFORMED = -3,              /* OBU/syntax/tile data violates AV1 */
    QWAV1_ERR_TRUNCATED = -4,              /* input ends before a syntax element */
    QWAV1_ERR_UNSUPPORTED_BIT_DEPTH = -5,  /* 10/12-bit stream (decode only 8) */
    QWAV1_ERR_UNSUPPORTED_PROFILE = -6,    /* profile outside 0/1 for encode */
    QWAV1_ERR_UNSUPPORTED_FEATURE = -7,    /* inter frame, multi-tile, superres,
                                              monochrome, intrabc, wrong subsampling */
    QWAV1_ERR_LIMIT_EXCEEDED = -8,         /* dimensions or pixel budget exceeded */
    QWAV1_ERR_BUFFER_TOO_SMALL = -9,       /* caller buffer smaller than needed */
    QWAV1_ERR_INTERNAL = -10               /* invariant violated inside the codec */
} QwAv1Status;

/* Human-readable name for a status code; never NULL. */
QWAV1_API const char *qwav1_status_string(int status);

/* Version/ABI queries.  qwav1_version_string() returns "0.1.0". */
QWAV1_API const char *qwav1_version_string(void);
QWAV1_API uint32_t qwav1_abi_version(void);

/* ------------------------------------------------------------------ */
/* Image and stream structures                                         */
/* ------------------------------------------------------------------ */

/* A planar image.  Samples are stored in uint16_t for every bit depth; for
 * 8-bit streams the values are in [0, 255].  Row order is top-to-bottom;
 * `strides[p]` is the distance in samples between the starts of consecutive
 * rows, and must be >= the plane width.
 *
 * Ownership:
 *   - Images returned by qwav1_decode() own their planes and must be released
 *     with qwav1_image_free().  The three plane buffers are allocated
 *     independently with the C library allocator.
 *   - Images passed to qwav1_encode() are borrowed; the caller keeps ownership
 *     of the plane buffers and they are not modified.  `strides` and all
 *     planes must stay valid for the duration of the call.
 */
typedef struct QwAv1Image {
    int32_t width;                      /* luma width in samples */
    int32_t height;                     /* luma height in samples */
    int32_t bit_depth;                  /* 8 (decoder currently rejects 10/12) */
    int32_t num_planes;                 /* 1 (monochrome) or 3 (YUV) */
    int32_t subsampling_x;              /* 0 = 4:4:4/4:2:2, 1 = 4:2:0/4:2:2 */
    int32_t subsampling_y;              /* 0 = 4:4:4, 1 = 4:2:0 */
    int32_t full_range;                 /* 0 = limited range, 1 = full range */
    int32_t matrix_coefficients;        /* AV1 matrix_coefficients (0, 1, 2, 6...) */
    int32_t color_primaries;            /* AV1 color_primaries (2 = unspecified) */
    int32_t transfer_characteristics;   /* AV1 transfer_characteristics */
    uint16_t *planes[QWAV1_MAX_PLANES]; /* plane data; NULL for unused planes */
    int32_t strides[QWAV1_MAX_PLANES];  /* row stride in samples */
} QwAv1Image;

/* Stream metadata filled by qwav1_parse().  Callers initialize struct_size to
 * sizeof(QwAv1StreamInfo) (or 0, which is treated as the current size). */
typedef struct QwAv1StreamInfo {
    uint32_t struct_size;
    int32_t profile;
    int32_t width;                       /* frame width (upscaled) */
    int32_t height;                      /* frame height (upscaled) */
    int32_t frame_width;                 /* coded width after superres (== width) */
    int32_t frame_height;                /* coded height after superres */
    int32_t bit_depth;
    int32_t monochrome;
    int32_t subsampling_x;
    int32_t subsampling_y;
    int32_t full_range;
    int32_t matrix_coefficients;
    int32_t color_primaries;
    int32_t transfer_characteristics;
    int32_t still_picture;
    int32_t reduced_still_picture_header;
    int32_t frame_type;                  /* 0 = KEY_FRAME */
    int32_t show_frame;
    int32_t tile_cols;
    int32_t tile_rows;
    int32_t tile_count;
    int32_t use_superres;
    int32_t superres_denom;
    int32_t allow_screen_content_tools;
    int32_t allow_intrabc;
    int32_t base_q_idx;
    int32_t coded_lossless;
    int32_t enable_cdef;
    int32_t enable_restoration;
} QwAv1StreamInfo;

/* Encoder options.  Initialize with QWAV1_ENCODE_OPTIONS_INIT and override the
 * fields you care about.  `struct_size` may be 0 to mean the current size. */
typedef struct QwAv1EncodeOptions {
    uint32_t struct_size;
    int32_t qindex;                /* 0..255; 0 selects lossless mode */
    int32_t matrix_coefficients;   /* 0 identity (4:4:4), 1 BT.709, 6 BT.601 */
    int32_t full_range;            /* 0 limited, 1 full */
    int32_t subsampling;           /* 0 auto: 4:4:4 for identity else 4:2:0;
                                      1 force 4:2:0, 2 force 4:4:4 */
    int32_t reserved[3];           /* must be zero */
} QwAv1EncodeOptions;

#define QWAV1_ENCODE_OPTIONS_INIT                                            \
    { (uint32_t)sizeof(QwAv1EncodeOptions), 80, 6, 1, 0, { 0, 0, 0 } }

/* ------------------------------------------------------------------ */
/* Probe, parse and decode                                             */
/* ------------------------------------------------------------------ */

/* Detects a raw AV1 OBU stream that begins with a sequence header (an
 * optional temporal delimiter / metadata / padding OBU may precede it).
 * Returns 1 when the sequence header parses, 0 otherwise.  It does not
 * require a decodable frame and never reports unsupported features as a
 * detection failure. */
QWAV1_API int qwav1_probe(const void *data, size_t size);

/* Parses the OBU stream headers (sequence header, frame header, tile group
 * layout, quantizer, loop-filter flags) without reconstructing pixels.
 *
 * Returns QWAV1_OK and fills *out_info on success.  Fails with
 * QWAV1_ERR_TRUNCATED / QWAV1_ERR_MALFORMED for damaged input and with
 * QWAV1_ERR_UNSUPPORTED_FEATURE for frame types this build cannot parse
 * (show_existing_frame, inter frames).  Bit depth and feature flags are
 * reported as parsed; qwav1_decode() applies the decoding restrictions. */
QWAV1_API int qwav1_parse(const void *data, size_t size,
                          QwAv1StreamInfo *out_info);

/* Decodes one AV1 image frame into *out_image (zeroed first).
 *
 * On success returns QWAV1_OK; *out_image owns its plane buffers and must be
 * released with qwav1_image_free().  On failure *out_image is all zero and no
 * allocation is retained.
 *
 * Restrictions (each rejected with the documented code):
 *   - bit_depth other than 8               -> QWAV1_ERR_UNSUPPORTED_BIT_DEPTH
 *   - monochrome, multiple tiles, superres,
 *     intrabc, non-key frames               -> QWAV1_ERR_UNSUPPORTED_FEATURE
 *   - malformed/truncated OBU or tile data  -> QWAV1_ERR_MALFORMED / TRUNCATED
 *   - dimensions over the compiled limits   -> QWAV1_ERR_LIMIT_EXCEEDED
 */
QWAV1_API int qwav1_decode(const void *data, size_t size,
                           QwAv1Image *out_image);

/* Convenience wrapper: decodes and converts to tightly packed 8-bit RGB24
 * (3 bytes per pixel, R,G,B order).  *out_rgb is allocated by the library and
 * released with qwav1_buffer_free(); out_width and out_height may be NULL.
 * Conversion rules are documented in README.md ("Colour conversion"). */
QWAV1_API int qwav1_decode_rgb8(const void *data, size_t size,
                                uint8_t **out_rgb, int32_t *out_width,
                                int32_t *out_height);

/* Releases the planes owned by an image produced by qwav1_decode().  Safe on
 * NULL and on an all-zero image; leaves the structure zeroed.  Must not be
 * called on caller-owned encode input. */
QWAV1_API void qwav1_image_free(QwAv1Image *image);

/* Releases a buffer returned by qwav1_decode_rgb8(), qwav1_encode() or
 * qwav1_encode_rgb8().  Safe on NULL. */
QWAV1_API void qwav1_buffer_free(void *buffer);

/* Converts a decoded 8-bit image to tightly packed RGB24 at out_rgb.
 * out_size must be >= width*height*3; otherwise QWAV1_ERR_BUFFER_TOO_SMALL.
 * Supports 3-plane 4:2:0/4:4:4 with the same colour conversion as
 * qwav1_decode_rgb8().  The image is not modified. */
QWAV1_API int qwav1_yuv_to_rgb8(const QwAv1Image *image, uint8_t *out_rgb,
                                size_t out_size);

/* ------------------------------------------------------------------ */
/* Encode                                                              */
/* ------------------------------------------------------------------ */

/* Encodes one 8-bit image frame to a raw AV1 OBU stream (sequence header OBU
 * followed by a single frame OBU containing a single tile).
 *
 * Input requirements (validated before any output is produced):
 *   - src->bit_depth == 8, src->num_planes == 3
 *   - (subsampling_x, subsampling_y) is (1,1) (4:2:0) or (0,0) (4:4:4)
 *   - 1 <= width <= QWAV1_MAX_WIDTH, 1 <= height <= QWAV1_MAX_HEIGHT,
 *     width*height <= QWAV1_MAX_PIXELS
 *   - plane buffer/strides valid (planes non-NULL, stride >= plane width)
 *   - matrix_coefficients in 0..255; matrix 0 (identity) is only valid with
 *     4:4:4 full-range input, matching the AV1 sequence-header rule
 *   - options->qindex in 0..255; options->subsampling consistent with src
 *
 * qindex 0 selects lossless coding: decoded plane samples are bit-exact.
 * qindex 1..255 selects lossy coding (DCT); the registered distortion bound
 * for the test suite is documented in README.md.
 *
 * On success returns QWAV1_OK and stores a freshly allocated buffer in
 * *out_data / *out_size.  The caller releases it with qwav1_buffer_free().
 * On failure *out_data is NULL and *out_size is 0. */
QWAV1_API int qwav1_encode(const QwAv1Image *src,
                           const QwAv1EncodeOptions *options,
                           uint8_t **out_data, size_t *out_size);

/* Convenience wrapper: encodes tightly packed 8-bit RGB24 (R,G,B order).
 *
 * With options->qindex == 0 the frame is coded losslessly using the 4:4:4
 * identity matrix, so decoding and converting back to RGB24 reproduces the
 * input bytes exactly.  For lossy coding the default is 4:2:0, full-range
 * BT.601 (or the matrix/subsampling requested in *options).
 *
 * rgb_size must be >= width*height*3.  Output ownership matches qwav1_encode. */
QWAV1_API int qwav1_encode_rgb8(const uint8_t *rgb, size_t rgb_size,
                                int32_t width, int32_t height,
                                const QwAv1EncodeOptions *options,
                                uint8_t **out_data, size_t *out_size);

#ifdef __cplusplus
}
#endif

#endif /* QUIREWISE_AV1_AV1_H */
