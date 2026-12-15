#include "render/hybrid_animation.h"
#include "render/anim_math.h"
#include "render/skinned_renderer.h"
#include "rig.h"
#include "input/input.h"
#include "terrain/map_util.h"
#include "game_state.h"
#include <flecs.h>
#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <cmath>
#include <algorithm>

static const AnimationConfig s_anim_cfg{};
static const WeaponDef s_weapon = greatsword_def();
static glm::quat world_rotation(const glm::mat4 &m);
static constexpr int kSwordProp = 0; // the first prop the game registers

static float wrap_angle(float a) {
    while (a >  glm::pi<float>()) a -= glm::two_pi<float>();
    while (a < -glm::pi<float>()) a += glm::two_pi<float>();
    return a;
}

static void player_movement(flecs::world &ecs, InputSystem &input,
                            flecs::entity player) {
    auto *phase = ecs.get<GamePhase>();
    if (!phase || phase->current != GamePhase::Playing) return;
    if (!player.is_alive()) return;

    auto *t    = player.get_mut<Transform>();
    auto *vel  = player.get_mut<Velocity>();
    auto *gait = player.get_mut<ProceduralGait>();
    auto *anim = player.get_mut<RigState>();
    if (!t || !vel || !gait || !anim) return;

    auto &in = input.state();
    float dt = ecs.delta_time();

    auto *combat = player.get_mut<CombatState>();
    if (combat) combat_tick(*combat, s_weapon, dt);
    float move_scale = combat ? combat_move_scale(*combat, s_weapon) : 1.0f;
    if (anim->backpedal) move_scale *= 0.75f;

    float raw_x = 0.0f, raw_y = 0.0f;
    if (in.held[(int)Action::MoveUp])    raw_y -= 1.0f;
    if (in.held[(int)Action::MoveDown])  raw_y += 1.0f;
    if (in.held[(int)Action::MoveLeft])  raw_x -= 1.0f;
    if (in.held[(int)Action::MoveRight]) raw_x += 1.0f;

    float raw_len = sqrtf(raw_x * raw_x + raw_y * raw_y);
    if (raw_len > 1e-6f) { raw_x /= raw_len; raw_y /= raw_len; }

    static constexpr float COS_ISO = 0.70710678118f;
    static constexpr float SIN_ISO = 0.70710678118f;
    float desired_x = ( raw_x * COS_ISO + raw_y * SIN_ISO) * gait->move_speed * move_scale;
    float desired_y = (-raw_x * SIN_ISO + raw_y * COS_ISO) * gait->move_speed * move_scale;

    const float smooth_time = 0.1f;
    anim->smooth_velocity.x = smooth_damp(anim->smooth_velocity.x, desired_x,
                                            &anim->velocity_rate.x, smooth_time, dt);
    anim->smooth_velocity.y = smooth_damp(anim->smooth_velocity.y, desired_y,
                                            &anim->velocity_rate.y, smooth_time, dt);

    vel->x = anim->smooth_velocity.x;
    vel->y = anim->smooth_velocity.y;

    t->x += vel->x * dt;
    t->y += vel->y * dt;

    float spd = sqrtf(vel->x * vel->x + vel->y * vel->y);
    float move_dir = spd > 0.001f ? atan2f(vel->y, vel->x) : t->facing;

    // Facing is the aim: it follows the cursor, at a rate capped by the combat state.
    const auto *aim = player.get<AimInput>();
    const bool aiming = aim && aim->valid;
    if (aiming) {
        float dx = aim->x - t->x, dy = aim->y - t->y;
        if (dx * dx + dy * dy > 0.04f) {
            float max_step = (combat ? combat_turn_rate(*combat, s_weapon) : s_weapon.turn_rate[0]) * dt;
            float delta = wrap_angle(atan2f(dy, dx) - t->facing);
            t->facing = wrap_angle(t->facing + std::clamp(delta, -max_step, max_step));
        }
    } else if (spd > 0.001f) {
        t->facing = move_dir;
    }

    // The legs point along the direction of travel (or directly against it when that is
    // the smaller twist, walking backwards); the torso twists from there to the aim.
    float heading = t->facing;
    if (spd > 0.3f) {
        float rel = fabsf(wrap_angle(move_dir - t->facing));
        anim->backpedal = rel > glm::radians(anim->backpedal ? 80.0f : 100.0f);
        heading = wrap_angle(anim->backpedal ? move_dir + glm::pi<float>() : move_dir);
    } else {
        anim->backpedal = false;
    }
    anim->move_heading = heading;

    float turn_delta = wrap_angle(heading - anim->visual_facing);

    anim->turn_delta     = turn_delta;
    anim->turn_magnitude = fabsf(turn_delta);
    anim->turn_urgency   = anim->turn_magnitude / glm::pi<float>();

    constexpr float TURN_ENTER_RAD = 1.0472f;
    constexpr float TURN_EXIT_RAD  = 0.3491f;
    if (!anim->in_large_turn && anim->turn_magnitude > TURN_ENTER_RAD)
        anim->in_large_turn = true;
    else if (anim->in_large_turn && anim->turn_magnitude < TURN_EXIT_RAD)
        anim->in_large_turn = false;

    constexpr float SMOOTH_MIN = 0.15f;
    constexpr float SMOOTH_MAX = 0.50f;
    float turn_t = std::clamp(anim->turn_urgency, 0.0f, 1.0f);
    float adaptive_smooth = SMOOTH_MIN + (SMOOTH_MAX - SMOOTH_MIN) * turn_t * turn_t;

    anim->visual_facing = smooth_damp_angle(anim->visual_facing, heading,
                                             &anim->visual_facing_rate, adaptive_smooth, dt);

    float chest_smooth = (spd > 0.3f) ? 0.22f : 0.06f;
    anim->chest_facing = smooth_damp_angle(anim->chest_facing, anim->visual_facing,
                                            &anim->chest_facing_rate, chest_smooth, dt);

    if (spd <= 0.001f && !aiming) {
        anim->visual_facing_rate = 0.0f;
        anim->turn_delta     = 0.0f;
        anim->turn_magnitude = 0.0f;
        anim->turn_urgency   = 0.0f;
        anim->in_large_turn  = false;
        anim->chest_facing_rate = 0.0f;
    }

    auto *look = player.get_mut<LookAtTarget>();
    if (look && aiming) {
        look->position = glm::vec3(aim->x, aim->y, t->z);
        look->active = true;
        look->weight = std::min(1.0f, look->weight + dt * 4.0f);
    } else if (look) {
        if (spd > 0.1f) {
            look->position = glm::vec3(t->x + vel->x / spd * 5.0f,
                                       t->y + vel->y / spd * 5.0f,
                                       t->z);
            look->active = true;
            look->weight = std::min(1.0f, look->weight + dt * 4.0f);
        } else {
            look->weight = std::max(0.0f, look->weight - dt * 2.0f);
            if (look->weight < 0.01f) look->active = false;
        }
    }
}

static void actor_grounding(flecs::world &ecs) {
    const auto *map_data = ecs.get<MapData>();
    if (!map_data || map_data->basalt_height.empty()) return;

    const float dt = ecs.delta_time();
    const float radius = AnimationConfig::FOOTPRINT_RADIUS * AnimationConfig::CHARACTER_SCALE;

    ecs.each([&](ActorTag, Transform &t, const ActorConfig &, RigState *rig) {
        float target = footprint_height(*map_data, t.x, t.y, radius);
        if (!rig || dt <= 0.0f || fabsf(target - t.z) > 2.5f) {
            t.z = target;
            if (rig) rig->ground_rate = 0.0f;
            return;
        }
        t.z = smooth_damp(t.z, target, &rig->ground_rate, target > t.z ? 0.04f : 0.08f, dt);
    });
}

static void clip_selection(SkinnedRenderer &skinned_renderer, flecs::entity player) {
    if (!player.is_alive()) return;
    const auto *vel = player.get<Velocity>();
    if (!vel) return;

    float speed = sqrtf(vel->x * vel->x + vel->y * vel->y);

    if (speed < 0.1f)       skinned_renderer.select_clip("idle", 0.35f);
    else if (speed < 5.0f)  skinned_renderer.select_clip("walk", 0.25f);
    else                    skinned_renderer.select_clip("run",  0.3f);
}

