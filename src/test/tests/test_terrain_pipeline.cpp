#include "test_harness.h"
#include "terrain_metrics.h"
#include "geometry_metrics.h"
#include "terrain/map_data.h"
#include "terrain/noise_layers.h"
#include "terrain/noise_composer.h"
#include "terrain/basalt.h"
#include "terrain/lava.h"
#include "terrain/contour.h"
#include "terrain/terrain_mesh.h"
#include "game_state.h"
#include "config.h"
#include <cmath>

static constexpr int TW = 256;
static constexpr int TH = 256;

static MapData run_pipeline(int seed = 42) {
  MapData md;
  md.allocate(TW, TH);

  ElevationParams elev;
  elev.seed = seed;
  RiverParams river;
  river.seed = seed + 1;
  WorleyParams worley;
  worley.seed = seed + 2;
  CompositionParams comp;

  compose_layers(md, elev, river, worley, comp, nullptr);
  md.columns = generate_basalt_columns_v2(md, Config::HEX_SIZE);

  auto fill = generate_lava_and_void(md, comp.void_chance, worley.seed);
  md.lava_bodies = std::move(fill.lava_bodies);
  md.void_bodies = std::move(fill.void_bodies);

  float interval = 1.0f / comp.terrace_levels;
  extract_contours(md.basalt_height, TW, TH, interval, md.contour_lines, md.band_map);
  simplify_contours(md.contour_lines, 0.5f);

  return md;
}

DELVE_TEST(pipeline_produces_columns) {
  auto md = run_pipeline();
  EXPECT_GT((float)md.columns.size(), 0.0f);
  return true;
}

DELVE_TEST(pipeline_no_nan_inf_elevation) {
  auto md = run_pipeline();
  for (float v : md.final_elevation) {
    EXPECT_FALSE(std::isnan(v));
    EXPECT_FALSE(std::isinf(v));
  }
  return true;
}

DELVE_TEST(pipeline_valid_terrain_map) {
  auto md = run_pipeline();
  for (auto v : md.terrain_map) {
    EXPECT_TRUE(v >= TERRAIN_VOID);
  }
  return true;
}

DELVE_TEST(pipeline_contour_lines_generated) {
  auto md = run_pipeline();
  EXPECT_GT((float)md.contour_lines.size(), 0.0f);
  return true;
}

DELVE_TEST(pipeline_mesh_no_degenerate_triangles) {
  auto md = run_pipeline();

  TerrainState ts;
  ts.current_palette = 0;
  ts.map_scale = 1.0f;

  ContourData cd;
  cd.heightmap.assign(md.basalt_height.begin(), md.basalt_height.end());
  cd.contour_lines = md.contour_lines;
  cd.band_map = md.band_map;

  TerrainMesh mesh = build_terrain_mesh(ts, md, cd);
  int degen = mesh_degenerate_triangles(mesh);
  EXPECT_EQ(degen, 0);
  return true;
}

DELVE_TEST(pipeline_full_resolution_1024) {
  MapData md;
  md.allocate(1024, 1024);

  ElevationParams elev;
  elev.seed = 77;
  RiverParams river;
  river.seed = 78;
  WorleyParams worley;
  worley.seed = 79;
  CompositionParams comp;

  compose_layers(md, elev, river, worley, comp, nullptr);
  md.columns = generate_basalt_columns_v2(md, Config::HEX_SIZE);

  EXPECT_GT((float)md.columns.size(), 0.0f);

  for (float v : md.final_elevation) {
    EXPECT_FALSE(std::isnan(v));
    EXPECT_FALSE(std::isinf(v));
  }

  bool has_positive = false;
  for (float v : md.basalt_height) {
    if (v > 0.0f) { has_positive = true; break; }
  }
  EXPECT_TRUE(has_positive);
  return true;
}

DELVE_TEST(pipeline_mesh_valid_normals) {
  auto md = run_pipeline();

  TerrainState ts;
  ts.current_palette = 0;
  ts.map_scale = 1.0f;

  ContourData cd;
  cd.heightmap.assign(md.basalt_height.begin(), md.basalt_height.end());
  cd.contour_lines = md.contour_lines;
  cd.band_map = md.band_map;

  TerrainMesh mesh = build_terrain_mesh(ts, md, cd);
  float validity = normal_validity(mesh);
  EXPECT_GT(validity, 0.99f);
  return true;
}

DELVE_TEST(land_mask_is_one_irregular_landmass_and_bounds_the_terrain) {
  MapData md;
  md.allocate(256, 256);
  ElevationParams elev; elev.seed = 42;
  RiverParams river;    river.seed = 43;
  WorleyParams worley;  worley.seed = 44;
  CompositionParams comp;
  compose_layers(md, elev, river, worley, comp, nullptr);

  EXPECT_EQ(md.land_mask.size(), (size_t)(256 * 256));
  size_t land = 0;
  for (uint8_t v : md.land_mask) land += v;
  EXPECT_TRUE(land > md.land_mask.size() / 5);
  EXPECT_TRUE(land < md.land_mask.size() * 9 / 10);
  for (int i = 0; i < 256; ++i) {
    EXPECT_TRUE(!md.in_land(i, 0) && !md.in_land(i, 255) && !md.in_land(0, i) && !md.in_land(255, i));
  }

  // flood from one land pixel reaches all of it
  std::vector<uint8_t> seen(md.land_mask.size(), 0);
  std::vector<int> stack;
  for (size_t i = 0; i < md.land_mask.size(); ++i)
    if (md.land_mask[i]) { stack.push_back((int)i); seen[i] = 1; break; }
  size_t reached = 0;
  while (!stack.empty()) {
    int idx = stack.back(); stack.pop_back(); ++reached;
    int x = idx % 256, y = idx / 256;
    const int nbr[4] = {x > 0 ? idx - 1 : -1, x < 255 ? idx + 1 : -1, y > 0 ? idx - 256 : -1, y < 255 ? idx + 256 : -1};
    for (int nb : nbr) if (nb >= 0 && md.land_mask[nb] && !seen[nb]) { seen[nb] = 1; stack.push_back(nb); }
  }
  EXPECT_EQ(reached, land);

  md.columns = generate_basalt_columns_v2(md, Config::HEX_SIZE);
  EXPECT_TRUE(!md.columns.empty());
  for (const HexColumn &c : md.columns) {
    float cx, cy;
    hex_to_pixel(c.q, c.r, Config::HEX_SIZE, cx, cy);
    EXPECT_TRUE(md.in_land((int)cx, (int)cy));
  }
  auto fill = generate_lava_and_void(md, comp.void_chance, worley.seed);
  for (const LavaBody &body : fill.lava_bodies)
    for (const LavaVertex &v : body.mesh.vertices)
      EXPECT_TRUE(md.in_land((int)v.cell_x, (int)v.cell_y));

  CompositionParams square = comp;
  square.shape_roughness = 0.0f;
  generate_land_mask(md, square, elev.seed);
  EXPECT_TRUE(md.land_mask.empty());
  EXPECT_TRUE(md.in_land(0, 0));
  return true;
}
