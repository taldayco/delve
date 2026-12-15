#version 450

#define COORD_FRAGMENT_STAGE
#include "coord.glsl"
#include "lighting_common.glsl"
#include "tone.glsl"

layout(location = 0) in vec3 frag_world_pos;
layout(location = 1) in vec3 frag_normal;
layout(location = 2) in vec3 frag_color;
layout(location = 3) flat in vec4 frag_params;
layout(location = 4) flat in vec3 frag_outline_color;
layout(location = 5) in vec3 frag_visual_pos;
layout(location = 6) in float frag_gloss;
layout(location = 7) in vec3 frag_rest_pos;
layout(location = 8) in vec3 frag_detail;

layout(location = 0) out vec4 out_color;

const vec3 CHAR_VIEW_DIR = vec3(0.6123724, 0.6123724, 0.5);

float hash31(vec3 p) {
    p = fract(p * 0.1031);
    p += dot(p, p.yzx + 33.33);
    return fract((p.x + p.y) * p.z);
}

float vnoise(vec3 p) {
    vec3 i = floor(p);
    vec3 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float n000 = hash31(i),                 n100 = hash31(i + vec3(1, 0, 0));
    float n010 = hash31(i + vec3(0, 1, 0)), n110 = hash31(i + vec3(1, 1, 0));
    float n001 = hash31(i + vec3(0, 0, 1)), n101 = hash31(i + vec3(1, 0, 1));
    float n011 = hash31(i + vec3(0, 1, 1)), n111 = hash31(i + vec3(1, 1, 1));
    return mix(mix(mix(n000, n100, f.x), mix(n010, n110, f.x), f.y),
               mix(mix(n001, n101, f.x), mix(n011, n111, f.x), f.y), f.z);
}

float fbm(vec3 p) {
    float sum = 0.5 * vnoise(p);
    sum += 0.25 * vnoise(p * 2.03 + 7.1);
    sum += 0.125 * vnoise(p * 4.01 + 13.7);
    return sum / 0.875;
}

void main() {
    float ground_z = frag_params.z;
    vec2  tl       = sample_terrain_light(frag_world_pos.xy, ground_z);

    vec3  q       = frag_rest_pos;
    int   mat     = int(frag_detail.x + 0.5);
    float tear    = frag_detail.y;
    float wrinkle = frag_detail.z;

    float fray = 0.0;
    if (tear > 0.01) {
        float rip   = fbm(q * vec3(17.0, 5.0, 17.0));
        float holes = vnoise(q * vec3(31.0, 23.0, 31.0));
        float edge  = tear * 0.82;
        if (rip < edge || holes > 1.0 - tear * 0.10) discard;
        fray = 1.0 - smoothstep(edge, edge + 0.07, rip);
    }

    if (frag_params.x > 0.5) {
        vec3 ink = to_linear(frag_outline_color) * (0.35 + 0.65 * tl.g);
        out_color = vec4(encode_output_exp(ink, EXPOSURE), 1.0);
        return;
    }

    vec3  base_color = to_linear(frag_color);
    float grime      = fbm(q * 7.0);
    float height     = 0.5;
    float bump       = 0.0;

    if (mat == 1) {
        float weave = fbm(q * vec3(55.0, 18.0, 55.0));
        base_color *= mix(0.68, 1.16, grime) * mix(0.90, 1.10, weave);
        if (wrinkle > 0.0) {
            height = fbm(q * vec3(11.0, 1.6, 11.0));
            bump   = 0.030 * wrinkle;
        } else {
            height = fbm(q * vec3(15.0, 21.0, 15.0));
            bump   = 0.014 * -wrinkle;
        }
        base_color *= mix(1.0 - 0.30 * abs(wrinkle), 1.0, smoothstep(0.25, 0.65, height));
        base_color *= 1.0 - 0.45 * fray;
    } else if (mat == 2) {
        float hide   = fbm(q * 19.0);
        float cracks = smoothstep(0.035, 0.0, abs(vnoise(q * 27.0) - 0.5));
        base_color *= mix(0.50, 1.05, hide) * (1.0 - 0.40 * cracks);
        height = hide;
        bump   = 0.008;
    } else if (mat == 3) {
        float scratch = fbm(q * vec3(60.0, 9.0, 60.0));
        float rust    = smoothstep(0.55, 0.78, fbm(q * 10.0 + 3.0));
        base_color *= mix(0.70, 1.25, scratch);
        base_color  = mix(base_color, vec3(0.060, 0.022, 0.010), rust * 0.55);
        height = scratch;
        bump   = 0.006;
    } else if (mat == 4) {
        base_color *= mix(0.65, 1.25, fbm(q * vec3(70.0, 6.0, 70.0)));
    } else {
        base_color *= mix(0.86, 1.08, grime);
    }

    vec3 N = normalize(frag_normal);
    if (dot(N, CHAR_VIEW_DIR) < 0.0) N = -N;

    vec3 dpx = dFdx(frag_visual_pos);
    vec3 dpy = dFdy(frag_visual_pos);
    vec3 flat_n = cross(dpx, dpy);
    float flat_len = length(flat_n);
    if (flat_len > 1e-12) {
        flat_n /= flat_len;
        if (dot(flat_n, CHAR_VIEW_DIR) < 0.0) flat_n = -flat_n;
        N = normalize(mix(N, flat_n, clamp(frag_params.w, 0.0, 1.0)));
    }

    if (bump > 0.0) {
        vec3  r1  = cross(dpy, N);
        vec3  r2  = cross(N, dpx);
        float det = dot(dpx, r1);
        if (abs(det) > 1e-12) {
            vec3 grad = (dFdx(height) * r1 + dFdy(height) * r2) / det;
            float glen = length(grad);
            if (glen > 40.0) grad *= 40.0 / glen;
            N = normalize(N - bump * grad);
        }
    }

    float gloss = frag_gloss * (mat == 3 ? 1.0 : 0.0) + (mat == 2 ? 0.18 : 0.0);

    float wrap = dot(N, light_dir.xyz) * 0.5 + 0.5;
    vec3  lit  = base_color * (light_dir.w + wrap * wrap * tl.r * light_col.rgb);
    lit += clustered_point_lighting(frag_world_pos, N, base_color);
    lit += base_color * sample_rc_fluence(vec3(0.0), frag_world_pos.z) * RC_INTENSITY;

    vec3 final_color = apply_sky_ambient(lit, base_color, N, tl.g);

    if (gloss > 0.01) {
        vec3  H    = normalize(light_dir.xyz + CHAR_VIEW_DIR);
        float spec = pow(max(dot(N, H), 0.0), 18.0);
        float up   = pow(max(N.z, 0.0), 6.0);
        final_color += gloss * (spec * tl.r * light_col.rgb * 0.35
                                + up * star_light.rgb * star_light.a * tl.g * 0.12);
    }

    float rim = min(pow(1.0 - max(dot(N, CHAR_VIEW_DIR), 0.0), 4.0), 0.6);
    vec3  rim_light = star_light.rgb * star_light.a * (0.35 + 0.65 * tl.g);
    final_color += rim * frag_params.y * rim_light * mix(base_color, vec3(1.0), 0.12);

    out_color = vec4(encode_output_exp(final_color, EXPOSURE), 1.0);
}
