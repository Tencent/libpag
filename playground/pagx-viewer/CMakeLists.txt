cmake_minimum_required(VERSION 3.13)
project(PAGXViewer)

# Include vendor tools from libpag root (playground/pagx-viewer -> libpag root)
set(LIBPAG_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../..)
include(${LIBPAG_ROOT}/third_party/vendor_tools/vendor.cmake)

set(CMAKE_VERBOSE_MAKEFILE ON)
set(CMAKE_CXX_STANDARD 17)

if (NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Release")
endif ()

# Enable PAGX module and add the main libpag project as a subdirectory.
# PAG_USE_FREETYPE must be ON: tgfx defaults to FreeType on WEB+threads, but the main project
# forces it OFF for WEB. Playground needs FreeType for HarfBuzz text shaping.
set(PAG_BUILD_PAGX ON)
# Links the SVG importer so PAGXDocument::attachInlineImportDocuments() can mount inline <svg>
# imports as sub-documents. It defaults to OFF in the main project, and a build without it leaves
# every inline import unmounted: those layers then render as nothing, which would make the viewer
# disagree with what the engine produces elsewhere.
set(PAG_BUILD_SVG ON)
set(PAG_USE_FREETYPE ON)
set(PAG_USE_JPEG_DECODE ON)
set(PAG_USE_PNG_DECODE ON)
set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
add_subdirectory(${LIBPAG_ROOT} ${CMAKE_CURRENT_BINARY_DIR}/libpag)

# PAGX Viewer library
file(GLOB_RECURSE VIEWER_FILES src/cpp/*.cpp)
# Image color correction is renderer-side application code shared with the wechat target, which
# compiles the same sources: keep the two globs in sync.
file(GLOB PAGX_IMAGE_CORRECTION_FILES CONFIGURE_DEPENDS ${LIBPAG_ROOT}/pagx/app-support/image-correction/*.cpp)
list(APPEND VIEWER_FILES ${PAGX_IMAGE_CORRECTION_FILES})

if (DEFINED EMSCRIPTEN)
    add_executable(pagx-viewer ${VIEWER_FILES})
    list(APPEND VIEWER_COMPILE_OPTIONS -fno-rtti -DEMSCRIPTEN_HAS_UNBOUND_TYPE_NAMES=0)
    list(APPEND VIEWER_LINK_OPTIONS --no-entry -lembind -fno-rtti -DEMSCRIPTEN_HAS_UNBOUND_TYPE_NAMES=0 -sEXPORT_NAME='PAGXViewerWasm' -sWASM=1
            -sMAX_WEBGL_VERSION=2 -sEXPORTED_RUNTIME_METHODS=['GL','HEAPU8'] -sMODULARIZE=1
            -sENVIRONMENT=web,worker -sEXPORT_ES6=1)
    set(unsupported_emsdk_versions "4.0.11")
    foreach (unsupported_version IN LISTS unsupported_emsdk_versions)
        if (${EMSCRIPTEN_VERSION} VERSION_EQUAL ${unsupported_version})
            message(FATAL_ERROR "Emscripten version ${EMSCRIPTEN_VERSION} is not supported.")
        endif ()
    endforeach ()
    if (EMSCRIPTEN_PTHREADS)
        list(APPEND VIEWER_LINK_OPTIONS -sUSE_PTHREADS=1 -sINITIAL_MEMORY=32MB -sALLOW_MEMORY_GROWTH=1
                -sPTHREAD_POOL_SIZE=navigator.hardwareConcurrency
                -sEXIT_RUNTIME=0 -sINVOKE_RUN=0 -sMALLOC=dlmalloc)
        list(APPEND VIEWER_COMPILE_OPTIONS -fPIC -pthread)
        set(VIEWER_OUTPUT_DIR ${CMAKE_CURRENT_SOURCE_DIR}/wasm-mt)
    else ()
        list(APPEND VIEWER_LINK_OPTIONS -sALLOW_MEMORY_GROWTH=1)
        set(VIEWER_OUTPUT_DIR ${CMAKE_CURRENT_SOURCE_DIR}/wasm)
    endif ()
    if (CMAKE_BUILD_TYPE STREQUAL "Debug")
        list(APPEND VIEWER_COMPILE_OPTIONS -O0 -g3)
        list(APPEND VIEWER_LINK_OPTIONS -O0 -g3 -sSAFE_HEAP=1 -Wno-limited-postlink-optimizations)
    else ()
        list(APPEND VIEWER_COMPILE_OPTIONS -Oz)
        list(APPEND VIEWER_LINK_OPTIONS -Oz --emit-symbol-map)
        # vendor_tools/lib-build wipes the intermediate build dir and only copies *.js / *.wasm
        # to the arch output dir, so the emscripten-generated *.symbols would be lost. Copy it
        # out manually right after link (POST_BUILD) so subsequent cleanup can't reach it.
        # TODO(symbols): drop this workaround once vendor_tools exposes an extension point for
        # extra artifacts (or once *.symbols is added to the web copy whitelist upstream).
        add_custom_command(TARGET pagx-viewer POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E make_directory ${VIEWER_OUTPUT_DIR}
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                        $<TARGET_FILE_DIR:pagx-viewer>/pagx-viewer.js.symbols
                        ${VIEWER_OUTPUT_DIR}/pagx-viewer.wasm.symbols
                COMMENT "Copying wasm symbol map to ${VIEWER_OUTPUT_DIR}/")
    endif ()
else ()
    add_library(pagx-viewer SHARED ${VIEWER_FILES})
endif ()

target_compile_options(pagx-viewer PRIVATE ${VIEWER_COMPILE_OPTIONS})
target_link_options(pagx-viewer PRIVATE ${VIEWER_LINK_OPTIONS})
# Link the complete pag static library (dead code is eliminated by wasm-ld + Binaryen Meta-DCE).
# Also link tgfx to get its PUBLIC include directories (pag links tgfx via file path, not target).
target_link_libraries(pagx-viewer pag tgfx)
target_include_directories(pagx-viewer PRIVATE
        ${LIBPAG_ROOT}/src
        ${LIBPAG_ROOT}/src/renderer
        ${LIBPAG_ROOT}/pagx/app-support)
