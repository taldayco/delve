#pragma once
#include "core/gltf_loader.h"
#include <cstdint>
#include <glm/glm.hpp>
#include <vector>

// A rigid prop built in its own space: origin at the centre of the hilt, +Y along the
// blade, +X across the blade's width (the edges), +Z through its flat. Metres.
struct PropMesh {
    std::vector<SkinnedVertex> vertices; // zero skin weights; material data as for characters
    std::vector<uint32_t>      indices;
    float hand_offset = 0.09f;           // each hand sits this far from the origin along +-Y
};

PropMesh build_greatsword(float length = 1.40f);

// A practice target: a straw-stuffed sack on a post. Feet at the origin, +Z up, metres.
PropMesh build_training_dummy();

// A unit box: x 0..1, y -0.5..0.5, z 0..1. Stretched per frame into status bars.
PropMesh build_bar(const glm::vec3 &color);
// A unit-long wooden beam along +Y, stretched between two points as a sparring arm.
PropMesh build_beam();
