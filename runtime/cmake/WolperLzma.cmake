# Raw LZMA1 from liblzma (ext/xz), built only for products that link it.
if(NOT TARGET WolperLzma)
    set(WOLPER_LZMA_ROOT "${WOLPER_RUNTIME_ROOT}/ext/xz/src/liblzma")
    add_library(WolperLzma STATIC EXCLUDE_FROM_ALL
        "${WOLPER_LZMA_ROOT}/check/crc32_table.c"
        "${WOLPER_LZMA_ROOT}/common/common.c"
        "${WOLPER_LZMA_ROOT}/common/filter_buffer_decoder.c"
        "${WOLPER_LZMA_ROOT}/common/filter_buffer_encoder.c"
        "${WOLPER_LZMA_ROOT}/common/filter_common.c"
        "${WOLPER_LZMA_ROOT}/common/filter_decoder.c"
        "${WOLPER_LZMA_ROOT}/common/filter_encoder.c"
        "${WOLPER_LZMA_ROOT}/lz/lz_decoder.c"
        "${WOLPER_LZMA_ROOT}/lz/lz_encoder.c"
        "${WOLPER_LZMA_ROOT}/lz/lz_encoder_mf.c"
        "${WOLPER_LZMA_ROOT}/lzma/fastpos_table.c"
        "${WOLPER_LZMA_ROOT}/lzma/lzma_decoder.c"
        "${WOLPER_LZMA_ROOT}/lzma/lzma_encoder.c"
        "${WOLPER_LZMA_ROOT}/lzma/lzma_encoder_optimum_fast.c"
        "${WOLPER_LZMA_ROOT}/lzma/lzma_encoder_optimum_normal.c"
        "${WOLPER_LZMA_ROOT}/lzma/lzma_encoder_presets.c"
        "${WOLPER_LZMA_ROOT}/rangecoder/price_table.c")
    target_include_directories(WolperLzma
        PUBLIC "${WOLPER_LZMA_ROOT}/api"
        PRIVATE "${WOLPER_RUNTIME_ROOT}/ext/xz" "${WOLPER_RUNTIME_ROOT}/ext/xz/src/common"
            "${WOLPER_LZMA_ROOT}/check" "${WOLPER_LZMA_ROOT}/common" "${WOLPER_LZMA_ROOT}/delta"
            "${WOLPER_LZMA_ROOT}/lz" "${WOLPER_LZMA_ROOT}/lzma" "${WOLPER_LZMA_ROOT}/rangecoder"
            "${WOLPER_LZMA_ROOT}/simple")
    target_compile_definitions(WolperLzma PUBLIC LZMA_API_STATIC PRIVATE HAVE_CONFIG_H)
    if(MSVC)
        target_compile_options(WolperLzma PRIVATE /W0)
        set_target_properties(WolperLzma PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded")
    else()
        target_compile_options(WolperLzma PRIVATE -w)
    endif()
    set_target_properties(WolperLzma PROPERTIES FOLDER "Wolper/Dependencies")
endif()
