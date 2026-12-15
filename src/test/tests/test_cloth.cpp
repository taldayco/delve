#include "test_harness.h"
#include "character/character_builder.h"
#include "character/character_cloth.h"
#include "character/cloth_sim.h"
#include "core/gltf_loader.h"
#include "render/skeletal_animation.h"
#include <glm/glm.hpp>
#include <cmath>
#include <string>

static ClothTopology sheet_topology(int cols, int rows) {
    ClothTopology t;
    t.cols = cols;
    t.rows = rows;
    t.pinned.assign((size_t)cols * rows, 0);
    for (int c = 0; c < cols; ++c) t.pinned[c] = 1;
    return t;
}

static std::vector<glm::vec3> sheet_rest(int cols, int rows, float spacing) {
    std::vector<glm::vec3> p;
    for (int r = 0; r < rows; ++r)
        for (int c = 0; c < cols; ++c)
            p.push_back({(float)c * spacing, (float)r * spacing, 2.0f});
    return p;
}

static bool all_finite(const std::vector<glm::vec3> &pts) {
    for (const glm::vec3 &p : pts)
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return false;
    return true;
}

DELVE_TEST(cloth_sheet_hangs_from_pins_without_stretching) {
    const int cols = 8, rows = 10;
    ClothSim sim;
    std::vector<glm::vec3> rest = sheet_rest(cols, rows, 0.1f);
    sim.init(sheet_topology(cols, rows), rest);
    EXPECT_TRUE(sim.ready());
    EXPECT_TRUE(sim.link_count() > 0);

    ClothStepParams params;
    params.ground_height = -10.0f;
    for (int i = 0; i < 400; ++i) sim.step(1.0f / 60.0f, rest, {}, params);

    const auto &x = sim.positions();
    EXPECT_TRUE(all_finite(x));
    for (int c = 0; c < cols; ++c) EXPECT_NEAR(glm::length(x[c] - rest[c]), 0.0f, 1e-5f);
    EXPECT_TRUE(sim.max_stretch() < 1.2f);
    EXPECT_TRUE(x[(rows - 1) * cols + 3].z < 2.0f - 0.6f);
    return true;
}

DELVE_TEST(cloth_stays_outside_colliders_and_above_ground) {
    const int cols = 9, rows = 9;
    ClothSim sim;
    std::vector<glm::vec3> rest = sheet_rest(cols, rows, 0.1f);
    sim.init(sheet_topology(cols, rows), rest);

    ClothCollider capsule;
    capsule.a = {-0.5f, 0.15f, 1.6f};
    capsule.b = {1.5f, 0.15f, 1.6f};
    capsule.ra = capsule.rb = 0.2f;

    ClothStepParams params;
    params.ground_height = 1.3f;
    for (int i = 0; i < 400; ++i) sim.step(1.0f / 60.0f, rest, {capsule}, params);

    const auto &x = sim.positions();
    EXPECT_TRUE(all_finite(x));
    for (size_t i = (size_t)cols; i < x.size(); ++i) {
        glm::vec3 ab = capsule.b - capsule.a;
        float t = glm::clamp(glm::dot(x[i] - capsule.a, ab) / glm::dot(ab, ab), 0.0f, 1.0f);
        float dist = glm::length(x[i] - (capsule.a + ab * t));
        EXPECT_TRUE(dist > capsule.ra - 0.01f);
        EXPECT_TRUE(x[i].z > params.ground_height - 0.01f);
    }
    return true;
}

DELVE_TEST(cloth_recovers_when_its_anchor_teleports) {
    const int cols = 6, rows = 6;
    ClothSim sim;
    std::vector<glm::vec3> rest = sheet_rest(cols, rows, 0.1f);
    sim.init(sheet_topology(cols, rows), rest);
    ClothStepParams params;
    params.ground_height = -100.0f;
    for (int i = 0; i < 60; ++i) sim.step(1.0f / 60.0f, rest, {}, params);

    std::vector<glm::vec3> moved = rest;
    for (glm::vec3 &p : moved) p += glm::vec3(50.0f, -30.0f, 4.0f);
    for (int i = 0; i < 120; ++i) sim.step(1.0f / 60.0f, moved, {}, params);

    EXPECT_TRUE(all_finite(sim.positions()));
    EXPECT_TRUE(sim.max_stretch() < 1.2f);
    EXPECT_TRUE(glm::length(sim.positions().back() - moved.back()) < 2.0f);
    return true;
}

DELVE_TEST(character_build_provides_cloth_and_colliders) {
    GltfSkinnedAsset asset =
        load_gltf_skinned(std::string(ASSET_DIR) + "/characters/character.glb");
    CharacterParams p;
    CharacterBuild b = build_character(asset.skeleton, p);
    EXPECT_TRUE(b.ok);
    EXPECT_EQ(b.cloth.size(), (size_t)4);
    EXPECT_TRUE(b.colliders.size() >= 8);
    for (const ClothPatch &patch : b.cloth) {
        EXPECT_EQ(patch.vertices.size(), (size_t)(patch.cols * patch.rows));
        EXPECT_EQ(patch.pinned.size(), patch.vertices.size());
        int pinned = 0;
        for (uint8_t f : patch.pinned) pinned += f;
        EXPECT_TRUE(pinned >= 4);
        EXPECT_TRUE(patch.follow.empty() || patch.follow.size() == patch.vertices.size());
        for (uint32_t idx : patch.indices) EXPECT_TRUE(idx < patch.vertices.size());
    }

    p.cloak_length = 0.0f;
    p.tunic_length = 0.0f;
    p.hood = false;
    EXPECT_TRUE(build_character(asset.skeleton, p).cloth.empty());
    return true;
}

DELVE_TEST(character_cloth_settles_on_the_body) {
    GltfSkinnedAsset asset =
        load_gltf_skinned(std::string(ASSET_DIR) + "/characters/character.glb");
    CharacterBuild b = build_character(asset.skeleton, CharacterParams{});
    EXPECT_TRUE(b.ok);

    std::vector<BoneLocalTransform> locals(b.skeleton.bones.size());
    for (size_t i = 0; i < locals.size(); ++i)
        locals[i] = rest_pose_local(b.skeleton.bones[i].local_rest_transform);
    BonePalette palette = compute_bone_palette(b.skeleton, locals);

    CharacterCloth cloth;
    cloth.init(b);
    EXPECT_TRUE(!cloth.empty());

    ClothStepParams params;
    params.gravity = {0.0f, -9.8f, 0.0f};
    params.up      = {0.0f, 1.0f, 0.0f};
    params.margin  = 0.012f;
    for (int i = 0; i < 240; ++i) cloth.step(1.0f / 60.0f, palette, params);

    EXPECT_TRUE(cloth.max_stretch() < 2.0f);
    for (const SkinnedVertex &v : cloth.vertices()) {
        EXPECT_TRUE(std::isfinite(v.position.x + v.position.y + v.position.z));
        EXPECT_NEAR(glm::length(v.normal), 1.0f, 1e-3f);
        EXPECT_TRUE(v.position.y > -0.01f);
        EXPECT_NEAR(v.weights[0] + v.weights[1] + v.weights[2] + v.weights[3], 0.0f, 1e-6f);
    }
    return true;
}
