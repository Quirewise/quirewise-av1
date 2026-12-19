cmake_minimum_required(VERSION 3.16)

project(quirewise-av1
    VERSION 0.1.0
    DESCRIPTION "Quirewise AV1 image-frame codec (standalone C11)"
    LANGUAGES C)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(CTest)

option(QUIREWISE_AV1_BUILD_SHARED "Build the shared library" ON)
option(QUIREWISE_AV1_BUILD_STATIC "Build the static library" ON)
option(QUIREWISE_AV1_BUILD_EXAMPLES "Build the example programs" ON)
option(QUIREWISE_AV1_BUILD_TESTS "Build the test suite" ON)
option(QUIREWISE_AV1_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)

if(NOT QUIREWISE_AV1_BUILD_SHARED AND NOT QUIREWISE_AV1_BUILD_STATIC)
    message(FATAL_ERROR "At least one of QUIREWISE_AV1_BUILD_STATIC / QUIREWISE_AV1_BUILD_SHARED must be ON")
endif()

set(QUIREWISE_AV1_SOURCES
    src/av1_api.c
    src/av1_bits.c
    src/av1_cdef.c
    src/av1_cdf_coeff_base_highq_tables.c
    src/av1_cdf_coeff_base_lowq_tables.c
    src/av1_cdf_coeff_eob_tables.c
    src/av1_cdf_coeff_syntax_tables.c
    src/av1_cdf_mode_tables.c
    src/av1_cdf_palette_tables.c
    src/av1_color.c
    src/av1_common_tables.c
    src/av1_enc.c
    src/av1_enc_coeff.c
    src/av1_enc_frame.c
    src/av1_enc_obu.c
    src/av1_enc_range.c
    src/av1_enc_transform.c
    src/av1_header.c
    src/av1_iscan_tables.c
    src/av1_iwt_matrix_levels_00_01.c
    src/av1_iwt_matrix_levels_02_03.c
    src/av1_iwt_matrix_levels_04_05.c
    src/av1_iwt_matrix_levels_06_07.c
    src/av1_iwt_matrix_levels_08_09.c
    src/av1_iwt_matrix_levels_10_11.c
    src/av1_iwt_matrix_levels_12_13.c
    src/av1_iwt_matrix_levels_14.c
    src/av1_loop_restore.c
    src/av1_loopfilter.c
    src/av1_mv.c
    src/av1_pred_tables.c
    src/av1_predict.c
    src/av1_qm_tables.c
    src/av1_residual.c
    src/av1_scan_orders.c
    src/av1_scan_tables.c
    src/av1_tables.c
    src/av1_tile.c
    src/av1_transform.c
    src/av1_txb_tables.c
    src/av1_txfm.c
    src/av1_txfm_tables.c
)

set(QUIREWISE_AV1_PUBLIC_HEADERS
    include/quirewise/av1/av1.h
)

set(QUIREWISE_AV1_INTERNAL_HEADERS
    src/av1_bits.h
    src/av1_cdf_tables_private.h
    src/av1_color.h
    src/av1_common.h
    src/av1_common_tables.h
    src/av1_decoder.h
    src/av1_enc.h
    src/av1_enc_internal.h
    src/av1_internal.h
    src/av1_mv.h
    src/av1_pred_tables.h
    src/av1_qm_tables.h
    src/av1_qm_tables_private.h
    src/av1_scan_tables.h
    src/av1_scan_tables_private.h
    src/av1_tables.h
    src/av1_tile_private.h
    src/av1_txb_tables.h
    src/av1_txfm_tables.h
)

function(quirewise_av1_apply_flags target)
    set_target_properties(${target} PROPERTIES
        C_STANDARD 11
        C_STANDARD_REQUIRED ON
        C_EXTENSIONS OFF
        POSITION_INDEPENDENT_CODE ON)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /utf-8)
        if(QUIREWISE_AV1_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE /WX)
        endif()
    else()
        target_compile_options(${target} PRIVATE
            -Wall -Wextra -Wpedantic -Wshadow -Wstrict-prototypes
            -Wmissing-prototypes -Wold-style-definition)
        if(QUIREWISE_AV1_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE -Werror)
        endif()
    endif()
endfunction()

# ------------------------------------------------------------------
# Static library (Quirewise::av1)
# ------------------------------------------------------------------
set(QUIREWISE_AV1_STATIC_TARGET "")
if(QUIREWISE_AV1_BUILD_STATIC)
    add_library(quirewise-av1 STATIC ${QUIREWISE_AV1_SOURCES})
    add_library(Quirewise::av1 ALIAS quirewise-av1)
    set(QUIREWISE_AV1_STATIC_TARGET quirewise-av1)
    set_target_properties(quirewise-av1 PROPERTIES
        OUTPUT_NAME quirewise-av1
        EXPORT_NAME av1
        VERSION ${PROJECT_VERSION}
        SOVERSION ${PROJECT_VERSION_MAJOR})
    target_compile_definitions(quirewise-av1 PUBLIC QWAV1_STATIC)
    target_include_directories(quirewise-av1
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src)
    quirewise_av1_apply_flags(quirewise-av1)
    if(NOT WIN32)
        target_link_libraries(quirewise-av1 PUBLIC m)
    endif()
