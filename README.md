# quirewise-av1

Standalone C11 AV1 image-frame codec for Quirewise: encodes and decodes AV1
still-image bitstreams (raw OBU streams as carried by AVIF/HEIF or stored as
`.obu` files).  It is self-contained: no dependency on Quirewise Image, PDF,
SDK, CLI, another Quirewise library or any third-party codec is needed to
build, link or run it.

| | |
|---|---|
| Version | `0.1.0` |
| ABI | `1` (`qwav1_abi_version()`) |
| Language | C11, no compiler extensions, C standard library + libm |
| Licence | Apache-2.0 (Quirewise); constant tables attribution in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) |
| Status | 8-bit static frames: decode + real encode; first release (`0.1.0`) |

See [docs/CAPABILITY-MATRIX.md](docs/CAPABILITY-MATRIX.md) for the complete
standard-coverage matrix with test coverage, and
[docs/MIGRATION.md](docs/MIGRATION.md) for the mapping from the Quirewise
Image AV1 implementation.

Status words in this README map to the five capability states used by the
matrix: implemented, tested = 已实现并实测; implemented, untested/unverified =
已实现未实测; probe only = 仅探测; unsupported = 不支持; placeholder = 占位.
N/A means not applicable, not a sixth state.

## What is covered

| Capability | Status |
|---|---|
| Probe raw OBU stream | implemented, tested |
| Parse sequence/frame headers and stream metadata | implemented, tested |
| Decode 8-bit intra key frame, single tile, profile 0 (4:2:0) | implemented, tested (4 fixtures) |
| Decode 8-bit intra key frame, single tile, profile 1 (4:4:4) | implemented, tested (8 fixtures) |
| Decode 4:4:4 identity (GBR) and YCbCr matrix 1/6/2 (BT.601/BT.709; full/limited range) | implemented, tested |
| Decode tools: intra prediction (DC/V/H/directional/smooth/Paeth), CFL, palette, filter-intra, DCT/ADST/identity, deblocking, CDEF, loop restoration | migrated first-party implementation; fixture RGB matches are end-to-end, while CFL/palette/filter-intra are marked 已实现未实测 in the capability matrix because their individual paths are not counted by fixtures |
| Decode 10/12-bit, monochrome, profile 2, 4:2:2, multiple tiles, super-resolution, inter frames | rejected with documented status codes |
| Encode 8-bit intra key frame, single tile, 4:2:0 or 4:4:4 | implemented, tested |
| Lossless encode (`qindex == 0`, 4x4 reversible WHT) | implemented, tested (bit-exact planes; RGB24 exact via 4:4:4 identity) |
| Lossy encode (`qindex 1..255`, DCT 4x4/8x8, DC prediction) | implemented, tested against registered distortion bounds |
| Animation / multi-frame / multi-page | not applicable (still image frame codec; container and animation handling live outside this library) |
| Independent external-decoder cross-check | performed offline with ffmpeg 7.1.1 (libdav1d); see the capability matrix and verification notes; not part of the build or tests |

## Source layout

| Path | Responsibility |
|---|---|
| `include/quirewise/av1/av1.h` | public C11 API and contracts |
| `src/av1_*.c,h` (excluding `av1_enc*`) | migrated AV1 decoder, bit/range readers, public API, colour conversion |
| `src/av1_enc.c` | encoder entry orchestration (allocation, tile loop, OBU assembly) |
| `src/av1_enc_obu.c` | byte buffer, bit writer, sequence/frame headers, OBU framing |
| `src/av1_enc_range.c` | arithmetic range encoder |
| `src/av1_enc_transform.c` | forward WHT/DCT and DCT basis |
| `src/av1_enc_coeff.c` | coefficient contexts and transform-block coefficient syntax |
| `src/av1_enc_frame.c` | partition tree, block syntax, DC prediction and reconstruction |
| `src/av1_enc_internal.h` | internal encoder state and cross-unit contracts (not installed) |
| `tests/` | API, known-corpus, negative, structure and round-trip tests; `tests/consumer/` |
| `tools/` | checksum helper, install/consume verifier, release packager and verifier, fixture extraction |

Every tracked source/header file is at most 1500 lines and 96 KiB (the
project source-size limits); the encoder split is recorded in
[docs/MIGRATION.md](docs/MIGRATION.md) §4.1.  The unsupported-but-planned
standard features are kept in the follow-up extension list in
[docs/CAPABILITY-MATRIX.md](docs/CAPABILITY-MATRIX.md).

