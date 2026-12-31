cmake_minimum_required(VERSION 3.25)

include(cmake/Dependencies.cmake)
project(archipelago LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(ARCHIPELAGO_BUILD "archipelago" CACHE STRING "The build to make: the name of a file in builds/")
option(ARCHIPELAGO_DEV "Development build: the launcher rebuilds an island before starting it, and a running island reloads its shaders and tuning when they're saved" OFF)

# Everything links the C++ runtime statically, so the app runs without a separate runtime install.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

include(cmake/Archipelago.cmake)
enable_testing()

find_package(Threads REQUIRED)
find_package(SDL3 CONFIG REQUIRED)
find_package(volk CONFIG REQUIRED)
find_package(VulkanHeaders CONFIG REQUIRED)
find_package(VulkanMemoryAllocator CONFIG REQUIRED)
find_package(Jolt CONFIG REQUIRED)
find_package(glm CONFIG REQUIRED)
find_package(RmlUi CONFIG REQUIRED)
find_package(tomlplusplus CONFIG REQUIRED)
find_package(CURL CONFIG REQUIRED)
find_path(PICOSHA2_INCLUDE_DIR picosha2.h REQUIRED)
find_path(STB_INCLUDE_DIR stb_image_write.h REQUIRED)
include(cmake/Velopack.cmake)
include(cmake/Ufbx.cmake)

archipelago_read_build("${ARCHIPELAGO_BUILD}")

add_subdirectory(engine)
file(GLOB kits LIST_DIRECTORIES true RELATIVE "${CMAKE_SOURCE_DIR}/kits" "${CMAKE_SOURCE_DIR}/kits/*")
foreach(kit IN LISTS kits)
  if(EXISTS "${CMAKE_SOURCE_DIR}/kits/${kit}/CMakeLists.txt")
    add_subdirectory(kits/${kit})
  endif()
endforeach()
foreach(island IN LISTS ARCHIPELAGO_BUILD_ISLANDS)
  add_subdirectory(islands/${island})
endforeach()
add_subdirectory(client)

archipelago_check_dependencies()
