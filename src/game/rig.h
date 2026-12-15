#pragma once
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <cstdint>
#include "render/skeletal_animation.h"
#include "combat/combat.h"
#include <vector>
#include <string>
#include <algorithm>

struct Player  {};
struct ActorTag {};

struct Transform {
    float x = 0, y = 0, z = 0;
    float facing = 0;
};

struct Velocity {
    float x = 0, y = 0, z = 0;
};

struct ActorConfig {
    float hip_width      = 0.25f;
    float shoulder_width = 0.35f;
    float leg_len        = 0.366f;
    float shin_len       = 0.332f;
    float torso_len      = 0.520f;
    float neck_len       = 0.104f;
    float head_radius    = 0.042f;
    float arm_len        = 0.270f;
    float forearm_len    = 0.230f;
    float leg_radius     = 0.021f;
    float arm_radius     = 0.017f;
    float torso_radius   = 0.027f;
    float neck_radius    = 0.015f;
    float toe_len        = 0.07f;
};

struct ProceduralGait {
    float phase         = 0.0f;
    float phase_target  = 0.0f;
    float phase_rate    = 0.0f;
    float stride_len    = 0.85f;
    float step_height   = 0.16f;
    float step_duration = 0.25f;
    float move_speed    = 4.0f;
};

struct LegState {
    glm::vec3 foot[2]      = {};
    glm::vec3 prev_foot[2] = {};
    glm::vec3 target[2]    = {};
    float     progress[2]  = {};
    bool      stepping[2]  = {};

    glm::vec3 plant_pos[2] = {};
    bool      planted[2]   = {};

    int       turn_step_queued = -1;

    int       last_step_leg = -1;
};

struct RigState {
    glm::vec3 smooth_velocity{0.0f};
    glm::vec3 velocity_rate{0.0f};

    float chest_lean_x_rate = 0.0f;
    float chest_lean_y_rate = 0.0f;
    float neck_lean_x_rate  = 0.0f;
    float neck_lean_y_rate  = 0.0f;
    float head_lean_x_rate  = 0.0f;
    float head_lean_y_rate  = 0.0f;
    float chest_lean_x = 0.0f;
    float chest_lean_y = 0.0f;
    float neck_lean_x  = 0.0f;
    float neck_lean_y  = 0.0f;
    float head_lean_x  = 0.0f;
    float head_lean_y  = 0.0f;

    float breath_phase    = 0.0f;
    float idle_sway_phase = 0.0f;
    float idle_weight_phase = 0.0f;

    glm::vec3 prev_velocity{0.0f};

    float hip_roll      = 0.0f;
    float hip_roll_rate = 0.0f;
    float hip_bob       = 0.0f;
    float hip_bob_rate  = 0.0f;

    float hip_dip      = 0.0f;
    float hip_dip_rate = 0.0f;

    float hip_tilt      = 0.0f;
    float hip_tilt_rate = 0.0f;

    float look_yaw        = 0.0f;
    float look_pitch      = 0.0f;
    float look_yaw_rate   = 0.0f;
    float look_pitch_rate = 0.0f;

    float visual_facing      = 0.0f;
    float visual_facing_rate = 0.0f;

    float turn_delta       = 0.0f;
    float turn_magnitude   = 0.0f;
    float turn_urgency     = 0.0f;
    bool  in_large_turn    = false;

    float chest_facing      = 0.0f;
    float chest_facing_rate = 0.0f;

    float ground_rate = 0.0f;

    float move_heading = 0.0f;   // where the legs point; the torso twists from here to the aim
    bool  backpedal    = false;  // legs point away from travel, walk cycle plays in reverse
    float body_twist      = 0.0f;
    float body_twist_rate = 0.0f;

    float foot_ik[2]      = {0.0f, 0.0f};
    float foot_ik_rate[2] = {0.0f, 0.0f};
    float pelvis_ik       = 0.0f;
    float pelvis_ik_rate  = 0.0f;
};

struct AnimationConfig {
    static constexpr float ISO_CHAR_HEIGHT_SCALE = 2.4494897f / 12.5f;

    static constexpr float CHARACTER_SCALE = 2.2f;

    static constexpr float WALK_CLIP_SPEED = 1.46f;

    static constexpr float FOOTPRINT_RADIUS = 0.11f;

    static constexpr float DIRECTIONAL_SPEED_SCALE = 0.41f;

    float directional_speed_scale = DIRECTIONAL_SPEED_SCALE;
};

// Where the player is aiming on the ground, from the mouse.
struct AimInput {
    float x = 0.0f, y = 0.0f;
    bool  valid = false;
};

// The weapon when it is lying in the world rather than in the player's hands.
struct WeaponPickup {
    float x = 0.0f, y = 0.0f, z = 0.0f;
    float yaw = 0.0f;
    bool  on_ground = false;
};

// Something the weapon can hit. Sits on an entity with a Transform (its feet).
struct CombatTarget {
    float radius = 0.6f;         // world units
    float height = 3.8f;
    float max_health = 100.0f;
    float health = 100.0f;
    int   last_hit_serial = -1;  // attack that last hit it; one hit per swing
    int   hits = 0;
    float last_damage = 0.0f;
    float flash = 0.0f;          // 1 right after a hit, fades
    float down_time = 0.0f;      // > 0 while knocked over, counts down to getting back up
    float yaw = 0.0f;
    float tilt_x = 0.0f, tilt_y = 0.0f;           // lean (radians) toward world x / y
    float tilt_rate_x = 0.0f, tilt_rate_y = 0.0f;
    float fall_x = 1.0f, fall_y = 0.0f;           // direction it was knocked over
    int   prop = -1;             // renderer prop that draws it