static void gait_sync(flecs::world &ecs, SkinnedRenderer &skinned_renderer,
                      flecs::entity player) {
    const auto *map_data = ecs.get<MapData>();
    if (!map_data || map_data->basalt_height.empty()) return;
    if (!player.is_alive()) return;

    float dt = ecs.delta_time();

    auto *t     = player.get_mut<Transform>();
    auto *vel   = player.get_mut<Velocity>();
    auto *gait  = player.get_mut<ProceduralGait>();
    auto *legs  = player.get_mut<LegState>();
    auto *anim  = player.get_mut<RigState>();
    auto *cfg   = player.get_mut<ActorConfig>();
    auto *pose  = player.get_mut<SkinnedPose>();
    if (!t || !vel || !gait || !legs || !anim || !cfg || !pose) return;

    skinned_renderer.update_mixer(dt);
    skinned_renderer.sample_pose(*pose);

    float speed = sqrtf(vel->x * vel->x + vel->y * vel->y);

    float ref_speed = AnimationConfig::WALK_CLIP_SPEED * AnimationConfig::CHARACTER_SCALE *
                      skinned_renderer.debug_uniform_scale * skinned_renderer.root_motion_scale();
    if (speed > 0.1f && ref_speed > 0.01f) {
        float clip_speed = speed / ref_speed;
        clip_speed = std::clamp(clip_speed, 0.5f, 2.0f);
        skinned_renderer.set_playback_speed(anim->backpedal ? -clip_speed : clip_speed);
    } else {
        skinned_renderer.set_playback_speed(1.0f);
    }

    float fwd_x = cosf(t->facing), fwd_y = sinf(t->facing);
    float vel_dx = speed > 0.001f ? vel->x / speed : fwd_x;
    float vel_dy = speed > 0.001f ? vel->y / speed : fwd_y;

    float turn_urgency = anim->turn_urgency;

    float vf_fwd_x = cosf(anim->visual_facing);
    float vf_fwd_y = sinf(anim->visual_facing);

    float turn_blend = turn_urgency * 0.7f;
    float step_dx = vel_dx * (1.0f - turn_blend) + vf_fwd_x * turn_blend;
    float step_dy = vel_dy * (1.0f - turn_blend) + vf_fwd_y * turn_blend;
    float step_len = sqrtf(step_dx * step_dx + step_dy * step_dy);
    if (step_len > 0.001f) { step_dx /= step_len; step_dy /= step_len; }
    else { step_dx = vf_fwd_x; step_dy = vf_fwd_y; }

    constexpr float SWING_RATE = 2.7f;

    float dir_scale = 1.0f;
    if (speed > 0.01f) {
        float dx = vel->x / speed;
        float dy = vel->y / speed;
        float iso_align = fabsf(dx + dy) * 0.7071f;
        dir_scale = 1.0f + iso_align * s_anim_cfg.directional_speed_scale;
    }
    gait->phase += speed * dt * SWING_RATE * dir_scale;

    float step_rght_x = -step_dy, step_rght_y = step_dx;
    float hip_sign[2] = { -1.0f, 1.0f };

    StepTiming timing = gait_step_timing(speed, gait->move_speed,
                                         gait->step_duration, turn_urgency);
    float adaptive_duration = timing.adaptive_duration;
    float speed_factor      = timing.speed_factor;

    if (turn_urgency > 0.4f && !legs->stepping[0] && !legs->stepping[1]) {
        float behind[2];
        for (int i = 0; i < 2; ++i) {
            float fx = legs->foot[i].x - t->x;
            float fy = legs->foot[i].y - t->y;
            behind[i] = fx * step_dx + fy * step_dy;
        }
        legs->turn_step_queued = (behind[0] < behind[1]) ? 0 : 1;
    }
    if (turn_urgency <= 0.4f && legs->turn_step_queued >= 0
        && !legs->stepping[0] && !legs->stepping[1]) {
        legs->turn_step_queued = -1;
    }

    for (int leg = 0; leg < 2; ++leg) {
        int other_leg = 1 - leg;

        float hip_x = t->x + step_rght_x * hip_sign[leg] * cfg->hip_width;
        float hip_y = t->y + step_rght_y * hip_sign[leg] * cfg->hip_width;

        float half_stride = gait->stride_len * 0.5f;
        float center_off = half_stride * speed_factor;
        float center_x = hip_x + step_dx * center_off;
        float center_y = hip_y + step_dy * center_off;

        if (!legs->stepping[leg]) {
            float dx   = legs->foot[leg].x - center_x;
            float dy   = legs->foot[leg].y - center_y;
            float dist = sqrtf(dx * dx + dy * dy);

            bool other_planted = !legs->stepping[other_leg];
            float trigger_dist = gait_trigger_distance(half_stride, speed_factor);
            bool turn_blocked = (turn_urgency > 0.4f
                                 && legs->turn_step_queued >= 0
                                 && legs->turn_step_queued != leg);
            if (dist > trigger_dist && other_planted && !turn_blocked) {
                legs->stepping[leg]  = true;
                legs->progress[leg]  = 0.0f;
                legs->prev_foot[leg] = legs->foot[leg];
                if (legs->turn_step_queued == leg)
                    legs->turn_step_queued = -1;

                float step_travel = speed * adaptive_duration;
                float target_off  = (half_stride + step_travel * 0.75f) * speed_factor;
                float tgt_x = hip_x + step_dx * target_off;
                float tgt_y = hip_y + step_dy * target_off;

                float tgt_lat = (tgt_x - t->x) * step_rght_x + (tgt_y - t->y) * step_rght_y;
                if ((hip_sign[leg] < 0 && tgt_lat > 0.02f) || (hip_sign[leg] > 0 && tgt_lat < -0.02f)) {
                    tgt_x -= step_rght_x * (tgt_lat - hip_sign[leg] * 0.05f);
                    tgt_y -= step_rght_y * (tgt_lat - hip_sign[leg] * 0.05f);
                }

                float tgt_z = footprint_height(*map_data, tgt_x, tgt_y, cfg->leg_radius);
                legs->target[leg]    = {tgt_x, tgt_y, tgt_z};
            }
        }

        if (legs->stepping[leg]) {
            legs->progress[leg] += dt / adaptive_duration;
            float progress = std::min(legs->progress[leg], 1.0f);

            legs->foot[leg] = gait_foot_arc(legs->prev_foot[leg], legs->target[leg],
                                            progress, gait->step_height);

            if (legs->progress[leg] >= 1.0f) {
                legs->stepping[leg] = false;
                legs->foot[leg]     = legs->target[leg];
                legs->plant_pos[leg] = legs->target[leg];
                legs->planted[leg]   = true;
            }
        }
    }

    for (int leg = 0; leg < 2; ++leg) {
        if (!legs->stepping[leg]) {
            float ground_z = footprint_height(*map_data,
                                legs->foot[leg].x, legs->foot[leg].y, cfg->leg_radius);
            legs->foot[leg].z = ground_z;
        }
    }

    for (int leg = 0; leg < 2; ++leg) {
        if (legs->stepping[leg] || legs->stepping[1 - leg]) continue;
        float lat = (legs->foot[leg].x - t->x) * step_rght_x
                  + (legs->foot[leg].y - t->y) * step_rght_y;
        bool crossed = (hip_sign[leg] < 0) ? (lat > 0.02f) : (lat < -0.02f);
        if (crossed) {
            legs->stepping[leg] = true;
            legs->progress[leg] = 0.0f;
            legs->prev_foot[leg] = legs->foot[leg];
            float c_hip_x = t->x + step_rght_x * hip_sign[leg] * cfg->hip_width;
            float c_hip_y = t->y + step_rght_y * hip_sign[leg] * cfg->hip_width;
            float step_travel = speed * adaptive_duration;
            float target_off  = (gait->stride_len * 0.5f + step_travel * 0.75f) * speed_factor;
            float tgt_x = c_hip_x + step_dx * target_off;
            float tgt_y = c_hip_y + step_dy * target_off;
            legs->target[leg] = {tgt_x, tgt_y,
                footprint_height(*map_data, tgt_x, tgt_y, cfg->leg_radius)};
        }
    }

    float max_horiz = gait->stride_len * 0.9f;
    for (int leg = 0; leg < 2; ++leg) {
        float hip_x = t->x + step_rght_x * hip_sign[leg] * cfg->hip_width;
        float hip_y = t->y + step_rght_y * hip_sign[leg] * cfg->hip_width;

        if (!legs->stepping[leg]) {
            if (legs->planted[leg]) {
                legs->foot[leg].x = legs->plant_pos[leg].x;
                legs->foot[leg].y = legs->plant_pos[leg].y;
            }
            float dx = legs->foot[leg].x - hip_x;
            float dy = legs->foot[leg].y - hip_y;
            float hd = sqrtf(dx * dx + dy * dy);
            if (hd > max_horiz) {
                if (!legs->stepping[1 - leg]) {
                    legs->stepping[leg]  = true;
                    legs->progress[leg]  = 0.0f;
                    legs->prev_foot[leg] = legs->foot[leg];
                    float step_travel = speed * adaptive_duration;
                    float target_off  = (gait->stride_len * 0.5f + step_travel * 0.75f) * speed_factor;
                    float tgt_x = hip_x + step_dx * target_off;
                    float tgt_y = hip_y + step_dy * target_off;
                    legs->target[leg] = {tgt_x, tgt_y,
                        footprint_height(*map_data, tgt_x, tgt_y, cfg->leg_radius)};
                } else {
                    float s = max_horiz / hd;
                    legs->foot[leg].x = hip_x + dx * s;
                    legs->foot[leg].y = hip_y + dy * s;
                    legs->plant_pos[leg] = legs->foot[leg];
                }
            }
        } else if (legs->progress[leg] < 0.4f) {
            float tdx = legs->target[leg].x - hip_x;
            float tdy = legs->target[leg].y - hip_y;
            float th  = sqrtf(tdx * tdx + tdy * tdy);
            if (th > max_horiz) {
                float step_travel = speed * adaptive_duration;
                float target_off  = (gait->stride_len * 0.5f
                                    + step_travel * 0.75f) * speed_factor;
                legs->target[leg].x = hip_x + step_dx * target_off;
                legs->target[leg].y = hip_y + step_dy * target_off;
                legs->target[leg].z = footprint_height(*map_data,
                                        legs->target[leg].x,
                                        legs->target[leg].y, cfg->leg_radius);
            }
        }
    }
}

