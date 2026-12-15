#include "test_harness.h"
#include "character/character_builder.h"
#include "core/gltf_loader.h"
#include "render/skeletal_animation.h"
#include "rig.h"
#include <glm/glm.hpp>
#include <cmath>
#include <string>

static const GltfSkeleton &base_skeleton() {
    static GltfSkinnedAsset asset =
        load_gltf_skinned(std::string(ASSET_DIR) + "/characters/character.glb");
    return asset.skeleton;
}

static float signed_volume(const CharacterBuild &b) {
    float v = 0.0f;
    for (size_t i = 0; i + 2 < b.indices.size(); i += 3) {
        const glm::vec3 &p0 = b.vertices[b.indices[i]].position;
        const glm::vec3 &p1 = b.vertices[b.indices[i + 1]].position;
        const glm::vec3 &p2 = b.vertices[b.indices[i + 2]].position;
        v += glm::dot(p0, glm::cross(p1, p2));
    }
    return v / 6.0f;
}

DELVE_TEST(character_builder_every_preset_is_a_valid_skinned_mesh) {
    const GltfSkeleton &skel = base_skeleton();
    EXPECT_TRUE(!skel.bones.empty());

    for (int race = 0; race < (int)Race::Count; ++race) {
        for (float sex : {-1.0f, 0.0f, 1.0f}) {
            for (int hair = 0; hair < (int)HairStyle::Count; ++hair) {
                CharacterParams p;
                apply_race(p, (Race)race);
                p.sex = sex;
                p.hair_style = hair;
                p.hood = (hair % 2) == 0;
                p.cloak_length = hair < 3 ? 0.9f : 0.0f;
                p.armor = sex < 0.0f ? 1.0f : 0.0f;
                p.tunic_length = sex > 0.0f ? 0.0f : 0.8f;
                CharacterBuild b = build_character(skel, p);
                EXPECT_TRUE(b.ok);
                EXPECT_TRUE(!b.vertices.empty());
                EXPECT_TRUE(b.indices.size() % 3 == 0);
                EXPECT_EQ(b.skeleton.bones.size(), skel.bones.size());

                for (uint32_t idx : b.indices) EXPECT_TRUE(idx < b.vertices.size());

                for (const SkinnedVertex &v : b.vertices) {
                    float sum = 0.0f;
                    for (int k = 0; k < 4; ++k) {
                        EXPECT_TRUE(v.joints[k] < skel.bones.size());
                        EXPECT_TRUE(v.weights[k] >= 0.0f);
                        sum += v.weights[k];
                    }
                    EXPECT_NEAR(sum, 1.0f, 1e-3f);
                    EXPECT_NEAR(glm::length(v.normal), 1.0f, 1e-3f);
                    EXPECT_TRUE(std::isfinite(v.position.x) && std::isfinite(v.position.y) &&
                                std::isfinite(v.position.z));
                }
                EXPECT_TRUE(signed_volume(b) > 0.0f);
            }
        }
    }
    return true;
}

DELVE_TEST(character_builder_rest_pose_reproduces_mesh) {
    CharacterParams p;
    apply_race(p, Race::Dwarf);
    CharacterBuild b = build_character(base_skeleton(), p);
    EXPECT_TRUE(b.ok);

    std::vector<BoneLocalTransform> locals(b.skeleton.bones.size());
    for (size_t i = 0; i < locals.size(); ++i)
        locals[i] = rest_pose_local(b.skeleton.bones[i].local_rest_transform);
    BonePalette palette = compute_bone_palette(b.skeleton, locals);

    float worst = 0.0f;
    for (const SkinnedVertex &v : b.vertices) {
        glm::mat4 skin(0.0f);
        for (int k = 0; k < 4; ++k) skin += v.weights[k] * palette.bones[v.joints[k]];
        glm::vec3 moved = glm::vec3(skin * glm::vec4(v.position, 1.0f));
        worst = std::max(worst, glm::length(moved - v.position));
    }
    EXPECT_NEAR(worst, 0.0f, 2e-3f);
    return true;
}

DELVE_TEST(character_builder_stands_on_the_ground) {
    for (int race = 0; race < (int)Race::Count; ++race) {
        CharacterParams p;
        apply_race(p, (Race)race);
        CharacterBuild b = build_character(base_skeleton(), p);
        EXPECT_TRUE(b.ok);
        float lowest = 1e9f;
        for (const SkinnedVertex &v : b.vertices) lowest = std::min(lowest, v.position.y);
        EXPECT_TRUE(lowest > -0.03f);
        EXPECT_TRUE(lowest < 0.03f);
        EXPECT_TRUE(b.root_motion_scale > 0.3f && b.root_motion_scale < 1.5f);
    }
    return true;
}

DELVE_TEST(character_builder_parameters_change_proportions) {
    const GltfSkeleton &skel = base_skeleton();
    CharacterParams human, dwarf, elf;
    apply_race(dwarf, Race::Dwarf);
    apply_race(elf, Race::Elf);
    CharacterBuild h = build_character(skel, human);
    CharacterBuild d = build_character(skel, dwarf);
    CharacterBuild e = build_character(skel, elf);
    EXPECT_TRUE(d.height_m < h.height_m);
    EXPECT_TRUE(e.height_m > h.height_m);
    EXPECT_TRUE(d.root_motion_scale < h.root_motion_scale);

    CharacterParams wide = human;
    wide.shoulder_width = 1.4f;
    CharacterBuild w = build_character(skel, wide);
    auto span = [](const CharacterBuild &b) {
        float m = 0.0f;
        for (const SkinnedVertex &v : b.vertices) m = std::max(m, std::fabs(v.position.x));
        return m;
    };
    EXPECT_TRUE(span(w) > span(h));
    return true;
}

DELVE_TEST(bone_map_resolves_mixamo_spine_chain_and_head) {
    const GltfSkeleton &skel = base_skeleton();
    BoneMap bm = BoneMap::build_from_skeleton(skel);
    auto name = [&](int i) { return i >= 0 ? skel.bones[i].name : std::string(); };
    EXPECT_TRUE(name(bm.hips).find("Hips") != std::string::npos);
    EXPECT_TRUE(bm.spine >= 0 && bm.spine1 >= 0 && bm.chest >= 0);
    EXPECT_TRUE(bm.spine != bm.spine1 && bm.spine1 != bm.chest);
    EXPECT_TRUE(name(bm.chest).find("Spine2") != std::string::npos);
    EXPECT_TRUE(name(bm.head).find("HeadTop") == std::string::npos);
    EXPECT_TRUE(bm.head >= 0 && bm.neck >= 0);
    EXPECT_TRUE(bm.l_upper_arm >= 0 && bm.r_upper_arm >= 0);
    EXPECT_TRUE(bm.l_upper_arm != bm.l_lower_arm);
    EXPECT_TRUE(bm.l_upper_leg >= 0 && bm.l_lower_leg >= 0 && bm.l_foot >= 0);
    return true;
}
