#pragma once
#include "terrain/hex.h"
#include "terrain/contour.h"
#include <cstdint>
#include <vector>

struct MapData;

struct WorleyBasaltParams {
  float density_threshold = 0.2f;
  float jitter_scale = 0.05f;
  float edge_threshold = 0.7f;
};

std::vector<HexColumn>
generate_basalt_columns_v2(MapData &data, float hex_size,
                           const WorleyBasaltParams &params = {});

// The terrain's footprint, as a set of hex cells. Basalt columns and lava are only ever
// created on cells inside it, so both share one outline. Today the footprint is the map
// rectangle; a procedural outline only has to change this one predicate.
bool hex_in_domain(const MapData &data, int q, int r, float hex_size);

struct HexRange { int q_min, q_max, r_min, r_max; };
HexRange hex_domain_range(const MapData &data, float hex_size);
