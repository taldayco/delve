#include "topo_game.h"
#include "core/gltf_loader.h"
#include "render/hybrid_animation.h"
#include "terrain/basalt.h"
#include "terrain/lava.h"
#include "terrain/terrain_lighting.h"
#include "terrain/noise_composer.h"
#include "terrain/contour.h"
#include "terrain/palettes.h"
#include "terrain/map_util.h"
#include "terrain/hex.h"
#include "ui/imgui_ui.h"
#include <imgui.h>
#include <nlohmann/json.hpp>
#include <fstream>
#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <algorithm>
#include <cmath>

using json = nlohmann::json;

static json params_to_json(const ElevationParams &elev,
                           const WorleyParams &worley, const CompositionParams &comp,
                           const TerrainState &ts) {
  return {
    {"elevation", {
      {"frequency",  elev.frequency}, {"octaves",    elev.octaves},
      {"lacunarity", elev.lacunarity},{"gain",        elev.gain},
      {"scurve_bias", elev.scurve_bias}
    }},
    {"worley", {
      {"frequency",      worley.frequency},
      {"jitter",         worley.jitter},       {"warp_amp",       worley.warp_amp},
      {"warp_frequency", worley.warp_frequency},{"warp_octaves",  worley.warp_octaves}
    }},
    {"composition", {
      {"void_chance",    comp.void_chance},
      {"terrace_levels", comp.terrace_levels},
      {"min_region_size",comp.min_region_size}
    }},
    {"terrain", {
      {"current_palette",ts.current_palette},
      {"map_scale",      ts.map_scale},
      {"master_seed",    ts.master_seed}
    }}
  };
}

static json vec3_to_json(const glm::vec3 &v) { return json::array({v.r, v.g, v.b}); }

static void json_to_vec3(const json &j, const char *key, glm::vec3 &v) {
  auto it = j.find(key);
  if (it == j.end() || !it->is_array() || it->size() != 3) return;
  v = glm::vec3((*it)[0].get<float>(), (*it)[1].get<float>(), (*it)[2].get<float>());
}

static json character_to_json(const CharacterParams &c, int race, bool generated) {
  return {
    {"generated", generated},        {"race", race},
    {"sex", c.sex},                  {"height", c.height},
    {"weight", c.weight},            {"muscle", c.muscle},
    {"head_size", c.head_size},      {"neck_length", c.neck_length},
    {"torso_length", c.torso_length},{"leg_length", c.leg_length},
    {"arm_length", c.arm_length},    {"shoulder_width", c.shoulder_width},
    {"hip_width", c.hip_width},      {"limb_thickness", c.limb_thickness},
    {"hand_size", c.hand_size},      {"foot_size", c.foot_size},
    {"jaw_width", c.jaw_width},      {"nose_size", c.nose_size},
    {"ear_size", c.ear_size},        {"ear_point", c.ear_point},
    {"tusks", c.tusks},              {"beard", c.beard},
    {"hair_style", c.hair_style},    {"sleeve_length", c.sleeve_length},
    {"pant_length", c.pant_length},
    {"tunic_length", c.tunic_length},{"boot_height", c.boot_height},
    {"glove_length", c.glove_length},{"cloak_length", c.cloak_length},
    {"armor", c.armor},              {"grime", c.grime},
    {"wear", c.wear},
    {"hood", c.hood},
    {"cloak_color", vec3_to_json(c.cloak_color)},
    {"metal_color", vec3_to_json(c.metal_color)},
    {"skin_color", vec3_to_json(c.skin_color)},
    {"hair_color", vec3_to_json(c.hair_color)},
    {"top_color", vec3_to_json(c.top_color)},
    {"bottom_color", vec3_to_json(c.bottom_color)},
    {"shoe_color", vec3_to_json(c.shoe_color)},
    {"belt_color", vec3_to_json(c.belt_color)}
  };
}

static void json_to_character(const json &j, CharacterParams &c, int &race, bool &generated) {
  generated = j.value("generated", generated);
  race      = std::clamp(j.value("race", race), 0, (int)Race::Count - 1);
  c.sex            = j.value("sex", c.sex);
  c.height         = j.value("height", c.height);
  c.weight         = j.value("weight", c.weight);
  c.muscle         = j.value("muscle", c.muscle);
  c.head_size      = j.value("head_size", c.head_size);
  c.neck_length    = j.value("neck_length", c.neck_length);
  c.torso_length   = j.value("torso_length", c.torso_length);
  c.leg_length     = j.value("leg_length", c.leg_length);
  c.arm_length     = j.value("arm_length", c.arm_length);
  c.shoulder_width = j.value("shoulder_width", c.shoulder_width);
  c.hip_width      = j.value("hip_width", c.hip_width);
  c.limb_thickness = j.value("limb_thickness", c.limb_thickness);
  c.hand_size      = j.value("hand_size", c.hand_size);
  c.foot_size      = j.value("foot_size", c.foot_size);
  c.jaw_width      = j.value("jaw_width", c.jaw_width);
  c.nose_size      = j.value("nose_size", c.nose_size);
  c.ear_size       = j.value("ear_size", c.ear_size);
  c.ear_point      = j.value("ear_point", c.ear_point);
  c.tusks          = j.value("tusks", c.tusks);
  c.beard          = j.value("beard", c.beard);
  c.hair_style     = std::clamp(j.value("hair_style", c.hair_style), 0, (int)HairStyle::Count - 1);
  c.sleeve_length  = j.value("sleeve_length", c.sleeve_length);
  c.pant_length    = j.value("pant_length", c.pant_length);
  c.tunic_length   = j.value("tunic_length", c.tunic_length);
  c.boot_height    = j.value("boot_height", c.boot_height);
  c.glove_length   = j.value("glove_length", c.glove_length);
  c.cloak_length   = j.value("cloak_length", c.cloak_length);
  c.armor          = j.value("armor", c.armor);
  c.grime          = j.value("grime", c.grime);
  c.wear           = j.value("wear", c.wear);
  c.hood           = j.value("hood", c.hood);
  json_to_vec3(j, "cloak_color", c.cloak_color);
  json_to_vec3(j, "metal_color", c.metal_color);
  json_to_vec3(j, "skin_color", c.skin_color);
  json_to_vec3(j, "hair_color", c.hair_color);
  json_to_vec3(j, "top_color", c.top_color);
  json_to_vec3(j, "bottom_color", c.bottom_color);
  json_to_vec3(j, "shoe_color", c.shoe_color);
  json_to_vec3(j, "belt_color", c.belt_color);
}

