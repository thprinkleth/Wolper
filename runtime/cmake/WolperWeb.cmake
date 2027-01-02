# The browser build (the `web` preset, emscripten). Each product with a browser viewer declares it with
# wolper_add_web_viewer() in its manifest; the Windows build functions do nothing here.

# Only the product's identity (BuildConfig) carries over, which its web viewer compiles in.
function(wolper_add_product)
    cmake_parse_arguments(ARG
        "ALL_IN_ONE;PUBLIC;INTERNAL_ONLY"
        "TARGET;OUTPUT;SETTINGS_FILE;MENU_ID;PRODUCT_BIT;TAB;PACKAGE;PACKAGE_IMAGES;COMPOSITION_SOURCE;VARIANT;METADATA"
        "EXTRA_SOURCES;EXTRA_DEFINITIONS;EXTRA_INCLUDE_DIRECTORIES;EXTRA_LIBRARIES;EXTRA_RESOURCES"
        ${ARGN})
    if(ARG_VARIANT)
        return()
    endif()
    math(EXPR PRODUCT_FLAG "1 << ${ARG_PRODUCT_BIT}" OUTPUT_FORMAT HEXADECIMAL)
    set(PRODUCT_INFO_FILE "${CMAKE_CURRENT_BINARY_DIR}/${ARG_TARGET}ProductInfo.cpp")
    configure_file("${WOLPER_RUNTIME_ROOT}/cmake/ProductInfo.cpp.in" "${PRODUCT_INFO_FILE}" @ONLY)
    set_property(GLOBAL PROPERTY "WOLPER_WEB_PRODUCT_INFO_${CMAKE_CURRENT_LIST_DIR}" "${PRODUCT_INFO_FILE}")
endfunction()

function(wolper_add_obfuscated_lib)
endfunction()

# Every object shares one memory with the viewer's threads, and throws as the Windows build does (the asset
# readers catch what a broken package throws). SSE2 code, as the champion poses', runs as wasm SIMD.
add_compile_options(-pthread -fwasm-exceptions -msimd128 -msse2)
# Plain C++20 as MSVC compiles it: GNU modes predefine `unix`, which shared code uses as a name.
set(CMAKE_CXX_EXTENSIONS OFF)
add_link_options(-pthread -fwasm-exceptions)

include("${CMAKE_CURRENT_LIST_DIR}/WolperLzma.cmake")

set(WOLPER_WEB_PORTS --use-port=emdawnwebgpu --use-port=contrib.glfw3)

# ImGui's core with its WebGPU renderer and GLFW platform backends (ext/imgui/web).
add_library(WolperWebImGui STATIC
    "${WOLPER_RUNTIME_ROOT}/ext/imgui/imgui.cpp"
    "${WOLPER_RUNTIME_ROOT}/ext/imgui/imgui_draw.cpp"
    "${WOLPER_RUNTIME_ROOT}/ext/imgui/imgui_tables.cpp"
    "${WOLPER_RUNTIME_ROOT}/ext/imgui/imgui_widgets.cpp"
    "${WOLPER_RUNTIME_ROOT}/ext/imgui/web/imgui_impl_wgpu.cpp"
    "${WOLPER_RUNTIME_ROOT}/ext/imgui/web/imgui_impl_glfw.cpp")
target_include_directories(WolperWebImGui PUBLIC "${WOLPER_RUNTIME_ROOT}/ext/imgui" "${WOLPER_RUNTIME_ROOT}/ext/imgui/web")
target_compile_definitions(WolperWebImGui PUBLIC IMGUI_IMPL_WEBGPU_BACKEND_DAWN IMGUI_DEFINE_MATH_OPERATORS)
target_compile_options(WolperWebImGui PUBLIC ${WOLPER_WEB_PORTS})
target_link_options(WolperWebImGui PUBLIC ${WOLPER_WEB_PORTS})

