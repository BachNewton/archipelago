# Helpers shared by the engine, the games and the client.

set(ARCHIPELAGO_CMAKE_DIR "${CMAKE_CURRENT_LIST_DIR}")

# Reads builds/<build>.json: the build's display name and the projects it contains.
# Sets ARCHIPELAGO_BUILD_NAME and ARCHIPELAGO_BUILD_PROJECTS in the caller's scope.
function(archipelago_read_build build)
  set(file "${CMAKE_SOURCE_DIR}/builds/${build}.json")
  if(NOT EXISTS "${file}")
    message(FATAL_ERROR "No build named '${build}': ${file} does not exist.")
  endif()
  set_property(DIRECTORY "${CMAKE_SOURCE_DIR}" APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${file}")
  file(READ "${file}" json)
  string(JSON name GET "${json}" name)
  string(JSON count LENGTH "${json}" projects)
  if(count EQUAL 0)
    message(FATAL_ERROR "Build '${build}' lists no projects.")
  endif()
  set(projects "")
  math(EXPR last "${count} - 1")
  foreach(i RANGE ${last})
    string(JSON project GET "${json}" projects ${i})
    if(NOT EXISTS "${CMAKE_SOURCE_DIR}/games/${project}/CMakeLists.txt")
      message(FATAL_ERROR "Build '${build}' lists '${project}', but games/${project}/ does not exist.")
    endif()
    list(APPEND projects "${project}")
  endforeach()
  set(ARCHIPELAGO_BUILD_NAME "${name}" PARENT_SCOPE)
  set(ARCHIPELAGO_BUILD_PROJECTS "${projects}" PARENT_SCOPE)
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

# Declares a game: games/<slug>/ builds archipelago_game_<slug>, which may use only the engine.
function(archipelago_add_game slug)
  set(target archipelago_game_${slug})
  add_library(${target} STATIC ${ARGN})
  target_link_libraries(${target} PRIVATE archipelago::engine)
  target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  archipelago_warnings(${target})
  set_property(GLOBAL APPEND PROPERTY ARCHIPELAGO_GAME_TARGETS ${target})
endfunction()

# Embeds files in the target. A file such as fonts/Some-Font.ttf becomes NAMESPACE::Some_Font_ttf
# and NAMESPACE::Some_Font_ttf_size.
function(archipelago_embed_files target namespace)
  foreach(file IN LISTS ARGN)
    get_filename_component(file "${file}" ABSOLUTE)
    get_filename_component(name "${file}" NAME)
    string(MAKE_C_IDENTIFIER "${name}" symbol)
    set(embedded "${CMAKE_CURRENT_BINARY_DIR}/embedded/${symbol}.cpp")
    add_custom_command(
      OUTPUT "${embedded}"
      COMMAND "${CMAKE_COMMAND}" -DINPUT=${file} -DOUTPUT=${embedded} -DNAMESPACE=${namespace} -DSYMBOL=${symbol}
              -P "${ARCHIPELAGO_CMAKE_DIR}/EmbedFile.cmake"
      DEPENDS "${file}" "${ARCHIPELAGO_CMAKE_DIR}/EmbedFile.cmake"
      COMMENT "Embedding ${name}"
      VERBATIM)
    target_sources(${target} PRIVATE "${embedded}")
  endforeach()
endfunction()

# Compiles Slang shaders to SPIR-V at build time and embeds them in the target.
# A shader file <name>.slang becomes archipelago::shaders::<name> and <name>_size.
function(archipelago_add_shaders target)
  find_program(ARCHIPELAGO_SLANGC slangc
    PATHS "${VCPKG_INSTALLED_DIR}/${VCPKG_HOST_TRIPLET}/tools/shader-slang"
    NO_DEFAULT_PATH REQUIRED)
  foreach(source IN LISTS ARGN)
    get_filename_component(source "${source}" ABSOLUTE)
    get_filename_component(name "${source}" NAME_WE)
    get_filename_component(source_dir "${source}" DIRECTORY)
    file(GLOB includes "${source_dir}/*.slang")
    set(spirv "${CMAKE_CURRENT_BINARY_DIR}/shaders/${name}.spv")
    set(embedded "${CMAKE_CURRENT_BINARY_DIR}/shaders/${name}.spv.cpp")
    add_custom_command(
      OUTPUT "${spirv}"
      COMMAND "${ARCHIPELAGO_SLANGC}" "${source}" -target spirv -fvk-use-entrypoint-name -O2 -o "${spirv}"
      DEPENDS "${source}" ${includes}
      COMMENT "Compiling shader ${name}.slang"
      VERBATIM)
    add_custom_command(
      OUTPUT "${embedded}"
      COMMAND "${CMAKE_COMMAND}" -DINPUT=${spirv} -DOUTPUT=${embedded} -DNAMESPACE=archipelago::shaders -DSYMBOL=${name}
              -P "${ARCHIPELAGO_CMAKE_DIR}/EmbedFile.cmake"
      DEPENDS "${spirv}" "${ARCHIPELAGO_CMAKE_DIR}/EmbedFile.cmake"
      VERBATIM)
    target_sources(${target} PRIVATE "${embedded}")
  endforeach()
endfunction()

# Enforces the layout's rule: games depend on the engine, the engine never depends on a game,
# and games never depend on each other. A build that breaks it fails at configure time.
function(archipelago_check_dependencies)
  get_property(games GLOBAL PROPERTY ARCHIPELAGO_GAME_TARGETS)
  foreach(target archipelago_engine ${games})
    get_target_property(links ${target} LINK_LIBRARIES)
    if(NOT links)
      continue()
    endif()
    foreach(link IN LISTS links)
      string(REGEX REPLACE "^\\$<LINK_ONLY:(.*)>$" "\\1" link "${link}")
      if(link MATCHES "^archipelago_game_" AND NOT link STREQUAL target)
        message(FATAL_ERROR "${target} links ${link}. The engine never depends on a game, and games never depend on each other.")
      endif()
    endforeach()
  endforeach()

  # Source files may only include through include paths, never by climbing out of their folder.
  file(GLOB_RECURSE sources
    "${CMAKE_SOURCE_DIR}/engine/*.hpp" "${CMAKE_SOURCE_DIR}/engine/*.cpp"
    "${CMAKE_SOURCE_DIR}/games/*.hpp" "${CMAKE_SOURCE_DIR}/games/*.cpp"
    "${CMAKE_SOURCE_DIR}/client/*.hpp" "${CMAKE_SOURCE_DIR}/client/*.cpp")
  foreach(source IN LISTS sources)
    file(STRINGS "${source}" climbing REGEX "^[ \t]*#[ \t]*include[ \t]*[\"<][^\">]*\\.\\.")
    if(climbing)
      message(FATAL_ERROR "${source} includes a file by climbing out of its folder: ${climbing}")
    endif()
  endforeach()
endfunction()