static void json_to_params(const json &j, ElevationParams &elev,
                            WorleyParams &worley, CompositionParams &comp,
                            TerrainState &ts) {
  const json e = j.value("elevation", json::object());
  elev.frequency   = e.value("frequency",   elev.frequency);
  elev.octaves     = e.value("octaves",     elev.octaves);
  elev.lacunarity  = e.value("lacunarity",  elev.lacunarity);
  elev.gain        = e.value("gain",        elev.gain);
  elev.scurve_bias = e.value("scurve_bias", elev.scurve_bias);

  const json w = j.value("worley", json::object());
  worley.frequency      = w.value("frequency",      worley.frequency);
  worley.jitter         = w.value("jitter",         worley.jitter);
  worley.warp_amp       = w.value("warp_amp",       worley.warp_amp);
  worley.warp_frequency = w.value("warp_frequency", worley.warp_frequency);
  worley.warp_octaves   = w.value("warp_octaves",   worley.warp_octaves);

  const json c = j.value("composition", json::object());
  comp.void_chance     = c.value("void_chance",     comp.void_chance);
  comp.terrace_levels  = c.value("terrace_levels",  comp.terrace_levels);
  comp.min_region_size = c.value("min_region_size", comp.min_region_size);

  const json t = j.value("terrain", json::object());
  ts.current_palette = t.value("current_palette", ts.current_palette);
  ts.map_scale       = t.value("map_scale",       ts.map_scale);
  ts.master_seed     = t.value("master_seed",     ts.master_seed);
}

void TopoGame::on_init(GpuContext &gpu, flecs::world &ecs) {
  ecs.set<GamePhase>({});
  ecs.set<TerrainState>({});
  ecs.set<WindowState>({true, false});
  ecs.set<ElevationParams>({});
  ecs.set<RiverParams>({});
  ecs.set<WorleyParams>({});
  ecs.set<CompositionParams>({});
  ecs.set<MapData>({});
  ecs.set<ContourData>({});

  task_system.init(1);

  input.init();

  const float half = Config::MAP_WIDTH_UNITS * 0.5f;
  camera.world_x = half;
  camera.world_y = half;
  camera.follow_x = half;
  camera.follow_y = half;
  camera.following = true;
  camera.min_x = 0.0f;
  camera.max_x = Config::MAP_WIDTH_UNITS;
  camera.min_y = 0.0f;
  camera.max_y = Config::MAP_HEIGHT_UNITS;
  camera.base_frustum_half_w = half;
  camera.base_frustum_half_h = half;

  ecs.system("InputBeginFrame")
      .kind(flecs::PreUpdate)
      .run([this](flecs::iter &) { input.begin_frame(); });

  ecs.system("CameraUpdate")
      .kind(flecs::PostUpdate)
      .run([this, &ecs](flecs::iter &) {
        auto *phase = ecs.get<GamePhase>();
        if (phase && phase->current != GamePhase::Playing) return;

        auto &in  = input.state();
        float dt  = ecs.delta_time();
        float spd = (camera.base_frustum_half_w / camera.zoom) * 1.5f * dt;

        if (in.held[(int)Action::CameraUp])    camera.world_y -= spd;
        if (in.held[(int)Action::CameraDown])  camera.world_y += spd;
        if (in.held[(int)Action::CameraLeft])  camera.world_x -= spd;
        if (in.held[(int)Action::CameraRight]) camera.world_x += spd;

        bool cam_moved = in.held[(int)Action::CameraUp]    || in.held[(int)Action::CameraDown] ||
                         in.held[(int)Action::CameraLeft]  || in.held[(int)Action::CameraRight];
        if (cam_moved) camera.following = false;

        if (in.held[(int)Action::ZoomIn])
          camera_system.set_zoom(camera, camera.target_zoom + dt * 2.0f);
        if (in.held[(int)Action::ZoomOut])
          camera_system.set_zoom(camera, camera.target_zoom - dt * 2.0f);

        if (!cam_moved && player_entity.is_alive()) {
          const auto *t = player_entity.get<Transform>();
          if (t) {
            camera_system.follow(camera, t->x, t->y);
            camera.follow_z_target = t->z + 0.55f * skinned_renderer.character_height() *
                                         AnimationConfig::CHARACTER_SCALE *
                                         AnimationConfig::ISO_CHAR_HEIGHT_SCALE *
                                         skinned_renderer.debug_uniform_scale;
          }
        }

        camera_system.update(camera, dt);
      });

  player_entity = ecs.entity("player")
      .add<Player>()
      .add<ActorTag>()
      .set<Transform>({})
      .set<Velocity>({})
      .set<ActorConfig>({})
      .set<ProceduralGait>({})
      .set<LegState>({})
      .set<RigState>({})
      .set<LookAtTarget>({})
      .set<SkinnedPose>({});

  register_hybrid_systems(ecs, input, skinned_renderer, player_entity);
}

