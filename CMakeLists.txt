cmake_minimum_required(VERSION 3.10)

if(NOT DEFINED ENV{VITASDK} AND NOT DEFINED VITASDK)
    message(FATAL_ERROR "Set VITASDK to your VitaSDK folder (or pass -DCMAKE_TOOLCHAIN_FILE=$VITASDK/share/vita.toolchain.cmake).")
endif()

# The toolchain must be included before project() so the compilers are picked up.
if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
    if(DEFINED VITASDK)
        include("${VITASDK}/share/vita.toolchain.cmake")
    else()
        include("$ENV{VITASDK}/share/vita.toolchain.cmake")
    endif()
endif()

project(chan4vita CXX C)

# vita_create_vpk / vita_make_fself helpers (not pulled in by the toolchain).
if(DEFINED VITASDK)
    include("${VITASDK}/share/vita.cmake" REQUIRED)
else()
    include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)
endif()

# Some SDK builds ship only vita-elf-create-real.exe (the .bat wrapper points
# to an old path), but the toolchain still caches the missing .exe name.
if(NOT EXISTS "${VITA_ELF_CREATE}" AND EXISTS "${VITASDK}/bin/vita-elf-create-real.exe")
    set(VITA_ELF_CREATE "${VITASDK}/bin/vita-elf-create-real.exe" CACHE PATH "vita-elf-create" FORCE)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(APP_NAME    chan4vita)
set(APP_TITLE   "4chan")
set(APP_TITLEID "CHAN00004")
set(APP_VERSION "01.00")
set(APP_VERSION_LABEL "1.00")

list(APPEND SOURCES
    src/main.cpp
    src/net.cpp
    src/json.cpp
    src/chan_api.cpp
    src/html_parser.cpp
    src/fetch.cpp
    src/image_cache.cpp
    src/ime.cpp
    src/font.cpp
    src/ui.cpp
    src/banner.cpp
)

add_executable(${APP_NAME} ${SOURCES})
target_include_directories(${APP_NAME} PRIVATE include)

# ---- build counter -----------------------------------------------------------------
# scripts/bump_build.cmake increments build_number.txt and regenerates
# build_info.h on every build, so the binary always knows its build number.
# It is a custom target (not an OUTPUT rule) so it runs even when no source
# changed and the counter touches build_info.h before main.cpp compiles.
set(BUILD_COUNTER_FILE "${CMAKE_CURRENT_SOURCE_DIR}/build_number.txt")
set(BUILD_INFO_HEADER "${CMAKE_CURRENT_BINARY_DIR}/generated/build_info.h")
add_custom_target(${APP_NAME}_build_number
    COMMAND ${CMAKE_COMMAND}
            "-DCOUNTER_FILE=${BUILD_COUNTER_FILE}"
            "-DOUTPUT_FILE=${BUILD_INFO_HEADER}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/scripts/bump_build.cmake"
    BYPRODUCTS "${BUILD_INFO_HEADER}"
    COMMENT "Incrementing build number"
    VERBATIM
)
target_include_directories(${APP_NAME} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
add_dependencies(${APP_NAME} ${APP_NAME}_build_number)

# FreeType headers live in include/freetype2, not in the default include path.
if(DEFINED ENV{VITASDK})
    target_include_directories(${APP_NAME} PRIVATE "$ENV{VITASDK}/arm-vita-eabi/include/freetype2")
elseif(DEFINED VITASDK)
    target_include_directories(${APP_NAME} PRIVATE "${VITASDK}/arm-vita-eabi/include/freetype2")
endif()

# vita2d  : 2D drawing, PGF system font, JPEG/PNG textures
# curl    : HTTPS to a.4cdn.org / i.4cdn.org (read-only client)
# Text input uses the system IME dialog (sceImeDialog, SceIme_stub) for the
# board jump field; vita2d_common_dialog_update() draws it over the vita2d frame.
target_link_libraries(${APP_NAME}
    vita2d
    freetype
    png
    jpeg
    curl
    mbedtls
    mbedx509
    mbedcrypto
    z
    zstd
    gcc
    SceRtc_stub
    SceSysmem_stub
    SceKernelModulemgr_stub
    SceIofilemgr_stub
    SceProcessmgr_stub
    SceCommonDialog_stub
    SceIme_stub
    SceAppMgr_stub
    SceAppUtil_stub
    SceCtrl_stub
    SceTouch_stub
    SceKernelThreadMgr_stub
    SceNet_stub
    SceNetCtl_stub
    SceSsl_stub
    ScePower_stub
    SceSysmodule_stub
    SceDisplay_stub
    SceGxm_stub
    ScePgf_stub
    m
    pthread
)

target_compile_definitions(${APP_NAME} PRIVATE CURL_STATICLIB)

target_compile_options(${APP_NAME} PRIVATE
    -O2
    -ffast-math
    -fno-exceptions
    -fno-rtti
    -Wall
    -Wextra
    -Wno-unused-parameter
)

# VPK contents. Add assets/icon0.png (128x128) and assets/cacert.pem if you have
# them; both are optional so the project builds out of the box.
set(VITA_VPK_FILES)

# The Vita rejects a package without the LiveArea images. Run
# `python scripts/gen_livearea.py` once if they are missing.
set(SCE_SYS_FILES
    icon0.png
    pic0.png
    livearea/contents/bg0.png
    livearea/contents/startup.png
    livearea/contents/template.xml
)
foreach(f ${SCE_SYS_FILES})
    if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/assets/sce_sys/${f})
        list(APPEND VITA_VPK_FILES FILE ${CMAKE_CURRENT_SOURCE_DIR}/assets/sce_sys/${f} sce_sys/${f})
    endif()
