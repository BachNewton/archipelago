# Helpers shared by the engine, the islands and the client.

set(ARCHIPELAGO_CMAKE_DIR "${CMAKE_CURRENT_LIST_DIR}")

# Reads builds/<build>.json: the build's name, studio, version, icons, where its updates come
# from, where islands download their big files from, and the islands it contains. Sets
# ARCHIPELAGO_BUILD_NAME, _STUDIO, _VERSION, _ICON, _WINDOW_ICON, _UPDATES, _CARGO and _ISLANDS in
# the caller's scope; icon paths come back absolute.
function(archipelago_read_build build)
  set(file "${CMAKE_SOURCE_DIR}/builds/${build}.json")
  if(NOT EXISTS "${file}")
    message(FATAL_ERROR "No build named '${build}': ${file} does not exist.")
  endif()
  set_property(DIRECTORY "${CMAKE_SOURCE_DIR}" APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${file}")
  file(READ "${file}" json)
  foreach(field name studio version icon windowIcon updates cargo)
    string(JSON value ERROR_VARIABLE missing GET "${json}" ${field})
    if(missing)
      message(FATAL_ERROR "Build '${build}' has no \"${field}\".")
    endif()
    set(${field} "${value}")
  endforeach()
  if(NOT version MATCHES "^[0-9]+[.][0-9]+[.][0-9]+$")
    message(FATAL_ERROR "Build '${build}' has version '${version}'; it must be three numbers, like 1.2.3.")
  endif()
  string(JSON count LENGTH "${json}" islands)
  if(count EQUAL 0)
    message(FATAL_ERROR "Build '${build}' lists no islands.")
  endif()
  set(islands "")
  math(EXPR last "${count} - 1")
  foreach(i RANGE ${last})
    string(JSON island GET "${json}" islands ${i})
    if(NOT EXISTS "${CMAKE_SOURCE_DIR}/islands/${island}/CMakeLists.txt")
      message(FATAL_ERROR "Build '${build}' lists '${island}', but islands/${island}/ does not exist.")
    endif()
    list(APPEND islands "${island}")
  endforeach()
  set(ARCHIPELAGO_BUILD_NAME "${name}" PARENT_SCOPE)
  set(ARCHIPELAGO_BUILD_STUDIO "${studio}" PARENT_SCOPE)
  set(ARCHIPELAGO_BUILD_VERSION "${version}" PARENT_SCOPE)
  set(ARCHIPELAGO_BUILD_ICON "${CMAKE_SOURCE_DIR}/builds/${icon}" PARENT_SCOPE)
  set(ARCHIPELAGO_BUILD_WINDOW_ICON "${CMAKE_SOURCE_DIR}/builds/${windowIcon}" PARENT_SCOPE)
  set(ARCHIPELAGO_BUILD_UPDATES "${updates}" PARENT_SCOPE)
  set(ARCHIPELAGO_BUILD_CARGO "${cargo}" PARENT_SCOPE)
  set(ARCHIPELAGO_BUILD_ISLANDS "${islands}" PARENT_SCOPE)
endfunction()

function(archipelago_warnings target)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8)
    # The C runtime's "use the _s version" advice is Windows-only; the portable functions stay.
    target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
  endif()
endfunction()

