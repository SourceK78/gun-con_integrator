find_package(Git REQUIRED)

set(_tinyusb_source "${CMAKE_CURRENT_LIST_DIR}/../lib/tinyusb")
set(_tinyusb_revision 86ad6e56c1700e85f1c5678607a762cfe3aa2f47)
set(_tinyusb_patch_dir "${CMAKE_CURRENT_LIST_DIR}/../../patches/tinyusb")
set(_tinyusb_patches
    "${_tinyusb_patch_dir}/ncm-windows-divisor.patch"
    "${_tinyusb_patch_dir}/dhcp-windows-compat.patch"
)

if(NOT EXISTS "${_tinyusb_source}/src/tusb.c")
    message(FATAL_ERROR "TinyUSB source is missing. Run git submodule update --init --recursive.")
endif()

if(EXISTS "${_tinyusb_source}/.git")
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" -C "${_tinyusb_source}" rev-parse HEAD
        RESULT_VARIABLE _tinyusb_result
        OUTPUT_VARIABLE _tinyusb_head
        OUTPUT_STRIP_TRAILING_WHITESPACE
    )
    if(NOT _tinyusb_result EQUAL 0 OR NOT _tinyusb_head STREQUAL _tinyusb_revision)
        message(FATAL_ERROR "TinyUSB must be at ${_tinyusb_revision}. Run git submodule update --init --recursive.")
    endif()
endif()

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_tinyusb_patches})
set(_tinyusb_inputs "${_tinyusb_revision}")
foreach(_tinyusb_patch IN LISTS _tinyusb_patches)
    file(SHA256 "${_tinyusb_patch}" _tinyusb_hash)
    string(APPEND _tinyusb_inputs ":${_tinyusb_hash}")
endforeach()
string(SHA256 _tinyusb_key "${_tinyusb_inputs}")
set(PICO_TINYUSB_PATH "${CMAKE_CURRENT_BINARY_DIR}/_deps/tinyusb")

if(EXISTS "${PICO_TINYUSB_PATH}/.prepared-key")
    file(READ "${PICO_TINYUSB_PATH}/.prepared-key" _tinyusb_prepared_key)
endif()
if(NOT _tinyusb_key STREQUAL _tinyusb_prepared_key OR NOT EXISTS "${PICO_TINYUSB_PATH}/src/tusb.c")
    file(REMOVE_RECURSE "${PICO_TINYUSB_PATH}")
    file(MAKE_DIRECTORY "${PICO_TINYUSB_PATH}")

    if(EXISTS "${_tinyusb_source}/.git")
        # Export the pinned commit so local edits to the checkout cannot affect a build.
        set(_tinyusb_tar "${PICO_TINYUSB_PATH}/source.tar")
        execute_process(
            COMMAND "${GIT_EXECUTABLE}" -C "${_tinyusb_source}" archive "--output=${_tinyusb_tar}" "${_tinyusb_revision}"
            RESULT_VARIABLE _tinyusb_result
        )
        if(NOT _tinyusb_result EQUAL 0)
            message(FATAL_ERROR "Could not export the TinyUSB submodule.")
        endif()
        execute_process(
            COMMAND "${CMAKE_COMMAND}" -E tar xf "${_tinyusb_tar}"
            WORKING_DIRECTORY "${PICO_TINYUSB_PATH}"
            RESULT_VARIABLE _tinyusb_result
        )
        if(NOT _tinyusb_result EQUAL 0)
            message(FATAL_ERROR "Could not extract the TinyUSB source.")
        endif()
        file(REMOVE "${_tinyusb_tar}")
    else()
        # Release source archives include the dependency files without Git metadata.
        file(COPY "${_tinyusb_source}/" DESTINATION "${PICO_TINYUSB_PATH}")
    endif()

    # Use the generated tree as the patch root, including when building inside a Git worktree.
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" "--git-dir=${PICO_TINYUSB_PATH}/.git"
                "--work-tree=${PICO_TINYUSB_PATH}" apply ${_tinyusb_patches}
        WORKING_DIRECTORY "${PICO_TINYUSB_PATH}"
        RESULT_VARIABLE _tinyusb_result
        ERROR_VARIABLE _tinyusb_error
    )
    if(NOT _tinyusb_result EQUAL 0)
        message(FATAL_ERROR "Could not apply the TinyUSB patches:\n${_tinyusb_error}")
    endif()
    file(WRITE "${PICO_TINYUSB_PATH}/.prepared-key" "${_tinyusb_key}")
endif()