    // A sparring target also carries a CombatState and swings back.
    bool  spars = false;
    float facing = 0.0f;         // where it points its weapon
    float attack_timer = 1.5f;   // seconds until it next attacks
    int   next_attack = 0;
    int   struck_serial = -1;    // its own attack that has already been resolved
    int   weapon_prop = -1, arm_prop = -1;
};

// Props that draw the player's health and stamina over their head.
struct CombatHud {
    int health = -1, health_back = -1, stamina = -1, stamina_back = -1;
};

struct LookAtTarget {
    glm::vec3 position{0.0f};
    float weight = 0.0f;
    bool active = false;
};

struct BoneMap {
    int hips = -1, spine = -1, spine1 = -1, chest = -1;
    int neck = -1, head = -1;
    int l_upper_leg = -1, l_lower_leg = -1, l_foot = -1, l_toe = -1;
    int r_upper_leg = -1, r_lower_leg = -1, r_foot = -1, r_toe = -1;
    int l_upper_arm = -1, l_lower_arm = -1, l_hand = -1;
    int r_upper_arm = -1, r_lower_arm = -1, r_hand = -1;
    int l_shoulder = -1, r_shoulder = -1;
    // [thumb, index, middle, ring, pinky][joint 1..4]; the last joint is the fingertip
    int l_finger[5][4], r_finger[5][4];

    BoneMap() {
        for (int f = 0; f < 5; ++f)
            for (int j = 0; j < 4; ++j) l_finger[f][j] = r_finger[f][j] = -1;
    }

    static BoneMap build_from_skeleton(const GltfSkeleton &skel) {
        BoneMap m;
        auto lower = [](const std::string &s) {
            std::string out = s;
            std::transform(out.begin(), out.end(), out.begin(),
                           [](unsigned char c) { return std::tolower(c); });
            return out;
        };
        auto has = [](const std::string &s, const std::string &sub) {
            return s.find(sub) != std::string::npos;
        };
        auto is_left = [&](const std::string &s) {
            return has(s, "left") || has(s, ".l") || has(s, "_l") || has(s, "l_")
                || has(s, ":left");
        };
        auto is_right = [&](const std::string &s) {
            return has(s, "right") || has(s, ".r") || has(s, "_r") || has(s, "r_")
                || has(s, ":right");
        };

        for (int i = 0; i < (int)skel.bones.size(); ++i) {
            std::string name = lower(skel.bones[i].name);
            size_t colon = name.rfind(':');
            if (colon != std::string::npos) name = name.substr(colon + 1);

            static const char *finger_names[5] = {"thumb", "index", "middle", "ring", "pinky"};
            bool is_finger = false;
            for (int f = 0; f < 5 && !is_finger; ++f) {
                if (!has(name, finger_names[f])) continue;
                is_finger = true;
                char digit = name.empty() ? '0' : name.back();
                if (digit < '1' || digit > '4') break;
                if (is_left(name))       m.l_finger[f][digit - '1'] = i;
                else if (is_right(name)) m.r_finger[f][digit - '1'] = i;
            }
            if (is_finger) continue;

            if (has(name, "hips") || has(name, "pelvis")) {
                m.hips = i;
            } else if ((has(name, "shoulder") || has(name, "clavicle"))) {
                if (is_left(name))  m.l_shoulder = i;
                else if (is_right(name)) m.r_shoulder = i;
            } else if (has(name, "chest") || has(name, "spine2")) {
                m.chest = i;
            } else if (has(name, "spine")) {
                if (has(name, "spine1")) m.spine1 = i;
                else if (m.spine < 0) m.spine = i;
                else m.spine1 = i;
            } else if (has(name, "neck")) {
                m.neck = i;
            } else if (has(name, "head") && !has(name, "end") && !has(name, "top")) {
                m.head = i;
            } else if (has(name, "upleg") || has(name, "thigh") || has(name, "upperleg") || has(name, "upper_leg")) {
                if (is_left(name))  m.l_upper_leg = i;
                else if (is_right(name)) m.r_upper_leg = i;
            } else if ((has(name, "leg") || has(name, "shin") || has(name, "lowerleg") || has(name, "lower_leg"))
                       && !has(name, "up")) {
                if (is_left(name))  m.l_lower_leg = i;
                else if (is_right(name)) m.r_lower_leg = i;
            } else if (has(name, "foot") && !has(name, "toe")) {
                if (is_left(name))  m.l_foot = i;
                else if (is_right(name)) m.r_foot = i;
            } else if (has(name, "toe")) {
                if (is_left(name))  m.l_toe = i;
                else if (is_right(name)) m.r_toe = i;
            } else if (has(name, "uparm") || has(name, "upperarm") || has(name, "upper_arm")) {
                if (is_left(name))  m.l_upper_arm = i;
                else if (is_right(name)) m.r_upper_arm = i;
            } else if (has(name, "forearm") || has(name, "lowerarm") || has(name, "lower_arm")) {
                if (is_left(name))  m.l_lower_arm = i;
                else if (is_right(name)) m.r_lower_arm = i;
            } else if (has(name, "arm")) {
                if (is_left(name))  m.l_upper_arm = i;
                else if (is_right(name)) m.r_upper_arm = i;
            } else if (has(name, "hand") && !has(name, "thumb") && !has(name, "index") && !has(name, "middle") && !has(name, "ring") && !has(name, "pinky")) {
                if (is_left(name))  m.l_hand = i;
                else if (is_right(name)) m.r_hand = i;
            }
        }
        return m;
    }
};

struct SkinnedPose {
    std::vector<BoneLocalTransform> local_transforms;
};
