#pragma once
#include "skeletal_animation.h"
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

float smooth_damp(float current, float target, float *velocity,
                  float smooth_time, float dt);

float smooth_damp_angle(float current, float target, float *velocity,
                        float smooth_time, float dt);

void additive_rotation(BoneLocalTransform &base, const glm::quat &delta, float weight);

void additive_translation(BoneLocalTransform &base, const glm::vec3 &offset, float weight);

struct TwoBoneIK {
    glm::quat upper_delta = glm::quat(1.f, 0.f, 0.f, 0.f);
    glm::quat lower_delta = glm::quat(1.f, 0.f, 0.f, 0.f);
    glm::vec3 mid = glm::vec3(0.f);
    glm::vec3 end = glm::vec3(0.f);
};

// World-space rotation deltas that move the end of a two-bone chain to target.
// lower_delta is applied about the mid joint first, then upper_delta about the root.
TwoBoneIK solve_two_bone_ik(const glm::vec3 &root, const glm::vec3 &mid,
                            const glm::vec3 &end, const glm::vec3 &target,
                            const glm::vec3 &bend_hint);

struct StepTiming {
    float adaptive_duration;
    float speed_factor;
};

StepTiming gait_step_timing(float speed, float move_speed, float step_duration,
                            float turn_urgency);

float gait_trigger_distance(float half_stride, float speed_factor);

glm::vec3 gait_foot_arc(const glm::vec3 &from, const glm::vec3 &to,
                        float progress, float step_height);