## Build, test and install

Requirements: CMake >= 3.16, a C11 compiler (GCC, Clang or MSVC), and a
POSIX shell or PowerShell.  Python 3 is only needed for the packaging
helpers (`tools/sha256sums.py`, `tools/make_release.py`) and the fixture
extraction tool; the libraries and tests do not need Python.

```powershell
# Configure, build and test (static library + shared library + examples)
cmake -S . -B build-av1 -G Ninja `
    -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build-av1
ctest --test-dir build-av1 --output-on-failure

# Install the static and shared variants into separate clean prefixes
cmake -S . -B build-static -G Ninja `
    -DCMAKE_BUILD_TYPE=Release -DQUIREWISE_AV1_BUILD_SHARED=OFF
cmake --build build-static
ctest --test-dir build-static --output-on-failure
cmake --install build-static --prefix out\av1-static

cmake -S . -B build-shared -G Ninja `
    -DCMAKE_BUILD_TYPE=Release -DQUIREWISE_AV1_BUILD_STATIC=OFF
cmake --build build-shared
cmake --install build-shared --prefix out\av1-shared

# Checksums and verification
python tools\sha256sums.py generate out\av1-static
python tools\sha256sums.py verify out\av1-static

# One-shot install/consume verification: builds, tests, installs both
# prefixes, builds and runs a minimal consumer against each, verifies
# checksums and rejects a tampered package.  Work files default to
# release-work/install-check; override with -WorkDir.
powershell -NoProfile -ExecutionPolicy Bypass -File tools\verify-install.ps1

# Build the release set (source, static, shared, headers, CMake package,
# SHA256SUMS) and verify it, including a tamper test and a clean rebuild
# from the source archive.
python tools\make_release.py --work release-work --dist dist
python tools\make_release.py --verify --dist dist
```

CMake options:

| Option | Default | Meaning |
|---|---|---|
| `QUIREWISE_AV1_BUILD_STATIC` | `ON` | Build `Quirewise::av1` (static archive) |
| `QUIREWISE_AV1_BUILD_SHARED` | `ON` | Build `Quirewise::av1-shared` (DLL/SO) |
| `QUIREWISE_AV1_BUILD_EXAMPLES` | `ON` | Build `qwav1_encode_demo` / `qwav1_decode_demo` |
| `QUIREWISE_AV1_BUILD_TESTS` | `ON` | Build the test suite (requires static build + `BUILD_TESTING`) |
| `QUIREWISE_AV1_WARNINGS_AS_ERRORS` | `OFF` | Turn compiler warnings into errors |

Installed layout (per prefix):

```
bin/    libquirewise-av1.dll (Windows shared)           [shared only]
lib/    libquirewise-av1.a, libquirewise-av1-shared.dll.a / .so   [per variant]
include/quirewise/av1/av1.h
lib/cmake/QuirewiseAv1/QuirewiseAv1Config.cmake, Targets, Version
share/doc/quirewise-av1/{README,LICENSE,THIRD_PARTY_NOTICES,CAPABILITY-MATRIX,MIGRATION}.md
SHA256SUMS
```

### Consuming the installed package

A consumer only needs the public header and the installed CMake package:

```cmake
find_package(QuirewiseAv1 0.1 CONFIG REQUIRED)
add_executable(app main.c)
target_link_libraries(app PRIVATE Quirewise::av1)          # static
# target_link_libraries(app PRIVATE Quirewise::av1-shared) # shared
```

Then configure with `-DCMAKE_PREFIX_PATH=<prefix>`.  `tests/consumer/` is a
complete minimal example used by the verification script; it links against
the installed artifacts only (no source-tree include, no Image/PDF/SDK/CLI).

For direct C callers, link `libquirewise-av1.a` and define `QWAV1_STATIC`
when compiling against the static archive on Windows; the imported CMake
target adds this definition automatically.  For the shared library do not
define `QWAV1_STATIC` (nor `QWAV1_BUILDING_SHARED`, which is only for building
the library).

## Public API and contracts

The full contract is documented in
[include/quirewise/av1/av1.h](include/quirewise/av1/av1.h).  Summary:

```c
#include <quirewise/av1/av1.h>