static void additive_layer(flecs::world &ecs, SkinnedRenderer &skinned_renderer,
                           flecs::entity player) {
    if (!player.is_alive()) return;

    auto *pose = player.get_mut<SkinnedPose>();
    auto *t    = player.get<Transform>();
    auto *vel  = player.get<Velocity>();
    auto *cfg  = player.get<ActorConfig>();
    auto *gait = player.get<ProceduralGait>();
    auto *legs = player.get<LegState>();
    auto *anim = player.get_mut<RigState>();
    if (!pose || !t || !vel || !cfg || !gait || !anim) return;

    const BoneMap &bm = skinned_renderer.get_bone_map();
    int n = (int)pose->local_transforms.size();
    if (n == 0) return;
    float dt = ecs.delta_time();

    float speed   = sqrtf(vel->x * vel->x + vel->y * vel->y);

    float walk_blend = std::min(1.0f, speed / (gait->move_speed * 0.3f));
    float turn_urgency = std::min(1.0f, fabsf(anim->visual_facing_rate) / 10.0f);

    if (legs && bm.hips >= 0 && bm.hips < n) {
        float avg_foot_z = (legs->foot[0].z + legs->foot[1].z) * 0.5f;
        float terrain_delta = avg_foot_z - t->z;
        pose->local_transforms[bm.hips].translation.y += terrain_delta * 0.5f;
    }

    if (legs && bm.hips >= 0 && bm.hips < n) {
        float foot_diff = legs->foot[0].z - legs->foot[1].z;
        float max_tilt = glm::radians(8.0f);
        float hip_tilt_target = std::clamp(
            atan2f(foot_diff, cfg->hip_width * 2.0f),
            -max_tilt, max_tilt);
        anim->hip_tilt = smooth_damp(anim->hip_tilt, hip_tilt_target,
                                      &anim->hip_tilt_rate, 0.06f, dt);

        glm::quat tilt_rot = glm::angleAxis(anim->hip_tilt, glm::vec3(0.f, 0.f, 1.f));
        additive_rotation(pose->local_transforms[bm.hips], tilt_rot, 1.0f);
    }

    {
        float target_hip_roll = sinf(gait->phase) * 0.06f * walk_blend;
        anim->hip_roll = smooth_damp(anim->hip_roll, target_hip_roll,
                                      &anim->hip_roll_rate, 0.04f, dt);
        if (bm.hips >= 0 && bm.hips < n) {
            glm::quat roll_rot = glm::angleAxis(anim->hip_roll, glm::vec3(0.f, 0.f, 1.f));
            additive_rotation(pose->local_transforms[bm.hips], roll_rot, 1.0f);
        }
    }

    {
        float bob_blend = walk_blend * (1.0f - turn_urgency * 0.7f);
        float target_hip_bob = fabsf(sinf(gait->phase)) * 0.018f * bob_blend;
        anim->hip_bob = smooth_damp(anim->hip_bob, target_hip_bob,
                                     &anim->hip_bob_rate, 0.03f, dt);

        float step_dip_target = 0.0f;
        if (legs) {
            float leg_height_dip = cfg->leg_len + cfg->shin_len;
            float base_peak = leg_height_dip * 0.07f;
            float turn_amp = 1.0f + turn_urgency * 0.5f;
            float peak = base_peak * turn_amp * walk_blend;

            for (int i = 0; i < 2; ++i) {
                if (legs->stepping[i]) {
                    float p = legs->progress[i];
                    float dip = peak * 4.0f * p * (1.0f - p);
                    step_dip_target = std::max(step_dip_target, dip);
                }
            }
        }
        anim->hip_dip = smooth_damp(anim->hip_dip, step_dip_target,
                                     &anim->hip_dip_rate, 0.025f, dt);

        float hip_z_offset = anim->hip_bob - anim->hip_dip;
        if (bm.hips >= 0 && bm.hips < n) {

            additive_translation(pose->local_transforms[bm.hips],
                                 glm::vec3(0.f, hip_z_offset, 0.f), 1.0f);
        }
    }

    {
        glm::vec3 cur_vel(vel->x, vel->y, 0.0f);
        glm::vec3 accel = (dt > 1e-6f) ? ((cur_vel - anim->prev_velocity) / dt)
                                       : glm::vec3(0.0f);
        anim->prev_velocity = cur_vel;

        float accel_len = glm::length(accel);
        const float max_lean = glm::radians(8.0f);
        float lean_factor = std::min(accel_len * 0.015f, max_lean);

        glm::vec3 lean_dir{0.0f};
        if (accel_len > 0.01f)
            lean_dir = glm::normalize(accel);

        float target_lean_x = lean_dir.x * lean_factor;
        float target_lean_y = lean_dir.y * lean_factor;

        float fwd_x = cosf(anim->visual_facing), fwd_y = sinf(anim->visual_facing);
        float speed_blend = std::min(1.0f, speed / gait->move_speed);
        float fwd_lean = speed_blend * glm::radians(2.5f);
        target_lean_x += fwd_x * fwd_lean;
        target_lean_y += fwd_y * fwd_lean;

        anim->chest_lean_x = smooth_damp(anim->chest_lean_x, target_lean_x,
                                           &anim->chest_lean_x_rate, 0.05f, dt);
        anim->chest_lean_y = smooth_damp(anim->chest_lean_y, target_lean_y,
                                           &anim->chest_lean_y_rate, 0.05f, dt);
        anim->neck_lean_x = smooth_damp(anim->neck_lean_x, anim->chest_lean_x * 0.7f,
                                         &anim->neck_lean_x_rate, 0.08f, dt);
        anim->neck_lean_y = smooth_damp(anim->neck_lean_y, anim->chest_lean_y * 0.7f,
                                         &anim->neck_lean_y_rate, 0.08f, dt);
        anim->head_lean_x = smooth_damp(anim->head_lean_x, anim->chest_lean_x * 0.5f,
                                         &anim->head_lean_x_rate, 0.12f, dt);
        anim->head_lean_y = smooth_damp(anim->head_lean_y, anim->chest_lean_y * 0.5f,
                                         &anim->head_lean_y_rate, 0.12f, dt);

        auto apply_lean_rot = [&](int bone_idx, float lx, float ly) {
            if (bone_idx < 0 || bone_idx >= n) return;

            float lean_mag = sqrtf(lx * lx + ly * ly);
            if (lean_mag < 1e-5f) return;

            float rel_fwd = lx * cosf(anim->visual_facing) + ly * sinf(anim->visual_facing);
            float rel_rght = -lx * sinf(anim->visual_facing) + ly * cosf(anim->visual_facing);

            glm::quat lean_q = glm::angleAxis(rel_fwd, glm::vec3(1.f, 0.f, 0.f))
                             * glm::angleAxis(-rel_rght, glm::vec3(0.f, 0.f, 1.f));
            additive_rotation(pose->local_transforms[bone_idx], lean_q, 1.0f);
        };

        apply_lean_rot(bm.chest, anim->chest_lean_x, anim->chest_lean_y);
        apply_lean_rot(bm.neck,  anim->neck_lean_x,  anim->neck_lean_y);
        apply_lean_rot(bm.head,  anim->head_lean_x,  anim->head_lean_y);
    }

    {
        float lag_angle = anim->visual_facing - anim->chest_facing;
        while (lag_angle >  glm::pi<float>()) lag_angle -= glm::two_pi<float>();
        while (lag_angle < -glm::pi<float>()) lag_angle += glm::two_pi<float>();

        if (bm.chest >= 0 && bm.chest < n) {
            float lag_rot = lag_angle * 0.25f;
            glm::quat chest_lag = glm::angleAxis(lag_rot, glm::vec3(0.f, 1.f, 0.f));
            additive_rotation(pose->local_transforms[bm.chest], chest_lag, 1.0f);
        }
    }

    {
        float idle_blend = 1.0f - std::min(1.0f, speed / 0.2f);

        anim->breath_phase += dt * glm::two_pi<float>() * 0.6f;
        float breath_offset = sinf(anim->breath_phase) * 0.008f * idle_blend;
        if (bm.chest >= 0 && bm.chest < n) {
            additive_translation(pose->local_transforms[bm.chest],
                                 glm::vec3(0.f, breath_offset, 0.f), 1.0f);
        }

        anim->idle_sway_phase += dt * glm::two_pi<float>() * 0.15f;
        float idle_sway = sinf(anim->idle_sway_phase) * 0.01f * idle_blend;
        if (bm.hips >= 0 && bm.hips < n) {

            glm::quat sway_q = glm::angleAxis(idle_sway, glm::vec3(0.f, 0.f, 1.f));
            additive_rotation(pose->local_transforms[bm.hips], sway_q, 1.0f);
        }

        if (idle_blend > 0.1f) {
            anim->idle_weight_phase += dt * glm::two_pi<float>() * 0.3f;
            float weight_shift = sinf(anim->idle_weight_phase);
            float hip_shift_angle = weight_shift * 0.04f * idle_blend;

            if (bm.hips >= 0 && bm.hips < n) {
                glm::quat shift_q = glm::angleAxis(hip_shift_angle, glm::vec3(0.f, 0.f, 1.f));
                additive_rotation(pose->local_transforms[bm.hips], shift_q, 1.0f);

                float weight_dip = (1.0f - fabsf(weight_shift)) * 0.012f * idle_blend;
                additive_translation(pose->local_transforms[bm.hips],
                                     glm::vec3(0.f, -weight_dip, 0.f), 1.0f);
            }
            if (bm.chest >= 0 && bm.chest < n) {
                glm::quat counter_q = glm::angleAxis(-hip_shift_angle * 0.3f, glm::vec3(0.f, 0.f, 1.f));
                additive_rotation(pose->local_transforms[bm.chest], counter_q, 1.0f);
            }
        }
    }
}

