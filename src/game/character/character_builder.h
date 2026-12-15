#pragma once
#include "../../engine/core/gltf_loader.h"
#include <glm/glm.hpp>
#include <cstdint>
#include <vector>

enum class HairStyle : int { Bald, Short, Bob, Long, Topknot, Mohawk, Count };
enum class Race : int { Human, Elf, Dwarf, Orc, Halfling, Goblin, Count };

const char *hair_style_name(HairStyle s);
const char *race_name(Race r);

struct CharacterParams {
    float sex            = 0.0f;
    float height         = 1.0f;
    float weight         = 0.0f;
    float muscle         = 0.3f;

    float head_size      = 1.12f;
    float neck_length    = 1.0f;
    float torso_length   = 1.0f;
    float leg_length     = 1.0f;
    float arm_length     = 1.0f;
    float shoulder_width = 1.0f;
    float hip_width      = 1.0f;
    float limb_thickness = 1.1f;
    float hand_size      = 1.1f;
    float foot_size      = 1.05f;

    float jaw_width      = 1.0f;
    float nose_size      = 1.0f;
    float ear_size       = 1.0f;
    float ear_point      = 0.0f;
    float tusks          = 0.0f;
    float beard          = 0.0f;
    int   hair_style     = (int)HairStyle::Short;

    float sleeve_length  = 1.0f;
    float pant_length    = 1.0f;
    float tunic_length   = 0.6f;
    float boot_height    = 0.55f;
    float glove_length   = 0.45f;
    float cloak_length   = 0.75f;
    float armor          = 0.6f;
    float grime          = 0.7f;
    float wear           = 0.6f;
    bool  hood           = true;

    glm::vec3 skin_color   {0.66f, 0.54f, 0.47f};
    glm::vec3 hair_color   {0.12f, 0.10f, 0.09f};
    glm::vec3 top_color    {0.20f, 0.125f, 0.07f};
    glm::vec3 bottom_color {0.17f, 0.15f, 0.14f};
    glm::vec3 shoe_color   {0.16f, 0.11f, 0.08f};
    glm::vec3 belt_color   {0.22f, 0.16f, 0.09f};
    glm::vec3 cloak_color  {0.13f, 0.145f, 0.17f};
    glm::vec3 metal_color  {0.24f, 0.25f, 0.27f};
};

void apply_race(CharacterParams &p, Race race);

enum class CharacterMaterial : int { Skin = 0, Cloth = 1, Leather = 2, Metal = 3, Hair = 4 };

struct ClothPatch {
    int                        cols = 0;
    int                        rows = 0;
    bool                       wrap = false;
    std::vector<SkinnedVertex> vertices;
    std::vector<uint8_t>       pinned;
    std::vector<float>         follow; // optional per-vertex pull toward the skinned shape, 0..1
    std::vector<uint32_t>      indices;
};

struct CharacterCollider {
    int       joint_a = 0, joint_b = 0;
    glm::vec3 point_a{0.0f}, point_b{0.0f};
    float     radius_a = 0.0f, radius_b = 0.0f;
};

struct CharacterBuild {
    GltfSkeleton               skeleton;
    std::vector<SkinnedVertex> vertices;
    std::vector<uint32_t>      indices;
    std::vector<ClothPatch>        cloth;
    std::vector<CharacterCollider> colliders;
    float                      root_motion_scale = 1.0f;
    float                      height_m          = 0.0f;
    bool                       ok                = false;
};

CharacterBuild build_character(const GltfSkeleton &base, const CharacterParams &params);
