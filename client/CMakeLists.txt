# The app: the launcher, and every island the chosen build lists. Its name, and the islands in
# it, come from the build's file in builds/.
set(declarations "")
set(entries "")
foreach(island IN LISTS ARCHIPELAGO_BUILD_ISLANDS)
  string(APPEND declarations "IslandEntry ${island}();\n")
  string(APPEND entries "      islands::${island}(),\n")
endforeach()
file(CONFIGURE
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/build_contents.cpp"
  CONTENT [[
// Generated from builds/@ARCHIPELAGO_BUILD@.json.
#include "build_contents.hpp"

namespace archipelago::islands {
@declarations@}

namespace archipelago::build {

std::string_view name() { return "@ARCHIPELAGO_BUILD_NAME@"; }

std::span<const IslandEntry> islands() {
  static const IslandEntry list[] = {
@entries@  };
  return list;
}

}  // namespace archipelago::build
]]
  @ONLY)

add_executable(archipelago_client
  src/launcher.cpp
  src/main.cpp
  "${CMAKE_CURRENT_BINARY_DIR}/generated/build_contents.cpp"
)
set_target_properties(archipelago_client PROPERTIES OUTPUT_NAME "${ARCHIPELAGO_BUILD}")
target_include_directories(archipelago_client PRIVATE src)
target_link_libraries(archipelago_client PRIVATE archipelago::engine)
foreach(island IN LISTS ARCHIPELAGO_BUILD_ISLANDS)
  target_link_libraries(archipelago_client PRIVATE archipelago_island_${island})
endforeach()
if(ARCHIPELAGO_DEV)
  # The launcher rebuilds the app before starting an island, and starts islands from the fresh build.
  target_compile_definitions(archipelago_client PRIVATE
    ARCHIPELAGO_CMAKE_COMMAND="${CMAKE_COMMAND}"
    ARCHIPELAGO_BINARY_DIR="${CMAKE_BINARY_DIR}"
    ARCHIPELAGO_BUILT_EXECUTABLE="$<TARGET_FILE:archipelago_client>")
endif()
archipelago_warnings(archipelago_client)