static void look_at(flecs::world &ecs, SkinnedRenderer &skinned_renderer,
                    flecs::entity player) {
    if (!player.is_alive()) return;

    float dt = ecs.delta_time();
    auto *pose = player.get_mut<SkinnedPose>();
    auto *t    = player.get<Transform>();
    auto *look = player.get<LookAtTarget>();
    auto *anim = player.get_mut<RigState>();
    if (!pose || !t || !look || !anim) return;

    const BoneMap &bm = skinned_renderer.get_bone_map();
    int n = (int)pose->local_transforms.size();

    if (!look->active && anim->look_yaw == 0.0f && anim->look_pitch == 0.0f)
        return;

    glm::vec3 head_pos(t->x, t->y, t->z);
    glm::vec3 to_target = look->position - head_pos;
    float horiz_dist = sqrtf(to_target.x * to_target.x + to_target.y * to_target.y);

    float target_yaw = 0.0f, target_pitch = 0.0f;
    if (horiz_dist > 0.01f) {
        float abs_yaw = atan2f(to_target.y, to_target.x);
        target_yaw = abs_yaw - t->facing;
        while (target_yaw >  glm::pi<float>()) target_yaw -= glm::two_pi<float>();
        while (target_yaw < -glm::pi<float>()) target_yaw += glm::two_pi<float>();
        target_pitch = atan2f(to_target.z, horiz_dist);
    }

    float max_yaw   = glm::radians(70.0f);
    float max_pitch = glm::radians(30.0f);
    target_yaw   = std::clamp(target_yaw,   -max_yaw,   max_yaw);
    target_pitch = std::clamp(target_pitch, -max_pitch, max_pitch);
    target_yaw   *= look->weight;
    target_pitch *= look->weight;

    anim->look_yaw = smooth_damp(anim->look_yaw, target_yaw,
                                   &anim->look_yaw_rate, 0.08f, dt);
    anim->look_pitch = smooth_damp(anim->look_pitch, target_pitch,
                                     &anim->look_pitch_rate, 0.08f, dt);

    struct LookEntry { int bone; float yaw_frac; float pitch_frac; };
    LookEntry entries[] = {
        { bm.head,  0.6f, 0.6f },
        { bm.neck,  0.3f, 0.3f },
        { bm.chest, 0.1f, 0.1f },
    };
    for (auto &e : entries) {
        if (e.bone < 0 || e.bone >= n) continue;
        float yaw   = anim->look_yaw   * e.yaw_frac;
        float pitch = anim->look_pitch  * e.pitch_frac;

        glm::quat look_q = glm::angleAxis(yaw, glm::vec3(0.f, 1.f, 0.f))
                         * glm::angleAxis(pitch, glm::vec3(1.f, 0.f, 0.f));
        additive_rotation(pose->local_transforms[e.bone], look_q, 1.0f);
    }
}

static glm::quat world_rotation(const glm::mat4 &m) {
    glm::mat3 r(glm::normalize(glm::vec3(m[0])), glm::normalize(glm::vec3(m[1])),
                glm::normalize(glm::vec3(m[2])));
    return glm::normalize(glm::quat_cast(r));
}

