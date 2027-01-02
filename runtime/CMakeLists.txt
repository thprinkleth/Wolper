# Every folder under products/ with a CMakeLists.txt is a product.
file(GLOB WOLPER_PRODUCT_MANIFESTS CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/products/*/CMakeLists.txt")
list(SORT WOLPER_PRODUCT_MANIFESTS)

set(WOLPER_AVAILABLE_PRODUCTS)
foreach(WOLPER_PRODUCT_MANIFEST IN LISTS WOLPER_PRODUCT_MANIFESTS)
    get_filename_component(WOLPER_PRODUCT_DIRECTORY
        "${WOLPER_PRODUCT_MANIFEST}" DIRECTORY)
    get_filename_component(WOLPER_PRODUCT_DIRECTORY
        "${WOLPER_PRODUCT_DIRECTORY}" NAME)
    string(TOUPPER "${WOLPER_PRODUCT_DIRECTORY}" WOLPER_PRODUCT_DIRECTORY)
    list(APPEND WOLPER_AVAILABLE_PRODUCTS "${WOLPER_PRODUCT_DIRECTORY}")
endforeach()

# PUBLIC selects the products whose manifest passes PUBLIC: the public release.
set(WOLPER_PRODUCT "ALL" CACHE STRING
    "Product to build: ALL, PUBLIC or the name of one folder under runtime/products")
set_property(CACHE WOLPER_PRODUCT PROPERTY STRINGS
    ALL PUBLIC ${WOLPER_AVAILABLE_PRODUCTS})
string(TOUPPER "${WOLPER_PRODUCT}" WOLPER_PRODUCT)
if(NOT WOLPER_PRODUCT MATCHES "^(ALL|PUBLIC)$"
        AND NOT WOLPER_PRODUCT IN_LIST WOLPER_AVAILABLE_PRODUCTS)
    list(JOIN WOLPER_AVAILABLE_PRODUCTS ", " WOLPER_PRODUCT_CHOICES)
    message(FATAL_ERROR
        "Invalid WOLPER_PRODUCT='${WOLPER_PRODUCT}'. Use ALL, PUBLIC or one of: "
        "${WOLPER_PRODUCT_CHOICES}")
endif()

# Internal builds enable features that public releases leave out; each product
# manifest decides what that means for it. The build scripts always pass it.
option(WOLPER_INTERNAL_BUILD "Enable features kept out of public releases" OFF)
if(WOLPER_PRODUCT STREQUAL "PUBLIC" AND WOLPER_INTERNAL_BUILD)
    message(FATAL_ERROR "The PUBLIC selection is never an internal build")
endif()

# A plain local build keeps symbols so a developer can analyse crashes. The
# packaging scripts turn this off so shipped DLLs carry no debug directory and
# no PDB path, leaving the smallest possible symbol surface.
option(WOLPER_SHIP_SYMBOLS "Embed the debug directory and emit a PDB" ON)

include(CMakeParseArguments)

# Generic, product-neutral hook for adding extra translation units to product
# builds without editing a manifest. WOLPER_EXTRA_SOURCES is compiled into
# every product only while WOLPER_BENCH is on, so release builds never see it;
# both are empty/off by default. Used to inject an out-of-tree benchmark driver
# that lives outside the source tree.
if(DEFINED ENV{WOLPER_BENCH} AND NOT DEFINED WOLPER_BENCH)
    set(_wolper_bench_default "$ENV{WOLPER_BENCH}")
else()
    set(_wolper_bench_default OFF)
endif()
option(WOLPER_BENCH
    "Compile WOLPER_EXTRA_SOURCES into product builds" "${_wolper_bench_default}")
set(WOLPER_EXTRA_SOURCES "" CACHE STRING
    "Extra source files to compile into each product when WOLPER_BENCH is ON")

set(WOLPER_RUNTIME_ROOT "${CMAKE_CURRENT_SOURCE_DIR}")
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# The browser build compiles only the products' web viewers.
if(EMSCRIPTEN)
    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/WolperWeb.cmake")
    return()
endif()
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")
# Objects carry their debug information (/Z7), so products can reuse the
# runtime's precompiled header without its compiler PDB, and the linker still
# writes a PDB beside every DLL.
set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT Embedded)

file(GLOB_RECURSE WOLPER_RUNTIME_EDITOR_FILES CONFIGURE_DEPENDS
    "${WOLPER_RUNTIME_ROOT}/src/*.c"
    "${WOLPER_RUNTIME_ROOT}/src/*.cc"
    "${WOLPER_RUNTIME_ROOT}/src/*.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/*.h"
    "${WOLPER_RUNTIME_ROOT}/src/*.hpp"
    "${WOLPER_RUNTIME_ROOT}/products/*/src/*.c"
    "${WOLPER_RUNTIME_ROOT}/products/*/src/*.cc"
    "${WOLPER_RUNTIME_ROOT}/products/*/src/*.cpp"
    "${WOLPER_RUNTIME_ROOT}/products/*/src/*.h"
    "${WOLPER_RUNTIME_ROOT}/products/*/src/*.hpp")
list(APPEND WOLPER_RUNTIME_EDITOR_FILES
    "${WOLPER_RUNTIME_ROOT}/SDK.hpp"
    "${WOLPER_RUNTIME_ROOT}/stdafx.h")
add_custom_target(wolper_runtime_source_catalog
    SOURCES ${WOLPER_RUNTIME_EDITOR_FILES})
source_group(TREE "${WOLPER_RUNTIME_ROOT}" PREFIX "Runtime"
    FILES ${WOLPER_RUNTIME_EDITOR_FILES})
set_target_properties(wolper_runtime_source_catalog PROPERTIES
    FOLDER "Wolper/Source Catalogs")

if(NOT TARGET wolper_minhook)
    add_library(wolper_minhook STATIC
        ext/kiero/minhook/src/buffer.c
        ext/kiero/minhook/src/hook.c
        ext/kiero/minhook/src/trampoline.c
        ext/kiero/minhook/src/hde/hde64.c)
    target_include_directories(wolper_minhook PUBLIC
        "${WOLPER_RUNTIME_ROOT}/ext/kiero/minhook/include")
endif()

if(NOT TARGET WolperModSdk)
    add_library(WolperModSdk STATIC
        "${WOLPER_RUNTIME_ROOT}/SDK/PL_Basic.cpp"
        "${WOLPER_RUNTIME_ROOT}/SDK/PL_Core_functions.cpp"
        "${WOLPER_RUNTIME_ROOT}/SDK/PL_Engine_functions.cpp"
        "${WOLPER_RUNTIME_ROOT}/SDK/PL_GFxUI_functions.cpp"
        "${WOLPER_RUNTIME_ROOT}/SDK/PL_TgGame_functions.cpp"
        "${WOLPER_RUNTIME_ROOT}/SDK/PL_TgClient_functions.cpp")
    target_include_directories(WolperModSdk PRIVATE
        "${WOLPER_RUNTIME_ROOT}")
    target_compile_options(WolperModSdk PRIVATE
        /MP /bigobj /EHsc /Gy /Gw)
    set_target_properties(WolperModSdk PROPERTIES
        MSVC_RUNTIME_LIBRARY "MultiThreaded"
        FOLDER "Wolper/Dependencies")
endif()
if(NOT TARGET WolperDetours)
    add_library(WolperDetours STATIC
        "${WOLPER_RUNTIME_ROOT}/ext/Detours/src/detours.cpp"
        "${WOLPER_RUNTIME_ROOT}/ext/Detours/src/modules.cpp"
        "${WOLPER_RUNTIME_ROOT}/ext/Detours/src/disasm.cpp"
        "${WOLPER_RUNTIME_ROOT}/ext/Detours/src/image.cpp"
        "${WOLPER_RUNTIME_ROOT}/ext/Detours/src/creatwth.cpp")
    target_include_directories(WolperDetours PUBLIC
        "${WOLPER_RUNTIME_ROOT}/ext/Detours/src")
    target_compile_definitions(WolperDetours PRIVATE
        WIN32_LEAN_AND_MEAN NOMINMAX)
    set_target_properties(WolperDetours PROPERTIES
        MSVC_RUNTIME_LIBRARY "MultiThreaded"
        FOLDER "Wolper/Dependencies")
endif()
# Built only for products that link it. It never overrides malloc; callers
# use the mi_* functions.
if(NOT TARGET WolperMimalloc)
    add_library(WolperMimalloc STATIC EXCLUDE_FROM_ALL
        "${WOLPER_RUNTIME_ROOT}/ext/mimalloc/src/static.c")
    target_include_directories(WolperMimalloc PUBLIC
        "${WOLPER_RUNTIME_ROOT}/ext/mimalloc/include")
    target_compile_definitions(WolperMimalloc PRIVATE MI_SKIP_COLLECT_ON_EXIT=1)
    set_target_properties(WolperMimalloc PROPERTIES
        MSVC_RUNTIME_LIBRARY "MultiThreaded"
        FOLDER "Wolper/Dependencies")
endif()
# The H.264 encoder, built only for products that link it: it needs Media
# Foundation, which the other products don't load.
if(NOT TARGET WolperVideoEncoder)
    add_library(WolperVideoEncoder STATIC EXCLUDE_FROM_ALL
        "${WOLPER_RUNTIME_ROOT}/src/Platform/VideoEncoder.cpp")
    target_compile_definitions(WolperVideoEncoder PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    target_compile_options(WolperVideoEncoder PRIVATE /std:c++20 /W4 /EHsc /Gy /Gw /GR-)
    target_link_libraries(WolperVideoEncoder PUBLIC d3d11 mfplat mfuuid ole32)
    set_target_properties(WolperVideoEncoder PROPERTIES
        MSVC_RUNTIME_LIBRARY "MultiThreaded"
        FOLDER "Wolper/Dependencies")
endif()
# The game's picture and the PC's sound as they come, for products that record
# or send them.
if(NOT TARGET WolperCapture)
    add_library(WolperCapture STATIC EXCLUDE_FROM_ALL
        "${WOLPER_RUNTIME_ROOT}/src/Capture/BackgroundThread.cpp"
        "${WOLPER_RUNTIME_ROOT}/src/Capture/Clock.cpp"
        "${WOLPER_RUNTIME_ROOT}/src/Capture/Microphones.cpp"
        "${WOLPER_RUNTIME_ROOT}/src/Capture/PictureFeed.cpp"
        "${WOLPER_RUNTIME_ROOT}/src/Capture/Pointer.cpp"
        "${WOLPER_RUNTIME_ROOT}/src/Capture/ReadableScreen.cpp"
        "${WOLPER_RUNTIME_ROOT}/src/Capture/ScreenPainter.cpp"
        "${WOLPER_RUNTIME_ROOT}/src/Capture/Sound.cpp"
        "${WOLPER_RUNTIME_ROOT}/src/Capture/SoundStream.cpp")
    target_include_directories(WolperCapture PRIVATE
        "${WOLPER_RUNTIME_ROOT}" "${WOLPER_RUNTIME_ROOT}/ext/Detours/src")
    target_compile_definitions(WolperCapture PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    target_compile_options(WolperCapture PRIVATE /std:c++20 /W4 /EHsc /Gy /Gw /GR-)
    target_link_libraries(WolperCapture PUBLIC WolperVideoEncoder d3dcompiler dxgi gdi32 mmdevapi)
    set_target_properties(WolperCapture PROPERTIES
        MSVC_RUNTIME_LIBRARY "MultiThreaded"
        FOLDER "Wolper/Dependencies")
endif()
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/WolperLzma.cmake")
# Tempest's game-file reader (ext/tempest) and UpkTool, which calls it, built
# only for products that link it. Cargo builds the reader from src/Game/upk;
# every build folder shares one cargo folder, so later presets only check it.
if(NOT TARGET WolperUpkTool)
    find_program(WOLPER_CARGO cargo HINTS
        "$ENV{CARGO_HOME}/bin" "$ENV{USERPROFILE}/.cargo/bin" "$ENV{HOME}/.cargo/bin")
    set(WOLPER_UPK_TARGET x86_64-pc-windows-msvc)
    set(WOLPER_UPK_CARGO_DIR "${PROJECT_SOURCE_DIR}/out/cargo")
    set(WOLPER_UPK_LIBRARY
        "${WOLPER_UPK_CARGO_DIR}/${WOLPER_UPK_TARGET}/release/wolper_upk.lib")

    if(DEFINED ENV{CARGO_HOME})
        set(WOLPER_CARGO_HOME "$ENV{CARGO_HOME}")
    elseif(CMAKE_HOST_WIN32)
        set(WOLPER_CARGO_HOME "$ENV{USERPROFILE}/.cargo")
    else()
        set(WOLPER_CARGO_HOME "$ENV{HOME}/.cargo")
    endif()
    file(TO_NATIVE_PATH "${PROJECT_SOURCE_DIR}" WOLPER_UPK_SOURCE_PREFIX)
    file(TO_NATIVE_PATH "${WOLPER_CARGO_HOME}" WOLPER_UPK_CARGO_PREFIX)
    # The DLLs use the static C runtime. Panic messages name source files, so
    # their machine paths are cut off.
    set(WOLPER_UPK_RUSTFLAGS
        "'-Ctarget-feature=+crt-static'"
        "'--remap-path-prefix=${WOLPER_UPK_SOURCE_PREFIX}=wolper'"
        "'--remap-path-prefix=${WOLPER_UPK_CARGO_PREFIX}=cargo'")
    string(JOIN "," WOLPER_UPK_RUSTFLAGS ${WOLPER_UPK_RUSTFLAGS})

    # Only products that link it need Rust, so a missing cargo fails their
    # build, not the configure.
    if(WOLPER_CARGO)
        set(WOLPER_UPK_BUILD "${WOLPER_CARGO}" build --release --locked
            --target ${WOLPER_UPK_TARGET}
            --manifest-path "${WOLPER_RUNTIME_ROOT}/src/Game/upk/Cargo.toml"
            --target-dir "${WOLPER_UPK_CARGO_DIR}"
            --config "build.rustflags=[${WOLPER_UPK_RUSTFLAGS}]")
    else()
        set(WOLPER_UPK_BUILD "${CMAKE_COMMAND}" -E echo
            "Tempest's game-file reader needs Rust: install it from https://rustup.rs and configure again."
            COMMAND "${CMAKE_COMMAND}" -E false)
    endif()
    add_custom_target(WolperUpkReader
        COMMAND ${WOLPER_UPK_BUILD}
        BYPRODUCTS "${WOLPER_UPK_LIBRARY}"
        COMMENT "Building Tempest's game-file reader"
        USES_TERMINAL
        VERBATIM)
    set_target_properties(WolperUpkReader PROPERTIES FOLDER "Wolper/Dependencies")

    add_library(WolperUpkTool STATIC EXCLUDE_FROM_ALL
        "${WOLPER_RUNTIME_ROOT}/src/Game/UpkTool.cpp"
        "${WOLPER_RUNTIME_ROOT}/src/Game/UpkToolCommon.cpp")
    add_dependencies(WolperUpkTool WolperUpkReader)
    target_include_directories(WolperUpkTool PRIVATE "${WOLPER_RUNTIME_ROOT}")
    target_compile_definitions(WolperUpkTool PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    target_compile_options(WolperUpkTool PRIVATE /W4 /EHsc /Gy /Gw /GR-)
    # The system libraries `cargo rustc -- --print native-static-libs` lists.
    # Some Rust versions' standard library also imports WaitOnAddress from
    # synchronization, which 1.98 leaves out of that list.
    target_link_libraries(WolperUpkTool PUBLIC "${WOLPER_UPK_LIBRARY}"
        advapi32 bcrypt dbghelp kernel32 legacy_stdio_definitions ntdll psapi
        shell32 synchronization user32 userenv ws2_32)
    set_target_properties(WolperUpkTool PROPERTIES
        MSVC_RUNTIME_LIBRARY "MultiThreaded"
        FOLDER "Wolper/Dependencies")
endif()

set(WOLPER_RUNTIME_COMMON_SOURCES
    "${WOLPER_RUNTIME_ROOT}/src/State/OverlayState.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/State/StreamerMode.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Platform/DebugLog.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Platform/ProcessThreads.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Platform/ReadableMemory.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Game/GameContext.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Game/SkeletalPose.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Game/EngineTls.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Game/FireModes.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Game/GameArtLoader.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Game/GamePackage.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Game/LoadoutCatalogue.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Game/LobbyUpdates.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Game/MatchInvite.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Game/MatchMessages.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Game/SoundPool.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Hooks/AccountLevelHook.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Hooks/CursorClipHook.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Hooks/DetourTransaction.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Hooks/DirectInputBatchHook.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Hooks/MessagePumpHook.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Hooks/StreamerModeHook.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Hooks/WindowHookHelpers.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Hooks/ProcessEventHook.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Hooks/WindowProcHook.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Hooks/GraphicsHooks.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Hooks/HookRuntime.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Input/InputBinding.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Input/PlayStationGamepad.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Overlay/Audience.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Overlay/FirstLoadNotice.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Overlay/HudCard.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Overlay/KeyMap.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Overlay/MapTextures.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Overlay/MenuSearch.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Overlay/OverlayInput.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Overlay/OverlayMenu.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Overlay/OverlayMenuSections.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Overlay/OverlayMenuTheme.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Overlay/OverlayPlacement.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Overlay/ChampionPortraits.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Overlay/MenuLogo.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Overlay/OverlayBackdrop.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Overlay/OverlayController.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Overlay/OverlayTexture.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Overlay/SavedData.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Overlay/SetupSheet.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Overlay/UiFeedback.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Overlay/UiScale.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Overlay/UiWidgets.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Runtime/ProductExtension.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Runtime/ProductExtensionExports.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Runtime/ProductRuntimeContext.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Runtime/ModuleEntry.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Settings/Settings.cpp"
    "${WOLPER_RUNTIME_ROOT}/src/Settings/ShareCode.cpp")
file(GLOB IMGUI_SOURCES CONFIGURE_DEPENDS
    "${WOLPER_RUNTIME_ROOT}/ext/imgui/*.cpp")

# The shared runtime compiles once and every product DLL links its objects.
# An object library, unlike a static one, always links DllMain and the module
# exports. Product identity comes from each product's generated ProductInfo.cpp.
add_library(WolperRuntime OBJECT
    ${WOLPER_RUNTIME_COMMON_SOURCES}
    ${IMGUI_SOURCES}
    "${WOLPER_RUNTIME_ROOT}/ext/kiero/kiero.cpp")
# CMake can lag behind preview/newly released MSVC compiler versions and
# leave their compile-feature table empty. MSVC's standard switch is stable,
# so set it directly while retaining feature negotiation elsewhere.
if(MSVC)
    target_compile_options(WolperRuntime PUBLIC /std:c++20)
else()
    target_compile_features(WolperRuntime PUBLIC cxx_std_20)
endif()
# Products reuse this precompiled header, so they share the runtime's flags.
target_precompile_headers(WolperRuntime PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:${WOLPER_RUNTIME_ROOT}/stdafx.h>)
set_target_properties(WolperRuntime PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded"
    FOLDER "Wolper/Dependencies")
target_include_directories(WolperRuntime PUBLIC
    "${WOLPER_RUNTIME_ROOT}"
    "${WOLPER_RUNTIME_ROOT}/ext/kiero/minhook/src"
    "${WOLPER_RUNTIME_ROOT}/ext/Detours/src")
target_compile_definitions(WolperRuntime PUBLIC
    WIN32 _WINDOWS _USRDLL WIN32_LEAN_AND_MEAN NOMINMAX
    _CRT_SECURE_NO_WARNINGS WINDOWS_IGNORE_PACKING_MISMATCH
    _SILENCE_ALL_CXX17_DEPRECATION_WARNINGS
    IMGUI_IMPL_WIN32_DISABLE_GAMEPAD)
# /GR- drops RTTI: nothing in the runtime, products or ImGui uses dynamic_cast
# or typeid, so the type-info tables are dead weight and a recovery aid.
target_compile_options(WolperRuntime PUBLIC
    /MP /bigobj /EHsc /Gy /Gw /GR-)
# Wolper's own sources build with /W4; ImGui and kiero keep the default level,
# and the generated SDK headers count as external.
set_source_files_properties(${WOLPER_RUNTIME_COMMON_SOURCES} PROPERTIES
    COMPILE_OPTIONS /W4)
target_compile_options(WolperRuntime PUBLIC
    "/external:I${WOLPER_RUNTIME_ROOT}/SDK" /external:W0)
# clang-cl warns about brace elision, which MSVC accepts.
if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    target_compile_options(WolperRuntime PUBLIC -Wno-missing-braces)
endif()
target_link_libraries(WolperRuntime PUBLIC
    WolperModSdk cfgmgr32 d3d11 d3d9 dinput8 dxgi dxguid hid imm32 ole32 windowscodecs winmm
    winhttp ws2_32 wolper_minhook WolperDetours)

# Lets a product build selected sensitive sources through the obfuscation
# toolchain, gated by WOLPER_OBFUSCATE (OFF by default).
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/WolperObfuscatedLib.cmake")

# Records that OWNER uses product KIND VALUE and fails when another product
# already does. Loaded products are told apart by their bit and tab; a product
# folder's variants share them.
function(wolper_claim_product_value KIND VALUE OWNER)
    get_property(EXISTING_OWNER GLOBAL PROPERTY "WOLPER_PRODUCT_${KIND}_${VALUE}")
    if(EXISTING_OWNER AND NOT EXISTING_OWNER STREQUAL OWNER)
        message(FATAL_ERROR
            "${OWNER} and ${EXISTING_OWNER} both use product ${KIND} ${VALUE}")
    endif()
    set_property(GLOBAL PROPERTY "WOLPER_PRODUCT_${KIND}_${VALUE}" "${OWNER}")
endfunction()

# A product's browser viewer; only the web preset builds one (cmake/WolperWeb.cmake).
function(wolper_add_web_viewer)
endfunction()

# Declares the product in the calling manifest's folder. VERSION is the
# product's own version (x.y.z with an optional -suffix): its code reads it as
# BuildConfig::ProductVersion and its package's manifest gets it. PRODUCT_BIT is its
# bit in ProductExtensionApi::productFlag, and TAB is its menu tab, or -1 when
# it has none. PACKAGE names its .tempest archive, PACKAGE_IMAGES is an optional
# folder packed as dlls/64/images, ALL_IN_ONE adds it to the all-in-one package,
# and PUBLIC puts it in the public release selection. PRIVATE_PART names the
# folder of a private clone that the public release contains: release-tempest.ps1
# builds and publishes such a product itself instead of leaving it to GitHub.
# A manifest may declare
# several variants of its product, which share the bit, tab and settings and
# differ in TARGET, OUTPUT and PACKAGE. VARIANT names each one but the main
# one: the packer adds it to the mod id and name. METADATA is the package
# folder a variant reuses instead of one named after its TARGET, and
# INTERNAL_ONLY builds a variant only in internal builds. Every present
# product is validated; only the selected ones are built and listed in
# bin/wolper-packages.txt.
function(wolper_add_product)
    cmake_parse_arguments(ARG
        "ALL_IN_ONE;PUBLIC;INTERNAL_ONLY"
        "TARGET;OUTPUT;VERSION;SETTINGS_FILE;MENU_ID;PRODUCT_BIT;TAB;PACKAGE;PACKAGE_IMAGES;PRIVATE_PART;COMPOSITION_SOURCE;VARIANT;METADATA"
        "EXTRA_SOURCES;EXTRA_DEFINITIONS;EXTRA_INCLUDE_DIRECTORIES;EXTRA_LIBRARIES;EXTRA_RESOURCES"
        ${ARGN})

    foreach(REQUIRED_ARG TARGET OUTPUT VERSION SETTINGS_FILE MENU_ID PRODUCT_BIT TAB
            PACKAGE)
        if(NOT DEFINED ARG_${REQUIRED_ARG} OR ARG_${REQUIRED_ARG} STREQUAL "")
            message(FATAL_ERROR
                "wolper_add_product requires ${REQUIRED_ARG}")
        endif()
    endforeach()
    # The same form package-tempest.ps1 accepts for -Version.
    if(NOT ARG_VERSION MATCHES "^([0-9]+\\.[0-9]+)\\.[0-9]+([-+][0-9A-Za-z.-]+)?$")
        message(FATAL_ERROR "${ARG_TARGET}: VERSION must be x.y.z with an optional -suffix")
    endif()
    set(IMAGE_VERSION "${CMAKE_MATCH_1}")
    if(NOT ARG_PRODUCT_BIT MATCHES "^[0-9]+$" OR ARG_PRODUCT_BIT GREATER 31)
        message(FATAL_ERROR "${ARG_TARGET}: PRODUCT_BIT must be 0 to 31")
    endif()
    if(NOT ARG_TAB MATCHES "^(-1|[0-9]+)$")
        message(FATAL_ERROR "${ARG_TARGET}: TAB must be -1 or a tab number")
    endif()
    get_filename_component(PRODUCT_FOLDER "${CMAKE_CURRENT_LIST_DIR}" NAME)
    wolper_claim_product_value(bit "${ARG_PRODUCT_BIT}" "${PRODUCT_FOLDER}")
    if(NOT ARG_TAB EQUAL -1)
        wolper_claim_product_value(tab "${ARG_TAB}" "${PRODUCT_FOLDER}")
    endif()

    string(TOUPPER "${PRODUCT_FOLDER}" PRODUCT_KEY)
    if(ARG_INTERNAL_ONLY AND NOT WOLPER_INTERNAL_BUILD)
        return()
    endif()
    if(WOLPER_PRODUCT STREQUAL "PUBLIC")
        if(NOT ARG_PUBLIC)
            return()
        endif()
    elseif(NOT WOLPER_PRODUCT STREQUAL "ALL" AND NOT WOLPER_PRODUCT STREQUAL PRODUCT_KEY)
        return()
    endif()
    set(PACKAGE_NAME "${PRODUCT_FOLDER}")
    if(ARG_VARIANT)
        string(APPEND PACKAGE_NAME "-${ARG_VARIANT}")
    endif()
    set(PACKAGE_METADATA "${ARG_TARGET}")
    if(ARG_METADATA)
        set(PACKAGE_METADATA "${ARG_METADATA}")
    endif()
    # name|product folder|package metadata folder|variant|version|archive|images folder|DLLs
    set_property(GLOBAL APPEND PROPERTY WOLPER_PACKAGE_LINES
        "${PACKAGE_NAME}|${PRODUCT_FOLDER}|${PACKAGE_METADATA}|${ARG_VARIANT}|${ARG_VERSION}|${ARG_PACKAGE}|${ARG_PACKAGE_IMAGES}|${ARG_OUTPUT}.dll")
    if(ARG_ALL_IN_ONE)
        set_property(GLOBAL APPEND PROPERTY WOLPER_ALL_IN_ONE_DLLS "${ARG_OUTPUT}.dll")
        if(ARG_PACKAGE_IMAGES)
            set_property(GLOBAL APPEND PROPERTY WOLPER_ALL_IN_ONE_IMAGES "${ARG_PACKAGE_IMAGES}")
        endif()
    endif()
    math(EXPR PRODUCT_FLAG "1 << ${ARG_PRODUCT_BIT}" OUTPUT_FORMAT HEXADECIMAL)

    set(PRODUCT_INFO_FILE "${CMAKE_CURRENT_BINARY_DIR}/${ARG_TARGET}ProductInfo.cpp")
    configure_file("${WOLPER_RUNTIME_ROOT}/cmake/ProductInfo.cpp.in"
        "${PRODUCT_INFO_FILE}" @ONLY)

    set(RESOURCE_CONTENT
        "WOLPERLOGO RCDATA \"${WOLPER_RUNTIME_ROOT}/assets/WolperLogo.png\"\n")
    set(RESOURCE_INPUTS "${WOLPER_RUNTIME_ROOT}/assets/WolperLogo.png")
    # Each entry is NAME=PATH and becomes an RCDATA resource.
    foreach(RESOURCE IN LISTS ARG_EXTRA_RESOURCES)
        if(NOT RESOURCE MATCHES "^([A-Za-z0-9_]+)=(.+)$")
            message(FATAL_ERROR
                "wolper_add_product EXTRA_RESOURCES entry must be NAME=PATH: ${RESOURCE}")
        endif()
        string(APPEND RESOURCE_CONTENT
            "${CMAKE_MATCH_1} RCDATA \"${CMAKE_MATCH_2}\"\n")
        list(APPEND RESOURCE_INPUTS "${CMAKE_MATCH_2}")
    endforeach()
    set(RESOURCE_FILE
        "${CMAKE_CURRENT_BINARY_DIR}/${ARG_TARGET}Assets.rc")
    file(GENERATE OUTPUT "${RESOURCE_FILE}" CONTENT "${RESOURCE_CONTENT}")
    # The resource compiler does not report RCDATA inputs as dependencies,
    # so list them to rebuild the resources when an embedded file changes.
    set_source_files_properties("${RESOURCE_FILE}" PROPERTIES
        OBJECT_DEPENDS "${RESOURCE_INPUTS}")

    # Units moved into the obfuscated library are built there, not here.
    if(WOLPER_OBF_EXTRA_SOURCES)
        list(REMOVE_ITEM ARG_EXTRA_SOURCES ${WOLPER_OBF_EXTRA_SOURCES})
    endif()
    set(PRODUCT_SOURCES
        "${ARG_COMPOSITION_SOURCE}"
        ${ARG_EXTRA_SOURCES})
    if(WOLPER_BENCH AND WOLPER_EXTRA_SOURCES)
        list(APPEND PRODUCT_SOURCES ${WOLPER_EXTRA_SOURCES})
    endif()

    add_library(${ARG_TARGET} SHARED
        ${PRODUCT_SOURCES}
        "${PRODUCT_INFO_FILE}"
        "${RESOURCE_FILE}")
    target_precompile_headers(${ARG_TARGET} REUSE_FROM WolperRuntime)
    # The <target>_EXPORTS macro would differ from the reused header's macros.
    set_target_properties(${ARG_TARGET} PROPERTIES
        DEFINE_SYMBOL ""
        OUTPUT_NAME "${ARG_OUTPUT}"
        PDB_NAME "${ARG_OUTPUT}"
        VERSION "${IMAGE_VERSION}"
        MSVC_RUNTIME_LIBRARY "MultiThreaded"
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
        PDB_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
    target_include_directories(${ARG_TARGET} PRIVATE
        ${ARG_EXTRA_INCLUDE_DIRECTORIES})
    target_compile_definitions(${ARG_TARGET} PRIVATE
        ${ARG_EXTRA_DEFINITIONS})
    if(WOLPER_BENCH)
        target_compile_definitions(${ARG_TARGET} PRIVATE WOLPER_BENCH=1)
    endif()
    target_compile_options(${ARG_TARGET} PRIVATE /W4)
    set(WOLPER_LINK_OPTIONS /OPT:REF /OPT:ICF)
    if(WOLPER_SHIP_SYMBOLS)
        # %_PDB% stores only the PDB file name in the debug directory, never an
        # absolute machine path.
        list(APPEND WOLPER_LINK_OPTIONS /DEBUG /PDBALTPATH:%_PDB%)
    else()
        # Drop the debug directory, so the shipped image carries no PDB path and
        # no symbol name table.
        list(APPEND WOLPER_LINK_OPTIONS /DEBUG:NONE)
    endif()
    target_link_options(${ARG_TARGET} PRIVATE ${WOLPER_LINK_OPTIONS})
    target_link_libraries(${ARG_TARGET} PRIVATE
        WolperRuntime ${ARG_EXTRA_LIBRARIES})
    message(STATUS
        "${ARG_TARGET}: ${ARG_OUTPUT}.dll (${ARG_VERSION})")
endfunction()

foreach(WOLPER_PRODUCT_MANIFEST IN LISTS WOLPER_PRODUCT_MANIFESTS)
    include("${WOLPER_PRODUCT_MANIFEST}")
endforeach()

# The package scripts read the products that this configuration builds from
# here, so they need no product list of their own. The all-in-one bundles
# the ALL selection when its private package folder is checked out; the public
# selection ships standalone packages only.
get_property(WOLPER_PACKAGE_LINES GLOBAL PROPERTY WOLPER_PACKAGE_LINES)
get_property(WOLPER_ALL_IN_ONE_DLLS GLOBAL PROPERTY WOLPER_ALL_IN_ONE_DLLS)
get_property(WOLPER_ALL_IN_ONE_IMAGES GLOBAL PROPERTY WOLPER_ALL_IN_ONE_IMAGES)
if(WOLPER_PRODUCT STREQUAL "ALL" AND WOLPER_ALL_IN_ONE_DLLS
   AND EXISTS "${WOLPER_RUNTIME_ROOT}/products/allinone/package/WolperAllInOne/manifest.toml")
    list(LENGTH WOLPER_ALL_IN_ONE_IMAGES WOLPER_ALL_IN_ONE_IMAGE_COUNT)
    if(WOLPER_ALL_IN_ONE_IMAGE_COUNT GREATER 1)
        message(FATAL_ERROR "Only one all-in-one product can pack an images folder")
    endif()
    list(JOIN WOLPER_ALL_IN_ONE_DLLS " " WOLPER_ALL_IN_ONE_DLL_TEXT)
    # The all-in-one declares no product, so its version stays in its package's manifest.toml.
    list(APPEND WOLPER_PACKAGE_LINES
        "allinone|allinone|WolperAllInOne|||WOLPER-ALL-IN-ONE.tempest|${WOLPER_ALL_IN_ONE_IMAGES}|${WOLPER_ALL_IN_ONE_DLL_TEXT}")
endif()
list(JOIN WOLPER_PACKAGE_LINES "\n" WOLPER_PACKAGE_TEXT)
file(WRITE "${CMAKE_BINARY_DIR}/bin/wolper-packages.txt" "${WOLPER_PACKAGE_TEXT}\n")
