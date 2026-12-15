#version 450

#include "coord.glsl"

layout(location = 0) in vec3  in_pos;
layout(location = 1) in float in_time_offset;
layout(location = 2) in float in_wall;
layout(location = 3) in vec2  in_cell;

layout(location = 0) out vec3 frag_color;
layout(location = 1) out vec3 frag_world;
layout(location = 2) flat out float frag_time;
layout(location = 3) out vec2 frag_wall;

const float WAVE_HEIGHT = 0.05; // keep in step with LAVA_WAVE_HEIGHT in lava.cpp

float hash12(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

float vnoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash12(i), hash12(i + vec2(1.0, 0.0)), f.x),
               mix(hash12(i + vec2(0.0, 1.0)), hash12(i + vec2(1.0, 1.0)), f.x), f.y);
}

// Height of a whole lava cell, in [-WAVE_HEIGHT, WAVE_HEIGHT]. Evaluated at the cell's
// centre so every vertex of the cell moves together and its top stays flat. Crests travel
// along the same current the crust drifts on in the fragment shader.
float cell_height(vec2 c, float t) {
    float ang  = vnoise(c * 0.11 + 4.0) * 6.2831853 * 1.5 + 0.6;
    vec2  flow = vec2(cos(ang), sin(ang));
    vec2  side = vec2(-flow.y, flow.x);
    float roll   = sin(dot(c, flow) * 1.05 - t * 1.5);
    float cross_ = sin(dot(c, side) * 0.70 + t * 0.6 + roll * 0.8);
    float jitter = sin(t * 0.9 + hash12(c * 3.7) * 6.2831853);
    return WAVE_HEIGHT * clamp(0.62 * roll + 0.26 * cross_ + 0.12 * jitter, -1.0, 1.0);
}

void main() {
    float t       = TIME + in_time_offset;
    float rise    = cell_height(in_cell, t);
    float surface = in_pos.z + rise;
    // tops and the upper edge of a side ride with the cell; the foot of a side stays put
    float z       = in_wall > 0.0 ? in_pos.z : surface;

    gl_Position = projection * view * vec4(in_pos.xy, z - 0.002, 1.0);

    float depth_factor = clamp(0.9 + rise * 2.0, 0.8, 1.1);
    frag_color = lava_color.rgb * depth_factor;
    frag_world = vec3(in_pos.xy, rise);
    frag_time  = t;
    frag_wall  = vec2(in_wall < 0.0 ? -1.0 : (in_wall > 0.0 ? in_wall + rise : 0.0), z);
}
