#version 450

#include "coord.glsl"

layout(location = 0) in vec3  in_pos;
layout(location = 1) in vec3  in_normal;
layout(location = 2) in vec2  in_texcoord;
layout(location = 3) in vec4  in_tangent;
layout(location = 4) in uvec4 in_joints;
layout(location = 5) in vec4  in_weights;
layout(location = 6) in vec4  in_color;

layout(set = 0, binding = 0) readonly buffer BoneBuffer { mat4 bones[65]; };

layout(set = 1, binding = 1) uniform CharacterDraw {
    vec4 char_shape;
    vec4 char_ground;
    vec4 char_outline_color;
};

#define CHAR_SQUASH        char_shape.x
#define CHAR_OUTLINE_WIDTH char_shape.y
#define CHAR_RIM           char_shape.z
#define CHAR_IS_OUTLINE    char_shape.w

layout(location = 0) out vec3 frag_world_pos;
layout(location = 1) out vec3 frag_normal;
layout(location = 2) out vec3 frag_color;
layout(location = 3) flat out vec4 frag_params;
layout(location = 4) flat out vec3 frag_outline_color;
layout(location = 5) out vec3 frag_visual_pos;
layout(location = 6) out float frag_gloss;
layout(location = 7) out vec3 frag_rest_pos;
layout(location = 8) out vec3 frag_detail;

void main() {
    mat4 skin_mat =
        in_weights.x * bones[in_joints.x] +
        in_weights.y * bones[in_joints.y] +
        in_weights.z * bones[in_joints.z] +
        in_weights.w * bones[in_joints.w];
    float weight_sum = in_weights.x + in_weights.y + in_weights.z + in_weights.w;
    skin_mat += (1.0 - min(weight_sum, 1.0)) * mat4(1.0);

    vec4 world_pos = skin_mat * vec4(in_pos, 1.0);
    gl_Position    = projection * view * world_pos;

    vec3 n = mat3(skin_mat) * in_normal;
    n.z /= max(CHAR_SQUASH, 1e-4);
    n = normalize(n);

    if (CHAR_OUTLINE_WIDTH > 0.0) {
        vec2  dir = (view * vec4(n.xy, n.z * CHAR_SQUASH, 0.0)).xy;
        float len = length(dir);
        if (len > 1e-5) {
            dir = dir / len * smoothstep(0.0, 0.85, len);
            gl_Position.xy += dir * CHAR_OUTLINE_WIDTH * vec2(projection[0][0], projection[1][1]);
        }
        gl_Position.z += 0.0002;
    }

    frag_world_pos     = world_pos.xyz;
    frag_normal        = n;
    frag_color         = in_color.rgb;
    frag_params        = vec4(CHAR_IS_OUTLINE, CHAR_RIM, char_ground.z, char_ground.w);
    frag_visual_pos    = vec3(world_pos.xy, world_pos.z / max(CHAR_SQUASH, 1e-4));
    frag_gloss         = in_color.a;
    frag_rest_pos      = vec3(in_texcoord, in_tangent.x);
    frag_detail        = in_tangent.yzw;
    frag_outline_color = char_outline_color.rgb;
}