// Works in "visual" space: unsquashed, z measured from the player's ground height.
static void apply_foot_ik(flecs::world &ecs, SkinnedRenderer &skinned_renderer,
                          const Transform &t, RigState &rig,
                          std::vector<BoneLocalTransform> &locals,
                          const glm::mat4 &visual_root, float s) {
    const auto *map = ecs.get<MapData>();
    const auto &skel = skinned_renderer.get_skeleton();
    const BoneMap &bm = skinned_renderer.get_bone_map();
    const int n = (int)std::min(locals.size(), skel.bones.size());
    const int upper[2] = {bm.l_upper_leg, bm.r_upper_leg};
    const int lower[2] = {bm.l_lower_leg, bm.r_lower_leg};
    const int foot[2]  = {bm.l_foot, bm.r_foot};
    const int toe[2]   = {bm.l_toe, bm.r_toe};
    const int root_bone = skel.root_bone_index;

    auto reset = [&]() {
        rig.foot_ik[0] = rig.foot_ik[1] = rig.pelvis_ik = 0.0f;
        rig.foot_ik_rate[0] = rig.foot_ik_rate[1] = rig.pelvis_ik_rate = 0.0f;
    };
    if (!map || map->column_lookup.empty() || root_bone < 0 || root_bone >= n) { reset(); return; }
    for (int i = 0; i < 2; ++i)
        if (upper[i] < 0 || lower[i] < 0 || foot[i] < 0 ||
            upper[i] >= n || lower[i] >= n || foot[i] >= n) { reset(); return; }

    const float dt = ecs.delta_time();
    const float squash = AnimationConfig::ISO_CHAR_HEIGHT_SCALE;
    const float max_up = 0.42f * s, max_down = 0.30f * s;

    BonePalette pal = compute_bone_palette(skel, locals, visual_root);
    auto global = [&](int b) { return pal.bones[b] * glm::inverse(skel.bones[b].inverse_bind_matrix); };

    float wanted[2] = {0.0f, 0.0f};
    float planted[2] = {0.0f, 0.0f};
    for (int i = 0; i < 2; ++i) {
        glm::vec3 ankle(global(foot[i])[3]);
        float rest_h = glm::inverse(skel.bones[foot[i]].inverse_bind_matrix)[3].y * s;
        float h = ground_height(*map, ankle.x, ankle.y);
        if (toe[i] >= 0 && toe[i] < n) {
            glm::vec3 tp(global(toe[i])[3]);
            h = std::max(h, ground_height(*map, tp.x, tp.y));
            glm::vec3 tip = tp + (tp - ankle) * 0.6f;
            h = std::max(h, ground_height(*map, tip.x, tip.y));
        }
        float g = (h - t.z) / squash;
        planted[i] = 1.0f - glm::smoothstep(0.03f * s, 0.14f * s, ankle.z - rest_h);
        wanted[i] = g > 0.0f ? std::min(g, max_up) : std::max(g, -max_down) * planted[i];
        if (g > max_up * 2.5f) wanted[i] = 0.0f; // a wall, not a step
    }

    float pelvis_target = std::min(0.0f, std::min(wanted[0], wanted[1]));
    if (dt > 0.0f) {
        for (int i = 0; i < 2; ++i)
            rig.foot_ik[i] = smooth_damp(rig.foot_ik[i], wanted[i], &rig.foot_ik_rate[i],
                                         wanted[i] > rig.foot_ik[i] ? 0.05f : 0.09f, dt);
        rig.pelvis_ik = smooth_damp(rig.pelvis_ik, pelvis_target, &rig.pelvis_ik_rate, 0.12f, dt);
    }
    for (int i = 0; i < 2; ++i)
        if (!std::isfinite(rig.foot_ik[i])) { reset(); return; }
    if (!std::isfinite(rig.pelvis_ik)) { reset(); return; }

    const float pelvis = glm::clamp(rig.pelvis_ik, -max_down, 0.0f);
    if (fabsf(pelvis) > 1e-5f) {
        glm::mat3 armature(skel.armature_transform);
        locals[root_bone].translation += glm::inverse(armature) * glm::vec3(0.0f, pelvis / s, 0.0f);
    }
    const glm::vec3 shift(0.0f, 0.0f, pelvis);
    const glm::vec3 forward = glm::normalize(glm::vec3(visual_root * glm::vec4(0.f, 0.f, 1.f, 0.f)));

    for (int i = 0; i < 2; ++i) {
        float offset = rig.foot_ik[i] - pelvis;
        if (fabsf(offset) < 1e-4f * s) continue;

        glm::mat4 gu = global(upper[i]), gl = global(lower[i]), gf = global(foot[i]);
        glm::vec3 hip = glm::vec3(gu[3]) + shift;
        glm::vec3 knee = glm::vec3(gl[3]) + shift;
        glm::vec3 ankle = glm::vec3(gf[3]) + shift;
        glm::vec3 target = ankle + glm::vec3(0.0f, 0.0f, offset);

        glm::vec3 side = glm::cross(forward, glm::vec3(0.f, 0.f, 1.f));
        TwoBoneIK ik = solve_two_bone_ik(hip, knee, ankle, target, side);

        glm::quat qu = world_rotation(gu), ql = world_rotation(gl), qf = world_rotation(gf);
        locals[upper[i]].rotation = glm::normalize(locals[upper[i]].rotation * glm::inverse(qu) * ik.upper_delta * qu);
        locals[lower[i]].rotation = glm::normalize(locals[lower[i]].rotation * glm::inverse(ql) * ik.lower_delta * ql);
        glm::quat new_lower = ik.upper_delta * ik.lower_delta * ql;
        locals[foot[i]].rotation = glm::normalize(glm::inverse(new_lower) * qf);
    }
}