# Declares a kit: kits/<name>/ builds archipelago_kit_<name>, with its headers in its include/
# folder. A kit uses the engine, and other kits through archipelago_use_kits; never an island.
function(archipelago_add_kit name)
  set(target archipelago_kit_${name})
  add_library(${target} STATIC ${ARGN})
  target_link_libraries(${target} PUBLIC archipelago::engine)
  target_include_directories(${target} PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include" PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  archipelago_warnings(${target})
  set_property(DIRECTORY PROPERTY ARCHIPELAGO_TARGET ${target})
  set_property(GLOBAL APPEND PROPERTY ARCHIPELAGO_KIT_TARGETS ${target})
endfunction()

# Lets the island or kit this folder declares use the kits named, after its archipelago_add_island
# or archipelago_add_kit:
#
#   archipelago_use_kits(orbit_camera sky_clock)
function(archipelago_use_kits)
  get_property(target DIRECTORY PROPERTY ARCHIPELAGO_TARGET)
  if(NOT target)
    message(FATAL_ERROR "archipelago_use_kits comes after archipelago_add_island or archipelago_add_kit.")
  endif()
  foreach(kit IN LISTS ARGN)
    if(NOT EXISTS "${CMAKE_SOURCE_DIR}/kits/${kit}/CMakeLists.txt")
      message(FATAL_ERROR "${target} uses the kit '${kit}', but kits/${kit}/ does not exist.")
    endif()
    target_link_libraries(${target} PRIVATE archipelago_kit_${kit})
  endforeach()
endfunction()

# Declares an island: islands/<slug>/ builds archipelago_island_<slug>, which uses the engine and
# the kits it names with archipelago_use_kits.
# Its tuning.toml and downloads.toml, if it has them, are embedded, and its folder is known to
# development builds so the running island can watch it and find its downloads/ folder.
function(archipelago_add_island slug)
  set(target archipelago_island_${slug})
  add_library(${target} STATIC ${ARGN})
  target_link_libraries(${target} PRIVATE archipelago::engine)
  target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  archipelago_warnings(${target})
  set_property(DIRECTORY PROPERTY ARCHIPELAGO_TARGET ${target})

  set(tuning "${CMAKE_CURRENT_SOURCE_DIR}/tuning.toml")
  set(files_source "${CMAKE_CURRENT_BINARY_DIR}/generated/island_files.cpp")
  if(EXISTS "${tuning}")
    archipelago_embed_file(${target} "${tuning}" archipelago::island_files ${slug}_tuning)
    set(tuning_text "std::string_view(reinterpret_cast<const char*>(${slug}_tuning), ${slug}_tuning_size)")
    set(tuning_declaration "extern const unsigned char ${slug}_tuning[];\nextern const std::size_t ${slug}_tuning_size;\n")
  else()
    set(tuning_text "std::string_view()")
    set(tuning_declaration "")
  endif()
  set(downloads "${CMAKE_CURRENT_SOURCE_DIR}/downloads.toml")
  if(EXISTS "${downloads}")
    archipelago_embed_file(${target} "${downloads}" archipelago::island_files ${slug}_downloads)
    set(downloads_text "std::string_view(reinterpret_cast<const char*>(${slug}_downloads), ${slug}_downloads_size)")
    set(downloads_declaration "extern const unsigned char ${slug}_downloads[];\nextern const std::size_t ${slug}_downloads_size;\n")
  else()
    set(downloads_text "std::string_view()")
    set(downloads_declaration "")
  endif()
  if(ARCHIPELAGO_DEV)
    set(folder "${CMAKE_CURRENT_SOURCE_DIR}")
  else()
    set(folder "")
  endif()
  file(CONFIGURE OUTPUT "${files_source}" CONTENT [[
// Generated by archipelago_add_island.
#include <archipelago/engine/island.hpp>

#include <cstddef>
#include <string_view>

namespace archipelago::island_files {
@tuning_declaration@@downloads_declaration@
IslandFiles @slug@() { return {"@folder@", @tuning_text@, @downloads_text@}; }
}  // namespace archipelago::island_files
]] @ONLY)
  target_sources(${target} PRIVATE "${files_source}")
  set_property(GLOBAL APPEND PROPERTY ARCHIPELAGO_ISLAND_TARGETS ${target})
endfunction()

# Embeds one file in the target as NAMESPACE::SYMBOL and NAMESPACE::SYMBOL_size.
function(archipelago_embed_file target file namespace symbol)
  get_filename_component(file "${file}" ABSOLUTE)
  get_filename_component(name "${file}" NAME)
  set(embedded "${CMAKE_CURRENT_BINARY_DIR}/embedded/${symbol}.cpp")
  add_custom_command(
    OUTPUT "${embedded}"
    COMMAND "${CMAKE_COMMAND}" -DINPUT=${file} -DOUTPUT=${embedded} -DNAMESPACE=${namespace} -DSYMBOL=${symbol}
            -P "${ARCHIPELAGO_CMAKE_DIR}/EmbedFile.cmake"
    DEPENDS "${file}" "${ARCHIPELAGO_CMAKE_DIR}/EmbedFile.cmake"
    COMMENT "Embedding ${name}"
    VERBATIM)
  target_sources(${target} PRIVATE "${embedded}")
endfunction()

# Embeds files in the target. A file such as fonts/Some-Font.ttf becomes NAMESPACE::Some_Font_ttf
# and NAMESPACE::Some_Font_ttf_size.
function(archipelago_embed_files target namespace)
  foreach(file IN LISTS ARGN)
    get_filename_component(name "${file}" NAME)
    string(MAKE_C_IDENTIFIER "${name}" symbol)
    archipelago_embed_file(${target} "${file}" ${namespace} ${symbol})
  endforeach()
endfunction()

# Compiles Slang shaders to SPIR-V at build time. Released builds embed them in the target, as
# archipelago::shaders::<name> and <name>_size. Development builds keep them as files in the
# build, read at startup and reloaded when they change.
function(archipelago_add_shaders target)
  set(spirv_files "")
  foreach(source IN LISTS ARGN)
    get_filename_component(source "${source}" ABSOLUTE)
    get_filename_component(name "${source}" NAME_WE)
    get_filename_component(source_dir "${source}" DIRECTORY)
    file(GLOB includes "${source_dir}/*.slang")
    set(spirv "${CMAKE_CURRENT_BINARY_DIR}/shaders/${name}.spv")
    add_custom_command(
      OUTPUT "${spirv}"
      COMMAND "${ARCHIPELAGO_SLANGC}" "${source}" -target spirv -fvk-use-entrypoint-name -O2 -o "${spirv}"
      DEPENDS "${source}" ${includes}
      COMMENT "Compiling shader ${name}.slang"
      VERBATIM)
    list(APPEND spirv_files "${spirv}")
    if(NOT ARCHIPELAGO_DEV)
      archipelago_embed_file(${target} "${spirv}" archipelago::shaders ${name})
    endif()
  endforeach()
  if(ARCHIPELAGO_DEV)
    add_custom_target(${target}_shaders DEPENDS ${spirv_files})
    add_dependencies(${target} ${target}_shaders)
    target_compile_definitions(${target} PRIVATE ARCHIPELAGO_SHADER_BUILD_DIR="${CMAKE_CURRENT_BINARY_DIR}/shaders")
  endif()
endfunction()

# Enforces the layout's rule: the engine uses no kit and no island; kits use the engine and each
# other, never an island; islands use the engine and kits, never each other. A build that breaks
# it fails at configure time.
function(archipelago_check_dependencies)
  get_property(islands GLOBAL PROPERTY ARCHIPELAGO_ISLAND_TARGETS)
  get_property(kits GLOBAL PROPERTY ARCHIPELAGO_KIT_TARGETS)
  foreach(target archipelago_engine ${kits} ${islands})
    get_target_property(links ${target} LINK_LIBRARIES)
    if(NOT links)
      continue()
    endif()
    foreach(link IN LISTS links)
      string(REGEX REPLACE "^\\$<LINK_ONLY:(.*)>$" "\\1" link "${link}")
      if(link MATCHES "^archipelago_island_" AND NOT link STREQUAL target)
        message(FATAL_ERROR "${target} uses ${link}. Nothing uses an island.")
      endif()
      if(target STREQUAL "archipelago_engine" AND link MATCHES "^archipelago_kit_")
        message(FATAL_ERROR "The engine uses ${link}. The engine never uses a kit.")
      endif()
    endforeach()
  endforeach()

  # Source files may only include through include paths, never by climbing out of their folder.
  file(GLOB_RECURSE sources
    "${CMAKE_SOURCE_DIR}/engine/*.hpp" "${CMAKE_SOURCE_DIR}/engine/*.cpp"
    "${CMAKE_SOURCE_DIR}/kits/*.hpp" "${CMAKE_SOURCE_DIR}/kits/*.cpp"
    "${CMAKE_SOURCE_DIR}/islands/*.hpp" "${CMAKE_SOURCE_DIR}/islands/*.cpp"
    "${CMAKE_SOURCE_DIR}/client/*.hpp" "${CMAKE_SOURCE_DIR}/client/*.cpp")
  foreach(source IN LISTS sources)
    file(STRINGS "${source}" climbing REGEX "^[ \t]*#[ \t]*include[ \t]*[\"<][^\">]*\\.\\.")
    if(climbing)
      message(FATAL_ERROR "${source} includes a file by climbing out of its folder: ${climbing}")
    endif()
  endforeach()
endfunction()
