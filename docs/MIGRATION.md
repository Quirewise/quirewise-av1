# Migration map: Image AV1 decoder -> quirewise-av1

Source lock: `quirewise-image` commit
`2a3c34121142dd0a7f355fdda22af525e07bc408`, directory
`src/v03/image/src/formats/image/` (AV1 file family: 33 `.c` + 15 `.h`; plus
the shared `codec_bits.c` / `codec_bits.h` bit/range reader pair).

This document records the old-file/function -> new-file/function mapping and
the table-provenance check for the migration.  No Image source file is
modified; the mapping below is the authoritative record for downstream
migration and acceptance.

## 1. File-level map

The 50 migrated files keep their base names except the bit reader pair:

| Old path (under Image `src/v03/image/src/formats/image/`) | New path (under quirewise-av1 `src/`) | Notes |
|---|---|---|
| `codec_bits.c` | `av1_bits.c` | `qwimage_bits_*` -> `qwav1_bits_*`, `qwimage_range_*` -> `qwav1_range_*`, `QwBitReader`/`QwRangeDecoder` unchanged |
| `codec_bits.h` | `av1_bits.h` | include guard `QUIREWISE_IMAGE_CODEC_BITS_H` -> `QUIREWISE_AV1_BITS_H` |
| `av1_api.c` (new) | `src/av1_api.c` | public front end: probe/parse/decode/encode dispatch, ownership |
| `av1_color.h`, `av1_color.c` (new) | `src/av1_color.*` | colour conversion extracted/rewritten from `image_avif.c` |
| `av1_enc.h`, `av1_enc*.c` (new) | `src/av1_enc.c`, `src/av1_enc_internal.h`, `src/av1_enc_obu.c`, `src/av1_enc_range.c`, `src/av1_enc_transform.c`, `src/av1_enc_coeff.c`, `src/av1_enc_frame.c` | new AV1 encoder; split by responsibility on 2026-12-16 (see §4.1) |
| `av1_common.h`, `av1_common_tables.c/.h` | `src/av1_common.h`, `src/av1_common_tables.c/.h` | unchanged logic; name/guard updates |
| `av1_decoder.h` | `src/av1_decoder.h` | `qwimage_av1_parse_*` -> `qwav1_parse_*` |
| `av1_header.c` | `src/av1_header.c` | header parse; see §3 for two spec fixes |
| `av1_internal.h` | `src/av1_internal.h` | internal state; `QwAv1Image` -> `QwAv1DecodedImage`; raw inverse transform declaration added |
| `av1_tile.c`, `av1_tile_private.h` | `src/av1_tile.c`, `src/av1_tile_private.h` | tile/partition/block decode; see §3 |
| `av1_residual.c` | `src/av1_residual.c` | coefficient/palette syntax; unchanged logic (renames only) |
| `av1_predict.c`, `av1_pred_tables.c/.h` | `src/av1_predict.c`, `src/av1_pred_tables.c/.h` | padded reference bounds; see §3 |
| `av1_transform.c` | `src/av1_transform.c` | lossless 4x4 WHT inverse; unchanged logic |
| `av1_txfm.c`, `av1_txfm_tables.c/.h` | `src/av1_txfm.c`, `src/av1_txfm_tables.c/.h` | 2D inverse; full-block reconstruction + raw entry point; see §3 |
| `av1_loopfilter.c` | `src/av1_loopfilter.c` | unchanged logic |
| `av1_cdef.c` | `src/av1_cdef.c` | padded CDEF output buffer, edge direction handling; see §3 |
| `av1_loop_restore.c` | `src/av1_loop_restore.c` | unchanged logic |
| `av1_scan_orders.c`, `av1_scan_tables.c/.h`, `av1_scan_tables_private.h`, `av1_iscan_tables.c` | `src/...` | unchanged tables |
| `av1_txb_tables.c/.h` | `src/...` | unchanged tables |
| `av1_qm_tables.c/.h`, `av1_qm_tables_private.h`, `av1_iwt_matrix_levels_00_01.c` ... `_14.c` | `src/...` | unchanged tables |
| `av1_cdf_mode_tables.c`, `av1_cdf_palette_tables.c`, `av1_cdf_coeff_eob_tables.c`, `av1_cdf_coeff_syntax_tables.c`, `av1_cdf_coeff_base_highq_tables.c`, `av1_cdf_coeff_base_lowq_tables.c`, `av1_cdf_tables_private.h` | `src/...` | unchanged tables |
| `av1_mv.c/.h` | `src/av1_mv.c/.h` | unchanged |
| `av1_tables.c/.h` | `src/av1_tables.c/.h` | CDF context init + quantiser look-ups; unchanged values |

