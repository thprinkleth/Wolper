# Compiles selected sensitive, cold (not per-frame) sources through the Arkari
# OLLVM toolchain into a static library that links into the otherwise-MSVC
# product DLLs, so shipped code resists static cross-reference and call-graph
# recovery. The passes slow code down a lot, so hot per-frame code stays out. The
# gate is opt-in and OFF by default, so ordinary developer builds are
# unaffected. This module names no product; each product opts in from its own
# manifest.

# The gate also reads a WOLPER_OBFUSCATE environment variable so the release
# scripts can turn it on without a per-product build flag or edits to the
# shared build scripts.
if(DEFINED ENV{WOLPER_OBFUSCATE} AND NOT DEFINED WOLPER_OBFUSCATE)
    set(_wolper_obfuscate_default "$ENV{WOLPER_OBFUSCATE}")
else()
    set(_wolper_obfuscate_default OFF)
endif()
option(WOLPER_OBFUSCATE
    "Obfuscate sensitive product code with the Arkari toolchain"
    "${_wolper_obfuscate_default}")

set(_wolper_arkari_root_default "C:/tools/arkari")
if(DEFINED ENV{WOLPER_ARKARI_ROOT})
    set(_wolper_arkari_root_default "$ENV{WOLPER_ARKARI_ROOT}")
endif()
set(WOLPER_ARKARI_ROOT "${_wolper_arkari_root_default}" CACHE PATH
    "Root of the Arkari (OLLVM) toolchain used when WOLPER_OBFUSCATE is ON")

# Lets an external caller add translation units to the obfuscated set without
# editing any product manifest: each listed source is folded into the
# obfuscated library whose own sources sit in the same folder, and
# wolper_add_product() drops the same entries from that product's native
# sources so each unit is built once. The list names no product and is empty by
# default, so configured release builds are byte-for-byte unaffected.
set(WOLPER_OBF_EXTRA_SOURCES "" CACHE STRING
    "Extra source files to move into the obfuscated library (semicolon list)")

# Opt-in control-flow flattening, applied per translation unit on top of the
# shared obfuscation passes. Each entry names an obfuscated source by basename
# (with or without extension) or by full path; a matching source is additionally
# built with Arkari's -irobf-fla pass. The list names no product and is empty by
# default, so the default build adds no flattening and is byte-for-byte
# unaffected. Flattening is heavy per-function, so keep it off the per-frame
# render TUs and reserve it for cold code.
set(WOLPER_OBF_FLATTEN "" CACHE STRING
    "Obfuscated sources to also build with control-flow flattening -irobf-fla (semicolon list of basenames or paths)")

# Arkari indirection and encryption passes applied to every obfuscated source:
# indirect branch, indirect call and indirect global rewriting, plus string
# constant encryption. Integer and float constant encryption (-irobf-cie/-cfe)
# is NOT a shared flag: in this toolchain it crashes the Arkari code generator
# on several TUs, so enabling it globally breaks the obfuscated link. It is
# instead opt-in per source through the CONSTENC argument of
# wolper_add_obfuscated_lib(), so a product can turn it on for the specific cold
# TUs that carry sensitive numeric constants and tolerate the pass. Control-flow
# flattening (-irobf-fla) is likewise opt-in per source through WOLPER_OBF_FLATTEN
# or the FLATTEN argument of wolper_add_obfuscated_lib().
set(WOLPER_OBFUSCATION_FLAGS
    -mllvm -irobf
    -mllvm -irobf-indbr
    -mllvm -irobf-icall
    -mllvm -irobf-indgv
    -mllvm -irobf-cse)

if(WOLPER_OBFUSCATE)
    set(WOLPER_ARKARI_CLANG_CL "${WOLPER_ARKARI_ROOT}/bin/clang-cl.exe")
    if(NOT EXISTS "${WOLPER_ARKARI_CLANG_CL}")
        message(FATAL_ERROR
            "WOLPER_OBFUSCATE is ON but no clang-cl was found at "
            "'${WOLPER_ARKARI_CLANG_CL}'. Set WOLPER_ARKARI_ROOT.")
    endif()
    message(STATUS
        "Obfuscation ON: ${WOLPER_ARKARI_CLANG_CL}")