# The shared runtime's menu pieces a product page draws with: theme, widgets, scale, sounds, input and settings.
add_library(WolperWebRuntime STATIC
    "${WOLPER_RUNTIME_ROOT}/src/Game/GameArtLoader.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Game/GamePackage.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Game/LoadoutCatalogue.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Input/InputBinding.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Overlay/Audience.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Overlay/ChampionPortraitsWeb.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Overlay/HudCard.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Overlay/OverlayMenuTheme.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Overlay/UiFeedback.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Overlay/UiScale.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Overlay/UiWidgets.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Platform/DebugLog.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Settings/Settings.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/State/OverlayState.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/State/StreamerMode.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Web/StbImage.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Web/WebHost.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Web/WebStorage.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Web/WebTexture.cpp")
target_include_directories(WolperWebRuntime PUBLIC "${WOLPER_RUNTIME_ROOT}")
target_compile_definitions(WolperWebRuntime PUBLIC NOMINMAX)
target_link_libraries(WolperWebRuntime PUBLIC WolperWebImGui)
# The menu's faces and the pipelines kept between visits (WebHost.cpp).
target_link_options(WolperWebRuntime PUBLIC
    "--embed-file=${WOLPER_RUNTIME_ROOT}/ext/fonts/selawik@/fonts"
    "--js-library=${WOLPER_RUNTIME_ROOT}/src/Web/KeptPipelines.js")

# Tempest's game-file reader (src/Game/upk) as the browser's own module: a worker with its own memory, which
# UpkToolWeb.cpp reaches through reader-host.js. Cargo needs a nightly toolchain with rust-src, as threads in
# wasm need the standard library rebuilt with atomics.
set(WOLPER_WEB_CARGO_DIR "${CMAKE_BINARY_DIR}/cargo")
set(WOLPER_WEB_UPK_LIBRARY "${WOLPER_WEB_CARGO_DIR}/wasm32-unknown-emscripten/release/libwolper_upk.a")
file(GLOB_RECURSE WOLPER_WEB_UPK_SOURCES CONFIGURE_DEPENDS
    "${WOLPER_RUNTIME_ROOT}/src/Game/upk/src/*.rs"
    "${WOLPER_RUNTIME_ROOT}/ext/tempest/crates/*.rs")
add_custom_command(
    OUTPUT "${WOLPER_WEB_UPK_LIBRARY}"
    COMMAND "${CMAKE_COMMAND}" -E env
        "CARGO_TARGET_DIR=${WOLPER_WEB_CARGO_DIR}"
        "CC_wasm32_unknown_emscripten=${CMAKE_C_COMPILER}"
        "CXX_wasm32_unknown_emscripten=${CMAKE_CXX_COMPILER}"
        "AR_wasm32_unknown_emscripten=${CMAKE_AR}"
        "CFLAGS_wasm32_unknown_emscripten=-pthread -O2"
        "RUSTFLAGS=-C target-feature=+atomics,+bulk-memory"
        cargo +nightly build -Zbuild-std=std,panic_unwind --release --locked --target wasm32-unknown-emscripten
            --manifest-path "${WOLPER_RUNTIME_ROOT}/src/Game/upk/Cargo.toml"
    DEPENDS ${WOLPER_WEB_UPK_SOURCES} "${WOLPER_RUNTIME_ROOT}/src/Game/upk/Cargo.toml" "${WOLPER_RUNTIME_ROOT}/src/Game/upk/Cargo.lock"
    COMMENT "Building the game-file reader for the browser"
    VERBATIM)

set(WOLPER_WEB_READER_DIR "${CMAKE_BINARY_DIR}/bin/web/reader")
add_executable(WolperWebReader
    "${WOLPER_RUNTIME_ROOT}/src/Game/upk/web/ReaderMain.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Game/upk/web/GameFolder.cpp"
    "${WOLPER_WEB_UPK_LIBRARY}")