Not migrated (stay in Image / belong to the HEIF container layer):

| Image file | Reason / owner |
|---|---|
| `image_avif.c` | AVIF/HEIF container front end; its RGB conversion was extracted into `src/av1_color.c`; container plumbing belongs to the separate `quirewise-heif` library |
| `heif_parser.c`, `heif_item.c`, `heif_item.h` | HEIF item resolution; separate HEIF container library |
| `av1_cdf_*` generator `tools/gen_av1_tables.py`, `gen_av1_pred_tables.py`, `gen_av1_txfm_tables.py` | stayed in Image; tables migrated with attribution (see `THIRD_PARTY_NOTICES.md`) |
| Image `tests/image_format_matrix_test.c` AVIF cases | matrix stays in Image; the 12 AVIF fixtures are carried as independent OBU/RGB24 vectors in `tests/data/known/` |

## 2. Function-level map

### 2.1 Public decoder entry points (old internal API -> new public API)

| Old symbol (Image) | New symbol (quirewise-av1) | Contract change |
|---|---|---|
| `qwav1_decode_image(data,size,QwAv1Image *out)` (internal, 1/0) | `qwav1_decode(data,size,QwAv1Image *out)` (public, `QwAv1Status`) | public tight-packed planes, explicit status codes, feature/limit checks, zeroed output on failure |
| `qwav1_image_free(QwAv1Image *)` (internal) | `qwav1_decoded_free(QwAv1DecodedImage *)` (internal) and `qwav1_image_free(QwAv1Image *)` (public) | internal type renamed; public free releases caller-visible planes |
| `qwimage_av1_parse_sequence_header` | `qwav1_parse_sequence_header` | internal; used by `qwav1_probe`/`qwav1_parse` |
| `qwimage_av1_parse_frame_header` | not carried over (unused wrapper; reduced-header parsing is done by `qwav1_parse_still`) | internal helper dropped during dead-code cleanup |
| `qwimage_av1_parse_still` | `qwav1_parse_still` | internal |
| (new) | `qwav1_probe`, `qwav1_parse`, `qwav1_decode_rgb8`, `qwav1_yuv_to_rgb8`, `qwav1_encode`, `qwav1_encode_rgb8`, `qwav1_buffer_free`, `qwav1_status_string`, `qwav1_version_string`, `qwav1_abi_version` | public API |

### 2.2 Internal helpers renamed

| Old prefix | New prefix |
|---|---|
| `qwimage_bits_*` | `qwav1_bits_*` |
| `qwimage_range_*` | `qwav1_range_*` |
| `QW_EC_*` | `QWAV1_EC_*` |
| `QW_AV1_LOCAL` | unchanged |
| `QwAv1Image` (internal decoded-image struct) | `QwAv1DecodedImage` |
| `QwAv1Plane`, `QwAv1SequenceHeader`, `QwAv1FrameHeader`, `QwAv1TileLayout`, `QwAv1QuantParams`, `QwAv1Segmentation`, `QwAv1BlockInfo`, `QwAv1CdfContext`, `QwAv1DecoderState`, ... | unchanged |

The migrated reader pair also contained helpers with no call sites in this
codebase; `qwav1_bits_skip`, `qwav1_range_read_signed`,
`qwav1_range_read_golomb` and `qwav1_range_tell` were not carried into the
final tree.  All remaining reader entry points have callers in the decoder.

### 2.3 Decoder functions retained unchanged (behavioural parity)

`av1_read_sequence_header`, `av1_read_tile_info`, `av1_read_partition`,
`av1_decode_block`, `av1_read_coeffs_txb`, `av1_read_tx_size`,
`av1_predict_intra_block`, `av1_inverse_transform_add`,
`av1_inverse_transform_add_2d`, `av1_loop_filter`, `qwav1_cdef_apply`,
`av1_lr_apply`, `av1_read_lr_units`, palette/CFL/filter-intra helpers.
All were moved under the new `qwav1_`/`av1_` names; only the fixes listed in
§3 changed behaviour.

### 2.4 Colour conversion (from `image_avif.c`)