endif()

# ------------------------------------------------------------------
# Shared library (Quirewise::av1-shared)
# ------------------------------------------------------------------
set(QUIREWISE_AV1_SHARED_TARGET "")
if(QUIREWISE_AV1_BUILD_SHARED)
    add_library(quirewise-av1-shared SHARED ${QUIREWISE_AV1_SOURCES})
    add_library(Quirewise::av1-shared ALIAS quirewise-av1-shared)
    set(QUIREWISE_AV1_SHARED_TARGET quirewise-av1-shared)
    set_target_properties(quirewise-av1-shared PROPERTIES
        OUTPUT_NAME quirewise-av1
        ARCHIVE_OUTPUT_NAME quirewise-av1-shared
        EXPORT_NAME av1-shared
        VERSION ${PROJECT_VERSION}
        SOVERSION ${PROJECT_VERSION_MAJOR}
        C_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON)
    target_compile_definitions(quirewise-av1-shared PRIVATE QWAV1_BUILDING_SHARED)
    target_include_directories(quirewise-av1-shared
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/src)
    quirewise_av1_apply_flags(quirewise-av1-shared)
    if(NOT WIN32)
        target_link_libraries(quirewise-av1-shared PUBLIC m)
    endif()
    # Reproducible shared binaries: omit toolchain build timestamps so two
    # builds from the same inputs produce byte-identical archives.
    if(MINGW)
        target_link_options(quirewise-av1-shared PRIVATE "-Wl,--no-insert-timestamp")
    elseif(MSVC)
        target_link_options(quirewise-av1-shared PRIVATE "/Brepro")
    endif()
    if(WIN32)
        set_target_properties(quirewise-av1-shared PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/bin")
    endif()
endif()

# ------------------------------------------------------------------
# Install / CMake package
# ------------------------------------------------------------------
set(QUIREWISE_AV1_EXPORT_TARGETS "")
if(QUIREWISE_AV1_STATIC_TARGET)
    list(APPEND QUIREWISE_AV1_EXPORT_TARGETS quirewise-av1)
endif()
if(QUIREWISE_AV1_SHARED_TARGET)
    list(APPEND QUIREWISE_AV1_EXPORT_TARGETS quirewise-av1-shared)
endif()
install(TARGETS ${QUIREWISE_AV1_EXPORT_TARGETS}
    EXPORT QuirewiseAv1Targets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(FILES ${QUIREWISE_AV1_PUBLIC_HEADERS}
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/quirewise/av1)
install(FILES
    LICENSE
    README.md
    THIRD_PARTY_NOTICES.md
    docs/CAPABILITY-MATRIX.md
    docs/MIGRATION.md
    DESTINATION ${CMAKE_INSTALL_DOCDIR})

configure_package_config_file(
    cmake/QuirewiseAv1Config.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/QuirewiseAv1Config.cmake"
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/QuirewiseAv1)
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/QuirewiseAv1ConfigVersion.cmake"
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion)
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/QuirewiseAv1Config.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/QuirewiseAv1ConfigVersion.cmake"
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/QuirewiseAv1)
install(EXPORT QuirewiseAv1Targets
    NAMESPACE Quirewise::
    FILE QuirewiseAv1Targets.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/QuirewiseAv1)

# ------------------------------------------------------------------
# Examples
# ------------------------------------------------------------------
if(QUIREWISE_AV1_BUILD_EXAMPLES)
    add_executable(qwav1_encode_demo examples/encode_demo.c)
    if(QUIREWISE_AV1_STATIC_TARGET)
        target_link_libraries(qwav1_encode_demo PRIVATE Quirewise::av1)
    else()
        target_link_libraries(qwav1_encode_demo PRIVATE Quirewise::av1-shared)
    endif()
    add_executable(qwav1_decode_demo examples/decode_demo.c)
    if(QUIREWISE_AV1_STATIC_TARGET)
        target_link_libraries(qwav1_decode_demo PRIVATE Quirewise::av1)
    else()
        target_link_libraries(qwav1_decode_demo PRIVATE Quirewise::av1-shared)
    endif()
endif()

# ------------------------------------------------------------------
# Tests
# ------------------------------------------------------------------
if(BUILD_TESTING AND QUIREWISE_AV1_BUILD_TESTS AND QUIREWISE_AV1_STATIC_TARGET)
    add_subdirectory(tests)
endif()