// Twists the torso from the legs' heading to the aim, and when armed puts both hands on
// the weapon. The weapon's pose comes from the combat state, not from an animation clip:
// the arms are solved to reach it. Works in visual space (see apply_foot_ik).
static bool apply_combat_pose(SkinnedRenderer &skinned_renderer, const Transform &t, RigState &rig,
                              const CombatState *combat, std::vector<BoneLocalTransform> &locals,
                              const glm::mat4 &visual_root, float s, float dt, glm::mat4 &weapon_out) {
    const auto &skel = skinned_renderer.get_skeleton();
    const BoneMap &bm = skinned_renderer.get_bone_map();
    const int n = (int)std::min(locals.size(), skel.bones.size());

    WeaponPose pose;
    float blend = 0.0f;
    if (combat) {
        pose  = combat_weapon_pose(*combat);
        blend = combat->armed_blend;
    }

    float aim_twist = std::clamp(wrap_angle(t.facing - rig.visual_facing), -1.9f, 1.9f);
    float twist_target = aim_twist + pose.twist * blend;
    rig.body_twist = dt > 0.0f ? smooth_damp(rig.body_twist, twist_target, &rig.body_twist_rate, 0.05f, dt)
                               : twist_target;
    if (!std::isfinite(rig.body_twist)) { rig.body_twist = 0.0f; rig.body_twist_rate = 0.0f; }
    const float lean = pose.lean * blend;

    struct Share { int bone; float twist, lean; };
    const Share spine[] = {{bm.spine, 0.30f, 0.35f}, {bm.spine1, 0.30f, 0.35f},
                           {bm.chest, 0.30f, 0.30f}, {bm.neck, 0.10f, 0.0f}};
    for (const Share &sh : spine) {
        if (sh.bone < 0 || sh.bone >= n) continue;
        glm::quat q = glm::angleAxis(rig.body_twist * sh.twist, glm::vec3(0.f, 1.f, 0.f))
                    * glm::angleAxis(lean * sh.lean, glm::vec3(1.f, 0.f, 0.f));
        additive_rotation(locals[sh.bone], q, 1.0f);
    }

    const int upper[2] = {bm.l_upper_arm, bm.r_upper_arm};
    const int lower[2] = {bm.l_lower_arm, bm.r_lower_arm};
    const int hand[2]  = {bm.l_hand, bm.r_hand};
    if (blend < 0.01f) return false;
    for (int i = 0; i < 2; ++i)
        if (upper[i] < 0 || lower[i] < 0 || hand[i] < 0 || upper[i] >= n || lower[i] >= n || hand[i] >= n)
            return false;

    constexpr float kFacingOffset = glm::half_pi<float>();
    const float k = skinned_renderer.character_height() > 0.1f ? skinned_renderer.character_height() / 1.78f : 1.0f;
    const glm::mat4 aim_frame = glm::translate(glm::mat4(1.f), glm::vec3(t.x, t.y, 0.0f))
                              * glm::rotate(glm::mat4(1.f), t.facing + kFacingOffset, glm::vec3(0.f, 0.f, 1.f))
                              * glm::rotate(glm::mat4(1.f), glm::radians(90.0f), glm::vec3(1.f, 0.f, 0.f))
                              * glm::scale(glm::mat4(1.f), glm::vec3(s));
    const glm::mat3 aim_rot = glm::mat3(aim_frame) / s;

    glm::vec3 grip = glm::vec3(aim_frame * glm::vec4(pose.grip * k, 1.0f));
    glm::vec3 dir  = glm::normalize(aim_rot * pose.dir);
    glm::vec3 edge = glm::normalize(aim_rot * pose.edge);

    BonePalette pal = compute_bone_palette(skel, locals, visual_root);
    auto global = [&](int b) { return pal.bones[b] * glm::inverse(skel.bones[b].inverse_bind_matrix); };

    auto bind_global = [&](int b) { return glm::inverse(skel.bones[b].inverse_bind_matrix); };
    auto bind_pos    = [&](int b) { return glm::vec3(bind_global(b)[3]); };

    const float hand_offset = 0.09f * s;
    glm::vec3 right_error(0.0f);
    // The pose may ask for a hilt that one arm cannot reach. Early passes only move the
    // weapon toward where each hand can actually get to; the last pass poses the arms.
    constexpr int kPasses = 5;
    for (int iter = 0; iter < kPasses; ++iter)
    for (int i = 0; i < 2; ++i) {
        const float side = i == 0 ? 1.0f : -1.0f;           // +X is the character's left
        const auto &fingers = i == 0 ? bm.l_finger : bm.r_finger;
        glm::mat4 gu = global(upper[i]), gl = global(lower[i]), gh = global(hand[i]);
        glm::vec3 shoulder(gu[3]), elbow(gl[3]), wrist(gh[3]);
        glm::vec3 hold = grip - dir * (side * hand_offset);  // left hand by the pommel

        bool detailed = true;
        for (int f = 0; f < 5; ++f)
            for (int j = 0; j < 4; ++j)
                if (fingers[f][j] < 0 || fingers[f][j] >= n) detailed = false;

        // The hand's own axes in the bind pose: along the fingers, out of the palm, and
        // along the knuckles (the axis the fingers curl about).
        glm::vec3 f0(1, 0, 0), pn0(0, -1, 0), a0(0, 0, 1);
        float thumb_sign = 1.0f, palm_len = 0.10f * s;
        if (detailed) {
            glm::vec3 w0 = bind_pos(hand[i]);
            glm::vec3 across = bind_pos(fingers[1][0]) - bind_pos(fingers[4][0]);
            f0  = glm::normalize(bind_pos(fingers[2][0]) - w0);
            pn0 = glm::normalize(glm::cross(f0, across));
            if (pn0.y > 0.0f) pn0 = -pn0;                    // palms face down in the bind pose
            a0  = glm::cross(f0, pn0);
            thumb_sign = glm::dot(a0, across) >= 0.0f ? 1.0f : -1.0f;
            palm_len = glm::length(glm::vec3(global(fingers[2][0])[3]) - wrist);
        }
        const glm::vec3 knuckle_axis = dir * thumb_sign;    // thumbs toward the blade

        const glm::vec3 pole = aim_rot * glm::normalize(glm::vec3(side * 0.55f, -0.80f, -0.25f));
        auto solve = [&](const glm::vec3 &goal) {
            TwoBoneIK ik = solve_two_bone_ik(shoulder, elbow, wrist, glm::mix(wrist, goal, blend), pole);
            // swing the elbow round the shoulder-hand line so it points down and outward
            glm::vec3 axis = ik.end - shoulder;
            float axis_len = glm::length(axis);
            if (axis_len > 1e-4f) {
                axis /= axis_len;
                glm::vec3 cur  = (ik.mid - shoulder) - axis * glm::dot(ik.mid - shoulder, axis);
                glm::vec3 want = pole - axis * glm::dot(pole, axis);
                if (glm::length(cur) > 1e-4f && glm::length(want) > 1e-4f) {
                    float ang = atan2f(glm::dot(glm::cross(cur, want), axis), glm::dot(cur, want)) * blend;
                    glm::quat swivel = glm::angleAxis(ang, axis);
                    ik.upper_delta = swivel * ik.upper_delta;
                    ik.mid = shoulder + swivel * (ik.mid - shoulder);
                }
            }
            return ik;
        };

        glm::vec3 reach = hold - shoulder;
        float reach_len = glm::length(reach);
        glm::vec3 wrist_goal = reach_len > 1e-4f ? hold - reach / reach_len * (0.075f * s) : hold;
        TwoBoneIK ik = solve(wrist_goal);

        // Wrap the hand round the hilt: the hilt lies along the knuckles, the fingers point
        // across it the way the forearm arrives, and the palm is pressed against it.
        glm::vec3 fdir(0.0f), pn(0.0f);
        if (detailed) {
            const glm::vec3 bias = aim_rot * glm::vec3(-side * 0.6f, 0.3f, 0.0f);
            for (int pass = 0; pass < 2; ++pass) {
                glm::vec3 fore = hold - ik.mid;
                float fore_len = glm::length(fore);
                if (fore_len > 1e-4f) fore /= fore_len;
                glm::vec3 v = fore + bias * 0.3f;
                v -= dir * glm::dot(v, dir);
                float v_len = glm::length(v);
                fdir = v_len > 1e-4f ? v / v_len : glm::normalize(glm::cross(dir, aim_rot * glm::vec3(0, 1, 0)));
                pn   = glm::cross(knuckle_axis, fdir);
                wrist_goal = hold - fdir * (0.91f * palm_len) - pn * (0.024f * s + 0.07f * palm_len);
                ik = solve(wrist_goal);
            }
        }

        const glm::vec3 miss = ik.end - glm::mix(wrist, wrist_goal, blend);
        if (iter + 1 < kPasses) {
            grip += miss;
            continue;
        }

        glm::quat qu = world_rotation(gu), ql = world_rotation(gl);
        locals[upper[i]].rotation = glm::normalize(locals[upper[i]].rotation * glm::inverse(qu) * ik.upper_delta * qu);
        locals[lower[i]].rotation = glm::normalize(locals[lower[i]].rotation * glm::inverse(ql) * ik.lower_delta * ql);

        if (detailed) {
            const glm::quat hand_bind = world_rotation(bind_global(hand[i]));
            glm::quat new_lower = ik.upper_delta * ik.lower_delta * ql;
            glm::quat hand_now  = new_lower * locals[hand[i]].rotation;
            glm::mat3 from(f0, pn0, a0), to(fdir, pn, knuckle_axis);
            glm::quat hand_goal = glm::normalize(glm::quat_cast(to * glm::transpose(from))) * hand_bind;
            glm::quat hand_final = glm::slerp(glm::normalize(hand_now), hand_goal, blend);
            locals[hand[i]].rotation = glm::normalize(glm::inverse(new_lower) * hand_final);

            // Fingers: each segment gets a direction in the hand's bind frame; curling is a
            // turn about the knuckle axis. The thumb comes round the other side of the hilt.
            static const float curl[3]    = {glm::radians(55.0f), glm::radians(65.0f), glm::radians(58.0f)};
            static const float tighter[5] = {1.0f, 0.94f, 1.0f, 1.05f, 1.12f};
            static const glm::vec3 thumb_dirs[3] = {
                {0.55f, 0.75f, 0.25f}, {0.78f, 0.59f, 0.20f}, {0.97f, -0.10f, 0.0f}};
            for (int f = 0; f < 5; ++f) {
                glm::quat parent_goal = hand_bind;
                float bend = 0.0f;
                for (int j = 0; j < 3; ++j) {
                    int b = fingers[f][j], c = fingers[f][j + 1];
                    glm::quat delta;
                    if (f == 0) {
                        glm::vec3 v0 = glm::normalize(bind_pos(c) - bind_pos(b));
                        glm::vec3 want = glm::normalize(f0 * thumb_dirs[j].x + pn0 * thumb_dirs[j].y +
                                                        a0 * (thumb_sign * thumb_dirs[j].z));
                        glm::vec3 ax = glm::cross(v0, want);
                        float w = 1.0f + glm::dot(v0, want);
                        delta = w > 1e-4f ? glm::normalize(glm::quat(w, ax.x, ax.y, ax.z))
                                          : glm::angleAxis(glm::pi<float>(), a0);
                    } else {
                        bend += curl[j] * tighter[f];
                        delta = glm::angleAxis(bend, a0);
                    }
                    glm::quat goal = delta * world_rotation(bind_global(b));
                    glm::quat local_goal = glm::normalize(glm::inverse(parent_goal) * goal);
                    locals[b].rotation = glm::normalize(glm::slerp(locals[b].rotation, local_goal, blend));
                    parent_goal = goal;
                }
            }
        }

        if (i == 1) right_error = miss;
    }

    // keep the weapon in the hand even where the arm could not reach the ideal pose
    grip += right_error;
    glm::vec3 flat = glm::normalize(glm::cross(edge, dir));
    weapon_out = glm::mat4(glm::vec4(edge * s, 0.0f), glm::vec4(dir * s, 0.0f),
                           glm::vec4(flat * s, 0.0f), glm::vec4(grip, 1.0f));
    return true;
}

