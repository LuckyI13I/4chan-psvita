# Packs the VPK at build time.
#
# The build number only exists while building (scripts/bump_build.cmake writes
# it after regenerating build_info.h), so param.sfo and the output file name are
# produced here instead of at configure time. The number ends up in both:
#   - a BUILD field in param.sfo,
#   - the VPK name, e.g. chan4vita_v1.00_b7.vpk.

if(NOT DEFINED BUILD_NUMBER_FILE OR NOT DEFINED OUTPUT_DIR OR NOT DEFINED EBOOT_FILE)
    message(FATAL_ERROR "package_vpk.cmake needs BUILD_NUMBER_FILE, OUTPUT_DIR and EBOOT_FILE")
endif()

file(READ "${BUILD_NUMBER_FILE}" build_number)
string(STRIP "${build_number}" build_number)
if(NOT build_number MATCHES "^[0-9]+$")
    message(FATAL_ERROR "Invalid build number '${build_number}' in ${BUILD_NUMBER_FILE}")
endif()

set(sfo "${OUTPUT_DIR}/${APP_NAME}_param.sfo")
set(vpk "${OUTPUT_DIR}/${APP_NAME}_v${APP_VERSION_LABEL}_b${build_number}.vpk")

# VITA_VPK_FILES holds FILE <src> <dest> triples; vita-pack-vpk wants -a src=dest.
set(pack_args)
set(_files ${VITA_VPK_FILES})
list(LENGTH _files _file_count)
math(EXPR _file_remainder "${_file_count} % 3")
if(NOT _file_remainder EQUAL 0)
    message(FATAL_ERROR "VITA_VPK_FILES is not a list of FILE src dest triples")
endif()
while(_files)
    list(GET _files 0 _keyword)
    list(GET _files 1 _src)
    list(GET _files 2 _dest)
    list(REMOVE_AT _files 0 1 2)
    if(NOT _keyword STREQUAL "FILE")
        message(FATAL_ERROR "Unexpected VITA_VPK_FILES keyword '${_keyword}'")
    endif()
    list(APPEND pack_args -a "${_src}=${_dest}")
endwhile()

execute_process(
    COMMAND "${VITA_MKSFOEX}"
        -s "APP_VER=${APP_VERSION}"
        -s "TITLE_ID=${APP_TITLEID}"
        -s "BUILD=${build_number}"
        "${APP_TITLE}" "${sfo}"
    RESULT_VARIABLE mksfo_result
    OUTPUT_VARIABLE mksfo_output
    ERROR_VARIABLE mksfo_output
)
if(NOT mksfo_result EQUAL 0)
    message(FATAL_ERROR "vita-mksfoex failed (${mksfo_result}): ${mksfo_output}")
endif()

execute_process(
    COMMAND "${VITA_PACK_VPK}" -s "${sfo}" -b "${EBOOT_FILE}" ${pack_args} "${vpk}"
    RESULT_VARIABLE pack_result
    OUTPUT_VARIABLE pack_output
    ERROR_VARIABLE pack_output
)
if(NOT pack_result EQUAL 0)
    message(FATAL_ERROR "vita-pack-vpk failed (${pack_result}): ${pack_output}")
endif()

# Keep the newest package next to the sources too: the numbered file plus a
# stable chan4vita.vpk copy for installers that expect the old name.
if(DEFINED SOURCE_ROOT)
    file(COPY "${vpk}" DESTINATION "${SOURCE_ROOT}")
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -E copy "${vpk}" "${SOURCE_ROOT}/${APP_NAME}.vpk"
        RESULT_VARIABLE copy_result
        ERROR_VARIABLE copy_output
    )
    if(NOT copy_result EQUAL 0)
        message(FATAL_ERROR "Could not copy the VPK to ${SOURCE_ROOT}: ${copy_output}")
    endif()
endif()

message(STATUS "Packed ${vpk} (build ${build_number})")