set_source_files_properties("${WOLPER_WEB_UPK_LIBRARY}" PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
set_target_properties(WolperWebReader PROPERTIES
    OUTPUT_NAME "wolper-reader"
    SUFFIX ".js"
    RUNTIME_OUTPUT_DIRECTORY "${WOLPER_WEB_READER_DIR}")
target_include_directories(WolperWebReader PRIVATE "${WOLPER_RUNTIME_ROOT}" "${EMSCRIPTEN_ROOT_PATH}/system/lib/wasmfs")
# The reader catches its own panics, so its Rust code unwinds with wasm exceptions. mimalloc: its threads parse side
# by side, and spent more time waiting for the default allocator's one lock than working.
target_compile_options(WolperWebReader PRIVATE -fwasm-exceptions)
target_link_options(WolperWebReader PRIVATE -fwasm-exceptions -sMALLOC=mimalloc
    -sWASMFS -sPROXY_TO_PTHREAD -sALLOW_MEMORY_GROWTH -sMAXIMUM_MEMORY=4GB -sINITIAL_MEMORY=64MB -sSTACK_SIZE=16MB
    -sDEFAULT_PTHREAD_STACK_SIZE=4MB -sENVIRONMENT=worker -sEXPORTED_FUNCTIONS=_main,_reader_mailbox
    "--js-library=${WOLPER_RUNTIME_ROOT}/src/Game/upk/web/GameFolder.js"
    "--js-library=${WOLPER_RUNTIME_ROOT}/src/Game/upk/web/reader-cores.js"
    "--post-js=${WOLPER_RUNTIME_ROOT}/src/Game/upk/web/reader-post.js")
set_property(TARGET WolperWebReader APPEND PROPERTY LINK_DEPENDS
    "${WOLPER_RUNTIME_ROOT}/src/Game/upk/web/GameFolder.js"
    "${WOLPER_RUNTIME_ROOT}/src/Game/upk/web/reader-cores.js"
    "${WOLPER_RUNTIME_ROOT}/src/Game/upk/web/reader-post.js")
# Beside the reader and the viewers that use it, on every build, as an edit of these alone links nothing.
add_custom_target(WolperWebReaderFiles ALL
    COMMAND "${CMAKE_COMMAND}" -E copy
        "${WOLPER_RUNTIME_ROOT}/src/Game/upk/web/reader-host.js"
        "${WOLPER_RUNTIME_ROOT}/src/Game/upk/web/game-folder-page.js"
        "${WOLPER_RUNTIME_ROOT}/src/Game/upk/web/game-folder-keeper.js"
        "${WOLPER_RUNTIME_ROOT}/src/Game/upk/web/game-folder-copy.js"
        "${WOLPER_RUNTIME_ROOT}/src/Game/upk/web/game-folder-hold.js"
        "${WOLPER_WEB_READER_DIR}"
    VERBATIM)
add_dependencies(WolperWebReaderFiles WolperWebReader)

# Direct3D 11 over WebGPU (src/Web/D3D11), so renderers shared with the Windows build run unchanged: its headers
# stand in for the Windows SDK's on the include path of whatever links it. WolperWebHlsl is D3DCompile and the DXBC
# translator alone, which the HLSL bake's request recorder links without the page.
add_library(WolperWebHlsl STATIC
    "${WOLPER_RUNTIME_ROOT}/src/Web/D3D11/Dxbc.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Web/D3D11/Hlsl.cpp")
target_include_directories(WolperWebHlsl PUBLIC "${WOLPER_RUNTIME_ROOT}" "${WOLPER_RUNTIME_ROOT}/src/Web/D3D11/include")
target_compile_options(WolperWebHlsl PUBLIC --use-port=emdawnwebgpu)
add_library(WolperWebD3D11 STATIC
    "${WOLPER_RUNTIME_ROOT}/src/Web/D3D11/Context.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Web/D3D11/Device.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Web/D3D11/Formats.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Web/D3D11/ProductGraphics.cpp")
target_link_libraries(WolperWebD3D11 PUBLIC WolperWebHlsl WolperWebRuntime)

find_program(WOLPER_POWERSHELL NAMES pwsh powershell REQUIRED)

# Compiles the HLSL that TARGET's renderers hand D3DCompile ahead of time, on this Windows host with its own
# d3dcompiler_47.dll, and embeds it at /d3d11/hlsl.pack. DRIVER_SOURCES make a node program that runs the renderers'
# shader setup with D3DCompile recording what it is asked (D3D11Web::RecordShaderRequests), which it writes to the
# file named by its argument; HlslBake.ps1 compiles that. Symbols the driver never calls may stay undefined.
function(wolper_web_hlsl_pack)
    cmake_parse_arguments(ARG "" "TARGET" "DRIVER_SOURCES;INCLUDE_DIRS;DEFINITIONS" ${ARGN})
    set(driver "${ARG_TARGET}HlslRequests")
    set(requests "${CMAKE_CURRENT_BINARY_DIR}/${ARG_TARGET}.hlsl.json")
    set(pack "${CMAKE_CURRENT_BINARY_DIR}/${ARG_TARGET}.hlsl.pack")
    add_executable(${driver} ${ARG_DRIVER_SOURCES})
    set_target_properties(${driver} PROPERTIES SUFFIX ".js")
    target_include_directories(${driver} PRIVATE "${WOLPER_RUNTIME_ROOT}" ${ARG_INCLUDE_DIRS})
    target_compile_definitions(${driver} PRIVATE NOMINMAX ${ARG_DEFINITIONS})
    target_link_libraries(${driver} PRIVATE WolperWebHlsl)
    target_link_options(${driver} PRIVATE -sENVIRONMENT=node -sNODERAWFS -sEXIT_RUNTIME -sPROXY_TO_PTHREAD -sPTHREAD_POOL_SIZE=8
        -sALLOW_MEMORY_GROWTH -sSTACK_SIZE=4MB -sERROR_ON_UNDEFINED_SYMBOLS=0 -Wno-undefined)
    add_custom_command(
        OUTPUT "${requests}"
        COMMAND node "$<TARGET_FILE:${driver}>" "${requests}"
        DEPENDS ${driver}
        COMMENT "Recording the shaders ${ARG_TARGET} compiles"
        VERBATIM)
    add_custom_command(
        OUTPUT "${pack}"
        COMMAND "${WOLPER_POWERSHELL}" -NoProfile -ExecutionPolicy Bypass -File "${WOLPER_RUNTIME_ROOT}/src/Web/D3D11/HlslBake.ps1" -Requests "${requests}" -Pack "${pack}"
        DEPENDS "${requests}" "${WOLPER_RUNTIME_ROOT}/src/Web/D3D11/HlslBake.ps1"
        COMMENT "Compiling the shaders ${ARG_TARGET} compiles"
        VERBATIM)
    add_custom_target(${ARG_TARGET}HlslPack DEPENDS "${pack}")
    add_dependencies(${ARG_TARGET} ${ARG_TARGET}HlslPack)
    target_link_options(${ARG_TARGET} PRIVATE "--embed-file=${pack}@/d3d11/hlsl.pack")
    set_property(TARGET ${ARG_TARGET} APPEND PROPERTY LINK_DEPENDS "${pack}")
endfunction()

# Declares a browser viewer: TARGET builds OUTPUT.js and OUTPUT.wasm into bin/web/OUTPUT. The page draws on
# #canvas on the browser's main thread, and the viewer's threads come from a pool started with the page. READER
# puts the game-file reader beside it (UpkToolWeb.cpp) and lets the viewer read the game's folder too, as Windows
# code reads its files directly (game_folder_mount in upk/web/GameFolder.h).
function(wolper_add_web_viewer)
    cmake_parse_arguments(ARG "READER" "TARGET;OUTPUT" "SOURCES;INCLUDE_DIRS;DEFINITIONS;LIBRARIES;LINK_OPTIONS" ${ARGN})
    if(ARG_READER)
        list(APPEND ARG_SOURCES
            "${WOLPER_RUNTIME_ROOT}/src/Game/UpkToolCommon.cpp"
            "${WOLPER_RUNTIME_ROOT}/src/Game/UpkToolWeb.cpp"
            "${WOLPER_RUNTIME_ROOT}/src/Game/upk/web/GameFolder.cpp")
        list(APPEND ARG_LINK_OPTIONS "--js-library=${WOLPER_RUNTIME_ROOT}/src/Game/upk/web/GameFolder.js")
        set_source_files_properties("${WOLPER_RUNTIME_ROOT}/src/Game/upk/web/GameFolder.cpp" PROPERTIES
            INCLUDE_DIRECTORIES "${EMSCRIPTEN_ROOT_PATH}/system/lib/wasmfs")
    endif()
    get_property(PRODUCT_INFO_FILE GLOBAL PROPERTY "WOLPER_WEB_PRODUCT_INFO_${CMAKE_CURRENT_LIST_DIR}")
    add_executable(${ARG_TARGET} ${ARG_SOURCES} ${PRODUCT_INFO_FILE})
    set_target_properties(${ARG_TARGET} PROPERTIES
        OUTPUT_NAME "${ARG_OUTPUT}"
        SUFFIX ".js"
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/web/${ARG_OUTPUT}")
    target_include_directories(${ARG_TARGET} PRIVATE "${WOLPER_RUNTIME_ROOT}" ${ARG_INCLUDE_DIRS})
    target_compile_definitions(${ARG_TARGET} PRIVATE NOMINMAX ${ARG_DEFINITIONS})
    target_link_libraries(${ARG_TARGET} PRIVATE WolperWebRuntime ${ARG_LIBRARIES})
    # mimalloc: the default allocator has one lock, which the loading threads hold while the page's frame waits on it.
    target_link_options(${ARG_TARGET} PRIVATE
        -sWASMFS -sALLOW_MEMORY_GROWTH -sMAXIMUM_MEMORY=4GB -sPTHREAD_POOL_SIZE=16 -sSTACK_SIZE=4MB -sMALLOC=mimalloc
        -sENVIRONMENT=web,worker -sEXPORTED_RUNTIME_METHODS=ccall,cwrap ${ARG_LINK_OPTIONS})
    set_property(TARGET ${ARG_TARGET} APPEND PROPERTY LINK_DEPENDS "${WOLPER_RUNTIME_ROOT}/src/Web/KeptPipelines.js")
    if(ARG_READER)
        set_property(TARGET ${ARG_TARGET} APPEND PROPERTY LINK_DEPENDS "${WOLPER_RUNTIME_ROOT}/src/Game/upk/web/GameFolder.js")
        add_custom_target(${ARG_TARGET}Reader ALL
            COMMAND "${CMAKE_COMMAND}" -E copy_directory "${WOLPER_WEB_READER_DIR}" "${CMAKE_BINARY_DIR}/bin/web/${ARG_OUTPUT}"
            VERBATIM)
        add_dependencies(${ARG_TARGET}Reader WolperWebReaderFiles)
    endif()
    # The product's page and scripts (its web/ folder) go beside the viewer, on every build, as a page edit alone
    # rebuilds nothing.
    if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/web")
        add_custom_target(${ARG_TARGET}Page ALL
            COMMAND "${CMAKE_COMMAND}" -E copy_directory "${CMAKE_CURRENT_LIST_DIR}/web" "${CMAKE_BINARY_DIR}/bin/web/${ARG_OUTPUT}"
            VERBATIM)
    endif()
    set_property(GLOBAL APPEND PROPERTY WOLPER_WEB_OUTPUTS "${ARG_OUTPUT}")
endfunction()

foreach(WOLPER_PRODUCT_MANIFEST IN LISTS WOLPER_PRODUCT_MANIFESTS)
    include("${WOLPER_PRODUCT_MANIFEST}")
endforeach()

# build-web.ps1 stages the viewers listed here, so it names no product itself.
get_property(WOLPER_WEB_OUTPUTS GLOBAL PROPERTY WOLPER_WEB_OUTPUTS)
list(JOIN WOLPER_WEB_OUTPUTS "\n" WOLPER_WEB_TEXT)
file(WRITE "${CMAKE_BINARY_DIR}/bin/wolper-web.txt" "${WOLPER_WEB_TEXT}\n")