endforeach()
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/assets/cacert.pem)
    list(APPEND VITA_VPK_FILES FILE ${CMAKE_CURRENT_SOURCE_DIR}/assets/cacert.pem cacert.pem)
endif()

# App icon drawn by the UI (app0:/icon.png): the clover of the single logo.
# The wordmark next to it is text, so the old baked-in logo.png is not packed.
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/assets/4chanicon1-1.png)
    list(APPEND VITA_VPK_FILES FILE ${CMAKE_CURRENT_SOURCE_DIR}/assets/4chanicon1-1.png icon.png)
endif()

# UI font: Arial, used instead of the system PGF font.
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/assets/arial.ttf)
    list(APPEND VITA_VPK_FILES FILE ${CMAKE_CURRENT_SOURCE_DIR}/assets/arial.ttf arial.ttf)
endif()
# Bold Arial for the "4chan" wordmark in the header.
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/assets/arialbd.ttf)
    list(APPEND VITA_VPK_FILES FILE ${CMAKE_CURRENT_SOURCE_DIR}/assets/arialbd.ttf arialbd.ttf)
endif()
# PlayStation face-button symbols (X O square triangle, START/SELECT, arrows).
# Used for the button icons only, never for regular text.
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/assets/PLAYB___.TTF)
    list(APPEND VITA_VPK_FILES FILE ${CMAKE_CURRENT_SOURCE_DIR}/assets/PLAYB___.TTF psbuttons.ttf)
endif()
# Background of the board-selection screen (960x544).
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/assets/BG.png)
    list(APPEND VITA_VPK_FILES FILE ${CMAKE_CURRENT_SOURCE_DIR}/assets/BG.png BG.png)
endif()

# eboot.bin must be a SELF, not the plain ELF that the linker makes.
vita_create_self(eboot.bin ${APP_NAME} UNSAFE)

# ---- VPK packaging -----------------------------------------------------------------
# The build number is only known while building, so the SFO and the numbered VPK
# name are generated by scripts/package_vpk.cmake instead of vita_create_vpk
# (which bakes param.sfo and the output name at configure time).
if(CMAKE_VERSION VERSION_LESS "3.20.0")
    set(VPK_SELF_TARGET eboot.bin)
else()
    set(VPK_SELF_TARGET eboot.bin-self)
endif()

add_custom_target(${APP_NAME}_vpk ALL
    COMMAND ${CMAKE_COMMAND}
            "-DAPP_NAME=${APP_NAME}"
            "-DAPP_TITLE=${APP_TITLE}"
            "-DAPP_TITLEID=${APP_TITLEID}"
            "-DAPP_VERSION=${APP_VERSION}"
            "-DAPP_VERSION_LABEL=${APP_VERSION_LABEL}"
            "-DBUILD_NUMBER_FILE=${BUILD_COUNTER_FILE}"
            "-DEBOOT_FILE=${CMAKE_CURRENT_BINARY_DIR}/eboot.bin"
            "-DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}"
            "-DSOURCE_ROOT=${CMAKE_CURRENT_SOURCE_DIR}"
            "-DVITA_MKSFOEX=${VITA_MKSFOEX}"
            "-DVITA_PACK_VPK=${VITA_PACK_VPK}"
            "-DVITA_VPK_FILES=${VITA_VPK_FILES}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/scripts/package_vpk.cmake"
    COMMENT "Packing VPK with build number"
    VERBATIM
)
add_dependencies(${APP_NAME}_vpk ${VPK_SELF_TARGET})
