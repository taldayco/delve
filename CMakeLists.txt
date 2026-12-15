cmake_minimum_required(VERSION 3.20)
project(TopographyGen)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(CMAKE_CXX_FLAGS_RELEASE "-O3 -march=native -DNDEBUG")
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

option(DELVE_HEADLESS_ONLY "Build only headless targets (no SDL/GPU)" OFF)

if(NOT DELVE_HEADLESS_ONLY)
  find_package(SDL3 REQUIRED)
endif()

include(FetchContent)

FetchContent_Declare(flecs
    GIT_REPOSITORY https://github.com/SanderMertens/flecs
    GIT_TAG v4.0.5
)
FetchContent_Declare(json
    GIT_REPOSITORY https://github.com/nlohmann/json
    GIT_TAG v3.11.3
)
FetchContent_Declare(glm
    GIT_REPOSITORY https://github.com/g-truc/glm
    GIT_TAG 1.0.1
)

FetchContent_MakeAvailable(flecs json glm)

if(NOT DELVE_HEADLESS_ONLY)

set(IMGUI_DIR ${CMAKE_CURRENT_SOURCE_DIR}/imgui)
if(NOT EXISTS ${IMGUI_DIR}/imgui.cpp)
    message(FATAL_ERROR "imgui submodule missing — run: git submodule update --init")
endif()
add_library(imgui STATIC
    ${IMGUI_DIR}/imgui.cpp
    ${IMGUI_DIR}/imgui_draw.cpp
    ${IMGUI_DIR}/imgui_tables.cpp
    ${IMGUI_DIR}/imgui_widgets.cpp
    ${IMGUI_DIR}/backends/imgui_impl_sdl3.cpp
    ${IMGUI_DIR}/backends/imgui_impl_sdlgpu3.cpp
)
target_include_directories(imgui PUBLIC ${IMGUI_DIR} ${IMGUI_DIR}/backends)
target_link_libraries(imgui PUBLIC SDL3::SDL3)

find_program(GLSLC glslc REQUIRED)

set(SHADER_DIR ${CMAKE_CURRENT_SOURCE_DIR}/src/shaders)
set(SHADER_OUT_DIR ${CMAKE_CURRENT_BINARY_DIR}/shaders)
file(MAKE_DIRECTORY ${SHADER_OUT_DIR})

set(GRAPHICS_SHADER_SOURCES
    ${SHADER_DIR}/terrain.vert.glsl
    ${SHADER_DIR}/terrain.frag.glsl
    ${SHADER_DIR}/lava.vert.glsl
    ${SHADER_DIR}/lava.frag.glsl
    ${SHADER_DIR}/contour.vert.glsl
    ${SHADER_DIR}/contour.frag.glsl
    ${SHADER_DIR}/background.vert.glsl
    ${SHADER_DIR}/background.frag.glsl
    ${SHADER_DIR}/instanced_terrain.vert.glsl
    ${SHADER_DIR}/pbr_static.vert.glsl
    ${SHADER_DIR}/pbr_static.frag.glsl
    ${SHADER_DIR}/skinned_character.vert.glsl
    ${SHADER_DIR}/skinned_character.frag.glsl
    ${SHADER_DIR}/rc_capture_occluder.frag.glsl
    ${SHADER_DIR}/rc_capture_emissive.frag.glsl
)

set(COMPUTE_SHADER_SOURCES
    ${SHADER_DIR}/generate_clusters.comp.glsl
    ${SHADER_DIR}/light_culling.comp.glsl
    ${SHADER_DIR}/jfa_seed.comp.glsl
    ${SHADER_DIR}/jfa_step.comp.glsl
    ${SHADER_DIR}/sdf_resolve.comp.glsl
    ${SHADER_DIR}/rc_cascade.comp.glsl
    ${SHADER_DIR}/rc_resolve.comp.glsl
)

set(SHADER_INCLUDES
    ${SHADER_DIR}/coord.glsl
    ${SHADER_DIR}/lighting_common.glsl
    ${SHADER_DIR}/pbr_common.glsl
    ${SHADER_DIR}/tone.glsl
)

set(SHADER_OUTPUTS)

foreach(SHADER ${GRAPHICS_SHADER_SOURCES})
    get_filename_component(SHADER_NAME ${SHADER} NAME)
    set(SPV_FILE ${SHADER_OUT_DIR}/${SHADER_NAME}.spv)
    string(REGEX MATCH "\\.(vert|frag)\\." STAGE_MATCH ${SHADER_NAME})
    string(REGEX REPLACE "\\." "" SHADER_STAGE ${STAGE_MATCH})
    if(SHADER_STAGE STREQUAL "vert")
        set(STAGE_FLAG "-fshader-stage=vertex")
    else()
        set(STAGE_FLAG "-fshader-stage=fragment")
    endif()
    add_custom_command(
        OUTPUT ${SPV_FILE}
        COMMAND ${GLSLC} ${STAGE_FLAG} -I ${SHADER_DIR} -o ${SPV_FILE} ${SHADER}
        DEPENDS ${SHADER} ${SHADER_INCLUDES}
        COMMENT "Compiling shader ${SHADER_NAME}"
    )
    list(APPEND SHADER_OUTPUTS ${SPV_FILE})
endforeach()

