#include "terrain/noise_composer.h"
#include "terrain/contour.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

static void cleanup_small_regions(std::vector<float> &heightmap, int width,
                                  int height, int min_region_size) {
  int n = width * height;
  std::vector<bool> visited(n, false);
  std::vector<int> region_pixels;
  region_pixels.reserve(1000);

  for (int start_y = 0; start_y < height; ++start_y) {
    for (int start_x = 0; start_x < width; ++start_x) {
      int start_idx = start_y * width + start_x;
      if (visited[start_idx])
        continue;

      float region_height = heightmap[start_idx];
      region_pixels.clear();

      std::vector<int> stack;
      stack.push_back(start_idx);
      visited[start_idx] = true;

      while (!stack.empty()) {
        int idx = stack.back();
        stack.pop_back();
        region_pixels.push_back(idx);

        int px = idx % width;
        int py = idx / width;

        int neighbors[4][2] = {{0, -1}, {-1, 0}, {1, 0}, {0, 1}};
        for (auto [dx, dy] : neighbors) {
          int nx = px + dx, ny = py + dy;
          if (nx >= 0 && nx < width && ny >= 0 && ny < height) {
            int nidx = ny * width + nx;
            if (!visited[nidx] &&
                std::abs(heightmap[nidx] - region_height) < 0.01f) {
              visited[nidx] = true;
              stack.push_back(nidx);
            }
          }
        }
      }

      if ((int)region_pixels.size() < min_region_size) {
        float sum = 0;
        int count = 0;

        for (int idx : region_pixels) {
          int px = idx % width;
          int py = idx / width;

          for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
              int nx = px + dx, ny = py + dy;
              if (nx >= 0 && nx < width && ny >= 0 && ny < height) {
                int nidx = ny * width + nx;
                if (std::abs(heightmap[nidx] - region_height) > 0.01f) {
                  sum += heightmap[nidx];
                  count++;
                }
              }
            }
          }
        }

        float replacement = (count > 0) ? sum / count : region_height;
        for (int idx : region_pixels) {
          heightmap[idx] = replacement;
        }
      }
    }
  }
}

namespace {
float shape_hash(int x, int y, uint32_t seed) {
  uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + seed * 2246822519u;
  h = (h ^ (h >> 13)) * 1274126177u;
  h ^= h >> 16;
  return (float)(h & 0xFFFFFFu) / (float)0xFFFFFF;
}

float shape_noise(float x, float y, uint32_t seed) {
  float fx = std::floor(x), fy = std::floor(y);
  int ix = (int)fx, iy = (int)fy;
  float tx = x - fx, ty = y - fy;
  tx = tx * tx * (3.0f - 2.0f * tx);
  ty = ty * ty * (3.0f - 2.0f * ty);
  float a = shape_hash(ix, iy, seed), b = shape_hash(ix + 1, iy, seed);
  float c = shape_hash(ix, iy + 1, seed), d = shape_hash(ix + 1, iy + 1, seed);
  return (a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * ty;
}

// roughly [-1, 1]
float shape_fbm(float x, float y, uint32_t seed) {
  float sum = 0.0f, amp = 0.5f;
  for (int o = 0; o < 4; ++o) {
    sum += amp * (shape_noise(x, y, seed + (uint32_t)o * 101u) * 2.0f - 1.0f);
    x = x * 2.03f + 17.1f;
    y = y * 2.03f - 9.4f;
    amp *= 0.5f;
  }
  return sum / 0.9375f;
}

// Keeps only the pixels of `mask` equal to `value` that belong to components accepted by
// `keep(size, touches_border)`; the rest are flipped.
template <typename Keep>
void filter_components(std::vector<uint8_t> &mask, int w, int h, uint8_t value, Keep keep) {
  std::vector<uint8_t> seen(mask.size(), 0);
  std::vector<int> stack, comp;
  for (int start = 0; start < w * h; ++start) {
    if (seen[start] || mask[start] != value) continue;
    comp.clear();
    stack.assign(1, start);
    seen[start] = 1;
    bool border = false;
    while (!stack.empty()) {
      int idx = stack.back();
      stack.pop_back();
      comp.push_back(idx);
      int x = idx % w, y = idx / w;
      if (x == 0 || y == 0 || x == w - 1 || y == h - 1) border = true;
      const int nbr[4] = {x > 0 ? idx - 1 : -1, x < w - 1 ? idx + 1 : -1,
                          y > 0 ? idx - w : -1, y < h - 1 ? idx + w : -1};
      for (int nb : nbr)
        if (nb >= 0 && !seen[nb] && mask[nb] == value) {
          seen[nb] = 1;
          stack.push_back(nb);
        }
    }
    if (!keep(comp, border))
      for (int idx : comp) mask[idx] = value ? 0 : 1;
  }
}
} // namespace

void generate_land_mask(MapData &data, const CompositionParams &comp, int seed) {
  const int w = data.width, h = data.height;
  data.land_mask.clear();
  const float rough = std::clamp(comp.shape_roughness, 0.0f, 1.0f);
  if (rough <= 0.001f || w < 8 || h < 8) return;   // empty mask == the whole square

  const float fill = std::clamp(comp.shape_fill, 0.2f, 1.0f);
  const uint32_t s = (uint32_t)seed * 7919u + (uint32_t)comp.shape_seed * 104729u + 31u;
  const float base_radius = 0.45f + 0.47f * fill;

  data.land_mask.assign((size_t)w * h, 0);
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      float px = (float)x / (float)(w - 1) * 2.0f - 1.0f;
      float py = (float)y / (float)(h - 1) * 2.0f - 1.0f;

      // warp the plane so the outline meanders instead of following circles
      float wx = px + rough * 0.30f * shape_fbm(px * 1.6f + 3.0f, py * 1.6f, s + 1u);
      float wy = py + rough * 0.30f * shape_fbm(px * 1.6f, py * 1.6f + 7.0f, s + 2u);
      float r  = std::sqrt(wx * wx + wy * wy);

      // big lobes and bays, by direction from the centre
      float inv = r > 1e-5f ? 1.0f / r : 0.0f;
      float lobes = shape_fbm(wx * inv * 1.3f + 11.0f, wy * inv * 1.3f + 5.0f, s + 3u);
      float radius = base_radius * (1.0f + rough * 0.42f * lobes);

      // finer coves and headlands along the coast
      float coast = rough * 0.20f * shape_fbm(px * 4.2f, py * 4.2f, s + 4u);

      // never run into the edge of the map itself
      float edge = std::max(std::fabs(px), std::fabs(py));
      float guard = edge > 0.84f ? (edge - 0.84f) / 0.12f : 0.0f;

      if (radius - r + coast - guard * guard * 1.5f > 0.0f) data.land_mask[(size_t)y * w + x] = 1;
    }
  }

  // one connected landmass: keep the largest piece, drop stray islets
  size_t largest = 0;
  filter_components(data.land_mask, w, h, 1, [&](const std::vector<int> &c, bool) {
    largest = std::max(largest, c.size());
    return true;
  });
  bool kept = false;
  filter_components(data.land_mask, w, h, 1, [&](const std::vector<int> &c, bool) {
    if (!kept && c.size() == largest) { kept = true; return true; }
    return false;
  });
  // close small enclosed holes; large ones stay as open chasms
  filter_components(data.land_mask, w, h, 0, [&](const std::vector<int> &c, bool border) {
    return border || c.size() >= 6000;
  });
}

