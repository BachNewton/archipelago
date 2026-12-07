# The app. Its name, and the projects compiled into it, come from the chosen build.
set(declarations "")
set(entries "")
foreach(project IN LISTS ARCHIPELAGO_BUILD_PROJECTS)
  string(APPEND declarations "Project ${project}();\n")
  string(APPEND entries "      projects::${project}(),\n")
endforeach()
file(CONFIGURE
  OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/build_contents.cpp"
  CONTENT [[
// Generated from builds/@ARCHIPELAGO_BUILD@.json.
#include "build_contents.hpp"

namespace archipelago::projects {
@declarations@}

namespace archipelago::build {

std::string_view name() { return "@ARCHIPELAGO_BUILD_NAME@"; }

std::span<const Project> projects() {
  static const Project list[] = {
@entries@  };
  return list;
}

}  // namespace archipelago::build
]]
  @ONLY)

add_executable(archipelago_client
  src/main.cpp
  "${CMAKE_CURRENT_BINARY_DIR}/generated/build_contents.cpp"
)
set_target_properties(archipelago_client PROPERTIES OUTPUT_NAME "${ARCHIPELAGO_BUILD}")
target_include_directories(archipelago_client PRIVATE src)
target_link_libraries(archipelago_client PRIVATE archipelago::engine)
foreach(project IN LISTS ARCHIPELAGO_BUILD_PROJECTS)
  target_link_libraries(archipelago_client PRIVATE archipelago_game_${project})
endforeach()
archipelago_warnings(archipelago_client)