foreach(SHADER ${COMPUTE_SHADER_SOURCES})
    get_filename_component(SHADER_NAME ${SHADER} NAME)
    set(SPV_FILE ${SHADER_OUT_DIR}/${SHADER_NAME}.spv)
    add_custom_command(
        OUTPUT ${SPV_FILE}
        COMMAND ${GLSLC} -fshader-stage=compute -I ${SHADER_DIR} -o ${SPV_FILE} ${SHADER}
        DEPENDS ${SHADER} ${SHADER_INCLUDES}
        COMMENT "Compiling compute shader ${SHADER_NAME}"
    )
    list(APPEND SHADER_OUTPUTS ${SPV_FILE})
endforeach()

add_custom_target(shaders DEPENDS ${SHADER_OUTPUTS})

add_library(topo_engine STATIC
    src/engine/app.cpp
    src/engine/core/asset_manager.cpp
    src/engine/core/task_system.cpp
    src/engine/gpu/gpu.cpp
    src/engine/input/input.cpp
    src/engine/camera/camera.cpp
    src/engine/ui/imgui_ui.cpp
    src/engine/render/background.cpp
    src/engine/render/radiance_cascades.cpp
    src/engine/core/cgltf_impl.cpp
    src/engine/core/stb_image_impl.cpp
    src/engine/core/gltf_loader.cpp
)

target_include_directories(topo_engine PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/engine
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/cgltf
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb
)

target_link_libraries(topo_engine PUBLIC
    SDL3::SDL3
    imgui
    flecs::flecs_static
    glm::glm
)

add_executable(topogen
    src/game/main.cpp
    src/game/topo_game.cpp
    src/game/terrain/noise_layers.cpp
    src/game/terrain/noise_composer.cpp
    src/game/terrain/contour.cpp
    src/game/terrain/hex.cpp
    src/game/terrain/basalt.cpp
    src/game/terrain/lava.cpp
    src/game/terrain/terrain_lighting.cpp
    src/game/terrain/terrain_mesh.cpp
    src/game/terrain/terrain_renderer.cpp
    src/game/terrain/map_util.cpp
    src/game/render/anim_math.cpp
    src/game/render/hybrid_animation.cpp
    src/game/render/skeletal_animation.cpp
    src/game/render/skinned_renderer.cpp
    src/game/character/character_builder.cpp
    src/game/character/cloth_sim.cpp
    src/game/character/character_cloth.cpp
    src/game/character/weapon_builder.cpp
    src/game/combat/combat.cpp
    src/game/terrain/instanced_terrain.cpp
)

target_include_directories(topogen PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/game
    ${CMAKE_CURRENT_SOURCE_DIR}/src/engine
)

target_compile_definitions(topogen PRIVATE
    SHADER_DIR="${SHADER_OUT_DIR}"
    ASSET_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets"
    GLM_FORCE_DEPTH_ZERO_TO_ONE
)

target_compile_definitions(topo_engine PRIVATE
    SHADER_DIR="${SHADER_OUT_DIR}"
    GLM_FORCE_DEPTH_ZERO_TO_ONE
)

target_link_libraries(topogen PRIVATE
    topo_engine
    nlohmann_json::nlohmann_json
    glm::glm
)

add_dependencies(topogen shaders)

endif()

set(TERRAIN_PIPELINE_SOURCES
    src/game/terrain/noise_layers.cpp
    src/game/terrain/noise_composer.cpp
    src/game/terrain/contour.cpp
    src/game/terrain/hex.cpp
    src/game/terrain/basalt.cpp
    src/game/terrain/lava.cpp
    src/game/terrain/terrain_lighting.cpp
    src/game/terrain/terrain_mesh.cpp
    src/game/terrain/map_util.cpp
)

add_executable(delve_tests EXCLUDE_FROM_ALL
    src/test/test_main.cpp
    src/test/tests/test_noise.cpp
    src/test/tests/test_hex.cpp
    src/test/tests/test_animation.cpp
    src/test/tests/test_palettes.cpp
    src/test/tests/test_terrain_pipeline.cpp
    src/test/tests/test_mesh_integrity.cpp
    src/test/tests/test_coordinate_system.cpp
    src/test/tests/test_skeletal_animation.cpp
    src/test/tests/test_skinned_character.cpp
    src/test/tests/test_character_asset.cpp
    src/test/tests/test_character_builder.cpp
    src/test/tests/test_cloth.cpp
    src/test/tests/test_combat.cpp
    src/test/tests/test_async_terrain.cpp
    src/test/tests/test_terrain_lighting.cpp
    src/game/render/skeletal_animation.cpp
    src/game/render/anim_math.cpp
    src/game/character/character_builder.cpp
    src/game/character/cloth_sim.cpp
    src/game/character/character_cloth.cpp
    src/game/character/weapon_builder.cpp
    src/game/combat/combat.cpp
    src/engine/camera/camera.cpp
    src/engine/core/task_system.cpp
    src/engine/core/gltf_loader.cpp
    src/engine/core/cgltf_impl.cpp
    src/engine/core/stb_image_impl.cpp
    ${TERRAIN_PIPELINE_SOURCES}
)

target_include_directories(delve_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/test/sdl_override
    ${CMAKE_CURRENT_SOURCE_DIR}/src/test
    ${CMAKE_CURRENT_SOURCE_DIR}/src/game
    ${CMAKE_CURRENT_SOURCE_DIR}/src/engine
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/cgltf
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb
)

target_compile_definitions(delve_tests PRIVATE
    GLM_FORCE_DEPTH_ZERO_TO_ONE
    DELVE_HEADLESS=1
    ASSET_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets"
)

find_package(Threads REQUIRED)
target_link_libraries(delve_tests PRIVATE
    glm::glm
    Threads::Threads
)
