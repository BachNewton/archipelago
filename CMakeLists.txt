cmake_minimum_required(VERSION 3.25)

project(archipelago LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# Everything links the C++ runtime statically, so the app runs without a separate runtime install.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

set(ARCHIPELAGO_BUILD "archipelago" CACHE STRING "The build to make: the name of a file in builds/")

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
find_path(STB_INCLUDE_DIR stb_image_write.h REQUIRED)

archipelago_read_build("${ARCHIPELAGO_BUILD}")

add_subdirectory(engine)
foreach(project IN LISTS ARCHIPELAGO_BUILD_PROJECTS)
  add_subdirectory(games/${project})
endforeach()
add_subdirectory(client)

archipelago_check_dependencies()
