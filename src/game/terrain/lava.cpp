#include "terrain/lava.h"
#include "terrain/basalt.h"
#include "terrain/hex.h"
#include "terrain/map_data.h"
#include "config.h"
#include "terrain/util.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <queue>
#include <random>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// Lava is built from the same hex cells as the basalt: every in-domain cell that has no
// column and was classified as lava becomes a lava "column" with a surface and, where it
// borders open space or a lower pool, side walls. Sharing the cells' corners with the
// basalt means there is no seam to hide, and the domain predicate is the only thing that
// decides where lava may exist.
static void build_lava_hex_meshes(MapData &data, std::vector<LavaBody> &bodies,
                                  const std::vector<int> &body_of_pixel) {
  const float hex_size = Config::HEX_SIZE;
  const int width = data.width, height = data.height;
  static const int nb[6][2] = {{1, 0}, {0, 1}, {-1, 1}, {-1, 0}, {0, -1}, {1, -1}};

  std::unordered_map<HexCoord, float, HexHash> column_height;
  column_height.reserve(data.columns.size());
  for (const HexColumn &c : data.columns) column_height[{c.q, c.r}] = c.height;

  std::unordered_map<HexCoord, int, HexHash> lava_hex;
  std::vector<std::vector<HexCoord>> cells(bodies.size());
  const HexRange range = hex_domain_range(data, hex_size);
  for (int q = range.q_min; q <= range.q_max; ++q) {
    for (int r = range.r_min; r <= range.r_max; ++r) {
      if (!hex_in_domain(data, q, r, hex_size)) continue;
      if (column_height.count({q, r})) continue;
      float cx, cy;
      hex_to_pixel(q, r, hex_size, cx, cy);
      int px = std::clamp((int)std::round(cx), 0, width - 1);
      int py = std::clamp((int)std::round(cy), 0, height - 1);
      int body = body_of_pixel[py * width + px];
      if (body < 0) continue;
      lava_hex[{q, r}] = body;
      cells[body].push_back({q, r});
    }
  }

  // Drop specks: hex-connected groups too small to read as a pool (typically single
  // cells stranded along the terrain's outline).
  constexpr size_t MIN_POOL_CELLS = 3;
  {
    std::unordered_set<HexCoord, HexHash> seen;
    std::vector<HexCoord> group, doomed;
    for (const auto &entry : lava_hex) {
      if (seen.count(entry.first)) continue;
      group.assign(1, entry.first);
      seen.insert(entry.first);
      for (size_t i = 0; i < group.size(); ++i)
        for (auto &d : nb) {
          HexCoord n{group[i].q + d[0], group[i].r + d[1]};
          if (lava_hex.count(n) && seen.insert(n).second) group.push_back(n);
        }
      if (group.size() < MIN_POOL_CELLS) doomed.insert(doomed.end(), group.begin(), group.end());
    }
    for (const HexCoord &h : doomed) lava_hex.erase(h);
    for (auto &list : cells)
      list.erase(std::remove_if(list.begin(), list.end(),
                                [&](const HexCoord &h) { return !lava_hex.count(h); }),
                 list.end());
  }

  // The shader moves each cell up and down by at most LAVA_WAVE_HEIGHT (keep in step
  // with WAVE_HEIGHT in lava.vert.glsl); the mean level leaves room for that below the
  // lowest bank.
  constexpr float LAVA_WAVE_HEIGHT = 0.05f;
  constexpr float LAVA_WALL_DEPTH  = 0.16f;
  constexpr float FREEBOARD = LAVA_WAVE_HEIGHT + 0.035f;
  constexpr float MIN_LEVEL = LAVA_WAVE_HEIGHT + 0.01f;
  constexpr float OPEN_LEVEL = 0.12f;  // pools with no banks at all
  for (size_t b = 0; b < bodies.size(); ++b) {
    float lowest_bank = 1e9f;
    for (const HexCoord &h : cells[b])
      for (auto &d : nb) {
        auto it = column_height.find({h.q + d[0], h.r + d[1]});
        if (it != column_height.end()) lowest_bank = std::min(lowest_bank, it->second);
      }
    bodies[b].height = lowest_bank > 1e8f ? OPEN_LEVEL : std::max(lowest_bank - FREEBOARD, MIN_LEVEL);
  }

  for (size_t b = 0; b < bodies.size(); ++b) {
    LavaMesh &mesh = bodies[b].mesh;
    mesh.vertices.clear();
    mesh.indices.clear();
    const float level = bodies[b].height;
    for (const HexCoord &h : cells[b]) {
      Vec2 corners[6];
      get_hex_corners(h.q, h.r, hex_size, corners);
      float cx, cy;
      hex_to_pixel(h.q, h.r, hex_size, cx, cy);

      // Every cell is its own column: a flat top that the shader raises and lowers as
      // one piece, and six sides so neighbouring cells at different heights stay solid.
      uint32_t base = (uint32_t)mesh.vertices.size();
      mesh.vertices.push_back({cx, cy, level, -1.0f, cx, cy});
      for (int i = 0; i < 6; ++i)
        mesh.vertices.push_back({corners[i].x, corners[i].y, level, -1.0f, cx, cy});
      for (uint32_t i = 0; i < 6; ++i)
        mesh.indices.insert(mesh.indices.end(), {base, base + 1 + i, base + 1 + (i + 1) % 6});

      for (int i = 0; i < 6; ++i) {
        HexCoord n{h.q + nb[i][0], h.r + nb[i][1]};
        float floor_z = std::max(level - LAVA_WALL_DEPTH, 0.0f);
        if (auto col = column_height.find(n); col != column_height.end()) {
          if (col->second >= level + LAVA_WAVE_HEIGHT) continue;   // the bank hides this side
          floor_z = std::min(floor_z, col->second);
        } else if (auto lv = lava_hex.find(n); lv != lava_hex.end()) {
          float other = bodies[lv->second].height;
          if (other < level - 1e-4f) floor_z = std::min(floor_z, other);
        } else {
          floor_z = 0.0f;                       // open space: wall down to the terrain's base
        }
        const Vec2 &a = corners[i], &c = corners[(i + 1) % 6];
        float depth = std::max(level - floor_z, 1e-3f);
        uint32_t w = (uint32_t)mesh.vertices.size();
        mesh.vertices.push_back({a.x, a.y, level, 0.0f, cx, cy});
        mesh.vertices.push_back({c.x, c.y, level, 0.0f, cx, cy});
        mesh.vertices.push_back({c.x, c.y, floor_z, depth, cx, cy});
        mesh.vertices.push_back({a.x, a.y, floor_z, depth, cx, cy});
        mesh.indices.insert(mesh.indices.end(), {w, w + 1, w + 2, w, w + 2, w + 3});
      }
    }
  }
}