void compose_layers(MapData &data, const ElevationParams &elev,
                    const RiverParams &river, const WorleyParams &worley,
                    const CompositionParams &comp, NoiseCache *cache) {
  int w = data.width;
  int h = data.height;
  int n = w * h;

  SDL_Log("Composing layers (%dx%d)...", w, h);
  auto start = SDL_GetTicks();

  RiverParams river_scaled = river;
  river_scaled.map_scale = elev.map_scale;
  WorleyParams worley_scaled = worley;
  worley_scaled.map_scale = elev.map_scale;

  uint64_t elev_hash = cache ? NoiseCache::hash_params(elev) : 0;
  uint64_t river_hash = cache ? NoiseCache::hash_params(river_scaled) : 0;
  uint64_t worley_hash = cache ? NoiseCache::hash_params(worley_scaled) : 0;

  if (!cache || !cache->get(NoiseCache::ELEVATION, elev_hash, data.elevation)) {
    generate_elevation_layer(data.elevation, w, h, elev);
    if (cache)
      cache->put(NoiseCache::ELEVATION, elev_hash, data.elevation);
    SDL_Log("  Elevation: generated");
  } else {
    SDL_Log("  Elevation: cache hit");
  }

  if (!cache || !cache->get(NoiseCache::RIVER, river_hash, data.river_mask)) {
    generate_river_mask(data.river_mask, w, h, river_scaled);
    if (cache)
      cache->put(NoiseCache::RIVER, river_hash, data.river_mask);
    SDL_Log("  River mask: generated");
  } else {
    SDL_Log("  River mask: cache hit");
  }

  if (!cache || !cache->get3(NoiseCache::WORLEY, worley_hash, data.worley,
                             data.worley_edge, data.worley_cell_value)) {
    generate_worley_layer(data.worley, data.worley_edge, data.worley_cell_value, w, h, worley_scaled);
    if (cache)
      cache->put3(NoiseCache::WORLEY, worley_hash, data.worley,
                  data.worley_edge, data.worley_cell_value);
    SDL_Log("  Worley: generated");
  } else {
    SDL_Log("  Worley: cache hit");
  }

  data.final_elevation = data.elevation;

  for (int i = 0; i < n; ++i) {
    data.basalt_height[i] =
        std::floor(data.final_elevation[i] * comp.terrace_levels) /
        comp.terrace_levels;
  }

  cleanup_small_regions(data.basalt_height, w, h, comp.min_region_size);

  generate_land_mask(data, comp, elev.seed);

  SDL_Log("Layer composition: %llu ms", SDL_GetTicks() - start);
}
