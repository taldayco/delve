#version 450

#include "tone.glsl"

layout(location = 0) in vec2 frag_uv;
layout(location = 0) out vec4 out_color;

layout(set = 3, binding = 0) uniform Uniforms {
    float time;
    float cam_x;
    float cam_y;
    float pad;
};

// ---- hashing / noise -------------------------------------------------------

float hash12(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

vec4 hash42(vec2 p) {
    vec4 p4 = fract(vec4(p.xyxy) * vec4(0.1031, 0.1030, 0.0973, 0.1099));
    p4 += dot(p4, p4.wzxy + 33.33);
    return fract((p4.xxyz + p4.yzzw) * p4.zywx);
}

float vnoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash12(i), hash12(i + vec2(1.0, 0.0)), f.x),
               mix(hash12(i + vec2(0.0, 1.0)), hash12(i + vec2(1.0, 1.0)), f.x), f.y);
}

const mat2 OCTAVE = mat2(1.6, 1.2, -1.2, 1.6);

float fbm4(vec2 p) {
    float a = 0.5, s = 0.0;
    for (int i = 0; i < 4; ++i) { s += a * vnoise(p); p = OCTAVE * p + 11.3; a *= 0.5; }
    return s / 0.9375;
}

float fbm3(vec2 p) {
    float a = 0.5, s = 0.0;
    for (int i = 0; i < 3; ++i) { s += a * vnoise(p); p = OCTAVE * p + 5.7; a *= 0.5; }
    return s / 0.875;
}

// ---- stars -----------------------------------------------------------------

vec3 star_tint(float t) {
    // blue-white giants through yellow dwarfs to red
    vec3 hot = vec3(0.62, 0.74, 1.00), mid = vec3(1.00, 0.97, 0.90), cool = vec3(1.00, 0.62, 0.36);
    return t < 0.5 ? mix(hot, mid, t * 2.0) : mix(mid, cool, (t - 0.5) * 2.0);
}

// One star per cell at most, kept away from the cell border so only the fragment's
// own cell has to be examined.
vec3 star_layer(vec2 px, float cell, float chance, float size, float density_boost, bool spikes) {
    vec2 id = floor(px / cell);
    vec4 h  = hash42(id);
    if (h.x > chance * density_boost) return vec3(0.0);

    vec4 h2 = hash42(id + 71.7);
    float lum    = h2.x * h2.x;
    float r_core = size * (0.55 + 0.9 * lum);
    float margin = min(r_core * 4.0 / cell, 0.45);
    vec2  centre = (id + mix(vec2(margin), vec2(1.0 - margin), h.yz)) * cell;
    vec2  d      = px - centre;
    float d2     = dot(d, d);

    // scintillation: two incommensurate flickers plus a slow breathing
    float ph = h.w * 6.2831853;
    float tw = 0.72 + 0.20 * sin(time * (1.7 + 5.0 * h2.y) + ph)
                    + 0.12 * sin(time * (7.3 + 9.0 * h2.z) + ph * 2.7);
    tw *= 0.85 + 0.15 * sin(time * 0.31 + ph * 5.1);

    float core = exp(-d2 / (r_core * r_core));
    float halo = 0.22 * exp(-d2 / (r_core * r_core * 9.0));
    float glow = core + halo;
    if (spikes) {
        vec2  a   = abs(d);
        float len = r_core * (5.0 + 9.0 * lum) * tw;
        float sp  = exp(-a.y * a.y / (r_core * r_core * 0.12)) * exp(-a.x / len)
                  + exp(-a.x * a.x / (r_core * r_core * 0.12)) * exp(-a.y / len);
        glow += 0.35 * lum * sp;
    }

    vec3 tint = star_tint(h2.w);
    // chromatic shimmer: twinkling shifts colour slightly, as through an atmosphere-free lens flare
    tint = mix(tint, tint.bgr, 0.10 * sin(time * 3.1 + ph * 3.3));
    return tint * glow * (0.25 + 1.6 * lum) * tw;
}

// ---- galaxies --------------------------------------------------------------

