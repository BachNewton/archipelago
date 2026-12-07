add_library(archipelago_engine STATIC
  src/input/input.cpp
  src/input/input_driver.cpp
  src/physics/world.cpp
  src/render/gpu.cpp
  src/render/png.cpp
  src/render/presenter.cpp
  src/render/renderer.cpp
  src/render/vma.cpp
  src/render/resources.cpp
  src/runtime/headless.cpp
  src/runtime/windowed.cpp
  src/stats/system_monitor.cpp
  src/ui/debug_menu.cpp
  src/ui/graph_element.cpp
  src/ui/stats_overlay.cpp
  src/ui/ui.cpp
  src/ui/ui_renderer.cpp
)
if(WIN32)
  target_sources(archipelago_engine PRIVATE src/stats/system_source_windows.cpp)
  target_link_libraries(archipelago_engine PRIVATE pdh)
else()
  target_sources(archipelago_engine PRIVATE src/stats/system_source_linux.cpp)
endif()
add_library(archipelago::engine ALIAS archipelago_engine)

target_include_directories(archipelago_engine
  PUBLIC include
  PRIVATE src "${STB_INCLUDE_DIR}")

target_link_libraries(archipelago_engine
  PUBLIC glm::glm
  PRIVATE SDL3::SDL3 volk::volk Vulkan::Headers GPUOpen::VulkanMemoryAllocator Jolt::Jolt RmlUi::RmlUi Threads::Threads)

target_compile_definitions(archipelago_engine
  PUBLIC GLM_FORCE_DEPTH_ZERO_TO_ONE
  PRIVATE VK_NO_PROTOTYPES)

# Where vcpkg put Vulkan's validation layer, so development runs can check rendering without the Vulkan SDK.
if(WIN32)
  set(validation_layer_dir "${VCPKG_INSTALLED_DIR}/${VCPKG_HOST_TRIPLET}/bin")
else()
  set(validation_layer_dir "${VCPKG_INSTALLED_DIR}/${VCPKG_HOST_TRIPLET}/share/vulkan/explicit_layer.d")
endif()
target_compile_definitions(archipelago_engine PRIVATE ARCHIPELAGO_VALIDATION_LAYER_DIR="${validation_layer_dir}")

archipelago_add_shaders(archipelago_engine shaders/lit.slang shaders/ui.slang)
archipelago_embed_files(archipelago_engine archipelago::fonts fonts/JetBrainsMono-Regular.ttf fonts/JetBrainsMono-Bold.ttf)
archipelago_warnings(archipelago_engine)

add_executable(archipelago_engine_tests tests/motion_smoothness.cpp)
target_include_directories(archipelago_engine_tests PRIVATE src)
target_link_libraries(archipelago_engine_tests PRIVATE archipelago::engine)
archipelago_warnings(archipelago_engine_tests)
add_test(NAME motion_smoothness COMMAND archipelago_engine_tests)
