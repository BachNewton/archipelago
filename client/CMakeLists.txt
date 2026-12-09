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
std::string_view studio() { return "@ARCHIPELAGO_BUILD_STUDIO@"; }
std::string_view version() { return "@ARCHIPELAGO_BUILD_VERSION@"; }
std::string_view updates() { return "@ARCHIPELAGO_BUILD_UPDATES@"; }
std::string_view cargo() { return "@ARCHIPELAGO_BUILD_CARGO@"; }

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
  src/updates.cpp
  "${CMAKE_CURRENT_BINARY_DIR}/generated/build_contents.cpp"
)
set_target_properties(archipelago_client PROPERTIES OUTPUT_NAME "${ARCHIPELAGO_BUILD}")
target_include_directories(archipelago_client PRIVATE src)
target_link_libraries(archipelago_client PRIVATE archipelago::engine velopack::velopack)
archipelago_embed_file(archipelago_client "${ARCHIPELAGO_BUILD_WINDOW_ICON}" archipelago::build window_icon)

if(WIN32)
  # The build's icon and version, as Windows shows them for the program.
  string(REPLACE "." "," version_commas "${ARCHIPELAGO_BUILD_VERSION}")
  file(TO_CMAKE_PATH "${ARCHIPELAGO_BUILD_ICON}" icon_path)
  file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/app.rc" CONTENT [[
1 ICON "@icon_path@"
1 VERSIONINFO
FILEVERSION @version_commas@,0
PRODUCTVERSION @version_commas@,0
BEGIN
  BLOCK "StringFileInfo"
  BEGIN
    BLOCK "040904b0"
    BEGIN
      VALUE "CompanyName", "@ARCHIPELAGO_BUILD_STUDIO@"
      VALUE "FileDescription", "@ARCHIPELAGO_BUILD_NAME@"
      VALUE "ProductName", "@ARCHIPELAGO_BUILD_NAME@"
      VALUE "FileVersion", "@ARCHIPELAGO_BUILD_VERSION@"
      VALUE "ProductVersion", "@ARCHIPELAGO_BUILD_VERSION@"
      VALUE "OriginalFilename", "@ARCHIPELAGO_BUILD@.exe"
    END
  END
  BLOCK "VarFileInfo"
  BEGIN
    VALUE "Translation", 0x409, 1200
  END
END
]] @ONLY)
  target_sources(archipelago_client PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated/app.rc")
  set_property(SOURCE "${CMAKE_CURRENT_BINARY_DIR}/generated/app.rc" APPEND PROPERTY OBJECT_DEPENDS "${ARCHIPELAGO_BUILD_ICON}")

  # A released build is a windowed program: no console window opens behind it. Development
  # builds keep the console for their logs.
  if(CMAKE_BUILD_TYPE STREQUAL "Release" AND NOT ARCHIPELAGO_DEV)
    set_target_properties(archipelago_client PROPERTIES WIN32_EXECUTABLE TRUE)
    target_link_options(archipelago_client PRIVATE /ENTRY:mainCRTStartup)
    target_compile_definitions(archipelago_client PRIVATE ARCHIPELAGO_WINDOWED_PROGRAM)
  endif()
  # Velopack's library is built for the release C runtime; debug builds use the debug one.
  target_link_options(archipelago_client PRIVATE $<$<CONFIG:Debug>:/NODEFAULTLIB:LIBCMT>)
endif()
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
