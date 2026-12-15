#pragma once
#include "terrain/map_data.h"
#include "terrain/noise_cache.h"
#include "terrain/noise_layers.h"

struct CompositionParams {
  float river_elevation_max = 0.35f;
  float void_chance = 0.3f;
  int terrace_levels = 8;

  int min_region_size = 10000;

  // Outline of the level. roughness 0 keeps the plain square; higher values give a more
  // ragged, lobed landmass. fill is how much of the map the landmass reaches across.
  float shape_roughness = 0.6f;
  float shape_fill      = 0.85f;
  int   shape_seed      = 0;
};

void generate_land_mask(MapData &data, const CompositionParams &comp, int seed);

void compose_layers(MapData &data, const ElevationParams &elev,
                    const RiverParams &river, const WorleyParams &worley,
                    const CompositionParams &comp, NoiseCache *cache = nullptr);