vec3 galaxy_layer(vec2 px, float cell, float chance) {
    vec2 id = floor(px / cell);
    vec4 h  = hash42(id + 17.3);
    if (h.x > chance) return vec3(0.0);

    vec4 h2 = hash42(id + 113.1);
    float radius = cell * mix(0.10, 0.26, h2.x);
    float margin = radius / cell + 0.02;
    vec2  centre = (id + mix(vec2(margin), vec2(1.0 - margin), h.yz)) * cell;
    vec2  d      = (px - centre) / radius;

    float tilt = h.w * 6.2831853;
    float ct = cos(tilt), st = sin(tilt);
    d = vec2(ct * d.x + st * d.y, -st * d.x + ct * d.y);
    d.y /= mix(0.30, 1.0, h2.y);                    // inclination

    float r2 = dot(d, d);
    if (r2 > 1.6) return vec3(0.0);
    float r = sqrt(r2);

    float dir   = h2.z < 0.5 ? -1.0 : 1.0;
    float spin  = time * dir * mix(0.03, 0.07, h2.w);
    float ang   = atan(d.y, d.x);
    float arms  = floor(mix(2.0, 3.99, h2.z * 2.0 - floor(h2.z * 2.0)));
    float wind  = mix(2.6, 4.2, h2.w);
    // inner regions rotate faster than the rim, so the pattern visibly swirls
    float inner = spin * 1.8 / (0.35 + r);
    float phase = arms * (ang - spin - inner) + wind * log(r + 0.06) * arms * 0.5 * dir;
    float arm   = 0.5 + 0.5 * cos(phase);
    arm = arm * arm;

    // clumpy star-forming knots carried round with the disc
    float ca = cos(spin + inner), sa = sin(spin + inner);
    vec2  rd = vec2(ca * d.x + sa * d.y, -sa * d.x + ca * d.y);
    float knots = vnoise(rd * 9.0 + id * 3.1);

    float disc = exp(-r * 3.2) * (0.25 + 0.95 * arm * (0.6 + 0.8 * knots));
    float core = exp(-r2 * 38.0) * 1.6 + exp(-r * 9.0) * 0.5;
    float fade = 1.0 - smoothstep(0.9, 1.25, r);

    vec3 arm_col  = mix(vec3(0.45, 0.60, 1.00), vec3(0.85, 0.55, 0.95), h2.x);
    vec3 core_col = vec3(1.00, 0.86, 0.62);
    vec3 col = arm_col * disc + core_col * core;
    col += vec3(1.0, 0.35, 0.45) * disc * smoothstep(0.72, 0.95, knots) * 0.8; // H-II regions
    return col * fade * mix(0.35, 0.9, h2.y);
}

// ---- nebulae ---------------------------------------------------------------

vec3 nebula(vec2 q, out float dust, out float band) {
    float t = time * 0.012;

    // domain warp gives the wispy, filamentary look; the warp itself drifts
    vec2 warp = vec2(fbm3(q * 1.3 + vec2(t, -t * 0.7)), fbm3(q * 1.3 + vec2(5.2 - t * 0.6, 1.3 + t)));
    vec2 w    = q + (warp - 0.5) * 1.6;

    float cloud_a = fbm4(w * 1.1 + vec2(0.0, t * 0.5));
    float cloud_b = fbm4(w * 0.8 + vec2(31.4 + t * 0.4, 17.1));
    float region  = vnoise(q * 0.28 + 3.7);           // where nebulae exist at all

    // a tilted galactic band crossing the sky
    vec2  bd = vec2(0.82, 0.57);
    float across = dot(q - vec2(0.4, 0.2), vec2(-bd.y, bd.x)) + (warp.x - 0.5) * 0.5;
    band = exp(-across * across * 1.4);

    float mask_a = smoothstep(0.56, 0.88, cloud_a) * smoothstep(0.50, 0.80, region + 0.20 * band);
    float mask_b = smoothstep(0.58, 0.90, cloud_b) * smoothstep(0.55, 0.25, region - 0.15 * band);
    float wisps  = fbm3(w * 4.3 + 2.0);
    float fil    = (smoothstep(0.30, 0.0, abs(cloud_a - cloud_b)) * 0.7 + 0.3) * (0.35 + 1.3 * wisps * wisps);

    vec3 emission   = mix(vec3(0.20, 0.05, 0.36), vec3(0.36, 0.11, 0.52), cloud_b);   // deep violets
    vec3 reflection = mix(vec3(0.05, 0.09, 0.40), vec3(0.14, 0.20, 0.55), cloud_a);   // indigo blues
    vec3 col = emission * mask_a * fil * 0.46 + reflection * mask_b * fil * 0.40;

    // faint unresolved starlight of the band, purple-brown
    col += vec3(0.13, 0.10, 0.24) * band * (0.25 + 0.75 * cloud_b) * 0.015;

    dust = smoothstep(0.50, 0.78, fbm3(w * 2.1 + 9.0)) * (0.35 + 0.65 * band);
    return col;
}

void main() {
    vec2 frag = gl_FragCoord.xy;
    vec2 cam  = vec2(cam_x, cam_y);
    // a slow orbital drift so the sky is never fully still
    vec2 drift = vec2(time * 1.1, time * 0.45);

    vec2 far_px  = frag + cam * 2.0 + drift;          // nebulae / galaxies: most distant
    vec2 near_px = frag + cam * 3.5 + drift * 1.6;    // brightest stars drift a touch more

    float dust, band;
    vec3 color = nebula(far_px / 480.0, dust, band);

    color += galaxy_layer(far_px, 760.0, 0.55);
    color += galaxy_layer(far_px + 371.0, 330.0, 0.30) * 0.55;

    float density = 0.75 + 0.9 * band;
    vec3 stars = star_layer(far_px, 9.0, 0.22, 0.55, density, false) * 0.55
               + star_layer(far_px + 13.7, 23.0, 0.40, 0.80, density, false)
               + star_layer(near_px, 61.0, 0.45, 1.15, 1.0, false)
               + star_layer(near_px + 211.0, 190.0, 0.50, 1.9, 1.0, true);

    // crush the faint wash to true black so only the cloud cores remain
    color = max(color - 0.012, 0.0) * (1.0 - 0.75 * dust) * 1.15;
    color += stars * (1.0 - 0.55 * dust) * 0.6;

    // space itself is pure black               // not-quite-black space

    out_color = vec4(encode_output(color), 1.0);
}
