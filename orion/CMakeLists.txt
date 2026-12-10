cmake_minimum_required(VERSION 3.12)
set(CMAKE_EXPORT_COMPILE_COMMANDS on)

add_library(orion STATIC
  util/containers.h
  util/logger.h
  util/filesystem.h
  util/filesystem.cc
  util/scenes.h
  util/scenes.cc
  core/renderer.cc
  core/renderer.h
  core/render_engines/vulkan/vulkan_engine.cc
  core/render_engines/vulkan/vulkan_engine.h
  core/render_engines/vulkan/vulkan_initializers.h
  core/render_engines/vulkan/vulkan_initializers.cc
  core/render_engines/vulkan/vulkan_images.cc
  core/render_engines/vulkan/vulkan_images.h
  core/render_engines/vulkan/vulkan_descriptors.h
  core/render_engines/vulkan/vulkan_descriptors.cc
  core/render_engines/vulkan/vulkan_pipelines.h
  core/render_engines/vulkan/vulkan_pipelines.cc
  core/render_engines/vulkan/vulkan_loaders.h
  core/render_engines/vulkan/vulkan_loaders.cc
  entity/oentity.h
  entity/camera.h
  entity/camera.cc
  entity/components/transform.h
  core/asset_registry.h
  asset/primitives.h
  asset/primitives.cc
  core/renderer_types.h
  core/resource_types/static_mesh.h
  core/engine_types.h
  asset/primitives.h
  entity/camera.h
  entity/components/transform.h
  core/scripting.h
  core/scripting.cc
  entity/components/render.h
  entity/components/scene.h
  entity/components/scene.cc
)


find_package(Vulkan REQUIRED)

target_include_directories(orion PUBLIC ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/third_party)

target_compile_features(orion PUBLIC cxx_std_20)

target_compile_definitions(orion PUBLIC SDL_MAIN_HANDLED)
target_compile_definitions(orion PUBLIC GLM_FORCE_DEPTH_ZERO_TO_ONE)


target_link_libraries(orion PUBLIC vma glm vkbootstrap stb_image Vulkan::Vulkan SDL2::SDL2 fmt::fmt
  simdjson::simdjson fastgltf::fastgltf EnTT::EnTT imgui nlohmann)

target_precompile_headers(orion PUBLIC <optional> <vector> <memory> <string> <unordered_map> <glm/mat4x4.hpp> <vulkan/vulkan.h>)
