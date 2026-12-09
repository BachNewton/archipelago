# ufbx, which reads FBX files such as Adobe Mixamo's. It isn't in vcpkg: this fetches its two
# source files at an exact release, each checked against its checksum, and builds them as
# ufbx::ufbx.
set(UFBX_VERSION 0.24.0)
set(UFBX_SHA256_ufbx.h 944ab643602fcc8aef6637b5e459831ddcb56fa102216e4c481d361793d8950e)
set(UFBX_SHA256_ufbx.c 8f56802e4b7760cf86bd8674440dc89bef0d48f21dc1bfa29d9037bd84dd7b2c)
set(ufbx_dir "${CMAKE_SOURCE_DIR}/build/downloads/ufbx-${UFBX_VERSION}")

foreach(file ufbx.h ufbx.c)
  if(NOT EXISTS "${ufbx_dir}/${file}")
    message(STATUS "Fetching ${file} ${UFBX_VERSION}")
    file(DOWNLOAD "https://raw.githubusercontent.com/ufbx/ufbx/v${UFBX_VERSION}/${file}" "${ufbx_dir}/${file}.part"
         EXPECTED_HASH SHA256=${UFBX_SHA256_${file}} STATUS status)
    list(GET status 0 code)
    if(NOT code EQUAL 0)
      message(FATAL_ERROR "Fetching ${file} failed: ${status}")
    endif()
    file(RENAME "${ufbx_dir}/${file}.part" "${ufbx_dir}/${file}")
  endif()
endforeach()

add_library(ufbx STATIC "${ufbx_dir}/ufbx.c")
target_include_directories(ufbx SYSTEM PUBLIC "${ufbx_dir}")
add_library(ufbx::ufbx ALIAS ufbx)
