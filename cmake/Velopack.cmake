# Velopack, which installs the app and updates it. Its C library comes from Velopack's own
# releases (it isn't in vcpkg): this fetches that exact release, checked against its checksum,
# and defines velopack::velopack, linked statically.
set(VELOPACK_VERSION 1.2.161)
set(VELOPACK_SHA256 31de8f2cf05a47bd5328a9f98b0c41aec1582156f6075f1058b26941f7f17c20)
set(velopack_dir "${CMAKE_SOURCE_DIR}/build/downloads/velopack-${VELOPACK_VERSION}")
set(velopack_zip "${velopack_dir}/velopack_libc_${VELOPACK_VERSION}.zip")

if(NOT EXISTS "${velopack_dir}/include/Velopack.hpp")
  message(STATUS "Fetching Velopack ${VELOPACK_VERSION}")
  file(DOWNLOAD "https://github.com/velopack/velopack/releases/download/${VELOPACK_VERSION}/velopack_libc_${VELOPACK_VERSION}.zip"
       "${velopack_zip}" EXPECTED_HASH SHA256=${VELOPACK_SHA256} STATUS status)
  list(GET status 0 code)
  if(NOT code EQUAL 0)
    message(FATAL_ERROR "Fetching Velopack failed: ${status}")
  endif()
  file(ARCHIVE_EXTRACT INPUT "${velopack_zip}" DESTINATION "${velopack_dir}"
       PATTERNS "include/*" "lib-static/velopack_libc_win_x64_msvc.lib" "lib-static/velopack_libc_linux_x64_gnu.a")
  file(REMOVE "${velopack_zip}")
endif()

add_library(velopack::velopack STATIC IMPORTED)
set_target_properties(velopack::velopack PROPERTIES INTERFACE_INCLUDE_DIRECTORIES "${velopack_dir}/include")
if(WIN32)
  set_target_properties(velopack::velopack PROPERTIES
    IMPORTED_LOCATION "${velopack_dir}/lib-static/velopack_libc_win_x64_msvc.lib"
    INTERFACE_LINK_LIBRARIES "ws2_32;userenv;bcrypt;ntdll;advapi32;ole32;shell32;crypt32;secur32;ncrypt;oleaut32;propsys;runtimeobject")
else()
  set_target_properties(velopack::velopack PROPERTIES
    IMPORTED_LOCATION "${velopack_dir}/lib-static/velopack_libc_linux_x64_gnu.a"
    INTERFACE_LINK_LIBRARIES "dl;pthread;m")
endif()
