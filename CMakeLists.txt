cmake_minimum_required(VERSION 3.13)

# The iOS toolchain (third_party/vendor_tools/ios.toolchain.cmake) reads DEPLOYMENT_TARGET while
# configuring the project and derives both the deployment target and the compiler target triple
# from it. Apple toolchains reject iOS deployment targets below 15.0 (Xcode 26/27 SDKs), and
# the tgfx Metal backend has its own >= 13.0 floor that 15.0 satisfies, so Metal builds must
# pre-set the minimum before configuration — otherwise the toolchain's own iOS default flows into
# tgfx and trips those checks. Raising it here is what lets `gen_ios -DPAG_USE_METAL=ON` work
# without extra flags (as documented in ios/README.md). This only applies to iOS builds; macOS
# keeps its own default. Callers can override with -DDEPLOYMENT_TARGET=... explicitly.
if (PAG_USE_METAL AND NOT DEFINED DEPLOYMENT_TARGET AND PLATFORM MATCHES "^(OS|SIMULATOR)")
    set(DEPLOYMENT_TARGET "15.0" CACHE STRING "Minimum iOS deployment target" FORCE)
endif ()

# xcode-gen reads this declaration to derive the workspace project name. Keep a single plain
# declaration so metadata-only probes cannot change the generated iOS project references.
project(PAG)

function(GetPAGTestToolchain output)
    set(compilerName "${CMAKE_CXX_COMPILER_ID}")
    if (MSVC AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        set(compilerName "clang-cl")
    endif ()
    set(${output} "${compilerName} ${CMAKE_CXX_COMPILER_VERSION} $<CONFIG>" PARENT_SCOPE)
endfunction()

# This metadata-only entry point detects the current compiler without installing dependencies or
# configuring libpag targets. Cache identity includes the version, not the installation path.
if (PAG_TOOLCHAIN_ONLY)
    GetPAGTestToolchain(toolchain)
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/baseline-toolchain-$<CONFIG>.txt"
            CONTENT "${toolchain}\n")
    return()
endif ()

if (APPLE)
    enable_language(OBJC OBJCXX)
endif ()

# Uncomment the next 4 lines to build libpag for Intel cpus on Apple Silicon devices.
#if (APPLE AND NOT IOS)
#    SET(CMAKE_SYSTEM_PROCESSOR x86_64)
#    SET(CMAKE_OSX_ARCHITECTURES x86_64)
#endif ()

# Uncomment the next line to enable debug mode for third-party libraries.
#set(VENDOR_DEBUG ON)
#set(CMAKE_VERBOSE_MAKEFILE ON)


include(./third_party/vendor_tools/vendor.cmake)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
cmake_policy(SET CMP0063 NEW)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)

# Options for building libpag
option(PAG_USE_OPENGL "Allow use of OpenGL as GPU backend" ON)
option(PAG_USE_METAL "Use Metal as the GPU backend on Apple platforms" OFF)
option(PAG_USE_VULKAN "Use Vulkan as the GPU backend" OFF)
option(PAG_USE_D3D12 "Use D3D12 as the GPU backend on Windows" OFF)
option(PAG_D3D12_USE_WARP "Force the D3D12 backend onto the WARP software rasterizer" OFF)
option(PAG_USE_WEBGPU "Use WebGPU as the GPU backend on Web" OFF)
option(PAG_USE_SWIFTSHADER "Allow build with the SwiftShader library" OFF)
option(PAG_USE_ANGLE "Allow build with the ANGLE library" OFF)
option(PAG_USE_QT "Allow build with QT frameworks" OFF)
option(PAG_USE_RTTR "Enable RTTR support" OFF)
option(PAG_USE_HARFBUZZ "Enable HarfBuzz support" OFF)
option(PAG_USE_C "Enable c API" OFF)
option(PAG_BUILD_PAGX "Enable PAGX format support" OFF)
option(PAG_BUILD_VIDEO_EXPORTER "Enable the native PAGX VideoExporter" ON)
option(PAG_BUILD_CLI "Enable building the command-line tool" OFF)
option(PAG_BUILD_SVG "Enable SVG import/export support" OFF)
option(PAG_BUILD_HTML "Enable HTML import support" OFF)
option(PAG_BUILD_PPT "Enable PPT export support" OFF)

# EMSCRIPTEN_PTHREADS can be set by vendor tools for building the wasm-mt architecture.
if (NOT WEB OR EMSCRIPTEN_PTHREADS)
    option(PAG_USE_THREADS "Enable support for multithreaded rendering" ON)
endif ()

if (NOT MACOS AND NOT IOS AND NOT WEB)
    option(PAG_USE_FREETYPE "Allow use of embedded freetype library" ON)
else ()
    option(PAG_USE_FREETYPE "Allow use of embedded freetype library" OFF)
endif ()

if (IOS OR WEB)
    option(PAG_USE_WEBP_DECODE "Enable embedded WEBP decoding support" ON)
elseif (ANDROID)
    option(PAG_USE_FFAVC "Allow use of embedded ffavc as fallback video decoder" ON)
elseif (NOT OHOS)
    option(PAG_USE_PNG_DECODE "Enable embedded PNG decoding support" ON)
    option(PAG_USE_PNG_ENCODE "Enable embedded PNG encoding support" ON)
    option(PAG_USE_JPEG_DECODE "Enable embedded JPEG decoding support" ON)
    option(PAG_USE_JPEG_ENCODE "Enable embedded JPEG encoding support" ON)
    option(PAG_USE_WEBP_DECODE "Enable embedded WEBP decoding support" ON)
    option(PAG_USE_WEBP_ENCODE "Enable embedded WEBP encoding support" ON)
endif ()

if (NOT WEB)
    if (NOT IOS AND NOT OHOS OR SDK_NAME STREQUAL iphonesimulator)
        option(PAG_USE_LIBAVC "Allow use of embedded libavc as fallback video decoder" ON)
    endif ()
    option(PAG_BUILD_SHARED "Allow build shared library" ON)
endif ()

if (MACOS OR IOS)
    option(PAG_BUILD_FRAMEWORK "Allow build framework" ON)
    option(PAG_USE_SYSTEM_LZ4 "Allow use of system lz4 library" ON)
else ()
    set(PAG_BUILD_FRAMEWORK OFF)
    set(PAG_USE_SYSTEM_LZ4 OFF)
endif ()

if ($ENV{CLION_IDE})
    set(CLION_IDE ON)
else ()
    set(CLION_IDE OFF)
endif ()
get_directory_property(HasParent PARENT_DIRECTORY)
if (MACOS AND CLION_IDE AND NOT HasParent)
    # CLion project needs test targets.
    option(PAG_BUILD_TESTS "Build libpag tests" ON)
endif ()

# Normalize GPU backend options before validating the resolved selection below. Non-GL backends
# override OpenGL and its Qt / SwiftShader / ANGLE variants, so disable them before the GL variant
# fixup can re-enable OpenGL.
if (PAG_USE_METAL OR PAG_USE_VULKAN OR PAG_USE_D3D12 OR PAG_USE_WEBGPU)
    foreach (gl_variant PAG_USE_OPENGL PAG_USE_QT PAG_USE_SWIFTSHADER PAG_USE_ANGLE)
        if (${gl_variant})
            message(WARNING "${gl_variant} is ignored because a non-OpenGL backend is enabled.")
        endif ()
    endforeach ()
    set(PAG_USE_OPENGL OFF)
    set(PAG_USE_QT OFF)
    set(PAG_USE_SWIFTSHADER OFF)
    set(PAG_USE_ANGLE OFF)
endif ()

# Metal only exists on Apple platforms — reject it elsewhere up front instead of failing later
# with a pile of undefined symbols. The matching iOS deployment-target bump lives at the top of
# this file, because the toolchain reads DEPLOYMENT_TARGET before project() runs.
if (PAG_USE_METAL AND NOT APPLE)
    message(FATAL_ERROR "PAG_USE_METAL is only supported on Apple platforms.")
endif ()
# The Metal backend supports the iOS simulator on arm64 only.
if (PAG_USE_METAL AND IOS)
    set(CMAKE_XCODE_ATTRIBUTE_EXCLUDED_ARCHS[sdk=iphonesimulator*] "x86_64")
endif ()

# The WebGPU backend glue (src/rendering/gpu/webgpu/) pulls in tgfx's webgpu headers, which
# require emscripten — reject the flag on other platforms at configure time instead of failing
# on missing headers.
if (PAG_USE_WEBGPU AND NOT WEB)
    message(FATAL_ERROR "PAG_USE_WEBGPU is only supported on the Web platform.")
endif ()

# D3D12 only exists on Windows — reject it elsewhere up front instead of failing later with a
# pile of undefined symbols. WARP is a D3D12-only test/CI mode.
if (PAG_USE_D3D12 AND NOT WIN32)
    message(FATAL_ERROR "PAG_USE_D3D12 is only supported on Windows.")
endif ()
if (PAG_D3D12_USE_WARP)
    if (NOT PAG_USE_D3D12)
        message(FATAL_ERROR "PAG_D3D12_USE_WARP requires PAG_USE_D3D12=ON.")
    endif ()
    list(APPEND PAG_DEFINES PAG_D3D12_USE_WARP)
endif ()

if (PAG_USE_QT)
    set(PAG_USE_SWIFTSHADER OFF)
    set(PAG_USE_ANGLE OFF)
elseif (PAG_USE_SWIFTSHADER)
    set(PAG_USE_ANGLE OFF)
endif ()

# PAG_BUILD_CLI requires PAG_BUILD_PAGX, PAG_BUILD_SVG, PAG_BUILD_HTML and PAG_BUILD_PPT
if (PAG_BUILD_CLI)
    set(PAG_BUILD_PAGX ON)
    set(PAG_BUILD_SVG ON)
    set(PAG_BUILD_HTML ON)
    set(PAG_BUILD_PPT ON)
endif ()
if (PAG_BUILD_SVG)
    set(PAG_BUILD_PAGX ON)
endif ()
if (PAG_BUILD_HTML)
    set(PAG_BUILD_PAGX ON)
endif ()
if (PAG_BUILD_PPT)
    set(PAG_BUILD_PAGX ON)
endif ()

# PAG_BUILD_PAGX enables HarfBuzz
if (PAG_BUILD_PAGX)
    set(PAG_USE_HARFBUZZ ON)
endif ()

if (PAG_USE_QT OR PAG_USE_SWIFTSHADER OR PAG_USE_ANGLE)
    set(PAG_USE_OPENGL ON)
endif ()

# Require one resolved backend so source selection, compile definitions and tgfx options agree
# without depending on tgfx's backend priority rules.
set(PAG_GPU_BACKENDS OPENGL METAL VULKAN D3D12 WEBGPU)
set(PAG_ENABLED_GPU_BACKENDS "")
foreach (backend IN LISTS PAG_GPU_BACKENDS)
    if (PAG_USE_${backend})
        list(APPEND PAG_ENABLED_GPU_BACKENDS ${backend})
    endif ()
endforeach ()
list(LENGTH PAG_ENABLED_GPU_BACKENDS PAG_GPU_BACKENDS_COUNT)
if (NOT PAG_GPU_BACKENDS_COUNT EQUAL 1)
    message(FATAL_ERROR
            "Exactly one GPU backend must be enabled "
            "(PAG_USE_OPENGL / PAG_USE_METAL / PAG_USE_VULKAN / PAG_USE_D3D12 / PAG_USE_WEBGPU).")
endif ()
list(GET PAG_ENABLED_GPU_BACKENDS 0 PAG_GPU_BACKEND)

# tgfx backend availability does not imply that libpag has implemented its device and platform glue.
set(PAG_IMPLEMENTED_GPU_BACKENDS OPENGL METAL WEBGPU D3D12)
if (NOT PAG_GPU_BACKEND IN_LIST PAG_IMPLEMENTED_GPU_BACKENDS)
    message(FATAL_ERROR "The libpag ${PAG_GPU_BACKEND} backend is not yet implemented.")
endif ()
string(TOLOWER "${PAG_GPU_BACKEND}" PAG_GPU_BACKEND_DIRECTORY)
set(PAG_GPU_BACKEND_PATH "${CMAKE_CURRENT_SOURCE_DIR}/src/rendering/gpu/${PAG_GPU_BACKEND_DIRECTORY}")
if (NOT IS_DIRECTORY "${PAG_GPU_BACKEND_PATH}")
    message(FATAL_ERROR "Missing libpag ${PAG_GPU_BACKEND} backend directory: ${PAG_GPU_BACKEND_PATH}")
endif ()

# Apple integration and backend-specific tests still need this macro. Core device implementations
# are selected below by directory, independently of tgfx's private compile definitions.
list(APPEND PAG_DEFINES TGFX_USE_${PAG_GPU_BACKEND})

if (PAG_USE_FFAVC)
    set(PAG_USE_LIBAVC OFF)
endif ()

if (PAG_BUILD_TESTS)
    set(PAG_USE_FREETYPE ON)
    set(PAG_BUILD_PAGX ON)
    set(PAG_BUILD_CLI ON)
    set(PAG_BUILD_SVG ON)
    set(PAG_BUILD_HTML ON)
    set(PAG_BUILD_PPT ON)
    set(PAG_USE_HARFBUZZ ON)
    set(PAG_USE_SYSTEM_LZ4 OFF)
    set(PAG_BUILD_SHARED OFF)