static void bone_palette(flecs::world &ecs, SkinnedRenderer &skinned_renderer, flecs::entity player) {
    if (!player.is_alive()) return;

    auto *pose = player.get<SkinnedPose>();
    auto *t    = player.get<Transform>();
    auto *anim = player.get_mut<RigState>();
    if (!pose || !t || !anim || pose->local_transforms.empty()) return;

    auto locals = pose->local_transforms;
    const auto &skel = skinned_renderer.get_skeleton();
    const auto &base = skinned_renderer.get_base_skeleton();
    const int root_bone = skel.root_bone_index;
    if (root_bone >= 0 && root_bone < (int)locals.size() &&
        root_bone < (int)skel.bones.size() && root_bone < (int)base.bones.size()) {
        glm::vec3 rest      = glm::vec3(skel.bones[root_bone].local_rest_transform[3]);
        glm::vec3 base_rest = glm::vec3(base.bones[root_bone].local_rest_transform[3]);
        glm::mat3 armature(skel.armature_transform);
        glm::vec3 clip_offset = armature * (locals[root_bone].translation - base_rest);
        glm::vec3 vertical(0.0f, clip_offset.y * skinned_renderer.root_motion_scale(), 0.0f);
        locals[root_bone].translation = rest + glm::inverse(armature) * vertical;
    }

    constexpr float kCharacterScale = AnimationConfig::CHARACTER_SCALE;
    constexpr float kIsoZScale = AnimationConfig::ISO_CHAR_HEIGHT_SCALE;
    constexpr float kFacingOffset = glm::half_pi<float>();
    float s = kCharacterScale * skinned_renderer.debug_uniform_scale;
    glm::vec3 scale_vec(s, s * kIsoZScale, s);
    glm::vec3 player_pos(t->x, t->y, t->z);

    glm::mat4 root = glm::translate(glm::mat4(1.f), player_pos)
                   * glm::rotate(glm::mat4(1.f), anim->visual_facing + kFacingOffset, glm::vec3(0.f, 0.f, 1.f))
                   * glm::rotate(glm::mat4(1.f), glm::radians(90.0f), glm::vec3(1.f, 0.f, 0.f))
                   * glm::scale(glm::mat4(1.f), scale_vec);

    root[3].z += 0.005f * s;

    glm::mat4 visual_root = glm::translate(glm::mat4(1.f), glm::vec3(t->x, t->y, 0.0f))
                          * glm::rotate(glm::mat4(1.f), anim->visual_facing + kFacingOffset, glm::vec3(0.f, 0.f, 1.f))
                          * glm::rotate(glm::mat4(1.f), glm::radians(90.0f), glm::vec3(1.f, 0.f, 0.f))
                          * glm::scale(glm::mat4(1.f), glm::vec3(s));

    const auto *combat = player.get<CombatState>();
    const auto *pickup = player.get<WeaponPickup>();
    glm::mat4 weapon(1.0f);
    bool held = apply_combat_pose(skinned_renderer, *t, *anim, combat, locals, visual_root, s,
                                  ecs.delta_time(), weapon);
    if (held && combat && combat->armed) {
        const bool parried = combat->last_defense != DefenseResult::Hit;
        skinned_renderer.set_prop_pose(kSwordProp, weapon, root[3].z, true, parried ? combat->impact * 0.8f : 0.0f);
    } else if (pickup && pickup->on_ground) {
        glm::mat4 lying = glm::translate(glm::mat4(1.f), glm::vec3(pickup->x, pickup->y, 0.03f * s))
                        * glm::rotate(glm::mat4(1.f), pickup->yaw, glm::vec3(0.f, 0.f, 1.f))
                        * glm::scale(glm::mat4(1.f), glm::vec3(s));
        skinned_renderer.set_prop_pose(kSwordProp, lying, pickup->z, true);
    } else {
        skinned_renderer.set_prop_pose(kSwordProp, glm::mat4(1.0f), 0.0f, false);
    }

    // health and stamina over the head, laid along the screen's horizontal
    if (const auto *hud = player.get<CombatHud>()) {
        const bool show = combat && (combat->armed_blend > 0.01f || combat->health < s_weapon.max_health);
        const float len = 1.5f, tall = 0.13f * s;
        const glm::vec3 right(0.70710678f, -0.70710678f, 0.0f), near(0.70710678f, 0.70710678f, 0.0f);
        const float head = (skinned_renderer.character_height() + 0.22f) * s;
        auto bar = [&](int prop, float frac, float lift, float depth, float grow) {
            frac = std::clamp(frac, 0.0f, 1.0f);
            glm::vec3 origin = glm::vec3(t->x, t->y, head + lift) - right * (len * 0.5f + grow) - near * depth
                             - glm::vec3(0.0f, 0.0f, grow * 2.0f);
            glm::mat4 m(glm::vec4(right * (len * frac + 2.0f * grow), 0.0f), glm::vec4(near * 0.04f, 0.0f),
                        glm::vec4(0.0f, 0.0f, tall + grow * 4.0f, 0.0f), glm::vec4(origin, 1.0f));
            skinned_renderer.set_prop_pose(prop, m, root[3].z, show && (frac > 0.002f || grow > 0.0f));
        };
        float hp = combat ? combat->health / s_weapon.max_health : 1.0f;
        float st = combat ? combat->stamina / s_weapon.max_stamina : 1.0f;
        bar(hud->health_back, 1.0f, tall * 1.9f, 0.05f, 0.03f);
        bar(hud->health, hp, tall * 1.9f, 0.0f, 0.0f);
        bar(hud->stamina_back, 1.0f, 0.0f, 0.05f, 0.03f);
        bar(hud->stamina, st, 0.0f, 0.0f, 0.0f);
    }

    apply_foot_ik(ecs, skinned_renderer, *t, *anim, locals, visual_root, s);

    BonePalette palette = compute_bone_palette(skel, locals, root);
    skinned_renderer.set_bone_palette(palette);
    skinned_renderer.ground_position = player_pos;

    skinned_renderer.simulate_cloth(locals, visual_root, s, root[3].z, ecs.delta_time());
}