void TopoGame::on_event(const SDL_Event &event, flecs::world &ecs) {
  input.handle_event(event);

  if (event.type == SDL_EVENT_KEY_DOWN) {
    auto *phase = ecs.get_mut<GamePhase>();
    if (!phase) return;

    if (event.key.scancode == SDL_SCANCODE_ESCAPE) {
      if (phase->current == GamePhase::Playing)  phase->current = GamePhase::Paused;
      else if (phase->current == GamePhase::Paused) phase->current = GamePhase::Playing;
    }
  }
}

void TopoGame::on_render_tool(GpuContext &gpu, FrameContext &frame, flecs::world &ecs) {
  render_ui(ecs, gpu.game_window != nullptr);
  ui_prepare_draw(frame.cmd);
  gpu_begin_render_pass(gpu, frame);
  ui_draw(frame.cmd, frame.render_pass);
}

void TopoGame::on_pre_frame_game(GpuContext &gpu, flecs::world &ecs) {
  if (!terrain_renderer.is_initialized()) return;

  bool needs_depth_rebuild_early = terrain_renderer.depth_needs_rebuild();
  uint32_t target_w_early = needs_depth_rebuild_early
                      ? terrain_renderer.desired_depth_w
                      : terrain_renderer.depth_width();
  uint32_t target_h_early = needs_depth_rebuild_early
                      ? terrain_renderer.desired_depth_h
                      : terrain_renderer.depth_height();
  bool needs_cluster_rebuild_early = false;
  if (target_w_early > 0 && target_h_early > 0) {
    uint32_t tilesX = (uint32_t)std::ceil(target_w_early / 16.0f);
    uint32_t tilesY = (uint32_t)std::ceil(target_h_early / 16.0f);
    needs_cluster_rebuild_early = (tilesX != terrain_renderer.cluster_tiles_x() ||
                                   tilesY != terrain_renderer.cluster_tiles_y());
  }

  if (ready_mesh_pending || needs_depth_rebuild_early || needs_cluster_rebuild_early) {
    SDL_WaitForGPUIdle(gpu.device);
  }

  if (ready_mesh_pending) {
    terrain_renderer.upload_mesh(gpu.device, *ready_mesh_pending);

    std::shared_ptr<TerrainLightBake> ready_light_bake;
    {
      std::lock_guard<std::mutex> lk(async_terrain.pending_mtx);
      ready_light_bake = std::move(async_terrain.pending_light_bake);
    }
    if (ready_light_bake)
      terrain_renderer.upload_light_bake(gpu.device, *ready_light_bake);

    if (ready_map_pending && !ready_map_pending->columns.empty()) {
      auto *ts = ecs.get<TerrainState>();
      if (ts) {
        instanced_terrain.build_instances(ready_map_pending->columns, *ts);
        instanced_terrain.upload(gpu.device);
      }
    }

    auto *map_data = ecs.get_mut<MapData>();
    auto *contours = ecs.get_mut<ContourData>();

    if (map_data && ready_map_pending) {
      {
        MapData old_map = std::move(*map_data);
        ContourData old_contours = contours ? std::move(*contours) : ContourData{};
      }

      *map_data = std::move(*ready_map_pending);
      if (contours && ready_contours_pending)
        *contours = std::move(*ready_contours_pending);
    }

    ready_mesh_pending.reset();
    ready_map_pending.reset();
    ready_contours_pending.reset();

    player_spawned = false;
    {
      const auto *md = ecs.get<MapData>();
      if (md && !md->columns.empty()) {
        const auto *worley = ecs.get<WorleyParams>();
        uint32_t seed = worley ? (uint32_t)worley->seed : 0u;
        HexColumn col = find_spawn_column(*md, seed);
        float wx, wy;
        hex_to_pixel(col.q, col.r, Config::HEX_SIZE, wx, wy);
        wx /= Config::HEX_SIZE;
        wy /= Config::HEX_SIZE;
        const ActorConfig default_cfg{};
        float wz = col.height + default_cfg.leg_len + default_cfg.shin_len;

        if (player_entity.is_alive()) {
          player_entity.set<Transform>({wx, wy, wz, 0.0f});

          LegState ls{};
          ls.foot[0] = {wx - 0.25f, wy, col.height};
          ls.foot[1] = {wx + 0.25f, wy, col.height};
          ls.prev_foot[0] = ls.foot[0];
          ls.prev_foot[1] = ls.foot[1];
          ls.target[0]    = ls.foot[0];
          ls.target[1]    = ls.foot[1];
          player_entity.set<LegState>(ls);
        }

        camera.world_x = camera.follow_x = wx;
        camera.world_y = camera.follow_y = wy;
        camera.follow_z_snap = true;
        player_spawned = true;
      }
    }
  }

  if (needs_depth_rebuild_early || needs_cluster_rebuild_early) {
    terrain_renderer.prepare_frame_resources(gpu.device);

    if (needs_cluster_rebuild_early) {
      uint32_t w = terrain_renderer.depth_width();
      uint32_t h = terrain_renderer.depth_height();
      if (w > 0 && h > 0) {
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu.device);
        if (cmd) {
          terrain_renderer.rebuild_clusters_if_needed(cmd, w, h, 16.0f, 24, camera.near_plane, camera.far_plane);
          SDL_SubmitGPUCommandBuffer(cmd);
          SDL_WaitForGPUIdle(gpu.device);
        }
      }
    }
  }
}

