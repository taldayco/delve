#include "test_harness.h"
#include "core/gltf_loader.h"
#include "render/skeletal_animation.h"
#include <glm/glm.hpp>
#include <cmath>
#include <string>

static const std::string kCharacterPath =
    std::string(ASSET_DIR) + "/characters/character.glb";

static const GltfSkinnedAsset &character() {
    static GltfSkinnedAsset asset = load_gltf_skinned(kCharacterPath);
    return asset;
}

DELVE_TEST(character_asset_loads) {
    const GltfSkinnedAsset &a = character();
    EXPECT_TRUE(a.ok);
    EXPECT_TRUE(!a.meshes.empty());
    EXPECT_TRUE(!a.meshes[0].vertices.empty());
    EXPECT_TRUE(a.meshes[0].indices.size() % 3 == 0);
    return true;
}

DELVE_TEST(character_asset_skeleton_fits_bone_palette) {
    const GltfSkinnedAsset &a = character();
    EXPECT_TRUE(!a.skeleton.bones.empty());
    EXPECT_TRUE(a.skeleton.bones.size() <= 65);

    int roots = 0;
    for (size_t i = 0; i < a.skeleton.bones.size(); ++i) {
        int parent = a.skeleton.bones[i].parent_index;
        if (parent < 0) {
            ++roots;
            continue;
        }
        EXPECT_TRUE(parent < (int)i);
    }
    EXPECT_TRUE(roots == 1);
    return true;
}

DELVE_TEST(character_asset_skin_binding_is_valid) {
    const GltfSkinnedAsset &a = character();
    int bone_count = (int)a.skeleton.bones.size();
    for (const auto &mesh : a.meshes) {
        for (const auto &v : mesh.vertices) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k) {
                EXPECT_TRUE((int)v.joints[k] < bone_count);
                sum += v.weights[k];
            }
            EXPECT_NEAR(sum, 1.0f, 1e-3f);
        }
    }
    return true;
}

DELVE_TEST(character_asset_is_a_solid_surface) {
    const GltfSkinnedAsset &a = character();

    glm::vec3 lo(1e9f), hi(-1e9f);
    double area = 0.0;
    for (const auto &mesh : a.meshes) {
        for (const auto &v : mesh.vertices) {
            lo = glm::min(lo, v.position);
            hi = glm::max(hi, v.position);
        }
        for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
            const glm::vec3 &p0 = mesh.vertices[mesh.indices[i + 0]].position;
            const glm::vec3 &p1 = mesh.vertices[mesh.indices[i + 1]].position;
            const glm::vec3 &p2 = mesh.vertices[mesh.indices[i + 2]].position;
            area += 0.5 * glm::length(glm::cross(p1 - p0, p2 - p0));
        }
    }

    glm::vec3 extent = hi - lo;
    float tallest = std::max(extent.x, std::max(extent.y, extent.z));
    EXPECT_TRUE(tallest > 0.1f);

    float coverage = (float)area / (tallest * tallest);
    EXPECT_TRUE(coverage > 0.1f);
    return true;
}

DELVE_TEST(character_asset_bind_pose_reproduces_mesh) {
    const GltfSkinnedAsset &a = character();
    int bone_count = (int)a.skeleton.bones.size();

    std::vector<BoneLocalTransform> locals((size_t)bone_count);
    for (int i = 0; i < bone_count; ++i)
        locals[i] = rest_pose_local(a.skeleton.bones[i].local_rest_transform);

    BonePalette palette = compute_bone_palette(a.skeleton, locals);

    float worst = 0.0f;
    for (const auto &mesh : a.meshes) {
        for (const auto &v : mesh.vertices) {
            glm::mat4 skin(0.0f);
            for (int k = 0; k < 4; ++k)
                skin += palette.bones[v.joints[k]] * v.weights[k];
            glm::vec4 skinned = skin * glm::vec4(v.position, 1.0f);
            worst = std::max(worst, glm::length(glm::vec3(skinned) - v.position));
        }
    }
    EXPECT_NEAR(worst, 0.0f, 1e-3f);
    return true;
}
