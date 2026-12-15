#include "character_cloth.h"
#include <cmath>

static glm::vec3 skin_point(const BonePalette &palette, const SkinnedVertex &v) {
    glm::vec4 p(v.position, 1.0f);
    glm::vec3 out(0.0f);
    for (int k = 0; k < 4; ++k)
        if (v.weights[k] > 0.0f) out += v.weights[k] * glm::vec3(palette.bones[v.joints[k]] * p);
    return out;
}

void CharacterCloth::init(const CharacterBuild &build) {
    patches_.clear();
    vertices_.clear();
    indices_.clear();
    sim_colliders_.clear();
    colliders_ = build.colliders;

    for (const ClothPatch &rest : build.cloth) {
        if (rest.vertices.empty() || rest.cols < 2 || rest.rows < 2) continue;
        Patch patch;
        patch.rest         = rest;
        patch.first_vertex = (uint32_t)vertices_.size();

        ClothTopology topo;
        topo.cols   = rest.cols;
        topo.rows   = rest.rows;
        topo.wrap   = rest.wrap;
        topo.pinned = rest.pinned;
        topo.follow = rest.follow;
        std::vector<glm::vec3> positions;
        positions.reserve(rest.vertices.size());
        for (const SkinnedVertex &v : rest.vertices) positions.push_back(v.position);
        patch.sim.init(topo, positions);
        patch.targets = positions;

        for (SkinnedVertex v : rest.vertices) {
            for (int k = 0; k < 4; ++k) {
                v.joints[k]  = 0;
                v.weights[k] = 0.0f;
            }
            v.normal = glm::vec3(0.0f, 0.0f, 1.0f);
            vertices_.push_back(v);
        }
        for (uint32_t idx : rest.indices) indices_.push_back(patch.first_vertex + idx);
        patches_.push_back(std::move(patch));
    }
    reset_pending_ = true;
}

float CharacterCloth::max_stretch() const {
    float worst = 0.0f;
    for (const Patch &p : patches_) worst = std::max(worst, p.sim.max_stretch());
    return worst;
}

void CharacterCloth::step(float dt, const BonePalette &palette, const ClothStepParams &params) {
    if (patches_.empty()) return;

    float scale = glm::length(glm::vec3(palette.bones[0][0]));
    if (!(scale > 1e-6f) || !std::isfinite(scale)) return;
    if (std::fabs(scale - last_scale_) > 0.01f * scale) reset_pending_ = true;
    last_scale_ = scale;

    sim_colliders_.resize(colliders_.size());
    for (size_t i = 0; i < colliders_.size(); ++i) {
        const CharacterCollider &c = colliders_[i];
        sim_colliders_[i].a  = glm::vec3(palette.bones[c.joint_a] * glm::vec4(c.point_a, 1.0f));
        sim_colliders_[i].b  = glm::vec3(palette.bones[c.joint_b] * glm::vec4(c.point_b, 1.0f));
        sim_colliders_[i].ra = c.radius_a * scale;
        sim_colliders_[i].rb = c.radius_b * scale;
    }

    for (Patch &patch : patches_) {
        for (size_t i = 0; i < patch.targets.size(); ++i)
            patch.targets[i] = skin_point(palette, patch.rest.vertices[i]);

        if (reset_pending_) {
            ClothTopology topo = patch.sim.topology();
            std::vector<glm::vec3> rest_scaled;
            rest_scaled.reserve(patch.rest.vertices.size());
            for (const SkinnedVertex &v : patch.rest.vertices)
                rest_scaled.push_back(v.position * scale);
            patch.sim.init(topo, rest_scaled);
            patch.sim.reset(patch.targets);
        }

        patch.sim.step(dt, patch.targets, sim_colliders_, params);

        const std::vector<glm::vec3> &x = patch.sim.positions();
        SkinnedVertex *out = vertices_.data() + patch.first_vertex;
        for (size_t i = 0; i < x.size(); ++i) {
            out[i].position = x[i];
            out[i].normal   = glm::vec3(0.0f);
        }
        for (size_t i = 0; i + 2 < patch.rest.indices.size(); i += 3) {
            SkinnedVertex &a = out[patch.rest.indices[i]];
            SkinnedVertex &b = out[patch.rest.indices[i + 1]];
            SkinnedVertex &c = out[patch.rest.indices[i + 2]];
            glm::vec3 fn = glm::cross(b.position - a.position, c.position - a.position);
            a.normal += fn;
            b.normal += fn;
            c.normal += fn;
        }
        for (size_t i = 0; i < x.size(); ++i) {
            float len = glm::length(out[i].normal);
            out[i].normal = len > 1e-12f ? out[i].normal / len : glm::vec3(0.0f, 0.0f, 1.0f);
        }
        if (patch.rest.wrap && patch.rest.rows >= 2) {
            // A wrapped patch closes on a pole in its last row; its tiny triangles give
            // noisy normals, so borrow the average of the ring before it.
            const int cols = patch.rest.cols, last = (patch.rest.rows - 1) * cols;
            glm::vec3 sum(0.0f);
            for (int c = 0; c < cols; ++c) sum += out[last - cols + c].normal;
            float len = glm::length(sum);
            if (len > 1e-6f)
                for (int c = 0; c < cols; ++c) out[last + c].normal = sum / len;
        }
    }
    reset_pending_ = false;
}
