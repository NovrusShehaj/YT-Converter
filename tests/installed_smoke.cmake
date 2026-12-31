# Validate actual installed executables from a relocated prefix. No tools,
# media download, or listener is needed: commands stop at argument/config parsing.
cmake_minimum_required(VERSION 3.16)

if(NOT DEFINED BUILD_DIR OR BUILD_DIR STREQUAL "")
    message(FATAL_ERROR "Missing -DBUILD_DIR")
endif()
get_filename_component(BUILD_DIR "${BUILD_DIR}" ABSOLUTE)
file(STRINGS "${BUILD_DIR}/generated/version.h" version_line REGEX "^#define YTCONV_VERSION ")
if(NOT version_line MATCHES "^#define YTCONV_VERSION \"([0-9]+\\.[0-9]+\\.[0-9]+)\"$")
    message(FATAL_ERROR "Could not read the generated version")
endif()
set(EXPECTED_VERSION "${CMAKE_MATCH_1}")

string(RANDOM LENGTH 16 ALPHABET 0123456789abcdef nonce)
set(scratch "${BUILD_DIR}/installed-smoke-${nonce}")
if(EXISTS "${scratch}")
    message(FATAL_ERROR "Unexpected smoke directory collision")
endif()
file(MAKE_DIRECTORY "${scratch}/unrelated working dir")
set(stage "${scratch}/stage")
set(relocated "${scratch}/relocated installation")
set(working "${scratch}/unrelated working dir")

set(install_args --install "${BUILD_DIR}" --prefix "${stage}")
if(DEFINED CONFIG AND NOT CONFIG STREQUAL "")
    list(APPEND install_args --config "${CONFIG}")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" ${install_args}
    RESULT_VARIABLE installed TIMEOUT 60)
if(NOT installed STREQUAL "0")
    message(FATAL_ERROR "Install failed: ${installed}")
endif()
file(RENAME "${stage}" "${relocated}")

function(check_binary name)
    set(binary "${relocated}/bin/${name}${EXE_SUFFIX}")
    if(NOT EXISTS "${binary}")
        message(FATAL_ERROR "Installed binary missing: ${name}")
    endif()
    foreach(option --help --version)
        execute_process(COMMAND "${binary}" "${option}"
            WORKING_DIRECTORY "${working}" RESULT_VARIABLE status
            OUTPUT_VARIABLE output ERROR_VARIABLE error TIMEOUT 10)
        string(FIND "${output}" "${EXPECTED_VERSION}" version_position)
        if(NOT status STREQUAL "0" OR version_position EQUAL -1)
            message(FATAL_ERROR "${name} ${option} failed: ${status}")
        endif()
        if(option STREQUAL "--help" AND NOT output MATCHES "Usage:")
            message(FATAL_ERROR "${name} help is missing its usage text")
        endif()
    endforeach()

    # Malformed config must be reported, not terminate via an uncaught
    # exception. --version guarantees even a validation regression cannot
    # spawn a downloader or start an HTTP listener.
    foreach(setting YTCONV_MAX_CONCURRENT YTCONV_PORT)
        execute_process(COMMAND "${CMAKE_COMMAND}" -E env "${setting}=not-an-integer"
            "${binary}" --version WORKING_DIRECTORY "${working}"
            RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error TIMEOUT 10)
        if(NOT status STREQUAL "3" OR NOT error MATCHES "${setting} must be an integer"
            OR NOT output STREQUAL "")
            message(FATAL_ERROR "${name}: invalid ${setting} did not exit cleanly (status: ${status})")
        endif()
    endforeach()
endfunction()

check_binary(yt2mp3-cli)
if(EXPECT_API)
    check_binary(yt2mp3-api)
elseif(EXISTS "${relocated}/bin/yt2mp3-api${EXE_SUFFIX}")
    message(FATAL_ERROR "CLI-only installation unexpectedly includes the API")
endif()

file(REMOVE_RECURSE "${scratch}")
message(STATUS "Relocated installed-binary smoke passed")