endif()

# Defines <target> for a set of sensitive sources. When WOLPER_OBFUSCATE is
# OFF this is an MSVC object library identical to how the sensitive backends
# are defined by hand: it reuses the runtime precompiled header, builds at
# /W4, and links WolperRuntime for its usage requirements. When ON, each
# source is compiled by the Arkari clang-cl into an object carrying the
# obfuscation passes, then the objects are archived by the host toolchain
# into a static library; clang-cl is MSVC-ABI compatible, so the objects and
# the STL types that cross the boundary link into the MSVC DLLs unchanged.
# DEFINITIONS reach every source in either case. PLAIN leaves the passes out:
# for public code, which has nothing to hide and runs faster from clang-cl than
# from MSVC.
function(wolper_add_obfuscated_lib TARGET)
    cmake_parse_arguments(ARG "PLAIN" "" "SOURCES;INCLUDE_DIRS;DEFINITIONS;CONSTENC;FLATTEN" ${ARGN})
    if(NOT ARG_SOURCES)
        message(FATAL_ERROR
            "wolper_add_obfuscated_lib(${TARGET}) requires SOURCES")
    endif()

    # Fold in any caller-supplied extra units (see WOLPER_OBF_EXTRA_SOURCES),
    # but only those that live beside this library's own sources, so the knob
    # stays local to one product's obfuscated set even when several products
    # define obfuscated libraries.
    set(_source_dirs)
    foreach(_source IN LISTS ARG_SOURCES)
        get_filename_component(_dir "${_source}" DIRECTORY)
        list(APPEND _source_dirs "${_dir}")
    endforeach()
    foreach(_extra IN LISTS WOLPER_OBF_EXTRA_SOURCES)
        get_filename_component(_extra_dir "${_extra}" DIRECTORY)
        if(_extra_dir IN_LIST _source_dirs AND NOT _extra IN_LIST ARG_SOURCES)
            list(APPEND ARG_SOURCES "${_extra}")
        endif()
    endforeach()

    if(NOT WOLPER_OBFUSCATE)
        add_library(${TARGET} OBJECT ${ARG_SOURCES})
        target_precompile_headers(${TARGET} REUSE_FROM WolperRuntime)
        target_compile_options(${TARGET} PRIVATE /W4)
        if(ARG_INCLUDE_DIRS)
            target_include_directories(${TARGET} PRIVATE ${ARG_INCLUDE_DIRS})
        endif()
        target_compile_definitions(${TARGET} PRIVATE ${ARG_DEFINITIONS})
        target_link_libraries(${TARGET} PUBLIC WolperRuntime)
        set_target_properties(${TARGET} PROPERTIES
            EXCLUDE_FROM_ALL TRUE
            FOLDER "Wolper/Dependencies")
        return()
    endif()

    set(_object_directory "${CMAKE_CURRENT_BINARY_DIR}/${TARGET}.obf")
    file(MAKE_DIRECTORY "${_object_directory}")

    # The compile flags and definitions come from WolperRuntime so the
    # obfuscated objects match the native ones. clang-cl cannot read the MSVC
    # precompiled header, so stdafx.h is force-included instead. The SDK
    # headers reach the runtime as a raw /external:I compile option rather than
    # an include directory, so they are added explicitly. VERBATIM escapes
    # quotes inside definitions so clang-cl sees the same string literals MSVC does.
    set(_include_flags
        "$<LIST:TRANSFORM,$<TARGET_PROPERTY:WolperRuntime,INTERFACE_INCLUDE_DIRECTORIES>,PREPEND,/I>")
    set(_definition_flags
        "$<LIST:TRANSFORM,$<TARGET_PROPERTY:WolperRuntime,INTERFACE_COMPILE_DEFINITIONS>,PREPEND,-D>")
    set(_extra_include_flags)
    foreach(_directory IN LISTS ARG_INCLUDE_DIRS)
        list(APPEND _extra_include_flags "/I${_directory}")
    endforeach()
    set(_extra_definition_flags)
    foreach(_definition IN LISTS ARG_DEFINITIONS)
        list(APPEND _extra_definition_flags "-D${_definition}")
    endforeach()

    set(_objects)
    foreach(_source IN LISTS ARG_SOURCES)
        get_filename_component(_name "${_source}" NAME_WE)
        get_filename_component(_basename "${_source}" NAME)
        set(_object "${_object_directory}/${_name}.obj")
        if(ARG_PLAIN AND NOT _source IN_LIST WOLPER_OBF_EXTRA_SOURCES)
            set(_action "Compiling")
            set(_source_flags)
        else()
            set(_action "Obfuscating")
            set(_source_flags ${WOLPER_OBFUSCATION_FLAGS})
        endif()
        set(_notes "")
        if(("${_source}" IN_LIST WOLPER_OBF_FLATTEN)
                OR ("${_basename}" IN_LIST WOLPER_OBF_FLATTEN)
                OR ("${_name}" IN_LIST WOLPER_OBF_FLATTEN)
                OR ("${_source}" IN_LIST ARG_FLATTEN)
                OR ("${_basename}" IN_LIST ARG_FLATTEN)
                OR ("${_name}" IN_LIST ARG_FLATTEN))
            list(APPEND _source_flags -mllvm -irobf-fla)
            string(APPEND _notes " (flattened)")
        endif()
        if(("${_source}" IN_LIST ARG_CONSTENC)
                OR ("${_basename}" IN_LIST ARG_CONSTENC)
                OR ("${_name}" IN_LIST ARG_CONSTENC))
            list(APPEND _source_flags -mllvm -irobf-cie -mllvm -irobf-cfe)
            string(APPEND _notes " (const-enc)")
        endif()
        add_custom_command(
            OUTPUT "${_object}"
            COMMAND "${WOLPER_ARKARI_CLANG_CL}"
                # /DNDEBUG matches the MSVC Release configuration: without it
                # these TUs keep assert()/IM_ASSERT/JSON_ASSERT live while every
                # native TU strips them, which both fires asserts in shipped
                # builds and makes NDEBUG-guarded inline code differ across the
                # clang/MSVC link boundary.
                /nologo /c /MT /EHsc /O2 /DNDEBUG /std:c++20 /GR-
                /W0 -Wno-unused-command-line-argument
                /FI "${WOLPER_RUNTIME_ROOT}/stdafx.h"
                ${_source_flags}
                "/I${WOLPER_RUNTIME_ROOT}/SDK"
                ${_extra_include_flags}
                "${_include_flags}"
                "${_definition_flags}"
                ${_extra_definition_flags}
                "/Fo${_object}"
                # Without the headers a TU includes, a changed struct left its
                # object built against the old layout (a crash in the game).
                "/clang:-MD" "/clang:-MF${_object}.d" "/clang:-MT${_object}"
                "${_source}"
            DEPENDS "${_source}" "${WOLPER_RUNTIME_ROOT}/stdafx.h"
            DEPFILE "${_object}.d"
            COMMENT "${_action} ${_name}.cpp${_notes}"
            COMMAND_EXPAND_LISTS
            VERBATIM)
        list(APPEND _objects "${_object}")
    endforeach()

    add_library(${TARGET} STATIC ${_objects})
    set_source_files_properties(${_objects} PROPERTIES
        EXTERNAL_OBJECT TRUE GENERATED TRUE)
    set_target_properties(${TARGET} PROPERTIES
        LINKER_LANGUAGE CXX
        EXCLUDE_FROM_ALL TRUE
        FOLDER "Wolper/Dependencies")
    target_link_libraries(${TARGET} PUBLIC WolperRuntime)
endfunction()