// Sweeps the blade through the world while an attack is in its release, and runs the
// things it can hit: they rock when struck, go over when their health is gone, and get
// back up a few seconds later.
static void combat_hits(flecs::world &ecs, SkinnedRenderer &skinned_renderer, flecs::entity player) {
    if (!player.is_alive()) return;
    auto *t      = player.get_mut<Transform>();
    auto *combat = player.get_mut<CombatState>();
    if (!t || !combat) return;

    const float dt     = ecs.delta_time();
    const float squash = AnimationConfig::ISO_CHAR_HEIGHT_SCALE;
    const float s      = AnimationConfig::CHARACTER_SCALE * skinned_renderer.debug_uniform_scale;
    const float k      = skinned_renderer.character_height() > 0.1f ? skinned_renderer.character_height() / 1.78f : 1.0f;

    BladeSegment cur = combat_blade_segment(combat_weapon_pose(*combat), s_weapon,
                                            glm::vec3(t->x, t->y, t->z / squash), t->facing, s * k, s);
    const bool active = combat_blade_active(*combat);
    BladeSegment prev = combat->blade_valid ? BladeSegment{combat->prev_blade_base, combat->prev_blade_tip} : cur;
    bool struck = false;

    const auto *map_data = ecs.get<MapData>();
    auto *pickup = player.get_mut<WeaponPickup>();
    // the weapon is knocked out of the player's hands and lands a few steps away
    auto disarm_player = [&](float away_x, float away_y) {
        combat->armed = false;
        combat->block_held = false;
        if (!pickup) return;
        float side = away_x * 0.4f - away_y, side_y = away_y * 0.4f + away_x;
        float len = sqrtf(side * side + side_y * side_y);
        if (len < 1e-4f) { side = 1.0f; side_y = 0.0f; len = 1.0f; }
        pickup->on_ground = true;
        pickup->x = t->x + side / len * 3.0f;
        pickup->y = t->y + side_y / len * 3.0f;
        pickup->yaw = t->facing + 1.3f;
        pickup->z = map_data ? ground_height(*map_data, pickup->x, pickup->y) : t->z;
    };

    ecs.each([&](flecs::entity e, const Transform &tt, CombatTarget &ct) {
        // the player cannot walk through it
        if (ct.down_time <= 0.0f) {
            float dx = t->x - tt.x, dy = t->y - tt.y;
            float d = sqrtf(dx * dx + dy * dy), keep = ct.radius + 0.45f;
            if (d < keep && d > 1e-4f) {
                t->x = tt.x + dx / d * keep;
                t->y = tt.y + dy / d * keep;
            }
        }
        auto *foe = ct.spars ? e.get_mut<CombatState>() : nullptr;

        if (active && ct.down_time <= 0.0f && ct.last_hit_serial != combat->attack_serial) {
            float base = tt.z / squash;
            HitCapsule capsule{glm::vec3(tt.x, tt.y, base + ct.radius),
                               glm::vec3(tt.x, tt.y, base + std::max(ct.height - ct.radius, ct.radius)), ct.radius};
            HitResult hit = combat_sweep_capsule(prev, cur, capsule, s_weapon.blade_radius * s);
            if (hit.hit) {
                float damage = s_weapon.attacks[(int)combat->attack].damage;
                glm::vec2 push(hit.motion.x, hit.motion.y);
                float push_len = glm::length(push);
                push = push_len > 1e-4f ? push / push_len : glm::vec2(cosf(t->facing), sinf(t->facing));

                ct.last_hit_serial = combat->attack_serial;
                ct.health -= damage;
                ct.last_damage = damage;
                ct.hits++;
                ct.flash = 1.0f;
                ct.tilt_rate_x += push.x * damage * 0.075f;
                ct.tilt_rate_y += push.y * damage * 0.075f;
                if (ct.health <= 0.0f) {
                    ct.health = 0.0f;
                    ct.down_time = 3.5f;
                    ct.fall_x = push.x; ct.fall_y = push.y;
                }
                combat_attack_landed(*combat);
                if (SDL_getenv("DELVE_COMBAT_LOG"))
                    SDL_Log("combat: player hit target, kind %d damage %.0f target health %.0f", (int)combat->kind, damage, ct.health);
                if (foe) {                       // a hit knocks it out of its own swing
                    combat_apply_hitstun(*foe, s_weapon);
                    ct.attack_timer = std::max(ct.attack_timer, 0.9f);
                }
                struck = true;
            }
        }

        // a damped spring holds it upright, or flat on the ground while it is down
        float rest_x = 0.0f, rest_y = 0.0f;
        if (ct.down_time > 0.0f) {
            rest_x = ct.fall_x * 1.45f; rest_y = ct.fall_y * 1.45f;
            ct.down_time -= dt;
            if (ct.down_time <= 0.0f) { ct.down_time = 0.0f; ct.health = ct.max_health; ct.attack_timer = 1.5f; }
        }
        float step = std::min(dt, 1.0f / 30.0f);
        ct.tilt_rate_x += ((rest_x - ct.tilt_x) * 80.0f - ct.tilt_rate_x * 6.0f) * step;
        ct.tilt_rate_y += ((rest_y - ct.tilt_y) * 80.0f - ct.tilt_rate_y * 6.0f) * step;
        ct.tilt_x += ct.tilt_rate_x * step;
        ct.tilt_y += ct.tilt_rate_y * step;
        ct.flash = std::max(0.0f, ct.flash - dt * 5.0f);

        // The sparring target runs the same state machine as the player: it turns to face
        // them at the weapon's turn rate, attacks on a timer when they are in reach, and
        // its blade is swept against the player, who can block it.
        if (foe) {
            const bool up = ct.down_time <= 0.0f;
            foe->armed = up;
            float dx = t->x - tt.x, dy = t->y - tt.y;
            float dist = sqrtf(dx * dx + dy * dy);
            if (up && dist > 1e-3f) {
                float max_step = combat_turn_rate(*foe, s_weapon) * 0.6f * dt;
                ct.facing = wrap_angle(ct.facing + std::clamp(wrap_angle(atan2f(dy, dx) - ct.facing), -max_step, max_step));
            }
            if (up && foe->phase == CombatPhase::Idle && dist < 1.55f * s + ct.radius) {
                ct.attack_timer -= dt;
                if (ct.attack_timer <= 0.0f) {
                    combat_request_attack(*foe, (AttackType)(ct.next_attack % kAttackTypeCount));
                    ct.next_attack++;
                    ct.attack_timer = 1.7f;
                }
            }
            combat_tick(*foe, s_weapon, dt);

            BladeSegment fcur = combat_blade_segment(combat_weapon_pose(*foe), s_weapon,
                                                     glm::vec3(tt.x, tt.y, tt.z / squash), ct.facing, s, s);
            if (combat_blade_active(*foe) && ct.struck_serial != foe->attack_serial) {
                BladeSegment fprev = foe->blade_valid ? BladeSegment{foe->prev_blade_base, foe->prev_blade_tip} : fcur;
                float pr = 0.30f * s, ph = 1.75f * s * k, pz = t->z / squash;
                HitCapsule body{glm::vec3(t->x, t->y, pz + pr), glm::vec3(t->x, t->y, pz + ph - pr), pr};
                if (combat_sweep_capsule(fprev, fcur, body, s_weapon.blade_radius * s).hit) {
                    const AttackDef &def = s_weapon.attacks[(int)foe->attack];
                    IncomingAttack in;
                    in.type = foe->attack;
                    in.damage = def.damage * 0.5f;            // it is a practice partner
                    in.block_drain = def.block_drain;
                    in.bearing = atan2f(tt.y - t->y, tt.x - t->x);
                    DefenseResult res = combat_receive_attack(*combat, s_weapon, t->facing, in);
                    ct.struck_serial = foe->attack_serial;
                    if (SDL_getenv("DELVE_COMBAT_LOG"))
                        SDL_Log("combat: incoming %d -> result %d  health %.0f stamina %.0f  kind %d phase %d",
                                (int)in.type, (int)res, combat->health, combat->stamina, (int)combat->kind, (int)combat->phase);
                    if (res == DefenseResult::Hit) combat_attack_landed(*foe);
                    else                           combat_attack_blocked(*foe, s_weapon);
                    combat_apply_hitstop(*foe, s_weapon.hitstop);
                    if (res == DefenseResult::Blocked || res == DefenseResult::Countered) struck = true;
                    if (res == DefenseResult::Disarmed) disarm_player(-dx, -dy);
                    if (combat->health <= 0.0f) {             // bout lost: start over
                        if (combat->armed) disarm_player(-dx, -dy);
                        combat->health = s_weapon.max_health;
                        combat->stamina = s_weapon.max_stamina;
                    }
                }
            }
            foe->prev_blade_base = fcur.base;
            foe->prev_blade_tip  = fcur.tip;
            foe->blade_valid     = combat_blade_active(*foe);
            ct.yaw = ct.facing + glm::half_pi<float>();
        }

        glm::mat4 frame = glm::translate(glm::mat4(1.f), glm::vec3(tt.x, tt.y, 0.0f));
        float lean = sqrtf(ct.tilt_x * ct.tilt_x + ct.tilt_y * ct.tilt_y);
        if (lean > 1e-4f)
            frame = glm::rotate(frame, std::min(lean, 1.5f), glm::vec3(-ct.tilt_y / lean, ct.tilt_x / lean, 0.0f));
        frame = glm::rotate(frame, ct.yaw, glm::vec3(0.f, 0.f, 1.f));
        skinned_renderer.set_prop_pose(ct.prop, glm::scale(frame, glm::vec3(s)), tt.z, true, ct.flash * 0.7f);

        if (foe) {
            // its weapon, and a wooden arm from the shoulder to the hilt (pose space -> the
            // dummy's own frame: +X left, -Y forward, +Z up)
            WeaponPose pose = combat_weapon_pose(*foe);
            auto local = [&](const glm::vec3 &v) { return glm::vec3(v.x, -v.z, v.y); };
            glm::vec3 grip = local(pose.grip) * s, dir = local(pose.dir), edge = local(pose.edge);
            glm::vec3 flat = glm::normalize(glm::cross(edge, dir));
            glm::mat4 sword(glm::vec4(edge * s, 0.0f), glm::vec4(dir * s, 0.0f), glm::vec4(flat * s, 0.0f),
                            glm::vec4(grip, 1.0f));
            skinned_renderer.set_prop_pose(ct.weapon_prop, frame * sword, tt.z, true, foe->impact * 0.5f);

            glm::vec3 shoulder = local(glm::vec3(-0.30f, 1.31f, 0.04f)) * s;
            glm::vec3 along = grip - shoulder;
            float along_len = glm::length(along);
            glm::vec3 ax = along_len > 1e-4f ? along / along_len : glm::vec3(0, -1, 0);
            glm::vec3 sx = glm::cross(ax, glm::vec3(0, 0, 1));
            sx = glm::length(sx) > 1e-3f ? glm::normalize(sx) : glm::vec3(1, 0, 0);
            glm::vec3 sz = glm::cross(sx, ax);
            const float thick = 0.07f * s;
            glm::mat4 arm(glm::vec4(sx * thick, 0.0f), glm::vec4(along, 0.0f), glm::vec4(sz * thick, 0.0f),
                          glm::vec4(shoulder, 1.0f));
            skinned_renderer.set_prop_pose(ct.arm_prop, frame * arm, tt.z, true, ct.flash * 0.7f);
        }
    });

    if (struck) combat_apply_hitstop(*combat, s_weapon.hitstop);
    combat->prev_blade_base = cur.base;
    combat->prev_blade_tip  = cur.tip;
    combat->blade_valid     = active;
}

void register_hybrid_systems(flecs::world &ecs,
                              InputSystem    &input,
                              SkinnedRenderer &skinned_renderer,
                              flecs::entity   player_entity) {
    auto post = [&ecs](const char *name) {
        return ecs.system(name).kind(flecs::PostUpdate);
    };

    post("PlayerMovementSystem").run([&input, &ecs, player_entity](flecs::iter &) {
        player_movement(ecs, input, player_entity);
    });
    post("CombatHitSystem").run([&ecs, &skinned_renderer, player_entity](flecs::iter &) {
        combat_hits(ecs, skinned_renderer, player_entity);
    });
    post("ActorGroundingSystem").run([&ecs](flecs::iter &) {
        actor_grounding(ecs);
    });
    post("ClipSelectionSystem").run([&skinned_renderer, player_entity](flecs::iter &) {
        clip_selection(skinned_renderer, player_entity);
    });
    post("GaitSyncSystem").run([&ecs, &skinned_renderer, player_entity](flecs::iter &) {
        gait_sync(ecs, skinned_renderer, player_entity);
    });
    post("AdditiveLayerSystem").run([&ecs, &skinned_renderer, player_entity](flecs::iter &) {
        additive_layer(ecs, skinned_renderer, player_entity);
    });
    post("LookAtSystem").run([&ecs, &skinned_renderer, player_entity](flecs::iter &) {
        look_at(ecs, skinned_renderer, player_entity);
    });
    post("BonePaletteSystem").run([&ecs, &skinned_renderer, player_entity](flecs::iter &) {
        bone_palette(ecs, skinned_renderer, player_entity);
    });
}