endif ()

# VideoExporter is native-only. CLI and tests require it, so explicitly disabling it for those
# builds is rejected rather than silently overriding the user's choice. The wasm test binary is the
# one web build that needs the exporter, because its async video export lane drives it directly.
if (WEB AND NOT PAG_BUILD_WEB_VIDEO_EXPORT_TESTS)
    set(PAG_BUILD_VIDEO_EXPORTER OFF)
elseif ((PAG_BUILD_CLI OR PAG_BUILD_TESTS) AND NOT PAG_BUILD_VIDEO_EXPORTER)
    message(FATAL_ERROR "PAG_BUILD_CLI and PAG_BUILD_TESTS require PAG_BUILD_VIDEO_EXPORTER=ON")
endif ()

if (PAG_BUILD_PAGX AND PAG_BUILD_VIDEO_EXPORTER)
    list(APPEND PAG_DEFINES PAG_BUILD_VIDEO_EXPORTER)
endif ()

set(TGFX_BUILD_LAYERS ON)

message("PAG_USE_LIBAVC: ${PAG_USE_LIBAVC}")
message("PAG_USE_RTTR: ${PAG_USE_RTTR}")
message("PAG_USE_HARFBUZZ: ${PAG_USE_HARFBUZZ}")
message("PAG_BUILD_PAGX: ${PAG_BUILD_PAGX}")
message("PAG_BUILD_VIDEO_EXPORTER: ${PAG_BUILD_VIDEO_EXPORTER}")
message("PAG_BUILD_CLI: ${PAG_BUILD_CLI}")
message("PAG_BUILD_SVG: ${PAG_BUILD_SVG}")
message("PAG_BUILD_HTML: ${PAG_BUILD_HTML}")
message("PAG_BUILD_PPT: ${PAG_BUILD_PPT}")
message("PAG_USE_SYSTEM_LZ4: ${PAG_USE_SYSTEM_LZ4}")
message("PAG_USE_C: ${PAG_USE_C}")
message("PAG_BUILD_SHARED: ${PAG_BUILD_SHARED}")
message("PAG_BUILD_FRAMEWORK: ${PAG_BUILD_FRAMEWORK}")
message("PAG_BUILD_TESTS: ${PAG_BUILD_TESTS}")

if (NOT CMAKE_OSX_DEPLOYMENT_TARGET)
    if (DEPLOYMENT_TARGET)
        set(CMAKE_OSX_DEPLOYMENT_TARGET ${DEPLOYMENT_TARGET})
    elseif (MACOS)
        # Recent Apple toolchains reject the old 10.15 default: libc++ warns below 11.0
        # (-Werror makes it fatal) and the SDK refuses below 12.0 with the Xcode generator.
        set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0")
    elseif (IOS)
        # libc++ and the SDK both reject a deployment target below 15.0.
        set(CMAKE_OSX_DEPLOYMENT_TARGET "15.0")
    endif ()
endif ()

# iOS 15.0 is the lowest target both Xcode 26 (iOS 15-26) and Xcode 27 (iOS 15-27) accept. The
# Ninja path never loads the toolchain, so this is the only thing guarding it there.
if (IOS AND CMAKE_OSX_DEPLOYMENT_TARGET VERSION_LESS "15.0")
    message(FATAL_ERROR "Building for iOS requires CMAKE_OSX_DEPLOYMENT_TARGET >= 15.0.")
endif ()

file(STRINGS "src/rendering/PAG.cpp" VERSION_FILE)
set(PAG_VERSION "")
foreach (LINE IN LISTS VERSION_FILE)
    if (LINE MATCHES "\\sdkVersion[^ $]+")
        string(REGEX MATCH "\\\"[^ $]+" VERSION ${LINE})
        string(LENGTH ${VERSION} VERSION_LENGTH)
        MATH(EXPR VERSION_LENGTH "${VERSION_LENGTH}-2")
        string(SUBSTRING ${VERSION} 1 ${VERSION_LENGTH} PAG_VERSION)
        break()
    endif ()
endforeach ()
message("PAG_VERSION: ${PAG_VERSION}")

if (NOT TGFX_DIR)
    set(TGFX_DIR third_party/tgfx)
else ()
    set(HAS_CUSTOM_TGFX_DIR ON)
