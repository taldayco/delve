#include "character/weapon_builder.h"
#include <glm/glm.hpp>
#include <algorithm>
#include <cmath>

namespace {
constexpr float MAT_LEATHER = 2.0f, MAT_METAL = 3.0f;

struct Builder {
    PropMesh &mesh;
    glm::vec3 color{1.0f};
    float     gloss = 0.0f;
    float     mat   = MAT_METAL;

    uint32_t vertex(const glm::vec3 &p, const glm::vec3 &n) {
        SkinnedVertex v{};
        v.position = p;
        v.normal   = n;
        v.texcoord = glm::vec2(p.x, p.y);
        v.tangent  = glm::vec4(p.z, mat, 0.0f, 0.0f);
        for (int k = 0; k < 3; ++k)
            v.color[k] = (uint8_t)std::clamp(color[k] * 255.0f + 0.5f, 0.0f, 255.0f);
        v.color[3] = (uint8_t)std::clamp(gloss * 255.0f + 0.5f, 0.0f, 255.0f);
        mesh.vertices.push_back(v);
        return (uint32_t)mesh.vertices.size() - 1;
    }

    // flat-shaded, so every face keeps a crisp edge
    void tri(const glm::vec3 &a, const glm::vec3 &b, const glm::vec3 &c, const glm::vec3 &outward) {
        glm::vec3 n = glm::cross(b - a, c - a);
        float len = glm::length(n);
        if (len < 1e-10f) return;
        n /= len;
        if (glm::dot(n, outward) < 0.0f) n = -n;
        uint32_t i = vertex(a, n);
        vertex(b, n);
        vertex(c, n);
        mesh.indices.insert(mesh.indices.end(), {i, i + 1, i + 2});
    }

    void quad(const glm::vec3 &a, const glm::vec3 &b, const glm::vec3 &c, const glm::vec3 &d,
              const glm::vec3 &outward) {
        tri(a, b, c, outward);
        tri(a, c, d, outward);
    }

    // a tapered prism along Y with `sides` faces and elliptical cross-sections
    void prism(float y0, float rx0, float rz0, float y1, float rx1, float rz1, int sides, bool caps) {
        for (int i = 0; i < sides; ++i) {
            float a0 = 6.2831853f * (float)i / (float)sides, a1 = 6.2831853f * (float)(i + 1) / (float)sides;
            glm::vec3 d0(std::cos(a0), 0.0f, std::sin(a0)), d1(std::cos(a1), 0.0f, std::sin(a1));
            glm::vec3 p00(d0.x * rx0, y0, d0.z * rz0), p01(d1.x * rx0, y0, d1.z * rz0);
            glm::vec3 p10(d0.x * rx1, y1, d0.z * rz1), p11(d1.x * rx1, y1, d1.z * rz1);
            glm::vec3 out = glm::normalize(d0 + d1);
            quad(p00, p01, p11, p10, out);
            if (caps) {
                tri(glm::vec3(0, y0, 0), p00, p01, glm::vec3(0, -1, 0));
                tri(glm::vec3(0, y1, 0), p10, p11, glm::vec3(0, 1, 0));
            }
        }
    }

    void box(const glm::vec3 &lo, const glm::vec3 &hi) {
        glm::vec3 c[8];
        for (int i = 0; i < 8; ++i)
            c[i] = glm::vec3(i & 1 ? hi.x : lo.x, i & 2 ? hi.y : lo.y, i & 4 ? hi.z : lo.z);
        quad(c[0], c[2], c[6], c[4], glm::vec3(-1, 0, 0));
        quad(c[1], c[3], c[7], c[5], glm::vec3(1, 0, 0));
        quad(c[0], c[1], c[5], c[4], glm::vec3(0, -1, 0));
        quad(c[2], c[3], c[7], c[6], glm::vec3(0, 1, 0));
        quad(c[0], c[1], c[3], c[2], glm::vec3(0, 0, -1));
        quad(c[4], c[5], c[7], c[6], glm::vec3(0, 0, 1));
    }
};
} // namespace