FloodFillResult generate_lava_and_void(MapData &data, float void_chance, int seed) {
  int width = data.width;
  int height = data.height;
  int n = width * height;

  std::vector<bool> visited(n, false);
  FloodFillResult result;

  const int dirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};

  const int MAX_COMPONENT_PIXELS = std::max(50000, n / 20);
  const int TOTAL_PIXEL_BUDGET = std::max(200000, n / 5);
  int total_pixels_used = 0;

  uint32_t rng_seed = 0xDEADBEEFu;
  rng_seed ^= (uint32_t)width + 0x9e3779b9u + (rng_seed << 6) + (rng_seed >> 2);
  rng_seed ^= (uint32_t)height + 0x9e3779b9u + (rng_seed << 6) + (rng_seed >> 2);
  rng_seed ^= (uint32_t)seed + 0x9e3779b9u + (rng_seed << 6) + (rng_seed >> 2);
  std::mt19937 rng(rng_seed);
  std::uniform_real_distribution<float> dist(0.0f, 1.0f);

  int body_index = 0;
  std::vector<int> body_of_pixel(n, -1);
  bool budget_exceeded = false;

  for (int sy = 0; sy < height && !budget_exceeded; ++sy) {
    for (int sx = 0; sx < width && !budget_exceeded; ++sx) {
      int start = sy * width + sx;
      if (visited[start] || data.terrain_map[start] == TERRAIN_BASALT || !data.in_land(sx, sy))
        continue;

      std::vector<int> component_pixels;
      component_pixels.reserve(std::min(MAX_COMPONENT_PIXELS, TOTAL_PIXEL_BUDGET - total_pixels_used));
      std::queue<int> q;
      q.push(start);
      visited[start] = true;

      float mn_x = (float)sx, mx_x = (float)sx;
      float mn_y = (float)sy, mx_y = (float)sy;

      bool capped = false;
      while (!q.empty()) {
        int idx = q.front();
        q.pop();
        component_pixels.push_back(idx);

        if ((int)component_pixels.size() >= MAX_COMPONENT_PIXELS) {
          capped = true;
          break;
        }

        int cx = idx % width, cy = idx / width;

        mn_x = std::min(mn_x, (float)cx);
        mx_x = std::max(mx_x, (float)cx);
        mn_y = std::min(mn_y, (float)cy);
        mx_y = std::max(mx_y, (float)cy);

        for (auto [dx, dy] : dirs) {
          int nx = cx + dx, ny = cy + dy;
          if (nx >= 0 && nx < width && ny >= 0 && ny < height) {
            int nidx = ny * width + nx;
            if (!visited[nidx] && data.terrain_map[nidx] != TERRAIN_BASALT && data.in_land(nx, ny)) {
              visited[nidx] = true;
              q.push(nidx);
            }
          }
        }
      }

      if (capped) {
        while (!q.empty()) {
          visited[q.front()] = true;
          q.pop();
        }
        continue;
      }

      if (component_pixels.size() < 50)
        continue;

      if (total_pixels_used + (int)component_pixels.size() > TOTAL_PIXEL_BUDGET) {
        SDL_Log("generate_lava_and_void: pixel budget exhausted (%d used, component %zu would exceed %d)",
                total_pixels_used, component_pixels.size(), TOTAL_PIXEL_BUDGET);
        budget_exceeded = true;
        continue;
      }

      bool is_void = dist(rng) < void_chance;
      int16_t terrain_type = is_void ? TERRAIN_VOID : TERRAIN_LAVA;

      LavaBody body;
      body.plateau_index = -1;
      body.height = 0.0f;
      body.min_x = mn_x;
      body.max_x = mx_x;
      body.min_y = mn_y;
      body.max_y = mx_y;
      float bw = mx_x - mn_x + 1.f, bh = mx_y - mn_y + 1.f;
      body.aspect_ratio = std::max(bw, bh) / std::max(1.0f, std::min(bw, bh));
      body.pixels = std::move(component_pixels);
      body.time_offset =
          (hash1d(body_index++) % 1000) / 1000.0f * 6.283185f;

      body.pixel_count = (int)body.pixels.size();
      if (!is_void) {
        for (int idx : body.pixels) body_of_pixel[idx] = (int)result.lava_bodies.size();
      }

      for (int idx : body.pixels) {
        if (data.terrain_map[idx] != TERRAIN_BASALT)
          data.terrain_map[idx] = terrain_type;
      }

      total_pixels_used += (int)body.pixels.size();

      body.pixels.clear();
      body.pixels.shrink_to_fit();

      if (is_void)
        result.void_bodies.push_back(std::move(body));
      else
        result.lava_bodies.push_back(std::move(body));
    }
  }

  build_lava_hex_meshes(data, result.lava_bodies, body_of_pixel);

  SDL_Log("generate_lava_and_void: %zu lava bodies, %zu void bodies, %d total pixels used",
          result.lava_bodies.size(), result.void_bodies.size(), total_pixels_used);
  return result;
}