void TopoGame::on_render_game(GpuContext &gpu, FrameContext &frame, flecs::world &ecs) {
  if (!terrain_renderer.is_initialized()) {
    terrain_renderer.init(gpu.device, gpu.game_window, asset_manager);
    terrain_renderer.instanced_terrain = &instanced_terrain;

    if (!gltf_column_loaded) {
      GltfAsset column_asset = load_gltf(std::string(ASSET_DIR) + "/meshes/basalt_column.glb");
      if (column_asset.ok && !column_asset.meshes.empty()) {
        auto &mesh = column_asset.meshes[0];
        terrain_renderer.upload_gltf_column_mesh(gpu.device,
            mesh.vertices.data(), mesh.vertices.size() * sizeof(GltfVertex),
            mesh.indices.data(), mesh.indices.size() * sizeof(uint32_t),
            mesh.indices.size());
        gltf_column_loaded = true;
        SDL_Log("Loaded basalt column mesh: %zu verts, %zu indices",
                mesh.vertices.size(), mesh.indices.size());
      } else {
        SDL_Log("Failed to load basalt column: %s", column_asset.error.c_str());
      }
    }

    background_renderer.init(gpu.device,
                             SDL_GetGPUSwapchainTextureFormat(gpu.device, gpu.game_window),
                             terrain_renderer.get_depth_format(),
                             asset_manager);

    skinned_renderer.init(gpu.device, gpu.game_window, &asset_manager,
                          terrain_renderer.get_depth_format());

    rc.init(gpu.device, SHADER_DIR);
  }

  if (skinned_renderer.is_initialized() && !skinned_char_loaded) {
    skinned_renderer.load_character(std::string(ASSET_DIR) + "/characters/character.glb");
    skinned_renderer.load_animation("idle",     std::string(ASSET_DIR) + "/characters/anim_idle.glb");
    skinned_renderer.load_animation("walk",     std::string(ASSET_DIR) + "/characters/anim_walk.glb");
    skinned_renderer.load_animation("run",      std::string(ASSET_DIR) + "/characters/anim_run.glb");
    skinned_renderer.load_animation("turn_180", std::string(ASSET_DIR) + "/characters/anim_turn_180.glb");
    skinned_renderer.set_animation("idle");
    skinned_char_loaded = true;
    character_dirty = true;
  }

  if (character_dirty && skinned_renderer.has_character()) {
    if (character_generated) {
      CharacterBuild build = build_character(skinned_renderer.get_base_skeleton(), character_params);
      if (build.ok) {
        skinned_renderer.set_character(build);
      } else {
        SDL_Log("Character build failed; using the authored mesh");
        skinned_renderer.use_authored_character();
      }
    } else {
      skinned_renderer.use_authored_character();
    }
    character_dirty = false;
  }

  terrain_renderer.rebuild_dirty_pipelines(gpu.game_window);
  background_renderer.rebuild_if_dirty(
      SDL_GetGPUSwapchainTextureFormat(gpu.device, gpu.game_window),
      terrain_renderer.get_depth_format());

  auto *ts       = ecs.get_mut<TerrainState>();
  auto *elev     = ecs.get_mut<ElevationParams>();
  auto *river    = ecs.get_mut<RiverParams>();
  auto *worley   = ecs.get_mut<WorleyParams>();
  auto *comp     = ecs.get_mut<CompositionParams>();
  auto *map_data = ecs.get_mut<MapData>();
  auto *contours = ecs.get_mut<ContourData>();

  constexpr float REGEN_COOLDOWN_SEC = 0.2f;
  if (regen_cooldown > 0.0f) regen_cooldown -= 1.0f / 60.0f;

  if (ts && ts->need_regenerate && async_terrain.is_generating) {
    async_terrain.cancel_requested.store(true, std::memory_order_relaxed);
  }

  if (ts && ts->need_regenerate && !async_terrain.is_generating) {
    if (regen_cooldown <= 0.0f) {
    ts->need_regenerate = false;
    async_terrain.is_generating = true;
    async_terrain.cancel_requested.store(false, std::memory_order_relaxed);
    regen_cooldown = REGEN_COOLDOWN_SEC;

    elev->map_scale = ts->map_scale;

    elev->seed   = ts->master_seed;
    river->seed  = ts->master_seed * 7 + 1;
    worley->seed = ts->master_seed * 13 + 3;

    auto elev_snap   = *elev;
    auto river_snap  = *river;
    auto worley_snap = *worley;
    auto comp_snap   = *comp;

    TerrainState ts_snap = *ts;
    TerrainLightParams lp_snap = light_params;
    ts_snap.need_regenerate = false;

    task_system.enqueue([this, elev_snap, river_snap, worley_snap, comp_snap, ts_snap, lp_snap]() {
      SDL_Log("Async regen: started");
      auto t0 = SDL_GetTicks();

      auto should_abort = [this]() {
        return async_terrain.cancel_requested.load(std::memory_order_relaxed);
      };

      auto md = std::make_shared<MapData>();
      md->allocate(Config::MAP_WIDTH, Config::MAP_HEIGHT);

      compose_layers(*md, elev_snap, river_snap, worley_snap, comp_snap, &async_terrain.async_cache);
      if (should_abort()) { async_terrain.is_generating = false; return; }

      md->columns = generate_basalt_columns_v2(*md, Config::HEX_SIZE);
      build_column_lookup(*md);
      if (should_abort()) { async_terrain.is_generating = false; return; }

      auto fill = generate_lava_and_void(*md, comp_snap.void_chance, worley_snap.seed);
      if (should_abort()) { async_terrain.is_generating = false; return; }
      md->lava_bodies = std::move(fill.lava_bodies);
      md->void_bodies = std::move(fill.void_bodies);

      auto light_bake = std::make_shared<TerrainLightBake>(bake_terrain_lighting(*md, lp_snap));
      if (should_abort()) { async_terrain.is_generating = false; return; }

      auto cd = std::make_shared<ContourData>();
      int n = Config::MAP_WIDTH * Config::MAP_HEIGHT;
      cd->heightmap.resize(n);
      std::copy(md->basalt_height.begin(), md->basalt_height.end(), cd->heightmap.begin());
      float interval = 1.0f / comp_snap.terrace_levels;
      extract_contours(cd->heightmap, Config::MAP_WIDTH, Config::MAP_HEIGHT,
                       interval, cd->contour_lines, cd->band_map);
      simplify_contours(cd->contour_lines, 0.5f);
      if (should_abort()) { async_terrain.is_generating = false; return; }

      auto mesh = std::make_shared<TerrainMesh>(build_terrain_mesh(ts_snap, *md, *cd));
      if (should_abort()) { async_terrain.is_generating = false; return; }

      {
        std::lock_guard<std::mutex> lk(async_terrain.pending_mtx);
        async_terrain.pending_mesh       = std::move(mesh);
        async_terrain.pending_map        = std::move(md);
        async_terrain.pending_contours   = std::move(cd);
        async_terrain.pending_light_bake = std::move(light_bake);
      }
      async_terrain.is_generating = false;

      SDL_Log("Async regen: done in %llu ms", (unsigned long long)(SDL_GetTicks() - t0));
    });
    }
  }

  if (ts && !async_terrain.is_generating && !ready_mesh_pending) {
    std::lock_guard<std::mutex> lk(async_terrain.pending_mtx);
    ready_mesh_pending     = std::move(async_terrain.pending_mesh);
    ready_map_pending      = std::move(async_terrain.pending_map);
    ready_contours_pending = std::move(async_terrain.pending_contours);
  }

  float time = SDL_GetTicks() / 1000.0f;

  float aspect = (frame.swapchain_w > 0 && frame.swapchain_h > 0)
                 ? (float)frame.swapchain_w / (float)frame.swapchain_h
                 : 1.0f;

  CameraMatrices cam_mats = camera_system.build_matrices(camera, aspect);

  point_lights.clear();
  if (map_data) {
    const float inv = 1.0f / Config::HEX_SIZE;
    for (const auto &lava : map_data->lava_bodies) {
      float cx = (lava.min_x + lava.max_x) * 0.5f * inv;
      float cy = (lava.min_y + lava.max_y) * 0.5f * inv;
      float area_units = (float)lava.pixels.size() / (Config::HEX_SIZE * Config::HEX_SIZE);
      float radius = std::clamp(std::sqrt(area_units) * 1.5f, 6.0f, 16.0f);
      GpuPointLight pl;
      pl.pos_x     = cx;
      pl.pos_y     = cy;
      pl.pos_z     = lava.height + 0.3f;
      pl.radius    = radius;
      pl.color_r   = 1.0f;
      pl.color_g   = 0.35f;
      pl.color_b   = 0.05f;
      pl.intensity = 3.0f * lava_point_scale;
      point_lights.push_back(pl);
    }
  }

  bool scene_ready = terrain_renderer.has_mesh() && ts;

  SceneUniforms uniforms = {};
  if (scene_ready) {
    const auto *md = ecs.get<MapData>();
    static const MapData empty_map_data;

    uniforms = compute_uniforms(
        md ? *md : empty_map_data,
        cam_mats.view, cam_mats.projection,
        terrain_renderer.cluster_tiles_x(), terrain_renderer.cluster_tiles_y(),
        time, ts->contour_opacity,
        (uint32_t)point_lights.size(),
        camera.world_x, camera.world_y, camera.follow_z,
        24u,
        camera.near_plane, camera.far_plane);
    uniforms.exposure             = light_exposure;
    uniforms.star_light_intensity = sky_intensity;
    uniforms.ambient              = sun_ambient;
    uniforms.rc_intensity         = rc_enabled ? rc_intensity : 0.0f;

    if (player_entity.is_alive() && skinned_renderer.has_character()) {
      if (const auto *pt = player_entity.get<Transform>()) {
        uniforms.actor_shadow_x      = pt->x;
        uniforms.actor_shadow_y      = pt->y;
        uniforms.actor_shadow_z      = pt->z;
        uniforms.actor_shadow_radius = 0.34f * AnimationConfig::CHARACTER_SCALE *
                                       skinned_renderer.debug_uniform_scale;
      }
    }
  }

  rc.resize(frame.swapchain_w, frame.swapchain_h);
  if (rc_enabled && rc.ready()) {
    SDL_GPURenderPass *cap = rc.begin_capture(frame.cmd);
    if (cap) {
      terrain_renderer.draw_capture(cap, frame.cmd, uniforms);
      rc.end_capture(cap);
      rc.dispatch(frame.cmd);
    }
  }
  terrain_renderer.set_rc_fluence(rc.ready() ? rc.fluence_texture() : nullptr,
                                  rc.linear_sampler());

  SDL_GPURenderPass *bg_pass = terrain_renderer.begin_render_pass(
      frame.cmd, frame.swapchain, frame.swapchain_w, frame.swapchain_h);
  if (!bg_pass) return;

  background_renderer.draw(frame.cmd, bg_pass, time, camera.world_x, camera.world_y);
  SDL_EndGPURenderPass(bg_pass);

  if (scene_ready) {
    terrain_renderer.draw(frame.cmd, frame.swapchain,
                          frame.swapchain_w, frame.swapchain_h,
                          uniforms, point_lights,
                          gpu.upload_manager);

    if (skinned_renderer.is_initialized() && skinned_renderer.has_character() && player_entity.is_alive()) {
      skinned_renderer.prepare(frame.cmd);

      const auto *t = player_entity.get<Transform>();
      if (t) {
        SDL_GPURenderPass *actor_pass =
            terrain_renderer.begin_render_pass(
                frame.cmd, frame.swapchain,
                frame.swapchain_w, frame.swapchain_h,
                SDL_GPU_LOADOP_LOAD, SDL_GPU_LOADOP_LOAD);
        if (actor_pass) {
          skinned_renderer.draw(actor_pass, frame.cmd, uniforms,
                                terrain_renderer.get_point_light_ssbo(),
                                terrain_renderer.get_light_grid_ssbo(),
                                terrain_renderer.get_global_index_ssbo(),
                                terrain_renderer.light_texture(),
                                terrain_renderer.light_sampler(),
                                terrain_renderer.fluence_texture(),
                                terrain_renderer.fluence_sampler());
          SDL_EndGPURenderPass(actor_pass);
        }
      }
    }
  }

  frame.render_pass = nullptr;
}

