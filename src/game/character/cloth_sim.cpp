#include "cloth_sim.h"
#include <algorithm>
#include <cmath>

int ClothSim::index(int r, int c) const {
    if (r < 0 || r >= topo_.rows) return -1;
    if (topo_.wrap) {
        c = ((c % topo_.cols) + topo_.cols) % topo_.cols;
    } else if (c < 0 || c >= topo_.cols) {
        return -1;
    }
    return r * topo_.cols + c;
}

void ClothSim::add_link(int ra, int ca, int rb, int cb, float stiffness,
                        const std::vector<glm::vec3> &rest) {
    int a = index(ra, ca), b = index(rb, cb);
    if (a < 0 || b < 0 || a == b) return;
    if (topo_.pinned[a] && topo_.pinned[b]) return;
    float len = glm::length(rest[a] - rest[b]);
    if (len < 1e-6f) return;
    links_.push_back({(uint32_t)a, (uint32_t)b, len, stiffness});
}

void ClothSim::init(const ClothTopology &topology, const std::vector<glm::vec3> &rest) {
    topo_ = topology;
    links_.clear();
    tethers_.clear();
    x_.clear();
    prev_.clear();
    pin_prev_.clear();

    const size_t count = (size_t)topo_.cols * (size_t)topo_.rows;
    if (topo_.follow.size() != count) topo_.follow.clear();
    if (count == 0 || rest.size() != count || topo_.pinned.size() != count) {
        topo_ = {};
        return;
    }

    for (int r = 0; r < topo_.rows; ++r) {
        for (int c = 0; c < topo_.cols; ++c) {
            add_link(r, c, r, c + 1, 1.0f, rest);
            add_link(r, c, r + 1, c, 1.0f, rest);
            add_link(r, c, r + 1, c + 1, 0.6f, rest);
            add_link(r, c + 1, r + 1, c, 0.6f, rest);
            add_link(r, c, r, c + 2, 0.25f, rest);
            add_link(r, c, r + 2, c, 0.25f, rest);
        }
    }

    for (int c = 0; c < topo_.cols; ++c) {
        int   anchor = -1;
        float path   = 0.0f;
        for (int r = 0; r < topo_.rows; ++r) {
            int i = index(r, c);
            if (topo_.pinned[i]) {
                anchor = i;
                path   = 0.0f;
                continue;
            }
            if (anchor < 0) continue;
            path += glm::length(rest[i] - rest[index(r - 1, c)]);
            tethers_.push_back({(uint32_t)i, (uint32_t)anchor, path * 1.04f});
        }
    }

    x_           = rest;
    prev_        = rest;
    pin_prev_    = rest;
    needs_reset_ = true;
}

void ClothSim::reset(const std::vector<glm::vec3> &positions) {
    if (positions.size() != x_.size()) return;
    x_           = positions;
    prev_        = positions;
    pin_prev_    = positions;
    needs_reset_ = false;
}

float ClothSim::max_stretch() const {
    float worst = 0.0f;
    for (const Link &l : links_) {
        if (l.stiffness < 1.0f) continue;
        worst = std::max(worst, glm::length(x_[l.a] - x_[l.b]) / l.rest);
    }
    return worst;
}

void ClothSim::step(float dt, const std::vector<glm::vec3> &targets,
                    const std::vector<ClothCollider> &colliders,
                    const ClothStepParams &params) {
    if (x_.empty() || targets.size() != x_.size() || dt <= 0.0f) return;

    bool teleported = needs_reset_;
    for (size_t i = 0; i < x_.size() && !teleported; ++i) {
        if (!topo_.pinned[i]) continue;
        if (glm::length(targets[i] - pin_prev_[i]) > params.teleport_distance) teleported = true;
        if (!std::isfinite(x_[i].x + x_[i].y + x_[i].z)) teleported = true;
    }
    if (teleported) reset(targets);

    const int   substeps = std::max(params.substeps, 1);
    const float h        = std::min(dt, 1.0f / 20.0f) / (float)substeps;
    const float max_move = 0.35f;
    const glm::vec3 up   = glm::normalize(params.up);

    for (int s = 0; s < substeps; ++s) {
        const float alpha = (float)(s + 1) / (float)substeps;

        for (size_t i = 0; i < x_.size(); ++i) {
            if (topo_.pinned[i]) {
                x_[i]    = glm::mix(pin_prev_[i], targets[i], alpha);
                prev_[i] = x_[i];
                continue;
            }
            glm::vec3 v = (x_[i] - prev_[i]) * (1.0f - params.damping);
            float     speed = glm::length(v);
            if (speed > max_move) v *= max_move / speed;
            prev_[i] = x_[i];
            x_[i] += v + params.gravity * (h * h);
            if (!topo_.follow.empty() && topo_.follow[i] > 0.0f)
                x_[i] += (targets[i] - x_[i]) * std::min(topo_.follow[i], 1.0f);
        }

        for (int it = 0; it < params.iterations; ++it) {
            for (const Link &l : links_) {
                glm::vec3 d   = x_[l.b] - x_[l.a];
                float     len = glm::length(d);
                if (len < 1e-7f) continue;
                float wa = topo_.pinned[l.a] ? 0.0f : 1.0f;
                float wb = topo_.pinned[l.b] ? 0.0f : 1.0f;
                if (wa + wb <= 0.0f) continue;
                glm::vec3 corr = d * ((len - l.rest) / len * l.stiffness / (wa + wb));
                x_[l.a] += corr * wa;
                x_[l.b] -= corr * wb;
            }

            for (const Tether &t : tethers_) {
                glm::vec3 d   = x_[t.particle] - x_[t.anchor];
                float     len = glm::length(d);
                if (len > t.max_len) x_[t.particle] = x_[t.anchor] + d * (t.max_len / len);
            }

            for (size_t i = 0; i < x_.size(); ++i) {
                if (topo_.pinned[i]) continue;
                glm::vec3 &p = x_[i];
                bool touched = false;

                for (const ClothCollider &c : colliders) {
                    glm::vec3 ab  = c.b - c.a;
                    float     den = glm::dot(ab, ab);
                    float     t   = den > 1e-9f ? std::clamp(glm::dot(p - c.a, ab) / den, 0.0f, 1.0f)
                                                : 0.0f;
                    glm::vec3 closest = c.a + ab * t;
                    float     radius  = glm::mix(c.ra, c.rb, t) + params.margin;
                    glm::vec3 d       = p - closest;
                    float     dist    = glm::length(d);
                    if (dist >= radius) continue;
                    p = closest + (dist > 1e-6f ? d / dist : up) * radius;
                    touched = true;
                }

                float height = glm::dot(p, up);
                if (height < params.ground_height + params.margin) {
                    p += up * (params.ground_height + params.margin - height);
                    touched = true;
                }

                if (touched) prev_[i] = glm::mix(prev_[i], p, params.friction);
            }
        }
    }

    for (size_t i = 0; i < x_.size(); ++i)
        if (topo_.pinned[i]) pin_prev_[i] = targets[i];
}