QwAv1EncodeOptions opts = QWAV1_ENCODE_OPTIONS_INIT; /* qindex 80 */
opts.qindex = 0;                                    /* lossless */
uint8_t *obu = NULL; size_t obu_size = 0;
qwav1_encode_rgb8(rgb, rgb_size, width, height, &opts, &obu, &obu_size);

QwAv1StreamInfo info; memset(&info, 0, sizeof info);
info.struct_size = sizeof info;
qwav1_parse(obu, obu_size, &info);

uint8_t *decoded = NULL; int32_t w = 0, h = 0;
qwav1_decode_rgb8(obu, obu_size, &decoded, &w, &h);
qwav1_buffer_free(decoded);
qwav1_buffer_free(obu);
```

- **Status codes**: all functions returning `int` use the `QwAv1Status` enum:
  `0` success, negative errors.  `qwav1_status_string()` names every code.
  `qwav1_probe()` returns `1`/`0`.
- **Error contract**: `QWAV1_ERR_INVALID_ARGUMENT`, `OUT_OF_MEMORY`,
  `MALFORMED`, `TRUNCATED`, `UNSUPPORTED_BIT_DEPTH`, `UNSUPPORTED_PROFILE`,
  `UNSUPPORTED_FEATURE`, `LIMIT_EXCEEDED`, `BUFFER_TOO_SMALL`, `INTERNAL`.
  On failure, decode/encode outputs are left zeroed/NULL and no allocation is
  retained.
- **Ownership**: images returned by `qwav1_decode()` own their plane buffers
  and are released with `qwav1_image_free()`.  Images passed to
  `qwav1_encode()` are borrowed and never modified.  Buffers returned by
  `qwav1_decode_rgb8()`, `qwav1_encode()` and `qwav1_encode_rgb8()` are
  released with `qwav1_buffer_free()`.
- **ABI/versioning**: `QWAV1_VERSION_*`, `QWAV1_ABI_VERSION` in the header;
  `qwav1_version_string()` and `qwav1_abi_version()` at runtime.
  `QwAv1StreamInfo` and `QwAv1EncodeOptions` carry `struct_size` for
  forward-compatible extension.
- **Threading**: calls are independent; no global mutable state is shared
  between images.  Concurrent calls must not share the same output object or
  borrow the same mutable image buffer.  `qwav1_probe`, `qwav1_parse`,
  `qwav1_decode*` may be called concurrently on different inputs.

### Colour conversion

`qwav1_decode_rgb8()` and `qwav1_yuv_to_rgb8()` reproduce the Quirewise AVIF
front-end rules byte-for-byte:

- `matrix_coefficients == 0` (4:4:4 identity): plane 0 = green, plane 1 =
  blue, plane 2 = red; output RGB is the exact permutation.
- Otherwise BT.709 (`matrix` 1, 9, 10) or BT.601 (all other values),
  full-range and limited-range paths, with the 13-bit fixed-point tables and
  truncation rules of the migrated implementation.
- Monochrome input would replicate luma, but monochrome streams are currently
  rejected at decode, so this path is not reachable through the public decode
  entry point.

`qwav1_encode_rgb8()` converts RGB24 to YCbCr as follows:

- `qindex == 0`: 4:4:4 identity (G=plane 0, B=plane 1, R=plane 2), full range;
  lossless round-trip reproduces the RGB bytes exactly.
- `qindex > 0`: 4:2:0 full-range BT.601 by default; `options->subsampling = 2`
  selects 4:4:4; `options->matrix_coefficients` selects the matrix (0 only
  with 4:4:4 full range).

### Encoding subset (0.1.0)

- 8-bit intra key frame (`still_picture=1`, reduced still-picture header),
  one tile, 64x64 superblocks, single OBU_SEQUENCE_HEADER + OBU_FRAME.
- Profile 0 (4:2:0) or profile 1 (4:4:4); YCbCr or GBR identity.
- Intra prediction: DC only.  Partitioning: down to 8x8 (4x4 at the mode-info
  edge).  No palette, CFL, filter-intra, intrabc, CDEF, loop filter or loop
  restoration.
- `qindex == 0`: lossless 4x4 reversible Walsh-Hadamard transform; decoded
  planes are bit-exact.
- `qindex 1..255`: DCT_DCT 4x4/8x8, `TX_MODE_LARGEST`, reduced tx set off,
  loop-filter levels 0, CDEF/restoration disabled by the sequence header.
- CDF updates disabled (`disable_cdf_update = 1`), so every symbol uses the
  normative initial CDFs; streams are deterministic.
- Limits: width <= 4096, height <= 4096, pixels <= 4096*2304, and the frame
  must fit one tile (`sb_cols * sb_rows <= 2304`).  Violations return
  `QWAV1_ERR_LIMIT_EXCEEDED`.

Registered lossy distortion bounds (enforced by `test_roundtrip`; measured on
the test patterns in that file at `qindex 80`):

- YUV 4:2:0 and 4:4:4: PSNR >= 30.0 dB, maximum absolute error <= 80.
- RGB 4:2:0 on gradient/ramp/edge-sized patterns: PSNR >= 20.0 dB (chroma
  subsampling dominates saturated edges).  RGB 4:4:4 checkerboard:
  PSNR >= 25.0 dB.
- Lossless: bit-exact (0 error).

Because the encoder uses DC-only prediction and no in-loop filters, lossy
PSNR is modest compared with a production AV1 encoder; the subset is
deliberately simple and fully verified rather than broad and unverified.

### Decoding subset and limitations (0.1.0)

Accepted: 8-bit intra-only key frames with one tile, profile 0 (4:2:0) or
profile 1 (4:4:4), reduced or non-reduced still-picture headers, including
frames whose dimensions are not multiples of 8 (frame buffers are padded to
64 samples).  All 12 known fixtures (dimensions are multiples of 8) match the
reference pixels exactly; for non-multiple-of-8 streams, frames without edge
CDEF/CFL match libdav1d exactly, while libaom streams that enable CDEF or CFL
on the right/bottom partial block may differ by small amounts at those edge
samples (observed <= 19 on a 30x22 stream; see the capability matrix).  The
encoder of this library never signals CDEF or CFL, so its own streams are not
affected.

Rejected explicitly (`qwav1_decode`):

| Input | Status |
|---|---|
| 10-bit / 12-bit stream | `QWAV1_ERR_UNSUPPORTED_BIT_DEPTH` |
| profile 2 (or any profile other than 0/1) | `QWAV1_ERR_UNSUPPORTED_PROFILE` |
| monochrome | `QWAV1_ERR_UNSUPPORTED_FEATURE` |
| more than one tile | `QWAV1_ERR_UNSUPPORTED_FEATURE` |
| super-resolution (`use_superres`) | `QWAV1_ERR_UNSUPPORTED_FEATURE` |
| inter / show-existing frames | `QWAV1_ERR_UNSUPPORTED_FEATURE` (parser rejects non-key frames) |
| dimensions over limit | `QWAV1_ERR_LIMIT_EXCEEDED` |
| malformed OBU/frame/tile data | `QWAV1_ERR_MALFORMED` |
| input ending inside an OBU/tile | `QWAV1_ERR_TRUNCATED` |

`allow_screen_content_tools`/`allow_intrabc` flags are parsed, and the
migrated intrabc reconstruction code is retained; the SVT fixtures carry the
flag and decode byte-exactly, but this release does not claim standalone
intrabc-block coverage (see the capability matrix).

The range decoder pads exhausted input with zeros (AV1 arithmetic coding has
no checksum), so arbitrary corruption inside a well-framed tile payload may
decode to an incorrect image instead of an error; framing/header corruption
is detected.  Use the parser + structural checks when integrity matters.

## Tests

| Test | Covers |
|---|---|
| `api` | version/ABI, status strings, invalid arguments, ownership helpers, option validation, limits, unsupported 4:2:2 input, missing planes, NULL options defaults |
| `known_decode` | 12 independent known streams from the Image repository: probe, parse metadata, full planar decode, YUV->RGB24 against the reference `.rgb24` (0 mismatches), identity YUV direct comparison, `decode_rgb8` equality |
| `negative` | truncated/invalid OBU framing, invalid profile, bit-depth mutation to 10-bit (`UNSUPPORTED_BIT_DEPTH`), crafted multi-tile / super-resolution / monochrome streams (`UNSUPPORTED_FEATURE`), zero-tile-data safety |
| `encode_structure` | OBU framing (type 1 + type 6, contiguous sizes, exact total length), parsed metadata for lossless/lossy/4:2:0/4:4:4, determinism, no state carry-over, compression vs raw size |
| `roundtrip` | lossless RGB24 exact (5x3, 17x13, 30x22, 32x24, 64x48, 256x256); lossless YUV 4:2:0/4:4:4 plane-exact; lossy YUV and RGB against the registered bounds |

Test corpus: `tests/data/known/` contains the AV1 OBU payloads extracted from
the AVIF fixtures in the Quirewise Image repository (`tests/data/formats`)
together with the reference RGB24 pixels recorded there.  The fixtures were encoded by
libaom, rav1e and SVT-AV1 before this repository existed; they are independent
of our encoder.  Extraction is reproducible with
`tools/extract_avif_payload.py`; the source and extracted SHA-256 digests are
listed in `tests/data/known/PROVENANCE.md`.

The tests never invoke an external codec.  During development the encoder was
additionally cross-checked offline with ffmpeg 7.1.1 (libdav1d): our lossless
and lossy 4:2:0/4:4:4 streams decode to byte-identical YUV between our decoder
and libdav1d, and our decoder was compared against libaom-encoded 30x22
streams (including non-multiple-of-8 dimensions).  Those runs are recorded in
the verification notes and release report, not as build dependencies.

## Release artifacts and checksums

`tools/make_release.py` builds both variants in clean directories, runs the
tests, installs two clean prefixes and produces the local release set:

| Artifact | Contents |
|---|---|
| `quirewise-av1-<version>-src.tar.gz` / `.zip` | tracked sources from `git archive HEAD` (requires a clean tree) |
| `quirewise-av1-<version>-<platform>-static.tar.gz` / `.zip` | static library, public header, CMake package, documentation and an inner `SHA256SUMS` |
| `quirewise-av1-<version>-<platform>-shared.tar.gz` / `.zip` | shared library (DLL/SO), import library where applicable, public header, CMake package, documentation and an inner `SHA256SUMS` |
| `quirewise-av1-<version>-headers.tar.gz` / `.zip` | public header with README, licence and notices |
| `quirewise-av1-<version>-cmake.tar.gz` / `.zip` | `QuirewiseAv1` CMake package files with README and licence |
| `SHA256SUMS` | outer manifest covering every archive in the release directory |

Archives use fixed timestamps and sorted entries so a rebuild from the same
inputs is reproducible.  `--verify` checks the outer manifest (missing, extra
or modified files are rejected), checks each archive's inner manifest, scans
the extracted trees for internal/transient paths and bytecode caches, rebuilds
and runs the test suite from the source archive in a clean directory, and
builds and runs the minimal consumer against the extracted static and shared
packages.  It also copies the release directory, flips one byte in an archive
and confirms that verification fails.  The default work and output directories
are `release-work` and `dist`; pass `--work` / `--dist` to place them
elsewhere.  `tools/sha256sums.py generate|verify <dir>` remains available for
checking any installed prefix.

`verify` fails on any missing, extra or modified file (also exercised by
`tools/verify-install.ps1` with a tampered copy).  `tools/verify-install.ps1`
also checks that the static prefix contains no shared library and the shared
prefix no static archive.

## CI

`.github/workflows/ci.yml` runs on Ubuntu (GCC) and Windows (MSVC): configure,
build and test the static variant, build the shared variant, install both into
clean prefixes, verify `SHA256SUMS`, build and run
`tests/consumer/` against each installed prefix, and build and verify the
release set.  The workflow uses only files in this repository.  The
Windows/Linux CI runs have not been executed from this workstation; local
verification was performed on Windows x64 + GCC 15.2 (see the capability
matrix).

## Platform matrix (0.1.0)

| Platform / toolchain | Build | Tests | Install + consumer | Release set | Status |
|---|---|---|---|---|---|
| Windows x64, GCC 15.2 (MSYS2), CMake 3.29, Ninja | yes | 5/5 | static + shared, `find_package`, SHA256SUMS | 6 classes, verify + tamper + source rebuild | verified locally |
| Linux x64, GCC, CMake | CI configured | CI configured | CI configured | CI configured | not run from this workstation |
| Windows x64, MSVC | CMake flags prepared | CI configured | CI configured | not configured | not run from this workstation |

## Licence

Quirewise code is Apache-2.0-licensed (see [LICENSE](LICENSE)).  The normative AV1
constant tables were migrated from the Quirewise Image repository and are
attributed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