endif ()
get_filename_component(TGFX_DIR "${TGFX_DIR}" REALPATH BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")

# collects pag include directories.
list(APPEND PAG_INCLUDES src)

file(GLOB_RECURSE PAG_HEADERS include/*.h)
list(APPEND PAG_FILES ${PAG_HEADERS})
# collects pag source files.
file(GLOB_RECURSE SRC_FILES
        src/base/*.*
        src/codec/*.*
        src/rendering/*.*)
# Keep backend implementations out of the shared source list, including Objective-C++ sources on
# non-Apple platforms. Only the selected backend directories are added back.
list(FILTER SRC_FILES EXCLUDE REGEX
        "/(rendering/gpu|base/utils/cast)/(opengl|metal|vulkan|d3d12|webgpu)/")
file(GLOB_RECURSE PAG_GPU_BACKEND_FILES CONFIGURE_DEPENDS "${PAG_GPU_BACKEND_PATH}/*.*")
file(GLOB_RECURSE PAG_CAST_BACKEND_FILES CONFIGURE_DEPENDS
        "src/base/utils/cast/${PAG_GPU_BACKEND_DIRECTORY}/*.*")

# GL state preservation is platform-specific. Web and Windows keep the same null factory as Metal.
if (PAG_USE_OPENGL AND NOT WEB AND NOT WIN32)
    list(FILTER SRC_FILES EXCLUDE REGEX "/rendering/gpu/ExternalStateGuard\\.cpp$")
else ()
    list(FILTER PAG_GPU_BACKEND_FILES EXCLUDE REGEX "/GLRestorer\\.(h|cpp)$")
endif ()
if (PAG_USE_METAL)
    list(FILTER SRC_FILES EXCLUDE REGEX "/base/utils/cast/MetalTexture\\.cpp$")
endif ()
if (PAG_USE_D3D12)
    list(FILTER SRC_FILES EXCLUDE REGEX "/base/utils/cast/D3D12Texture\\.cpp$")
endif ()
list(APPEND PAG_FILES ${SRC_FILES} ${PAG_GPU_BACKEND_FILES} ${PAG_CAST_BACKEND_FILES})

if (PAG_BUILD_PAGX)
    # pagx core + utils + xml (always included with PAGX)
    file(GLOB PAGX_CORE_SOURCES CONFIGURE_DEPENDS src/pagx/*.cpp)
    list(REMOVE_ITEM PAGX_CORE_SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/src/pagx/VideoExporter.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/pagx/VideoExportFrame.cpp)
    if (PAG_BUILD_VIDEO_EXPORTER)
        list(APPEND PAGX_CORE_SOURCES src/pagx/VideoExporter.cpp src/pagx/VideoExportFrame.cpp)
    endif ()
    file(GLOB PAGX_NODES_SOURCES CONFIGURE_DEPENDS src/pagx/nodes/*.cpp)
    list(APPEND PAGX_CORE_SOURCES ${PAGX_NODES_SOURCES})
    file(GLOB PAGX_ANIMATION_SOURCES CONFIGURE_DEPENDS src/pagx/animation/*.cpp)
    list(APPEND PAGX_CORE_SOURCES ${PAGX_ANIMATION_SOURCES})
    file(GLOB_RECURSE PAGX_RUNTIME_SOURCES CONFIGURE_DEPENDS src/pagx/runtime/*.cpp)
    list(APPEND PAGX_CORE_SOURCES ${PAGX_RUNTIME_SOURCES})
    file(GLOB_RECURSE PAGX_UTILS_SOURCES CONFIGURE_DEPENDS src/pagx/utils/*.*)
    file(GLOB_RECURSE PAGX_XML_SOURCES CONFIGURE_DEPENDS src/pagx/xml/*.*)
    # SVG transform/path parsers and CSS class rules are shared with pagx HTML import.
    list(APPEND PAGX_CORE_SOURCES
        src/pagx/svg/SVGPathParser.cpp
        src/pagx/svg/SVGTransformParser.cpp
        src/pagx/svg/SVGCssRules.cpp
        src/pagx/svg/SVGCssRules.h
        src/pagx/svg/SVGTextureFilterUtils.cpp
        src/pagx/svg/SVGTextureFilterUtils.h
    )
    list(APPEND PAG_FILES ${PAGX_CORE_SOURCES} ${PAGX_UTILS_SOURCES} ${PAGX_XML_SOURCES})
    # renderer module (text layout, font embedding, etc.)
    file(GLOB_RECURSE RENDERER_FILES CONFIGURE_DEPENDS src/renderer/*.*)
    list(APPEND PAG_FILES ${RENDERER_FILES})

    if (PAG_BUILD_SVG)
        list(APPEND PAG_FILES src/pagx/svg/SVGImporter.cpp src/pagx/svg/SVGParserContext.h)
        list(APPEND PAG_FILES src/pagx/svg/SVGFilterParser.cpp src/pagx/svg/SVGFilterParser.h)
        list(APPEND PAG_FILES src/pagx/svg/SVGNoiseUtils.cpp src/pagx/svg/SVGNoiseUtils.h)
        list(APPEND PAG_FILES src/pagx/svg/SVGExporter.cpp src/pagx/svg/SVGFeatureProbe.cpp)
        list(APPEND PAG_FILES src/pagx/svg/SVGNativeTrim.cpp src/pagx/svg/SVGNativeTrim.h)
        list(APPEND PAG_FILES src/pagx/svg/SVGAnimationPlan.cpp src/pagx/svg/SVGAnimationPlan.h)
        list(APPEND PAG_FILES src/pagx/svg/SVGAnimationWriter.cpp src/pagx/svg/SVGAnimationWriter.h)
        list(APPEND PAG_FILES src/pagx/svg/SVGTrackCompiler.cpp src/pagx/svg/SVGTrackCompiler.h)
        list(APPEND PAG_FILES src/pagx/svg/SVGDocumentSceneRuntime.cpp src/pagx/svg/SVGDocumentSceneRuntime.h)
        list(APPEND PAG_FILES src/pagx/svg/SVGDocumentTypes.h)
        list(APPEND PAG_FILES src/pagx/svg/SVGDocumentEmitter.cpp src/pagx/svg/SVGDocumentEmitter.h)
        list(APPEND PAG_FILES src/pagx/svg/SVGDocumentEffectPlan.cpp src/pagx/svg/SVGDocumentEffectPlan.h)
        list(APPEND PAG_FILES src/pagx/svg/SVGDocumentComposite.cpp src/pagx/svg/SVGDocumentComposite.h)
        list(APPEND PAG_FILES src/pagx/svg/SVGCoverageLedger.cpp src/pagx/svg/SVGCoverageLedger.h)
        list(APPEND PAG_FILES src/pagx/svg/SMILAnimationParser.cpp src/pagx/svg/SMILAnimationParser.h)
    endif ()

    if (PAG_BUILD_HTML)
        list(APPEND PAG_FILES
            src/pagx/html/importer/HTMLAnimationBuilder.cpp
            src/pagx/html/importer/HTMLAnimationBuilder.h
            src/pagx/html/importer/HTMLBoxAttributes.h
            src/pagx/html/importer/HTMLCssCascade.cpp
            src/pagx/html/importer/HTMLCssCascade.h
            src/pagx/html/importer/HTMLDetail.cpp
            src/pagx/html/importer/HTMLDetail.h
            src/pagx/html/importer/HTMLDiagnosticSink.cpp
            src/pagx/html/importer/HTMLDiagnosticSink.h
            src/pagx/html/importer/HTMLElementEmitter.cpp
            src/pagx/html/importer/HTMLFlexInferencePass.cpp
            src/pagx/html/importer/HTMLIdAllocator.cpp
            src/pagx/html/importer/HTMLIdAllocator.h
            src/pagx/html/importer/HTMLImageResources.cpp
            src/pagx/html/importer/HTMLImageResources.h
            src/pagx/html/importer/HTMLImporter.cpp
            src/pagx/html/importer/HTMLInlineSvgEmitter.cpp
            src/pagx/html/importer/HTMLInlineSvgEmitter.h
            src/pagx/html/importer/HTMLLayerBuilder.cpp
            src/pagx/html/importer/HTMLLayerBuilder.h
            src/pagx/html/importer/HTMLParserContext.cpp
            src/pagx/html/importer/HTMLParserContext.h
            src/pagx/html/importer/HTMLStyleCascade.cpp
            src/pagx/html/importer/HTMLStyleCascade.h
            src/pagx/html/importer/HTMLSubsetPropertyTable.cpp
            src/pagx/html/importer/HTMLSubsetPropertyTable.h
            src/pagx/html/importer/HTMLSubsetTransformer.cpp
            src/pagx/html/importer/HTMLSubsetTransformer.h
            src/pagx/html/importer/HTMLSvgFilterDecoder.cpp
            src/pagx/html/importer/HTMLSvgFilterDecoder.h
            src/pagx/html/importer/HTMLTextFragmentBuilder.cpp
            src/pagx/html/importer/HTMLTextFragmentBuilder.h
            src/pagx/html/importer/HTMLTransform3D.cpp
            src/pagx/html/importer/HTMLTransform3D.h
            src/pagx/html/importer/HTMLTransformContext.h
            src/pagx/html/importer/HTMLTransformPasses.cpp
            src/pagx/html/importer/HTMLTransformPasses.h
            src/pagx/html/importer/HTMLTransformPassUtils.cpp
            src/pagx/html/importer/HTMLTransformPassUtils.h
            src/pagx/html/importer/HTMLValueParser.cpp
            src/pagx/html/importer/HTMLValueParser.h)
    endif ()

    if (PAG_BUILD_PPT)
        file(GLOB_RECURSE PAGX_PPT_SOURCES CONFIGURE_DEPENDS src/pagx/ppt/*.*)
        list(APPEND PAG_FILES ${PAGX_PPT_SOURCES})
    endif ()
    # PAGX export can always produce an in-memory ZIP (PAGXExporter::ToData), so minizip is part
    # of every PAGX build rather than only the HTML/PPT exporters.
    set(MINIZIP_DIR ${TGFX_DIR}/third_party/zlib/contrib/minizip)
    list(APPEND PAG_FILES ${MINIZIP_DIR}/zip.c ${MINIZIP_DIR}/ioapi.c)
    list(APPEND PAG_INCLUDES ${MINIZIP_DIR})

    # HTML exporter (importer subtree is wired separately above so PAG_BUILD_HTML can keep
    # it out of non-HTML builds)
    file(GLOB_RECURSE HTML_EXPORTER_SOURCES CONFIGURE_DEPENDS src/pagx/html/*.*)
    list(FILTER HTML_EXPORTER_SOURCES EXCLUDE REGEX "src/pagx/html/importer/")
    list(APPEND PAG_FILES ${HTML_EXPORTER_SOURCES})

    # woff2 encoder + decoder + brotli (embedded font → WOFF2 in HTML/SVG exporters, WOFF2 reading
    # in the SVG importer)
    set(WOFF2_DIR third_party/woff2)
    set(BROTLI_DIR ${WOFF2_DIR}/brotli)
    set(WOFF2_SOURCES
            ${WOFF2_DIR}/src/font.cc
            ${WOFF2_DIR}/src/glyph.cc
            ${WOFF2_DIR}/src/normalize.cc
            ${WOFF2_DIR}/src/table_tags.cc
            ${WOFF2_DIR}/src/transform.cc
            ${WOFF2_DIR}/src/variable_length.cc
            ${WOFF2_DIR}/src/woff2_common.cc
            ${WOFF2_DIR}/src/woff2_enc.cc
            ${WOFF2_DIR}/src/woff2_dec.cc
            ${WOFF2_DIR}/src/woff2_out.cc)
    file(GLOB BROTLI_COMMON_SOURCES ${BROTLI_DIR}/c/common/*.c)
    file(GLOB BROTLI_ENC_SOURCES ${BROTLI_DIR}/c/enc/*.c)
    file(GLOB BROTLI_DEC_SOURCES ${BROTLI_DIR}/c/dec/*.c)
    set(WOFF2_ALL_SOURCES ${WOFF2_SOURCES} ${BROTLI_COMMON_SOURCES} ${BROTLI_ENC_SOURCES}
            ${BROTLI_DEC_SOURCES})
    list(APPEND PAG_FILES ${WOFF2_ALL_SOURCES})
    list(APPEND PAG_INCLUDES ${WOFF2_DIR}/include ${BROTLI_DIR}/c/include)
    # Suppress warnings for third-party woff2/brotli code that does not pass -Werror -Weffc++.
    set_source_files_properties(${WOFF2_ALL_SOURCES} PROPERTIES COMPILE_OPTIONS "-w")
endif ()
file(GLOB COMMON_FILES src/platform/*.*)
list(APPEND PAG_FILES ${COMMON_FILES})

if (CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    list(APPEND PAG_COMPILE_OPTIONS -Werror -Wall -Wextra -Weffc++ -pedantic -Werror=return-type -Wno-unused-command-line-argument)
endif ()

if (MSVC)
    list(APPEND PAG_COMPILE_OPTIONS "/utf-8")
    list(APPEND PAG_COMPILE_OPTIONS /w44251 /w44275)
endif ()

# Sets flags
if (CMAKE_BUILD_TYPE STREQUAL "Debug")
    list(APPEND PAG_DEFINES DEBUG)
    #set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fsanitize=address -fno-omit-frame-pointer -g -O1")
endif ()

if (PAG_BUILD_SHARED)
    list(APPEND PAG_DEFINES PAG_DLL)
endif ()

if (PAG_USE_C)
    file(GLOB PAG_C_FILES src/c/*.* src/c/ext/*.*)
    list(APPEND PAG_FILES ${PAG_C_FILES})
endif ()

if (PAG_USE_LIBAVC)
    list(APPEND PAG_DEFINES PAG_USE_LIBAVC)
    list(APPEND PAG_STATIC_VENDORS libavc)
    list(APPEND PAG_INCLUDES third_party/libavc/common third_party/libavc/decoder)
endif ()

if (PAG_USE_QT)
    # need to set the CMAKE_PREFIX_PATH to local QT installation path, for example :
    # set(CMAKE_PREFIX_PATH /Users/username/Qt6.2.0/Qt6.2.0/clang_64/lib/cmake)
    find_package(QT NAMES Qt6 REQUIRED COMPONENTS Core)
    find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets OpenGL Quick)
    list(APPEND PAG_SHARED_LIBS Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::OpenGL
            Qt${QT_VERSION_MAJOR}::Quick)
    file(GLOB_RECURSE PLATFORM_FILES src/platform/qt/*.*)
    list(APPEND PAG_FILES ${PLATFORM_FILES})
    list(APPEND PAG_DEFINES GL_SILENCE_DEPRECATION)
    if (MACOS)
        file(GLOB CGL_PLATFORM_FILES src/platform/mac/private/HardwareDecoder.mm
                src/platform/cocoa/private/HardwareDecodeContext.mm)
        list(APPEND PAG_FILES ${CGL_PLATFORM_FILES})
    endif ()
elseif (PAG_USE_SWIFTSHADER)
    file(GLOB SWIFTSHADER_LIBRARIES ${TGFX_DIR}/vendor/swiftshader/${PLATFORM}/${ARCH}/*${CMAKE_SHARED_LIBRARY_SUFFIX})
    list(APPEND PAG_SHARED_LIBS ${SWIFTSHADER_LIBRARIES})
    list(APPEND PAG_INCLUDES ${TGFX_DIR}/vendor/swiftshader/include)
    file(GLOB_RECURSE PLATFORM_FILES src/platform/swiftshader/*.*)
    list(APPEND PAG_FILES ${PLATFORM_FILES})
else ()
    set(USE_NATIVE_PLATFORM ON)
endif ()

if (PAG_USE_RTTR)
    list(APPEND PAG_DEFINES PAG_USE_RTTR)
    list(APPEND PAG_STATIC_VENDORS rttr)
    # Treated as system include to suppress warnings from rttr headers instantiated in libpag sources.
    set(RTTR_INCLUDE third_party/out/rttr/${INCLUDE_ENTRY})
endif ()

if (PAG_USE_HARFBUZZ)
    list(APPEND PAG_DEFINES PAG_USE_HARFBUZZ)
    if (HARFBUZZ_LIB AND HARFBUZZ_INCLUDE)
        # Prebuilt HarfBuzz static library and headers provided externally.
        message("HARFBUZZ_LIB: ${HARFBUZZ_LIB}")
        message("HARFBUZZ_INCLUDE: ${HARFBUZZ_INCLUDE}")
        list(APPEND PAG_INCLUDES ${HARFBUZZ_INCLUDE})
        # Use PAG_SHARED_LIBS to avoid embedding into the static libpag archive.
        list(APPEND PAG_SHARED_LIBS ${HARFBUZZ_LIB})
    else ()
        # Built-in HarfBuzz, compile from third_party.
        list(APPEND PAG_STATIC_VENDORS harfbuzz)
        list(APPEND PAG_INCLUDES third_party/harfbuzz/src)
    endif ()
endif ()

if (PAG_BUILD_PAGX)
    list(APPEND PAG_DEFINES PAG_BUILD_PAGX)
    list(APPEND PAG_STATIC_VENDORS expat SheenBidi)
    list(APPEND PAG_INCLUDES third_party/SheenBidi/Headers
            third_party/expat/expat/lib)
    list(APPEND PAG_INCLUDES ${TGFX_DIR}/third_party/out/zlib/${INCLUDE_ENTRY})
    if (WIN32)
        list(APPEND PAG_DEFINES XML_STATIC)
    endif ()
endif ()

if (PAG_BUILD_SVG)
    list(APPEND PAG_DEFINES PAG_BUILD_SVG)
endif ()

if (PAG_BUILD_HTML)
    list(APPEND PAG_DEFINES PAG_BUILD_HTML)
endif ()

if (PAG_BUILD_PPT)
    list(APPEND PAG_DEFINES PAG_BUILD_PPT)
endif ()

if (PAG_BUILD_CLI OR PAG_BUILD_TESTS)
    list(APPEND PAG_STATIC_VENDORS libxml2)
    list(APPEND PAG_INCLUDES third_party/out/libxml2/${INCLUDE_ENTRY})
    list(APPEND PAG_DEFINES LIBXML_STATIC)
endif ()

function(find_include_dirs out)
    file(GLOB_RECURSE headers ${ARGN})
    foreach (path ${headers})
        get_filename_component(dir ${path} PATH)
        list(APPEND include_dirs ${dir})
    endforeach ()
    list(REMOVE_DUPLICATES include_dirs)
    set(${out} ${include_dirs} PARENT_SCOPE)
endfunction()

# Apple drawable implementations and surface category headers are selected per GPU backend.
# Public surface categories share a translation unit with their class so ordinary static linking
# retains them without -ObjC. Private factories use direct C++ calls to the selected backend.
# On iOS both public categories declare FromLayer:, and framework consumers have no TGFX_USE_*
# build macros, so only the selected backend's category header is exported.
if (APPLE)
    if (PAG_USE_METAL)
        set(PAG_SURFACE_BACKEND_HEADER "PAGSurface+Metal.h")
        set(PAG_APPLE_EXCLUDED_BACKEND_REGEX "(/private/opengl(/|$)|PAGSurface\\+OpenGL\\.)")
    else ()
        set(PAG_SURFACE_BACKEND_HEADER "PAGSurface+OpenGL.h")
        set(PAG_APPLE_EXCLUDED_BACKEND_REGEX "(/private/metal(/|$)|PAGSurface\\+Metal\\.)")
    endif ()
    if (USE_NATIVE_PLATFORM)
        configure_file(src/platform/cocoa/PAGSurfaceBackend.h.in
                ${CMAKE_CURRENT_BINARY_DIR}/generated/PAGSurfaceBackend.h @ONLY)
        list(APPEND PAG_FILES ${CMAKE_CURRENT_BINARY_DIR}/generated/PAGSurfaceBackend.h)
        list(APPEND PAG_PLATFORM_HEADERS ${CMAKE_CURRENT_BINARY_DIR}/generated/PAGSurfaceBackend.h)
        list(APPEND PAG_INCLUDES ${CMAKE_CURRENT_BINARY_DIR}/generated)
    endif ()
endif ()

if (WEB)
    list(APPEND PAG_DEFINES PAG_BUILD_FOR_WEB)
    if (USE_NATIVE_PLATFORM)
        file(GLOB_RECURSE PLATFORM_FILES src/platform/web/*.*)
        list(APPEND PAG_FILES ${PLATFORM_FILES})
    endif ()
    # GPUDrawable reuses tgfx's ReadCanvasSize() from WebJSBindings.h, which tgfx keeps in its
    # internal src tree instead of the public include directory.
    list(APPEND PAG_INCLUDES ${TGFX_DIR}/src)
    # RTTI must stay off for the whole web build: tgfx's emscripten bindings are compiled
    # no-rtti and use synthetic typeinfo, so mixing RTTI libpag code into the same embind
    # registry splits type identities and breaks every JS-to-C++ call at runtime.
    list(APPEND PAG_COMPILE_OPTIONS -fno-rtti -DEMSCRIPTEN_HAS_UNBOUND_TYPE_NAMES=0)
elseif (IOS)
    # finds all required platform libraries.
    find_library(UIKit_LIBS UIKit REQUIRED)
    list(APPEND PAG_SHARED_LIBS ${UIKit_LIBS})
    find_library(Foundation_LIBS Foundation REQUIRED)
    list(APPEND PAG_SHARED_LIBS ${Foundation_LIBS})
    find_library(QuartzCore_LIBS QuartzCore REQUIRED)
    list(APPEND PAG_SHARED_LIBS ${QuartzCore_LIBS})
    find_library(CoreGraphics_LIBS CoreGraphics REQUIRED)
    list(APPEND PAG_SHARED_LIBS ${CoreGraphics_LIBS})
    find_library(CoreText_LIBS CoreText REQUIRED)
    list(APPEND PAG_SHARED_LIBS ${CoreText_LIBS})
    find_library(VideoToolbox_LIBS VideoToolbox REQUIRED)
    list(APPEND PAG_SHARED_LIBS ${VideoToolbox_LIBS})
    find_library(CoreMedia_LIBS CoreMedia REQUIRED)
    list(APPEND PAG_SHARED_LIBS ${CoreMedia_LIBS})
    find_library(ImageIO_LIBS ImageIO REQUIRED)
    list(APPEND PAG_SHARED_LIBS ${ImageIO_LIBS})
    find_library(CORE_VIDEO CoreVideo)
    list(APPEND PAG_SHARED_LIBS ${CORE_VIDEO})
    find_library(ICONV_LIBRARIES NAMES iconv libiconv libiconv-2 c)
    list(APPEND PAG_SHARED_LIBS ${ICONV_LIBRARIES})

    if (USE_NATIVE_PLATFORM)
        if (PAG_USE_OPENGL)
            find_library(OpenGLES_LIBS OpenGLES REQUIRED)
            list(APPEND PAG_SHARED_LIBS ${OpenGLES_LIBS})
            list(APPEND PAG_DEFINES GLES_SILENCE_DEPRECATION)
        elseif (PAG_USE_METAL)
            find_library(Metal_LIBS Metal REQUIRED)
            list(APPEND PAG_SHARED_LIBS ${Metal_LIBS})
        endif ()

        # The umbrella header is generated from libpag.h.in so it imports only the built backend's
        # surface category. The template itself is not a source; the generated copy must be a
        # target source as well, otherwise CMake does not copy it into the framework Headers.
        configure_file(src/platform/ios/libpag.h.in ${CMAKE_CURRENT_BINARY_DIR}/ios/libpag.h @ONLY)
        file(GLOB_RECURSE PLATFORM_FILES src/platform/ios/*.* src/platform/cocoa/*.*)
        list(FILTER PLATFORM_FILES EXCLUDE REGEX "${PAG_APPLE_EXCLUDED_BACKEND_REGEX}|\\.h\\.in$")
        list(APPEND PLATFORM_FILES ${CMAKE_CURRENT_BINARY_DIR}/ios/libpag.h)
        list(APPEND PAG_FILES ${PLATFORM_FILES})
        # The cocoa layer is compiled under manual reference counting, where the __weak zeroing
        # reference used by PAGAnimatorListenerProxy requires -fobjc-weak to be enabled explicitly.
        set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/src/platform/cocoa/private/PAGAnimatorListenerProxy.mm
                PROPERTIES COMPILE_OPTIONS "-fobjc-weak")
        file(GLOB IOS_PLATFORM_HEADERS src/platform/ios/*.h src/platform/cocoa/*.h)
        list(FILTER IOS_PLATFORM_HEADERS EXCLUDE REGEX "${PAG_APPLE_EXCLUDED_BACKEND_REGEX}")
        list(APPEND IOS_PLATFORM_HEADERS ${CMAKE_CURRENT_BINARY_DIR}/ios/libpag.h)
        list(APPEND PAG_PLATFORM_HEADERS ${IOS_PLATFORM_HEADERS})
        find_include_dirs(IOS_PLATFORM_INCLUDES
                src/platform/ios/*.h
                src/platform/ios/private/*.h
                src/platform/cocoa/*.h
                src/platform/cocoa/private/*.h)
        list(FILTER IOS_PLATFORM_INCLUDES EXCLUDE REGEX "${PAG_APPLE_EXCLUDED_BACKEND_REGEX}")
        list(APPEND PAG_INCLUDES ${IOS_PLATFORM_INCLUDES})
    endif ()
elseif (MACOS)
    # finds all required platform libraries.
    find_library(APPLICATION_SERVICES_FRAMEWORK ApplicationServices REQUIRED)
    list(APPEND PAG_SHARED_LIBS ${APPLICATION_SERVICES_FRAMEWORK})
    find_library(QUARTZ_CORE QuartzCore REQUIRED)
    list(APPEND PAG_SHARED_LIBS ${QUARTZ_CORE})
    find_library(COCOA Cocoa REQUIRED)
    list(APPEND PAG_SHARED_LIBS ${COCOA})
    find_library(FOUNDATION Foundation REQUIRED)
    list(APPEND PAG_SHARED_LIBS ${FOUNDATION})
    find_library(ICONV_LIBRARIES NAMES iconv libiconv libiconv-2 c)
    list(APPEND PAG_SHARED_LIBS ${ICONV_LIBRARIES})
    find_library(VIDEOTOOLBOX VideoToolbox)
    list(APPEND PAG_SHARED_LIBS ${VIDEOTOOLBOX})
    find_library(CORE_MEDIA CoreMedia)
    list(APPEND PAG_SHARED_LIBS ${CORE_MEDIA})

    if (USE_NATIVE_PLATFORM)
        if (PAG_USE_OPENGL)
            find_library(OpenGL_LIBS OpenGL REQUIRED)
            list(APPEND PAG_SHARED_LIBS ${OpenGL_LIBS})
            list(APPEND PAG_DEFINES GL_SILENCE_DEPRECATION)
        elseif (PAG_USE_METAL)
            find_library(Metal_LIBS Metal REQUIRED)
            list(APPEND PAG_SHARED_LIBS ${Metal_LIBS})
        endif ()

        # The umbrella header is generated from libpag.h.in so it imports only the built backend's
        # surface category. The template itself is not a source; the generated copy must be a
        # target source as well, otherwise CMake does not copy it into the framework Headers.
        configure_file(src/platform/mac/libpag.h.in ${CMAKE_CURRENT_BINARY_DIR}/mac/libpag.h @ONLY)
        file(GLOB_RECURSE PLATFORM_FILES src/platform/mac/*.* src/platform/cocoa/*.*)
        list(FILTER PLATFORM_FILES EXCLUDE REGEX "${PAG_APPLE_EXCLUDED_BACKEND_REGEX}|\\.h\\.in$")
        list(APPEND PLATFORM_FILES ${CMAKE_CURRENT_BINARY_DIR}/mac/libpag.h)
        list(APPEND PAG_FILES ${PLATFORM_FILES})
        # The cocoa layer is compiled under manual reference counting, where the __weak zeroing
        # reference used by PAGAnimatorListenerProxy requires -fobjc-weak to be enabled explicitly.
        set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/src/platform/cocoa/private/PAGAnimatorListenerProxy.mm
                PROPERTIES COMPILE_OPTIONS "-fobjc-weak")
        file(GLOB MAC_PLATFORM_HEADERS src/platform/mac/*.h src/platform/cocoa/*.h)
        list(FILTER MAC_PLATFORM_HEADERS EXCLUDE REGEX "${PAG_APPLE_EXCLUDED_BACKEND_REGEX}")
        list(APPEND MAC_PLATFORM_HEADERS ${CMAKE_CURRENT_BINARY_DIR}/mac/libpag.h)
        list(APPEND PAG_PLATFORM_HEADERS ${MAC_PLATFORM_HEADERS})
        find_include_dirs(MAC_PLATFORM_INCLUDES
                src/platform/mac/*.h
                src/platform/mac/private/*.h
                src/platform/cocoa/*.h
                src/platform/cocoa/private/*.h)
        list(FILTER MAC_PLATFORM_INCLUDES EXCLUDE REGEX "${PAG_APPLE_EXCLUDED_BACKEND_REGEX}")
        list(APPEND PAG_INCLUDES ${MAC_PLATFORM_INCLUDES})
    endif ()
elseif (ANDROID)
    find_library(LOG_LIB log)
    list(APPEND PAG_SHARED_LIBS ${LOG_LIB})
    find_library(ANDROID_LIB android)
    list(APPEND PAG_SHARED_LIBS ${ANDROID_LIB})
    find_library(JNIGRAPHICS_LIB jnigraphics)
    list(APPEND PAG_SHARED_LIBS ${JNIGRAPHICS_LIB})

    find_library(MEDIANDKLIB mediandk)
    list(APPEND PAG_SHARED_LIBS ${MEDIANDKLIB})

    if (PAG_USE_FFAVC)
        list(APPEND PAG_DEFINES PAG_USE_FFAVC)
        file(GLOB FFAVC_LIB android/libpag/libs/${ANDROID_ABI}/libffavc.so)
        list(APPEND PAG_SHARED_LIBS ${FFAVC_LIB})
        list(APPEND PAG_INCLUDES vendor/ffavc/include)
    endif ()

    # libyuv provides SIMD-accelerated I420 to RGBA conversion used by SoftwareDecoderWrapper on
    # Android to bypass glTexSubImage2D uploads. See issue #3540.
    list(APPEND PAG_STATIC_VENDORS libyuv)
    list(APPEND PAG_INCLUDES third_party/libyuv/include)

    # optimizes the output size
    set(CMAKE_SHARED_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} -Wl,--gc-sections -Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/android/libpag/export.def")
    list(APPEND PAG_COMPILE_OPTIONS -ffunction-sections -fdata-sections -Os -fno-exceptions -fno-rtti)

    if (USE_NATIVE_PLATFORM)
        find_library(GLESV2_LIB GLESv2)
        list(APPEND PAG_SHARED_LIBS ${GLESV2_LIB})
        find_library(GLESV3_LIB GLESv3)
        list(APPEND PAG_SHARED_LIBS ${GLESV3_LIB})
        find_library(EGL_LIB EGL)
        list(APPEND PAG_SHARED_LIBS ${EGL_LIB})
        file(GLOB_RECURSE PLATFORM_FILES src/platform/android/*.*)
        list(APPEND PAG_FILES ${PLATFORM_FILES})
    endif ()
elseif (WIN32)
    set(BUILD_USE_64BITS ON)
    list(APPEND PAG_DEFINES NOMINMAX _USE_MATH_DEFINES)

    if (PAG_USE_D3D12)
        find_library(D3D12_LIB d3d12)
        find_library(DXGI_LIB dxgi)
        find_library(D3DCOMPILER_LIB d3dcompiler)
        find_library(DCOMP_LIB dcomp)
        if (NOT D3D12_LIB OR NOT DXGI_LIB OR NOT D3DCOMPILER_LIB OR NOT DCOMP_LIB)
            message(FATAL_ERROR "PAG_USE_D3D12 requires the d3d12, dxgi, d3dcompiler and dcomp libraries.")
        endif ()
        list(APPEND PAG_SHARED_LIBS ${D3D12_LIB} ${DXGI_LIB} ${D3DCOMPILER_LIB} ${DCOMP_LIB})
    endif ()

    if (USE_NATIVE_PLATFORM)
        if (PAG_USE_D3D12)
            # D3D12 window rendering does not need OpenGL or ANGLE.
        elseif (PAG_USE_ANGLE)
            list(APPEND PAG_DEFINES PAG_USE_ANGLE)
            list(APPEND PAG_INCLUDES ${TGFX_DIR}/vendor/angle/include)
            file(GLOB ANGLE_LIBS ${TGFX_DIR}/vendor/angle/${PLATFORM}/${ARCH}/*${CMAKE_STATIC_LIBRARY_SUFFIX})
            list(APPEND PAG_STATIC_LIBS ${ANGLE_LIBS})
        else ()
            find_library(OPENGL_LIB opengl32)
            list(APPEND PAG_STATIC_LIBS ${OPENGL_LIB})
        endif ()

        file(GLOB_RECURSE PLATFORM_FILES src/platform/win/*.*)
        list(APPEND PAG_FILES ${PLATFORM_FILES})
    endif ()
    find_library(Bcrypt_LIB Bcrypt)
    list(APPEND PAG_SHARED_LIBS ${Bcrypt_LIB})
    find_library(Advapi32_LIB Advapi32)
    list(APPEND PAG_SHARED_LIBS ${Advapi32_LIB})
    find_library(ws2_32_LIB ws2_32)
    list(APPEND PAG_SHARED_LIBS ${ws2_32_LIB})
elseif (CMAKE_HOST_SYSTEM_NAME MATCHES "Linux")
    # finds all required platform libraries.
    find_package(Threads)
    list(APPEND PAG_SHARED_LIBS ${CMAKE_THREAD_LIBS_INIT})
    list(APPEND PAG_SHARED_LIBS dl)
    list(APPEND PAG_COMPILE_OPTIONS -fPIC -pthread)
    if (USE_NATIVE_PLATFORM)
        find_library(GLESV2_LIB GLESv2)
        list(APPEND PAG_SHARED_LIBS ${GLESV2_LIB})
        find_library(EGL_LIB EGL)
        list(APPEND PAG_SHARED_LIBS ${EGL_LIB})
        file(GLOB_RECURSE PLATFORM_FILES src/platform/linux/*.*)
        list(APPEND PAG_FILES ${PLATFORM_FILES})
    endif ()
elseif (OHOS)
    if (USE_NATIVE_PLATFORM)
        find_library(GLESV3_LIB GLESv3)
        list(APPEND PAG_SHARED_LIBS ${GLESV3_LIB})
        find_library(EGL_LIB EGL)
        list(APPEND PAG_SHARED_LIBS ${EGL_LIB})
        find_library(PIXELMAP_NDK_LIB pixelmap_ndk.z)
        find_library(IMAGE_SOURCE_NDK_LIB image_source_ndk.z)
        find_library(PIXELMAP_LIB pixelmap)
        find_library(IMAGE_SOURCE_LIB image_source)
        find_library(ACE_NDK_LIB ace_ndk.z)
        find_library(HILOG_NDK_LIB hilog_ndk.z)
        find_library(ACE_NAPI_LIB ace_napi.z)
        find_library(NATIVE_BUFFER_LIB native_buffer)
        find_library(NATIVE_WINDOW_LIB native_window)
        find_library(NATIVE_IMAGE_LIB native_image)
        find_library(NATIVE_DISPLAY_SOLOIST_LIB native_display_soloist)
        find_library(NATIVE_MEDIA_CODECBASE_LIB native_media_codecbase)
        find_library(NATIVE_MEDIA_CORE_LIB native_media_core)
        find_library(NATIVE_MEDIA_VDEC_LIB native_media_vdec)
        find_library(NATIVE_RAWFILE_Z_LIB rawfile.z)
        list(APPEND PAG_SHARED_LIBS ${PIXELMAP_NDK_LIB} ${IMAGE_SOURCE_NDK_LIB} ${PIXELMAP_LIB}
                ${IMAGE_SOURCE_LIB} ${ACE_NDK_LIB} ${HILOG_NDK_LIB} ${ACE_NAPI_LIB}
                ${NATIVE_BUFFER_LIB} ${NATIVE_WINDOW_LIB} ${NATIVE_IMAGE_LIB}
                ${NATIVE_MEDIA_CODECBASE_LIB} ${NATIVE_MEDIA_CORE_LIB} ${NATIVE_MEDIA_VDEC_LIB}
                ${NATIVE_DISPLAY_SOLOIST_LIB} ${NATIVE_RAWFILE_Z_LIB})

        file(GLOB_RECURSE PLATFORM_FILES src/platform/ohos/*.*)
        list(APPEND PAG_FILES ${PLATFORM_FILES})
        set(CMAKE_SHARED_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} -Wl,--gc-sections -Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/ohos/libpag/export.def")
    endif ()
endif ()

if (PAG_USE_SYSTEM_LZ4)
    add_definitions(-DPAG_USE_SYSTEM_LZ4)
    find_library(COMPRESSION_LIBRARIES NAMES compression)
    list(APPEND PAG_SHARED_LIBS ${COMPRESSION_LIBRARIES})
    set(CMAKE_SHARED_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} -exported_symbols_list ${CMAKE_CURRENT_SOURCE_DIR}/ios/libpag.lds")
else ()
    list(APPEND PAG_INCLUDES third_party/lz4/lib)
    file(GLOB PLATFORM_FILES third_party/lz4/lib/lz4.c)
    list(APPEND PAG_FILES ${PLATFORM_FILES})
endif ()

if (PAG_USE_C)
    if (ANDROID OR (WIN32 AND PAG_USE_ANGLE))
        file(GLOB PLATFORM_FILES src/c/ext/egl/pag_egl_globals.cpp)
        list(APPEND PAG_FILES ${PLATFORM_FILES})
    endif ()
endif ()

if (TGFX_LIB AND TGFX_INCLUDE)
    # Priority 1: Prebuilt tgfx static library and headers provided externally.
    message("TGFX_LIB: ${TGFX_LIB}")
    message("TGFX_INCLUDE: ${TGFX_INCLUDE}")
    list(APPEND PAG_INCLUDES ${TGFX_INCLUDE})
    # Use PAG_SHARED_LIBS to avoid embedding into the static libpag archive.
    list(APPEND PAG_SHARED_LIBS ${TGFX_LIB})
elseif (HAS_CUSTOM_TGFX_DIR)
    # Priority 2: Custom tgfx source directory, build via add_subdirectory.
    message("TGFX_DIR: ${TGFX_DIR}")
    list(APPEND PAG_INCLUDES ${TGFX_DIR}/include ${TGFX_DIR}/geometry_evaluation/include)
    set(TGFX_USE_OPENGL ${PAG_USE_OPENGL})
    set(TGFX_USE_METAL ${PAG_USE_METAL})
    set(TGFX_USE_VULKAN ${PAG_USE_VULKAN})
    set(TGFX_USE_D3D12 ${PAG_USE_D3D12})
    set(TGFX_USE_WEBGPU ${PAG_USE_WEBGPU})
    set(TGFX_USE_QT ${PAG_USE_QT})
    set(TGFX_USE_SWIFTSHADER ${PAG_USE_SWIFTSHADER})
    set(TGFX_USE_ANGLE ${PAG_USE_ANGLE})
    set(TGFX_USE_FREETYPE ${PAG_USE_FREETYPE})
    set(TGFX_USE_PNG_DECODE ${PAG_USE_PNG_DECODE})
    set(TGFX_USE_PNG_ENCODE ${PAG_USE_PNG_ENCODE})
    set(TGFX_USE_JPEG_DECODE ${PAG_USE_JPEG_DECODE})
    set(TGFX_USE_JPEG_ENCODE ${PAG_USE_JPEG_ENCODE})
    set(TGFX_USE_WEBP_DECODE ${PAG_USE_WEBP_DECODE})
    set(TGFX_USE_WEBP_ENCODE ${PAG_USE_WEBP_ENCODE})
    set(TGFX_USE_THREADS ${PAG_USE_THREADS})
    set(TGFX_USE_TEXT_GAMMA_CORRECTION ON)
    set(TGFX_BUILD_LAYERS ${TGFX_BUILD_LAYERS})
    set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
    add_subdirectory(${TGFX_DIR} tgfx EXCLUDE_FROM_ALL)
    list(APPEND PAG_STATIC_LIBS $<TARGET_FILE:tgfx>)
    list(APPEND PAG_DEPEND_TARGETS tgfx)
else ()
    # Priority 3: Built-in tgfx, use cache build or add_subdirectory.
    list(APPEND PAG_INCLUDES ${TGFX_DIR}/include ${TGFX_DIR}/geometry_evaluation/include)
    set(TGFX_CACHE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/tgfx/out/cache)
    if (EXISTS ${TGFX_CACHE_DIR})
        message("TGFX_CACHE_DIR: ${TGFX_CACHE_DIR}")
        list(APPEND TGFX_OPTIONS "-DTGFX_USE_OPENGL=${PAG_USE_OPENGL}")
        list(APPEND TGFX_OPTIONS "-DTGFX_USE_METAL=${PAG_USE_METAL}")
        list(APPEND TGFX_OPTIONS "-DTGFX_USE_VULKAN=${PAG_USE_VULKAN}")
        list(APPEND TGFX_OPTIONS "-DTGFX_USE_D3D12=${PAG_USE_D3D12}")
        list(APPEND TGFX_OPTIONS "-DTGFX_USE_WEBGPU=${PAG_USE_WEBGPU}")
        list(APPEND TGFX_OPTIONS "-DTGFX_USE_QT=${PAG_USE_QT}")
        list(APPEND TGFX_OPTIONS "-DTGFX_USE_SWIFTSHADER=${PAG_USE_SWIFTSHADER}")
        list(APPEND TGFX_OPTIONS "-DTGFX_USE_ANGLE=${PAG_USE_ANGLE}")
        list(APPEND TGFX_OPTIONS "-DTGFX_USE_FREETYPE=${PAG_USE_FREETYPE}")
        list(APPEND TGFX_OPTIONS "-DTGFX_USE_PNG_DECODE=${PAG_USE_PNG_DECODE}")
        list(APPEND TGFX_OPTIONS "-DTGFX_USE_PNG_ENCODE=${PAG_USE_PNG_ENCODE}")
        list(APPEND TGFX_OPTIONS "-DTGFX_USE_JPEG_DECODE=${PAG_USE_JPEG_DECODE}")
        list(APPEND TGFX_OPTIONS "-DTGFX_USE_JPEG_ENCODE=${PAG_USE_JPEG_ENCODE}")
        list(APPEND TGFX_OPTIONS "-DTGFX_USE_WEBP_DECODE=${PAG_USE_WEBP_DECODE}")
        list(APPEND TGFX_OPTIONS "-DTGFX_USE_WEBP_ENCODE=${PAG_USE_WEBP_ENCODE}")
        list(APPEND TGFX_OPTIONS "-DTGFX_USE_THREADS=${PAG_USE_THREADS}")
        list(APPEND TGFX_OPTIONS "-DTGFX_USE_TEXT_GAMMA_CORRECTION=ON")
        list(APPEND TGFX_OPTIONS "-DTGFX_BUILD_LAYERS=${TGFX_BUILD_LAYERS}")
        if (PAG_USE_QT)
            list(APPEND TGFX_OPTIONS "-DCMAKE_PREFIX_PATH=\"${CMAKE_PREFIX_PATH}\"")
        endif ()
        if (CMAKE_BUILD_TYPE MATCHES "Debug")
            list(APPEND TGFX_OPTIONS "-d")
            string(TOLOWER ${CMAKE_BUILD_TYPE} TGFX_BUILD_TYPE)
        endif ()

        set(TGFX_OUTPUT_DIR ${TGFX_CACHE_DIR}/${TGFX_BUILD_TYPE}/${PLATFORM})
        set(TGFX_OUTPUT_LIB ${TGFX_OUTPUT_DIR}/${ARCH}/tgfx${CMAKE_STATIC_LIBRARY_SUFFIX})
        set(TGFX_OUTPUT_MD5 ${TGFX_OUTPUT_DIR}/.tgfx.${ARCH}.md5)
        add_custom_target(tgfx
                COMMAND node build_tgfx ${TGFX_OPTIONS} -p ${PLATFORM} -a ${ARCH} -o ${TGFX_OUTPUT_DIR}
                WORKING_DIRECTORY ${TGFX_DIR}
                BYPRODUCTS ${TGFX_OUTPUT_LIB} ${TGFX_OUTPUT_MD5}
                VERBATIM USES_TERMINAL)
        list(APPEND PAG_STATIC_LIBS ${TGFX_OUTPUT_LIB})
        list(APPEND PAG_DEPEND_TARGETS tgfx)
    else ()
        message("TGFX_DIR: ${TGFX_DIR}")
        set(TGFX_USE_OPENGL ${PAG_USE_OPENGL})
        set(TGFX_USE_METAL ${PAG_USE_METAL})
        set(TGFX_USE_VULKAN ${PAG_USE_VULKAN})
        set(TGFX_USE_D3D12 ${PAG_USE_D3D12})
        set(TGFX_USE_WEBGPU ${PAG_USE_WEBGPU})
        set(TGFX_USE_QT ${PAG_USE_QT})
        set(TGFX_USE_SWIFTSHADER ${PAG_USE_SWIFTSHADER})
        set(TGFX_USE_ANGLE ${PAG_USE_ANGLE})
        set(TGFX_USE_FREETYPE ${PAG_USE_FREETYPE})
        set(TGFX_USE_PNG_DECODE ${PAG_USE_PNG_DECODE})
        set(TGFX_USE_PNG_ENCODE ${PAG_USE_PNG_ENCODE})
        set(TGFX_USE_JPEG_DECODE ${PAG_USE_JPEG_DECODE})
        set(TGFX_USE_JPEG_ENCODE ${PAG_USE_JPEG_ENCODE})
        set(TGFX_USE_WEBP_DECODE ${PAG_USE_WEBP_DECODE})
        set(TGFX_USE_WEBP_ENCODE ${PAG_USE_WEBP_ENCODE})
        set(TGFX_USE_THREADS ${PAG_USE_THREADS})
        set(TGFX_USE_TEXT_GAMMA_CORRECTION ON)
        set(TGFX_BUILD_LAYERS ${TGFX_BUILD_LAYERS})
        set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
        add_subdirectory(${TGFX_DIR} tgfx EXCLUDE_FROM_ALL)
        list(APPEND PAG_STATIC_LIBS $<TARGET_FILE:tgfx>)
        list(APPEND PAG_DEPEND_TARGETS tgfx)
    endif ()
endif ()

add_vendor_target(pag-vendor STATIC_VENDORS ${PAG_STATIC_VENDORS} SHARED_VENDORS ${PAG_SHARED_VENDORS})
find_vendor_libraries(pag-vendor STATIC PAG_VENDOR_STATIC_LIBRARIES SHARED PAG_VENDOR_SHARED_LIBRARIES)
list(APPEND PAG_STATIC_LIBS ${PAG_VENDOR_STATIC_LIBRARIES})
list(APPEND PAG_SHARED_LIBS ${PAG_VENDOR_SHARED_LIBRARIES})
list(APPEND PAG_DEPEND_TARGETS pag-vendor)

foreach (FILE_PATH ${PAG_FILES})
    get_filename_component(FILE_NAME "${FILE_PATH}" NAME_WE)
    if (NOT FILE_NAME)
        list(APPEND PAG_EXCLUDE_FILES ${FILE_PATH})
    endif ()
endforeach ()

if (PAG_EXCLUDE_FILES)
    list(REMOVE_ITEM PAG_FILES ${PAG_EXCLUDE_FILES})
endif ()

if (WEB)
    if (PAG_USE_WEBGPU)
        # tgfx's WebGPU backend links libtint (an ALIAS of tint_api) as a separate
        # EXCLUDE_FROM_ALL target, so the final link needs it. It must be referenced by target
        # name (not a $<TARGET_FILE:...> path): tint_api is a thin archive whose implementation
        # lives in ~50 component libraries propagated through CMake's link closure, and a file
        # path entry drops that closure, leaving the tint symbols undefined. The closure flows
        # to the consumers through target_link_libraries(pag ...) below; lib-merge cannot take
        # a target name, but tint needs no merging for the same reason.
        if (TARGET libtint)
            set(PAG_LINK_TARGETS libtint)
        else ()
            message(FATAL_ERROR
                    "PAG_USE_WEBGPU requires building tgfx from source: the libtint target "
                    "is missing, which means a prebuilt tgfx (TGFX_CACHE_DIR) is in use and "
                    "the final link would fail on tint symbols.")
        endif ()
    endif ()
    if (HasParent)
        # When used as a subdirectory, build as a static library for the parent to link.
        add_library(pag STATIC ${PAG_FILES})
        merge_libraries_into(pag ${PAG_STATIC_LIBS})
    else ()
        add_executable(pag ${PAG_FILES})
        list(APPEND PAG_LINK_OPTIONS --no-entry -lembind -sEXPORT_NAME='PAGInit' -sWASM=1
                -sALLOW_MEMORY_GROWTH=1 -sMODULARIZE=1 -sENVIRONMENT=web,worker -sEXPORT_ES6=1
                -sEXPORTED_FUNCTIONS=['_malloc','_free'])
        if (PAG_USE_WEBGPU)
            # 'WebGPU' is exported so tgfx's JS glue can resolve GPUDevice/GPUTexture handles
            # (Module.WebGPU.mgrDevice/mgrTexture) for color-space configuration and video
            # uploads. 'GL' is deliberately not exported: a WebGPU build compiles no GL code,
            # so nothing reads Module.GL at runtime.
            # Tint (Dawn's shader compiler) runs deep recursion in DependencyAnalysis when
            # parsing SPIR-V, which overflows emscripten's default 64KB stack and traps as a
            # segfault. 1MB mirrors tgfx's own web builds (tgfx/web/demo/CMakeLists.txt).
            list(APPEND PAG_LINK_OPTIONS -sUSE_WEBGPU=1 -sSTACK_SIZE=1MB
                    -sEXPORTED_RUNTIME_METHODS=['HEAPU8','WebGPU'])
            # PAG_STATIC_LIBS references tgfx via $<TARGET_FILE:tgfx>, which bypasses CMake's
            # transitive dependency propagation. tgfx's WebGPU backend links libtint as a
            # separate EXCLUDE_FROM_ALL target (tint is added by tgfx's add_subdirectory), so
            # without this line the target is never built and the final link fails on tint
            # symbols.
            if (TARGET libtint)
                list(APPEND PAG_STATIC_LIBS libtint)
            else ()
                message(FATAL_ERROR
                        "PAG_USE_WEBGPU requires building tgfx from source: the libtint target "
                        "is missing, which means a prebuilt tgfx (TGFX_CACHE_DIR) is in use and "
                        "the final link would fail on tint symbols.")
            endif ()
        else ()
            list(APPEND PAG_LINK_OPTIONS -sMAX_WEBGL_VERSION=2
                    -sEXPORTED_RUNTIME_METHODS=['GL','HEAPU8'])
        endif ()
    endif ()
    set(unsupported_emsdk_versions "4.0.11")
    foreach (unsupported_version IN LISTS unsupported_emsdk_versions)
        if (${EMSCRIPTEN_VERSION} VERSION_EQUAL ${unsupported_version})
            message(FATAL_ERROR "Emscripten version ${EMSCRIPTEN_VERSION} is not supported.")
        endif ()
    endforeach ()
    # The emsdk version policy lives in web/emsdk-versions.txt, shared with
    # web/script/setup.emsdk.js so the install pin and the configure-time check cannot drift.
    file(STRINGS ${CMAKE_CURRENT_SOURCE_DIR}/web/emsdk-versions.txt EMSDK_VERSION_ENTRIES REGEX "^[A-Z_]+=")
    foreach (entry ${EMSDK_VERSION_ENTRIES})
        string(REGEX MATCH "^([A-Z_]+)=(.*)$" _match "${entry}")
        set(EMSDK_${CMAKE_MATCH_1} "${CMAKE_MATCH_2}")
    endforeach ()
    if (PAG_USE_WEBGPU)
        # -sUSE_WEBGPU was removed in emsdk 4.0.18 in favor of --use-port=emdawnwebgpu, and
        # tgfx's WebGPU backend requires the 4.0.15 runtime (mirrors tgfx's own
        # web/cmake/check_emscripten.cmake). Pin the supported window here so the failure
        # surfaces at configure time instead of as obscure link errors.
        if (${EMSCRIPTEN_VERSION} VERSION_LESS "${EMSDK_MIN}" OR
                NOT ${EMSCRIPTEN_VERSION} VERSION_LESS "${EMSDK_MAX_EXCLUSIVE}")
            message(FATAL_ERROR
                    "PAG_USE_WEBGPU requires emsdk >= ${EMSDK_MIN} and < ${EMSDK_MAX_EXCLUSIVE}, "
                    "but the current version is ${EMSCRIPTEN_VERSION}.")
        endif ()
    endif ()
    if (CMAKE_BUILD_TYPE STREQUAL "Debug")
        list(APPEND PAG_COMPILE_OPTIONS -O0 -gsource-map)
        list(APPEND PAG_LINK_OPTIONS -O0 -gsource-map -sSAFE_HEAP=1 -Wno-limited-postlink-optimizations)
    else ()
        list(APPEND PAG_COMPILE_OPTIONS -Oz)
        list(APPEND PAG_LINK_OPTIONS -Oz)
    endif ()
    if (PAG_USE_THREADS)
        list(APPEND PAG_LINK_OPTIONS -pthread -sUSE_PTHREADS=1 -sINITIAL_MEMORY=32MB
                -sPTHREAD_POOL_SIZE=navigator.hardwareConcurrency -sEXIT_RUNTIME=0 -sINVOKE_RUN=0 -sMALLOC=dlmalloc)
        list(APPEND PAG_COMPILE_OPTIONS -fPIC -pthread -sUSE_PTHREADS=1)
    endif ()
elseif (PAG_BUILD_SHARED)
    add_library(pag SHARED ${PAG_FILES})
else ()
    add_library(pag STATIC ${PAG_FILES})
    merge_libraries_into(pag ${PAG_STATIC_LIBS})
endif ()
if (PAG_DEPEND_TARGETS)
    add_dependencies(pag ${PAG_DEPEND_TARGETS})
endif ()
target_compile_definitions(pag PUBLIC ${PAG_DEFINES})
target_compile_options(pag PUBLIC ${PAG_COMPILE_OPTIONS})
target_link_options(pag PUBLIC ${PAG_LINK_OPTIONS})
target_include_directories(pag PUBLIC include PRIVATE ${PAG_INCLUDES})
if (PAG_USE_RTTR)
    target_include_directories(pag SYSTEM PRIVATE ${RTTR_INCLUDE})
endif ()
target_link_libraries(pag ${PAG_STATIC_LIBS} ${PAG_LINK_TARGETS} ${PAG_SHARED_LIBS})
set_target_properties(pag PROPERTIES PREFIX "")
set_target_properties(pag PROPERTIES OUTPUT_NAME libpag)

if (PAG_BUILD_FRAMEWORK)
    set(PAG_IDENTIFIER "com.tencent.libpag")
    set_target_properties(pag PROPERTIES
            FRAMEWORK TRUE
            PUBLIC_HEADER "${PAG_PLATFORM_HEADERS}"
            MACOSX_FRAMEWORK_IDENTIFIER ${PAG_IDENTIFIER}
            MACOSX_FRAMEWORK_BUNDLE_VERSION ${PAG_VERSION}
            MACOSX_FRAMEWORK_SHORT_VERSION_STRING ${PAG_VERSION})
    set(CMAKE_XCODE_ATTRIBUTE_DEFINES_MODULE YES)
    if (IOS)
        set(CMAKE_XCODE_ATTRIBUTE_MODULEMAP_FILE ${CMAKE_CURRENT_SOURCE_DIR}/ios/libpag.modulemap)
        set(PAG_PRIVACY_MANIFEST ${CMAKE_CURRENT_SOURCE_DIR}/ios/PrivacyInfo.xcprivacy)
    elseif (MACOS)
        set(CMAKE_XCODE_ATTRIBUTE_MODULEMAP_FILE ${CMAKE_CURRENT_SOURCE_DIR}/mac/libpag.modulemap)
        set(PAG_PRIVACY_MANIFEST ${CMAKE_CURRENT_SOURCE_DIR}/mac/PrivacyInfo.xcprivacy)
    endif ()
    set(CMAKE_XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER ${PAG_IDENTIFIER})
    if (HasParent)
        set(CMAKE_XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER ${CMAKE_XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER} PARENT_SCOPE)
    endif ()
    foreach (header ${PAG_HEADERS})
        file(RELATIVE_PATH dir ${CMAKE_CURRENT_SOURCE_DIR}/include ${header})
        get_filename_component(dir "${dir}" DIRECTORY)
        if (dir)
            set(location "Headers/${dir}")
        else ()
            set(location "Headers")
        endif ()
        set_source_files_properties(${header} PROPERTIES MACOSX_PACKAGE_LOCATION "${location}")
    endforeach ()
    foreach (header ${PAG_PLATFORM_HEADERS})
        set_source_files_properties(${header} PROPERTIES MACOSX_PACKAGE_LOCATION "Headers")
    endforeach ()
    set_source_files_properties(${PAG_PRIVACY_MANIFEST} PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")
    target_sources(pag PRIVATE ${PAG_PRIVACY_MANIFEST})
    if (NOT CMAKE_GENERATOR MATCHES "Xcode")
        if (MACOS)
            add_custom_command(TARGET pag POST_BUILD
                    WORKING_DIRECTORY "$<TARGET_FILE_DIR:pag>/../../"
                    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:pag>/Modules"
                    COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_XCODE_ATTRIBUTE_MODULEMAP_FILE}" "$<TARGET_FILE_DIR:pag>/Modules/module.modulemap"
                    COMMAND ${CMAKE_COMMAND} -E create_symlink "Versions/Current/Modules" "Modules"
                    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:pag>/Resources"
                    COMMAND ${CMAKE_COMMAND} -E copy "${PAG_PRIVACY_MANIFEST}" "$<TARGET_FILE_DIR:pag>/Resources/PrivacyInfo.xcprivacy"
                    COMMENT "Copying modulemap and privacy manifest into framework/Versions/A/"
            )
        else ()
            add_custom_command(TARGET pag POST_BUILD
                    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:pag>/Modules"
                    COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_XCODE_ATTRIBUTE_MODULEMAP_FILE}" "$<TARGET_FILE_DIR:pag>/Modules/module.modulemap"
                    COMMAND ${CMAKE_COMMAND} -E copy "${PAG_PRIVACY_MANIFEST}" "$<TARGET_FILE_DIR:pag>/PrivacyInfo.xcprivacy"
                    COMMENT "Copying modulemap and privacy manifest into framework root"
            )
        endif ()
    endif ()
endif ()

if (PAG_BUILD_CLI)
    # Read CLI version from cli/npm/package.json
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/cli/npm/package.json" _CLI_PACKAGE_JSON)
    string(REGEX MATCH "\"version\": *\"([0-9]+\\.[0-9]+\\.[0-9]+)\"" _ "${_CLI_PACKAGE_JSON}")
    set(PAGX_CLI_VERSION "${CMAKE_MATCH_1}")
    message("PAGX_CLI_VERSION: ${PAGX_CLI_VERSION}")

    # Generate pagx_xsd.h from spec/pagx.xsd
    # The schema is embedded into a generated header at configure time. Declare the source as a
    # configure dependency so an XSD edit re-runs CMake instead of leaving 'cmake --build'
    # validating documents against a stale schema.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
                 "${CMAKE_CURRENT_SOURCE_DIR}/spec/pagx.xsd")
    # Use HEX encoding to avoid MSVC string literal length limit (C2026)
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/spec/pagx.xsd" PAGX_XSD_CONTENT HEX)
    string(LENGTH "${PAGX_XSD_CONTENT}" PAGX_XSD_HEX_LEN)
    set(PAGX_XSD_BYTES "")
    set(_POS 0)
    while (_POS LESS PAGX_XSD_HEX_LEN)
        string(SUBSTRING "${PAGX_XSD_CONTENT}" ${_POS} 2 _BYTE)
        string(APPEND PAGX_XSD_BYTES "0x${_BYTE},")
        math(EXPR _POS "${_POS} + 2")
    endwhile ()
    math(EXPR PAGX_XSD_SIZE "${PAGX_XSD_HEX_LEN} / 2")
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/generated/pagx_xsd.h"
            "// Auto-generated from spec/pagx.xsd. Do not edit manually.\n"
            "#pragma once\n"
            "#include <string>\n"
            "namespace pagx::cli {\n"
            "inline const std::string& PagxXsdContent() {\n"
            "  static const unsigned char data[] = {${PAGX_XSD_BYTES}};\n"
            "  static const std::string content(reinterpret_cast<const char*>(data), ${PAGX_XSD_SIZE});\n"
            "  return content;\n"
            "}\n"
            "}  // namespace pagx::cli\n")

    # CLI executable
    file(GLOB_RECURSE CLI_FILES src/cli/*.cpp src/cli/*.h)
    add_executable(pagx-cli ${CLI_FILES})
    add_dependencies(pagx-cli pag-vendor)
    set_target_properties(pagx-cli PROPERTIES OUTPUT_NAME pagx)
    target_include_directories(pagx-cli PRIVATE
            src/cli
            ${PAG_INCLUDES}
            ${TGFX_DIR}/third_party/json/include
            ${CMAKE_CURRENT_BINARY_DIR}/generated)
    target_compile_options(pagx-cli PRIVATE ${PAG_COMPILE_OPTIONS})
    target_compile_definitions(pagx-cli PRIVATE PAGX_CLI_VERSION="${PAGX_CLI_VERSION}")
    set(CLI_EXTRA_LIBS)
    if (LINUX)
        find_package(Fontconfig REQUIRED)
        list(APPEND CLI_EXTRA_LIBS Fontconfig::Fontconfig)
        # GCC < 9 requires explicit link to stdc++fs for std::filesystem
        if (CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 9.0)
            list(APPEND CLI_EXTRA_LIBS stdc++fs)
        endif ()
    endif ()
    target_link_libraries(pagx-cli pag ${PAG_SHARED_LIBS} ${CLI_EXTRA_LIBS})
    if (WIN32 AND MSVC)
        # The HTML importer recurses up to MAX_HTML_RECURSION_DEPTH (128); the default 1 MB Windows
        # stack is not enough for a Debug build of that path. Match the test binaries.
        target_link_options(pagx-cli PRIVATE "/STACK:8388608")
    endif ()

    # HTML browser-fidelity eval target. Not a gtest binary: it drives the
    # snapshot -> import -> render -> compare pipeline (tools/html-snapshot/eval)
    # over every corpus under resources/html/ and emits per-corpus reports.
    # Report-only (no pass/fail gate). Requires Node.js + a headless Chromium,
    # and network access for the websites/generated corpora. Build & run with:
    #   cmake --build <build-dir> --target HTMLTest
    add_custom_target(HTMLTest
            COMMAND ${CMAKE_COMMAND} -E env PAGX_BIN=$<TARGET_FILE:pagx-cli>
            bash ${CMAKE_CURRENT_SOURCE_DIR}/test/run_html_eval.sh
            DEPENDS pagx-cli
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
            USES_TERMINAL
            COMMENT "Running HTML browser-fidelity eval over resources/html corpora")

    add_custom_target(SVGBrowserGateUnitTest
            COMMAND node --test ${CMAKE_CURRENT_SOURCE_DIR}/test/svg_browser_gate.test.js
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
            USES_TERMINAL
            COMMENT "Checking independent SVG clock and pixel contracts without Chromium")

    # Browser gate evidence only; this does not change compilation, linking or dependency selection.
    set(PAGX_SVG_GATE_SOURCE_ENV)
    if (TGFX_LIB AND TGFX_INCLUDE)
        set(PAGX_SVG_GATE_SOURCE_ENV
                "SVG_GATE_TGFX_SOURCE=prebuilt"
                "SVG_GATE_TGFX_LIB=${TGFX_LIB}"
                "SVG_GATE_TGFX_INCLUDE=${TGFX_INCLUDE}")
    else ()
        set(PAGX_SVG_GATE_SOURCE_ENV
                "SVG_GATE_TGFX_SOURCE=source"
                "SVG_GATE_TGFX_DIR=${TGFX_DIR}")
    endif ()

    # Each source draw and clock is prepared independently of the tested SVG.
    # The fixed Chromium screenshot retains the 0.25 document-pixel and 1/255 channel limits.
    add_custom_target(SVGBrowserTest
            COMMAND ${CMAKE_COMMAND} -E env PAGX_BIN=$<TARGET_FILE:pagx-cli>
            ${PAGX_SVG_GATE_SOURCE_ENV}
            SVG_BROWSER_OUT=${CMAKE_CURRENT_SOURCE_DIR}/test/out/svg-browser-static
            bash ${CMAKE_CURRENT_SOURCE_DIR}/test/run_svg_browser_gate.sh
            --cases ${CMAKE_CURRENT_SOURCE_DIR}/resources/cli/svg_browser_static_cases.json
            DEPENDS pagx-cli SVGBrowserGateUnitTest
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
            VERBATIM
            USES_TERMINAL
            COMMENT "Running SVG browser-fidelity gate in fixed Chromium")

    # Every glyph is matched to its actual source outline, font, matrix, and paint.
    # Text antialiasing receives no additional device-pixel allowance.
    add_custom_target(SVGBrowserTextTest
            COMMAND ${CMAKE_COMMAND} -E env PAGX_BIN=$<TARGET_FILE:pagx-cli>
            ${PAGX_SVG_GATE_SOURCE_ENV}
            SVG_BROWSER_OUT=${CMAKE_CURRENT_SOURCE_DIR}/test/out/svg-browser-text
            bash ${CMAKE_CURRENT_SOURCE_DIR}/test/run_svg_browser_gate.sh
            --cases ${CMAKE_CURRENT_SOURCE_DIR}/resources/cli/svg_browser_text_case.json
            DEPENDS pagx-cli SVGBrowserGateUnitTest
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
            VERBATIM
            USES_TERMINAL
            COMMENT "Running the certified SVG text case in fixed Chromium")

    # Samples union actual selected root/nested clock events at integer microsecond precision.
    # Loop and PingPong include two complete periods, offsets, paused state, and key neighbours.
    add_custom_target(SVGBrowserAnimTest
            COMMAND ${CMAKE_COMMAND} -E env PAGX_BIN=$<TARGET_FILE:pagx-cli>
            ${PAGX_SVG_GATE_SOURCE_ENV}
            SVG_BROWSER_OUT=${CMAKE_CURRENT_SOURCE_DIR}/test/out/svg-browser-anim-gate
            bash ${CMAKE_CURRENT_SOURCE_DIR}/test/run_svg_browser_gate.sh
            --cases ${CMAKE_CURRENT_SOURCE_DIR}/resources/cli/svg_browser_anim_matrix_cases.json
            DEPENDS pagx-cli SVGBrowserGateUnitTest
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
            VERBATIM
            USES_TERMINAL
            COMMENT "Running the animated SVG browser-fidelity matrix in fixed Chromium")

    # Pinned assertions supplement independent per-frame source correspondence.
    # Unpinned samples retain the same strict channel and source-contour requirements.
    add_custom_target(SVGBrowserAnimCertifiedTest
            COMMAND ${CMAKE_COMMAND} -E env PAGX_BIN=$<TARGET_FILE:pagx-cli>
            ${PAGX_SVG_GATE_SOURCE_ENV}
            SVG_BROWSER_OUT=${CMAKE_CURRENT_SOURCE_DIR}/test/out/svg-browser-anim-cert
            bash ${CMAKE_CURRENT_SOURCE_DIR}/test/run_svg_browser_gate.sh
            --cases ${CMAKE_CURRENT_SOURCE_DIR}/resources/cli/svg_browser_anim_certified_cases.json
            DEPENDS pagx-cli SVGBrowserGateUnitTest
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
            VERBATIM
            USES_TERMINAL
            COMMENT "Running the certified animated SVG cases in fixed Chromium")

    # Regenerates docs/svg-policy-baseline.md from resources/**/*.pagx across the three static
    # policies. Not part of the normal test run; run when policy defaults or resources change.
    add_custom_target(SVGPolicyBaseline
            COMMAND ${CMAKE_COMMAND} -E env
            node ${CMAKE_CURRENT_SOURCE_DIR}/test/svg_policy_baseline.js
            --pagx-bin $<TARGET_FILE:pagx-cli>
            DEPENDS pagx-cli
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
            USES_TERMINAL
            COMMENT "Regenerating docs/svg-policy-baseline.md")

    # PPT visual-fidelity eval target. This is an end-to-end test rather than a
    # gtest binary: PAGX files are rendered natively, exported to PPTX, opened
    # by headless LibreOffice, rasterized, and compared against the native
    # renders. Defaults to the seeded smoke corpus; PPT_EVAL_CORPORA overrides it.
    # A matching renderer environment baseline is required. Build & run with:
    #   cmake --build <build-dir> --target PPTTest
    add_custom_target(PPTTest
            COMMAND ${CMAKE_COMMAND} -E env PAGX_BIN=$<TARGET_FILE:pagx-cli>
            PPT_EVAL_REQUIRE_BASELINE=1
            bash ${CMAKE_CURRENT_SOURCE_DIR}/test/run_ppt_eval.sh
            DEPENDS pagx-cli
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
            USES_TERMINAL
            COMMENT "Running PPT visual-fidelity eval over PAGX corpora")
endif ()

if (PAG_BUILD_TESTS)

    # Match tgfx's baseline cache naming. Version metadata and screenshot outputs remain shared,
    # while each backend keeps its own MD5 cache and HEAD under .cache/{backend}.
    if (PAG_USE_METAL)
        set(PAG_BACKEND_NAME "metal")
        set(TEST_TARGET_SUFFIX "Metal")
    elseif (PAG_USE_D3D12)
        if (PAG_D3D12_USE_WARP)
            set(PAG_BACKEND_NAME "d3d12-warp")
        else ()
            set(PAG_BACKEND_NAME "d3d12")
        endif ()
        set(TEST_TARGET_SUFFIX "D3D12")
    elseif (PAG_USE_OPENGL)
        if (PAG_USE_SWIFTSHADER)
            set(PAG_BACKEND_NAME "opengl-swiftshader")
        else ()
            set(PAG_BACKEND_NAME "opengl")
        endif ()
        set(TEST_TARGET_SUFFIX "OpenGL")
    else ()
        message(FATAL_ERROR "libpag tests only support OpenGL, Metal and D3D12 backends.")
    endif ()
    message(STATUS "PAG_BACKEND_NAME: ${PAG_BACKEND_NAME}")

    set(BASELINE_CACHE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/test/baseline/.cache/${PAG_BACKEND_NAME})
    file(MAKE_DIRECTORY ${BASELINE_CACHE_DIR})
    execute_process(COMMAND git rev-parse --short HEAD OUTPUT_VARIABLE HEAD_COMMIT
            OUTPUT_STRIP_TRAILING_WHITESPACE)
    file(WRITE ${BASELINE_CACHE_DIR}/HEAD "${HEAD_COMMIT}")
    if (NOT PAG_SKIP_BASELINE_CHECK)
        set(CacheVersionFile ${BASELINE_CACHE_DIR}/version.json)
        if (EXISTS ${CacheVersionFile})
            execute_process(COMMAND git diff -G. --name-only origin/main:test/baseline/version.json ${CacheVersionFile} OUTPUT_VARIABLE HAS_DIFF)
        else ()
            set(HAS_DIFF ON)
        endif ()
        if (HAS_DIFF)
            string(REPLACE "-" "_" BACKEND_ARG_NAME "${PAG_BACKEND_NAME}")
            string(TOUPPER "${BACKEND_ARG_NAME}" BACKEND_ARG_NAME)
            if (WIN32)
                if (PAG_USE_D3D12)
                    set(BASELINE_UPDATE_COMMAND "update_baseline.bat --no-checkout USE_${BACKEND_ARG_NAME}")
                else ()
                    set(BASELINE_UPDATE_COMMAND "update_baseline.bat USE_${BACKEND_ARG_NAME}")
                endif ()
            else ()
                set(BASELINE_UPDATE_COMMAND "./update_baseline.sh USE_${BACKEND_ARG_NAME}")
            endif ()
            message(WARNING "The local md5 cache for '${PAG_BACKEND_NAME}' is out of date! Please run '${BASELINE_UPDATE_COMMAND}' to regenerate the cache.")
        endif ()
    endif ()

    file(GLOB_RECURSE SRC_FILES test/src/*.*)
    list(FILTER SRC_FILES EXCLUDE REGEX "/AtlasTestSupport\\.cpp$")
    if (NOT PAG_USE_METAL AND NOT PAG_USE_D3D12)
        list(FILTER SRC_FILES EXCLUDE REGEX "PAGAtlasTest\\.cpp$")
    endif ()
    if (NOT PAG_USE_D3D12)
        list(FILTER SRC_FILES EXCLUDE REGEX "PAGD3D12(Device|Surface)Test\\.cpp$")
    endif ()
    if (NOT APPLE OR NOT USE_NATIVE_PLATFORM)
        # VTDecodeContextPoolTest links the VideoToolbox decode-context pool, which only the native
        # Apple platforms compile; the swiftshader/non-native builds omit src/platform/cocoa.
        list(FILTER SRC_FILES EXCLUDE REGEX
                "PAG(Metal(Surface|Texture)|CocoaSurface(Header)?)Test\\.mm$|VTDecodeContextPoolTest\\.cpp$")
    else ()
        set_source_files_properties(test/src/PAGCocoaSurfaceTest.mm test/src/PAGCocoaSurfaceHeaderTest.mm
                PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
        if (NOT PAG_USE_METAL)
            list(FILTER SRC_FILES EXCLUDE REGEX "PAGMetal(Surface|Texture)Test\\.mm$")
        endif ()
    endif ()
    file(GLOB_RECURSE CLI_TEST_FILES src/cli/*.cpp src/cli/*.h)
    list(FILTER CLI_TEST_FILES EXCLUDE REGEX "main\\.cpp$")
    # Build minizip's reader into test binaries only, so archive-producing tests
    # validate the central directory, entry data, and CRCs by actually extracting.
    list(APPEND PAG_TEST_FILES ${SRC_FILES} ${CLI_TEST_FILES} ${MINIZIP_DIR}/unzip.c)
    # woff2 decoder + brotli dec are compiled into the pag library for WOFF2 import in
    # SVGImporter, so test binaries link them through pag instead of adding duplicate copies.
    if (PAG_BUILD_PAGX)
        # Selection resolution is host policy, but it is testable without emscripten. Link the
        # production resolver into tests so the climb-to-reference-layer behavior cannot regress.
        list(APPEND PAG_TEST_FILES playground/pagx-viewer/src/cpp/PAGXSelectionResolver.cpp
                playground/pagx-viewer/src/cpp/PAGXPlaybackClock.cpp)
        include(pagx/imagecorrection/ImageCorrectionSources.cmake)
        list(APPEND PAG_TEST_FILES ${PAGX_IMAGE_CORRECTION_SOURCES})
    endif ()
    list(APPEND PAG_TEST_LIBS pag ${PAG_SHARED_LIBS})
    set(GOOGLE_TEST_DIR ${TGFX_DIR}/third_party/googletest/googletest)
    list(APPEND PAG_TEST_INCLUDES ${PAG_INCLUDES} test/src
            ${CMAKE_CURRENT_SOURCE_DIR}/pagx
            ${GOOGLE_TEST_DIR} ${GOOGLE_TEST_DIR}/include
            ${TGFX_DIR}/third_party/json/include
            ${CMAKE_CURRENT_BINARY_DIR}/generated)

    set_source_files_properties(test/src/WindowSubmissionTest.cpp PROPERTIES
            INCLUDE_DIRECTORIES "${TGFX_DIR}/src;${TGFX_DIR}/third_party/concurrentqueue")
    add_vendor_target(test-vendor STATIC_VENDORS googletest CONFIG_DIR ${TGFX_DIR})
    find_vendor_libraries(test-vendor STATIC TEST_VENDOR_STATIC_LIBRARIES)
    list(APPEND PAG_TEST_LIBS ${TEST_VENDOR_STATIC_LIBRARIES})

    # Baseline MD5 uses tgfx's private portable implementation, which is not part of tgfx's
    # public include directory. Keep the private include scoped to the files that need it.
    set_source_files_properties(test/src/utils/Baseline.cpp PROPERTIES
            INCLUDE_DIRECTORIES "${TGFX_DIR}/src")

    file(GLOB FFAVC_LIB vendor/ffavc/${PLATFORM}/${ARCH}/*${CMAKE_SHARED_LIBRARY_SUFFIX})
    list(APPEND PAG_TEST_LIBS ${FFAVC_LIB})
    list(APPEND PAG_TEST_INCLUDES vendor/ffavc/include)

    list(APPEND PAG_TEST_COMPILE_OPTIONS ${PAG_COMPILE_OPTIONS})
    if (MSVC)
        list(APPEND PAG_TEST_COMPILE_OPTIONS /bigobj)
    endif ()
    if (MSVC AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        # clang-cl ignores the GNU flag unless it is forwarded to the clang driver.
        list(APPEND PAG_TEST_COMPILE_OPTIONS /clang:-fno-access-control)
        list(APPEND PAG_TEST_DEFINES PAG_TEST_ACCESS_PRIVATE)
    elseif (MSVC)
        # MSVC cannot disable access control. Tests that inspect private members are compiled
        # out through PAG_TEST_PRIVATE / PAG_PRIVATE_ACCESS, matching tgfx's test setup.
        message(STATUS "MSVC cannot disable access control; private-access tests are disabled.")
    else ()
        list(APPEND PAG_TEST_COMPILE_OPTIONS -fno-access-control)
        list(APPEND PAG_TEST_DEFINES PAG_TEST_ACCESS_PRIVATE)
    endif ()
    GetPAGTestToolchain(PAG_TEST_TOOLCHAIN)
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/baseline-toolchain-$<CONFIG>.txt"
            CONTENT "${PAG_TEST_TOOLCHAIN}\n")
    set_property(SOURCE test/src/utils/Baseline.cpp test/src/BaselineRegistrationTest.cpp
            APPEND PROPERTY COMPILE_DEFINITIONS
            "PAG_BASELINE_TOOLCHAIN=\"${PAG_TEST_TOOLCHAIN}\"")
    list(APPEND PAG_TEST_DEFINES ${PAG_DEFINES} PAG_BACKEND_NAME="${PAG_BACKEND_NAME}")
    if (FFAVC_LIB)
        list(APPEND PAG_TEST_DEFINES PAG_HAS_EXTERNAL_FFAVC)
    endif ()

    foreach (FILE_PATH ${PAG_TEST_FILES})
        get_filename_component(FILE_NAME "${FILE_PATH}" NAME_WE)
        if (NOT FILE_NAME)
            list(APPEND PAG_TEST_EXCLUDE_FILES ${FILE_PATH})
        endif ()
    endforeach ()

    if (PAG_TEST_EXCLUDE_FILES)
        list(REMOVE_ITEM PAG_TEST_FILES ${PAG_TEST_EXCLUDE_FILES})
    endif ()

    list(APPEND PAG_BASELINE_DEFINES ${PAG_TEST_DEFINES} UPDATE_BASELINE)
    if (NOT PAG_SKIP_GENERATE_BASELINE_IMAGES)
        list(APPEND PAG_BASELINE_DEFINES GENERATE_BASELINE_IMAGES)
    endif ()
    # used to update the local md5 data for baseline testing and generate baseline images to the
    # out/ directory. each image has a "_base" suffix.
    add_executable(UpdateBaseline_${TEST_TARGET_SUFFIX} ${PAG_TEST_FILES})
    add_dependencies(UpdateBaseline_${TEST_TARGET_SUFFIX} test-vendor)
    target_include_directories(UpdateBaseline_${TEST_TARGET_SUFFIX} PUBLIC ${PAG_TEST_INCLUDES})
    target_compile_definitions(UpdateBaseline_${TEST_TARGET_SUFFIX} PUBLIC ${PAG_BASELINE_DEFINES})
    target_compile_options(UpdateBaseline_${TEST_TARGET_SUFFIX} PUBLIC ${PAG_TEST_COMPILE_OPTIONS})
    target_link_libraries(UpdateBaseline_${TEST_TARGET_SUFFIX} ${PAG_TEST_LIBS})

    add_executable(PAGUnitTest_${TEST_TARGET_SUFFIX} ${PAG_TEST_FILES})
    add_dependencies(PAGUnitTest_${TEST_TARGET_SUFFIX} test-vendor)
    target_include_directories(PAGUnitTest_${TEST_TARGET_SUFFIX} PUBLIC ${PAG_TEST_INCLUDES})
    target_compile_definitions(PAGUnitTest_${TEST_TARGET_SUFFIX} PUBLIC ${PAG_TEST_DEFINES} SKIP_FRAME_COMPARE)
    target_compile_options(PAGUnitTest_${TEST_TARGET_SUFFIX} PUBLIC ${PAG_TEST_COMPILE_OPTIONS})
    target_link_libraries(PAGUnitTest_${TEST_TARGET_SUFFIX} ${PAG_TEST_LIBS})

    add_executable(PAGFullTest_${TEST_TARGET_SUFFIX} ${PAG_TEST_FILES})
    add_dependencies(PAGFullTest_${TEST_TARGET_SUFFIX} test-vendor)
    target_include_directories(PAGFullTest_${TEST_TARGET_SUFFIX} PUBLIC ${PAG_TEST_INCLUDES})
    target_compile_definitions(PAGFullTest_${TEST_TARGET_SUFFIX} PUBLIC ${PAG_TEST_DEFINES})
    target_compile_options(PAGFullTest_${TEST_TARGET_SUFFIX} PUBLIC ${PAG_TEST_COMPILE_OPTIONS})
    target_link_libraries(PAGFullTest_${TEST_TARGET_SUFFIX} ${PAG_TEST_LIBS})

    # Windows gives the main thread a 1 MB stack by default, while macOS and Linux test processes
    # get 8 MB. The HTML importer intentionally recurses up to MAX_HTML_RECURSION_DEPTH (128) and a
    # Debug frame in that path costs about 9 KB, so the limit is reached only after the default
    # stack is exhausted. Raise the test stack instead of lowering the importer limit, which would
    # change the imported output on every platform. The shipped pagx-cli gets the same reserve
    # above; host applications must provide their own stack budget.
    if (WIN32 AND MSVC)
        foreach (TEST_STACK_TARGET UpdateBaseline_${TEST_TARGET_SUFFIX}
                PAGUnitTest_${TEST_TARGET_SUFFIX} PAGFullTest_${TEST_TARGET_SUFFIX})
            target_link_options(${TEST_STACK_TARGET} PRIVATE "/STACK:8388608")
        endforeach ()
    endif ()

    # Compile the public C API headers with a real C compiler in every test build. When the C API
    # is enabled, also link the D3D12 entry points so their ABI cannot regress silently.
    add_library(pag-c-api-check OBJECT test/c/CApiCheck.c)
    target_include_directories(pag-c-api-check PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    if (PAG_USE_C)
        target_compile_definitions(pag-c-api-check PRIVATE PAG_C_API_LINK_CHECK)
    endif ()
    foreach (C_API_TEST_TARGET UpdateBaseline_${TEST_TARGET_SUFFIX}
            PAGUnitTest_${TEST_TARGET_SUFFIX} PAGFullTest_${TEST_TARGET_SUFFIX})
        target_sources(${C_API_TEST_TARGET} PRIVATE $<TARGET_OBJECTS:pag-c-api-check>)
    endforeach ()

    if (PAG_USE_METAL OR PAG_USE_D3D12)
        # Only this object target sees tgfx's private atlas headers. Revalidate it on tgfx upgrades;
        # replace this private API when tgfx provides a supported test-reset hook.
        add_library(pag-atlas-test-support OBJECT test/src/utils/AtlasTestSupport.cpp)
        add_dependencies(pag-atlas-test-support ${PAG_DEPEND_TARGETS})
        target_include_directories(pag-atlas-test-support PRIVATE ${PAG_INCLUDES}
                ${TGFX_DIR}/src ${TGFX_DIR}/third_party/concurrentqueue)
        target_compile_definitions(pag-atlas-test-support PRIVATE ${PAG_TEST_DEFINES})
        target_compile_options(pag-atlas-test-support PRIVATE ${PAG_TEST_COMPILE_OPTIONS})
        foreach (ATLAS_TEST_TARGET UpdateBaseline_${TEST_TARGET_SUFFIX}
                PAGUnitTest_${TEST_TARGET_SUFFIX} PAGFullTest_${TEST_TARGET_SUFFIX})
            target_sources(${ATLAS_TEST_TARGET} PRIVATE $<TARGET_OBJECTS:pag-atlas-test-support>)
            add_dependencies(${ATLAS_TEST_TARGET} pag-atlas-test-support)
        endforeach ()
    endif ()

    if (MACOS AND USE_NATIVE_PLATFORM AND NOT CMAKE_CROSSCOMPILING)
        # Link the archive directly so this pure Objective-C consumer inherits no TGFX_USE_* macros
        # and cannot pull backend objects through direct references to private implementation symbols.
        add_executable(PAGCocoaStaticLinkTest test/cocoa/StaticLinkTest.m)
        add_dependencies(PAGCocoaStaticLinkTest pag)
        target_include_directories(PAGCocoaStaticLinkTest PRIVATE ${PAG_INCLUDES} include)
        target_compile_options(PAGCocoaStaticLinkTest PRIVATE -fobjc-arc)
        target_link_options(PAGCocoaStaticLinkTest PRIVATE -dead_strip)
        target_link_libraries(PAGCocoaStaticLinkTest "$<TARGET_FILE:pag>" ${PAG_SHARED_LIBS})
        set_target_properties(PAGCocoaStaticLinkTest PROPERTIES LINKER_LANGUAGE CXX)
        add_custom_target(PAGCocoaStaticLinkCheck
                COMMAND "$<TARGET_FILE:PAGCocoaStaticLinkTest>"
                DEPENDS PAGCocoaStaticLinkTest
                COMMENT "Running Cocoa static link regression"
                VERBATIM)
        add_dependencies(PAGFullTest_${TEST_TARGET_SUFFIX} PAGCocoaStaticLinkCheck)
    endif ()

endif ()