PropMesh build_greatsword(float length) {
    PropMesh mesh;
    Builder b{mesh};

    const float grip_half = 0.155f;
    const float guard_y   = grip_half + 0.018f;
    const float blade_y0  = guard_y + 0.018f;
    const float pommel    = 0.045f;
    const float tip_y     = std::max(length - grip_half - pommel, blade_y0 + 0.4f);
    const float blade_len = tip_y - blade_y0;

    // blade: a diamond cross-section, tapering to the point
    b.mat = MAT_METAL; b.gloss = 0.75f; b.color = glm::vec3(0.40f, 0.42f, 0.46f);
    struct Station { float t, half_w, half_t; };
    const Station st[] = {
        {0.00f, 0.046f, 0.0085f}, {0.10f, 0.041f, 0.0080f}, {0.72f, 0.031f, 0.0062f},
        {0.92f, 0.021f, 0.0045f}, {1.00f, 0.0f, 0.0f},
    };
    const int n = (int)(sizeof(st) / sizeof(st[0]));
    for (int i = 0; i + 1 < n; ++i) {
        float y0 = blade_y0 + st[i].t * blade_len, y1 = blade_y0 + st[i + 1].t * blade_len;
        for (float sx : {1.0f, -1.0f})
            for (float sz : {1.0f, -1.0f}) {
                glm::vec3 e0(sx * st[i].half_w, y0, 0), e1(sx * st[i + 1].half_w, y1, 0);
                glm::vec3 r0(0, y0, sz * st[i].half_t), r1(0, y1, sz * st[i + 1].half_t);
                b.quad(e0, e1, r1, r0, glm::vec3(sx * 0.2f, 0.0f, sz));
            }
    }
    // a darker fuller down the middle of each flat
    b.color = glm::vec3(0.20f, 0.21f, 0.24f); b.gloss = 0.45f;
    for (float sz : {1.0f, -1.0f}) {
        float y0 = blade_y0 + 0.02f, y1 = blade_y0 + 0.60f * blade_len;
        float z  = sz * 0.0092f;
        b.quad(glm::vec3(-0.009f, y0, z), glm::vec3(0.009f, y0, z),
               glm::vec3(0.005f, y1, sz * 0.0072f), glm::vec3(-0.005f, y1, sz * 0.0072f), glm::vec3(0, 0, sz));
    }

    // crossguard: a bar with slightly flared, downturned ends
    b.color = glm::vec3(0.17f, 0.16f, 0.15f); b.gloss = 0.5f;
    b.box(glm::vec3(-0.115f, guard_y - 0.016f, -0.020f), glm::vec3(0.115f, guard_y + 0.016f, 0.020f));
    for (float sx : {1.0f, -1.0f}) {
        float x0 = sx * 0.115f, x1 = sx * 0.170f;
        b.box(glm::vec3(std::min(x0, x1), guard_y - 0.030f, -0.024f),
              glm::vec3(std::max(x0, x1), guard_y + 0.012f, 0.024f));
    }

    // grip: wrapped leather, slightly waisted
    b.mat = MAT_LEATHER; b.gloss = 0.1f; b.color = glm::vec3(0.15f, 0.085f, 0.045f);
    b.prism(-grip_half, 0.023f, 0.020f, 0.0f, 0.026f, 0.022f, 8, false);
    b.prism(0.0f, 0.026f, 0.022f, grip_half, 0.023f, 0.020f, 8, false);

    // pommel: a faceted counterweight
    b.mat = MAT_METAL; b.gloss = 0.55f; b.color = glm::vec3(0.19f, 0.18f, 0.17f);
    b.prism(-grip_half - pommel * 0.5f, 0.033f, 0.030f, -grip_half, 0.023f, 0.021f, 8, false);
    b.prism(-grip_half - pommel, 0.014f, 0.013f, -grip_half - pommel * 0.5f, 0.033f, 0.030f, 8, true);

    return mesh;
}

PropMesh build_training_dummy() {
    PropMesh mesh;
    Builder b{mesh};
    const float MAT_CLOTH = 1.0f;
    const glm::vec3 wood(0.21f, 0.14f, 0.085f), sack(0.50f, 0.40f, 0.24f), rope(0.30f, 0.23f, 0.13f);

    // Built with +Y up like the sword, then stood on the ground at the end.
    b.mat = MAT_LEATHER; b.gloss = 0.05f; b.color = wood;
    b.box(glm::vec3(-0.42f, 0.0f, -0.06f), glm::vec3(0.42f, 0.09f, 0.06f));   // crossed feet
    b.box(glm::vec3(-0.06f, 0.0f, -0.42f), glm::vec3(0.06f, 0.09f, 0.42f));
    b.prism(0.09f, 0.060f, 0.060f, 1.52f, 0.050f, 0.050f, 6, true);           // post
    b.box(glm::vec3(-0.62f, 1.27f, -0.040f), glm::vec3(0.62f, 1.35f, 0.040f)); // arms

    b.mat = MAT_CLOTH; b.gloss = 0.0f; b.color = sack;
    b.prism(0.80f, 0.19f, 0.15f, 0.98f, 0.25f, 0.19f, 10, true);              // torso sack
    b.prism(0.98f, 0.25f, 0.19f, 1.30f, 0.27f, 0.20f, 10, false);
    b.prism(1.30f, 0.27f, 0.20f, 1.46f, 0.17f, 0.14f, 10, true);
    b.prism(1.50f, 0.10f, 0.10f, 1.60f, 0.15f, 0.15f, 8, true);               // head sack
    b.prism(1.60f, 0.15f, 0.15f, 1.72f, 0.15f, 0.15f, 8, false);
    b.prism(1.72f, 0.15f, 0.15f, 1.80f, 0.08f, 0.08f, 8, true);
    for (float sx : {1.0f, -1.0f})                                            // padded hands
        b.box(glm::vec3(std::min(sx * 0.50f, sx * 0.66f), 1.23f, -0.07f),
              glm::vec3(std::max(sx * 0.50f, sx * 0.66f), 1.39f, 0.07f));

    b.color = rope; b.mat = MAT_LEATHER;
    b.prism(0.955f, 0.258f, 0.198f, 0.995f, 0.262f, 0.202f, 10, false);       // bindings
    b.prism(1.270f, 0.278f, 0.208f, 1.310f, 0.278f, 0.208f, 10, false);
    b.prism(1.470f, 0.110f, 0.110f, 1.510f, 0.110f, 0.110f, 8, false);

    for (SkinnedVertex &v : mesh.vertices) {
        v.position = glm::vec3(v.position.x, -v.position.z, v.position.y);
        v.normal   = glm::vec3(v.normal.x, -v.normal.z, v.normal.y);
    }
    return mesh;
}

PropMesh build_bar(const glm::vec3 &color) {
    PropMesh mesh;
    Builder b{mesh};
    b.mat = 1.0f; b.gloss = 0.0f; b.color = color;
    b.box(glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(1.0f, 0.5f, 1.0f));
    return mesh;
}

PropMesh build_beam() {
    PropMesh mesh;
    Builder b{mesh};
    b.mat = MAT_LEATHER; b.gloss = 0.05f; b.color = glm::vec3(0.21f, 0.14f, 0.085f);
    b.box(glm::vec3(-0.5f, 0.0f, -0.5f), glm::vec3(0.5f, 1.0f, 0.5f));
    return mesh;
}
