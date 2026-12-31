# Where vcpkg installs the libraries: one folder for each distinct vcpkg.json, outside the checkout,
# used by every build type and every worktree with that same list. They take gigabytes, nearly all of
# it the shader compiler, the validation layer and what those are built from. A different list needs a
# folder of its own because vcpkg removes from a folder whatever the list it's installing leaves out,
# even while another build is using it. Builds of the same list can configure at once: vcpkg locks
# the folder while it installs. Whoever changes vcpkg.json deletes the old list's folder, once no
# worktree has that list and nothing is building: vcpkg's own cache puts one back in seconds.
#
# Included before project(), which is where vcpkg installs.
file(SHA256 "${CMAKE_SOURCE_DIR}/vcpkg.json" dependencies)
string(SUBSTRING "${dependencies}" 0 12 dependencies)
file(TO_CMAKE_PATH "$ENV{HOME}" home)
if(CMAKE_HOST_WIN32)
  file(TO_CMAKE_PATH "$ENV{USERPROFILE}" home)
endif()
set(dependencies "${home}/.cache/archipelago/vcpkg/${dependencies}")

# CMake remembers where it found each library, so a build that used another folder has to forget
# those places, or it would go on using that folder's.
if(DEFINED CACHE{VCPKG_INSTALLED_DIR} AND NOT "$CACHE{VCPKG_INSTALLED_DIR}" STREQUAL dependencies)
  set(previous "$CACHE{VCPKG_INSTALLED_DIR}")
  get_cmake_property(remembered CACHE_VARIABLES)
  foreach(name IN LISTS remembered)
    string(FIND "$CACHE{${name}}" "${previous}/" found)
    if(NOT found EQUAL -1)
      unset(${name} CACHE)
    endif()
  endforeach()
endif()
set(VCPKG_INSTALLED_DIR "${dependencies}" CACHE PATH "Where vcpkg installs the libraries" FORCE)

# vcpkg clears each library's sources, compile leftovers and staged files as it finishes with it,
# which would otherwise pile up to some 20 GB in vcpkg's own folder. The logs stay, a failed
# library's included.
set(VCPKG_INSTALL_OPTIONS --clean-buildtrees-after-build --clean-packages-after-build
    CACHE STRING "Options for vcpkg's install" FORCE)