| Old function | New function |
|---|---|
| `avif_convert_identity` | `av1_color_identity` in `src/av1_color.c` |
| `avif_convert_yuv` | `av1_color_yuv` in `src/av1_color.c` |
| `clip` (static) | `av1_color_clip` |
| (new) | `qwav1_color_yuv_to_rgb8`, `qwav1_color_rgb8_to_yuv8` (RGB -> YUV for the encoder) |

`qwimage_avif_decode_page`'s HEIF extraction and status mapping were replaced
by the public `qwav1_decode`; HEIF extraction is the container layer's
responsibility.

## 3. Deliberate decoder fixes made during migration

The migrated decoder was validated against the 12 independent fixtures
(byte-exact RGB) and against libaom-encoded non-aligned streams in offline
cross-checks.  The following behavioural fixes were required so the standalone
decoder matches the AV1 specification and reference decoders on edge cases:

1. **Mode-info padding** (`av1_header.c`): `mi_cols`/`mi_rows` are now
   `2 * ((frame_dim + 7) >> 3)` (AV1 §5.9.5) instead of `ceil(dim/4)`.
2. **Identity colour config** (`av1_header.c`): `separate_uv_delta_q` is read
   for the 4:4:4 identity branch too (AV1 §5.5.2), confirmed against all
   identity fixtures (all have a trailing zero bit before film grain).
3. **Padded frame buffers** (`av1_tile.c`): planes are padded to 64-sample
   boundaries; overhanging transform blocks are reconstructed in full so they
   can serve as intra-prediction references (AV1 §5.9.5/§7.11.2).
4. **Intra prediction reference bounds** (`av1_predict.c`): reference samples
   read reconstructed overhang pixels up to the padded boundary instead of
   clamping to the visible edge.
5. **Full transform-block reconstruction** (`av1_txfm.c`): the 2D inverse
   transform writes the complete block (including overhang) instead of only
   visible pixels; the raw inverse transform is exposed internally
   (`qwav1_inverse_transform_2d_raw`) so the encoder can derive a matching
   forward basis.
6. **CDEF output buffer** (`av1_cdef.c`): CDEF writes complete 8x8 (4x4
   chroma) blocks into a padded output buffer; the original tight buffer
   overflowed for non-multiple-of-8 frames.  Partial blocks at frame edges use
   an edge-extended copy for the direction search.
7. **Chroma reference availability** (`av1_tile.c`): `have_above_right` /
   `have_below_left` for chroma blocks are derived in chroma geometry and
   mapped through the luma mode-info grid; the old luma-space comparison
   produced wrong directional-chroma predictions at frame edges.
8. **Public API additions**: 10/12-bit, profile 2, monochrome, multi-tile,
   super-resolution and inter-frame rejection in `av1_api.c`; exact status
   codes instead of a single failure boolean.

These fixes are covered by `test_known_decode` (12 fixtures), `test_roundtrip`
(encoder/decoder edge sizes) and `test_negative`; the non-aligned libaom
cross-check is recorded in the release verification report.

## 4. New encoder map

The encoder has no Image predecessor.  It was initially one file
(`src/av1_enc.c`, commit `2e54e62d85c0eee8752a928839599d59033f49b7`) and was
split by responsibility on 2026-12-16; the public
API and emitted bitstreams are unchanged.  It implements:

| Function | Purpose |
|---|---|
| `renc_*` (`renc_init`, `renc_symbol`, `renc_bool`, `renc_bit`, `renc_golomb`, `renc_finish`) | arithmetic encoder inverse of `qwav1_range_*` |
| `enc_fwht4x4`, `enc_wht4_1d` | exact forward 4x4 WHT inverse of `av1_iwht4x4_16_add` |
| `enc_prepare_dct_basis`, `enc_forward_dct` | forward DCT derived from the decoder's inverse transform |
| `enc_coeffs_txb`, `enc_coeff_br`, `enc_get_txb_context` | coefficient syntax/contexts mirroring `av1_read_coeffs_txb` |
| `enc_block`, `enc_partition` | block and partition syntax; DC prediction; reconstruction via the migrated predictor/inverse transform |
| `enc_write_sequence_header`, `enc_write_frame_header`, `enc_write_obu` | reduced still-picture headers and OBU framing |
| `qwav1_encode_image` | internal entry called by `qwav1_encode` |

