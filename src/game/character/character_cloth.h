#pragma once
#include "character_builder.h"
#include "cloth_sim.h"
#include "../render/skeletal_animation.h"
#include <glm/glm.hpp>
#include <vector>

class CharacterCloth {
public:
    void init(const CharacterBuild &build);
    void step(float dt, const BonePalette &sim_palette, const ClothStepParams &params);
    void request_reset() { reset_pending_ = true; }

    bool empty() const { return vertices_.empty(); }
    const std::vector<SkinnedVertex> &vertices() const { return vertices_; }
    const std::vector<uint32_t>      &indices() const { return indices_; }
    const std::vector<ClothCollider> &colliders() const { return sim_colliders_; }
    float max_stretch() const;

private:
    struct Patch {
        ClothPatch             rest;
        ClothSim               sim;
        std::vector<glm::vec3> targets;
        uint32_t               first_vertex = 0;
    };

    std::vector<Patch>             patches_;
    std::vector<CharacterCollider> colliders_;
    std::vector<ClothCollider>     sim_colliders_;
    std::vector<SkinnedVertex>     vertices_;
    std::vector<uint32_t>          indices_;
    bool                           reset_pending_ = true;
    float                          last_scale_    = 0.0f;
};