void TopoGame::on_cleanup(flecs::world &ecs) {
  task_system.shutdown();
  instanced_terrain.cleanup(gpu_ctx.device);
  rc.cleanup(gpu_ctx.device);
  terrain_renderer.cleanup(gpu_ctx.device);
  background_renderer.cleanup();
  skinned_renderer.cleanup();
}

bool TopoGame::wants_game_window_open(flecs::world &ecs) {
  auto *ws = ecs.get_mut<WindowState>();
  if (ws && ws->launch_game_requested) {
    ws->launch_game_requested = false;
    return true;
  }
  return false;
}

bool TopoGame::wants_game_window_close(flecs::world &ecs) {
  auto *ws = ecs.get_mut<WindowState>();
  if (ws && ws->close_game_requested) {
    ws->close_game_requested = false;
    return true;
  }
  return false;
}

void TopoGame::render_ui(flecs::world &ecs, bool game_window_open) {
  ui_begin_frame();

  auto *ts     = ecs.get_mut<TerrainState>();
  auto *elev   = ecs.get_mut<ElevationParams>();
  auto *river  = ecs.get_mut<RiverParams>();
  auto *worley = ecs.get_mut<WorleyParams>();
  auto *comp   = ecs.get_mut<CompositionParams>();
  auto *ws     = ecs.get_mut<WindowState>();
  auto *contours = ecs.get<ContourData>();

  ImGuiIO &io = ImGui::GetIO();
  ImGui::SetNextWindowPos({0, 0}, ImGuiCond_Always);
  ImGui::SetNextWindowSize({io.DisplaySize.x, io.DisplaySize.y}, ImGuiCond_Always);
  ImGui::Begin("Controls", nullptr,
               ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
               ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar);

  if (!game_window_open) {
    if (ImGui::Button("Launch Game", {-1, 40})) ws->launch_game_requested = true;
  } else {
    if (ImGui::Button("Close Game",  {-1, 40})) ws->close_game_requested  = true;
  }

  ImGui::Separator();
  ImGui::SliderInt("Master Seed", &ts->master_seed, 0, 10000);
  ts->need_regenerate |= ImGui::IsItemDeactivatedAfterEdit();

  ImGui::Separator();
  ImGui::Text("Elevation");
  ImGui::SliderFloat("Frequency",   &elev->frequency,   0.001f, 0.05f);
  ts->need_regenerate |= ImGui::IsItemDeactivatedAfterEdit();
  ImGui::SliderInt(  "Octaves",     &elev->octaves,     1, 8);
  ts->need_regenerate |= ImGui::IsItemDeactivatedAfterEdit();
  ImGui::SliderFloat("Lacunarity",  &elev->lacunarity,  1.0f, 4.0f);
  ts->need_regenerate |= ImGui::IsItemDeactivatedAfterEdit();
  ImGui::SliderFloat("Gain",        &elev->gain,        0.1f, 1.0f);
  ts->need_regenerate |= ImGui::IsItemDeactivatedAfterEdit();
  ImGui::SliderInt(  "Terrace Levels", &comp->terrace_levels, 3, 20);
  ts->need_regenerate |= ImGui::IsItemDeactivatedAfterEdit();
  ImGui::SliderInt(  "Min Region Size",&comp->min_region_size,50, 2000);
  ts->need_regenerate |= ImGui::IsItemDeactivatedAfterEdit();
  ImGui::SliderFloat("S-Curve Bias",&elev->scurve_bias, 0.0f, 1.0f);
  ts->need_regenerate |= ImGui::IsItemDeactivatedAfterEdit();

  ImGui::Separator();
  ImGui::Text("Worley Noise");
  ImGui::SliderFloat("Worley Freq",  &worley->frequency,      0.001f, 0.1f);
  ts->need_regenerate |= ImGui::IsItemDeactivatedAfterEdit();
  ImGui::SliderFloat("Worley Jitter",&worley->jitter,         0.0f, 2.0f);
  ts->need_regenerate |= ImGui::IsItemDeactivatedAfterEdit();
  ImGui::SliderFloat("Warp Amp",     &worley->warp_amp,       0.0f, 100.0f);
  ts->need_regenerate |= ImGui::IsItemDeactivatedAfterEdit();
  ImGui::SliderFloat("Warp Freq",    &worley->warp_frequency, 0.001f, 0.02f);
  ts->need_regenerate |= ImGui::IsItemDeactivatedAfterEdit();
  ImGui::SliderInt(  "Warp Octaves", &worley->warp_octaves,   1, 6);
  ts->need_regenerate |= ImGui::IsItemDeactivatedAfterEdit();

  ImGui::Separator();
  ImGui::Text("Composition");
  ImGui::SliderFloat("Void Chance", &comp->void_chance, 0.0f, 1.0f);
  ts->need_regenerate |= ImGui::IsItemDeactivatedAfterEdit();

  ImGui::Separator();
  ImGui::Text("Contour Lines");
  ImGui::Text("Interval: %.4f (from %d terrace levels)",
              1.0f / comp->terrace_levels, comp->terrace_levels);

  ImGui::Separator();
  ImGui::Text("Color Palette");
  if (ImGui::BeginCombo("##palette", PALETTES[ts->current_palette].name)) {
    for (int i = 0; i < PALETTE_COUNT; ++i) {
      bool sel = (ts->current_palette == i);
      if (ImGui::Selectable(PALETTES[i].name, sel)) {
        ts->current_palette = i;
        ts->need_regenerate = true;
      }
      if (sel) ImGui::SetItemDefaultFocus();
    }
    ImGui::EndCombo();
  }

  ImGui::Separator();
  ImGui::Text("Map Scale");
  ImGui::SliderFloat("Map Scale", &ts->map_scale, 0.25f, 4.0f);
  ts->need_regenerate |= ImGui::IsItemDeactivatedAfterEdit();

  ImGui::Separator();
  ImGui::Text("Rendering Mode");
  ImGui::Checkbox("Use Instanced Terrain", &terrain_renderer.use_instanced);
  ImGui::Checkbox("Use PBR Shading", &terrain_renderer.use_pbr);
  ImGui::Separator();
  if (ImGui::Button("Regenerate", {-1, 40})) ts->need_regenerate = true;
  if (ImGui::Button("Reset", {-1, 40})) {
    *elev   = ElevationParams{};
    *worley = WorleyParams{};
    *comp   = CompositionParams{};
    ts->current_palette = 0;
    ts->map_scale       = Config::DEFAULT_MAP_SCALE;
    ts->master_seed     = 1337;
    ts->need_regenerate = true;
  }

  float half_w = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
  if (ImGui::Button("Save Config", {half_w, 30})) {
    std::ofstream f("config.json");
    if (f.is_open()) {
      json cfg_json = params_to_json(*elev, *worley, *comp, *ts);
      cfg_json["character"] = character_to_json(character_params, character_race, character_generated);
      f << cfg_json.dump(2);
      save_status_timer = 60;
    }
  }
  ImGui::SameLine();
  if (ImGui::Button("Load Config", {half_w, 30})) {
    std::ifstream f("config.json");
    if (f.is_open()) {
      try {
        json j = json::parse(f);
        json_to_params(j, *elev, *worley, *comp, *ts);
        json_to_character(j.value("character", json::object()), character_params,
                          character_race, character_generated);
        character_dirty = true;
        ts->need_regenerate = true;
        save_status_timer = -60;
      } catch (...) { save_status_timer = -1; }
    }
  }
  if (save_status_timer > 0)       { ImGui::SameLine(); ImGui::Text("Saved!");  save_status_timer--; }
  else if (save_status_timer < -1) { ImGui::SameLine(); ImGui::Text("Loaded!"); save_status_timer++; }

  ImGui::Separator();
  if (ImGui::CollapsingHeader("Character", ImGuiTreeNodeFlags_DefaultOpen)) {
    CharacterParams &c = character_params;
    bool changed = false;

    changed |= ImGui::Checkbox("Generated Body", &character_generated);
    ImGui::SliderFloat("Character Scale", &skinned_renderer.debug_uniform_scale, 0.25f, 4.0f);
    ImGui::SliderFloat("Outline Width", &skinned_renderer.outline_width, 0.0f, 0.4f);
    ImGui::SliderFloat("Rim Light", &skinned_renderer.rim_strength, 0.0f, 3.0f);
    ImGui::SliderFloat("Faceting", &skinned_renderer.facet, 0.0f, 1.0f);
    ImGui::SliderFloat("Cloth Weight", &skinned_renderer.cloth_gravity, 0.2f, 2.0f);
    ImGui::SliderFloat("Cloth Drag", &skinned_renderer.cloth_drag, 0.0f, 0.15f);

    ImGui::BeginDisabled(!character_generated);
    if (ImGui::BeginCombo("Race", race_name((Race)character_race))) {
      for (int i = 0; i < (int)Race::Count; ++i) {
        bool sel = (character_race == i);
        if (ImGui::Selectable(race_name((Race)i), sel)) {
          character_race = i;
          apply_race(c, (Race)i);
          changed = true;
        }
        if (sel) ImGui::SetItemDefaultFocus();
      }
      ImGui::EndCombo();
    }

    float third_w = (ImGui::GetContentRegionAvail().x - 2.0f * ImGui::GetStyle().ItemSpacing.x) / 3.0f;
    if (ImGui::Button("Male", {third_w, 0}))    { c.sex = -1.0f; changed = true; }
    ImGui::SameLine();
    if (ImGui::Button("Neutral", {third_w, 0})) { c.sex = 0.0f;  changed = true; }
    ImGui::SameLine();
    if (ImGui::Button("Female", {third_w, 0}))  { c.sex = 1.0f;  changed = true; }
    changed |= ImGui::SliderFloat("Masc / Fem", &c.sex, -1.0f, 1.0f);

    if (ImGui::TreeNodeEx("Body", ImGuiTreeNodeFlags_DefaultOpen)) {
      changed |= ImGui::SliderFloat("Height",         &c.height,         0.5f, 1.4f);
      changed |= ImGui::SliderFloat("Weight",         &c.weight,        -1.0f, 1.0f);
      changed |= ImGui::SliderFloat("Muscle",         &c.muscle,         0.0f, 1.0f);
      changed |= ImGui::SliderFloat("Shoulder Width", &c.shoulder_width, 0.7f, 1.5f);
      changed |= ImGui::SliderFloat("Hip Width",      &c.hip_width,      0.7f, 1.5f);
      changed |= ImGui::SliderFloat("Torso Length",   &c.torso_length,   0.7f, 1.3f);
      changed |= ImGui::SliderFloat("Leg Length",     &c.leg_length,     0.5f, 1.3f);
      changed |= ImGui::SliderFloat("Arm Length",     &c.arm_length,     0.6f, 1.3f);
      changed |= ImGui::SliderFloat("Limb Thickness", &c.limb_thickness, 0.7f, 1.8f);
      changed |= ImGui::SliderFloat("Hand Size",      &c.hand_size,      0.8f, 2.0f);
      changed |= ImGui::SliderFloat("Foot Size",      &c.foot_size,      0.8f, 2.0f);
      ImGui::TreePop();
    }
    if (ImGui::TreeNode("Head")) {
      changed |= ImGui::SliderFloat("Head Size",   &c.head_size,   0.9f, 2.0f);
      changed |= ImGui::SliderFloat("Neck Length", &c.neck_length, 0.5f, 1.5f);
      changed |= ImGui::SliderFloat("Jaw Width",   &c.jaw_width,   0.7f, 1.4f);
      changed |= ImGui::SliderFloat("Nose Size",   &c.nose_size,   0.5f, 2.0f);
      changed |= ImGui::SliderFloat("Ear Size",    &c.ear_size,    0.5f, 2.0f);
      changed |= ImGui::SliderFloat("Ear Point",   &c.ear_point,   0.0f, 1.2f);
      changed |= ImGui::SliderFloat("Tusks",       &c.tusks,       0.0f, 1.5f);
      changed |= ImGui::SliderFloat("Beard",       &c.beard,       0.0f, 1.2f);
      if (ImGui::BeginCombo("Hair", hair_style_name((HairStyle)c.hair_style))) {
        for (int i = 0; i < (int)HairStyle::Count; ++i) {
          bool sel = (c.hair_style == i);
          if (ImGui::Selectable(hair_style_name((HairStyle)i), sel)) {
            c.hair_style = i;
            changed = true;
          }
          if (sel) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
      }
      ImGui::TreePop();
    }
    if (ImGui::TreeNode("Outfit & Colors")) {
      changed |= ImGui::Checkbox("Hood", &c.hood);
      changed |= ImGui::SliderFloat("Cloak Length",  &c.cloak_length,  0.0f, 1.1f);
      changed |= ImGui::SliderFloat("Tunic Length",  &c.tunic_length,  0.0f, 1.1f);
      changed |= ImGui::SliderFloat("Armor",         &c.armor,         0.0f, 1.2f);
      changed |= ImGui::SliderFloat("Boot Height",   &c.boot_height,   0.0f, 1.0f);
      changed |= ImGui::SliderFloat("Glove Length",  &c.glove_length,  0.0f, 1.0f);
      changed |= ImGui::SliderFloat("Sleeve Length", &c.sleeve_length, 0.0f, 1.0f);
      changed |= ImGui::SliderFloat("Pant Length",   &c.pant_length,   0.15f, 1.0f);
      changed |= ImGui::SliderFloat("Grime",         &c.grime,         0.0f, 1.2f);
      changed |= ImGui::SliderFloat("Wear & Tear",   &c.wear,          0.0f, 1.0f);
      changed |= ImGui::ColorEdit3("Skin",   &c.skin_color.x);
      changed |= ImGui::ColorEdit3("Hair##color", &c.hair_color.x);
      changed |= ImGui::ColorEdit3("Tunic",   &c.top_color.x);
      changed |= ImGui::ColorEdit3("Legs",    &c.bottom_color.x);
      changed |= ImGui::ColorEdit3("Leather", &c.shoe_color.x);
      changed |= ImGui::ColorEdit3("Belt",    &c.belt_color.x);
      changed |= ImGui::ColorEdit3("Cloak",   &c.cloak_color.x);
      changed |= ImGui::ColorEdit3("Metal",   &c.metal_color.x);
      ImGui::TreePop();
    }
    if (ImGui::Button("Reset Character", {-1, 0})) {
      c = CharacterParams{};
      character_race = 0;
      changed = true;
    }
    ImGui::EndDisabled();

    character_dirty |= changed;
  }

  ImGui::Separator();
  if (ImGui::CollapsingHeader("Lighting")) {
    ImGui::SliderFloat("Exposure",        &light_exposure, 0.5f, 4.0f);
    ImGui::SliderFloat("Sky Ambient",     &sky_intensity,  0.0f, 2.0f);
    ImGui::SliderFloat("Sun Ambient",     &sun_ambient,    0.0f, 1.0f);
    ImGui::SliderFloat("Sun Elevation",   &light_params.sun_elevation_deg, 20.0f, 80.0f, "%.0f deg");
    ImGui::SliderFloat("Shadow Softness", &light_params.penumbra_deg,       0.0f, 15.0f, "%.1f deg");
    ImGui::BeginDisabled(async_terrain.is_generating);
    if (ImGui::Button("Rebake Shadows", {-1, 0})) {
      const auto *md_live = ecs.get<MapData>();
      if (md_live && !md_live->basalt_height.empty()) {
        terrain_renderer.upload_light_bake(
            gpu_ctx.device, bake_terrain_lighting(*md_live, light_params));
      }
    }
    ImGui::EndDisabled();

    ImGui::Checkbox("Lava GI (Radiance Cascades)", &rc_enabled);
    ImGui::SliderFloat("Lava GI Intensity", &rc_intensity,     0.0f, 4.0f);
    ImGui::SliderFloat("Lava Point Lights", &lava_point_scale, 0.0f, 1.0f);
    const char *rc_debug_names[] = { "Off", "Fluence", "Capture", "SDF" };
    ImGui::Combo("RC Debug View", &rc_debug_view, rc_debug_names, IM_ARRAYSIZE(rc_debug_names));
    if (rc_debug_view != 0 && rc.ready()) {
      SDL_GPUTexture *dbg_tex =
          rc_debug_view == 1 ? rc.fluence_texture() :
          rc_debug_view == 2 ? rc.capture_texture() :
                               rc.sdf_texture();

      if (dbg_tex)
        ImGui::Image((ImTextureID)(uintptr_t)dbg_tex, ImVec2(320, 200));
    }
  }

  ImGui::Separator();
  ImGui::Text("Stats");
  ImGui::Text("Contour Lines: %zu", contours ? contours->contour_lines.size() : 0u);
  ImGui::Text("Resolution: %dx%d", Config::MAP_WIDTH, Config::MAP_HEIGHT);
  ImGui::Text("Camera: (%.1f, %.1f) zoom %.2fx", camera.world_x, camera.world_y, camera.zoom);

  ImGui::Separator();
  if (ImGui::CollapsingHeader("Resources")) {
    asset_manager.render_debug_ui();
  }

  ImGui::End();
  ui_end_frame();
}
