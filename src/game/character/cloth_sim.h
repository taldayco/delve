#pragma once
#include <glm/glm.hpp>
#include <cstdint>
#include <vector>

struct ClothCollider {
    glm::vec3 a{0.0f};
    glm::vec3 b{0.0f};
    float     ra = 0.0f;
    float     rb = 0.0f;
};

struct ClothTopology {
    int                  cols = 0;
    int                  rows = 0;
    bool                 wrap = false;
    std::vector<uint8_t> pinned;
    std::vector<float>   follow;
};

struct ClothStepParams {
    glm::vec3 gravity{0.0f, 0.0f, -20.0f};
    glm::vec3 up{0.0f, 0.0f, 1.0f};
    float     ground_height    = 0.0f;
    float     margin           = 0.02f;
    float     damping          = 0.03f;
    float     friction         = 0.3f;
    float     teleport_distance = 2.0f;
    int       substeps         = 2;
    int       iterations       = 6;
};

class ClothSim {
public:
    void init(const ClothTopology &topology, const std::vector<glm::vec3> &rest_positions);
    void reset(const std::vector<glm::vec3> &positions);
    void step(float dt, const std::vector<glm::vec3> &targets,
              const std::vector<ClothCollider> &colliders, const ClothStepParams &params);

    const std::vector<glm::vec3> &positions() const { return x_; }
    const ClothTopology          &topology() const { return topo_; }
    bool   ready() const { return !x_.empty(); }
    size_t link_count() const { return links_.size(); }
    float  max_stretch() const;

private:
    struct Link {
        uint32_t a, b;
        float    rest;
        float    stiffness;
    };
    struct Tether {
        uint32_t particle, anchor;
        float    max_len;
    };

    void add_link(int ra, int ca, int rb, int cb, float stiffness,
                  const std::vector<glm::vec3> &rest);
    int  index(int r, int c) const;

    ClothTopology          topo_;
    std::vector<glm::vec3> x_, prev_, pin_prev_;
    std::vector<Link>      links_;
    std::vector<Tether>    tethers_;
    bool                   needs_reset_ = true;
};