The encoder deliberately uses the decoder's own predictor and inverse
transform for reconstruction, so encoder/decoder reconstruction cannot drift.
The encoder's binary matches the decoder on every symbol, including the
coefficient-context rule that the decoder stores `min(level, 15)` before the
Golomb remainder is added.

### 4.1 Encoder split map (2026-12-16)

Original `src/av1_enc.c` = 1896 physical lines / 67,044 bytes (1788 non-empty
lines) exceeded the 1500-line hard limit.  It was split along existing
responsibilities; no code was rewritten, reordered across responsibilities,
or padded.  Each unit is below the 800-line reporting threshold:

| New file | Lines / bytes | Moved from old `av1_enc.c` (functions) |
|---|---|---|
| `src/av1_enc_internal.h` | 155 / 5,666 | type/constant/prototype declarations extracted from the old file's structs (`QwAv1Buf`, `QwAv1RangeEncoder`, `QwAv1DctBasis`, `QwAv1EncBlockInfo`, `QwAv1Encoder`) |
| `src/av1_enc_obu.c` | 264 / 7,936 | byte buffer (`enc_buf_*`), bit writer (`bw_*`), `enc_bits_needed`, `enc_tile_log2`, `enc_write_sequence_header`, `enc_write_frame_header`, `enc_write_obu` |
| `src/av1_enc_range.c` | 147 / 3,996 | arithmetic range encoder (`enc_ilog`, `renc_emit`, `renc_init`, `renc_update`, `renc_symbol`, `renc_bool`, `renc_bit`, `renc_golomb`, `renc_finish`) |
| `src/av1_enc_transform.c` | 158 / 5,232 | `enc_wht4_1d`, `enc_fwht4x4`, `enc_dct_basis_free`, `enc_prepare_dct_basis`, `enc_round_div`, `enc_forward_dct` |
| `src/av1_enc_coeff.c` | 453 / 16,621 | coefficient contexts (`enc_clip3` ... `enc_get_txb_context`) and coefficient syntax (`enc_coeff_br`, `enc_write_golomb`, `enc_coeffs_txb`) |
| `src/av1_enc_frame.c` | 543 / 21,852 | partition helpers (`enc_partition_*`, `enc_gather_*`), block/context helpers (`enc_block_at`, `enc_set_entropy_contexts`, `enc_reset_entropy_context`, `enc_set_partition_context`, `enc_update_partition_context`, `enc_partition_context`), `QwAv1TxRec`, `enc_plane_tx_size`, `enc_store_block`, `enc_block`, `enc_partition` |
| `src/av1_enc.c` | 291 / 10,357 | entry orchestration: `encoder_free`, `encoder_alloc`, `qwav1_encode_image` |

Only mechanical changes accompanied the move: internal helper linkage changed
from file-local `static` to internal non-static for cross-unit calls (all
declared in `av1_enc_internal.h`, hidden in shared builds), per-unit includes
and file headers were added, the unused `recon[3]` field and unused
`QWAV1_ENC_ONE` macro were dropped, and the unused expression
`QWAV1_TX_SIZES_ALL * 0 + 64` in `QwAv1TxRec` became `64`.  Equivalence was
checked by byte-comparing base-vs-split encoder output for 24 RGB and 8 YUV
encode cases and 12 fixture decodes (all identical; recorded in the release
verification report).

## 5. Table provenance check

- All constant tables (`av1_cdf_*`, `av1_common_tables.c`, `av1_scan_*`,
  `av1_txfm_tables.c`, `av1_iwt_matrix_levels_*.c`, `av1_qm_tables.c`,
  `av1_pred_tables.c`, `av1_txb_tables.c`, quantiser look-ups in
  `av1_tables.c`) were migrated verbatim from the Image AV1 family.
- Image's generators (`tools/gen_av1_tables.py`, `gen_av1_pred_tables.py`,
  `gen_av1_txfm_tables.py`) documented that these are **normative AV1
  specification constants**, transcribed from the specification / libaom
  reference tree (BSD-2-Clause, AOM contributors).  No libaom source code is
  compiled or linked.  Attribution and per-file origin are recorded in
  `THIRD_PARTY_NOTICES.md`.
- The generator scripts and any external reference tools used during
  development are **not** part of this repository, the build or the tests.
- The 12 test streams and reference RGB24 files come from the Image fixture
  corpus (independent encoders: libaom, rav1e, SVT-AV1); see
  `tests/data/known/PROVENANCE.md`.
